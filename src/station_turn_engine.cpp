// The engine side of turning the Host Station (src/station_turn_game.h; rules src/station_turn.h).
//
// 2026-12-14: the turn itself (steer left and right turn the station about its own axis with its guns, at twice its
// turn speed, the view staying put on the station, and no turn by the flight while it is on) is adapted from
// UA-Coop-Edition by Lukimator (commit 948dc17), GPL-2 (its turn_station branch of NC_STACK_yparobo::yparobo_func71__sub0
// and CoopFlyUpdate), rebuilt on a session option with one seat at the helm, the host's checks and a smoothed heading
// on every guest.
#include "station_turn_game.h"

#include <SDL2/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "coop_chat.h"
#include "coop_control.h"
#include "coop_manifest_net.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "net_msgcheck.h"
#include "net_seats.h"
#include "net_shared.h"
#include "shared_play.h"
#include "station_flight_game.h"
#include "ypagun.h"
#include "yparobo.h"
#include "yw.h"
#include "yw_net.h"
#include "windp.h"

namespace StationTurnGame
{
bool g_solo = false;

namespace
{
using namespace StationTurn;

uint8_t s_host = OFF;      // the host's choice in this session
uint8_t s_mission = OFF;   // the running shared mission's (fixed at its start)
bool s_inMission = false;
bool s_announced = false;

// the host (and single player)
Helm s_helm;
Sender s_sender;
float s_rate = 0.0f;          // radians per second, the engine's sign
uint32_t s_stateSeq = 0;
uint32_t s_alignedGid = 0;    // the station whose guns were set to its heading
const void *s_alignedRobo = nullptr;
uint32_t s_alignedStamp = 0;  // the world's time then (it goes back on a load)
uint32_t s_busyNoticeMs = 0;
int s_refused[5] = {0, 0, 0, 0, 0};
int s_taken = 0;

// a guest
Follow s_follow;
uint32_t s_inputSeq = 0;
int8_t s_sentSteer = 0;
uint32_t s_sentMs = 0;
uint32_t s_lastWall = 0;
uint32_t s_logMs = 0;

uint32_t Wall() { return SDL_GetTicks(); }
int MySeat() { return NetSeats::SeatOfWire(g_netShared.mySeat); }
const char *Side() { return !g_netShared.Active() ? "solo" : g_netShared.Host() ? "host" : "guest"; }

std::string SeatName(int seat)
{
    if ( seat < 0 || seat >= NetSeats::kSeats )
        return std::string();
    return g_netShared.table.slots[seat].name;
}

float HeadingOfRobo(const NC_STACK_yparobo *r)
{
    return HeadingOf(r->_rotation.m20, r->_rotation.m22);
}

const char *TakeName(int t)
{
    static const char *n[] = {"taken", "another seat holds the helm", "old", "too fast", "no seat"};
    return t >= 0 && t < 5 ? n[t] : "?";
}

void Busy(NC_STACK_ypaworld *yw, int helmSeat)
{
    // at most every 3 s, only while someone else turns it
    const uint32_t now = Wall();
    if ( helmSeat < 0 || helmSeat == MySeat() || (s_busyNoticeMs && now - s_busyNoticeMs < 3000) )
        return;
    s_busyNoticeMs = now;
    CoopChat::MissionNotice(fmt::sprintf(Locale::Text::Advanced(Locale::ADV_TURN_BUSY), SeatName(helmSeat)));
    (void)yw;
}

// A station made before its heading was set (a loaded game) has its guns as built: they are turned to the heading
// once, the way its turns would have turned them. True for a station not seen before (a new mission or a load).
bool AlignGuns(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r)
{
    const bool same = s_alignedGid == r->_gid && s_alignedRobo == r && yw->_timeStamp >= s_alignedStamp;
    s_alignedStamp = yw->_timeStamp;
    if ( same )
        return false;
    s_alignedGid = r->_gid;
    s_alignedRobo = r;
    std::vector<World::TVhclProto> &protos = yw->GetVhclProtos();
    if ( r->_vehicleID < 0 || (size_t)r->_vehicleID >= protos.size() || !protos[r->_vehicleID].RoboProto )
        return true;
    const std::vector<World::TRoboGun> &built = protos[r->_vehicleID].RoboProto->guns;
    std::vector<World::TRoboGun> &guns = r->GetGuns();
    const float h = HeadingOfRobo(r);
    const mat3x3 turn(vec3d::OY(1.0), h, MAT_FLAG_INV_SIN);
    int set = 0;
    for ( size_t i = 0; i < guns.size() && i < built.size(); i++ )
    {
        const vec3d want = turn.Transform(built[i].dir);
        if ( (want - guns[i].dir).length() < 0.001 )
            continue;
        guns[i].dir = want;
        if ( NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(guns[i].gun_obj) )
            g->ypagun_func128(want, false);
        set++;
    }
    if ( set )
    {
        printf("[TURN] %s: %d gun(s) of the station set to its heading %.4f\n", Side(), set, h);
        fflush(stdout);
    }
    return true;
}

// ---- the network ----
void SendState(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r, int seat, const char *why)
{
    State s;
    s.seq = ++s_stateSeq;
    s.heading = HeadingOfRobo(r);
    s.rate = s_rate;
    s.helm = s_helm.seat >= 0 ? (uint8_t)s_helm.seat : kNoSeat;
    s.hostMs = yw->_timeStamp;
    uint8_t b[kStateBytes];
    EncodeState(s, b);
    // a turn's states may be lost (the next one follows soon); the state at rest and a joiner's go reliably
    const bool reliable = s_rate == 0.0f || seat >= 0;
    if ( seat >= 0 )
        CoopControl::SendToSeat(yw, seat, kStateKind, b, kStateBytes, true);
    else
        CoopControl::SendToActive(yw, kStateKind, b, kStateBytes, reliable);
    yw->_netDriver->FlushBroadcastBuffer();
    (void)why;
}

// a guest in the station: its seat is in the mission and drives nothing (the host's view of who drives what)
bool InStation(int seat)
{
    const SharedPlay::Occupancy o = SharedPlay::Drivers();
    const uint8_t wire = NetSeats::WireSeat(seat);
    for ( int i = 0; i < o.count; i++ )
        if ( o.who[i].seat == wire )
            return false;
    return true;
}

bool OnInput(const CoopControl::Inbound &in)
{
    StationTurn::Input m;
    if ( !s_inMission || s_mission != ON || !g_netShared.Host() || !DecodeInput(in.msg.payload, in.msg.payloadBytes, &m) )
        return true;
    if ( in.seat <= NetSeats::kHostSeat || in.seat >= NetSeats::kSeats )
        return true;
    const NetSeats::Slot &s = g_netShared.table.slots[in.seat];
    if ( s.state != NetSeats::MISSION || s.provisional || s.generation != in.binding.generation || !InStation(in.seat) )
    {
        s_refused[Helm::NO_SEAT]++;
        return true;
    }
    const Helm::Take t = s_helm.Offer(in.seat, m.seq, m.steer / 100.0f, in.yw->_timeStamp);
    if ( t == Helm::TAKEN )
        s_taken++;
    else
    {
        s_refused[t]++;
        // a flood is cut without a word; the rest once a second at most
        if ( t != Helm::TOO_FAST && t != Helm::STALE )
        {
            static uint32_t lastLog = 0;
            if ( Wall() - lastLog > 1000 )
            {
                lastLog = Wall();
                printf("[TURN] t=%u host: seat %d steer %d not used: %s\n", in.yw->_timeStamp, in.seat, (int)m.steer, TakeName(t));
                fflush(stdout);
            }
        }
    }
    return true;
}

bool OnState(const CoopControl::Inbound &in)
{
    State m;
    if ( !s_inMission || s_mission != ON || g_netShared.Host() || !DecodeState(in.msg.payload, in.msg.payloadBytes, &m) )
        return true;
    s_follow.Take(m, Wall());
    return true;
}

void SendInput(NC_STACK_ypaworld *yw, float steer)
{
    // on a change at once, while held every kInputSendMs, and once more when let go
    const int8_t b = SteerByte(steer);
    const uint32_t now = Wall();
    if ( b == s_sentSteer && (b == 0 || now - s_sentMs < kInputSendMs) )
        return;
    if ( now - s_sentMs < kInputGapMs )
        return;
    StationTurn::Input in;
    in.seq = ++s_inputSeq;
    in.steer = b;
    uint8_t p[kInputBytes];
    EncodeInput(in, p);
    CoopControl::SendToHost(yw, kInputKind, p, kInputBytes, b == 0);
    yw->_netDriver->FlushBroadcastBuffer();
    s_sentSteer = b;
    s_sentMs = now;
}

// ---- test aids ----
#ifdef UA_TEST_HOOKS
// UA_TURN_TEST="<game s>:<step>;..." in a mission with turning in force:
//   steer <v> <s>   steer v (-1 left .. 1 right) for s seconds, as the steer input would (a guest from the station)
//   flood <n>       a guest: n turn messages at once (the host keeps one per kInputGapMs)
//   log             the heading now
// Every seat logs its heading once a second while it changes and every 5 s at rest.
struct TestStep
{
    int at = 0;
    std::string cmd;
    float a = 0.0f, b = 0.0f;
    bool done = false;
};
std::vector<TestStep> s_test;
bool s_testRead = false;
uint32_t s_t0 = 0;
bool s_t0Set = false;
float s_testSteer = 0.0f;
uint32_t s_testUntil = 0;

void TestRead()
{
    s_testRead = true;
    const char *e = getenv("UA_TURN_TEST");
    if ( !e )
        return;
    std::string all = std::string(e) + ";", item;
    for ( char ch : all )
    {
        if ( ch != ';' )
        {
            item += ch;
            continue;
        }
        const size_t colon = item.find(':');
        if ( colon != std::string::npos )
        {
            TestStep t;
            t.at = atoi(item.c_str());
            char cmd[16] = {0};
            sscanf(item.c_str() + colon + 1, "%15s %f %f", cmd, &t.a, &t.b);
            t.cmd = cmd;
            s_test.push_back(t);
        }
        item.clear();
    }
}

void TestFrame(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r)
{
    if ( !s_testRead )
        TestRead();
    if ( !s_t0Set )
    {
        s_t0 = yw->_timeStamp;
        s_t0Set = true;
    }
    const int sec = (int)((yw->_timeStamp - s_t0) / 1000);
    for ( TestStep &t : s_test )
    {
        if ( t.done || sec < t.at )
            continue;
        t.done = true;
        if ( t.cmd == "steer" )
        {
            s_testSteer = t.a < -1.0f ? -1.0f : t.a > 1.0f ? 1.0f : t.a;
            s_testUntil = yw->_timeStamp + (uint32_t)(t.b * 1000.0f);
            printf("[TURN] t=%u %s: test steer %.2f for %.1f s from heading %.4f\n", yw->_timeStamp, Side(), s_testSteer, t.b, HeadingOfRobo(r));
        }
        else if ( t.cmd == "flood" && g_netShared.Guest() )
        {
            for ( int i = 0; i < (int)t.a; i++ )
            {
                StationTurn::Input in;
                in.seq = ++s_inputSeq;
                in.steer = 50;
                uint8_t p[kInputBytes];
                EncodeInput(in, p);
                CoopControl::SendToHost(yw, kInputKind, p, kInputBytes, true);
            }
            yw->_netDriver->FlushBroadcastBuffer();
            printf("[TURN] t=%u guest: test flood of %d turn messages\n", yw->_timeStamp, (int)t.a);
        }
        else if ( t.cmd == "log" )
            printf("[TURN] t=%u %s: heading %.4f\n", yw->_timeStamp, Side(), HeadingOfRobo(r));
        fflush(stdout);
    }
    if ( s_testUntil && yw->_timeStamp >= s_testUntil )
    {
        s_testUntil = 0;
        s_testSteer = 0.0f;
        printf("[TURN] t=%u %s: test steer released at heading %.4f\n", yw->_timeStamp, Side(), HeadingOfRobo(r));
        fflush(stdout);
    }
}

float TestSteer(float steer)
{
    return s_testUntil ? s_testSteer : steer;
}
#endif

void HeadingLog(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r, bool moving)
{
#ifdef UA_TEST_HOOKS
    static float last = 0.0f;
    const uint32_t now = yw->_timeStamp;
    if ( s_logMs && now - s_logMs < (moving ? 1000u : 5000u) )
        return;
    const float h = HeadingOfRobo(r);
    if ( s_logMs && !moving && std::fabs(Delta(last, h)) < 1e-5f && now - s_logMs < 5000u )
        return;
    last = h;
    s_logMs = now ? now : 1;
    printf("[TURN] t=%u %s: heading %.4f rate %.4f helm %d\n", now, Side(), h, g_netShared.Guest() ? s_follow.last.rate : s_rate,
           g_netShared.Guest() ? (s_follow.last.helm == kNoSeat ? -1 : (int)s_follow.last.helm) : s_helm.seat);
    fflush(stdout);
#else
    (void)yw;
    (void)r;
    (void)moving;
#endif
}

void ClearMission()
{
    s_helm.Clear();
    s_sender.Clear();
    s_follow.Clear();
    s_rate = 0.0f;
    s_alignedGid = 0;
    s_alignedRobo = nullptr;
    s_alignedStamp = 0;
    s_sentSteer = 0;
    s_sentMs = 0;
    s_lastWall = 0;
    s_logMs = 0;
    s_taken = 0;
    for ( int &n : s_refused )
        n = 0;
#ifdef UA_TEST_HOOKS
    s_t0Set = false;
    s_testUntil = 0;
    for ( TestStep &t : s_test )
        t.done = false;
#endif
}
} // namespace

// ---- the session ----
void SessionReset()
{
    s_host = OFF;
    s_mission = OFF;
    s_inMission = false;
}

uint8_t HostMode()
{
    return s_host;
}

bool HostSet(uint8_t mode, const char *why)
{
    if ( !g_netShared.Host() || !ValidMode(mode) )
        return false;
    if ( s_inMission )
    {
        printf("host: station turning %s asked during the mission (%s): refused, the mission keeps %s\n", Name(mode), why, Name(s_mission));
        return false;
    }
    if ( mode == s_host )
        return false;
    s_host = mode;
    printf("host: station turning %s (%s)\n", Name(mode), why);
    fflush(stdout);
    return true;
}

uint8_t Shown()
{
    if ( s_inMission )
        return s_mission;
    if ( g_netShared.Guest() && CoopManifestNet::GuestHeldId() )
        return CoopManifestNet::GuestHeld().turning;
    return s_host;
}

bool ShownKnown()
{
    if ( s_inMission || !g_netShared.Guest() )
        return true;
    return CoopManifestNet::GuestHeldId() != 0 && !CoopManifestNet::GuestNewerAnnounced();
}

std::string ModeText(int mode)
{
    return Locale::Text::Advanced(mode == ON ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF);
}

std::string PanelLine()
{
    if ( !g_netShared.Active() || !ShownKnown() )
        return std::string();
    return fmt::sprintf(Locale::Text::Advanced(Locale::ADV_TURN_LINE), ModeText(Shown()));
}

// ---- a mission ----
void MissionStart(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    ClearMission();
    s_inMission = true;
    s_announced = false;
    if ( g_netShared.Host() )
        s_mission = CoopManifestNet::HostCurrent() ? CoopManifestNet::HostCurrentTurning() : s_host;
    else
        s_mission = CoopManifestNet::GuestHeldId() ? CoopManifestNet::GuestHeld().turning : (uint8_t)OFF;
    printf("[TURN] %s: the mission's station turning is %s (seat %d)\n", Side(), Name(s_mission), MySeat());
    fflush(stdout);
    (void)yw;
}

void MissionStop(NC_STACK_ypaworld *yw)
{
    if ( !s_inMission )
        return;
    if ( s_mission == ON )
    {
        if ( g_netShared.Host() )
            printf("[TURN] host: mission over: %d turn message(s) used, not used: helm held %d, old %d, too fast %d, not in the "
                   "station %d\n",
                   s_taken, s_refused[Helm::HELD_BY_OTHER], s_refused[Helm::STALE], s_refused[Helm::TOO_FAST], s_refused[Helm::NO_SEAT]);
        else
            printf("[TURN] guest: mission over: %u turn message(s) sent, last state %u\n", s_inputSeq, s_follow.have ? s_follow.last.seq : 0);
        fflush(stdout);
    }
    s_inMission = false;
    s_mission = OFF;
    ClearMission();
    (void)yw;
}

bool InForce(const NC_STACK_ypaworld *yw)
{
    if ( !yw )
        return false;
    if ( s_inMission )
        return s_mission == ON;
    // single player only: never in versus, and never in a shared game before its mission started
    return g_solo && !yw->_isNetGame && !g_netShared.Active();
}

// ---- the station's update ----
bool TakeSteer(NC_STACK_yparobo *robo, float steer)
{
    if ( !robo || !InForce(robo->getBACT_pWorld()) || g_netShared.Guest() || robo != robo->getBACT_pWorld()->_userRobo )
        return false;
#ifdef UA_TEST_HOOKS
    steer = TestSteer(steer);
#endif
    if ( std::fabs(steer) < 0.001f )
        steer = 0.0f;
    const Helm::Take t = s_helm.Offer(NetSeats::kHostSeat, 0, steer, robo->getBACT_pWorld()->_timeStamp);
    if ( t == Helm::HELD_BY_OTHER )
        Busy(robo->getBACT_pWorld(), s_helm.seat);
    return true;
}

void Update(NC_STACK_yparobo *robo, update_msg *arg)
{
    if ( !robo || !arg || !InForce(robo->getBACT_pWorld()) || g_netShared.Guest() )
        return;
    NC_STACK_ypaworld *yw = robo->getBACT_pWorld();
    if ( robo != yw->_userRobo || robo->_status == BACT_STATUS_DEAD )
        return;
    if ( AlignGuns(yw, robo) )
    {
        // a turn under way belongs to the station before
        s_helm.Clear();
        s_rate = 0.0f;
        s_logMs = 0;
    }
    const uint32_t now = yw->_timeStamp;
    const int me = NetSeats::kHostSeat;   // (single player: the same seat)
    // the host's own steer counts only while it looks from the station (its player update offers it every frame)
    bool inStation = robo->getBACT_inputting();
#ifdef UA_TEST_HOOKS
    TestFrame(yw, robo);
    if ( s_testUntil && !inStation )
    {
        s_helm.Offer(me, 0, s_testSteer, now);
        inStation = true;
    }
#endif
    if ( !inStation && s_helm.steer[me] != 0.0f )
        s_helm.Offer(me, 0, 0.0f, now);
    const float dt = arg->frameTime / 1000.0f;
    const float steer = s_helm.Steer(now);
    s_rate = NextRate(s_rate, steer, robo->_maxrot, dt);
    if ( s_rate != 0.0f && dt > 0.0f )
    {
        robo->HelmTurn(s_rate * dt);
        if ( StationFlightGame::Flown(robo) )
            robo->_roboColls.field_0 = 0.0;   // (the collision push that undoes a turn does not run once it has flown)
    }
    HeadingLog(yw, robo, s_rate != 0.0f);
    if ( !g_netShared.Active() )
        return;
    const uint8_t helm = s_helm.seat >= 0 ? (uint8_t)s_helm.seat : kNoSeat;
    if ( s_sender.Due(s_rate != 0.0f, helm, now) )
    {
        SendState(yw, robo, -1, "due");
        s_sender.Sent(s_rate != 0.0f, helm, now);
    }
}

// ---- a guest ----
bool GuestFrame(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r, float steer, bool viewing)
{
    if ( !yw || !r || !g_netShared.Guest() || !InForce(yw) || r->_status == BACT_STATUS_DEAD )
        return false;
    const uint32_t now = Wall();
    const float dt = s_lastWall ? (now - s_lastWall) / 1000.0f : 0.0f;
    s_lastWall = now;
#ifdef UA_TEST_HOOKS
    TestFrame(yw, r);
    steer = TestSteer(steer);
    if ( s_testUntil )
        viewing = true;
#endif
    // the host's heading, eased; the world's own update of the station (its coarse network heading) is replaced
    if ( s_follow.have )
    {
        const float h0 = HeadingOfRobo(r);
        const float h = s_follow.Step(h0, now, dt > 0.1f ? 0.1f : dt);
        const float d = Delta(h0, h);
        if ( d != 0.0f )
        {
            r->_rotation = mat3x3::RotateY(d) * r->_rotation;
            if ( r->_status_flg & BACT_STFLAG_SCALE )
                r->_tForm.SclRot = r->_rotation.Transpose() * mat3x3::Scale(r->_scale);
            else
                r->_tForm.SclRot = r->_rotation.Transpose();
        }
        HeadingLog(yw, r, s_follow.last.rate != 0.0f);
    }
    if ( !viewing )
    {
        if ( s_sentSteer != 0 )
            SendInput(yw, 0.0f);
        return false;
    }
    if ( std::fabs(steer) < 0.001f )
        steer = 0.0f;
    SendInput(yw, steer);
    if ( steer != 0.0f && s_follow.have && s_follow.last.helm != kNoSeat && (int)s_follow.last.helm != MySeat() )
        Busy(yw, s_follow.last.helm);
    return true;
}

// ---- the network ----
void RegisterKinds()
{
    static bool done = false;
    if ( done )
        return;
    done = true;
    NetMsgCheck::ControlKind k;
    k.kind = kInputKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kInputBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_GUEST_TO_HOST;
    k.missionBound = true;
    k.reliable = false;   // a held steer is sent again soon; a let go goes reliably
    k.name = "station turn input";
    if ( !CoopControl::Register(k, OnInput) )
        printf("[TURN] the station turn input control kind %d could not be registered\n", (int)kInputKind);
    k = NetMsgCheck::ControlKind();
    k.kind = kStateKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kStateBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = false;   // the states of a turn are unreliable, the one at rest reliable
    k.name = "station turn state";
    if ( !CoopControl::Register(k, OnState) )
        printf("[TURN] the station turn state control kind %d could not be registered\n", (int)kStateKind);
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !s_inMission || s_mission != ON )
        return;
    if ( !s_announced )
    {
        s_announced = true;
        CoopChat::MissionNotice(fmt::sprintf(Locale::Text::Advanced(Locale::ADV_TURN_MISSION), ModeText(s_mission)));
    }
    (void)yw;
}

void HostJoinCommitted(NC_STACK_ypaworld *yw, int seat)
{
    if ( !s_inMission || s_mission != ON || !g_netShared.Host() || !yw )
        return;
    NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( r )
        SendState(yw, r, seat, "its join");
}

void SeatGone(int seat)
{
    s_helm.Forget(seat);
}

} // namespace StationTurnGame
