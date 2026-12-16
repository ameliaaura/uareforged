// 2026-12-06: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: direct hits
// between player-driven units of a co-op side spared. See src/coop_combat.h for what is done differently and why.
#include "coop_combat.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "includes.h"
#include "coop_chat.h"
#include "coop_control.h"
#include "coop_page.h"
#include "coop_diag.h"
#include "fmtlib/printf.h"
#include "kill_credit_hooks.h"
#include "locale/locale.h"
#include "net_shared.h"
#include "shared_play.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"

namespace CoopCombat
{
namespace
{
void Log(const std::string &s)
{
    printf("[FF] %s\n", s.c_str());
    fflush(stdout);
}

bool s_registered = false;
HostValue s_host;
GuestCopy s_guest;
bool s_inMission = false;
bool s_announced = false;         // the mission's value was said over the game here
uint32_t s_hostStart = 0;         // the host: the start its value was fixed for
// the host: what each seat was last sent (its binding, revision, stage and start), so a new seat and every change reach
// it once (reliable; a start's value again every second until answered), and what each seat answered
uint32_t s_sentGen[NetSeats::kSeats] = {0};
uint32_t s_sentRev[NetSeats::kSeats] = {0};
uint8_t s_sentStage[NetSeats::kSeats] = {0};
uint32_t s_sentStart[NetSeats::kSeats] = {0};
uint32_t s_sentWall[NetSeats::kSeats] = {0};
uint32_t s_ackGen[NetSeats::kSeats] = {0};
uint32_t s_ackRev[NetSeats::kSeats] = {0};
uint32_t s_ackStart[NetSeats::kSeats] = {0};
uint32_t s_spared = 0, s_playerHits = 0;
uint32_t s_lateRefused = 0;
uint32_t s_ackWaitLogged = 0;

// the mission's value over the game, once per mission, only once it is the host's value for this start (or the mission
// state of a running mission joined)
void Announce()
{
    if ( s_announced || !s_inMission )
        return;
    bool fixed = false;
    const int v = Shown(&fixed);
    if ( !fixed )
        return;
    s_announced = true;
    CoopChat::MissionNotice(fmt::sprintf(Locale::Text::Advanced(Locale::ADV_FF_MISSION),
                                         Locale::Text::Advanced(v == FF_ON ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF)));
}

void SendAck(NC_STACK_ypaworld *yw, uint32_t revision, uint32_t start)
{
    uint8_t b[kAckBytes];
    EncodeAck(revision, start, b);
    CoopControl::SendToHost(yw, CK_COMBAT_ACK, b, (uint16_t)kAckBytes, true);
}

uint32_t s_answeredStart = 0;     // a guest: the start whose value it answered (once per start)
void AnswerStart(NC_STACK_ypaworld *yw, bool again = false)
{
    if ( !s_guest.staged.revision || s_guest.staged.start != g_netShared.startId || (!again && s_answeredStart == g_netShared.startId) )
        return;
    s_answeredStart = g_netShared.startId;
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_FF_NOANSWER=1 (a guest): it never answers a start's value (the host's load deadline releases it)
    if ( getenv("UA_TEST_FF_NOANSWER") )
    {
        Log(fmt::sprintf("test: guest: no answer for start %08x (as if every answer were lost)", g_netShared.startId));
        return;
    }
#endif
    SendAck(yw, s_guest.staged.revision, s_guest.staged.start);
    Log(fmt::sprintf("guest: answered the host's direct friendly fire for start %08x (the start its LOAD named)", g_netShared.startId));
}

bool OnOption(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.seat != NetSeats::kHostSeat )
        return false;
    Option o;
    // a start's value names the start's level: it must be the envelope's (the session's) level too
    if ( !DecodeOption(in.msg.payload, in.msg.payloadBytes, &o) ||
         (o.stage == STAGE_START && (o.level != in.msg.level || (int)o.level != g_netShared.level)) )
    {
        Log("guest: an option message that does not fit was dropped");
        CoopDiag::Event(CoopDiag::EV_FF_BAD);
        return false;
    }
    const GuestCopy::Take t = s_guest.Offer(o, s_inMission, g_netShared.startId, (uint32_t)g_netShared.level);
    if ( t == GuestCopy::T_FIXED )
    {
        s_lateRefused++;
        CoopDiag::Event(CoopDiag::EV_FF_LATE, o.ff, (int32_t)o.revision);
    }
    else if ( t == GuestCopy::T_TAKEN || t == GuestCopy::T_STAGED || t == GuestCopy::T_FIXED_NOW )
        CoopDiag::Event(CoopDiag::EV_FF_TAKEN, o.ff, o.stage);
    // the host is told the start's value this computer holds, only for the start its accepted LOAD named (the host's
    // start waits for it); a value for a start not loaded yet is answered once that LOAD is accepted (GuestFrame). A
    // lobby value is not answered: the READY that follows (the newer selection the host sends with it) says it
    if ( o.stage == STAGE_START && (t == GuestCopy::T_STAGED || t == GuestCopy::T_FIXED_NOW || t == GuestCopy::T_SAME) &&
         o.start == g_netShared.startId )
        AnswerStart(in.yw, true);   // (the host sends it again while it has no answer: answered again)
    if ( t == GuestCopy::T_FIXED_NOW )
        Announce();
    if ( t != GuestCopy::T_SAME )
        Log(fmt::sprintf("guest: the host's direct friendly fire %s (revision %u, %s): %s; shown now: %s%s", FFName(o.ff), o.revision,
                         o.stage == STAGE_START ? fmt::sprintf("for start %08x", o.start).c_str() : "lobby", GuestCopy::TakeName(t),
                         FFName(s_guest.Shown()), s_guest.fixed ? " (fixed)" : ""));
    return true;
}

bool OnAck(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    uint32_t rev = 0, start = 0;
    if ( !DecodeAck(in.msg.payload, in.msg.payloadBytes, &rev, &start) )
        return false;
    // only an answer for the current start, its revision and the seat's current binding counts (a repeat from an
    // earlier start or binding never replaces it)
    if ( !s_host.fixed || start != s_host.start || rev != s_host.revision ||
         in.binding.generation != g_netShared.table.slots[in.seat].generation )
    {
        Log(fmt::sprintf("host: seat %d's answer for start %08x (revision %u) is not for the current start %08x (revision %u): ignored",
                         in.seat, start, rev, s_host.fixed ? s_host.start : 0, s_host.revision));
        return true;
    }
    s_ackGen[in.seat] = in.binding.generation;
    s_ackRev[in.seat] = rev;
    s_ackStart[in.seat] = start;
    Log(fmt::sprintf("host: seat %d holds direct friendly fire for start %08x (revision %u)", in.seat, start, rev));
    return true;
}

void SendTo(NC_STACK_ypaworld *yw, int seat)
{
    uint8_t b[kOptionBytes];
    const Option o = s_host.Message();
    EncodeOption(o, b);
    if ( CoopControl::SendToSeat(yw, seat, CK_COMBAT_OPTION, b, (uint16_t)kOptionBytes, true) )
    {
        s_sentGen[seat] = g_netShared.table.slots[seat].generation;
        s_sentRev[seat] = o.revision;
        s_sentStage[seat] = o.stage;
        s_sentStart[seat] = o.start;
        s_sentWall[seat] = SDL_GetTicks();
        Log(fmt::sprintf("host: direct friendly fire %s (revision %u, %s) to seat %d", FFName(o.ff), o.revision,
                         o.stage == STAGE_START ? fmt::sprintf("for start %08x, level %u", o.start, o.level).c_str() : "lobby", seat));
    }
}

// the unit a seat drives on the host now (seat 0: the host player's own vehicle), nullptr = none
NC_STACK_ypabact *DrivenBy(NC_STACK_ypaworld *yw, int seat)
{
    if ( seat == NetSeats::kHostSeat )
        return (yw->_userUnit && yw->_userUnit != yw->_userRobo) ? yw->_userUnit : nullptr;
    const uint8_t w = NetSeats::WireSeat(seat);
    return (w >= 1 && w <= SharedPlay::kLeaseSeats) ? SharedPlay::g_copies[w] : nullptr;
}

#ifdef UA_TEST_HOOKS
// test aid UA_TEST_FF (the host): "set on|off" in the lobby (the page's own call), and in the mission, at mission
// seconds: "<s>:hit missile|mgun <shooter seat> <victim seat|squad>" (one direct hit of 30 energy through the same calls
// a projectile's or the machine gun's hit makes: the rule, the kill credit's scope, the damage), "<s>:kill missile|mgun
// <a> <b>" (such hits until the victim dies or one is spared; victim "enemy": the enemy vehicle nearest the shooter), "<s>:blast <a> <b>" (the sled blast's damage call on the
// victim, an explosion), "<s>:sector <a> <b>" (a sector hit at the victim's place, as a projectile's detonation makes),
// "<s>:late" (the host sends every guest the other value as a newer lobby revision, and tries to change its own value)
struct TestItem
{
    int at = 0;            // mission seconds (-1: the lobby)
    int lobbyAt = 0;       // the lobby: wall seconds after the lobby's first frame ("L<s>:<cmd>")
    std::string cmd;
};
uint32_t s_testLobbyT0 = 0;
std::vector<TestItem> s_test;
size_t s_testNext = 0;
bool s_testRead = false;
int s_testT0 = -1;

void TestRead()
{
    if ( s_testRead )
        return;
    s_testRead = true;
    const char *e = getenv("UA_TEST_FF");
    if ( !e )
        return;
    std::string all = std::string(e) + ";", item;
    for ( char c : all )
    {
        if ( c != ';' )
        {
            item += c;
            continue;
        }
        const size_t colon = item.find(':');
        TestItem t;
        if ( colon != std::string::npos && item[0] == 'L' )
        {
            t.at = -1;
            t.lobbyAt = atoi(item.c_str() + 1);
            t.cmd = item.substr(colon + 1);
        }
        else if ( colon != std::string::npos && item.compare(0, colon, "set") != 0 )
        {
            t.at = atoi(item.c_str());
            t.cmd = item.substr(colon + 1);
        }
        else
        {
            t.at = -1;   // the lobby
            t.cmd = item;
        }
        if ( !t.cmd.empty() )
            s_test.push_back(t);
        item.clear();
    }
    Log(fmt::sprintf("test: %zu scripted items", s_test.size()));
}

NC_STACK_ypabact *TestUnit(NC_STACK_ypaworld *yw, const std::string &w)
{
    if ( w == "squad" )
    {
        // a unit of the shared station nobody drives
        if ( yw->_userRobo )
            for ( NC_STACK_ypabact *c : yw->_userRobo->_kidList )
            {
                if ( c->_status == BACT_STATUS_DEAD || c->_status == BACT_STATUS_CREATE || c == yw->_userUnit || SharedPlay::DrivenByGuest(c) )
                    continue;
                return c;
            }
        return nullptr;
    }
    if ( w == "station" )
        return yw->_userRobo;
    const int seat = atoi(w.c_str());
    return NetSeats::Valid(seat) ? DrivenBy(yw, seat) : nullptr;
}

// the enemy vehicle nearest to a seat's unit (no stations, no guns): scripted runs need kills a player is credited with
NC_STACK_ypabact *NearestEnemy(NC_STACK_ypaworld *yw, NC_STACK_ypabact *from)
{
    NC_STACK_ypabact *best = nullptr;
    float bd = 1e30f;
    if ( !from || !yw->_userRobo )
        return nullptr;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        if ( r->_owner == yw->_userRobo->_owner || r->_owner == 0 )
            continue;
        for ( NC_STACK_ypabact *c : r->_kidList )
            if ( c->_bact_type != BACT_TYPES_GUN && c->_status != BACT_STATUS_DEAD && c->_status != BACT_STATUS_CREATE &&
                 !(c->_status_flg & BACT_STFLAG_DEATH1) && (c->_position - from->_position).length() < bd )
            {
                bd = (c->_position - from->_position).length();
                best = c;
            }
    }
    return best;
}

void TestRun(NC_STACK_ypaworld *yw, const std::string &line)
{
    std::vector<std::string> w;
    {
        std::string cur;
        for ( char c : line + " " )
            if ( c == ' ' )
            {
                if ( !cur.empty() )
                    w.push_back(cur);
                cur.clear();
            }
            else
                cur += c;
    }
    if ( w.empty() )
        return;
    const int now = (int)yw->_timeStamp;
    if ( w[0] == "set" && w.size() >= 2 )
    {
        const bool ok = HostSet(yw, w[1] == "on" ? FF_ON : FF_OFF);
        Log(fmt::sprintf("test: host sets direct friendly fire %s: %s", w[1].c_str(), ok ? "done" : "refused"));
        return;
    }
    if ( w[0] == "late" )
    {
        Option o = s_host.Message();
        o.revision = o.revision + 100;
        o.ff = o.ff == FF_ON ? FF_OFF : FF_ON;
        o.stage = STAGE_LOBBY;
        o.level = 0;
        o.start = 0;
        uint8_t b[kOptionBytes];
        EncodeOption(o, b);
        const int n = CoopControl::SendToGuests(yw, CK_COMBAT_OPTION, b, (uint16_t)kOptionBytes, true);
        Log(fmt::sprintf("test: t=%d host sends a late option message (direct friendly fire %s, revision %u) to %d guest(s)", now,
                         FFName(o.ff), o.revision, n));
        const bool ok = HostSet(yw, o.ff);
        Log(fmt::sprintf("test: t=%d host tries to change its own value during the mission: %s; the mission's value stays %s", now,
                         ok ? "changed" : "refused", FFName(s_host.Deciding())));
        return;
    }
    const bool shot = w[0] == "hit" || w[0] == "kill";
    if ( w.size() < (shot ? 4u : 3u) )
        return;
    NC_STACK_ypabact *a = TestUnit(yw, w[shot ? 2 : 1]);
    NC_STACK_ypabact *v = shot && w[3] == "enemy" ? NearestEnemy(yw, a) : TestUnit(yw, w[shot ? 3 : 2]);
    if ( !a || !v )
    {
        Log(fmt::sprintf("test: t=%d %s: no such unit (%s)", now, line.c_str(), !a ? "shooter" : "victim"));
        return;
    }
    const int before = v->_energy;
    if ( shot )
    {
        const bool mgun = w[1] == "mgun";
        const uint8_t kk = mgun ? KillCredit::K_MGUN : KillCredit::K_PROJECTILE;
        int hits = 0, spared = 0;
        for ( int i = 0; i < (w[0] == "kill" ? 200 : 1); i++ )
        {
            if ( v->_status == BACT_STATUS_DEAD )
                break;
            const KillCredit::Origin o = KillCredit::ShotOrigin(a, kk);
            hits++;
            if ( SpareHit(yw, a, v, o, mgun ? HIT_MGUN : HIT_PROJECTILE) )
            {
                spared++;
                break;
            }
            bact_arg84 h;
            h.energy = w[0] == "kill" ? -std::max(400, v->_energy_max / 6) : -30;
            h.unit = a;
            KillCredit::ShotScope shot(o, v);
            v->ModifyEnergy(&h);
        }
        Log(fmt::sprintf("test: t=%d %s: 0x%08x -> 0x%08x, %d hit(s), %d spared, energy %d -> %d%s", now, line.c_str(), a->_gid, v->_gid,
                         hits, spared, before, v->_energy, v->_status == BACT_STATUS_DEAD ? " (destroyed)" : ""));
    }
    else if ( w[0] == "blast" )
    {
        const KillCredit::Origin o = KillCredit::ShotOrigin(a, KillCredit::K_BLAST);
        bact_arg84 h;
        h.energy = -30;
        h.unit = a;
        KillCredit::ShotScope shot(o, v);
        v->ModifyEnergy(&h);
        Log(fmt::sprintf("test: t=%d %s: the blast's damage call 0x%08x -> 0x%08x, energy %d -> %d", now, line.c_str(), a->_gid, v->_gid,
                         before, v->_energy));
    }
    else if ( w[0] == "sector" )
    {
        yw_arg129 s;
        s.pos = v->_position;
        s.field_10 = 300;
        s.unit = a;
        a->ChangeSectorEnergy(&s);
        Log(fmt::sprintf("test: t=%d %s: a sector hit at 0x%08x's place by 0x%08x, its energy %d -> %d", now, line.c_str(), v->_gid,
                         a->_gid, before, v->_energy));
    }
}

void TestFrame(NC_STACK_ypaworld *yw, bool mission)
{
    TestRead();
    if ( s_test.empty() || !g_netShared.Host() )
        return;
    if ( !mission )
    {
        // the lobby items in order, each once its time since the lobby's first frame has come
        if ( !s_testLobbyT0 )
            s_testLobbyT0 = SDL_GetTicks() ? SDL_GetTicks() : 1;
        while ( s_testNext < s_test.size() && s_test[s_testNext].at < 0 &&
                SDL_GetTicks() - s_testLobbyT0 >= (uint32_t)s_test[s_testNext].lobbyAt * 1000u )
            TestRun(yw, s_test[s_testNext++].cmd);
        return;
    }
    if ( s_testT0 < 0 )
        s_testT0 = (int)yw->_timeStamp;
    while ( s_testNext < s_test.size() && s_test[s_testNext].at >= 0 && (int)yw->_timeStamp - s_testT0 >= s_test[s_testNext].at * 1000 )
        TestRun(yw, s_test[s_testNext++].cmd);
}
#endif
} // namespace

void RegisterKinds()
{
    if ( s_registered )
        return;
    s_registered = true;
    NetMsgCheck::ControlKind k;
    k.kind = CK_COMBAT_OPTION;
    k.version = 2;
    k.minPayload = k.maxPayload = (uint16_t)kOptionBytes;
    k.phases = NetMsgCheck::PB_ANY;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.reliable = true;
    k.name = "combat option";
    if ( !CoopControl::Register(k, OnOption) )
        Log("the combat option kind could not be registered");
    k = NetMsgCheck::ControlKind();
    k.kind = CK_COMBAT_ACK;
    k.version = 1;
    k.minPayload = k.maxPayload = (uint16_t)kAckBytes;
    k.phases = NetMsgCheck::PB_ANY | NetMsgCheck::PB_JOINING;
    k.direction = NetMsgCheck::DIR_GUEST_TO_HOST;
    k.reliable = true;
    k.name = "combat option answer";
    if ( !CoopControl::Register(k, OnAck) )
        Log("the combat option answer kind could not be registered");
}

bool HostSet(NC_STACK_ypaworld *yw, int ff)
{
    if ( !g_netShared.Host() )
        return false;
    const uint8_t was = s_host.lobby;
    if ( !s_host.Set(ff) )
    {
        Log(fmt::sprintf("host: direct friendly fire stays %s: %s", FFName(s_host.Deciding()), s_host.fixed ? "a start is made" : "not a value"));
        return false;
    }
    if ( was != s_host.lobby )
    {
        Log(fmt::sprintf("host: direct friendly fire %s (revision %u)", FFName(s_host.lobby), s_host.revision));
        CoopDiag::Event(CoopDiag::EV_FF_SET, s_host.lobby, (int32_t)s_host.revision);
        // the value first, then (on the same ordered channel) the newer selection that asks every guest for READY again:
        // one change takes READY back once, and a READY given after it was given with the new value in hand
        Frame(yw);
        CoopPage::HostReadyInvalidate(yw);
    }
    return true;
}

int Shown(bool *fixed)
{
    if ( g_netShared.Guest() )
    {
        if ( fixed )
            *fixed = s_guest.fixed;
        return s_guest.Shown();
    }
    if ( fixed )
        *fixed = s_host.fixed;
    return s_host.Deciding();
}

void Frame(NC_STACK_ypaworld *yw)
{
#ifdef UA_TEST_HOOKS
    TestFrame(yw, s_inMission);
#endif
    if ( !g_netShared.Host() )
    {
        // a guest: the value for the start its accepted LOAD named, answered once that LOAD is here
        if ( g_netShared.Guest() && g_netShared.startId )
            AnswerStart(yw);
        return;
    }
    // a start made (its id exists before LOAD): the value is fixed for it now; a start given up before its mission, back
    // in the lobby: the lobby's value again
    if ( g_netShared.startId && g_netShared.startId != s_hostStart && !s_inMission && g_netShared.level > 0 )
    {
        s_hostStart = g_netShared.startId;
        s_host.Fix((uint32_t)g_netShared.level, s_hostStart);
        Log(fmt::sprintf("host: start %08x (level %d) made: direct friendly fire %s fixed for it", s_hostStart, g_netShared.level,
                         FFName(s_host.mission)));
        CoopDiag::Event(CoopDiag::EV_FF_FIXED, s_host.mission, g_netShared.level);
    }
    else if ( s_host.fixed && !s_inMission && CoopPage::InLobbyStage() )
    {
        s_host.Release();
        Log("host: back in the lobby without the mission: direct friendly fire is the lobby's again");
    }
    const Option o = s_host.Message();
    const uint32_t now = SDL_GetTicks();
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[s];
        if ( sl.state == NetSeats::FREE || sl.state == NetSeats::LEAVING || !sl.conn || !sl.generation )
            continue;
        const bool same = s_sentGen[s] == sl.generation && s_sentRev[s] == o.revision && s_sentStage[s] == o.stage &&
                          s_sentStart[s] == o.start;
        // a start's value goes again every second to a seat that has not answered for it
        const bool unanswered = o.stage == STAGE_START && !(s_ackGen[s] == sl.generation && s_ackStart[s] == o.start) &&
                                now - s_sentWall[s] >= 1000;
        if ( same && !unanswered )
            continue;
        SendTo(yw, s);
    }
}

void HostStartPrepare(NC_STACK_ypaworld *yw)
{
    if ( g_netShared.Host() )
        Frame(yw);   // a start just made: fixed and sent in this very frame
}

bool HostSeatConfirmed(const NetSeats::Binding &b)
{
    if ( !g_netShared.Host() )
        return true;
    const int seat = g_netShared.table.SeatOfBinding(b);
    if ( !NetSeats::GuestSeat(seat) )
        return true;
    const bool ok = s_host.fixed && s_ackGen[seat] == b.generation && s_ackStart[seat] == s_host.start && s_ackRev[seat] == s_host.revision;
    if ( !ok && s_ackWaitLogged != s_host.start )
    {
        s_ackWaitLogged = s_host.start;
        Log(fmt::sprintf("host: the start waits for seat %d's answer for start %08x's direct friendly fire (the load deadline applies)",
                         seat, s_host.start));
    }
    return ok;
}

void MissionStarted(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    s_inMission = true;
    s_announced = false;
    s_spared = s_playerHits = s_lateRefused = 0;
    const uint32_t level = (uint32_t)std::max(1, (int)yw->_levelInfo.LevelID);
    if ( g_netShared.Host() )
    {
        if ( !s_host.fixed || s_host.start != g_netShared.startId )
        {
            s_hostStart = g_netShared.startId;
            s_host.Fix(level, s_hostStart);
        }
        Log(fmt::sprintf("host: mission %u (start %08x) starts with direct friendly fire %s (fixed)", level, s_host.start,
                         FFName(s_host.mission)));
    }
    else
    {
        s_guest.Fix(g_netShared.startId, (uint32_t)g_netShared.level);
        Log(fmt::sprintf("guest: mission %u (start %08x) starts; direct friendly fire %s", level, g_netShared.startId,
                         s_guest.fixed ? (std::string("for this start: ") + FFName(s_guest.Shown())).c_str()
                                       : "not known for this start yet (nothing said until it is)"));
        if ( s_guest.fixed )
            CoopDiag::Event(CoopDiag::EV_FF_FIXED, s_guest.Shown(), (int32_t)level);
    }
    Announce();
}

void MissionStopped(NC_STACK_ypaworld *yw)
{
    (void)yw;
    if ( !s_inMission )
        return;
    s_inMission = false;
    s_announced = false;
    s_host.Release();
    s_guest.Release();
    Log(fmt::sprintf("mission over: %u direct hit(s) spared, %u direct hit(s) between players did damage, %u late option message(s) refused",
                     s_spared, s_playerHits, s_lateRefused));
#ifdef UA_TEST_HOOKS
    s_testT0 = -1;
#endif
}

void SessionEnd()
{
    s_host = HostValue();
    s_guest = GuestCopy();
    s_inMission = false;
    s_hostStart = s_ackWaitLogged = s_answeredStart = 0;
    s_announced = false;
    for ( int s = 0; s < NetSeats::kSeats; s++ )
    {
        s_sentGen[s] = s_sentRev[s] = s_sentStart[s] = s_sentWall[s] = 0;
        s_sentStage[s] = 0;
        s_ackGen[s] = s_ackRev[s] = s_ackStart[s] = 0;
    }
}

bool SpareHit(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *shooter, const NC_STACK_ypabact *victim, const KillCredit::Origin &o,
              uint8_t kind)
{
    if ( !g_netShared.Host() || !s_inMission || !yw || !victim )
        return false;
    Hit h;
    h.shared = true;
    h.setting = s_host.Deciding();
    h.kind = kind;
    h.shooterPlayer = o.cls == KillCredit::C_PLAYER;
    h.victimDriven = (victim->_oflags & BACT_OFLAG_USERINPT) != 0 || SharedPlay::DrivenByGuest(victim);
    h.victimStation = victim->_bact_type == BACT_TYPES_ROBO;
    h.sameSide = yw->_userRobo && victim->_owner == yw->_userRobo->_owner;
    h.self = shooter == victim;
    const Verdict v = Decide(h);
    if ( h.shooterPlayer && h.victimDriven && h.sameSide && !h.victimStation && !h.self )
    {
        if ( v == V_SPARED )
        {
            s_spared++;
            CoopDiag::Event(CoopDiag::EV_FF_SPARED, kind, o.slot);
        }
        else
            s_playerHits++;
#ifdef UA_TEST_HOOKS
        Log(fmt::sprintf("host: t=%d a %s hit from seat %d's shot on 0x%08x (driven by a player): %s", (int)yw->_timeStamp,
                         kind == HIT_MGUN ? "machine gun" : "projectile", (int)o.slot, victim->_gid,
                         v == V_SPARED ? "spared (direct friendly fire off)" : "damage (direct friendly fire on)"));
#endif
    }
    return v == V_SPARED;
}

uint32_t Spared() { return s_spared; }
uint32_t PlayerHits() { return s_playerHits; }

std::vector<uint8_t> JoinCapture(NC_STACK_ypaworld *yw)
{
    (void)yw;
    std::vector<uint8_t> b(kExtBytes);
    EncodeExt(s_host.Deciding(), s_host.revision, b.data());
    Log(fmt::sprintf("host: the mission state carries direct friendly fire %s (revision %u)", FFName(s_host.Deciding()), s_host.revision));
    return b;
}

bool JoinCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    (void)yw;
    uint8_t ff;
    uint32_t rev;
    return DecodeExt(p, n, &ff, &rev);
}

void JoinApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    uint8_t ff;
    uint32_t rev;
    if ( !DecodeExt(p, n, &ff, &rev) )
        return;
    s_guest.FixFrom(ff, rev, (uint32_t)g_netShared.level, g_netShared.startId);
    Log(fmt::sprintf("guest: joined a running mission: direct friendly fire %s (revision %u), fixed for it", FFName(ff), rev));
    CoopDiag::Event(CoopDiag::EV_FF_FIXED, ff, 0);
    Announce();   // (said now if this computer's mission began already; else at its start)
}

} // namespace CoopCombat
