// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (see
// src/coop_tactical.h for what, and how this differs).
//
// The engine side of src/coop_tactical.h: the host's presence snapshots, station gauges and station messages, and a
// guest's use of them. Everything here is inert outside a shared-station mission (g_on is false there).
#include "coop_tactical.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cmath>
#include <cstdlib>

#include "coop_control.h"
#include "coop_flow_net.h"
#include "fmtlib/printf.h"
#include "net_msgcheck.h"
#include "net_seats.h"
#include "remote_orders.h"
#include "shared_play.h"
#include "yw.h"
#include "yw_net.h"
#include "ypabact.h"
#include "yparobo.h"
#ifdef UA_VR_ENABLED
#include "vr/vr_radio.h"
#endif

namespace CoopTactical
{
bool g_on = false;
const NC_STACK_ypabact *g_guestStation = nullptr;
const NC_STACK_ypabact *g_hostStation = nullptr;
uint32_t g_flashUntil = 0;
bool g_voiceWatch = false;
bool g_shown = false;
uint32_t g_drawKey = 0;

namespace
{
NC_STACK_ypaworld *s_yw = nullptr;
Model s_model;
uint32_t s_rosterRev = 0;          // the table's revision the model was built with

// host
Presence s_sent;                   // the last snapshot sent (its revision is the current one)
uint32_t s_presRevision = 0;
uint32_t s_presLastSend = 0;
bool s_presEverSent = false;
uint32_t s_stationSeq = 0;
uint32_t s_stationLastSend = 0;
bool s_stationEverSent = false;
uint32_t s_hitSerial = 0;
StationState s_lastSentState;      // the host's last station state sent (for a late joiner)
uint32_t s_hitSent = 0;
uint32_t s_logSeq = 0;
LogHistory s_history;              // the host's recent station messages (asked again by a guest, given to a late joiner)
uint32_t s_askHeard[kSeats] = {0}; // the host: wall ms of each seat's last ask (one a fifth of a second at most)

// guest
StationInbox s_station;
LogStream s_log;
int s_logShown = 0, s_logDropped = 0, s_logLate = 0;
uint32_t s_voiceSeq = 0;           // the relayed message whose voice call is being watched (logged with it)
bool s_voiceCalled = false;
VoiceTrack s_voice;                // the unit a relayed voice speaks for (resolved by id each frame, never kept as a pointer)
bool s_relayedVoice = false;       // a relayed voice was started and may still be speaking
FillBanks s_fill;                  // this guest's clicked fill banks until the host shows them
uint32_t s_lastAsk = 0;            // wall ms of this guest's last ask for missing station messages
constexpr int kReplayPerFrame = 4; // station messages shown per frame at most (a burst is spread over frames)
bool s_held = false;               // the shared pause holds the mission (src/coop_flow_net.h Held)
uint32_t s_holdFrom = 0;           // wall ms it began
bool s_resend = false;             // the host: presence and gauges again at once (the hold ended)

uint32_t Wall() { return SDL_GetTicks(); }
#ifdef UA_TEST_HOOKS
void TestGauges(NC_STACK_ypaworld *yw, const char *why);
#endif

NC_STACK_yparobo *Station(NC_STACK_ypaworld *yw)
{
    return yw ? dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo) : nullptr;
}

void Roster(RosterSeat out[kSeats])
{
    for ( int s = 0; s < kSeats; s++ )
    {
        const NetSeats::Slot &g = g_netShared.table.slots[s];
        out[s] = RosterSeat();
        out[s].present = g.Bound() && g.state != NetSeats::JOINING;
        out[s].generation = g.generation;
        out[s].name = g.name;
    }
}

// a unit of any station's tree by id (nullptr: not on this machine); unlike the network's own lookup a miss here is
// no fault (the unit may have died meanwhile) and asks for nothing
NC_STACK_ypabact *FindUnit(NC_STACK_ypaworld *yw, uint32_t gid)
{
    if ( !yw || !gid )
        return nullptr;
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
    {
        if ( robo->_gid == gid )
            return robo;
        for ( NC_STACK_ypabact *c : robo->_kidList )
        {
            if ( c->_gid == gid )
                return c;
            for ( NC_STACK_ypabact *k : c->_kidList )
                if ( k->_gid == gid )
                    return k;
        }
    }
    return nullptr;
}

// after any change of the model: the hot draw sites test g_shown; the map's redraw key follows g_drawKey
void ModelChanged()
{
    g_shown = g_on && s_model.shown > 0;
    g_drawKey = s_model.changes;
}

const char *FlagText(uint8_t f) { return (f & PRES_GUN) ? "gun" : (f & PRES_STATION) ? "station" : (f & PRES_WAITING) ? "waiting" : "unit"; }

void LogModel(const char *who)
{
#ifndef UA_TEST_HOOKS
    (void)who;
    return;
#endif
    std::string t;
    for ( int s = 0; s < kSeats; s++ )
    {
        const Seen &x = s_model.seat[s];
        if ( !x.on )
            continue;
        t += fmt::sprintf(" seat %d %s (%s) %s 0x%08x colour %d,%d,%d;", s, x.name, FlagText(x.flags),
                          x.drivenGid ? "drives" : (x.flags & PRES_WAITING) ? "no place" : "looks from", x.drivenGid ? x.drivenGid : x.viewGid, x.colour.r, x.colour.g, x.colour.b);
    }
    printf("[TAC] t=%u %s: players shown (revision %u):%s\n", s_yw ? s_yw->_timeStamp : 0, who, s_model.last.revision,
           t.empty() ? " none" : t.c_str());
    fflush(stdout);
}

// ---- host: who is where ----
// every seat in the mission: what its player drives (the live leases and the host's own unit: SharedPlay::Drivers),
// else the station it looks from
Presence HostPresence(NC_STACK_ypaworld *yw)
{
    Presence p;
    const SharedPlay::Occupancy o = SharedPlay::Drivers();
    const uint32_t station = yw->_userRobo ? yw->_userRobo->_gid : 0;
    for ( int s = 0; s < kSeats; s++ )
    {
        const NetSeats::Slot &g = g_netShared.table.slots[s];
        if ( s != NetSeats::kHostSeat && g.state != NetSeats::MISSION )
            continue;
        if ( !g.Bound() || !g.generation )
            continue;
        PresenceEntry e;
        e.seat = (uint8_t)s;
        e.generation = g.generation;
        // a guest not heard from for the game's waiting time: no place (it may be gone; its seat stays until it is)
        if ( s != NetSeats::kHostSeat && (uint32_t)(Wall() - g.lastHeardWall) > kWaitingMs )
        {
            e.flags = PRES_WAITING;
            p.Add(e);
            continue;
        }
        const uint8_t wire = NetSeats::WireSeat(s);
        for ( int i = 0; i < o.count; i++ )
            if ( o.who[i].seat == wire )
            {
                e.drivenGid = o.who[i].unit;
                e.viewGid = o.who[i].unit;
                e.flags = o.who[i].kind == SharedPlay::OK_GUN ? PRES_GUN : 0;
            }
        if ( !e.drivenGid )
        {
            if ( !station )
                continue;
            e.viewGid = station;
            e.flags = PRES_STATION;
        }
        p.Add(e);
    }
    return p;
}

void HostSendPresence(NC_STACK_ypaworld *yw, uint32_t now)
{
    Presence p = HostPresence(yw);
    const bool changed = !s_presEverSent || !p.SameAs(s_sent);
    if ( !changed && (uint32_t)(now - s_presLastSend) < kPresenceRepeatMs )
        return;
    if ( changed )
        s_presRevision = s_presRevision + 1 ? s_presRevision + 1 : 1;
    p.revision = s_presRevision;
    s_sent = p;
    s_presEverSent = true;
    s_presLastSend = now;
    uint8_t b[kPresenceMax];
    const uint16_t n = EncodePresence(p, b);
    CoopControl::SendToActive(yw, kPresenceKind, b, n, changed);   // the players in the mission (no joiner yet)
    RosterSeat r[kSeats];
    Roster(r);
    s_model.Apply(p, r, now);   // the host shows what it sends, through the same model
    s_rosterRev = g_netShared.table.revision;
    ModelChanged();
    if ( changed )
        LogModel("host");
}

// ---- host: the station's gauges ----
StationState SampleStation(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r);
void HostSendStation(NC_STACK_ypaworld *yw, uint32_t now)
{
    NC_STACK_yparobo *r = Station(yw);
    if ( !r || r->_energy_max <= 0 )
        return;
    const bool hit = s_hitSerial != s_hitSent;
    if ( s_stationEverSent && !hit && (uint32_t)(now - s_stationLastSend) < kStationRepeatMs )
        return;
    if ( hit && s_stationEverSent && (uint32_t)(now - s_stationLastSend) < 100 )
        return;   // hits come in bursts: at most ten states a second
    const StationState s = SampleStation(yw, r);
    uint8_t b[kStationBytes];
    EncodeStation(s, b);
    CoopControl::SendToActive(yw, kStationKind, b, kStationBytes, false);   // the players in the mission (no joiner yet)
    s_lastSentState = s;
#ifdef UA_TEST_HOOKS
    if ( s.seq % 20 == 0 || hit )
    {
        printf("[TAC] t=%u host: station state %u sent: energy %d/%d vehicle %d beam %d reload %d fill %d load %d loss %d hit %u\n",
               yw->_timeStamp, s.seq, s.energy, s.maxEnergy, s.vehiclePool, s.beamPool, s.reloadPS, s.fill, s.loadFlags, s.lossFlags, s.hitSerial);
        fflush(stdout);
    }
#endif
    s_stationEverSent = true;
    s_stationLastSend = now;
    s_hitSent = s_hitSerial;
}

// the station's state now, with the next number
StationState SampleStation(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r)
{
    StationState s;
    s.seq = ++s_stationSeq ? s_stationSeq : ++s_stationSeq;
    s.stationGid = r->_gid;
    s.hostTick = yw->_timeStamp;
    s.maxEnergy = r->_energy_max;
    s.energy = Clamp(r->_energy, 0, s.maxEnergy);
    s.vehiclePool = Clamp(r->getROBO_battVehicle(), 0, s.maxEnergy);
    s.beamPool = Clamp(r->getROBO_battBeam(), 0, s.maxEnergy);
    s.reloadPS = Clamp(r->getROBO_absReload(), 0, kMaxReload);
    s.hitSerial = s_hitSerial;
    s.fill = (uint8_t)(r->getROBO_fillMode() & kFillBits);
    s.loadFlags = (uint8_t)(r->getROBO_loadFlags() & kBankBits);
    s.lossFlags = (uint8_t)(r->getROBO_lossFlags() & kBankBits & ~s.loadFlags);
    return s;
}

// ---- guest: messages ----
bool OnPresence(const CoopControl::Inbound &in)
{
    if ( !g_on || !g_netShared.Guest() || !in.msg.mission || in.msg.mission != SharedPlay::MissionNumber() )
        return false;
    Presence p;
    if ( !DecodePresence(in.msg.payload, in.msg.payloadBytes, &p) )
        return false;
    RosterSeat r[kSeats];
    Roster(r);
    if ( s_model.Apply(p, r, Wall()) )
    {
        s_rosterRev = g_netShared.table.revision;
        ModelChanged();
        LogModel("guest");
    }
    return true;
}

bool OnStation(const CoopControl::Inbound &in)
{
    if ( !g_on || !g_netShared.Guest() || !in.msg.mission || in.msg.mission != SharedPlay::MissionNumber() )
        return false;
    StationState s;
    if ( !DecodeStation(in.msg.payload, in.msg.payloadBytes, &s) )
        return false;
    NC_STACK_yparobo *r = Station(in.yw);
    if ( !r || r->_gid != s.stationGid )
        return true;   // heard; not this guest's station (nothing changes)
    const bool first = !s_station.have;
    if ( !s_station.Take(s, Wall()) )
        return true;   // older or repeated: heard, nothing changes
    s_log.NoteTick(s.hostTick);
    s_fill.Reflect(s.fill, Wall());
    g_flashUntil = s_station.flashUntil;
#ifdef UA_TEST_HOOKS
    if ( s.seq % 20 == 0 )
        TestGauges(in.yw, fmt::sprintf("host state %u applied", s.seq).c_str());
    if ( first || s_station.Flash(Wall()) )
    {
        printf("[TAC] t=%u guest: station state %u (host time %u): energy %d/%d vehicle %d beam %d reload %d fill %d load %d loss %d hit %u%s\n",
               in.yw->_timeStamp, s.seq, s.hostTick, s.energy, s.maxEnergy, s.vehiclePool, s.beamPool, s.reloadPS, s.fill, s.loadFlags,
               s.lossFlags, s.hitSerial, s_station.Flash(Wall()) ? " (hit: flash)" : "");
        fflush(stdout);
    }
#else
    (void)first;
#endif
    return true;
}

// one station message, in order: shown and spoken as this machine's own station message would be (its text in this
// machine's language, its voice from this machine's speech files; the host's repetition filter already passed it).
// A quiet one (late, or arrived during a shared hold) only goes into the message log, as text.
void ShowEvent(NC_STACK_ypaworld *yw, const StationEvent &e, bool late)
{
    NC_STACK_yparobo *r = Station(yw);
    if ( !r || r->_gid != e.stationGid )
        return;
    robo_arg134 a;
    a.unit = FindUnit(yw, e.unitGid);   // gone or never known here: the message speaks for the station
    a.field_4 = e.id;
    a.field_8 = e.arg[0];
    a.field_C = e.arg[1];
    a.field_10 = e.arg[2];
    a.field_14 = e.priority;
    s_logShown++;
    s_logLate += late ? 1 : 0;
#ifdef UA_TEST_HOOKS
    printf("[TAC] t=%u guest: station message %u (id %d, priority %d, unit 0x%08x%s, host time %u) shown here%s\n", yw->_timeStamp, e.seq,
           (int)e.id, (int)e.priority, e.unitGid, (e.unitGid && !a.unit) ? " not here" : "", e.hostTick, late ? " (late: log only)" : "");
#endif
    g_voiceWatch = !late;
    s_voiceSeq = e.seq;
    s_voiceCalled = false;
    r->ShowStationMessage(&a, late);
    g_voiceWatch = false;
    if ( s_voiceCalled )
    {
        s_voice.gid = (a.unit && a.unit != r) ? a.unit->_gid : 0;   // the voice's unit, by id from now on
        s_relayedVoice = true;
    }
#ifdef UA_TEST_HOOKS
    else if ( !late )
        printf("[TAC] t=%u guest: station message %u voice: none (no voice for this message, or a higher one is speaking)\n", yw->_timeStamp,
               e.seq);
    fflush(stdout);
#endif
}

// THE way station messages are shown: in order, at most `budget` (an overfull store: `force` passes its gap)
void Drain(NC_STACK_ypaworld *yw, int budget, bool force)
{
    StationEvent e;
    bool quiet = false;
    for ( int k = 0; k < budget && s_log.Take(Wall(), &e, &quiet, force); k++ )
        ShowEvent(yw, e, quiet);
}

bool OnLog(const CoopControl::Inbound &in)
{
    if ( !g_on || !g_netShared.Guest() || !in.msg.mission || in.msg.mission != SharedPlay::MissionNumber() )
        return false;
    StationEvent e;
    if ( !DecodeLog(in.msg.payload, in.msg.payloadBytes, &e) )
        return false;
    NC_STACK_yparobo *r = Station(in.yw);
    if ( !r )
        return true;
    // stored first (a message that closes the gap goes in before anything is passed); one that arrives while the
    // shared pause holds (read now, not at the next frame) is text only
    const LogVerdict v = s_log.Put(e, r->_gid, Wall(), CoopFlowNet::Held());
    if ( s_log.Over() )
        Drain(in.yw, 1, true);   // more than the store holds: the oldest gap goes
    if ( v != LV_HELD )
    {
        s_logDropped++;
#ifdef UA_TEST_HOOKS
        printf("[TAC] t=%u guest: station message %u (id %d, host time %u) dropped: %s\n", in.yw->_timeStamp, e.seq, (int)e.id, e.hostTick,
               v == LV_REPEAT ? "a repeat" : "another station");
        fflush(stdout);
#endif
    }
    return true;
}

// a guest: the numbers its stream waits for are asked from the host (its history), soon after the gap is seen and
// then every kAskEveryMs while it lasts (inside the kGapMs wait)
void AskMissing(NC_STACK_ypaworld *yw, uint32_t now)
{
    uint32_t first = 0, last = 0, since = 0;
    if ( !s_log.Missing(&first, &last, &since) || (uint32_t)(now - since) < kAskFirstMs || (uint32_t)(now - s_lastAsk) < kAskEveryMs )
        return;
    s_lastAsk = now;
    uint8_t b[kLogAskBytes];
    EncodeLogAsk(first, last, b);
    CoopControl::SendToHost(yw, kLogAskKind, b, kLogAskBytes, true);
#ifdef UA_TEST_HOOKS
    printf("[TAC] t=%u guest: station messages %u..%u missing: asked again\n", yw->_timeStamp, first, last);
    fflush(stdout);
#endif
}

// the host: a guest misses these numbers: sent again from the history to that guest only
bool OnLogAsk(const CoopControl::Inbound &in)
{
    uint32_t first = 0, last = 0;
    if ( !g_on || !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) || in.msg.mission != SharedPlay::MissionNumber() ||
         !DecodeLogAsk(in.msg.payload, in.msg.payloadBytes, &first, &last) )
        return false;
    const uint32_t now = Wall();
    if ( s_askHeard[in.seat] && (uint32_t)(now - s_askHeard[in.seat]) < 200 )
        return true;   // too soon after this seat's last ask: heard, nothing sent
    s_askHeard[in.seat] = now ? now : 1;
    int n = 0;
    for ( uint32_t q = first;; q++ )
    {
        StationEvent e;
        if ( s_history.Find(q, &e) )
        {
            uint8_t b[kLogBytes];
            EncodeLog(e, b);
            n += CoopControl::SendToSeat(in.yw, in.seat, kLogKind, b, kLogBytes, true) ? 1 : 0;
        }
        if ( q == last )
            break;
    }
#ifdef UA_TEST_HOOKS
    printf("[TAC] t=%u host: seat %d asked again for station messages %u..%u: %d sent\n", in.yw->_timeStamp, in.seat, first, last, n);
    fflush(stdout);
#else
    (void)n;
#endif
    return true;
}

// the speech player goes on from the shared station (its unit is gone or about to be replaced); the VR directional
// radio stops panning to the old reporter's place (its event history for the war table stays)
void MoveVoiceToStation(NC_STACK_ypaworld *yw, const char *why)
{
    if ( yw->_userRobo )
        yw->_voiceMessage.Unit = yw->_userRobo;
    else
        yw->_voiceMessage.Reset();
#ifdef UA_VR_ENABLED
    VRRadio::VoiceDetach();
#endif
    s_voice.Clear();
#ifdef UA_TEST_HOOKS
    printf("[TAC] t=%u guest: %s: the voice goes on from the station\n", yw->_timeStamp, why);
    fflush(stdout);
#else
    (void)why;
#endif
}

// the relayed voice's unit by id: when it is no longer the unit the speech player holds, the voice moves to the station
void CheckVoice(NC_STACK_ypaworld *yw)
{
    if ( s_relayedVoice && yw->_voiceMessage.Priority < 0 )
        s_relayedVoice = false;
    if ( !s_voice.gid )
        return;
    const bool playing = yw->_voiceMessage.Priority >= 0;
    NC_STACK_ypabact *u = playing ? FindUnit(yw, s_voice.gid) : nullptr;
    if ( s_voice.MustMove(playing, u && u == yw->_voiceMessage.Unit) )
        MoveVoiceToStation(yw, "the speaking unit is gone");
}

#ifdef UA_TEST_HOOKS
// ---- test aid: UA_TAC_TEST="<s>:<cmd>;..." (seconds of mission time; "m<N>@<s>:<cmd>" only in the N-th shared
// mission of the run). Host: "hurt <energy>" (an enemy unit hits the station: the real damage path), "msg <id>" (the
// station places that message: the real placeMessage path, its filter included). Everyone: "gauges" (the station's
// values as the panel reads them now). Station states are logged on both sides every 20th number.
struct TestStep
{
    int mission = 0;   // 0: every mission
    bool hold = false; // "hold+<s>": s wall seconds after a shared hold began (the steps then run while held)
    int at = 0;
    std::string cmd, arg;
    bool done = false;
};
std::vector<TestStep> s_test;
bool s_testRead = false;
int s_missions = 0;
uint32_t s_t0 = 0;

void TestRead()
{
    s_testRead = true;
    const char *e = getenv("UA_TAC_TEST");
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
        TestStep t;
        std::string rest = item;
        item.clear();
        if ( rest.size() > 2 && rest[0] == 'm' && rest.find('@') != std::string::npos )
        {
            t.mission = atoi(rest.c_str() + 1);
            rest = rest.substr(rest.find('@') + 1);
        }
        if ( rest.compare(0, 5, "hold+") == 0 )
        {
            t.hold = true;
            rest = rest.substr(5);
        }
        const size_t colon = rest.find(':');
        if ( colon == std::string::npos )
            continue;
        t.at = atoi(rest.c_str());
        std::string c = rest.substr(colon + 1);
        const size_t sp = c.find(' ');
        t.cmd = c.substr(0, sp);
        t.arg = sp == std::string::npos ? "" : c.substr(sp + 1);
        s_test.push_back(t);
    }
}

void TestGauges(NC_STACK_ypaworld *yw, const char *why)
{
    NC_STACK_yparobo *r = Station(yw);
    if ( !r )
        return;
    // what the station panel shows: on a guest the host's state while fresh (GuestGauges), else the world's own values
    GaugeView g;
    const bool host = g_netShared.Guest() && GuestGauges(&g);
    if ( !host )
    {
        g.energy = r->_energy;
        g.maxEnergy = r->_energy_max;
        g.vehiclePool = r->getROBO_battVehicle();
        g.beamPool = r->getROBO_battBeam();
        g.reloadPS = r->getROBO_absReload();
        g.loadFlags = r->getROBO_loadFlags();
        g.lossFlags = r->getROBO_lossFlags();
    }
    const int fill = PanelFill(r->getROBO_fillMode());
    printf("[TAC] t=%u %s: gauges (%s): energy %d/%d vehicle %d beam %d reload %d fill %d load %d loss %d flash %d (panel: %s)\n",
           yw->_timeStamp, g_netShared.Host() ? "host" : "guest", why, g.energy, g.maxEnergy, g.vehiclePool, g.beamPool, g.reloadPS, fill,
           g.loadFlags, g.lossFlags, StationFlash() ? 1 : 0,
           g_netShared.Host() ? "the station's own" : host ? fmt::sprintf("host state %u", s_station.held.seq).c_str() : "the world's own");
    fflush(stdout);
}

void TestFrame(NC_STACK_ypaworld *yw, int holdSecs = -1)
{
    if ( !s_testRead )
        TestRead();
    if ( s_test.empty() )
        return;
    const int t = holdSecs >= 0 ? holdSecs : (int)((yw->_timeStamp - s_t0) / 1000);
    for ( TestStep &st : s_test )
    {
        if ( st.done || st.hold != (holdSecs >= 0) || t < st.at || (st.mission && st.mission != s_missions) )
            continue;
        st.done = true;
        NC_STACK_yparobo *r = Station(yw);
        if ( st.cmd == "gauges" )
            TestGauges(yw, "asked");
        else if ( st.cmd == "hurt" && g_netShared.Host() && r )
        {
            NC_STACK_ypabact *enemy = nullptr;
            for ( NC_STACK_ypabact *robo : yw->_unitsList )
                if ( robo->_owner != r->_owner && robo->_status != BACT_STATUS_DEAD )
                {
                    enemy = robo;
                    for ( NC_STACK_ypabact *c : robo->_kidList )
                        if ( c->_status != BACT_STATUS_DEAD )
                        {
                            enemy = c;
                            break;
                        }
                    break;
                }
            bact_arg84 a;
            a.energy = -atoi(st.arg.c_str());
            a.unit = enemy;
            printf("[TAC] t=%u host: test: the station takes a hit of %d from unit 0x%08x (owner %d)\n", yw->_timeStamp, -a.energy,
                   enemy ? enemy->_gid : 0, enemy ? enemy->_owner : -1);
            fflush(stdout);
            r->ModifyEnergy(&a);
        }
        else if ( st.cmd == "face" && g_netShared.Guest() && SharedPlay::g_leased )
        {
            // this guest's own vehicle turned to face the unit the player in that seat drives (a camera aid)
            const int seat = atoi(st.arg.c_str());
            NC_STACK_ypabact *me = SharedPlay::g_leased, *them = seat >= 0 && seat < kSeats ? FindUnit(yw, s_model.seat[seat].drivenGid) : nullptr;
            if ( them )
            {
                const float dx = them->_position.x - me->_position.x, dz = them->_position.z - me->_position.z;
                const float len = sqrtf(dx * dx + dz * dz);
                float a = atan2f(dx, dz);
                me->_rotation = mat3x3::RotateY(a);
                if ( len > 0 && (me->_rotation.AxisZ().x * dx + me->_rotation.AxisZ().z * dz) / len < 0.9f )
                    me->_rotation = mat3x3::RotateY(-a);
                printf("[TAC] t=%u guest: test: own vehicle turned to face seat %d's unit 0x%08x (%.0f away, facing %.2f)\n", yw->_timeStamp,
                       seat, them->_gid, len, len > 0 ? (me->_rotation.AxisZ().x * dx + me->_rotation.AxisZ().z * dz) / len : 0.0f);
                fflush(stdout);
            }
        }
        else if ( st.cmd == "fill" && g_netShared.Host() && r )
        {
            // the host's own fill click on that bank
            const int bank = atoi(st.arg.c_str());
            r->setROBO_fillMode(r->getROBO_fillMode() ^ bank);
            printf("[TAC] t=%u host: test: fill bank %d toggled: fill now %d\n", yw->_timeStamp, bank, r->getROBO_fillMode());
            fflush(stdout);
        }
        else if ( st.cmd == "fillclick" && g_netShared.Guest() && r )
        {
            // a guest's click on that bank, as the panel's click does it (src/yw_game_ui.cpp): what the screen shows
            // is toggled and sent
            const int bank = atoi(st.arg.c_str());
            const int shown = PanelFill(r->getROBO_fillMode());
            const int want = shown ^ bank;
            RemoteOrders::GuestFill(yw, bank, (want & bank) != 0);
            NoteLocalFill(bank, (want & bank) != 0);
            r->setROBO_fillMode(want);
            printf("[TAC] t=%u guest: test: fill bank %d clicked: the screen showed %d, bank now %s (sent)\n", yw->_timeStamp, bank, shown,
                   (want & bank) ? "on" : "off");
            fflush(stdout);
        }
        else if ( st.cmd == "msg" && g_netShared.Host() && r )
        {
            robo_arg134 a;
            a.unit = r;
            // "msg <id> squad": spoken for the station's first squad leader (a unit the guests' world rebuild replaces)
            if ( st.arg.find("squad") != std::string::npos )
                for ( NC_STACK_ypabact *c : r->_kidList )
                    if ( c->_bact_type != BACT_TYPES_GUN && c->_status != BACT_STATUS_DEAD )
                    {
                        a.unit = c;
                        break;
                    }
            a.field_4 = atoi(st.arg.c_str());
            a.field_8 = 6;   // (13: the attacker's side; other messages: a value their filter compares)
            a.field_C = 0;
            a.field_10 = 0;
            a.field_14 = 99;
            printf("[TAC] t=%u host: test: the station places message %d\n", yw->_timeStamp, a.field_4);
            fflush(stdout);
            r->placeMessage(&a);
        }
    }
}
#endif

void Register()
{
    static bool done = false;
    if ( done )
        return;
    done = true;
    NetMsgCheck::ControlKind k;
    k.kind = kPresenceKind;
    k.version = 1;
    k.minPayload = kPresenceHead;
    k.maxPayload = kPresenceMax;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = true;   // on change; the periodic repeat goes unreliable
    k.name = "presence";
    if ( !CoopControl::Register(k, OnPresence) )
        printf("[TAC] the presence control kind %d could not be registered\n", (int)kPresenceKind);
    k = NetMsgCheck::ControlKind();
    k.kind = kStationKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kStationBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = false;
    k.name = "station state";
    if ( !CoopControl::Register(k, OnStation) )
        printf("[TAC] the station state control kind %d could not be registered\n", (int)kStationKind);
    k = NetMsgCheck::ControlKind();
    k.kind = kLogKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kLogBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = true;
    k.name = "station message";
    if ( !CoopControl::Register(k, OnLog) )
        printf("[TAC] the station message control kind %d could not be registered\n", (int)kLogKind);
    k = NetMsgCheck::ControlKind();
    k.kind = kLogAskKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kLogAskBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_GUEST_TO_HOST;
    k.missionBound = true;
    k.reliable = true;
    k.name = "station message ask";
    if ( !CoopControl::Register(k, OnLogAsk) )
        printf("[TAC] the station message ask control kind %d could not be registered\n", (int)kLogAskKind);
}

void ClearAll()
{
    s_model.Clear();
    s_rosterRev = 0;
    s_sent = Presence();
    s_presRevision = 0;
    s_presLastSend = 0;
    s_presEverSent = false;
    s_stationSeq = 0;
    s_stationLastSend = 0;
    s_stationEverSent = false;
    s_hitSerial = s_hitSent = 0;
    s_lastSentState = StationState();
    s_logSeq = 0;
    s_station.Clear();
    s_log.Clear();
    s_logShown = s_logDropped = s_logLate = 0;
    s_voiceSeq = 0;
    s_voice.Clear();
    s_relayedVoice = false;
    s_fill.Clear();
    s_lastAsk = 0;
    s_history.Clear();
    for ( uint32_t &a : s_askHeard )
        a = 0;
    s_held = false;
    s_holdFrom = 0;
    s_resend = false;
    g_guestStation = g_hostStation = nullptr;
    g_flashUntil = 0;
    g_voiceWatch = false;
    g_shown = false;
    g_drawKey++;
}
} // namespace

namespace
{
// a guest's seats and presence (each frame, and each network frame of a shared hold): a roster change rebuilds the
// shown set from the last snapshot (a player who left goes at once), a silent host lets it expire; missing station
// messages are asked again
void ServiceGuest(NC_STACK_ypaworld *yw, uint32_t now)
{
    if ( g_netShared.table.revision != s_rosterRev )
    {
        RosterSeat r[kSeats];
        Roster(r);
        s_rosterRev = g_netShared.table.revision;
        const int before = s_model.shown;
        s_model.Rebuild(r);
        ModelChanged();
        if ( s_model.last.revision && before != s_model.shown )
            LogModel("guest (roster)");
    }
    if ( s_model.Expire(now, kPresenceExpireMs) )
    {
        ModelChanged();
        LogModel("guest (nothing heard: expired)");
    }
    AskMissing(yw, now);
}
}

void MissionStart(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    Register();
    ClearAll();
    s_yw = yw;
    g_on = true;
#ifdef UA_TEST_HOOKS
    s_missions++;
    s_t0 = yw->_timeStamp;
#endif
    if ( g_netShared.Guest() )
        g_guestStation = yw->_userRobo;
    else
        g_hostStation = yw->_userRobo;
    printf("[TAC] %s: players, station gauges and station messages on (seat %d)\n", g_netShared.Host() ? "host" : "guest", MySeat());
    fflush(stdout);
}

void MissionStop(NC_STACK_ypaworld *yw)
{
    if ( !g_on )
        return;
    if ( g_netShared.Guest() )
        printf("[TAC] guest: mission over: %d station messages shown (%d late: log only), %d repeats dropped, %u numbers passed\n",
               s_logShown, s_logLate, s_logDropped, s_log.passed);
    else
        printf("[TAC] host: mission over: %u station messages sent, %u station states, presence revision %u\n", s_logSeq, s_stationSeq,
               s_presRevision);
    fflush(stdout);
    ClearAll();
    g_on = false;
    s_yw = nullptr;
    (void)yw;
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !g_on )
        return;
    s_yw = yw;
    const uint32_t now = Wall();
#ifdef UA_TEST_HOOKS
    TestFrame(yw);
#endif
    if ( g_netShared.Host() )
    {
        g_hostStation = yw->_userRobo;
        if ( s_resend )
        {
            // the shared hold ended: the current presence and gauges at once
            s_resend = false;
            s_presLastSend = now - kPresenceRepeatMs;
            s_stationLastSend = now - kStationRepeatMs;
        }
        if ( yw->_isNetGameStarted )
        {
            HostSendPresence(yw, now);
            HostSendStation(yw, now);
        }
        return;
    }
    g_guestStation = yw->_userRobo;
    ServiceGuest(yw, now);
    g_flashUntil = s_station.flashUntil;
    Drain(yw, kReplayPerFrame, false);   // the station messages in order, a few per frame
    CheckVoice(yw);
}

const Model &View()
{
    return s_model;
}

int MySeat()
{
    return NetSeats::SeatOfWire(g_netShared.mySeat);
}

void HostStationEvent(NC_STACK_yparobo *robo, const robo_arg134 *arg)
{
    if ( !g_on || !g_netShared.Host() || !s_yw || robo != s_yw->_userRobo || !arg || !LogIdAllowed((uint16_t)arg->field_4) )
        return;
    StationEvent e;
    e.seq = ++s_logSeq ? s_logSeq : ++s_logSeq;
    e.hostTick = s_yw->_timeStamp;
    e.stationGid = robo->_gid;
    e.unitGid = arg->unit ? arg->unit->_gid : 0;
    e.id = (uint16_t)arg->field_4;
    e.priority = (uint8_t)Clamp(arg->field_14, 0, kMaxPriority);
    e.arg[0] = arg->field_8;
    e.arg[1] = arg->field_C;
    e.arg[2] = arg->field_10;
    s_history.Add(e);
    uint8_t b[kLogBytes];
    EncodeLog(e, b);
    // the guests playing now (a guest that misses one asks again from the history)
    int n = 0;
    for ( int s = 1; s < kSeats; s++ )
        if ( g_netShared.table.slots[s].state == NetSeats::MISSION && CoopControl::SendToSeat(s_yw, s, kLogKind, b, kLogBytes, true) )
            n++;
#ifdef UA_TEST_HOOKS
    printf("[TAC] t=%u host: station message %u (id %d, priority %d, unit 0x%08x) sent to %d guest(s)\n", s_yw->_timeStamp, e.seq, (int)e.id,
           (int)e.priority, e.unitGid, n);
    fflush(stdout);
#else
    (void)n;
#endif
}

void HostStationHit()
{
    if ( !g_on || !g_netShared.Host() )
        return;
    s_hitSerial++;
    const uint32_t now = Wall();
    // the host's own gauge flashes too (a shared mission only)
    if ( !(g_flashUntil && (int32_t)(g_flashUntil - now) > 0) )
    {
        g_flashUntil = (now + kFlashMs) ? now + kFlashMs : 1;
#ifdef UA_TEST_HOOKS
        printf("[TAC] t=%u host: the station was hit (hit serial %u)\n", s_yw ? s_yw->_timeStamp : 0, s_hitSerial);
        fflush(stdout);
#endif
    }
}

void NoteHold(NC_STACK_ypaworld *yw, bool held)
{
    if ( !g_on )
        return;
    const uint32_t now = Wall();
    if ( held && !s_held )
    {
        s_held = true;
        s_holdFrom = now;
        s_station.Hold(now);   // what the panel shows now stays through the hold
    }
    else if ( !held && s_held )
    {
        s_held = false;
        // presence counts from now; the host sends presence and gauges again at once; what still waits in the order
        // store is text only (no burst of old speech), shown in order through the normal drain
        if ( s_model.heardMs )
            s_model.heardMs = now;
        s_station.Resume(now);
        s_resend = g_netShared.Host();
        s_log.MarkQuiet();
#ifdef UA_TEST_HOOKS
        printf("[TAC] t=%u %s: the shared hold ended after %u ms: presence kept, gauges as latched%s, %d waiting message(s) quiet\n",
               yw ? yw->_timeStamp : 0, g_netShared.Host() ? "host" : "guest", now - s_holdFrom, g_netShared.Host() ? ", both sent again" : "",
               s_log.count);
        fflush(stdout);
#endif
    }
    if ( !held || !yw )
        return;
#ifdef UA_TEST_HOOKS
    TestFrame(yw, (int)((now - s_holdFrom) / 1000));
#endif
    // held: the seats are still served (a player who leaves goes from every display; the host marks a silent one as
    // waiting), locations from the frozen world; station messages that arrive are shown as text in order
    if ( g_netShared.Host() )
    {
        if ( yw->_isNetGameStarted )
            HostSendPresence(yw, now);
    }
    else
    {
        ServiceGuest(yw, now);
        Drain(yw, kReplayPerFrame, false);
    }
}

void EndOfMission(NC_STACK_ypaworld *yw)
{
    // the END was decided (host) or taken (guest): nothing more is received or shown for this start; the seats, names
    // and colours stay with the session's roster. A relayed station voice still speaking stops now.
    if ( g_on && g_netShared.Guest() && yw && s_relayedVoice && yw->_voiceMessage.Priority >= 0 )
    {
        yw->_voiceMessage.Reset();
#ifdef UA_VR_ENABLED
        VRRadio::VoiceDetach();
#endif
    }
    MissionStop(yw);
}

bool StationFlash()
{
    return g_on && g_flashUntil && (int32_t)(g_flashUntil - Wall()) > 0;
}

bool GuestGauges(GaugeView *g)
{
    if ( !g_on || !g_netShared.Guest() || !s_station.Fresh(Wall()) )
        return false;   // (held: what was shown when the hold began)
    const StationState &h = s_station.held;
    g->energy = h.energy;
    g->maxEnergy = h.maxEnergy;
    g->vehiclePool = h.vehiclePool;
    g->beamPool = h.beamPool;
    g->reloadPS = h.reloadPS;
    g->loadFlags = h.loadFlags;
    g->lossFlags = h.lossFlags;
    return true;
}

int PanelFill(int worldFill)
{
    if ( !g_on || !g_netShared.Guest() )
        return worldFill;
    return s_fill.Effective(s_station.held.fill, s_station.Fresh(Wall()), worldFill);
}

void NoteLocalFill(int bank, bool on)
{
    if ( g_on && g_netShared.Guest() && (bank == 1 || bank == 4 || bank == 8) )
        s_fill.Click((uint8_t)bank, on, Wall());
}

void BeforeWorldRefresh(NC_STACK_ypaworld *yw)
{
    if ( !g_on || !yw )
        return;
    // the speech player must not keep a unit of the tree about to be rebuilt: the voice goes on from the station
    if ( yw->_voiceMessage.Priority >= 0 && yw->_voiceMessage.Unit && yw->_voiceMessage.Unit != yw->_userRobo )
        MoveVoiceToStation(yw, "world refresh while a voice plays");
    s_voice.Clear();
    // the gauges show the world's own values until a state sampled after this refresh (the number reached stays)
    s_station.Refresh(Wall());
}

void UnitGone(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u)
{
    if ( !g_on || !yw || !u || yw->_voiceMessage.Unit != u || u == yw->_userRobo )
        return;
    MoveVoiceToStation(yw, "the speaking unit went away");
}

bool HostSnapshot(JoinSnapshot *out)
{
    if ( !g_on || !g_netShared.Host() || !out )
        return false;
    *out = JoinSnapshot();
    out->startId = SharedPlay::MissionNumber();
    out->nextLogSeq = s_logSeq + 1 ? s_logSeq + 1 : 1;
    for ( uint32_t q = s_history.Oldest(); q && s_history.newest && !Newer(q, s_history.newest); q++ )
    {
        StationEvent e;
        if ( s_history.Find(q, &e) && out->historyCount < LogHistory::kKeep )
            out->history[out->historyCount++] = e;
    }
    out->presence = s_sent;
    out->rosterRevision = g_netShared.table.revision;
    out->station = s_lastSentState;
    out->held = s_held;
    return true;
}

namespace
{
uint32_t s_joinFrom = 0;   // the host: the next station message number at the last join's capture
}

std::vector<uint8_t> JoinCapture(NC_STACK_ypaworld *yw)
{
    if ( !g_on || !g_netShared.Host() || !yw )
        return std::vector<uint8_t>();
    const uint32_t now = Wall();
    // the current presence (a new revision when it changed) and a fresh station sample, published to the players too
    {
        Presence p = HostPresence(yw);
        const bool changed = !s_presEverSent || !p.SameAs(s_sent);
        if ( changed )
            s_presRevision = s_presRevision + 1 ? s_presRevision + 1 : 1;
        p.revision = s_presRevision;
        s_sent = p;
        s_presEverSent = true;
        s_presLastSend = now;
        uint8_t b[kPresenceMax];
        const uint16_t n = EncodePresence(p, b);
        CoopControl::SendToActive(yw, kPresenceKind, b, n, true);
    }
    if ( NC_STACK_yparobo *r = Station(yw) )
        if ( r->_energy_max > 0 )
        {
            const StationState s = SampleStation(yw, r);
            uint8_t b[kStationBytes];
            EncodeStation(s, b);
            CoopControl::SendToActive(yw, kStationKind, b, kStationBytes, false);
            s_lastSentState = s;
            s_stationEverSent = true;
            s_stationLastSend = now;
            s_hitSent = s_hitSerial;
        }
    JoinSnapshot j;
    if ( !HostSnapshot(&j) )
        return std::vector<uint8_t>();
    j.held = CoopFlowNet::Held();
    s_joinFrom = j.nextLogSeq;
    printf("[TAC] t=%u host: a joiner's state: presence revision %u (%d players), station state %u (hit %u), %d station messages "
           "kept, the next is %u%s\n", yw->_timeStamp, j.presence.revision, j.presence.count, j.station.seq, j.station.hitSerial,
           j.historyCount, j.nextLogSeq, j.held ? ", held" : "");
    fflush(stdout);
    return EncodeJoin(j);
}

bool JoinCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    JoinSnapshot j;
    if ( !DecodeJoin(p, n, &j) )
        return false;
    const uint32_t station = yw && yw->_userRobo ? yw->_userRobo->_gid : 0;
    if ( j.startId != g_netShared.startId || !station || (j.station.stationGid && j.station.stationGid != station) )
        return false;
    for ( int i = 0; i < j.historyCount; i++ )
        if ( j.history[i].stationGid != station )
            return false;
    return true;
}

void JoinApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    JoinSnapshot j;
    if ( !g_on || !g_netShared.Guest() || !yw || !DecodeJoin(p, n, &j) )
        return;
    const uint32_t now = Wall();
    // the players as the host showed them, joined with this computer's roster (a roster change rebuilds it later)
    if ( j.presence.revision )
    {
        RosterSeat r[kSeats];
        Roster(r);
        s_model.Apply(j.presence, r, now);
        s_rosterRev = g_netShared.table.revision;
        ModelChanged();
        LogModel("guest (joined)");
    }
    // the gauges: the host's sample, its hit number seeded (no flash: only a later hit flashes)
    if ( j.station.stationGid )
    {
        s_station.Take(j.station, now);
        s_station.flashUntil = 0;
        g_flashUntil = 0;
        s_log.NoteTick(j.station.hostTick);
        s_fill.Reflect(j.station.fill, now);
    }
    // the history as text only, in order; the stream goes on at the host's next number (what comes between the capture
    // and this computer's commit is sent to it then, and asked again if lost; a repeat is dropped by number)
    s_log.Clear();
    s_log.next = j.historyCount ? j.history[0].seq : j.nextLogSeq;
    if ( j.station.stationGid )
        s_log.NoteTick(j.station.hostTick);
    for ( int i = 0; i < j.historyCount; i++ )
        s_log.Put(j.history[i], yw->_userRobo ? yw->_userRobo->_gid : 0, now, true);
    // the hold as sampled: the panel keeps what it shows until the resume
    if ( j.held && CoopFlowNet::Held() && !s_held )
    {
        s_held = true;
        s_holdFrom = now;
        s_station.Hold(now);
    }
    printf("[TAC] t=%u guest: joined with presence revision %u, station state %u (hit %u, no flash), %d station messages as text, "
           "next %u%s\n", yw->_timeStamp, j.presence.revision, j.station.seq, j.station.hitSerial, j.historyCount, j.nextLogSeq,
           j.held ? ", held" : "");
    fflush(stdout);
}

void HostJoinCommitted(NC_STACK_ypaworld *yw, int seat)
{
    if ( !g_on || !g_netShared.Host() || !yw || !NetSeats::GuestSeat(seat) )
        return;
    // presence and gauges again at once (the joiner is one of the players now: a new presence revision)
    s_presLastSend = Wall() - kPresenceRepeatMs;
    s_stationLastSend = Wall() - kStationRepeatMs;
    HostSendPresence(yw, Wall());
    HostSendStation(yw, Wall());
    // the station messages placed since the capture, to the joiner only
    int sent = 0;
    if ( s_joinFrom && s_logSeq && !Newer(s_joinFrom, s_logSeq) )
        for ( uint32_t q = s_joinFrom;; q++ )
        {
            StationEvent e;
            if ( s_history.Find(q, &e) )
            {
                uint8_t b[kLogBytes];
                EncodeLog(e, b);
                sent += CoopControl::SendToSeat(yw, seat, kLogKind, b, kLogBytes, true) ? 1 : 0;
            }
            if ( q == s_logSeq )
                break;
        }
    printf("[TAC] t=%u host: seat %d joined: presence revision %u and station state %u sent, %d station messages since the capture "
           "sent to it\n", yw->_timeStamp, seat, s_presRevision, s_stationSeq, sent);
    fflush(stdout);
    s_joinFrom = 0;
}

void NoteVoice(const std::string &file, bool found)
{
    s_voiceCalled = true;
#ifndef UA_TEST_HOOKS
    (void)file;
    (void)found;
    return;
#endif
    printf("[TAC] t=%u guest: station message %u voice: %s %s\n", s_yw ? s_yw->_timeStamp : 0, s_voiceSeq, file.c_str(),
           found ? "started (sound call made)" : "missing: text only");
    fflush(stdout);
}

} // namespace CoopTactical
