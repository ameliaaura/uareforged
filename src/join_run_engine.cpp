// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: joining a running
// shared mission and coming back after a drop (src/join_run.h says what is taken and what is done differently).
#include "join_run_net.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "coop_combat.h"
#include "coop_control.h"
#include "coop_flow.h"
#include "coop_flow_net.h"
#include "coop_save_net.h"
#include "coop_tactical.h"
#include "coop_targets.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "net_msgcheck.h"
#include "net_shared.h"
#include "shared_play.h"
#include "station_flight_game.h"
#include "station_turn_game.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "yparobo.h"
#include "ypagun.h"
#include "windp.h"

extern NetShared::Session g_netShared;   // src/yw_net.cpp

namespace JoinRunNet
{
namespace
{
uint32_t Now() { return SDL_GetTicks(); }

void Log(const std::string &s)
{
    printf("[JOIN] %s\n", s.c_str());
    fflush(stdout);
}

// ---- the join status message (CK_JOIN_STATUS, host -> one guest, 4 bytes): u8 state, u8 0, u16 seconds ----
//   1 waiting for its turn (about `seconds`), 2 receiving its mission state. It only informs the waiting screen: that a
//   start needs a mission state before its BEGIN travels in that start's LOAD (src/join_run.h kLoadLateBit)
enum : uint8_t { CK_JOIN_STATUS = 12 };
enum JoinState : uint8_t { JST_WAITING = 1, JST_RECEIVING = 2 };

// a guest: why this computer refused the host's mission state of this start ("": it did not); the reason goes to the host
// in the transfer's failed answer itself (src/coop_flow.h XferAck::detail)
std::string s_guestRefused;

// ---- the host ----
enum Step { JS_NONE = 0, JS_CHECKING, JS_LOADING, JS_QUEUED, JS_STREAMING, JS_BEGIN };
const char *StepName(int s)
{
    static const char *n[] = {"none", "checking", "loading", "waiting for its turn", "receiving the mission state", "starting"};
    return s >= 0 && s <= JS_BEGIN ? n[s] : "?";
}
struct HostJoin
{
    Step step = JS_NONE;
    NetSeats::Binding b;
    std::string name;
    uint32_t stepWall = 0;      // when this step began
    uint32_t holdWall = 0;      // when its snapshot hold began
    uint32_t beginWall = 0;     // when BEGIN last went to it
    uint32_t statusWall = 0;    // when its waiting status last went out
    uint32_t bytes = 0;
    bool resume = false;        // a guest of the lobby resuming the host's saved game (src/coop_save_net.h)
};
HostJoin s_join[NetSeats::kSeats];
JoinRun::Queue<NetSeats::Binding> s_queue;
int s_serving = NetSeats::kNone;    // the seat that owns the snapshot hold (claimed before any fallible work)
bool s_dropping = false;            // a drop in progress (its seat release calls back into HostSeatGone)
JoinRun::ReturnsT<NetSeats::Binding> s_returns;
JoinRun::HoldBudget s_budget;      // the host's session: kept across restarts and returns
uint32_t s_playWall = 0;            // the last frame counted as play for the budget (0: none)
std::map<std::string, uint32_t> s_failedAt;   // a player whose join failed: when (the retry cooldown, by name)
#ifdef UA_TEST_HOOKS
bool s_slowSeen[NetSeats::kSeats] = {};          // UA_TEST_RESUME_SLOW: a resume's loaded receipt taken later
uint32_t s_slowAt[NetSeats::kSeats] = {};
uint32_t s_slowArgs[NetSeats::kSeats][2] = {};
#endif
bool s_allow = true;                // the host's switch
bool s_inMission = false;
int s_lock = -1;                    // the admission state this module last gave the transport (-1: it gave none)
std::vector<uint64_t> s_allowed;    // the connections the broadcast reaches while a mission runs (the active guests)
bool s_allowOn = false;
std::vector<NetSeats::Binding> s_toLobby;   // joiners taken into the kept lobby at the mission's end (they get the END)
bool s_kindsRegistered = false;

struct TechEvent
{
    int x = 0, y = 0, upgrade = 0, owner = 0;
};
std::vector<TechEvent> s_tech;       // technology taken, in the order taken
bool s_techOverflow = false;
std::map<int, uint16_t> s_startSeq;  // each sector's last start (its build number)

// ---- the extensions (a later part's state) ----
struct Ext
{
    uint16_t id = 0;
    ExtCapture capture = nullptr;
    ExtCheck check = nullptr;
    ExtApply apply = nullptr;
};
std::vector<Ext> s_ext;
const Ext *FindExt(uint16_t id)
{
    for ( const Ext &e : s_ext )
        if ( e.id == id )
            return &e;
    return nullptr;
}

// ---- the guest ----
JoinRunModel s_model;               // the staged and applied model (its session part is installed at the start)
bool s_requireBaseline = false;     // this start's LOAD said it is a late one
bool s_applied = false;             // the world part is in place
uint32_t s_appliedWall = 0;         // ... since (test builds: a late answer to BEGIN)
bool s_committed = false;           // the session part too: the join is complete here
bool s_receiving = false;
uint8_t s_waitState = 0;
uint16_t s_waitSeconds = 0;
int32_t s_timeOrigin = 0;

std::string SeatName(int seat)
{
    if ( !NetSeats::Valid(seat) )
        return "?";
    const std::string &n = g_netShared.table.slots[seat].name;
    return n.empty() ? fmt::sprintf("seat %d", seat + 1) : n;
}

void HostLine(NC_STACK_ypaworld *yw, int textId, const std::string &name)
{
    if ( yw->_isNetGameStarted )
        sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), fmt::sprintf(Locale::Text::Advanced(textId), name));
}

bool MissionEnding(NC_STACK_ypaworld *yw)
{
    return g_netShared.endSent || !(yw->_levelInfo.State == TLevelInfo::STATE_PLAYING || yw->_levelInfo.State == TLevelInfo::STATE_PAUSED);
}

void SendStatus(NC_STACK_ypaworld *yw, const NetSeats::Binding &b, uint8_t state, uint32_t seconds)
{
    uint8_t p[4] = {state, 0, 0, 0};
    JoinRun::PutU16(p + 2, (uint16_t)std::min<uint32_t>(65535, seconds));
    CoopControl::SendToBinding(yw, b, CK_JOIN_STATUS, p, sizeof(p), true);
}

// While a mission is loaded here the host's broadcast reaches exactly the active guests (admitted and counted): a friend
// still joining, and a connection whose join event is not handled yet, get nothing of the world. What was queued for
// everyone before a change goes as it was meant (flushed under the old set first).
void UpdateAllowlist(NC_STACK_ypaworld *yw)
{
    const bool on = g_netShared.Host() && g_netShared.loaded;
    std::vector<uint64_t> ids;
    if ( on )
        for ( int s = 1; s < NetSeats::kSeats; s++ )
        {
            const NetSeats::Slot &g = g_netShared.table.slots[s];
            if ( g.Counted() && g.conn )
                ids.push_back(g.conn);
        }
    if ( on == s_allowOn && ids == s_allowed )
        return;
    if ( yw->_netDriver )
    {
        yw->_netDriver->FlushBroadcastBuffer();
        yw->_netDriver->SetBroadcastAllow(on, ids);
    }
    s_allowOn = on;
    s_allowed = ids;
    std::string t;
    for ( uint64_t c : ids )
        t += fmt::sprintf(" %llx", (unsigned long long)c);
    Log(fmt::sprintf("host: the world's broadcast %s%s", on ? "reaches only:" : "goes to every member again",
                     on ? (t.empty() ? " nobody" : t.c_str()) : ""));
}

// the one cleanup of a join: its queue entry, its transfer, the hold it owns, its reservation of a debriefing row
void EndJoin(NC_STACK_ypaworld *yw, int seat, bool failed)
{
    HostJoin &j = s_join[seat];
    if ( j.step == JS_NONE )
        return;
    s_queue.Remove(j.b);
    if ( failed )
    {
        s_returns.Release(j.b);
        s_failedAt[j.name] = Now();
    }
    if ( s_serving == seat )
    {
        CoopFlowNet::HostStopBaseline(seat);
        s_serving = NetSeats::kNone;
        s_budget.End(Now());
        CoopFlowNet::SetSnapshotHold(yw, false);
    }
    j = HostJoin();
}

// the joiner is dropped with the reason (the others play on; the hold ends if it was this one's)
void Drop(NC_STACK_ypaworld *yw, int seat, uint8_t reason, const std::string &why)
{
    HostJoin &j = s_join[seat];
    if ( j.step == JS_NONE )
        return;
    const std::string name = SeatName(seat);
    Log(fmt::sprintf("host: %s (seat %d) could not join (%s, while %s); the others play on", name, seat, why, StepName(j.step)));
    HostLine(yw, reason == CoopFlow::REL_STATE_REFUSED ? Locale::ADV_JOIN_REFUSED_NOTE : Locale::ADV_JOIN_FAILED_NOTE, name);
    EndJoin(yw, seat, true);
    s_dropping = true;
    CoopFlowNet::ReleaseSeat(yw, seat, reason);   // told why on the disconnect itself; its seat is freed
    s_dropping = false;
    UpdateAllowlist(yw);
}

void SendBegin(NC_STACK_ypaworld *yw, int seat)
{
    uint8_t pl[16] = {0};
    NetSeats::PutU32LE(pl, yw->_userRobo ? yw->_userRobo->_gid : 0);
    pl[4] = (uint8_t)(1u | (1u << seat));
    NetSeats::PutU32LE(pl + 8, g_netShared.startSerial);
    NetSeats::PutU32LE(pl + 12, g_netShared.startId);
    CoopControl::SendToBinding(yw, s_join[seat].b, CoopControl::CK_BEGIN, pl, sizeof(pl), true);
    yw->_netDriver->FlushBroadcastBuffer();
    s_join[seat].beginWall = Now();
}

#ifdef UA_TEST_HOOKS
bool TestFlag(const char *name)
{
    const char *v = getenv("UA_TEST_JOIN_PHASES");
    return v && strstr(v, name);
}
uint32_t s_testRouteEnemy = 0;   // the host: the unit the "route" squad attacks
uint32_t s_testKillAt = 0;       // ... killed at this wall time (UA_TEST_JOIN_KILLTARGET, after a commit)
uint32_t s_testCheckAt = 0;      // a joiner: its attack lines checked at this wall time (UA_TEST_JOIN_TARGETCHECK)
bool s_testSuperKeep = false;    // the host: super item 0 kept armed until the next capture
#endif

// the join commits: counted from now on, a recipient of the world (the broadcast set changes before the hold ends, so
// nothing is sent in between), its debriefing row registered, the drivers and the pause published to it
void Joined(NC_STACK_ypaworld *yw, int seat)
{
    HostJoin &j = s_join[seat];
    const uint32_t took = Now() - j.holdWall;
    const NetSeats::Binding b = j.b;
    // a debriefing row reserved for this binding is used up now; else a player of that name who left meanwhile (its old
    // binding gone by now) gives its row, when no seat holds that number
    uint32_t participant = 0;
    int seatWas = NetSeats::kNone;
    // (a reconnect told apart from its old connection, "NAME.1234", is matched by its first name once that connection
    // is gone: the record exists only then)
    if ( !s_returns.Consume(b) && (s_returns.Reserve(j.name, b, &participant, &seatWas) ||
                                   s_returns.Reserve(JoinRun::TransportBase(j.name), b, &participant, &seatWas)) )
    {
        bool used = false;
        for ( const NetSeats::Slot &o : g_netShared.table.slots )
            used = used || (o.Bound() && o.participant == participant);
        if ( !used )
        {
            g_netShared.table.slots[seat].participant = participant;
            s_returns.Consume(b);
        }
        else
            s_returns.Release(b);
    }
    if ( !g_netShared.table.JoinedLate(seat) )
        return;
    g_netShared.SyncSeats();
    NetShared::Seat &r = g_netShared.seats[NetSeats::WireSeat(seat)];
    r.ready = true;
    r.lastHeard = yw->_updateMessage.gTime;
    r.lastHeardWall = Now();
    const std::string name = SeatName(seat);
    j = HostJoin();
    s_queue.Remove(b);
    UpdateAllowlist(yw);
    CoopFlowNet::NoteRosterNow();             // its row in the tally, at this very commit
    SharedPlay::HostPublishOccupancy(yw);     // a fresh drivers' revision for everyone, the joiner included
    CoopFlowNet::HostSendPauseTo(yw, seat);   // the pause state as it is (a player's pause stays after the hold)
    CoopTactical::HostJoinCommitted(yw, seat);   // fresh presence and gauges; station messages since the capture to it
    CoopTargets::HostJoinCommitted(yw, seat);    // the shared squads' targets and routes at once (src/coop_targets.h)
    StationFlightGame::HostJoinCommitted(yw, seat);   // the station's flight as it is (src/station_flight_game.h)
    StationTurnGame::HostJoinCommitted(yw, seat);     // and its heading (src/station_turn_game.h)
    if ( s_serving == seat )
    {
        s_serving = NetSeats::kNone;
        s_budget.End(Now());
        CoopFlowNet::HostStopBaseline(seat);
        CoopFlowNet::SetSnapshotHold(yw, false);
    }
    HostLine(yw, Locale::ADV_JOIN_JOINED, name);
    Log(fmt::sprintf("host: %s (seat %d) joined the running mission (generation %u, participant %u); the hold lasted %u ms", name,
                     seat, g_netShared.table.slots[seat].generation, g_netShared.table.slots[seat].participant, took));
#ifdef UA_TEST_HOOKS
    if ( TestFlag("endafterack") )
    {
        Log("test: host: the mission ends right after the commit");
        CoopFlowNet::HostReturn(yw);
    }
    // UA_TEST_JOIN_KILLTARGET=<ms>: the unit the "route" squad attacks is destroyed that long after the commit
    if ( const char *k = getenv("UA_TEST_JOIN_KILLTARGET") )
        if ( s_testRouteEnemy )
            s_testKillAt = Now() + (uint32_t)std::max(1, atoi(k));
#endif
}

#ifdef UA_TEST_HOOKS
// UA_TEST_JOIN_BUSY=<ms> on the host: when a joiner reports loaded, things happen and its mission state is taken <ms>
// later; UA_TEST_JOIN_PHASES=<list>: build (a building started next to the station), beam (the station beams two sectors
// away), super (super item 0 armed with 12 s), gate (the first gate opened and the station beamed into it: a departure),
// map (a power station replaced by another building, a sector given to another owner), kickdriver (at the capture a
// driving guest's connection is cut), endafterack / endbeforeack (the host returns everyone to the lobby right after the
// commit / right after the state was staged)
uint32_t s_busyUntil = 0;
void TestBusy(NC_STACK_ypaworld *yw)
{
    const char *v = getenv("UA_TEST_JOIN_BUSY");
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !v || !robo )
        return;
    s_busyUntil = Now() + (uint32_t)std::max(0, atoi(v));
    const bool all = !getenv("UA_TEST_JOIN_PHASES");
    int proto = -1;
    for ( size_t i = 0; i < yw->_buildProtos.size() && proto < 0; i++ )
        if ( yw->_buildProtos[i].ModelID == 1 )
            proto = (int)i;
    const Common::Point at = robo->_cellId;
    bool built = !(all || TestFlag("build")), beamed = !(all || TestFlag("beam"));
    for ( int d = 1; d <= 3 && (!built || !beamed); d++ )
        for ( int dy = -d; dy <= d && (!built || !beamed); dy++ )
            for ( int dx = -d; dx <= d && (!built || !beamed); dx++ )
            {
                const int x = at.x + dx, y = at.y + dy;
                if ( x < 1 || y < 1 || x >= yw->_mapSize.x - 1 || y >= yw->_mapSize.y - 1 )
                    continue;
                cellArea &c = yw->_cells(x, y);
                if ( c.owner != g_netShared.owner || c.PurposeType != cellArea::PT_NONE )
                    continue;
                if ( !built && proto >= 0 && c.unitsList.empty() )
                {
                    ypaworld_arg148 a;
                    a.owner = g_netShared.owner;
                    a.blg_ID = proto;
                    a.CellId = Common::Point(x, y);
                    a.field_C = 0;
                    a.field_18 = 0;
                    if ( yw->ypaworld_func148(&a) )
                    {
                        built = true;
                        yw_NetSharedBuildStart(yw, Common::Point(x, y), g_netShared.owner, (uint8_t)proto);
                        Log(fmt::sprintf("test: host: building %d started at %d,%d as the joiner waits", proto, x, y));
                        continue;
                    }
                }
                if ( !beamed && d >= 2 )
                {
                    update_msg m = yw->_updateMessage;
                    vec3d to = World::SectorIDToCenterPos3(Common::Point(x, y));
                    ypaworld_arg136 probe;
                    probe.vect = vec3d(0, 50000.0, 0);
                    probe.flags = 0;
                    probe.stPos = vec3d(to.x, -25000.0, to.z);
                    yw->ypaworld_func136(&probe);
                    to.y = (probe.isect ? (float)probe.isectPos.y : to.y) - robo->_height;
                    m.user_action = World::DOACTION_10;
                    m.energy = 0;
                    m.selectBact = NULL;
                    m.target_Bact = NULL;
                    m.target_Sect = &c;
                    m.target_point = to;
                    robo->QueuedCommand(&m);
                    beamed = true;
                    Log(fmt::sprintf("test: host: the station is ordered to beam to %d,%d as the joiner waits", x, y));
                }
            }
    if ( TestFlag("super") && !yw->_levelInfo.SuperItems.empty() && yw->_levelInfo.SuperItems[0].PCell )
    {
        TMapSuperItem &it = yw->_levelInfo.SuperItems[0];
        yw->CellSetOwner(it.PCell, g_netShared.owner);
        for ( TMapKeySector &ks : it.KeySectors )   // (its key sectors too: the countdown runs, nothing stops it)
            if ( ks.PCell )
                yw->CellSetOwner(ks.PCell, g_netShared.owner);
        yw->sub_4D12D8(0, 0);
        it.CountDown = 12000;
        HostSuperChanged(yw, 0);   // (the countdown set here, as the guests take it)
        s_testSuperKeep = true;
        Log(fmt::sprintf("test: host: super item 0 at %d,%d armed for owner %d, 12 s, as the joiner waits", it.CellId.x, it.CellId.y,
                         (int)g_netShared.owner));
    }
    if ( TestFlag("gate") && !yw->_levelInfo.Gates.empty() && yw->_levelInfo.Gates[0].PCell )
    {
        TMapGate &gate = yw->_levelInfo.Gates[0];
        yw->CellSetOwner(gate.PCell, g_netShared.owner);
        for ( TMapKeySector &ks : gate.KeySectors )
            if ( ks.PCell )
                yw->CellSetOwner(ks.PCell, g_netShared.owner);
        ypaworld_arg148 a;
        a.owner = g_netShared.owner;
        a.blg_ID = gate.OpenBldID;
        a.field_C = 1;
        a.CellId = gate.CellId;
        a.field_18 = 0;
        yw->ypaworld_func148(&a);
        gate.PCell->PurposeType = cellArea::PT_GATEOPENED;
        gate.PCell->PurposeIndex = 0;
        update_msg m = yw->_updateMessage;
        vec3d to = World::SectorIDToCenterPos3(gate.CellId);
        ypaworld_arg136 probe;
        probe.vect = vec3d(0, 50000.0, 0);
        probe.flags = 0;
        probe.stPos = vec3d(to.x, -25000.0, to.z);
        yw->ypaworld_func136(&probe);
        to.y = (probe.isect ? (float)probe.isectPos.y : to.y) - robo->_height;
        m.user_action = World::DOACTION_10;
        m.energy = 0;
        m.selectBact = NULL;
        m.target_Bact = NULL;
        m.target_Sect = gate.PCell;
        m.target_point = to;
        robo->QueuedCommand(&m);
        Log(fmt::sprintf("test: host: gate %d,%d opened, the station beams into it as the joiner waits", gate.CellId.x, gate.CellId.y));
        if ( TestFlag("gatesquad") )
        {
            // three of the station's units wait in the gate's sector: they leave one by one once the station is in
            int n = 0;
            for ( NC_STACK_ypabact *c : robo->_kidList )
            {
                std::vector<NC_STACK_ypabact *> us = {c};
                us.insert(us.end(), c->_kidList.begin(), c->_kidList.end());
                for ( NC_STACK_ypabact *u : us )
                {
                    if ( n >= 3 || u->_bact_type == BACT_TYPES_GUN || u->_status_flg & BACT_STFLAG_DEATH1 ||
                         !(u->_status == BACT_STATUS_NORMAL || u->_status == BACT_STATUS_IDLE) )
                        continue;
                    const vec3d c3 = World::SectorIDToCenterPos3(gate.CellId);
                    bact_arg80 a;
                    a.pos = vec3d(c3.x + 150.0 * (n - 1), probe.isect ? (float)probe.isectPos.y - 200.0 : c3.y, c3.z + 120.0);
                    a.field_C = 0;
                    u->SetPosition(&a);
                    Log(fmt::sprintf("test: host: unit %08x waits in the gate's sector", u->_gid));
                    n++;
                }
            }
        }
    }
    if ( TestFlag("killgun") )
    {
        // an enemy station's gun is shot down now: it is dying (its death phase running) when the state is taken; with
        // none left, one of the shared station's own
        bool done = false;
        for ( int own = 0; own < 2 && !done; own++ )
        for ( NC_STACK_ypabact *r : yw->_unitsList )
        {
            if ( done || r->_bact_type != BACT_TYPES_ROBO || !r->_owner || (r->_owner == g_netShared.owner) != (own == 1) ||
                 r->_status == BACT_STATUS_DEAD )
                continue;
            for ( NC_STACK_ypabact *k : r->_kidList )
            {
                NC_STACK_ypagun *g = k->_bact_type == BACT_TYPES_GUN ? dynamic_cast<NC_STACK_ypagun *>(k) : nullptr;
                if ( !g || g->_roboMount < 0 || g->_status != BACT_STATUS_NORMAL )
                    continue;
                bact_arg84 a;
                a.energy = -(g->_energy + 1000);
                a.unit = robo;
                Log(fmt::sprintf("test: host: %s station %08x (owner %d) loses its gun %08x on mount %d as the joiner waits",
                                 own ? "the shared" : "enemy", r->_gid, (int)r->_owner, g->_gid, g->_roboMount));
                g->ModifyEnergy(&a);
                done = true;
                break;
            }
        }
        if ( !done )
            Log("test: host: no station gun left to shoot down");
    }
    if ( TestFlag("route") )
    {
        // the shared station's first squad: an attack order on the nearest enemy unit and a looped route of three
        // points around the station, halfway through it
        NC_STACK_ypabact *cmd = nullptr;
        for ( NC_STACK_ypabact *k : robo->_kidList )
            if ( !cmd && k->_bact_type != BACT_TYPES_GUN && (k->_status == BACT_STATUS_NORMAL || k->_status == BACT_STATUS_IDLE) &&
                 !k->_kidList.empty() )
                cmd = k;
        for ( NC_STACK_ypabact *k : robo->_kidList )
            if ( !cmd && k->_bact_type != BACT_TYPES_GUN && (k->_status == BACT_STATUS_NORMAL || k->_status == BACT_STATUS_IDLE) )
                cmd = k;
        NC_STACK_ypabact *enemy = nullptr;
        float best = 1e30f;
        for ( NC_STACK_ypabact *r : yw->_unitsList )
        {
            if ( !r->_owner || r->_owner == g_netShared.owner || r->_status == BACT_STATUS_DEAD )
                continue;
            for ( NC_STACK_ypabact *k : r->_kidList )
                if ( k->_bact_type != BACT_TYPES_GUN && (k->_status == BACT_STATUS_NORMAL || k->_status == BACT_STATUS_IDLE) && cmd )
                {
                    const float d = (k->_position - cmd->_position).length();
                    if ( d < best )
                    {
                        best = d;
                        enemy = k;
                    }
                }
        }
        if ( cmd )
        {
            cmd->_aggr = 75;
            for ( int i = 0; i < 3; i++ )
            {
                const float a = 2.0944f * (float)i;
                cmd->_waypoints[i] = robo->_position + vec3d(1800.0f * cosf(a), 0, 1800.0f * sinf(a));
            }
            cmd->_waypoints_count = 3;
            cmd->_current_waypoint = 1;
            cmd->_status_flg |= BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL;
            if ( enemy )
            {
                setTarget_msg t;
                t.tgt_type = BACT_TGT_TYPE_UNIT;
                t.priority = 0;
                t.tgt.pbact = enemy;
                t.tgt_pos = enemy->_position;
                cmd->SetTarget(&t);
            }
            Log(fmt::sprintf("test: host: squad %08x (command %x) attacks %08x and follows a looped route of 3 points as the joiner waits",
                             cmd->_gid, cmd->_commandID, enemy ? enemy->_gid : 0));
            s_testRouteEnemy = enemy ? enemy->_gid : 0;
        }
        else
            Log("test: host: no squad of the station for a route");
    }
    if ( TestFlag("map") )
    {
        bool given = false;
        for ( auto &kv : yw->_powerStations )
        {
            cellArea *c = kv.second.pCell;
            int other = -1;
            for ( size_t i = 0; i < yw->_buildProtos.size() && other < 0; i++ )
                if ( yw->_buildProtos[i].ModelID != 1 && yw->_buildProtos[i].SecType != 0 )
                    other = (int)i;
            if ( other < 0 || !c )
                break;
            ypaworld_arg148 a;
            a.owner = c->owner;
            a.blg_ID = other;
            a.CellId = c->CellId;
            a.field_C = 1;
            a.field_18 = 0;
            const Common::Point where = c->CellId;
            yw->ypaworld_func148(&a);   // (erases the power station, puts the other building there)
            Log(fmt::sprintf("test: host: the power station at %d,%d replaced by building %d", where.x, where.y, other));
            break;
        }
        for ( size_t i = 0; i < yw->_cells.size() && !given; i++ )
        {
            cellArea &c = yw->_cells(i);
            if ( c.IsGamePlaySector() && c.owner != 0 && c.owner != g_netShared.owner && c.PurposeType == cellArea::PT_NONE )
            {
                Log(fmt::sprintf("test: host: sector %d,%d (owner %d) given to owner %d", c.CellId.x, c.CellId.y, (int)c.owner,
                                 (int)g_netShared.owner));
                yw->CellSetOwner(&c, g_netShared.owner);
                given = true;
            }
        }
    }
}

// UA_TEST_JOIN_PHASES=shot: at the capture a unit fires at the nearest unit of another owner (its projectile is in
// flight as the state is taken)
void TestShot(NC_STACK_ypaworld *yw)
{
    std::vector<NC_STACK_ypabact *> shooters, targets;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
        if ( r->_bact_type == BACT_TYPES_ROBO && r->_owner && r->_status != BACT_STATUS_DEAD )
            for ( NC_STACK_ypabact *c : r->_kidList )
            {
                std::vector<NC_STACK_ypabact *> us = {c};
                us.insert(us.end(), c->_kidList.begin(), c->_kidList.end());
                for ( NC_STACK_ypabact *u : us )
                {
                    if ( u->_bact_type == BACT_TYPES_GUN || !(u->_status == BACT_STATUS_NORMAL || u->_status == BACT_STATUS_IDLE) ||
                         (u->_status_flg & BACT_STFLAG_DEATH1) )
                        continue;
                    // the shared station's units first
                    if ( u->_weapon >= 0 && (size_t)u->_weapon < yw->GetWeaponsProtos().size() )
                    {
                        if ( r == yw->_userRobo )
                            shooters.insert(shooters.begin(), u);
                        else
                            shooters.push_back(u);
                    }
                    targets.push_back(u);
                }
            }
    for ( NC_STACK_ypabact *u : shooters )
    {
        NC_STACK_ypabact *best = nullptr;
        double bd = 1e30;
        for ( NC_STACK_ypabact *t : targets )
            if ( t->_owner != u->_owner && (t->_position - u->_position).length() < bd )
            {
                bd = (t->_position - u->_position).length();
                best = t;
            }
        if ( !best )
            continue;
        bact_arg79 a;
        a.direction = best->_position - u->_position;
        a.direction.normalise();
        a.start_point = u->_fire_pos;
        a.tgType = BACT_TGT_TYPE_UNIT;
        a.target.pbact = best;
        a.tgt_pos = best->_position;
        a.weapon = u->_weapon;
        a.g_time = u->_clock;
        a.flags = 0;
        const size_t before = u->_missiles_list.size();
        u->LaunchMissile(&a);
        if ( u->_missiles_list.size() > before )
        {
            NC_STACK_ypamissile *m = u->_missiles_list.back();
            Log(fmt::sprintf("test: host: unit %08x (owner %d) fires projectile %08x (weapon %d) at %08x, %d away, as the state is taken",
                             u->_gid, (int)u->_owner, m->_gid, u->_weapon, best->_gid, (int)bd));
            return;
        }
    }
    Log("test: host: no unit could fire as the state is taken");
}

// the host: the "route" squad's target destroyed when its time comes; a joiner: its attack lines checked
void TestFrame(NC_STACK_ypaworld *yw)
{
    const uint32_t now = Now();
    // UA_TEST_JOIN_PHASES=super: until the state is taken, super item 0 stays armed for the shared station (its sectors
    // kept, a stop undone with its countdown as it was), so it counts down as the state is taken
    if ( g_netShared.Host() && s_testSuperKeep && !yw->_levelInfo.SuperItems.empty() && yw->_levelInfo.SuperItems[0].PCell )
    {
        TMapSuperItem &it = yw->_levelInfo.SuperItems[0];
        if ( it.PCell->owner != g_netShared.owner )
            yw->CellSetOwner(it.PCell, g_netShared.owner);
        for ( TMapKeySector &ks : it.KeySectors )
            if ( ks.PCell && ks.PCell->owner != g_netShared.owner )
                yw->CellSetOwner(ks.PCell, g_netShared.owner);
        if ( it.State == TMapSuperItem::STATE_STOPPED )
            yw->sub_4D12D8(0, 1);
    }
    if ( g_netShared.Host() && s_testKillAt && (int32_t)(now - s_testKillAt) >= 0 )
    {
        s_testKillAt = 0;
        NC_STACK_ypabact *t = nullptr;
        for ( NC_STACK_ypabact *r : yw->_unitsList )
            if ( r->_bact_type == BACT_TYPES_ROBO )
                for ( NC_STACK_ypabact *c : r->_kidList )
                {
                    if ( c->_gid == s_testRouteEnemy )
                        t = c;
                    for ( NC_STACK_ypabact *u : c->_kidList )
                        if ( u->_gid == s_testRouteEnemy )
                            t = u;
                }
        if ( t && !(t->_status_flg & BACT_STFLAG_DEATH1) )
        {
            bact_arg84 a;
            a.energy = -(t->_energy + 1000);
            a.unit = yw->_userRobo;
            t->ModifyEnergy(&a);
            Log(fmt::sprintf("test: host: the squad's target %08x is destroyed after the join", s_testRouteEnemy));
        }
        else
            Log(fmt::sprintf("test: host: the squad's target %08x is gone already", s_testRouteEnemy));
    }
    if ( g_netShared.Guest() && s_testCheckAt && (int32_t)(now - s_testCheckAt) >= 0 )
    {
        s_testCheckAt = 0;
        std::set<NC_STACK_ypabact *> live;
        std::vector<NC_STACK_ypabact *> all;
        for ( NC_STACK_ypabact *r : yw->_unitsList )
        {
            all.push_back(r);
            if ( r->_bact_type == BACT_TYPES_ROBO )
                for ( NC_STACK_ypabact *c : r->_kidList )
                {
                    all.push_back(c);
                    all.insert(all.end(), c->_kidList.begin(), c->_kidList.end());
                }
        }
        for ( NC_STACK_ypabact *u : all )
            if ( u->_status != BACT_STATUS_DEAD && !(u->_status_flg & BACT_STFLAG_DEATH1) )
                live.insert(u);
        int lines = 0, stray = 0;
        for ( NC_STACK_ypabact *u : all )
            for ( int k = 0; k < 2; k++ )
            {
                const int type = k ? u->_secndTtype : u->_primTtype;
                NC_STACK_ypabact *t = k ? u->_secndT.pbact : u->_primT.pbact;
                if ( type != BACT_TGT_TYPE_UNIT || !t )
                    continue;
                lines++;
                if ( !live.count(t) )
                {
                    stray++;
                    printf("[JOIN-TEST] guest: stray attack line: %08x's %s target is %08x (status %d, flags %x), not a live unit\n", u->_gid,
                           k ? "secondary" : "primary", t->_gid, (int)t->_status, (unsigned)t->_status_flg);
                }
            }
        printf("[JOIN-TEST] guest: attack lines checked: %d to units, %d stray\n", lines, stray);
        fflush(stdout);
    }
}

// the extension: u16 categories, u16 target rows, the categories' hashes (u32 each), the rows (24 bytes each: u32 id,
// u8 primary type, u8 secondary type, u16 0, u32 primary unit or sector, u32 secondary unit, i32 x, i32 z)
constexpr size_t kTestRowBytes = 24;
std::vector<uint8_t> TestCompareCapture(NC_STACK_ypaworld *yw)
{
    std::vector<std::pair<std::string, uint32_t>> cats;
    yw_JoinRunCategories(yw, &cats);
    std::vector<JoinRunTargetRow> rows;
    yw_JoinRunTargetRows(yw, &rows);
    const size_t room = (JoinRun::kMaxExtensionBytes - 4 - 4 * cats.size() - 4) / kTestRowBytes;
    if ( rows.size() > room )
    {
        Log(fmt::sprintf("test: host: %u actors' targets, %u of them carried for the comparison", (unsigned)rows.size(), (unsigned)room));
        rows.resize(room);
    }
    std::vector<uint8_t> b(4 + 4 * cats.size() + kTestRowBytes * rows.size(), 0);
    JoinRun::PutU16(b.data(), (uint16_t)cats.size());
    JoinRun::PutU16(b.data() + 2, (uint16_t)rows.size());
    for ( size_t i = 0; i < cats.size(); i++ )
        JoinRun::PutU32(b.data() + 4 + 4 * i, cats[i].second);
    uint8_t *r = b.data() + 4 + 4 * cats.size();
    for ( const JoinRunTargetRow &t : rows )
    {
        JoinRun::PutU32(r, t.id);
        r[4] = t.primType;
        r[5] = t.secType;
        JoinRun::PutU32(r + 8, t.primUnit);
        JoinRun::PutU32(r + 12, t.secUnit);
        JoinRun::PutU32(r + 16, (uint32_t)t.x);
        JoinRun::PutU32(r + 20, (uint32_t)t.z);
        r += kTestRowBytes;
    }
    std::string t;
    for ( const auto &c : cats )
        t += fmt::sprintf("%s%s %08x", t.empty() ? "" : ", ", c.first, c.second);
    Log("test: host: the world by category at the capture: " + t);
    return b;
}
bool TestCompareCheck(NC_STACK_ypaworld *, const uint8_t *p, size_t n)
{
    return n >= 4 && n == 4 + 4 * (size_t)JoinRun::GetU16(p) + kTestRowBytes * (size_t)JoinRun::GetU16(p + 2) && JoinRun::GetU16(p) <= 64;
}
std::vector<uint8_t> s_hostCats;
std::vector<JoinRunTargetRow> s_hostRows;
void TestCompareApply(NC_STACK_ypaworld *, const uint8_t *p, size_t n)
{
    (void)n;
    const size_t cats = JoinRun::GetU16(p), rows = JoinRun::GetU16(p + 2);
    s_hostCats.assign(p + 4, p + 4 + 4 * cats);
    s_hostRows.clear();
    const uint8_t *r = p + 4 + 4 * cats;
    for ( size_t i = 0; i < rows; i++, r += kTestRowBytes )
    {
        JoinRunTargetRow t;
        t.id = JoinRun::GetU32(r);
        t.primType = r[4];
        t.secType = r[5];
        t.primUnit = JoinRun::GetU32(r + 8);
        t.secUnit = JoinRun::GetU32(r + 12);
        t.x = (int32_t)JoinRun::GetU32(r + 16);
        t.z = (int32_t)JoinRun::GetU32(r + 20);
        s_hostRows.push_back(t);
    }
}
void TestCompareNow(NC_STACK_ypaworld *yw)
{
    std::vector<std::pair<std::string, uint32_t>> cats;
    yw_JoinRunCategories(yw, &cats);
    int same = 0, diff = 0;
    bool targetsDiffer = false;
    for ( size_t i = 0; i < cats.size(); i++ )
    {
        const bool have = (i + 1) * 4 <= s_hostCats.size();
        const uint32_t host = have ? JoinRun::GetU32(s_hostCats.data() + 4 * i) : 0;
        const bool eq = have && host == cats[i].second;
        (eq ? same : diff)++;
        if ( !eq && cats[i].first == "targets" )
            targetsDiffer = true;
        printf("[JOIN-CMP] %s: host %08x joiner %08x %s\n", cats[i].first.c_str(), host, cats[i].second, eq ? "equal" : "DIFFERENT");
    }
    if ( targetsDiffer )
    {
        // both sides' targets of every actor where they differ (type, unit or sector, place)
        std::vector<JoinRunTargetRow> mine;
        yw_JoinRunTargetRows(yw, &mine);
        std::map<uint32_t, JoinRunTargetRow> here;
        for ( const JoinRunTargetRow &t : mine )
            here[t.id] = t;
        for ( const JoinRunTargetRow &h : s_hostRows )
        {
            auto it = here.find(h.id);
            const JoinRunTargetRow j = it != here.end() ? it->second : JoinRunTargetRow();
            if ( it != here.end() && h.primType == j.primType && h.secType == j.secType && h.primUnit == j.primUnit &&
                 h.secUnit == j.secUnit && h.x == j.x && h.z == j.z )
                continue;
            printf("[JOIN-CMP] targets of %08x: host primary %d %08x at %d,%d, secondary %d %08x; joiner %s primary %d %08x at %d,%d, "
                   "secondary %d %08x\n", h.id, (int)h.primType, h.primUnit, h.x, h.z, (int)h.secType, h.secUnit,
                   it != here.end() ? "" : "(no such actor)", (int)j.primType, j.primUnit, j.x, j.z, (int)j.secType, j.secUnit);
        }
    }
    printf("[JOIN-CMP] %d categories equal, %d different\n", same, diff);
    fflush(stdout);
}

// every station tree unit by unit (id, prototype, status, energy, command id, class, mount): where two worlds differ
void TestDumpTrees(NC_STACK_ypaworld *yw, const char *who)
{
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        if ( r->_bact_type != BACT_TYPES_ROBO || r->_owner == 0 || r->_owner > 7 || r->_status == BACT_STATUS_DEAD )
            continue;
        std::vector<NC_STACK_ypabact *> tree;
        for ( NC_STACK_ypabact *c : r->_kidList )
        {
            tree.push_back(c);
            for ( NC_STACK_ypabact *u : c->_kidList )
                tree.push_back(u);
        }
        std::sort(tree.begin(), tree.end(), [](NC_STACK_ypabact *a, NC_STACK_ypabact *b) { return a->_gid < b->_gid; });
        std::string t;
        for ( NC_STACK_ypabact *u : tree )
        {
            NC_STACK_ypagun *g = u->_bact_type == BACT_TYPES_GUN ? dynamic_cast<NC_STACK_ypagun *>(u) : nullptr;
            const bool unitTarget = u->_primTtype == BACT_TGT_TYPE_UNIT || u->_primTtype == BACT_TGT_TYPE_UNIT_IND;
            t += fmt::sprintf(" %x:%d:%d:%d:%x:%d:m%d:p%x:t%d/%x", u->_gid, (int)u->_vehicleID, (int)u->_status, u->_energy,
                              u->_commandID, (int)u->_bact_type, g ? g->_roboMount : -1, u->_parent ? u->_parent->_gid : 0,
                              (int)u->_primTtype, unitTarget && u->_primT.pbact ? u->_primT.pbact->_gid : 0);
        }
        printf("[JOIN-TEST] %s: station %08x:%s\n", who, r->_gid, t.c_str());
    }
    fflush(stdout);
}
#endif

// the snapshot hold begins (owned by this seat before anything can fail) and the world is taken in this very frame;
// then it goes to that seat alone. Any failure ends the join through the one cleanup, which also ends the hold.
void Serve(NC_STACK_ypaworld *yw, int seat)
{
    HostJoin &j = s_join[seat];
    s_serving = seat;
    j.holdWall = Now();
    j.step = JS_STREAMING;
    j.stepWall = Now();
    s_budget.Begin(Now());
    CoopFlowNet::SetSnapshotHold(yw, true);
#ifdef UA_TEST_HOOKS
    if ( TestFlag("kickdriver") )
    {
        const SharedPlay::Occupancy o = SharedPlay::Drivers();
        for ( int i = 0; i < o.count; i++ )
        {
            const int ds = NetSeats::SeatOfWire(o.who[i].seat);
            if ( NetSeats::GuestSeat(ds) && ds != seat && yw->_netDriver )
            {
                Log(fmt::sprintf("test: host: the driving guest in seat %d loses its connection during the hold", ds));
                yw->_netDriver->KickIdNow(g_netShared.table.slots[ds].conn, 0);
                break;
            }
        }
    }
#endif
#ifdef UA_TEST_HOOKS
    if ( TestFlag("shot") )
        TestShot(yw);
    s_testSuperKeep = false;   // (kept armed up to this capture, in this very frame)
#endif
    if ( s_techOverflow )
    {
        Drop(yw, seat, CoopFlow::REL_NO_BASELINE, "more technology was taken than a mission state carries");
        return;
    }
    JoinRun::Writer body;
    // technology taken so far, in the order taken
    for ( const TechEvent &e : s_tech )
    {
        JoinRun::Tech t;
        t.x = (uint16_t)e.x;
        t.y = (uint16_t)e.y;
        t.upgrade = (uint16_t)e.upgrade;
        t.owner = (uint8_t)e.owner;
        uint8_t b[JoinRun::kTechBytes];
        JoinRun::EncodeTech(t, b);
        body.Add(JoinRun::REC_TECH, b, sizeof(b));
    }
    // buildings under construction, with how far they are
    for ( const auto &kv : yw->_inBuildProcess )
    {
        const NC_STACK_ypaworld::TConstructInfo &c = kv.second;
        JoinRun::Construct k;
        k.x = (uint16_t)c.CellID.x;
        k.y = (uint16_t)c.CellID.y;
        k.building = c.BuildID;
        k.owner = (uint8_t)c.Owner;
        auto st = s_startSeq.find(c.CellID.y * 256 + c.CellID.x);
        k.seq = st != s_startSeq.end() ? st->second : 0;
        k.time = std::max(0, c.Time);
        k.total = std::max(0, c.EndTime);
        uint8_t b[JoinRun::kConstructBytes];
        JoinRun::EncodeConstruct(k, b);
        body.Add(JoinRun::REC_CONSTRUCT, b, sizeof(b));
    }
    // the world: sectors and power, station trees, command ids, loose actors, actor states, beams, super items, pools
    std::string why;
    if ( !yw_JoinRunCaptureWorld(yw, &body, &why) )
    {
        Drop(yw, seat, CoopFlow::REL_NO_BASELINE, "its mission state cannot be represented: " + why);
        return;
    }
    // the build numbers per sector and the regroup revision (seeded on the joiner after its mission's own start)
    {
        const std::vector<std::pair<uint16_t, uint16_t>> seqs = SharedPlay::BuildSeqsSnapshot();
        std::vector<uint8_t> b(8 + 4 * seqs.size(), 0);
        JoinRun::PutU32(b.data(), SharedPlay::CurrentReorderRev());
        JoinRun::PutU16(b.data() + 4, (uint16_t)seqs.size());
        for ( size_t i = 0; i < seqs.size(); i++ )
        {
            JoinRun::PutU16(b.data() + 8 + 4 * i, seqs[i].first);
            JoinRun::PutU16(b.data() + 10 + 4 * i, seqs[i].second);
        }
        body.Add(JoinRun::REC_WATERMARK, b.data(), b.size());
    }
    // who drives what
    SharedPlay::Occupancy occ = SharedPlay::Drivers();   // (with its revision)
    if ( !occ.revision )
        occ.revision = 1;
    uint8_t ob[SharedPlay::kTakenMax];
    const uint16_t on = SharedPlay::EncodeTaken(occ, ob);
    body.Add(JoinRun::REC_OCCUPANCY, ob, on);
    // every later part's own state: required (a part that has nothing to give refuses the join instead of a join
    // without it)
    for ( const Ext &e : s_ext )
    {
        if ( !e.capture )
            continue;
        const std::vector<uint8_t> x = e.capture(yw);
        if ( x.empty() || x.size() + 4 > JoinRun::kMaxExtensionBytes )
        {
            Drop(yw, seat, CoopFlow::REL_NO_BASELINE, fmt::sprintf("extension %u has no state to give (or too much)", e.id));
            return;
        }
        std::vector<uint8_t> rec(4 + x.size());
        JoinRun::PutU16(rec.data(), e.id);
        rec[2] = rec[3] = 0;
        memcpy(rec.data() + 4, x.data(), x.size());
        body.Add(JoinRun::REC_EXTENSION, rec.data(), rec.size());
    }
    JoinRun::Header h;
    h.level = (uint32_t)g_netShared.level;
    h.startId = g_netShared.startId;
    h.hostTime = (uint32_t)yw->_timeStamp;
    CoopFlowNet::PauseForBaseline(&h.pauseRev, &h.pauseFlags, &h.pauseActor);
    h.occupancyRev = occ.revision;
    h.reorderRev = SharedPlay::CurrentReorderRev();
    h.fingerprint = 0;
    h.station = yw->_userRobo ? yw->_userRobo->_gid : 0;
    h.records = body.records + 2;
    JoinRun::Writer all;
    uint8_t hb[JoinRun::kHeaderBytes];
    JoinRun::EncodeHeader(h, hb);
    all.Add(JoinRun::REC_HEADER, hb, sizeof(hb));
    if ( !body.overflow && all.bytes.size() + body.bytes.size() + JoinRun::kRecordHead <= JoinRun::kMaxBaseline )
    {
        all.bytes.insert(all.bytes.end(), body.bytes.begin(), body.bytes.end());
        all.records += body.records;
        all.Add(JoinRun::REC_END, nullptr, 0);
    }
    if ( body.overflow || all.overflow || all.records != h.records )
    {
        Drop(yw, seat, CoopFlow::REL_NO_BASELINE, "its mission state is larger than a baseline may be");
        return;
    }
    j.bytes = (uint32_t)all.bytes.size();
    Log(fmt::sprintf("host: the snapshot hold for %s (seat %d) began at mission time %u ms; mission state taken: %u records, %u bytes "
                     "(%u technology, %u under construction); pause revision %u (flags %u), drivers revision %u; holds in the last "
                     "five minutes %u ms", SeatName(seat), seat, h.hostTime, h.records, j.bytes, (unsigned)s_tech.size(),
                     (unsigned)yw->_inBuildProcess.size(), h.pauseRev, (unsigned)h.pauseFlags, h.occupancyRev, s_budget.UsedIn(Now())));
#ifdef UA_TEST_HOOKS
    TestDumpTrees(yw, "host at the capture");
#endif
    if ( !CoopFlowNet::HostStartBaseline(yw, seat, all.bytes, h.level, h.startId) )
    {
        Drop(yw, seat, CoopFlow::REL_NO_BASELINE, "its transfer could not start");
        return;
    }
    SendStatus(yw, j.b, JST_RECEIVING, 0);
}

bool OnJoinStatus(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.msg.payload[0] < JST_WAITING || in.msg.payload[0] > JST_RECEIVING || in.msg.payload[1] )
        return false;
    const uint8_t st = in.msg.payload[0];
#ifdef UA_TEST_HOOKS
    // UA_TEST_JOIN_LOSE_STATUS=<n> on a joiner: the first n join status messages are lost on the way here
    static int lost = 0;
    if ( const char *e = getenv("UA_TEST_JOIN_LOSE_STATUS") )
        if ( lost < atoi(e) )
        {
            lost++;
            Log(fmt::sprintf("test: guest: join status %u lost (%d so far)", (unsigned)st, lost));
            return true;
        }
#endif
    if ( st != s_waitState )
        Log(st == JST_WAITING ? fmt::sprintf("guest: the host says it is not this computer's turn yet: about %u s",
                                             (unsigned)JoinRun::GetU16(in.msg.payload + 2))
                              : std::string("guest: the host sends this computer its mission state now"));
    s_waitState = st;
    s_waitSeconds = JoinRun::GetU16(in.msg.payload + 2);
    s_receiving = st == JST_RECEIVING;
    return true;
}
// ---- super items: the host's transitions ----
uint32_t s_superSerial = 0;              // the host: the last serial sent
std::map<int, uint32_t> s_superSeen;     // a guest: each item's last serial taken
bool s_superFromHost = false;            // a guest: a transition of the host's is being made

bool OnSuperState(const CoopControl::Inbound &in)
{
    JoinRun::SuperState m;
    if ( !g_netShared.Guest() || !JoinRun::DecodeSuperState(in.msg.payload, in.msg.payloadBytes, &m) )
        return false;
    NC_STACK_ypaworld *yw = in.yw;
    if ( !yw || !g_netShared.loaded || m.index >= yw->_levelInfo.SuperItems.size() || yw->_levelInfo.SuperItems[m.index].Type == 0 ||
         !yw->_levelInfo.SuperItems[m.index].PCell )
        return false;
    uint32_t &seen = s_superSeen[m.index];
    if ( seen && (int32_t)(m.serial - seen) <= 0 )
        return true;   // an older transition: the newer one is in place
    seen = m.serial;
    TMapSuperItem &it = yw->_levelInfo.SuperItems[m.index];
    const int was = it.State;
    s_superFromHost = true;
    switch ( m.state )
    {
    case TMapSuperItem::STATE_ACTIVE: yw->sub_4D12D8(m.index, was == TMapSuperItem::STATE_STOPPED ? 1 : 0); break;
    case TMapSuperItem::STATE_STOPPED: yw->sub_4D1594(m.index); break;
    case TMapSuperItem::STATE_TRIGGED: yw->sub_4D1444(m.index); break;
    default: yw->sub_4D16C4(m.index); break;
    }
    s_superFromHost = false;
    it.ActivateOwner = m.owner;
    it.CountDown = m.countDown;
    Log(fmt::sprintf("guest: super item %u: state %d -> %u (owner %u, countdown %d ms) as the host made it at mission time %u ms",
                     (unsigned)m.index, was, (unsigned)m.state, (unsigned)m.owner, m.countDown, m.hostTime));
    return true;
}
} // namespace

void HostSuperChanged(NC_STACK_ypaworld *yw, int id)
{
    if ( !g_netShared.Host() || !g_netShared.loaded || id < 0 || (size_t)id >= yw->_levelInfo.SuperItems.size() )
        return;
    const TMapSuperItem &it = yw->_levelInfo.SuperItems[id];
    JoinRun::SuperState m;
    m.index = (uint16_t)id;
    m.state = (uint8_t)std::max(0, std::min(3, it.State));
    m.owner = (uint8_t)std::min<uint32_t>(7, it.ActivateOwner);
    m.countDown = std::max(-3600000, std::min(3600000, it.CountDown));
    m.hostTime = yw->_timeStamp;
    m.serial = ++s_superSerial ? s_superSerial : ++s_superSerial;
    uint8_t b[JoinRun::kSuperStateBytes];
    JoinRun::EncodeSuperState(m, b);
    CoopControl::SendToActive(yw, JoinRun::kSuperStateKind, b, sizeof(b), true);
    Log(fmt::sprintf("host: super item %d: state %u (owner %u, countdown %d ms) at mission time %u ms, serial %u", id, (unsigned)m.state,
                     (unsigned)m.owner, m.countDown, m.hostTime, m.serial));
}

bool SuperFollowsHost()
{
    return g_netShared.Guest() && g_netShared.loaded && !s_superFromHost;
}

void RegisterKinds()
{
    if ( s_kindsRegistered )
        return;
    s_kindsRegistered = true;
    NetMsgCheck::ControlKind k;
    k.kind = CK_JOIN_STATUS;
    k.version = 1;
    k.minPayload = k.maxPayload = 4;
    k.phases = NetMsgCheck::PB_ANY;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.name = "join status";
    if ( !CoopControl::Register(k, OnJoinStatus) )
        Log("the join status kind could not be registered");
    k = NetMsgCheck::ControlKind();
    k.kind = JoinRun::kSuperStateKind;
    k.version = 1;
    k.minPayload = k.maxPayload = JoinRun::kSuperStateBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.name = "super item";
    if ( !CoopControl::Register(k, OnSuperState) )
        Log("the super item kind could not be registered");
    // the players' marks, the station's gauges and its messages: required in every shared session (src/coop_tactical.h)
    RegisterExtension(CoopTactical::kJoinExt, CoopTactical::JoinCapture, CoopTactical::JoinCheck, CoopTactical::JoinApply);
    // the targets' table serial at the capture: the joiner's first view is not replaced by anything older
    RegisterExtension(CoopTargets::kJoinExt, CoopTargets::JoinCapture, CoopTargets::JoinCheck, CoopTargets::JoinApply);
    // the host's friendly-fire option as fixed for this mission (src/coop_combat.h)
    RegisterExtension(CoopCombat::kJoinExt, CoopCombat::JoinCapture, CoopCombat::JoinCheck, CoopCombat::JoinApply);
    // the station's flight state as it was at the capture, applied with the world (src/station_flight_game.h)
    RegisterExtension(StationFlightGame::kJoinExt, StationFlightGame::JoinCapture, StationFlightGame::JoinCheck, StationFlightGame::JoinApply);
#ifdef UA_TEST_HOOKS
    // test builds: the host's world by category travels with the mission state (both sides compare it)
    RegisterExtension(0xFF01, TestCompareCapture, TestCompareCheck, TestCompareApply);
#endif
}

bool AllowLate()
{
    return s_allow;
}

void SetAllowLate(NC_STACK_ypaworld *yw, bool on)
{
    if ( s_allow == on )
        return;
    s_allow = on;
    Log(fmt::sprintf("host: friends may join a running mission: %s", on ? "on" : "off"));
    (void)yw;
}

bool Provisional(int seat)
{
    const NetSeats::Slot *s = g_netShared.table.At(seat);
    return s && s->provisional && s->Bound();
}

bool ProvisionalMayOriginate(uint32_t offset)
{
    return JoinRun::ProvisionalMayOriginate(offset);
}

int32_t MissionTimeOrigin()
{
    return s_timeOrigin;
}

bool GuestFenced()
{
    return g_netShared.Guest() && s_requireBaseline && !s_committed;
}

JoinRun::AdmitVerdict HostAdmission(NC_STACK_ypaworld *yw, const std::string &name, int *preferSeat, uint32_t *participant)
{
    *participant = 0;
    // a player who left this mission: its old seat when free (its colour); its debriefing row is reserved at admission
    *preferSeat = NetSeats::kNone;
    for ( const auto &d : s_returns.list )
        if ( d.name == NetSeats::Table::Clip(name) && !d.reserved )
            *preferSeat = d.seat;
    const bool running = g_netShared.loaded || yw->_isNetGameStarted;
    // a join is served only into a mission in play (not while the start's own load barrier runs, nor while it ends)
    const bool ending = !s_inMission || !yw->_isNetGameStarted || MissionEnding(yw);
    return JoinRun::AdmitDecide(running, ending, s_allow, g_netShared.table.Seated());
}

void HostAdmitted(NC_STACK_ypaworld *yw, int seat)
{
    if ( !NetSeats::GuestSeat(seat) )
        return;
    HostJoin &j = s_join[seat];
    j = HostJoin();
    j.step = JS_CHECKING;
    j.b = g_netShared.table.BindingOf(seat);
    j.name = SeatName(seat);
    j.stepWall = Now();
    // a player who left this mission reserves its debriefing row for this binding (used up only when the join commits,
    // handed back if it fails)
    uint32_t participant = 0;
    int seatWas = NetSeats::kNone;
    if ( s_returns.Reserve(j.name, j.b, &participant, &seatWas) )
    {
        bool used = false;
        for ( int s = 0; s < NetSeats::kSeats; s++ )
            used = used || (s != seat && g_netShared.table.slots[s].Bound() && g_netShared.table.slots[s].participant == participant);
        if ( used )
            s_returns.Release(j.b);
        else
        {
            g_netShared.table.slots[seat].participant = participant;
            Log(fmt::sprintf("host: %s left this mission before: its debriefing row (participant %u) is reserved for this join; a new "
                             "binding, nothing it held", j.name, participant));
        }
    }
    UpdateAllowlist(yw);
    Log(fmt::sprintf("host: %s (seat %d, generation %u) joins the running mission: provisional (no barrier, no world message, no "
                     "orders) until its mission state is in", j.name, seat, j.b.generation));
}

void HostChecked(NC_STACK_ypaworld *yw, int seat)
{
    if ( !NetSeats::GuestSeat(seat) || s_join[seat].step != JS_CHECKING )
        return;
    if ( MissionEnding(yw) || !s_inMission )
    {
        Drop(yw, seat, CoopFlow::REL_MISSION_CHANGED, "the mission is ending");
        return;
    }
    if ( !g_netShared.table.MoveLate(seat) )
        return;
    g_netShared.SyncSeats();
    HostJoin &j = s_join[seat];
    j.step = JS_LOADING;
    j.stepWall = Now();
    // the start the others play: the same level and start id; the LOAD itself says this start needs a mission state
    uamessage_load ld;
    ld.msgID = UAMSG_LOAD;
    ld.owner = 0;
    ld.level = JoinRun::LoadLevelWord((uint32_t)g_netShared.level, true);
    ld.msgCnt = g_netShared.startId;
    CoopControl::MessageToBinding(yw, j.b, &ld, sizeof(ld), true);
    yw->_netDriver->FlushBroadcastBuffer();
    HostLine(yw, Locale::ADV_JOIN_JOINING, j.name);
    Log(fmt::sprintf("host: %s (seat %d) checked: it loads mission %d (start %08x); the others play on", j.name, seat,
                     g_netShared.level, g_netShared.startId));
}

void HostResumeEnter(NC_STACK_ypaworld *yw, int seat)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(seat) || !s_inMission || !Provisional(seat) ||
         g_netShared.table.slots[seat].state != NetSeats::LOADING )
        return;
    HostJoin &j = s_join[seat];
    j = HostJoin();
    j.step = JS_LOADING;
    j.resume = true;
    j.b = g_netShared.table.BindingOf(seat);
    j.name = SeatName(seat);
    j.stepWall = Now();
    UpdateAllowlist(yw);
    uamessage_load ld;
    ld.msgID = UAMSG_LOAD;
    ld.owner = 0;
    ld.level = JoinRun::LoadLevelWord((uint32_t)g_netShared.level, true);
    ld.msgCnt = g_netShared.startId;
    CoopControl::MessageToBinding(yw, j.b, &ld, sizeof(ld), true);
    yw->_netDriver->FlushBroadcastBuffer();
    HostLine(yw, Locale::ADV_JOIN_JOINING, j.name);
    Log(fmt::sprintf("host: %s (seat %d) resumes the saved game with the host: it loads mission %d (start %08x) and takes the "
                     "mission state like a friend joining", j.name, seat, g_netShared.level, g_netShared.startId));
}

void HostLoaded(NC_STACK_ypaworld *yw, int seat, uint32_t station, uint32_t start)
{
    if ( !NetSeats::GuestSeat(seat) )
        return;
    HostJoin &j = s_join[seat];
    if ( j.step != JS_LOADING || g_netShared.table.SeatOfBinding(j.b) != seat )
        return;
    const uint32_t mine = yw->_userRobo ? yw->_userRobo->_gid : 0;
    if ( station != mine || start != g_netShared.startId )
    {
        Log(fmt::sprintf("host: %s (seat %d) reports loaded with station %08x for start %08x (here %08x / %08x): not counted", j.name,
                         seat, station, start, mine, g_netShared.startId));
        return;
    }
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_RESUME_SLOW=<ms> on the host: the loaded receipt of the highest seat of a resume counts that much
    // later (a slow computer of the ready group: a friend joining meanwhile may report loaded before it)
    if ( j.resume && getenv("UA_TEST_RESUME_SLOW") && !s_slowSeen[seat] )
    {
        int top = seat;
        for ( int o = seat + 1; o < NetSeats::kSeats; o++ )
            if ( s_join[o].resume && s_join[o].step != JS_NONE )
                top = o;
        if ( top == seat )
        {
            s_slowSeen[seat] = true;
            s_slowAt[seat] = Now() + (uint32_t)std::max(0, atoi(getenv("UA_TEST_RESUME_SLOW")));
            s_slowArgs[seat][0] = station;
            s_slowArgs[seat][1] = start;
            Log(fmt::sprintf("test aid: %s (seat %d) of the resume counts as loaded %s ms later", j.name, seat, getenv("UA_TEST_RESUME_SLOW")));
            return;
        }
    }
#endif
    const uint32_t took = Now() - j.stepWall;
    j.step = JS_QUEUED;
    j.stepWall = Now();
    s_queue.Add(j.b);
    Log(fmt::sprintf("host: %s (seat %d) built the mission in %u ms; waits for its mission state (%d before it)", j.name, seat, took,
                     (int)s_queue.items.size() - 1));
    // a resume's joiner, and a friend joining a resumed mission later: its debriefing says its tally counts from the
    // resume (src/coop_save_net.h); the faction totals it gets span the whole mission
    if ( j.resume || CoopSaveNet::ResumedMission() )
        CoopSaveNet::NoteResumed(yw, j.b);
#ifdef UA_TEST_HOOKS
    TestBusy(yw);
#endif
}

void HostBaselineAnswer(NC_STACK_ypaworld *yw, int seat, const NetSeats::Binding &b, bool done, uint8_t reason, const std::string &why)
{
    if ( !NetSeats::GuestSeat(seat) )
        return;
    HostJoin &j = s_join[seat];
    if ( j.step != JS_STREAMING || !(j.b == b) )
        return;
    if ( !done )
    {
        // its content refused by the guest's own checks: it is told that (not a late arrival), and the reason it gave
        // is in the record
        const bool refused = reason == CoopFlow::XR_REFUSED;
        Drop(yw, seat, refused ? CoopFlow::REL_STATE_REFUSED : CoopFlow::REL_NO_BASELINE,
             fmt::sprintf("its computer refused the mission state: %s%s", CoopFlow::XferWhy(reason),
                          why.empty() ? std::string() : " (" + why + ")"));
        return;
    }
    j.step = JS_BEGIN;
    j.stepWall = Now();
    Log(fmt::sprintf("host: %s (seat %d) checked, staged and applied the mission state (%u bytes) %u ms into the hold: BEGIN to it",
                     j.name, seat, j.bytes, Now() - j.holdWall));
    SendBegin(yw, seat);
#ifdef UA_TEST_HOOKS
    if ( TestFlag("endbeforeack") )
    {
        Log("test: host: the mission ends while the joiner has not answered its BEGIN");
        CoopFlowNet::HostReturn(yw);
    }
#endif
}

void HostBeginAck(NC_STACK_ypaworld *yw, int seat, const NetSeats::Binding &b, uint32_t serial)
{
    if ( !NetSeats::GuestSeat(seat) )
        return;
    HostJoin &j = s_join[seat];
    if ( j.step != JS_BEGIN || !(j.b == b) || !serial || serial != g_netShared.startSerial || MissionEnding(yw) )
        return;
    Joined(yw, seat);
}

void HostFrame(NC_STACK_ypaworld *yw)
{
#ifdef UA_TEST_HOOKS
    if ( g_netShared.Active() && yw->_isNetGameStarted )
        TestFrame(yw);
#endif
    if ( !g_netShared.Host() || !yw->_netDriver )
        return;
    const uint32_t now = Now();
    // the transport's admission while the mission runs: open while the switch is on and a seat is free, else closed
    // with the reason ("already started" or "full")
    if ( s_inMission && yw->_isNetGameStarted && !MissionEnding(yw) )
    {
        const int want = JoinRun::LockFor(true, s_allow, g_netShared.table.Seated());
        if ( want != s_lock )
        {
            int l = want == 2 ? NC_STACK_windp::LOCK_FULL : want == 1 ? NC_STACK_windp::LOCK_STARTED : NC_STACK_windp::LOCK_OPEN;
            yw->_netDriver->LockSession(&l);
            s_lock = want;
        }
    }
    UpdateAllowlist(yw);
    // the play between holds: mission time that advanced (no pause, no hold, no load or lobby); a long frame counts at
    // most one second
    const bool playing = s_inMission && yw->_isNetGameStarted && yw->_levelInfo.State == TLevelInfo::STATE_PLAYING &&
                         !CoopFlowNet::Held() && !MissionEnding(yw);
    if ( playing && s_playWall )
        s_budget.Played(std::min<uint32_t>(now - s_playWall, 1000));
    s_playWall = playing ? now : 0;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        HostJoin &j = s_join[s];
        if ( j.step == JS_BEGIN && now - j.beginWall >= JoinRun::kBeginResendMs )
            SendBegin(yw, s);
    }
#ifdef UA_TEST_HOOKS
    // UA_TEST_KEEP_STATION=1: the shared station is topped up when below half its energy (a long test mission is not
    // lost before its join)
    if ( getenv("UA_TEST_KEEP_STATION") && yw->_userRobo && yw->_isNetGameStarted && yw->_userRobo->_energy > 0 &&
         yw->_userRobo->_energy < yw->_userRobo->_energy_max / 2 )
    {
        yw->_userRobo->_energy = yw->_userRobo->_energy_max;
        Log("test: host: the shared station topped up");
    }
#endif
}

void HostAfterReceive(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Host() || !yw->_netDriver )
        return;
    const uint32_t now = Now();
    s_budget.Trim(now);
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        HostJoin &j = s_join[s];
        if ( j.step == JS_NONE )
            continue;
        if ( g_netShared.table.SeatOfBinding(j.b) != s )
        {
            EndJoin(yw, s, true);   // that seat is gone (its release told this module already, normally)
            continue;
        }
        if ( j.step == JS_LOADING && CoopFlow::Deadline(now, j.stepWall, JoinRun::kLoadLimitMs) )
        {
            Drop(yw, s, CoopFlow::REL_NO_LOAD, "it did not build the mission in time");
            continue;
        }
        if ( j.step == JS_QUEUED && CoopFlow::Deadline(now, j.stepWall, JoinRun::kQueueLimitMs) )
        {
            Drop(yw, s, CoopFlow::REL_NO_BASELINE, "its turn did not come within the stated time");
            continue;
        }
        if ( (j.step == JS_STREAMING || j.step == JS_BEGIN) && CoopFlow::Deadline(now, j.holdWall, JoinRun::kHoldLimitMs) )
        {
            Drop(yw, s, CoopFlow::REL_NO_BASELINE, fmt::sprintf("its mission state was not in place within %u s", JoinRun::kHoldLimitMs / 1000));
            continue;
        }
    }
#ifdef UA_TEST_HOOKS
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        if ( s_slowAt[s] && (int32_t)(now - s_slowAt[s]) >= 0 )
        {
            s_slowAt[s] = 0;
            HostLoaded(yw, s, s_slowArgs[s][0], s_slowArgs[s][1]);
        }
#endif
    // the next joiner's turn (one at a time, in the order they reported loaded), within the hold budget; the ones still
    // waiting are told so, with the seconds expected. A resume's ready group goes first: its seats are served ahead of
    // any friend joining meanwhile (the resume's hold allows no play, so an ordinary join in front would wait for play
    // that cannot come)
    if ( s_serving != NetSeats::kNone || s_queue.Empty() || !s_inMission || !yw->_isNetGameStarted || MissionEnding(yw) )
        return;
    bool busy = false;
#ifdef UA_TEST_HOOKS
    busy = s_busyUntil && (int32_t)(now - s_busyUntil) < 0;
#endif
    uint32_t wait = s_budget.WaitFor(now, JoinRun::kHoldLimitMs);
    NetSeats::Binding b = s_queue.Front();
    for ( const NetSeats::Binding &x : s_queue.items )
    {
        const int xs = g_netShared.table.SeatOfBinding(x);
        if ( xs != NetSeats::kNone && s_join[xs].step == JS_QUEUED && s_join[xs].resume )
        {
            if ( !(x == b) )
                Log(fmt::sprintf("host: %s (seat %d) of the resume goes ahead of the queue", s_join[xs].name, xs));
            b = x;
            break;
        }
    }
    const int seat = g_netShared.table.SeatOfBinding(b);
    if ( seat == NetSeats::kNone || s_join[seat].step != JS_QUEUED )
    {
        s_queue.Remove(b);
        return;
    }
    auto failed = s_failedAt.find(s_join[seat].name);
    if ( failed != s_failedAt.end() && now - failed->second < JoinRun::kRetryCooldownMs )
        wait = std::max(wait, JoinRun::kRetryCooldownMs - (now - failed->second));
    if ( s_join[seat].resume )
        wait = 0;   // a resume: everybody of it enters right away (no play between their holds to wait for)
    if ( wait == 0 && !busy )
    {
        s_queue.Remove(b);
        Serve(yw, seat);
        return;
    }
    // everyone waiting: told about once every two seconds (the front one's wait, plus its own place's)
    for ( size_t i = 0; i < s_queue.items.size(); i++ )
    {
        const int qs = g_netShared.table.SeatOfBinding(s_queue.items[i]);
        if ( qs == NetSeats::kNone || now - s_join[qs].statusWall < 2000 )
            continue;
        const bool first = s_join[qs].statusWall == 0;
        s_join[qs].statusWall = now;
        const uint32_t secs = std::max<uint32_t>(1, (wait + (uint32_t)i * (JoinRun::kPlayBetweenMs + 2000) + 999) / 1000);
        SendStatus(yw, s_queue.items[i], JST_WAITING, secs);
        if ( first && wait )
            Log(fmt::sprintf("host: %s (seat %d) waits about %u s for its turn (holds in the last five minutes: %u ms)", s_join[qs].name,
                             qs, secs, s_budget.UsedIn(now)));
    }
}

void HostSeatGone(NC_STACK_ypaworld *yw, int seat, const NetSeats::Slot &was)
{
    if ( !NetSeats::GuestSeat(seat) )
        return;
    if ( s_join[seat].step != JS_NONE && !s_dropping )
    {
        Log(fmt::sprintf("host: %s (seat %d) went away while %s", SeatName(seat), seat, StepName(s_join[seat].step)));
        EndJoin(yw, seat, true);
    }
    // a player of the running mission leaves it: remembered for this mission (its binding is gone now)
    if ( s_inMission && !was.provisional && (was.state == NetSeats::MISSION || was.state == NetSeats::LEAVING) && was.participant )
    {
        s_returns.Note(JoinRun::TransportBase(was.name), was.participant, seat);   // (by its first name: "NAME.1234" -> "NAME")
        Log(fmt::sprintf("host: %s (participant %u, seat %d) left the running mission; remembered for this mission only", was.name,
                         was.participant, seat));
    }
}

void HostMissionEnding(NC_STACK_ypaworld *yw, bool keep)
{
    s_toLobby.clear();
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        HostJoin &j = s_join[s];
        if ( j.step == JS_NONE )
            continue;
        const uint8_t st = g_netShared.table.slots[s].state;
        if ( keep && (st == NetSeats::LOADING || st == NetSeats::JOINING) )
        {
            // taken into the kept lobby: its transfer cancelled, in no ending barrier; it gets the END to leave its mission
            const NetSeats::Binding b = j.b;
            Log(fmt::sprintf("host: %s (seat %d) was joining (%s): the mission ends; it goes to the lobby with everyone", j.name, s,
                             StepName(j.step)));
            EndJoin(yw, s, false);
            s_returns.Release(b);
            if ( g_netShared.table.Move(s, NetSeats::LOBBY) )
            {
                g_netShared.SyncSeats();
                s_toLobby.push_back(b);
            }
            continue;
        }
        Drop(yw, s, CoopFlow::REL_MISSION_CHANGED, "the mission ends");
    }
    s_queue.Clear();
}

void HostMissionEndSent(NC_STACK_ypaworld *yw, uamessage_base *end, size_t size)
{
    // a joiner taken into the kept lobby is an ordinary lobby seat now: the END to every guest reached it already; one
    // whose seat is not reached that way gets it here (its binding, nothing else)
    int sent = 0;
    for ( const NetSeats::Binding &b : s_toLobby )
    {
        const int seat = g_netShared.table.SeatOfBinding(b);
        if ( seat != NetSeats::kNone && !g_netShared.table.slots[seat].provisional && g_netShared.table.slots[seat].Admitted() )
        {
            Log(fmt::sprintf("host: %s (seat %d) got the mission's END with everyone; it waits in the lobby", SeatName(seat), seat));
            continue;
        }
        sent += CoopControl::MessageToBinding(yw, b, end, size, true) ? 1 : 0;
    }
    if ( sent )
        yw->_netDriver->FlushBroadcastBuffer();
    s_toLobby.clear();
}

void NoteBuilt(int x, int y, int building, int owner, uint16_t seq)
{
    (void)x; (void)y; (void)building; (void)owner; (void)seq;   // (the sectors themselves carry the buildings)
}

void NoteStarted(int x, int y, int building, int owner, uint16_t seq)
{
    if ( !g_netShared.Host() )
        return;
    (void)building; (void)owner;
    s_startSeq[y * 256 + x] = seq;
}

void NoteUpgrade(int x, int y, int upgrade, int owner)
{
    if ( !g_netShared.Host() )
        return;
    if ( s_tech.size() >= JoinRun::kMaxTech )
    {
        s_techOverflow = true;   // a join is refused from now on (never a mission state without some technology)
        return;
    }
    TechEvent e;
    e.x = x;
    e.y = y;
    e.upgrade = upgrade;
    e.owner = owner;
    s_tech.push_back(e);
}

std::vector<JoinRun::Tech> HostTechJournal()
{
    std::vector<JoinRun::Tech> v;
    for ( const TechEvent &e : s_tech )
    {
        JoinRun::Tech t;
        t.x = (uint16_t)e.x;
        t.y = (uint16_t)e.y;
        t.upgrade = (uint16_t)e.upgrade;
        t.owner = (uint8_t)e.owner;
        v.push_back(t);
    }
    return v;
}

// ---- the guest ----
bool GuestStage(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n, uint32_t level, uint32_t start)
{
    s_model = JoinRunModel();
    s_applied = false;
    JoinRun::Header h;
    std::vector<JoinRun::Record> recs;
    auto refuse = [&](const std::string &why) {
        Log("guest: the mission state is refused: " + why);
        s_guestRefused = why;   // the host is told why in the transfer's failed answer
        return false;
    };
#ifdef UA_TEST_HOOKS
    if ( getenv("UA_TEST_JOIN_REFUSE") )
        return refuse("test aid: this computer refuses it");
#endif
    if ( !s_requireBaseline )
        return refuse("this start was not announced as a late join");
    const int pr = JoinRun::Parse(p, n, &h, &recs);
    if ( pr != JoinRun::PARSE_OK )
        return refuse(fmt::sprintf("its records do not fit (%s)", JoinRun::ParseWhy(pr)));
    if ( h.level != (uint32_t)g_netShared.level || h.level != level || h.startId != g_netShared.startId || h.startId != start )
        return refuse(fmt::sprintf("level %u start %08x, this computer loaded level %d start %08x", h.level, h.startId, g_netShared.level,
                                   g_netShared.startId));
    if ( !yw->_userRobo || h.station != yw->_userRobo->_gid )
        return refuse(fmt::sprintf("its shared station %08x is not this mission's (%08x)", h.station, yw->_userRobo ? yw->_userRobo->_gid : 0));
    JoinRunModel m;
    m.head = h;
    std::string why;
    for ( const JoinRun::Record &r : recs )
        if ( !yw_JoinRunStageRecord(yw, r, &m, &why) )
            return refuse(why);
    if ( !yw_JoinRunValidate(yw, &m, &why) )
        return refuse(why);
    SharedPlay::Occupancy o;
    if ( !SharedPlay::DecodeTaken(m.occupancy.data(), m.occupancy.size(), &o) )
        return refuse("the drivers record does not decode");
    // every part registered here is required, and nothing unknown
    for ( const Ext &e : s_ext )
    {
        bool have = false;
        for ( const auto &x : m.exts )
            have = have || x.first == e.id;
        if ( !have )
            return refuse(fmt::sprintf("extension %u is missing", e.id));
    }
    for ( const auto &x : m.exts )
    {
        const Ext *e = FindExt(x.first);
        if ( !e )
            return refuse(fmt::sprintf("extension %u nobody here takes", x.first));
        if ( e->check && !e->check(yw, x.second.data(), x.second.size()) )
            return refuse(fmt::sprintf("extension %u refused its own bytes", x.first));
    }
    Log(fmt::sprintf("guest: the mission state checked whole: %u records (%d sectors, %d power stations, %d technology, %d under "
                     "construction, %d stations, %d actors, %d loose, %d beams, %d super items, %d build numbers), the host's mission time %u ms",
                     h.records, (int)m.cells.size(), (int)m.power.size(), (int)m.tech.size(), (int)m.builds.size(), (int)m.stations.size(),
                     (int)m.actors.size(), (int)m.loose.size(), (int)m.beams.size(), (int)m.supers.size(), (int)m.watermark.seqs.size(),
                     h.hostTime));
    // the world part now, while the host holds: a failure here is a failed join (the host is told, this computer leaves)
    if ( !yw_JoinRunApply(yw, m, &why) )
    {
        Log("guest: the mission state could not be put in place: " + why + "; this computer leaves the join");
        s_guestRefused = "it could not be put in place: " + why;
        yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
        return false;
    }
    s_model = m;
    s_applied = true;
    s_appliedWall = Now();
    Log("guest: the world part of the mission state is in place; the mission begins here on the host's BEGIN");
    return true;
}

void GuestStartAccepted(bool late)
{
    s_guestRefused.clear();   // a new start: nothing refused yet
    if ( late && !s_requireBaseline )
        Log("guest: this start is a late join: the mission begins here only once the host's mission state is in place");
    s_requireBaseline = late;
}

const std::string &GuestRefused()
{
    return s_guestRefused;
}

bool TakeGuestRefused()
{
    const bool r = !s_guestRefused.empty();
    s_guestRefused.clear();
    return r;
}

bool GuestLateStart()
{
    return g_netShared.Guest() && s_requireBaseline && !s_committed;
}

bool GuestMayBegin()
{
#ifdef UA_TEST_HOOKS
    // UA_TEST_JOIN_ACK_DELAY=<ms> on a joiner: its mission starts (and it answers BEGIN) that long after its state is in
    if ( s_requireBaseline && s_applied && getenv("UA_TEST_JOIN_ACK_DELAY") &&
         Now() - s_appliedWall < (uint32_t)std::max(0, atoi(getenv("UA_TEST_JOIN_ACK_DELAY"))) )
        return false;
#endif
    return !s_requireBaseline || s_applied;
}

void GuestApplySession(NC_STACK_ypaworld *yw)
{
    s_receiving = false;
    s_waitState = 0;
    if ( !g_netShared.Guest() || !s_requireBaseline || !s_applied || s_committed )
        return;
    const JoinRunModel &m = s_model;
    // the replication state, now that the mission's own start initialised it: no older build or regroup can roll back
    SharedPlay::SeedReplication(yw, m.watermark.seqs, m.watermark.reorderRev, m.unitIds);
    SharedPlay::Occupancy o;
    if ( SharedPlay::DecodeTaken(m.occupancy.data(), m.occupancy.size(), &o) )
        SharedPlay::GuestSeedDrivers(yw, o);
    CoopFlowNet::GuestSeedPause(yw, m.head.pauseRev, m.head.pauseFlags, m.head.pauseActor);
    // the host's mission time: what the player sees as mission time is this computer's clock plus the origin
    s_timeOrigin = (int32_t)m.head.hostTime - (int32_t)yw->_timeStamp;
    for ( const auto &x : m.exts )
        if ( const Ext *e = FindExt(x.first) )
            if ( e->apply )
                e->apply(yw, x.second.data(), x.second.size());
    CoopTargets::JoinSeed(yw);   // the targets and routes the mission state put in the units, shown until the host's pages
    s_committed = true;
    Log(fmt::sprintf("guest: the join is complete here: mission time origin %d ms, drivers revision %u, pause revision %u",
                     s_timeOrigin, o.revision, m.head.pauseRev));
#ifdef UA_TEST_HOOKS
    TestDumpTrees(yw, "guest with the mission state in place");
    TestCompareNow(yw);
    // UA_TEST_JOIN_TARGETCHECK=<ms>: that long after the commit every attack line here is checked to end at a live unit
    if ( const char *c = getenv("UA_TEST_JOIN_TARGETCHECK") )
        s_testCheckAt = Now() + (uint32_t)std::max(1, atoi(c));
#endif
    sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), Locale::Text::Advanced(Locale::ADV_JOIN_IN_PLAY));
}

bool GuestReceiving()
{
    return g_netShared.Guest() && (s_receiving || s_waitState == JST_WAITING);
}

std::string GuestWaitLine()
{
    if ( s_waitState == JST_WAITING )
        return fmt::sprintf(Locale::Text::Advanced(Locale::ADV_JOIN_WAITING), (int)s_waitSeconds);
    return Locale::Text::Advanced(Locale::ADV_JOIN_RECEIVING);
}

void GuestNoteReceiving(bool on)
{
    s_receiving = on;
    if ( on )
        s_waitState = JST_RECEIVING;
}

void MissionStarted(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    s_inMission = true;
    if ( g_netShared.Host() )
    {
        // a fresh mission: nothing of an earlier one's technology, returns or joins (the hold budget is the session's)
        s_tech.clear();
        s_techOverflow = false;
        s_startSeq.clear();
        s_returns.Clear();
        s_queue.Clear();
        for ( HostJoin &j : s_join )
            j = HostJoin();
        s_serving = NetSeats::kNone;
        s_lock = -1;
        s_failedAt.clear();
        s_toLobby.clear();
        s_timeOrigin = 0;
    }
    (void)yw;
}

void MissionStopped(NC_STACK_ypaworld *yw)
{
    yw_JoinRunForget();
    s_superSeen.clear();
    if ( g_netShared.Host() )
    {
        for ( int s = 1; s < NetSeats::kSeats; s++ )
            if ( s_join[s].step != JS_NONE )
                Drop(yw, s, CoopFlow::REL_MISSION_CHANGED, "the mission was taken down");
        s_queue.Clear();
        s_tech.clear();
        s_techOverflow = false;
        s_startSeq.clear();
        s_returns.Clear();
        s_serving = NetSeats::kNone;
        s_lock = -1;
        s_failedAt.clear();
    }
    s_inMission = false;
    s_model = JoinRunModel();
    s_requireBaseline = s_applied = s_committed = s_receiving = false;
    s_waitState = 0;
    s_timeOrigin = 0;
    // (the broadcast set follows g_netShared.loaded in the next network frame: every member again once nothing is loaded)
}

void SessionEnd()
{
    yw_JoinRunForget();
    s_superSeen.clear();
    for ( HostJoin &j : s_join )
        j = HostJoin();
    s_queue.Clear();
    s_tech.clear();
    s_techOverflow = false;
    s_startSeq.clear();
    s_returns.Clear();
    s_serving = NetSeats::kNone;
    s_inMission = false;
    s_lock = -1;
    s_allowed.clear();
    s_allowOn = false;
    s_budget = JoinRun::HoldBudget();
    s_failedAt.clear();
    s_toLobby.clear();
    s_model = JoinRunModel();
    s_requireBaseline = s_applied = s_committed = s_receiving = false;
    s_waitState = 0;
    s_timeOrigin = 0;
}

bool RegisterExtension(uint16_t id, ExtCapture capture, ExtCheck check, ExtApply apply)
{
    if ( FindExt(id) )
        return false;
    Ext e;
    e.id = id;
    e.capture = capture;
    e.check = check;
    e.apply = apply;
    s_ext.push_back(e);
    return true;
}

bool MenuRowShown(NC_STACK_ypaworld *yw)
{
    return g_netShared.Host() && CoopFlowNet::HostMayTransition(yw);
}

std::string MenuRowLabel()
{
    return Locale::Text::Advanced(s_allow ? Locale::ADV_JOIN_ALLOW_ON : Locale::ADV_JOIN_ALLOW_OFF);
}

void MenuRowClicked(NC_STACK_ypaworld *yw)
{
    if ( MenuRowShown(yw) )
        SetAllowLate(yw, !s_allow);
}
} // namespace JoinRunNet
