#include <stdlib.h>
#include <string.h>
#include "system/sound.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "net_pos.h"
#include "log.h"
#include "ypabact.h"
#include "yparobo.h"
#include "ypagun.h"
#include "ypamissile.h"
#include "font.h"
#include "windp.h"
#include "fmtlib/printf.h"
#include "system/inivals.h"
#include "winp.h"
#include "aituning.h"
#include "net_join.h"
#include "net_msgcheck.h"
#include "net_digest.h"
#include "net_update_check.h"
#include "net_authority.h"
#include "net_ratelimit.h"
#include "net_fingerprint.h"
#include "coop_save_net.h"
#include "coop_page.h"
#include "coop_control.h"
#include "coop_chat.h"
#include "coop_combat.h"
#include "coop_diag.h"
#include "coop_flow.h"
#include "coop_flow_net.h"
#include "join_run_net.h"
#include "save_safety.h"
#include "coop_targets.h"
#include "coop_difficulty_game.h"
#include "station_flight_game.h"
#include "station_turn_game.h"
#include "coop_manifest_net.h"
#include <functional>
#include <map>
#include <algorithm>
#include <cmath>
#include <climits>
#include <set>
#include <vector>

#define C_2PI_127       0.04947390005653217698   // (2PI / 127)
#define C_127_2PI       20.21267777267070764265  // (127 / 2PI)

extern uint32_t bact_id;
extern char **ypaworld__string_pointers;


bool SPEED_DOWN_NET = false;
static uamessage_vhclDataI vhcldata_interpolate;
static uamessage_vhclDataE vhcldata_exact;
uint32_t HNDL_MSG[108];

// ---------------------------------------------------------------- shared station (src/net_shared.h)
NetShared::Session g_netShared;

bool NC_STACK_ypaworld::NetIsShared() const
{
    return _isNetGame && g_netShared.Active();
}

bool NC_STACK_ypaworld::NetIsSharedGuest() const
{
    return _isNetGame && g_netShared.Guest();
}

bool NC_STACK_ypaworld::NetVersus() const
{
    return _isNetGame && !g_netShared.Active();
}

bool NC_STACK_ypaworld::NetSimulates(int owner) const
{
    const int mine = _userRobo ? _userRobo->_owner : -1;
    return NetShared::Simulates(_isNetGame ? g_netShared.role : NetShared::ROLE_NONE, _isNetGame, owner, mine);
}

bool NC_STACK_ypaworld::NetSimulatesRobo(const NC_STACK_ypabact *robo) const
{
    if ( !_isNetGame )
        return true;
    if ( g_netShared.Host() )
        return true;
    if ( g_netShared.Guest() )
        return false;
    return robo == _userRobo;   // versus: only this machine's own station
}

namespace {
uint32_t g_sharedSeatMismatch = 0;      // shared: header seat byte differs from the sender's seat (counted)
uint32_t g_sharedGuestRefused = 0;      // shared host: world messages from a guest refused
uint32_t g_sharedSwallowed = 0;         // shared guest: orders swallowed
uint32_t g_sharedStationNext = 0;       // shared host: next station-pools message (game time)
uint32_t g_sharedBwNext = 0, g_sharedBwFrom = 0;   // shared: bandwidth line (game time)
// a guest: how its mission's host went away (NC_STACK_windp::EndKind: left, lost, let go, removed, left behind,
// refused); set with each "host gone" result, read for the lines shown afterwards
static int s_sharedGoneKind = 0;
uint64_t g_sharedBwSent0 = 0, g_sharedBwRecv0 = 0, g_sharedRecv = 0;
uint64_t g_sharedBwCast0 = 0, g_sharedBwSeat0[NetSeats::kSeats] = {0};   // shared host: broadcast and per-seat bytes at the line's start
uint32_t g_sharedVhclMsgs = 0, g_sharedVhclUnits = 0;
}
int yw_netSharedGoneKind() { return s_sharedGoneKind; }
// how the connection to the host ended as the driver has it (an end with no cause taken: the connection was lost)
static int yw_netSharedEndKind(NC_STACK_ypaworld *yw)
{
    const int k = yw->_netDriver->Ended();
    return k == NC_STACK_windp::END_NONE ? (int)NC_STACK_windp::END_LOST : k;
}
static void yw_netSharedFrame(NC_STACK_ypaworld *yw);
static int yw_netSharedCheckPlayers(NC_STACK_ypaworld *yw);
static int yw_netSharedCheckPlayersInGame(NC_STACK_ypaworld *yw);
static void yw_netMissionCountersReset(NC_STACK_ypaworld *yw);
static void yw_netSharedApplyCell(NC_STACK_ypaworld *yw, const uamessage_sharedCells::Cell &c);
static void yw_netTestCellLine(NC_STACK_ypaworld *yw, int x, int y, const char *when);
static void yw_netTestProtoLine(NC_STACK_ypaworld *yw, const char *who);
void sub_44FD6C(NC_STACK_ypaworld *yw, const cellArea &cell, int bldX, int bldY);   // yw.cpp: a building's model step
static void yw_netSquadPrint(NC_STACK_ypabact *robo, const char *what);
#ifdef UA_TEST_HOOKS
static void yw_netTestGuestWorld(NC_STACK_ypaworld *yw, const char *when);
static void yw_netSharedTestFrame(NC_STACK_ypaworld *yw);
static void yw_netTestBuiltHit(NC_STACK_ypaworld *yw, const Common::Point &cellId);
#endif

// ---------------------------------------------------------------- message checks, refusals, state summary
namespace {

NetMsgCheck::Counters g_netDropped;      // malformed or out-of-range messages dropped (this mission / lobby)
NetDigest::Tracker g_digestTrack;
uint32_t g_digestNext = 0;
uint32_t g_digestSeq = 0;
std::set<uint32_t> g_ghostIds;           // unit ids from other machines that this machine does not know (logged once)
// full updates: when this machine last asked each player for one, and last answered each player's request
NetRateLimit::Gap g_updateAsked, g_updateAnswered;
uint32_t g_updatesRefused = 0, g_updatesRestored = 0;
uint32_t g_dgSeq[8], g_dgGameTime[8], g_dgArrival[8];   // summary watermarks per owner (reset at the mission start)
constexpr uint32_t kUpdateGapMs = 2000;      // at most one request to, and one answer for, a player per 2 s
constexpr uint32_t kUpdateWaitMs = 15000;    // an update is taken only within 15 s of asking for it
constexpr size_t kGhostIdsMax = 1024;
uint32_t g_ghostLines = 0;

template <typename M> uint16_t FieldOff(const M &m, const void *field)
{
    return (uint16_t)((const char *)field - (const char *)&m);
}

// Sizes and field offsets of every game message, taken from the real structs (src/net_msgcheck.h)
// The shared station's messages are known only in a shared session (src/net_shared.h): in any other game they are
// unknown ids, so a packet holding one is cut there exactly as the base game cuts it
const std::vector<NetMsgCheck::Layout> &MsgLayoutsShared();

const std::vector<NetMsgCheck::Layout> &MsgLayouts()
{
    if ( g_netShared.Active() )
        return MsgLayoutsShared();
    static std::vector<NetMsgCheck::Layout> t;
    if ( !t.empty() )
        return t;

    auto fixed = [](uint32_t id, size_t sz) {
        NetMsgCheck::Layout l;
        l.id = id;
        l.kind = NetMsgCheck::FIXED;
        l.size = (uint32_t)sz;
        t.push_back(l);
        return &t.back();
    };

    fixed(UAMSG_LOAD, sizeof(uamessage_load));
    fixed(UAMSG_NEWVHCL, sizeof(uamessage_newVhcl));
    fixed(UAMSG_DESTROYVHCL, sizeof(uamessage_destroyVhcl));
    fixed(UAMSG_NEWLEADER, sizeof(uamessage_newLeader));
    fixed(UAMSG_NEWWEAPON, sizeof(uamessage_newWeapon));
    fixed(UAMSG_SETSTATE, sizeof(uamessage_setState));
    fixed(UAMSG_DEAD, sizeof(uamessage_dead));
    fixed(UAMSG_VHCLENERGY, sizeof(uamessage_vhclEnergy));
    fixed(UAMSG_SECTORENERGY, sizeof(uamessage_sectorEnergy));
    fixed(UAMSG_STARTBUILD, sizeof(uamessage_startBuild));
    fixed(UAMSG_BUILDINGVHCL, sizeof(uamessage_bldVhcl));
    fixed(UAMSG_VIEWER, sizeof(uamessage_viewer));
    fixed(UAMSG_SYNCGM, sizeof(uamessage_syncgame));
    fixed(UAMSG_HOSTDIE, sizeof(uamessage_hostDie));
    fixed(UAMSG_MESSAGE, sizeof(uamessage_message));
    fixed(UAMSG_KICK, sizeof(uamessage_kick));
    fixed(UAMSG_UPGRADE, sizeof(uamessage_upgrade));
    fixed(UAMSG_FRACTION, sizeof(uamessage_fraction));
    fixed(UAMSG_WELCOME, sizeof(uamessage_welcome));
    fixed(UAMSG_READY, sizeof(uamessage_ready));
    fixed(UAMSG_REQUPDATE, sizeof(uamessage_requpdate));
    fixed(UAMSG_IMPULSE, sizeof(uamessage_impulse));
    fixed(UAMSG_LOGMSG, sizeof(uamessage_logmsg));
    fixed(UAMSG_LOBBYINIT, sizeof(uamessage_lobbyInit));
    fixed(UAMSG_STARTPLASMA, sizeof(uamessage_startPlasma));
    fixed(UAMSG_ENDPLASMA, sizeof(uamessage_endPlasma));
    fixed(UAMSG_STARTBEAM, sizeof(uamessage_startBeam));
    fixed(UAMSG_ENDBEAM, sizeof(uamessage_endBeam));
    fixed(UAMSG_EXIT, sizeof(uamessage_exit));
    fixed(UAMSG_SETLEVEL, sizeof(uamessage_setLevel));
    fixed(UAMSG_CRC, sizeof(uamessage_crc));
    fixed(UAMSG_REQPING, sizeof(uamessage_ping));
    fixed(UAMSG_PONG, sizeof(uamessage_ping));
    fixed(UAMSG_STARTPROBLEM, sizeof(uamessage_startproblem));
    fixed(UAMSG_ENDPROBLEM, sizeof(uamessage_endproblem));
    fixed(UAMSG_SCORE, sizeof(uamessage_score));
    fixed(UAMSG_REFUSE, sizeof(uamessage_refuse));
    fixed(UAMSG_DIGEST, sizeof(uamessage_digest));

    // the fields that index tables on the receiving side: owners 0-7, level ids 1-255
    {
        static uamessage_dead m;
        NetMsgCheck::Layout *l = &t[0];
        for (NetMsgCheck::Layout &x : t) if ( x.id == UAMSG_DEAD ) l = &x;
        l->ownerFields[0] = FieldOff(m, &m.killerOwner);
    }
    for (NetMsgCheck::Layout &x : t)
    {
        if ( x.id == UAMSG_VHCLENERGY ) { static uamessage_vhclEnergy m; x.ownerFields[0] = FieldOff(m, &m.killerOwner); }
        if ( x.id == UAMSG_SECTORENERGY ) { static uamessage_sectorEnergy m; x.ownerFields[0] = FieldOff(m, &m.sectOwner); }
        if ( x.id == UAMSG_NEWWEAPON ) { static uamessage_newWeapon m; x.ownerFields[0] = FieldOff(m, &m.targetOwner); }
        if ( x.id == UAMSG_HOSTDIE ) { static uamessage_hostDie m; x.ownerFields[0] = FieldOff(m, &m.killerOwner); }
        if ( x.id == UAMSG_LOGMSG ) { static uamessage_logmsg m; x.ownerFields[0] = FieldOff(m, &m.senderOwner); }
        if ( x.id == UAMSG_LOAD )
        {
            static uamessage_load m;
            x.levelFields[0] = FieldOff(m, &m.level);
            x.levelFlagMask = JoinRun::kLoadLateBit;   // a shared start only: its late-join bit (src/join_run.h)
            x.flagByteOff = (uint16_t)NetShared::kModeOffset;
            x.flagByte = NetShared::kModeShared;
        }
        if ( x.id == UAMSG_SETLEVEL || x.id == UAMSG_LOBBYINIT ) { static uamessage_setLevel m; x.levelFields[0] = FieldOff(m, &m.lvlID); }
    }

    // variable size: a header, then elements; the message's own size field must match its count exactly
    {
        NetMsgCheck::Layout l;
        l.kind = NetMsgCheck::COUNTED;
        l.sizeOff = FieldOff(vhcldata_interpolate, &vhcldata_interpolate.hdr.size);
        l.sizeBytes = 2;
        l.countOff = FieldOff(vhcldata_interpolate, &vhcldata_interpolate.hdr.number);
        l.countBytes = 2;
        l.maxCount = 1024;

        l.id = UAMSG_VHCLDATA_I;
        l.size = FieldOff(vhcldata_interpolate, &vhcldata_interpolate.data[0]);
        l.elemSize = sizeof(vhcldata_interpolate.data[0]);
        t.push_back(l);

        l.id = UAMSG_VHCLDATA_E;
        l.size = FieldOff(vhcldata_exact, &vhcldata_exact.data[0]);
        l.elemSize = sizeof(vhcldata_exact.data[0]);
        t.push_back(l);
    }
    {
        static uamessage_update m;
        NetMsgCheck::Layout l;
        l.id = UAMSG_UPDATE;
        l.kind = NetMsgCheck::COUNTED;
        l.size = FieldOff(m, &m.data[0]);
        l.sizeOff = FieldOff(m, &m.sz);
        l.sizeBytes = 4;
        l.countOff = FieldOff(m, &m.num);
        l.countBytes = 4;
        l.elemSize = sizeof(m.data[0]);
        l.maxCount = 1024;
        t.push_back(l);
    }
    {
        static uamessage_reorder m;
        NetMsgCheck::Layout l;
        l.id = UAMSG_REORDER;
        l.kind = NetMsgCheck::COUNTED;
        l.size = FieldOff(m, &m.units[0]);
        l.sizeOff = FieldOff(m, &m.sz);
        l.sizeBytes = 4;
        l.countOff = FieldOff(m, &m.num);
        l.countBytes = 4;
        l.elemSize = sizeof(m.units[0]);
        l.maxCount = 500;
        t.push_back(l);
    }
    return t;
}

const std::vector<NetMsgCheck::Layout> &MsgLayoutsShared()
{
    static std::vector<NetMsgCheck::Layout> t;
    if ( !t.empty() )
        return t;
    const bool was = g_netShared.Active();
    const NetShared::Role role = g_netShared.role;
    g_netShared.role = NetShared::ROLE_NONE;   // the base table first
    t = MsgLayouts();
    g_netShared.role = role;
    (void)was;
    auto fixed = [](uint32_t id, size_t sz) {
        NetMsgCheck::Layout l;
        l.id = id;
        l.kind = NetMsgCheck::FIXED;
        l.size = (uint32_t)sz;
        t.push_back(l);
    };
    fixed(UAMSG_SHARED, sizeof(uamessage_shared));
    fixed(UAMSG_SHAREDCELLS, sizeof(uamessage_sharedCells));
    fixed(UAMSG_SHAREDCMDS, sizeof(uamessage_sharedCmds));
    // playing together (src/shared_play.h): fixed bodies, decoded and checked there
    fixed(UAMSG_GORDER, sizeof(uamessage_gorder));
    fixed(UAMSG_GRESULT, sizeof(uamessage_gresult));
    fixed(UAMSG_LEASE, sizeof(uamessage_lease));
    fixed(UAMSG_LEASESTATE, sizeof(uamessage_leaseState));
    // the co-op control channel (src/coop_control.h): a 28-byte header whose u16 at 26 is the payload length; measured
    // here, its kind, version, direction, seat, phase and mission checked by NetMsgCheck::CheckControl before any handler
    {
        NetMsgCheck::Layout l;
        l.id = UAMSG_COOP_CONTROL;
        l.kind = NetMsgCheck::COUNTED;
        l.size = (uint32_t)NetMsgCheck::kControlHeader;
        l.sizeBytes = 0;
        l.countOff = 26;
        l.countBytes = 2;
        l.elemSize = 1;
        l.maxCount = (uint32_t)NetMsgCheck::kControlMaxPayload;
        t.push_back(l);
    }
    return t;
}

// Shared station: the direction, phases and mission fields of the shared-only messages, checked before their handlers
// (src/net_msgcheck.h CheckShared). The world messages carry the session's level (their mission number envelope comes
// with the world streams); the playing-together messages carry level and mission number (src/shared_play.h).
const std::vector<NetMsgCheck::SharedRule> &SharedRules()
{
    static std::vector<NetMsgCheck::SharedRule> t;
    if ( !t.empty() )
        return t;
    using namespace NetMsgCheck;
    auto rule = [](uint32_t id, uint8_t dir, uint8_t phases, uint16_t levelOff, uint16_t epochOff) {
        SharedRule r;
        r.id = id;
        r.direction = dir;
        r.phases = phases;
        r.levelOff = levelOff;
        r.epochOff = epochOff;
        r.epochZeroOk = true;   // 0 = not known yet on one side: the handler decides (src/shared_play.cpp)
        t.push_back(r);
    };
    const uint16_t body = (uint16_t)sizeof(uamessage_base);
    {
        static uamessage_shared m;
        rule(UAMSG_SHARED, DIR_HOST_TO_GUEST, PB_ANY, FieldOff(m, &m.level), 0);
    }
    {
        static uamessage_sharedCells m;
        rule(UAMSG_SHAREDCELLS, DIR_HOST_TO_GUEST, PB_LOADING | PB_MISSION, FieldOff(m, &m.level), 0);
    }
    {
        static uamessage_sharedCmds m;
        rule(UAMSG_SHAREDCMDS, DIR_HOST_TO_GUEST, PB_LOADING | PB_MISSION, FieldOff(m, &m.level), 0);
    }
    rule(UAMSG_GORDER, DIR_GUEST_TO_HOST, PB_MISSION, body, body + 4);
    rule(UAMSG_GRESULT, DIR_HOST_TO_GUEST, PB_LOADING | PB_MISSION, body, body + 4);
    rule(UAMSG_LEASE, DIR_EITHER, PB_LOADING | PB_MISSION, body, body + 4);
    rule(UAMSG_LEASESTATE, DIR_GUEST_TO_HOST, PB_MISSION, body, body + 4);
    return t;
}

// a guest takes only the host's word; of another guest it reads only chat (every other guest message goes to the
// host alone: src/yw.cpp NetBroadcastMessage)
bool yw_netGuestPeerAllowed(uint32_t msgID, bool lobby)
{
    (void)lobby;
    return msgID == UAMSG_MESSAGE;
}

// the host: what a guest seat may send by the seat's state, before any rule of the message itself. No seat (it left,
// was refused, or never had one): nothing. Joining (its checks are not finished): only its data checksum, its READY
// and the control kinds that name the joining phase (src/coop_control.cpp). Admitted or ending: the message's own rules.
bool yw_netHostSeatAllows(uint8_t seatState, uint32_t msgID)
{
    if ( msgID == UAMSG_COOP_CONTROL )
        return seatState != NetSeats::FREE && seatState != NetSeats::LEAVING;   // the kind's policy decides
    switch ( seatState )
    {
    case NetSeats::JOINING: return msgID == UAMSG_CRC || msgID == UAMSG_READY;   // its data report; an early READY
                                                                               // (GO still needs the seat checked)
    case NetSeats::LOBBY: case NetSeats::LOADING: case NetSeats::MISSION: case NetSeats::ENDING: return true;
    default: return false;
    }
}

uint32_t g_sharedFrameDropped = 0;   // shared-only messages refused by the framing check (this session)


static_assert(sizeof(uamessage_gorder) == sizeof(uamessage_base) + SharedPlay::kOrderBody, "no padding in the order message");
static_assert(sizeof(uamessage_gresult) == sizeof(uamessage_base) + SharedPlay::kResultBody, "no padding in the result message");
static_assert(sizeof(uamessage_lease) == sizeof(uamessage_base) + SharedPlay::kLeaseBody, "no padding in the lease message");
static_assert(sizeof(uamessage_leaseState) == sizeof(uamessage_base) + SharedPlay::kStateBody, "no padding in the state message");


}   // namespace (reopened below)

NetMsgCheck::SharedContext yw_NetSharedContext(NC_STACK_ypaworld *yw, uint64_t conn, const uint8_t *msg, bool control)
{
    (void)control;   // every kind states its own policy phases (src/coop_control.cpp); nothing is special for control
    NetMsgCheck::SharedContext c;
    c.receiverIsHost = g_netShared.Host();
    c.level = (uint32_t)g_netShared.level;
    c.epoch = SharedPlay::MissionNumber();
    c.statedSeat = NetSeats::SeatOfWire(NetShared::ReadSeat(msg));
    c.statedPhase = NetMsgCheck::ReadPhase(msg);
    if ( c.receiverIsHost )
    {
        const int seat = g_netShared.table.SeatOf(conn);
        const NetSeats::Slot *sl = g_netShared.table.At(seat);
        c.senderSeat = seat;
        c.senderAdmitted = sl && sl->Bound();
        c.senderPolicy = yw_NetSharedPolicyOf(sl ? sl->state : (uint8_t)NetSeats::FREE);
        c.senderIsHost = false;
    }
    else
    {
        c.senderIsHost = conn != 0 && yw->_netDriver && conn == yw->_netDriver->HostId();
        c.senderSeat = c.senderIsHost ? NetSeats::kHostSeat : NetSeats::kNone;
        c.senderAdmitted = c.senderIsHost;
        c.senderPolicy = NetMsgCheck::PhaseBit(g_netShared.PhaseNow(yw->_isNetGameStarted));
    }
    return c;
}

uint8_t yw_NetSharedPolicyOf(uint8_t seatState)
{
    switch ( seatState )
    {
    case NetSeats::JOINING: return NetMsgCheck::PB_JOINING;
    case NetSeats::LOBBY: return NetMsgCheck::PB_LOBBY;
    case NetSeats::LOADING: return NetMsgCheck::PB_LOADING;
    case NetSeats::MISSION: return NetMsgCheck::PB_MISSION;
    case NetSeats::ENDING: return NetMsgCheck::PB_ENDING;
    default: return 0;   // free or leaving: nothing is accepted
    }
}

namespace {

// Who may send what (src/net_authority.h)
NetAuthority::Rule yw_netRule(uint32_t msgID)
{
    NetAuthority::Rule r;
    switch ( msgID )
    {
    case UAMSG_LOAD: case UAMSG_SETLEVEL: case UAMSG_LOBBYINIT: case UAMSG_REFUSE:
        r.hostOnly = true; r.lobbyOnly = true; break;
    case UAMSG_SCORE: case UAMSG_STARTPROBLEM: case UAMSG_ENDPROBLEM: case UAMSG_SHARED: case UAMSG_SHAREDCELLS: case UAMSG_SHAREDCMDS:
    case UAMSG_GRESULT:
        r.hostOnly = true; break;
    case UAMSG_KICK:
        r.hostOnly = true; r.ownerBound = false; break;        // its owner field names the player kicked
    case UAMSG_FRACTION: case UAMSG_WELCOME: case UAMSG_READY:
        r.lobbyOnly = true; break;
    case UAMSG_VHCLENERGY:
        r.ownerBound = false; r.attackerBound = true; break;   // sent by the shooter, owner = the victim's
    case UAMSG_ENDPLASMA:
        r.ownerBound = false; break;                           // owner = the hit unit's
    case UAMSG_IMPULSE:
        r.ownerBound = false; break;                           // seen in combat with the other side's owner; it acts
                                                               // only on the receiver's own units (cross-owner effect)
    default:
        break;
    }
    return r;
}

NetAuthority::Result yw_netAuthorize(NC_STACK_ypaworld *yw, const uint8_t *p, uint32_t msgID, const std::string &sender, uint64_t conn)
{
    UserData *gs = yw->_GameShell;
    NetAuthority::Context c;
    if ( g_netShared.Active() )
        c.senderIsHost = !gs->isHost && conn != 0 && conn == yw->_netDriver->HostId();   // the host's connection
    else
        c.senderIsHost = !gs->isHost && !sender.empty() && StriCmp(sender, yw->_netDriver->HostName()) == 0;
    c.started = yw->_isNetGameStarted;
    c.claimedOwner = ((const uamessage_base *)p)->owner;
    if ( g_netShared.Active() )
    {
        // one owner for every player: a player of the session speaks for the shared station
        c.shared = true;
        NetShared::Phase phase = g_netShared.PhaseNow(yw->_isNetGameStarted);
        // a friend joining the running mission is judged by its own step (checks, then building the mission), not by
        // the host's mission (src/join_run.h; its other limits: ProvisionalMayOriginate)
        if ( gs->isHost )
            if ( const NetSeats::Slot *sl = g_netShared.table.At(g_netShared.table.SeatOf(conn)) )
                if ( sl->late && sl->provisional )
                    phase = sl->state == NetSeats::JOINING ? NetShared::PHASE_LOBBY : NetShared::PHASE_LOADING;
        c.guestMayOriginate = NetShared::GuestMayOriginate(msgID, phase);
        if ( g_netShared.SeatOfConn(conn) )
            c.senderOwner = g_netShared.owner;
    }
    else
    for (int o = 1; o < 8; o++)
        if ( !gs->netPlayers[o].Name.empty() && StriCmp(gs->netPlayers[o].Name, sender) == 0 )
        {
            c.senderOwner = o;
            break;
        }
    if ( msgID == UAMSG_VHCLENERGY )
        c.attackerOwner = ((const uamessage_vhclEnergy *)p)->killerOwner;
    return NetAuthority::Authorize(yw_netRule(msgID), c);
}

// Limits whose sender-side bound is not proven are only COUNTED (the message is used as in 0.8.8); the counts tell
// which limits real play exceeds. Dropping stays for what protects memory or the unit tree.
std::map<std::string, uint32_t> g_unproven;
uint32_t g_recvCount[64];   // received game messages by type (UAMSG_BASE + n), this mission

void yw_netUnproven(const char *what)
{
    uint32_t &n = g_unproven[what];
    if ( ++n <= 3 )
    {
        printf("[NET-LIMIT] %s (seen %u times): used as before\n", what, n);
        fflush(stdout);
    }
}

std::string yw_netUnprovenText()
{
    std::string t;
    for (const auto &kv : g_unproven)
        t += fmt::sprintf("%s%s=%u", t.empty() ? "" : ", ", kv.first, kv.second);
    return t.empty() ? std::string("none") : t;
}

// finite and small enough to convert to a sector or an integer without undefined behaviour (memory safety)
bool yw_netPosSafe(const vec3d &v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
           std::fabs(v.x) <= 1e7f && std::fabs(v.y) <= 1e7f && std::fabs(v.z) <= 1e7f;
}

// on the map with a sector of margin and below a height cap (not proven from the senders: counted only)
bool yw_netPosOnMap(NC_STACK_ypaworld *yw, const vec3d &v)
{
    const float m = World::CVSectorLength;
    return v.x >= -m && v.x <= yw->_mapSize.x * World::CVSectorLength + m &&
           v.z <= m && v.z >= -(yw->_mapSize.y * World::CVSectorLength + m) && std::fabs(v.y) <= 100000.0f;
}

bool yw_netPosOk(NC_STACK_ypaworld *yw, const vec3d &v)
{
    if ( !yw_netPosSafe(v) )
        return false;
    if ( !yw_netPosOnMap(yw, v) )
        yw_netUnproven("position off the map or above the height cap");
    return true;
}

bool yw_netVecOk(const vec3d &v, float lim)
{
    if ( !yw_netPosSafe(v) )
        return false;
    if ( std::fabs(v.x) > lim || std::fabs(v.y) > lim || std::fabs(v.z) > lim )
        yw_netUnproven("direction or target beyond its ceiling");
    return true;
}

bool yw_netEnergyOk(int32_t e, const char *what)
{
    if ( e < -100000000 || e > 100000000 )
        yw_netUnproven(what);
    return true;
}

bool yw_netTextOk(const char *t, size_t n)
{
    return memchr(t, 0, n) != nullptr;   // the 64-byte text fields must end inside the field
}


// Fields only the game can judge: prototype, weapon and upgrade ids, sectors, texts, positions, energy, tree
// relationships. Called after NetMsgCheck::Check and the sender check passed (the message is complete).
NetMsgCheck::Result yw_netCheckFields(NC_STACK_ypaworld *yw, const uint8_t *p, uint32_t msgID, const std::string &sender)
{
    switch ( msgID )
    {
    case UAMSG_NEWVHCL:
    {
        const uamessage_newVhcl *m = (const uamessage_newVhcl *)p;
        if ( m->type >= yw->_vhclProtos.size() || m->kind > 2 || !yw_netPosOk(yw, m->pos) || m->id == m->parent )
            return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_NEWWEAPON:
    {
        const uamessage_newWeapon *m = (const uamessage_newWeapon *)p;
        if ( m->type >= yw->_weaponProtos.size() || !yw_netPosOk(yw, m->pos) || !yw_netVecOk(m->dir, 1e6f) ||
             !yw_netVecOk(m->targetPos, 1e7f) )
            return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_MESSAGE:
        if ( !yw_netTextOk(((const uamessage_message *)p)->message, sizeof(uamessage_message::message)) )
            return NetMsgCheck::BAD_FIELD;
        break;
    case UAMSG_KICK:
        if ( !yw_netTextOk(((const uamessage_kick *)p)->text, sizeof(uamessage_kick::text)) )
            return NetMsgCheck::BAD_FIELD;
        break;
    case UAMSG_FRACTION:
    {
        // the faction a player takes is exactly one faction; the one it gives up is none or exactly one
        const uamessage_fraction *m = (const uamessage_fraction *)p;
        if ( !NetMsgCheck::OneFaction(m->newfrac) || (m->freefrac != 0 && !NetMsgCheck::OneFaction(m->freefrac)) )
            return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_WELCOME:
        if ( !NetMsgCheck::OneFaction(((const uamessage_welcome *)p)->fraction) )
            return NetMsgCheck::BAD_FIELD;
        break;
    case UAMSG_LOBBYINIT:
    case UAMSG_SETLEVEL:
        if ( !yw_netTextOk(((const uamessage_setLevel *)p)->hostName, sizeof(uamessage_setLevel::hostName)) )
            return NetMsgCheck::BAD_FIELD;
        break;
    case UAMSG_LOGMSG:
    {
        // message number indexes a 100-entry table, and for kind 6 its first parameter an 8-entry one
        const uamessage_logmsg *m = (const uamessage_logmsg *)p;
        if ( m->id < 0 || m->id >= 100 || (m->id == 6 && (m->pr1 < 0 || m->pr1 >= 8)) )
            return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_SECTORENERGY:
    {
        const uamessage_sectorEnergy *m = (const uamessage_sectorEnergy *)p;
        const float sx = m->pos.x / World::CVSectorLength, sz = -m->pos.z / World::CVSectorLength;
        // the sector indexes the map table: outside it is dropped; the energy size is only counted
        if ( !yw_netPosOk(yw, m->pos) || sx < 0 || sz < 0 || sx >= yw->_mapSize.x || sz >= yw->_mapSize.y )
            return NetMsgCheck::BAD_FIELD;
        yw_netEnergyOk(m->energy, "sector energy beyond 1e8");
        break;
    }
    case UAMSG_IMPULSE:
    {
        const uamessage_impulse *m = (const uamessage_impulse *)p;
        if ( !yw_netPosOk(yw, m->pos) || !yw_netVecOk(m->dir, 1e6f) || !std::isfinite(m->mass) || !std::isfinite(m->dir_len) )
            return NetMsgCheck::BAD_FIELD;
        if ( std::fabs(m->mass) > 1e7f || std::fabs(m->dir_len) > 1e7f )
            yw_netUnproven("impulse mass or speed beyond 1e7");
        yw_netEnergyOk(m->impulse, "impulse beyond 1e8");
        break;
    }
    case UAMSG_VHCLENERGY:
    {
        const uamessage_vhclEnergy *m = (const uamessage_vhclEnergy *)p;
        yw_netEnergyOk(m->energy, "unit energy change beyond 1e8");
        break;
    }
    case UAMSG_STARTBEAM:
        if ( !yw_netPosOk(yw, ((const uamessage_startBeam *)p)->pos) )
            return NetMsgCheck::BAD_FIELD;
        break;
    case UAMSG_STARTPLASMA:
    {
        const uamessage_startPlasma *m = (const uamessage_startPlasma *)p;
        if ( !yw_netPosOk(yw, m->pos) || !std::isfinite(m->scale) )
            return NetMsgCheck::BAD_FIELD;
        if ( std::fabs(m->scale) > 1e4f )
            yw_netUnproven("plasma scale beyond 1e4");
        break;
    }
    case UAMSG_NEWLEADER:
    {
        const uamessage_newLeader *m = (const uamessage_newLeader *)p;
        if ( m->id == m->newLeader )
            return NetMsgCheck::BAD_FIELD;   // a unit cannot lead itself
        break;
    }
    case UAMSG_DEAD:
    {
        const uamessage_dead *m = (const uamessage_dead *)p;
        if ( m->id == m->newParent || m->landed > 1 )
            yw_netUnproven("death with itself as parent or landed above 1");   // newParent is never used as a move
        break;
    }
    case UAMSG_REORDER:
    {
        // the commander is not one of its own units, and no unit is listed twice
        const uamessage_reorder *m = (const uamessage_reorder *)p;
        std::set<uint32_t> seen;
        for (uint32_t i = 0; i < m->num && i < 500; i++)
            if ( m->units[i] == m->comm || !seen.insert(m->units[i]).second )
                return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_REFUSE:
    {
        const uint8_t reason = ((const uamessage_refuse *)p)->reason;
        // the only refusal sent in a versus lobby; a shared session's host also refuses a fifth player and a join
        // while its mission runs (src/coop_control.cpp)
        if ( reason != NetJoin::REFUSE_DATA &&
             !(g_netShared.Active() && (reason == NetJoin::REFUSE_FULL || reason == NetJoin::REFUSE_STARTED)) )
            return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_STARTBUILD:
    {
        const uamessage_startBuild *m = (const uamessage_startBuild *)p;
        if ( m->bproto >= yw->_buildProtos.size() || m->sec_x < 0 || m->sec_y < 0 ||
             m->sec_x >= yw->_mapSize.x || m->sec_y >= yw->_mapSize.y )
            return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_BUILDINGVHCL:
    {
        const uamessage_bldVhcl *m = (const uamessage_bldVhcl *)p;
        for (const uamessage_bldVhcl::bldVhcl &v : m->vhcl)
        {
            if ( v.protoID < 0 || (size_t)v.protoID >= yw->_vhclProtos.size() )
                return NetMsgCheck::BAD_FIELD;
            if ( v.protoID != 0 && (!yw_netPosOk(yw, v.pos) || !yw_netPosSafe(v.base)) )
                return NetMsgCheck::BAD_FIELD;   // before the factory and the sector lookup
        }
        break;
    }
    case UAMSG_UPGRADE:
    {
        const uamessage_upgrade *m = (const uamessage_upgrade *)p;
        if ( m->upgradeID < 0 || (size_t)m->upgradeID >= yw->_techUpgrades.size() )
            return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_VHCLDATA_I:
    case UAMSG_VHCLDATA_E:
        if ( ((const uamessage_vhclData *)p)->hdr.diffTime == 0 )
            return NetMsgCheck::BAD_FIELD;   // divided by on arrival
        break;
    case UAMSG_SYNCGM:
        if ( ((const uamessage_syncgame *)p)->gunCount > uamessage_syncgame::MAX_GUNS )
            return NetMsgCheck::BAD_FIELD;
        break;
    case UAMSG_SHAREDCMDS:
        if ( ((const uamessage_sharedCmds *)p)->count > uamessage_sharedCmds::kPairs )
            return NetMsgCheck::BAD_FIELD;
        break;
    case UAMSG_SHAREDCELLS:
    {
        const uamessage_sharedCells *m = (const uamessage_sharedCells *)p;
        if ( m->count > uamessage_sharedCells::kCells )
            return NetMsgCheck::BAD_FIELD;
        for (int i = 0; i < m->count; i++)
            if ( m->cells[i].owner > 7 || m->cells[i].index >= yw->_mapSize.x * yw->_mapSize.y )
                return NetMsgCheck::BAD_FIELD;
        break;
    }
    case UAMSG_SHARED:
    {
        const uamessage_shared *m = (const uamessage_shared *)p;
        if ( m->kind == uamessage_shared::KIND_UPGRADE &&
             (m->value[0] < 0 || m->value[1] < 0 || m->value[0] >= yw->_mapSize.x || m->value[1] >= yw->_mapSize.y ||
              m->value[2] < 0 || (size_t)m->value[2] >= yw->_techUpgrades.size()) )
            return NetMsgCheck::BAD_FIELD;
        if ( (m->kind == uamessage_shared::KIND_BUILT || m->kind == uamessage_shared::KIND_START) &&
             (m->value[0] < 0 || m->value[1] < 0 || m->value[0] >= yw->_mapSize.x || m->value[1] >= yw->_mapSize.y ||
              m->value[2] < 0 || (size_t)m->value[2] >= yw->_buildProtos.size() || m->value[3] < 0 || m->value[3] > 7) )
            return NetMsgCheck::BAD_FIELD;
        break;
    }
    default:
        break;
    }
    return NetMsgCheck::OK;
}

void yw_netDropped(NC_STACK_ypaworld *yw, NetMsgCheck::Result r, uint32_t msgID, const std::string &sender, size_t left)
{
    g_netDropped.Add(r);
    if ( g_netDropped.total <= 50 || (g_netDropped.total % 100) == 0 )
    {
        log_netlog("[NET-CHECK] dropped message %u from %s: %s (%u bytes left in packet; %u dropped so far)\n",
                   msgID, sender.c_str(), NetMsgCheck::Why(r), (unsigned)left, g_netDropped.total);
        printf("[NET-CHECK] dropped message %u from %s: %s (%u dropped so far)\n", msgID, sender.c_str(),
               NetMsgCheck::Why(r), g_netDropped.total);
        fflush(stdout);
    }
}

NetDigest::State yw_netLocalDigest(NC_STACK_ypaworld *yw)
{
    NetDigest::State s;
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
    {
        if ( robo->_bact_type != BACT_TYPES_ROBO || robo->_owner > 7 )
            continue;
        if ( robo->_status != BACT_STATUS_DEAD )
        {
            const long long e = (long long)s.energy[robo->_owner] + robo->_energy;
            s.energy[robo->_owner] = (int)std::max(0LL, std::min(e, 2000000000LL));
        }
        for ( NC_STACK_ypabact *comm : robo->_kidList )
        {
            if ( comm->_status != BACT_STATUS_DEAD )
                s.units[robo->_owner]++;
            for ( NC_STACK_ypabact *u : comm->_kidList )
                if ( u->_status != BACT_STATUS_DEAD )
                    s.units[robo->_owner]++;
        }
    }
    for ( const cellArea &c : yw->_cells )
        if ( c.owner < 8 )
            s.sectors[c.owner]++;
    return s;
}

std::string yw_netDigestText(const NetDigest::State &mine, const NetDigest::State &theirs)
{
    std::string u, s;
    for (int o = 0; o < 8; o++)
    {
        if ( mine.units[o] || theirs.units[o] || mine.energy[o] || theirs.energy[o] )
            u += fmt::sprintf(" %d:%d/%d", o, mine.units[o], theirs.units[o]);
        if ( mine.sectors[o] || theirs.sectors[o] )
            s += fmt::sprintf(" %d:%d/%d", o, mine.sectors[o], theirs.sectors[o]);
    }
    return "units" + u + " sectors" + s;
}

void yw_netSendDigest(NC_STACK_ypaworld *yw)
{
    const NetDigest::State s = yw_netLocalDigest(yw);
    uamessage_digest m;
    m.msgID = UAMSG_DIGEST;
    m.owner = yw->_GameShell->netPlayerOwner;
    m.seq = ++g_digestSeq;
    m.gameTime = yw->_timeStamp;
    for (int o = 0; o < 8; o++)
    {
        m.units[o] = (uint16_t)std::min(s.units[o], 65535);
        m.sectors[o] = (uint16_t)std::min(s.sectors[o], 65535);
        m.energy[o] = s.energy[o];
    }
    m.dropped = g_netDropped.total;
    yw->NetBroadcastMessage(&m, sizeof(m), true);
}

#ifdef UA_TEST_HOOKS
// Test aids of the network smoke test (tools/net-smoke). Inert unless set.
//   UA_MP_QUIT_AFTER=<s>     leave the mission after <s> s of play, then quit the game from the menu
//   UA_TEST_NET_DATA=<n>     pretend to have other game data (the data checksum is changed by <n>)
//   UA_TEST_NET_GARBAGE=1    20 s into the mission, send five malformed messages (each must be dropped elsewhere)
bool g_testQuitWanted = false;
int g_testCellX = -1, g_testCellY = -1;      // UA_TEST_SHARED_BUILD: the building's sector
bool g_testBadRoot = false;                  // UA_TEST_SHARED_BADROOT: the next full update names no station
uint32_t g_hdrSent = 0, g_hdrDirty = 0;
uint32_t g_testStartedAt = 0;
uint32_t g_testDupId = 0;                    // UA_TEST_SHARED_DUPID: the id the next station update reuses
}
int g_netTestLoadDelay = 0, g_netTestLoadLevel = 0;   // UA_TEST_SHARED_LOAD_DELAY (counted down in the menu, yw_func2.cpp)
namespace {                // UA_MP_QUIT_AFTER: when the mission started (a new mission starts it again)   // messages sent outside a shared session; of them with reserved bytes set

void yw_netTestMissionFrame(NC_STACK_ypaworld *yw)
{
    static int quitAfterMs = -1;
    static bool garbage = false;
    if ( quitAfterMs < 0 )
    {
        const char *q = getenv("UA_MP_QUIT_AFTER");
        quitAfterMs = (q && q[0]) ? atoi(q) * 1000 : 0;
        const char *g = getenv("UA_TEST_NET_GARBAGE");
        garbage = g && atoi(g) != 0;
    }
    if ( !yw->_isNetGameStarted )
        return;
    uint32_t &startedAt = g_testStartedAt;
    static bool garbageSent = false;
    if ( startedAt == 0 )
        startedAt = SDL_GetTicks() ? SDL_GetTicks() : 1;
    const uint32_t played = SDL_GetTicks() - startedAt;

    if ( garbage && !garbageSent && played > 20000 )
    {
        garbageSent = true;
        uint8_t pkt[64];
        auto send = [&](uint32_t id, uint8_t owner, size_t len, uint32_t lvl) {
            memset(pkt, 0, sizeof(pkt));
            memcpy(pkt, &id, 4);
            pkt[NetMsgCheck::kOwnerOffset] = owner;
            if ( lvl )
                memcpy(pkt + 16, &lvl, 4);
            yw->_netDriver->BroadcastLowLevel(pkt, len, true);
        };
        send(UAMSG_BASE + 99, yw->_GameShell->netPlayerOwner, 32, 0);         // unknown id
        send(UAMSG_DEAD, yw->_GameShell->netPlayerOwner, 20, 0);              // truncated
        send(UAMSG_ENDBEAM, 200, sizeof(uamessage_endBeam), 0);              // owner out of range
        send(UAMSG_LOAD, 0, sizeof(uamessage_load), 999);                    // level id out of range
        send(UAMSG_SCORE, yw->_GameShell->netPlayerOwner, 10, 0);             // shorter than a header
        printf("[NET-TEST] sent 5 malformed messages\n");
        fflush(stdout);
    }

    // UA_TEST_NET_ASKUPDATE=<s> (a guest in a versus game): ask the host for a full update at <s> s of play
    // UA_TEST_NET_SHAREDID=<s> (a host outside a shared session): a packet with a shared-station message in front of a
    // chat line at <s> s (the receiver must cut the packet at the unknown id, as the base game does)
    {
        static int askAt = -2, probeAt = -2;
        if ( askAt == -2 )
        {
            const char *a = getenv("UA_TEST_NET_ASKUPDATE");
            const char *b = getenv("UA_TEST_NET_SHAREDID");
            askAt = a ? atoi(a) : -1;
            probeAt = b ? atoi(b) : -1;
        }
        const UserData *gs = yw->_GameShell;
        if ( askAt >= 0 && !gs->isHost && !g_netShared.Active() && played >= (uint32_t)askAt * 1000 )
        {
            askAt = -1;
            const std::string host = yw->_netDriver->HostName();
            g_updateAsked.Allow(host, SDL_GetTicks(), kUpdateGapMs);
            uamessage_requpdate r;
            r.msgID = UAMSG_REQUPDATE;
            r.owner = gs->netPlayerOwner;
            yw->NetSendMessage(&r, sizeof(r), host, true);
            printf("[NET-TEST] asked the host for a full update (%s game)\n", g_netShared.Active() ? "shared" : "versus");
        }
        if ( probeAt >= 0 && gs->isHost && !g_netShared.Active() && played >= (uint32_t)probeAt * 1000 )
        {
            probeAt = -1;
            uint8_t pkt[sizeof(uamessage_shared) + sizeof(uamessage_message)];
            uamessage_shared sh;
            sh.msgID = UAMSG_SHARED;
            sh.owner = gs->netPlayerOwner;
            sh.kind = uamessage_shared::KIND_STATION;
            uamessage_message chat;
            chat.msgID = UAMSG_MESSAGE;
            chat.owner = gs->netPlayerOwner;
            strncpy(chat.message, "SHARED-ID PROBE", sizeof(chat.message) - 1);
            memcpy(pkt, &sh, sizeof(sh));
            memcpy(pkt + sizeof(sh), &chat, sizeof(chat));
            yw->_netDriver->FlushBroadcastBuffer();
            yw->_netDriver->BroadcastLowLevel(pkt, sizeof(pkt), true);
            printf("[NET-TEST] host sent a packet: a shared-station message, then a chat line (versus game)\n");
        }
    }

    if ( quitAfterMs > 0 && played >= (uint32_t)quitAfterMs && !g_testQuitWanted )
    {
        g_testQuitWanted = true;
        printf("[NET-TEST] leaving the mission after %u ms of play\n", played);
        printf("[NET-HDR] %s game: %u messages sent outside a shared session, %u with reserved header bytes set\n",
               g_netShared.Active() ? "shared" : "versus", g_hdrSent, g_hdrDirty);
        g_hdrSent = g_hdrDirty = 0;
        printf("[NET-STATS] received: new units %u, building units %u, weapons %u, unit energy %u, deaths %u, sector hits %u,"
               " impulses %u, builds %u, station deaths %u, unit data %u; dropped %u; limits exceeded (counted only): %s\n",
               g_recvCount[1], g_recvCount[13], g_recvCount[4], g_recvCount[10], g_recvCount[9], g_recvCount[11],
               g_recvCount[26], g_recvCount[12], g_recvCount[16], g_recvCount[6] + g_recvCount[7], g_netDropped.total,
               yw_netUnprovenText().c_str());
        fflush(stdout);
        yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
    }
}
#endif

}

bool yw_NetAllDataConfirmed(NC_STACK_ypaworld *yw, std::string *waitingFor)
{
    UserData *gs = yw->_GameShell;
    const int n = std::min<int>(yw->_netDriver->GetPlayerCount(), gs->lobbyPlayers.size());
    for (int i = 0; i < n; i++)
    {
        const std::string name = yw->_netDriver->GetPlayerName(i);
        if ( name.empty() || StriCmp(name, gs->netPlayerName) == 0 )
            continue;
        const int32_t li = yw->_netDriver->GetPlayerIndex(name);
        const uint32_t sum = (li >= 0 && li < (int32_t)gs->lobbyPlayers.size()) ? gs->lobbyPlayers[li].DataChecksum : 0;
        if ( gs->netCRC == 0 || sum == 0 || sum != gs->netCRC || yw->_netDriver->KickPending(name) )
        {
            if ( waitingFor )
                *waitingFor = name;
            return false;
        }
    }
    return true;
}

#ifdef UA_TEST_HOOKS
void yw_NetTestNewMission()
{
    g_testQuitWanted = false;
    g_testStartedAt = 0;
}
#endif

bool yw_NetTestQuitWanted()
{
#ifdef UA_TEST_HOOKS
    return g_testQuitWanted;
#else
    return false;
#endif
}

#ifdef UA_TEST_HOOKS
void yw_NetTestCountHeader(const uamessage_base *m)
{
    const uint8_t *b = (const uint8_t *)m;
    g_hdrSent++;
    if ( b[8] | b[9] | b[10] | b[11] | b[13] | b[14] | b[15] )
    {
        if ( ++g_hdrDirty <= 5 )
            printf("[NET-HDR] message %u left with reserved header bytes set\n", m->msgID);
    }
}
#endif

// Test aid UA_MP_QUIT_AFTER on a shared station's guest: its mission ended from the host's side; the game quits from
// the menu as after its own timer
static void yw_netSharedTestQuit()
{
#ifdef UA_TEST_HOOKS
    if ( getenv("UA_MP_QUIT_AFTER") )
        g_testQuitWanted = true;
#endif
}

float maxSpeed = 0.0;

const int netDebug_NUM = 4000;
int netDebug_CREATE_CNT = 0;
uint32_t netDebug_CREATED[7][netDebug_NUM];
int netDebug_DESTROY_CNT = 0;
uint32_t netDebug_DESTROYED[7][netDebug_NUM];

void netDebug_AddCreated(uint8_t owner, uint32_t id)
{
    if ( netDebug_CREATE_CNT >= netDebug_NUM )
        netDebug_CREATE_CNT = 0;

    netDebug_CREATED[owner][ netDebug_CREATE_CNT ] = id;
    netDebug_CREATE_CNT++;
}

void netDebug_addDestroyed(uint8_t owner, uint32_t id)
{
    if ( netDebug_DESTROY_CNT >= netDebug_NUM )
        netDebug_DESTROY_CNT = 0;

    netDebug_DESTROYED[ owner ][ netDebug_DESTROY_CNT ] = id;
    netDebug_DESTROY_CNT++;
}

void yw_netReportError(NC_STACK_ypabact *host, uint32_t id)
{
    NC_STACK_ypaworld *ywo = host->getBACT_pWorld();

    if ( ywo->_userRobo != host )
    {
        bool created = false;
        for (int i = 0; i < netDebug_CREATE_CNT; i++)
        {
            if ( netDebug_CREATED[host->_owner][i] == id )
            {
                created = true;
                break;
            }
        }

        if ( created )
            log_netlog("\n--- shadow vehicle %d was created\n", id);
        else
            log_netlog("\n--- shadow vehicle %d was NOT created\n", id);

        bool destroyed = false;
        for (int i = 0; i < netDebug_DESTROY_CNT; i++)
        {
            if ( netDebug_DESTROYED[host->_owner][i] == id )
            {
                destroyed = true;
                break;
            }
        }

        if ( destroyed )
            log_netlog("\n--- shadow vehicle %d was just destroyed\n", id);
        else
            log_netlog("\n--- shadow vehicle %d was NOT destroyed\n", id);
    }
}


// The gameplay data fingerprint of a network level (src/net_fingerprint.h): the level file, what it includes,
// its set description and the rules scripts, as text without carriage returns, names in lower case, a missing
// file marked as such. The original data only: the graphics pack and the chosen look do not change it.
static bool yw_netReadText(const std::string &name, std::string *out)
{
    FSMgr::FileHandle *fil = uaOpenFileAlloc(name, "rb");
    if ( !fil )
    {
        printf("[NET-DATA] fingerprint: %s not found (counted as missing)\n", name.c_str());
        return false;
    }
    char buf[4096];
    size_t got;
    while ( (got = fil->read(buf, sizeof(buf))) != 0 )
    {
        if ( out->size() + got > (8u << 20) )
        {
            printf("[NET-DATA] fingerprint: %s is larger than 8 MB; only its first 8 MB are compared\n", name.c_str());
            break;
        }
        out->append(buf, got);
    }
    delete fil;
    return true;
}

// The shared data check of a level as SendCRC computes it (0: a mission file could not be read here), without sending it:
// a saved co-op game records its mission's and is resumed only on the same (src/coop_save.h)
uint32_t yw_NetMissionCheck(NC_STACK_ypaworld *yw, int lvlid)
{
    static const std::vector<std::string> rules = {
        "data:scripts/feinde.scr", "data:scripts/user.scr", "data:scripts/weap_f.scr", "data:scripts/weap_u.scr",
        "data:scripts/net_robo.scr", "data:scripts/net_bldg.scr", "data:scripts/flaks.scr", "data:scripts/net_ypa.scr",
        "data:scripts/inetrobo.scr" };
    bool complete = true;
    std::string levelFile = fmt::sprintf("levels:single/L%02d%02d.ldf", lvlid, lvlid);
    if ( lvlid > 0 && lvlid < (int)yw->_globalMapRegions.MapRegions.size() )
    {
        const TMapRegionInfo &mi = yw->_globalMapRegions.MapRegions[lvlid];
        if ( !mi.MapDirectory.empty() && mi.Status != TMapRegionInfo::STATUS_NETWORK )
            levelFile = mi.MapDirectory;
    }
    uint32_t crc = NetFingerprint::Compute(levelFile, rules, yw_netReadText, &complete);
    bool ok = false;
    const uint32_t more = CoopPage::MissionDataSum(yw, levelFile, &ok);
    if ( !ok )
        return 0;
    crc = crc * 31u + more;
    crc = crc * 31u + CoopManifestNet::DataIdentity();
#ifdef UA_TEST_HOOKS
    if ( const char *salt = getenv("UA_TEST_NET_DATA") )   // test aid: pretend to have other game data (as SendCRC)
        crc += (uint32_t)atoi(salt);
    // test aid UA_TEST_SAVE_MISSION_SALT=<n>: this mission's data reads as changed since a save was made (the lobby's own data
    // check is not touched: the players still match each other)
    if ( const char *salt = getenv("UA_TEST_SAVE_MISSION_SALT") )
        crc += (uint32_t)atoi(salt);
#endif
    return crc;
}

void NC_STACK_ypaworld::SendCRC(int lvlid)
{
    static const std::vector<std::string> rules = {
        "data:scripts/feinde.scr", "data:scripts/user.scr", "data:scripts/weap_f.scr", "data:scripts/weap_u.scr",
        "data:scripts/net_robo.scr", "data:scripts/net_bldg.scr", "data:scripts/flaks.scr", "data:scripts/net_ypa.scr",
        "data:scripts/inetrobo.scr" };
    bool complete = true;
    // a shared station plays a single-player mission (src/net_shared.h): its file, wherever this install has it (a
    // computer without it fingerprints a missing file, and the host refuses it)
    std::string levelFile = fmt::sprintf("levels:multi/L%02d%02d.ldf", lvlid, lvlid);
    if ( g_netShared.Active() )
    {
        levelFile = fmt::sprintf("levels:single/L%02d%02d.ldf", lvlid, lvlid);
        if ( lvlid > 0 && lvlid < (int)_globalMapRegions.MapRegions.size() )
        {
            const TMapRegionInfo &mi = _globalMapRegions.MapRegions[lvlid];
            if ( !mi.MapDirectory.empty() && mi.Status != TMapRegionInfo::STATUS_NETWORK )
                levelFile = mi.MapDirectory;
        }
        if ( g_netShared.levelMissing )
            printf("[SHARED] this computer does not have campaign level %d: its data check will fail\n", lvlid);
    }
    // a shared guest checks its data only on the host's campaign state, in the host's campaign (src/coop_manifest_net.h):
    // a check of the mission in another campaign would refuse its join
    if ( g_netShared.Active() && CoopManifestNet::GuestDataCheckWaits() )
        return;
    uint32_t crc = NetFingerprint::Compute(levelFile, rules, yw_netReadText, &complete);
    if ( !complete )
        printf("[NET-DATA] fingerprint: more than %d files; the rest are not compared\n", (int)NetFingerprint::kMaxFiles);
    if ( g_netShared.Active() )
    {
        // a shared station also compares the map pictures and prototype scripts the mission loads (src/coop_page.h);
        // one that cannot be read here: the host never confirms anybody (0), a guest's check fails (1)
        bool ok = false;
        const uint32_t more = CoopPage::MissionDataSum(this, levelFile, &ok);
        crc = ok ? crc * 31u + more : (g_netShared.Host() ? 0u : 1u);
        // ... and the campaign's identity: the same mission number in two campaigns, or one campaign's other data
        if ( ok )
            crc = crc * 31u + CoopManifestNet::DataIdentity();
    }

#ifdef UA_TEST_HOOKS
    if ( const char *salt = getenv("UA_TEST_NET_DATA") )   // test aid: pretend to have other game data
        crc += (uint32_t)atoi(salt);
#endif

    _GameShell->netCRC = crc;

    uamessage_crc crcmsg;
    crcmsg.msgID = UAMSG_CRC;
    crcmsg.owner = _GameShell->netPlayerOwner;
    crcmsg.checksum = crc;
    crcmsg.lvlID = lvlid;

#ifdef UA_TEST_HOOKS
    if ( getenv("UA_TEST_NO_CRC") )   // test aid: this computer is still checking its data (its report never goes)
    {
        printf("[NET-TEST] the data check report is withheld\n");
        return;
    }
#endif
    NetBroadcastMessage(&crcmsg, sizeof(crcmsg), true);
}

void yw_CheckCRCs(NC_STACK_ypaworld *yw)
{
    UserData *usr = yw->_GameShell;

    std::string strs[4];

    if ( usr->takTime > 0 )
    {
        usr->takTime -= usr->DTime;
    }
    else
    {
        usr->takTime = 15000;

        int plCnt = yw->_netDriver->GetPlayerCount();
        if ( plCnt > (int)yw->_GameShell->lobbyPlayers.size() )
            plCnt = yw->_GameShell->lobbyPlayers.size();   // never past the lobby's places (or the 4 warning lines)

        bool err = false;
        int errmsg = 0;

        for (int i = 0; i < plCnt; i++)
        {
            UserData::TNetPlayerLobbyData &pl = yw->_GameShell->lobbyPlayers[i];
            if ( StriCmp(yw->_GameShell->netPlayerName, pl.Name) &&
                    usr->netCRC != pl.DataChecksum &&
                    pl.DataChecksum != 0 &&
                    usr->netCRC != 0 )
            {
                err = true;
                strs[errmsg] = fmt::sprintf("%s %s", pl.Name, Locale::Text::Advanced(Locale::ADV_HASHMISS) );
                errmsg++;
            }
        }

        if ( err )
        {
            const std::string lngstr = Locale::Text::Advanced(Locale::ADV_COMPUTER);

            for (int i = 0; i < errmsg; i++)
            {
                sub_4D0C24(yw, lngstr, strs[i]);
            }
        }
    }
}


NC_STACK_ypabact * NC_STACK_ypaworld::yw_getHostByOwner(uint8_t owner)
{
    for( NC_STACK_ypabact* &bct : _unitsList )
    {
        if ( bct->_owner == owner && bct->_bact_type == BACT_TYPES_ROBO )
            return bct;
    }

    return NULL;
}

static NC_STACK_ypabact * yw_netFindInTree(NC_STACK_ypabact *host, uint32_t id)
{
    if ( id == host->_gid )
        return host;

    for( NC_STACK_ypabact* &comm : host->_kidList )
    {
        if ( id == comm->_gid )
            return comm;

        for( NC_STACK_ypabact* &unit : comm->_kidList )
        {
            if ( unit->_gid == id)
                return unit;
        }
    }
    return NULL;
}

// a unit anywhere in a station's tree (four levels, as the reorder search), quietly
static bool yw_netTreeHas(NC_STACK_ypabact *host, uint32_t id)
{
    if ( host->_gid == id )
        return true;
    for ( NC_STACK_ypabact *a : host->_kidList )
    {
        if ( a->_gid == id )
            return true;
        for ( NC_STACK_ypabact *b : a->_kidList )
        {
            if ( b->_gid == id )
                return true;
            for ( NC_STACK_ypabact *c : b->_kidList )
                if ( c->_gid == id )
                    return true;
        }
    }
    return false;
}

NC_STACK_ypabact * NetGetBactByID(NC_STACK_ypabact *host, uint32_t id)
{
    if ( NC_STACK_ypabact *b = yw_netFindInTree(host, id) )
        return b;

    // shared station: a campaign mission can have several stations of one owner; messages name the owner only
    if ( g_netShared.Active() )
    {
        for ( NC_STACK_ypabact *robo : host->getBACT_pWorld()->_unitsList )
            if ( robo != host && robo->_bact_type == BACT_TYPES_ROBO && robo->_owner == host->_owner )
                if ( NC_STACK_ypabact *b = yw_netFindInTree(robo, id) )
                    return b;
    }

    yw_netReportError(host, id);

    return NULL;
}

void yw_netBakeVhcl(NC_STACK_ypabact *bact, uamessage_vhclData *dat, int id, int interpolate)
{
    vhcldata *common = NULL;
    vhcldataE *extended = NULL;

    if ( id >= 1024 )
    {
        log_netlog("Vehicle Buffer overflow!!! more than 500 vehicles\n");
        return;
    }

    if ( interpolate )
    {
        uamessage_vhclDataI *datI = static_cast<uamessage_vhclDataI *>(dat);
        if (datI)
        {
            common = &datI->data[id];
        }
    }
    else
    {
        uamessage_vhclDataE *datE = static_cast<uamessage_vhclDataE *>(dat);
        if (datE)
        {
            common = &datE->data[id];
            extended = &datE->data[id];
        }
    }

    if (!common)
    {
        log_netlog("yw_netBakeVhcl ERROR #1\n");
        return;
    }

    common->pos_x = (int32_t)bact->_position.x / 2;
    common->pos_y = (int32_t)bact->_position.y / 2;
    common->pos_z = (int32_t)bact->_position.z / 2;

    if ( !interpolate && extended)
    {
        extended->speed = bact->_fly_dir * bact->_fly_dir_length;
    }

    if ( bact->getBACT_viewer() && (bact->_status_flg & BACT_STFLAG_LAND) )
    {
        float len = bact->_viewer_overeof - bact->_overeof;
        common->pos_y += (int32_t)len / 2;
    }

    if ( bact->_bact_type == BACT_TYPES_GUN )
    {
        common->pos_x = (int32_t)bact->_old_pos.x / 2;
        common->pos_y = (int32_t)bact->_old_pos.y / 2;
        common->pos_z = (int32_t)bact->_old_pos.z / 2;

        common->specialinfo |= vhcldata::SI_YPAGUN;
    }
    else
    {
        common->specialinfo &= ~vhcldata::SI_YPAGUN;
    }

    vec3d out = bact->_rotation.GetEuler();

    common->roll = out.x * C_127_2PI;
    common->pitch = out.y * C_127_2PI;
    common->yaw = out.z * C_127_2PI;

    common->specialinfo &= ~vhcldata::SI_UNK;
    common->ident = bact->_gid;

    if ( bact->_status_flg & BACT_STFLAG_NORENDER )
        common->specialinfo |= vhcldata::SI_NORENDER;
    else
        common->specialinfo &= ~vhcldata::SI_NORENDER;

    if ( bact->_status_flg & BACT_STFLAG_LAND )
        common->specialinfo |= vhcldata::SI_LAND;
    else
        common->specialinfo &= ~vhcldata::SI_LAND;

    if ( bact->_bact_type == BACT_TYPES_ROBO )
        common->specialinfo |= vhcldata::SI_ROBO;
    else
        common->specialinfo &= ~vhcldata::SI_ROBO;

    if ( bact->_status_flg & BACT_STFLAG_DSETTED )
        common->specialinfo |= vhcldata::SI_DSETTED;
    else
        common->specialinfo &= ~vhcldata::SI_DSETTED;

    bact->_status_flg &= ~BACT_STFLAG_DSETTED;

    common->energy = bact->_energy;
    common->vp = 0;
}

bool yw_prepareVHCLDataOf(NC_STACK_ypaworld *yw, uamessage_vhclData *dat, NC_STACK_ypabact *fndRobo);

bool yw_prepareVHCLData(NC_STACK_ypaworld *yw, uamessage_vhclData *dat)
{
    NC_STACK_ypabact *fndRobo = NULL;

    for( NC_STACK_ypabact* &robo : yw->_unitsList)
    {
        if ( yw->_userRobo == robo )
        {
            fndRobo = robo;
            break;
        }
    }

    if ( !fndRobo )
    {
        log_netlog("CollectVehicleData: My Robo doesn't exist!\n");
        return false;
    }

    return yw_prepareVHCLDataOf(yw, dat, fndRobo);
}

// One station's tree (the shared station's host sends one per station)
bool yw_prepareVHCLDataOf(NC_STACK_ypaworld *yw, uamessage_vhclData *dat, NC_STACK_ypabact *fndRobo)
{
    yw_netBakeVhcl(fndRobo, dat, 0, yw->_netInterpolate);
    dat->owner = fndRobo->_owner;

    int num = 1;

    for( NC_STACK_ypabact* &comm : fndRobo->_kidList )
    {
        if (num >= 1023)
            break;

        yw_netBakeVhcl(comm, dat, num, yw->_netInterpolate);
        num++;

        for( NC_STACK_ypabact* &unit : comm->_kidList )
        {
            if ( num >= 1023 )
                break;
            yw_netBakeVhcl(unit, dat, num, yw->_netInterpolate);

            num++;
        }
    }

    dat->hdr.number = num;

    if (yw->_netInterpolate )
    {
        uamessage_vhclDataI *datI = static_cast<uamessage_vhclDataI *>(dat);
        for(int i = 0; i < datI->hdr.number; i++)
        {
            if ( datI->data[i].ident < 0xFFFF )
                log_netlog("\n+++ CVD: i send nonsens! (ident %d)\n", datI->data[i].ident);
        }
    }
    else
        log_netlog("\n+++ CVD: Extrapolating ????\n");

    return true;
}

void yw_cleanPlayer(NC_STACK_ypaworld *yw, const std::string &name, uint8_t owner, uint8_t mode)
{
    if ( g_netShared.Active() )
    {
        // shared station: every player is the same station; a player leaving removes nothing of the world
        log_netlog("[SHARED] %s leaves; nothing of the world is removed\n", name.c_str());
        return;
    }
    uint8_t own;
    if ( mode )
    {
        own = owner;
    }
    else
    {
        own = 0;

        while (true)
        {
            if (own >= 8)
            {
                log_netlog("destroy player: robo of player %s not found!\n", name.c_str());
                log_netlog("In cases of trouble with other players this is no problem\n");
                return;
            }

            if ( !StriCmp(yw->_GameShell->netPlayers[own].Name, name) && yw->_GameShell->netPlayers[own].DestroyFlags == 0 )
                break;

            own++;
        }
    }

    NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(own);
    if ( bhost )
    {
        yw->NetRemove(bhost);
        yw->_GameShell->netPlayers[own].DestroyFlags = 3;
    }
}

void NC_STACK_ypaworld::yw_netApplyVhclDataI(NC_STACK_ypabact *bact, uamessage_vhclDataI *dat, int id, uint32_t timestamp)
{
    if ( id < dat->hdr.number )
    {
        vec3d v49;
        v49.x = NetPos::UnpackX(dat->data[id].pos_x); // net_pos.h: big maps
        v49.y = NetPos::UnpackY(dat->data[id].pos_y);
        v49.z = NetPos::UnpackZ(dat->data[id].pos_z);

        if ( v49.x < 0.0 || v49.x > bact->_wrldSize.x || v49.z > 0.0 || v49.z < bact->_wrldSize.y )
            log_netlog(
                "\n+++ EVD: impossible position x %7.2f(%d) z %7.2f(%d) of object %d\n",
                v49.x,
                dat->data[id].pos_x,
                v49.z,
                dat->data[id].pos_z,
                bact->_gid);

        float dtime = dat->hdr.diffTime * 0.001;

        vec3d tmp = (v49 - bact->_old_pos) / (dtime * 6.0);

        bact->_fly_dir_length = tmp.normalise();

        if ( bact->_fly_dir_length > 0.0001 )
            bact->_fly_dir = tmp;

        bact->_position = bact->_old_pos;
        bact->_old_pos = v49;

        if ( dat->data[id].specialinfo & vhcldata::SI_DSETTED )
        {
            bact->_position = bact->_old_pos;
            bact->_fly_dir_length = 0;
        }

        vec3d v47 = vec3d(dat->data[id].roll, dat->data[id].pitch, dat->data[id].yaw)  *  C_2PI_127;

        mat3x3 out = mat3x3::Euler(v47);

        bact->_netDRot = (out - bact->_netRotation) / dtime;

        bact->_rotation = bact->_netRotation;
        bact->_netRotation = out;

        if ( dat->data[id].specialinfo & vhcldata::SI_NORENDER )
            bact->_status_flg |= BACT_STFLAG_NORENDER;

        if ( dat->data[id].specialinfo & vhcldata::SI_LAND )
            bact->_status_flg |= BACT_STFLAG_LAND;
        else
            bact->_status_flg &= ~BACT_STFLAG_LAND;

        bact->_lastFrmStamp = timestamp;
        bact->_energy = dat->data[id].energy;
    }
}

void NC_STACK_ypaworld::yw_netApplyVhclDataE(NC_STACK_ypabact *bact, uamessage_vhclDataE *dat, int id, uint32_t timestamp)
{
    if ( dat->hdr.number > id )
    {
        int32_t tmstmp = timestamp - bact->_lastFrmStamp;
        if ( tmstmp > 2 )
        {
            bact->_old_pos = bact->_position;

            bact->_position.x = NetPos::UnpackX(dat->data[id].pos_x); // net_pos.h: big maps
            bact->_position.y = NetPos::UnpackY(dat->data[id].pos_y);
            bact->_position.z = NetPos::UnpackZ(dat->data[id].pos_z);

            vec3d v73 = dat->data[id].speed;

            float dtime = tmstmp * 0.001;

            bact->_netDSpeed = (v73 - bact->_fly_dir * bact->_fly_dir_length) / dtime;

            float spd = bact->_netDSpeed.length();

            if ( spd > maxSpeed )
            {
                if ( bact->_bact_type != BACT_TYPES_MISSLE )
                {
                    log_netlog("d_speed max: %10.5f / class %d dof.v old %10.5f with net_time %4.3f\n", spd, bact->_bact_type, bact->_fly_dir_length, dtime);
                    maxSpeed = spd;
                }
            }

            if ( spd > 400.0 )
            {
                bact->_netDSpeed *= 4.0 / spd;
            }

            if ( bact->_bact_type != BACT_TYPES_GUN && bact->_bact_type != BACT_TYPES_ROBO )
            {
                bact->_fly_dir_length = v73.length();

                if ( bact->_fly_dir_length > 0.001 )
                {
                    bact->_fly_dir = v73 / bact->_fly_dir_length;
                }
            }
            else
            {
                bact->_fly_dir = (bact->_position - bact->_old_pos) / (dtime * 6.0);

                bact->_fly_dir_length = bact->_fly_dir.length();
                if ( bact->_fly_dir_length > 0.001 )
                {
                    bact->_fly_dir = bact->_fly_dir / bact->_fly_dir_length;
                }

                if ( bact->_bact_type == BACT_TYPES_ROBO )
                {
                    bact->_fly_dir.z = 0;
                    bact->_fly_dir.x = 0;
                }

                bact->_netDSpeed = vec3d(0.0, 0.0, 0.0);
            }

            if ( dat->data[id].specialinfo & vhcldata::SI_DSETTED )
            {
                bact->_old_pos = bact->_position;
                bact->_fly_dir_length = 0;
            }

            vec3d rot;
            rot.x = dat->data[id].roll * C_2PI_127;
            rot.y = dat->data[id].pitch * C_2PI_127;
            rot.z = dat->data[id].yaw * C_2PI_127;

            mat3x3 out = mat3x3::Euler(rot);

            bact->_netDRot = (out - bact->_netRotation) / dtime;

            bact->_rotation = out;
            bact->_netRotation = out;

            if ( dat->data[id].specialinfo & vhcldata::SI_NORENDER )
                bact->_status_flg |= BACT_STFLAG_NORENDER;

            if ( dat->data[id].specialinfo & vhcldata::SI_LAND )
                bact->_status_flg |= BACT_STFLAG_LAND;
            else
                bact->_status_flg &= ~BACT_STFLAG_LAND;

            bact->_lastFrmStamp = timestamp;

            if ( bact->_status_flg & BACT_STFLAG_LAND )
            {
                ypaworld_arg136 v69;
                v69.stPos = bact->_position;
                v69.vect = bact->_rotation.AxisY() * 200.0;
                v69.flags = 0;

                ypaworld_func136(&v69);

                if ( v69.isect )
                    bact->_position = v69.isectPos - bact->_rotation.AxisY() * bact->_overeof;
            }

            bact->_energy = dat->data[id].energy;
        }
    }
}

void NC_STACK_ypaworld::yw_processVhclDataMsgs(uamessage_vhclData *msg, NC_STACK_ypabact *host_node)
{
    uamessage_vhclDataI *datI = NULL;
    uamessage_vhclDataE *datE = NULL;

    if (_netInterpolate)
        datI = static_cast<uamessage_vhclDataI *>(msg);
    else
        datE = static_cast<uamessage_vhclDataE *>(msg);

    if (!datI && !datE)
    {
        log_netlog("yw_processVhclDataMsgs ERROR #1\n");
        return;
    }


    for(int i = msg->hdr.number - 1; i >= 0; i--)
    {
        NC_STACK_ypabact *bact = NULL;

        uint32_t ident = 0;

        if (datI)
            ident = datI->data[i].ident;
        else
            ident = datE->data[i].ident;

        bact = NetGetBactByID(host_node, ident);

        if ( !bact )
        {
            log_netlog("+++ EVD: Haven't found vehicle ident %d  from owner %d (%dsec)\n", ident, host_node->_owner, _timeStamp / 1000);
            if ( g_ghostIds.size() < kGhostIdsMax && g_ghostIds.insert(ident).second && g_ghostIds.size() <= 64 )
            {
                printf("[NET-GHOST] unknown unit id 0x%08x from owner %d at %d s (%d unknown ids so far)\n", ident,
                       host_node->_owner, _timeStamp / 1000, (int)g_ghostIds.size());
                fflush(stdout);
            }
            g_ghostLines++;
        }
        else if ( SharedPlay::GuestKeepsOwnState(bact, _netInterpolate ? datI->data[i].energy : datE->data[i].energy) )
        {
            // a shared station's guest drives this one itself (src/shared_play.h): only the host's energy is taken
        }
        else
        {
            if ( _netInterpolate )
                yw_netApplyVhclDataI(bact, datI, i, _timeStamp);
            else
                yw_netApplyVhclDataE(bact, datE, i, _timeStamp);
        }
    }
}

int yw_netGetUnitsCount(NC_STACK_ypabact *host)
{
    int count = 1 + host->_kidList.size();
    
    for ( NC_STACK_ypabact* &comm : host->_kidList )
        count += comm->_kidList.size();
    
    return count;
}



static NC_STACK_ypabact * yw_netGetMissileQuiet(NC_STACK_ypabact *host, uint32_t id)
{
    for (NC_STACK_ypamissile* &miss : host->_missiles_list)
        if ( miss->_gid == id )
            return miss;
    for ( NC_STACK_ypabact* &comm : host->_kidList )
    {
        for (NC_STACK_ypamissile* &miss : comm->_missiles_list)
            if ( miss->_gid == id )
                return miss;
        for ( NC_STACK_ypabact* &unit : comm->_kidList )
            for (NC_STACK_ypamissile* &miss : unit->_missiles_list)
                if ( miss->_gid == id )
                    return miss;
    }
    return NULL;
}

NC_STACK_ypabact * yw_netGetMissileByID(NC_STACK_ypabact *host, uint32_t id)
{
    for (NC_STACK_ypamissile* &miss : host->_missiles_list)
    {
        if ( miss->_gid == id )
            return miss;
    }

    for ( NC_STACK_ypabact* &comm : host->_kidList )
    {
        for (NC_STACK_ypamissile* &miss : comm->_missiles_list)
        {
            if ( miss->_gid == id )
                return miss;
        }

        for ( NC_STACK_ypabact* &unit : comm->_kidList )
        {
            for (NC_STACK_ypamissile* &miss : unit->_missiles_list)
            {
                if ( miss->_gid == id )
                    return miss;
            }
        }
    }

    yw_netReportError(host, id);

    return NULL;
}

NC_STACK_ypabact * yw_netGetMissileOfBact(NC_STACK_ypabact *host, uint32_t mslId, uint32_t bactId)
{
    if ( bactId == host->_gid )
    {
        for (NC_STACK_ypamissile* &miss : host->_missiles_list)
        {
            if ( mslId == miss->_gid )
                return miss;
        }
    }
    else
    {
        for (NC_STACK_ypabact* &comm : host->_kidList)
        {
            if ( bactId == comm->_gid )
            {
                for (NC_STACK_ypamissile* &miss : comm->_missiles_list)
                {
                    if ( mslId == miss->_gid )
                        return miss;
                }

                goto yw_netGetMissileOfBact_NOTFOUND;
            }

            for (NC_STACK_ypabact* &unit : comm->_kidList )
            {
                if ( unit->_gid == bactId)
                {
                    for (NC_STACK_ypamissile* &miss : unit->_missiles_list)
                    {
                        if ( mslId == miss->_gid )
                            return miss;
                    }

                    goto yw_netGetMissileOfBact_NOTFOUND;
                }
            }
        }
    }

yw_netGetMissileOfBact_NOTFOUND:

    yw_netReportError(host, mslId);

    return NULL;
}

void yw_netAddVhclUpdData(vhclUpdData *dat, uint8_t type, NC_STACK_ypabact *bact)
{
    dat->type = type;
    dat->pos = bact->_position;
    dat->status = bact->_status;
    dat->status_flg = bact->_status_flg;
    dat->gid = bact->_gid;
    dat->vhclID = bact->_vehicleID;
    dat->engy = bact->_energy;
    dat->pp[0] = 0;   // spare bytes: 0 in every game (the buffer is reused)
    dat->pp[1] = 0;

    vec3d out = bact->_rotation.GetEuler();

    dat->rot_x = out.x * C_127_2PI;
    dat->rot_y = out.y * C_127_2PI;
    dat->rot_z = out.z * C_127_2PI;
}

void yw_netUpdDataVhcl(vhclUpdData *dat, NC_STACK_ypabact *bact, char owner, NC_STACK_yparobo *host_station)
{
    bact->_owner = owner;

    bact->_rotation = mat3x3::Euler( vec3d(dat->rot_x, dat->rot_y, dat->rot_z) * C_2PI_127 );

    bact->_host_station = host_station;
    bact->_gid = dat->gid;
    bact->_energy = dat->engy;
    bact->_status_flg = dat->status_flg;
    bact->_status = dat->status;

    setState_msg sstt;

    if ( bact->_status_flg & BACT_STFLAG_DEATH2 )
    {
        sstt.newStatus = BACT_STATUS_NOPE;
        sstt.unsetFlags = 0;
        sstt.setFlags = BACT_STFLAG_DEATH2;
    }
    else if ( bact->_status_flg & BACT_STFLAG_FIRE )
    {
        sstt.newStatus = BACT_STATUS_NOPE;
        sstt.unsetFlags = 0;
        sstt.setFlags = BACT_STFLAG_FIRE;
    }
    else
    {
        sstt.unsetFlags = 0;
        sstt.setFlags = 0;
        sstt.newStatus = dat->status;
    }

    bact->SetStateInternal(&sstt);
    // a shared session: the state may set a value of its own (a dying unit's presentation); the host's is what counts
    if ( g_netShared.Active() )
        bact->_energy = dat->engy;
}


void yw_netSendUpdateOf(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bhost, const char *recvID);
// a shared host's reply to one guest's full update request goes to that connection (by id, never by name)
uint64_t g_netReplyConn = 0;
bool yw_netSendReply(NC_STACK_ypaworld *yw, uamessage_base *m, size_t size, const char *recvID)
{
    if ( g_netShared.Host() && g_netReplyConn )
        return CoopControl::MessageToSeat(yw, g_netShared.table.SeatOf(g_netReplyConn), m, size, true);
    return yw->NetSendMessage(m, size, recvID, true);
}

// Shared host: after a station's full update, the full command ids of every unit in it (48 per message); `emit` gets
// each message (the reply to a guest's request, or a late joiner's mission state: src/join_run_net.h)
template <typename Emit> static void yw_netCmdsOf(NC_STACK_ypabact *bhost, Emit emit, bool withStation = false)
{
    uamessage_sharedCmds m;
    m.msgID = UAMSG_SHAREDCMDS;
    m.owner = g_netShared.owner;
    m.level = g_netShared.level;
    m.station = bhost->_gid;
    {
        // the squad-id refresh carries the host's current regroup revision (a guest keeps a newer placement)
        const uint32_t rev = SharedPlay::CurrentReorderRev();
        m.scp[0] = (uint8_t)rev;
        m.scp[1] = (uint8_t)(rev >> 8);
        m.scp[2] = (uint8_t)(rev >> 16);
    }
    auto flush = [&]() {
        if ( m.count )
            emit(m);
        m.count = 0;
    };
    auto add = [&](NC_STACK_ypabact *u) {
        m.pairs[m.count].id = u->_gid;
        m.pairs[m.count].cmd = u->_commandID;
        if ( ++m.count == uamessage_sharedCmds::kPairs )
            flush();
    };
    if ( withStation )
        add(bhost);   // (a late joiner's mission state: the station's own number too)
    for ( NC_STACK_ypabact *comm : bhost->_kidList )
    {
        add(comm);
        for ( NC_STACK_ypabact *u : comm->_kidList )
            add(u);
    }
    flush();
}

static void yw_netSendCmdsOf(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bhost, const char *recvID)
{
    yw_netCmdsOf(bhost, [&](uamessage_sharedCmds &m) { yw_netSendReply(yw, &m, sizeof(m), recvID); });
}

void yw_netSendUpdate(NC_STACK_ypaworld *yw, uint8_t owner, const char *recvID)
{
    if ( !owner )
    {
        log_netlog("\n+++ UPD: Owner 0 requested update???\n");
        return;
    }

    if ( !recvID )
    {
        log_netlog("\n+++ UPD: No receiver given for Update\n");
        return;
    }

    NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(owner);

    if ( !bhost )
    {
        log_netlog("\n+++ UPD:No Robo found for owner %d/receiver %s\n", owner, recvID);
        return;
    }
    yw_netSendUpdateOf(yw, bhost, recvID);
}

// The whole tree of one station into `updinf` (records, end record, owner, size). In a shared session a station gun's
// record names its mount (spare byte 0: mount + 1; a versus game leaves both spare bytes 0, as before), so a receiver binds
// it to that mount and never to the n-th gun. `withMissiles` false: no projectile records (a late joiner's mission state
// carries them as records of their own).
static void yw_netBuildUpdateOf(NC_STACK_ypabact *bhost, uamessage_update &updinf, bool withMissiles = true)
{
    const uint8_t owner = bhost->_owner;

    // the end record always has its slot: records go up to index kLast - 1, the end record at kLast at most
    const int kLast = 1023;
    int numb = 1;

    yw_netAddVhclUpdData(updinf.data, 1, bhost);

    for(NC_STACK_ypamissile* &miss : bhost->_missiles_list )
    {
        if ( !withMissiles )
            break;
        yw_netAddVhclUpdData(&updinf.data[numb], 4, miss);

        numb++;

        if ( numb >= kLast )
            break;
    }

    for(NC_STACK_ypabact* &comnd : bhost->_kidList)
    {
        if ( numb >= kLast )
            break;
        bool isrobogun = false;

        if ( comnd->_bact_type == BACT_TYPES_GUN )
        {
            NC_STACK_ypagun *gn = dynamic_cast<NC_STACK_ypagun *>(comnd);
            if ( gn )
                isrobogun = gn->IsRoboGun();
        }

        if ( isrobogun )
        {
            yw_netAddVhclUpdData(&updinf.data[numb], 5, comnd);
            NC_STACK_ypagun *gm = dynamic_cast<NC_STACK_ypagun *>(comnd);
            if ( g_netShared.Active() && gm && gm->_roboMount >= 0 && gm->_roboMount < 255 )
                updinf.data[numb].pp[0] = (uint8_t)(gm->_roboMount + 1);   // its mount (dying guns too)
        }
        else
            yw_netAddVhclUpdData(&updinf.data[numb], 2, comnd);

        numb++;

        if ( numb >= kLast )
            break;

        for(NC_STACK_ypamissile* &miss : comnd->_missiles_list)
        {
            if ( !withMissiles )
                break;
            if ( numb >= kLast )
                break;
            yw_netAddVhclUpdData(&updinf.data[numb], 4, miss);

            numb++;

            if ( numb >= kLast )
                break;
        }

        for(NC_STACK_ypabact* &slv : comnd->_kidList)
        {
            if ( numb >= kLast )
                break;
            yw_netAddVhclUpdData(&updinf.data[numb], 3, slv);

            numb++;

            if ( numb >= kLast )
                break;

            for(NC_STACK_ypamissile* &miss : slv->_missiles_list)
            {
                if ( !withMissiles )
                    break;
                if ( numb >= kLast )
                    break;
                yw_netAddVhclUpdData(&updinf.data[numb], 4, miss);

                numb++;

                if ( numb >= kLast )
                    break;
            }
        }
    }

    updinf.data[numb].type = 0;
    updinf.data[numb].pp[0] = 0;   // the end record's spare bytes too (a longer update before left them in the buffer)
    updinf.data[numb].pp[1] = 0;
    numb++;

    updinf.owner = owner;
    updinf.sz = ((char *)&updinf.data[numb] - (char *)&updinf);

    updinf.msgID = UAMSG_UPDATE;
    updinf.num = numb;
}

// The whole tree of one station (the shared station's host sends one per station)
void yw_netSendUpdateOf(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bhost, const char *recvID)
{
    const uint8_t owner = bhost->_owner;
    static uamessage_update updinf;
    yw_netBuildUpdateOf(bhost, updinf);
    const int numb = (int)updinf.num;
    (void)numb;
#ifdef UA_TEST_HOOKS
    if ( g_testBadRoot )
        updinf.data[0].gid ^= 0x00400000;   // a station id that is not there
    if ( g_testDupId )
        for (int i = 1; i < numb; i++)
            if ( updinf.data[i].type == 2 )
            {
                printf("[NET-TEST] host: the update of station 0x%08x names unit 0x%08x as its squad 0x%08x\n", bhost->_gid,
                       g_testDupId, updinf.data[i].gid);
                updinf.data[i].gid = g_testDupId;   // a unit of another station of the same owner
                break;
            }
#endif

#ifdef UA_TEST_HOOKS
    if ( !g_netShared.Active() )
    {
        int spare = 0;
        for (int i = 0; i < numb; i++)
            spare += updinf.data[i].pp[0] != 0 || updinf.data[i].pp[1] != 0;
        printf("[NET-HDR] versus full update sent: %d records (the end record included), %d with spare bytes set\n", numb, spare);
    }
#endif
    if ( yw_netSendReply(yw, &updinf, updinf.sz, recvID) )
        log_netlog("\n+++ UPD: Ok, sent Update from owner %d to reciever %s\n", owner, recvID);
    if ( g_netShared.Host() )
        yw_netSendCmdsOf(yw, bhost, recvID);   // shared: the units' full command ids follow
    else
        log_netlog("\n+++ UPD: Send-Error. Hmmmm...\n");
}

static bool yw_netIsRoboGun(NC_STACK_ypabact *b)
{
    if ( !b || b->_bact_type != BACT_TYPES_GUN )
        return false;
    NC_STACK_ypagun *gn = dynamic_cast<NC_STACK_ypagun *>(b);
    return gn && gn->IsRoboGun();
}

// The whole update, checked before the old copy is removed (src/net_update_check.h)
static NetUpdateCheck::Verdict yw_netCheckUpdate(NC_STACK_ypaworld *yw, const uamessage_update *msg)
{
    static NetUpdateCheck::Record recs[NetUpdateCheck::kMaxRecords];
    const uint32_t num = msg->num;
    if ( num > NetUpdateCheck::kMaxRecords )
    {
        NetUpdateCheck::Verdict v;
        v.result = NetUpdateCheck::BAD_COUNT;
        return v;
    }
    for (uint32_t i = 0; i < num; i++)
    {
        recs[i].type = msg->data[i].type;
        recs[i].proto = msg->data[i].vhclID;
        recs[i].gid = msg->data[i].gid;
        recs[i].x = msg->data[i].pos.x;
        recs[i].y = msg->data[i].pos.y;
        recs[i].z = msg->data[i].pos.z;
    }
    NetUpdateCheck::Limits l;
    l.owner = msg->owner;
    l.vehicleProtos = yw->_vhclProtos.size();
    l.weaponProtos = yw->_weaponProtos.size();
    l.sizeX = yw->_mapSize.x * World::CVSectorLength;
    l.sizeZ = yw->_mapSize.y * World::CVSectorLength;
    const NetUpdateCheck::Verdict v = NetUpdateCheck::Check(recs, num, l);
    if ( v.offMap )
        yw_netUnproven("full-update position off the map or above the height cap");
    return v;
}

// Shared station: a station by its id (a campaign mission can have several stations of one owner)
static NC_STACK_ypabact *yw_netStationById(NC_STACK_ypaworld *yw, uint32_t gid)
{
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
        if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_gid == gid )
            return robo;
    return NULL;
}

// Shared guest, the update of the shared station itself: the station object stays (it is this machine's viewer and
// the interface's "my station"); everything under it but its own guns is replaced by the host's tree
static void yw_netClearUnderStation(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bct)
{
    std::vector<NC_STACK_ypabact *> kids(bct->_kidList.begin(), bct->_kidList.end());
    for ( NC_STACK_ypabact *cmnder : kids )
    {
        if ( yw_netIsRoboGun(cmnder) )
            continue;
        while ( !cmnder->_kidList.empty() )
        {
            NC_STACK_ypabact *slave = cmnder->_kidList.front();
            yw->NetReleaseMissiles(slave);
            slave->CleanAttackersTarget();
            yw->sub_4F1BE8(slave);
            slave->_status_flg |= BACT_STFLAG_DEATH1;
            slave->_status = BACT_STATUS_DEAD;
            yw->ypaworld_func144(slave);
        }
        yw->NetReleaseMissiles(cmnder);
        cmnder->CleanAttackersTarget();
        yw->sub_4F1BE8(cmnder);
        cmnder->_status_flg |= BACT_STFLAG_DEATH1;
        cmnder->_status = BACT_STATUS_DEAD;
        yw->ypaworld_func144(cmnder);
    }
}

// Shared session: a station gun for that mount of `robo`, made again as the station's prototype places it (a mount the
// host's tree names whose gun this machine no longer has). NULL: the mount or its prototype does not fit.
static NC_STACK_ypabact *yw_netMakeMountGun(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int mount, int proto)
{
    std::vector<World::TRoboGun> &guns = robo->GetGuns();
    if ( mount < 0 || (size_t)mount >= guns.size() || guns[mount].robo_gun_type != proto )
        return NULL;
    ypaworld_arg146 req;
    req.pos = robo->_position + robo->_rotation.Transpose().Transform(guns[mount].pos);
    req.vehicle_id = proto;
    NC_STACK_ypabact *g = yw->ypaworld_func146(&req);
    NC_STACK_ypagun *gg = dynamic_cast<NC_STACK_ypagun *>(g);
    if ( !gg )
    {
        if ( g )
            yw->ypaworld_func144(g);
        return NULL;
    }
    gg->ypagun_func128(guns[mount].dir, false);
    gg->setGUN_roboGun(1);
    gg->_roboMount = mount;
    g->_owner = robo->_owner;
    g->_host_station = robo;
    g->_aggr = 60;
    robo->AddSubject(g);
    guns[mount].gun_obj = g;
    log_netlog("RESTORE: station 0x%08x: the gun on mount %d made again\n", robo->_gid, mount);
    return g;
}

// Shared session: a station gun bound to its mount from the host's record. The mount carries it only while it lives (the
// host's mount lets go of a gun as it dies); a dying gun stays where the host has it, in that sector.
static void yw_netPlaceMountGun(NC_STACK_yparobo *robo, int mount, NC_STACK_ypabact *gun, const vhclUpdData *dat)
{
    const bool dying = (dat->status_flg & BACT_STFLAG_DEATH1) || dat->status == BACT_STATUS_DEAD;
    std::vector<World::TRoboGun> &guns = robo->GetGuns();
    for ( World::TRoboGun &rg : guns )
        if ( rg.gun_obj == gun )
            rg.gun_obj = NULL;
    if ( mount >= 0 && (size_t)mount < guns.size() )
        guns[mount].gun_obj = dying ? NULL : gun;
    if ( dying )
    {
        bact_arg80 a;
        a.pos = dat->pos;
        a.field_C = 2 | 4;   // exactly there (no level box, no height above its sector)
        gun->SetPosition(&a);
    }
}

// Shared session: every station gun record of a full update names a mount of that station with the prototype the
// station places there (checked before anything of the tree is replaced)
static bool yw_netMountsFit(NC_STACK_ypabact *bhost, const uamessage_update *msg)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(bhost);
    if ( !robo )
        return false;
    std::vector<World::TRoboGun> &guns = robo->GetGuns();
    for ( uint32_t i = 1; i < msg->num && msg->data[i].type != 0; i++ )
        if ( msg->data[i].type == 5 && msg->data[i].pp[0] )
        {
            const size_t m = (size_t)msg->data[i].pp[0] - 1;
            if ( m >= guns.size() || guns[m].robo_gun_type != msg->data[i].vhclID )
            {
                log_netlog("RESTORE: station 0x%08x: record %u names mount %d (prototype %d), which this station does not have\n",
                           robo->_gid, i, (int)m, (int)msg->data[i].vhclID);
                return false;
            }
        }
    return true;
}

bool yw_netRecvUpdate(NC_STACK_ypaworld *yw, uamessage_update *msg, int owner)
{
    NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(owner);
    bool keepStation = false;
    if ( g_netShared.Active() )
    {
        // the station the record names, and only that one (checked by the caller: yw_netSharedUpdateTarget)
        bhost = yw_netStationById(yw, msg->data[0].gid);
        if ( !bhost || bhost->_owner != owner )
            return false;
        keepStation = bhost == yw->_userRobo;
        if ( bhost->_vehicleID == msg->data[0].vhclID && !yw_netMountsFit(bhost, msg) )
            return false;
    }

    if ( bhost )
    {
        if ( keepStation )
        {
            SharedPlay::GuestBeforeResync(yw, bhost);   // the guest's vehicle and view leave the old tree first
            yw_netClearUnderStation(yw, bhost);
        }
        else
            yw->NetRemove(bhost);

        uint32_t id = 0;

        NC_STACK_yparobo *currHost = NULL;
        NC_STACK_ypabact *currComm = NULL;
        World::RefBactList *hostList = NULL;
        World::RefBactList::iterator hostLstIt;
        NC_STACK_ypabact *lastBct = NULL;
        // a shared session: station guns by their mount (the record's spare byte 0 is mount + 1); every local station gun
        // the host's tree does not name leaves at once (versus: the 1998 order, as before)
        const bool byMount = g_netShared.Active();
        std::map<int, NC_STACK_ypabact *> gunAt;
        std::set<NC_STACK_ypabact *> gunUsed;
        auto mapGuns = [&]() {
            gunAt.clear();
            if ( !currHost )
                return;
            for ( NC_STACK_ypabact *k : currHost->_kidList )
                if ( yw_netIsRoboGun(k) )
                {
                    NC_STACK_ypagun *g = static_cast<NC_STACK_ypagun *>(k);
                    if ( g->_roboMount >= 0 && !gunAt.count(g->_roboMount) )
                        gunAt[g->_roboMount] = k;
                }
        };

        while ( id < msg->num && msg->data[id].type != 0 )   // checked: the end record is at num - 1
        {
            ypaworld_arg146 newVhcl;
            ypaworld_arg146 newMiss;

            vhclUpdData *dat = &msg->data[id];

            switch ( dat->type )
            {
            case 1:
            if ( keepStation )
            {
                currHost = dynamic_cast<NC_STACK_yparobo *>(bhost);
                if ( !currHost )
                    return false;
                lastBct = currHost;
                hostList = &currHost->_kidList;
                hostLstIt = hostList->begin();
                while ( hostLstIt != hostList->end() && !yw_netIsRoboGun(*hostLstIt) )
                    hostLstIt++;
                if ( hostLstIt == hostList->end() )
                    hostList = NULL;
                currHost->_gid = dat->gid;
                currHost->_energy = dat->engy;
                if ( byMount )
                    mapGuns();
            }
            else
            {
                newVhcl.pos = dat->pos;
                newVhcl.vehicle_id = dat->vhclID;

                NC_STACK_ypabact *tmp = yw->ypaworld_func146(&newVhcl);

                currHost = dynamic_cast<NC_STACK_yparobo *>(tmp);

                if ( !currHost )
                {
                    log_netlog("RESTORE: Unable to create robo\n");
                    return false;
                }

                lastBct = currHost;

                hostList = &currHost->_kidList;

                // the first station gun of the new station: the type-5 records name them in this order
                hostLstIt = hostList->begin();
                while ( hostLstIt != hostList->end() && !yw_netIsRoboGun(*hostLstIt) )
                    hostLstIt++;

                if ( hostLstIt == hostList->end() )
                    hostList = NULL;

                if ( byMount )
                    yw->ypaworld_func134(currHost);   // (out of the dead-unit cache first, as below)

                yw_netUpdDataVhcl(dat, currHost, owner, NULL);

                if ( !byMount )
                    yw->ypaworld_func134(currHost);
                if ( byMount )
                    mapGuns();
            }
            break;

            case 5:
            {
                if ( byMount && dat->pp[0] )
                {
                    // the gun on that mount, once (made again when this machine no longer has one there); the
                    // projectiles that follow are its own
                    const int mount = (int)dat->pp[0] - 1;
                    auto it = gunAt.find(mount);
                    NC_STACK_ypabact *gun = it != gunAt.end() && !gunUsed.count(it->second) ? it->second : NULL;
                    if ( !gun && it == gunAt.end() && currHost )
                        gun = yw_netMakeMountGun(yw, currHost, mount, dat->vhclID);
                    if ( !gun )
                    {
                        log_netlog("RESTORE: station 0x%08x has no gun on mount %d here\n", currHost ? currHost->_gid : 0u, mount);
                        lastBct = currHost;
                        break;
                    }
                    yw_netUpdDataVhcl(dat, gun, owner, currHost);
                    yw_netPlaceMountGun(currHost, mount, gun, dat);
                    gunUsed.insert(gun);
                    lastBct = gun;
                    break;
                }
                if ( !hostList || hostLstIt == hostList->end())
                    break;

                yw_netUpdDataVhcl(dat, *hostLstIt, owner, currHost);

                // on to the NEXT station gun (the 1998 search started at the gun just given its id and stopped
                // there, so every later record overwrote the same gun and the others kept ids nobody else knew)
                hostLstIt++;
                while ( hostLstIt != hostList->end() && !yw_netIsRoboGun(*hostLstIt) )
                    hostLstIt++;

                if ( hostLstIt == hostList->end() )
                    hostList = NULL;
            }
            break;

            case 2:
            {
                newVhcl.pos = dat->pos;
                newVhcl.vehicle_id = dat->vhclID;
                currComm = yw->ypaworld_func146(&newVhcl);

                if ( !currComm )
                {
                    log_netlog("RESTORE: Unable to create cmdr\n");
                    return false;
                }

                lastBct = currComm;

                // a shared session: out of the dead-unit cache first (a dying unit's state starts its death effects,
                // which make units from that cache and could take this very one back); versus as before
                if ( byMount )
                    currHost->AddSubject(currComm);

                yw_netUpdDataVhcl(dat, currComm, owner, currHost);

                if ( !byMount )
                    currHost->AddSubject(currComm);
            }
            break;

            case 3:
            {
                newVhcl.pos = dat->pos;
                newVhcl.vehicle_id = dat->vhclID;

                NC_STACK_ypabact *tmp = yw->ypaworld_func146(&newVhcl);
                if ( !tmp )
                {
                    log_netlog("RESTORE: Unable to create slave\n");
                    return false;
                }

                lastBct = tmp;

                if ( byMount )
                    currComm->AddSubject(tmp);   // (out of the dead-unit cache first, as above)

                yw_netUpdDataVhcl(dat, tmp, owner, currHost);

                if ( !byMount )
                    currComm->AddSubject(tmp);
#ifdef UA_TEST_HOOKS
                if ( g_netShared.Active() && (dat->status == BACT_STATUS_DEAD || currComm->_status == BACT_STATUS_DEAD) )
                    printf("[JOIN-TEST] restore: member %08x (status %d) under %08x (status %d, its parent %08x, station %08x)\n",
                           tmp->_gid, (int)tmp->_status, currComm->_gid, (int)currComm->_status,
                           currComm->_parent ? currComm->_parent->_gid : 0, currHost ? currHost->_gid : 0);
#endif
            }
            break;

            case 4:
            {
                newMiss.pos = dat->pos;
                newMiss.vehicle_id = dat->vhclID;
                NC_STACK_ypamissile *tmp = yw->ypaworld_func147(&newMiss);

                if ( !tmp )
                {
                    log_netlog("RESTORE: Unable to create weapon\n");
                    return false;
                }

                yw_netUpdDataVhcl(dat, tmp, owner, currHost);

                tmp->_kidRef.Detach();
                tmp->_parent = NULL;

                lastBct->_missiles_list.push_back(tmp);

                tmp->SetLauncherBact(lastBct);
            }
            break;

            default:
                break;
            }

            id++;
        }
        if ( byMount && currHost )
        {
            // a station gun of this machine that the host's tree does not name (gone there, alive or dying) leaves now: no
            // local gun keeps a place, an id or a state the host does not have
            std::vector<NC_STACK_ypabact *> gone;
            for ( NC_STACK_ypabact *k : currHost->_kidList )
                if ( yw_netIsRoboGun(k) && !gunUsed.count(k) )
                    gone.push_back(k);
            for ( NC_STACK_ypabact *g : gone )
            {
                for ( World::TRoboGun &rg : currHost->GetGuns() )
                    if ( rg.gun_obj == g )
                        rg.gun_obj = NULL;
                yw->NetReleaseMissiles(g);
                g->CleanAttackersTarget();
                yw->sub_4F1BE8(g);
                g->_status_flg |= BACT_STFLAG_DEATH1;
                g->_status = BACT_STATUS_DEAD;
                yw->ypaworld_func144(g);
            }
            if ( !gone.empty() )
                log_netlog("RESTORE: station 0x%08x: %d gun(s) the host does not have left here\n", currHost->_gid, (int)gone.size());
        }
    }
    return true;
}

NC_STACK_ypabact * yw_netFindReorderUnit(NC_STACK_ypabact *bact_host, uint32_t ID)
{
    if ( ID == bact_host->_gid )
        return bact_host;

    for ( NC_STACK_ypabact* &comm : bact_host->_kidList )
    {
        if ( ID == comm->_gid )
            return comm;

        for ( NC_STACK_ypabact* &unit : comm->_kidList )
        {
            if ( ID == unit->_gid )
                return unit;

            for ( NC_STACK_ypabact* &uniunit : unit->_kidList )
            {
                if ( ID == uniunit->_gid )
                    return uniunit;
            }
        }
    }

    yw_netReportError(bact_host, ID);
    return NULL;
}

// Shared station: the station at the root of a unit's tree (NULL when it hangs nowhere)
static NC_STACK_ypabact *yw_netRootOf(NC_STACK_ypabact *b)
{
    for (int depth = 0; b && depth < 8; depth++)
    {
        if ( b->_bact_type == BACT_TYPES_ROBO )
            return b;
        b = b->_parent;
    }
    return NULL;
}

// Shared station: a station of `owner` by its id (several stations can share an owner in a campaign mission); a
// versus game, or no id given: the owner's station as in 1998. NULL = no such station (the message is dropped).
static NC_STACK_ypabact *yw_netStationFor(NC_STACK_ypaworld *yw, uint8_t owner, uint32_t stationId)
{
    if ( !g_netShared.Active() )
        return yw->yw_getHostByOwner(owner);
    NC_STACK_ypabact *r = yw_netStationById(yw, stationId);
    if ( !r || r->_owner != owner )
    {
        log_netlog("[SHARED] no station 0x%08x of owner %d here: message dropped\n", stationId, (int)owner);
        return NULL;
    }
    return r;
}

// Shared station: a unit of `owner` anywhere in that owner's trees (lookups name the owner, not the station); the
// result's own station is in *root. Versus: NetGetBactByID in the owner's station.
static NC_STACK_ypabact *yw_netFindUnit(NC_STACK_ypabact *host, uint32_t id, NC_STACK_ypabact **root)
{
    NC_STACK_ypabact *b = NetGetBactByID(host, id);
    if ( root )
        *root = g_netShared.Active() ? yw_netRootOf(b) : host;
    return b;
}

// The station a unit-data message is about: its owner's (versus: one station per owner); in a shared mission the
// station named by the first record (the station itself), since a campaign mission can have several of one owner
static NC_STACK_ypabact *yw_netVhclStation(NC_STACK_ypaworld *yw, uamessage_vhclData *vd)
{
    if ( g_netShared.Active() && vd->hdr.number > 0 )
    {
        const uint32_t first = yw->_netInterpolate ? static_cast<uamessage_vhclDataI *>(vd)->data[0].ident
                                                   : static_cast<uamessage_vhclDataE *>(vd)->data[0].ident;
        if ( NC_STACK_ypabact *robo = yw_netStationById(yw, first) )
            return robo;
    }
    return yw->yw_getHostByOwner(vd->owner);
}

// a shared guest's mission is on, also with its menu open (the menu pauses the mission here, never the host's): an end,
// a closed connection or a silent host must still take it down
static bool yw_netSharedGuestInMission(NC_STACK_ypaworld *yw)
{
    return yw->_levelInfo.State == TLevelInfo::STATE_PLAYING || yw->_levelInfo.State == TLevelInfo::STATE_PAUSED;
}

// A shared guest: the full command ids of a station's units (after its full update; in play and in a late joiner's
// mission state)
static void yw_netGuestApplyCmds(NC_STACK_ypaworld *yw, const uamessage_sharedCmds *cm, bool baseline = false)
{
    NC_STACK_ypabact *st = yw_netStationById(yw, cm->station);
    if ( !st )
        return;
    int set = 0;
    for (int i = 0; i < cm->count && i < uamessage_sharedCmds::kPairs; i++)
        if ( cm->pairs[i].id == st->_gid && baseline )
        {
            st->_commandID = cm->pairs[i].cmd;   // a late joiner's mission state: the station's own number
            set++;
        }
        else if ( NC_STACK_ypabact *u = yw_netFindInTree(st, cm->pairs[i].id) )   // only units of that station's tree
            if ( u != st && SharedPlay::TakePlacement(u->_gid, (uint32_t)cm->scp[0] | ((uint32_t)cm->scp[1] << 8) |
                                                                 ((uint32_t)cm->scp[2] << 16)) )   // (not older)
            {
                u->_commandID = cm->pairs[i].cmd;
                set++;
            }
    if ( st == yw->_userRobo && cm->count < uamessage_sharedCmds::kPairs )
        yw_netSquadPrint(st, "command ids set, guest");
    log_netlog("[SHARED] command ids of station 0x%08x: %d of %d set\n", cm->station, set, (int)cm->count);
}

// A shared guest: one of the host's world kinds (the station's pools, a building started or finished, a technology
// taken), as play brings it and as a late joiner's mission state replays it (src/join_run_net.h)
static void yw_netGuestSharedWorld(NC_STACK_ypaworld *yw, const uamessage_shared *sh)
{
    if ( sh->kind == uamessage_shared::KIND_STATION )
    {
        // the shared station's pools as the host has them (the interface shows them as "mine")
        NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
        if ( r && sh->value[1] > 0 && sh->value[0] >= 0 && sh->value[2] >= 0 && sh->value[3] >= 0 )
        {
            r->_energy = sh->value[0];
            r->_energy_max = sh->value[1];
            r->setROBO_battVehicle(sh->value[2]);
            r->setROBO_battBeam(sh->value[3]);
            r->setROBO_fillMode(sh->fillMode);
        }
    }
    else if ( sh->kind == uamessage_shared::KIND_START )
    {
        // the host started a building: started here too as the host decided it (placement and one-build rule were
        // the host's), unless a newer start or finish of that sector was applied already
        const uint16_t seq = (uint16_t)(sh->result | (sh->shp << 8));
        if ( SharedPlay::TakeBuildSeq(sh->value[0], sh->value[1], seq) )
        {
            ypaworld_arg148 a;
            a.owner = sh->value[3];
            a.blg_ID = sh->value[2];
            a.field_C = 0;
            a.CellId = {sh->value[0], sh->value[1]};
            a.field_18 = 0;
            a.fromHost = true;
            yw->ypaworld_func148(&a);
        }
        else
            printf("[SHARED] start of %d at %d,%d (build number %u) is not newer than the last applied there: ignored\n",
                   sh->value[2], sh->value[0], sh->value[1], (unsigned)seq);
    }
    else if ( sh->kind == uamessage_shared::KIND_BUILT )
    {
        // the host's building stands: finished here now (this machine's own construction clock waits for it), also
        // when its start never arrived; an older or repeated finish changes nothing
        const uint16_t seq = (uint16_t)(sh->result | (sh->shp << 8));
        if ( !SharedPlay::TakeBuildSeq(sh->value[0], sh->value[1], seq) )
        {
            printf("[SHARED] finish at %d,%d (build number %u) is not newer than the last applied there: ignored\n",
                   sh->value[0], sh->value[1], (unsigned)seq);
            return;
        }
        yw->BuildingConstructFinishNet(Common::Point(sh->value[0], sh->value[1]), sh->value[3], (uint8_t)sh->value[2]);
#ifdef UA_TEST_HOOKS
        if ( getenv("UA_TEST_SHARED_BUILD") && g_testCellX < 0 )   // the guest follows the first building it is told of
        {
            g_testCellX = sh->value[0];
            g_testCellY = sh->value[1];
        }
#endif
        yw_netTestCellLine(yw, sh->value[0], sh->value[1], "built");
    }
    else if ( sh->kind == uamessage_shared::KIND_UPGRADE )
    {
        // the host took a tech upgrade for the shared station (also when no sector hit message carried it, as
        // after a super item's blast): taken here too, unless this machine already took it from the same hit
        cellArea &c = yw->_cells(sh->value[0], sh->value[1]);
        const bool take = c.PurposeType == cellArea::PT_TECHUPGRADE && sh->value[2] >= 0 &&
                          (size_t)sh->value[2] < yw->_techUpgrades.size();
        if ( take )
            yw->yw_ActivateWunderstein(&c, sh->value[2]);
        printf("[SHARED] tech upgrade %d at %d,%d from the host: %s\n", sh->value[2], sh->value[0], sh->value[1],
               take ? "taken here" : "already taken here");
        yw_netTestProtoLine(yw, "guest");
        fflush(stdout);
    }
}

// the versus lobby's factions (S8: NetMsgCheck::TakeFaction): this map's, and every current player's recorded one but
// player `indx`'s (this computer's own choice among them)
static int yw_netMapFactions(NC_STACK_ypaworld *yw)
{
    const int id = yw->_GameShell->netLevelID;
    if ( id <= 0 || id >= (int)yw->_globalMapRegions.MapRegions.size() )
        return 0;
    return (int)yw->_globalMapRegions.MapRegions[id].FractionsBits & NetMsgCheck::kFactionBits;
}

static int yw_netOthersFactions(NC_STACK_ypaworld *yw, int32_t indx)
{
    int held = 0;
    for ( const TDPPlayerData &p : yw->_netDriver->GetPlayersData() )
    {
        if ( p.IsItMe() )
            held |= yw->_GameShell->SelectedFraction;
        else if ( (int32_t)p.Index != indx && p.Index < yw->_GameShell->lobbyPlayers.size() )
            held |= yw->_GameShell->lobbyPlayers[p.Index].NetFraction;
    }
    return held & NetMsgCheck::kFactionBits;
}

static void yw_netFactionRefused(const char *what, const std::string &from, int faction)
{
    static uint32_t s_refused = 0;
    if ( ++s_refused <= 20 || s_refused % 1000 == 0 )
        log_netlog("[NET-CHECK] %s from %s: faction %d not applied (held by another player or not on this map; %u so far)\n", what,
                   from.c_str(), faction, (unsigned)s_refused);
}

size_t yw_handleNormMsg(NC_STACK_ypaworld *yw, windp_recvMsg *msg, std::string *err)
{
    uamessage_base *bMsg = (uamessage_base *)msg->data;
    uint32_t msgID = bMsg->msgID;
    uint8_t owner = bMsg->owner;
    uint32_t tstamp = bMsg->tstamp;
    uint32_t msgcnt = bMsg->msgCnt;

    int tv481 = 0;

    // shared station (src/net_shared.h): bookkeeping per seat (machine), not per owner (every player has the same)
    NetShared::Seat *seatRec = NULL;
    if ( g_netShared.Active() )
    {
        const uint8_t seat = g_netShared.SeatOfConn(msg->senderId);   // by connection, never by name
        if ( seat )
        {
            seatRec = &g_netShared.seats[seat];
            seatRec->lastHeard = yw->_updateMessage.gTime;
            seatRec->lastHeardWall = SDL_GetTicks();
            g_netShared.table.Heard(NetSeats::SeatOfWire(seat), seatRec->lastHeardWall, seatRec->lastHeard);
            const uint8_t hdrSeat = NetShared::ReadSeat(msg->data);
            if ( hdrSeat != seat && yw->_isNetGameStarted && ++g_sharedSeatMismatch <= 5 )
                log_netlog("[SHARED] message %d from %s says seat %d, the sender's seat is %d\n", msgID, msg->senderName.c_str(),
                           (int)hdrSeat, (int)seat);
            if ( msgID != UAMSG_VHCLENERGY && msgID != UAMSG_ENDPLASMA && msg->cast == 2 && NetShared::OrderCheck(seatRec, tstamp) )
                tv481 = 1;
        }
    }
    const bool senderGone = seatRec ? seatRec->gone : (g_netShared.Active() ? false : yw->_GameShell->netPlayers[owner].DestroyFlags != 0);

    if ( g_netShared.Active() )
    {
        // (owner is the shared station's for every player: nothing per owner below)
    }
    else if (owner > 0 && owner < 8)
    {
        UserData::TNetPlayerData &pl = yw->_GameShell->netPlayers[owner];
        pl.LastMessageTime = yw->_updateMessage.gTime;
        // the order diagnostics below come from other players' packets: the first 20, then one in 1000 (with the count)
        static uint32_t s_orderNotes = 0;
        auto note = []() { return ++s_orderNotes <= 20 || s_orderNotes % 1000 == 0; };

        if ( msgID != UAMSG_VHCLENERGY && msgID != UAMSG_ENDPLASMA && msg->cast == 2 )
        {
            if ( tstamp >= pl.TimeStamp )
            {
                if ( tstamp - pl.TimeStamp > 6000 && note() )
                    log_netlog(" Message %d from owner %d at %d sec is too fast... (%u order notes)\n", msgID, owner, tstamp / 1000,
                               (unsigned)s_orderNotes);

                pl.TimeStamp = tstamp;
                tv481 = 0;
            }
            else
            {
                tv481 = 1;
                if ( note() )
                    log_netlog("Warning, Msg %d from owner %d is too old! old: at %d sec  new: at %d sec (%u order notes)\n", msgID, owner,
                               pl.TimeStamp, tstamp, (unsigned)s_orderNotes);
            }

            if ( msgcnt == pl.MessageCount )
            {
                pl.MessageCount++;
            }
            else
            {
                if ( note() )
                {
                    if ( msgcnt <= pl.MessageCount )
                        log_netlog("HMM !!!  Late message received with count %d from owner %d, id %d at time %d (%u order notes)\n",
                                   msgcnt, owner, msgID, tstamp / 1000, (unsigned)s_orderNotes);
                    else
                        log_netlog("PANIC!!! Msg lost! Last msg has count %d; msg now (%d) has count %d, from owner %d at time %d (%u "
                                   "order notes)\n", pl.MessageCount - 1, msgID, msgcnt, owner, tstamp / 1000, (unsigned)s_orderNotes);
                }
                pl.MessageCount = msgcnt + 1;
            }
        }
    }
    else
    {
        static uint32_t s_ownerNotes = 0;
        if ( msgID != UAMSG_FRACTION && msgID != UAMSG_MESSAGE && msgID != UAMSG_WELCOME && msgID != UAMSG_READY && msgID != UAMSG_LOAD &&
             (++s_ownerNotes <= 20 || s_ownerNotes % 1000 == 0) )
            log_netlog("Warning, no or false owner (%d) specified for msg %d (%u so far)\n", owner, msgID, (unsigned)s_ownerNotes);
        tv481 = 0;
    }
    
    UserData::TNetPlayerLobbyData *plr = NULL;

    for(UserData::TNetPlayerLobbyData &pl : yw->_GameShell->lobbyPlayers)
    {
        if (StriCmp(pl.Name, msg->senderName) == 0)
        {
            plr = &pl;
            
            if (pl.UpdateCountDown)
            {
                pl.UpdateCountDown -= yw->_updateMessage.frameTime;

                if (pl.UpdateCountDown)
                    pl.UpdateCountDown = 0;
            }

            break;
        }
    }

    size_t szmsg = 0;

    switch (msgID)
    {
    case UAMSG_LOAD:
    {
        szmsg = sizeof(uamessage_load);

        if (senderGone)
            break;

        uamessage_load *ldMsg = (uamessage_load *)msg->data;
        const bool loadShared = NetShared::ReadModeShared(ldMsg);
        // a shared start's level word may say it is a late join (src/join_run.h kLoadLateBit); the level is the rest
        const bool loadLate = loadShared && JoinRun::LoadLate(ldMsg->level);
        if ( loadShared )
            ldMsg->level = JoinRun::LoadLevel(ldMsg->level);
        // a shared guest: a repeat of a start it took, or an older one (a transport retry after a return or a restart),
        // changes nothing; it is not even checked against the lobby's mission (src/coop_flow.h StartNewer)
        if ( loadShared && g_netShared.Guest() && ldMsg->msgCnt != 0 && g_netShared.startId != 0 &&
             !CoopFlow::StartNewer(ldMsg->msgCnt, g_netShared.startId) )
        {
            printf("[SHARED] guest: a start %08x for level %u ignored: not newer than this session's start %08x\n", ldMsg->msgCnt,
                   ldMsg->level, g_netShared.startId);
            fflush(stdout);
            break;
        }
        if ( loadShared || g_netShared.Active() )
        {
            // the start must be what was agreed at the join (the session name): mode and mission, and the mission must
            // be on this computer; otherwise nothing is loaded and this game leaves with the reason
            if ( loadShared != g_netShared.Guest() || (int)ldMsg->level != g_netShared.level || g_netShared.levelMissing )
            {
                printf("[SHARED] start refused: the host starts %s level %u, agreed was %s level %d%s\n",
                       loadShared ? "a shared station on" : "a versus game on", ldMsg->level,
                       g_netShared.Guest() ? "a shared station on" : "a versus game on", g_netShared.level,
                       g_netShared.levelMissing ? " (not on this computer)" : "");
                fflush(stdout);
                UserData *gs = yw->_GameShell;
                gs->yw_netcleanup();
                yw->_netDriver->SetMode(false);
                yw->_netDriver->SetRefusal(NetJoin::REFUSE_DATA, "start");
                gs->netSelMode = UserData::NETSCREEN_ENTER_IP;
                return 0;   // the session is gone: nothing after this in the packet counts
            }
            // a shared start names its id (src/coop_flow.h MakeStartId); one without it is not this game's
            if ( g_netShared.Guest() && (ldMsg->msgCnt == 0 || CoopFlow::StartTag(ldMsg->msgCnt) == 0) )
            {
                printf("[SHARED] start refused: it names no start id\n");
                fflush(stdout);
                break;
            }
            // this start is accepted: nothing of the previous mission's result stays for it (a load that is aborted
            // below records its own result)
            if ( g_netShared.Guest() )
            {
                SharedPlay::g_guestOutcome.Clear();
                g_netShared.startId = ldMsg->msgCnt;
                CoopFlowNet::StartAccepted(yw);   // the previous start's report, key and transfers go
                JoinRunNet::GuestStartAccepted(loadLate);
                CoopSaveNet::GuestStartAccepted();
                printf("[SHARED] guest: start %08x (tag %d) for level %u\n", g_netShared.startId,
                       (int)CoopFlow::StartTag(g_netShared.startId), ldMsg->level);
            }
        }
#ifdef UA_TEST_HOOKS
        // UA_TEST_SHARED_LOAD_DELAY=<frames> on a guest: the accepted start is loaded that many menu frames later (the
        // menu keeps receiving meanwhile: the host's ready can come before this machine built the mission)
        if ( const char *ld = getenv("UA_TEST_SHARED_LOAD_DELAY") )
        {
            g_netTestLoadDelay = std::max(1, atoi(ld));
            g_netTestLoadLevel = (int)ldMsg->level;
            yw->_isNetGame = true;
            printf("[NET-TEST] the start is loaded %d menu frames late\n", g_netTestLoadDelay);
            break;
        }
#endif
        yw->_GameShell->envAction.action = EnvAction::ACTION_NETPLAY;
        yw->_GameShell->envAction.params[0] = ldMsg->level;
        yw->_GameShell->envAction.params[1] = ldMsg->level;

        yw->_isNetGame = true;
        yw->_GameShell->yw_NetPrintStartInfo();
    }
    break;

    case UAMSG_NEWVHCL:
    {
        szmsg = sizeof(uamessage_newVhcl);
        uamessage_newVhcl *nvMsg = (uamessage_newVhcl *)msg->data;

        if ( senderGone )
            break;

        if ( plr && plr->UpdateCountDown )
            break;

        // the station first: nothing is made for a station that is not there
        NC_STACK_ypabact *host_node = yw->yw_getHostByOwner(nvMsg->owner);
        if ( g_netShared.Active() && host_node && nvMsg->kind != 0 )
        {
            // shared: the parent's own station (several stations can have one owner in a campaign mission)
            for ( NC_STACK_ypabact *robo : yw->_unitsList )
                if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_owner == nvMsg->owner && yw_netFindInTree(robo, nvMsg->parent) )
                {
                    host_node = robo;
                    break;
                }
        }

        if ( !host_node )
        {
            log_netlog("\n+++ NV: Robo Owner %d not found (%ds)\n", nvMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        ypaworld_arg146 newVhcl;
        newVhcl.pos = nvMsg->pos;
        newVhcl.vehicle_id = nvMsg->type;

        NC_STACK_ypabact *bacto = yw->ypaworld_func146(&newVhcl);

        if ( !bacto )
            break;

        setState_msg sstate;
        sstate.newStatus = BACT_STATUS_CREATE;
        sstate.setFlags = 0;
        sstate.unsetFlags = 0;

        bacto->SetStateInternal(&sstate);

        if ( nvMsg->kind == 0 )
        {
            yw->ypaworld_func134(bacto);
        }
        else if ( nvMsg->kind == 1 )
        {
            host_node->AddSubject(bacto);
        }
        else if ( nvMsg->kind == 2 )
        {
            NC_STACK_ypabact *lstobj = NULL;

            for( NC_STACK_ypabact* &ob : host_node->_kidList )
            {
                if ( nvMsg->parent == ob->_gid )
                {
                    lstobj = ob;
                    break;
                }
            }

            if ( !lstobj )
            {
                log_netlog("NV: No master for created shadow object!\n");
                yw->ypaworld_func144(bacto);
                *err = msg->senderName;

                break;
            }

            lstobj->AddSubject(bacto);
        }

        bacto->_owner = nvMsg->owner;
        bacto->_gid = nvMsg->id;
        bacto->_commandID = nvMsg->commandID;
        bacto->_lastFrmStamp = yw->_timeStamp;
        bacto->_host_station = dynamic_cast<NC_STACK_yparobo *>(host_node);

        yw->HistoryAktCreate( bacto );
        netDebug_AddCreated(host_node->_owner, nvMsg->id);
        break;
    }
    break;

    case UAMSG_DESTROYVHCL:
    {
        szmsg = sizeof(uamessage_destroyVhcl);
        uamessage_destroyVhcl *dvMsg = (uamessage_destroyVhcl *)msg->data;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        NC_STACK_ypabact *host_node = yw->yw_getHostByOwner(dvMsg->owner);

        if ( !host_node )
        {
            log_netlog("\n+++ DV:Havent found robo with owner %d (%ds)\n", dvMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        NC_STACK_ypabact *bctt = yw_netFindUnit(host_node, dvMsg->id, &host_node);

        if ( !bctt || !host_node )
        {
            log_netlog("\n+++ DV: Havent found vehicle %d (%ds)\n", dvMsg->id, yw->_timeStamp / 1000);
            *err = msg->senderName;
            break;
        }

        if ( !(bctt->_status_flg & BACT_STFLAG_DEATH1) )
        {
            log_netlog("+++ DV: Release a non-logic-dead vehicle %d! (%ds)\n", dvMsg->id, yw->_timeStamp / 1000);
            *err = msg->senderName;
            break;
        }

        int vnumb = yw_netGetUnitsCount(host_node);

        while( !bctt->_kidList.empty() )
        {
            yw->ypaworld_func144(bctt->_kidList.front());
            log_netlog("+++ DV: Released vehicle with slave! (%ds)\n", yw->_timeStamp / 1000);
            *err = msg->senderName;
        }

        while(bctt->_missiles_list.begin() != bctt->_missiles_list.end())
        {
            NC_STACK_ypamissile * misl = bctt->_missiles_list.front();
            bctt->_missiles_list.pop_front(); //CHECKIT? why only first missile detach and others will be processed by NetReleaseMissiles

            misl->_parent = NULL;

            yw->NetReleaseMissiles(bctt);

            log_netlog("+++ DV: Released vehicle with weapons! (%ds)\n", yw->_timeStamp / 1000);
            *err = msg->senderName;
        }

        yw->ypaworld_func144(bctt);

        netDebug_addDestroyed(host_node->_owner, dvMsg->id);

        if ( g_netShared.Active() && bctt == host_node )
        {
            printf("[SHARED] station 0x%08x (owner %d) removed at %d s (its own tree, not counted)\n", bctt->_gid,
                   (int)bctt->_owner, yw->_timeStamp / 1000);
            fflush(stdout);
        }

        // (a shared mission counts the removed unit's own station: a removed station is not a mismatch, src/net_shared.h)
        if ( dvMsg->type != BACT_TYPES_MISSLE &&
             !NetShared::RemovalCountOk(g_netShared.Active() && bctt == host_node, vnumb, yw_netGetUnitsCount(host_node)) )
        {
            log_netlog("\n+++ DV: Vehiclecount changed more than 1! (%ds)\n", yw->_timeStamp / 1000);
            *err = msg->senderName;
            break;
        }
    }
    break;

    case UAMSG_NEWLEADER:
    {
        szmsg = sizeof(uamessage_newLeader);
        uamessage_newLeader *nlMsg = (uamessage_newLeader *)msg->data;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        NC_STACK_ypabact *host_node = yw->yw_getHostByOwner(nlMsg->owner);

        if ( !host_node )
        {
            log_netlog("\n+++ NC:Havent found robo with owner %d (%ds)\n", nlMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        NC_STACK_ypabact *oldLeader = yw_netFindUnit(host_node, nlMsg->id, &host_node);

        if ( !oldLeader || !host_node )
        {
            log_netlog("\n+++ NC: Havent found vehicle %d (%ds)\n", nlMsg->id, yw->_timeStamp / 1000);
            *err = msg->senderName;
            break;
        }

        int unitscnt = yw_netGetUnitsCount(host_node);

        if ( nlMsg->newLeader )
        {
            NC_STACK_ypabact *newRoot = NULL;
            NC_STACK_ypabact *newLeader = yw_netFindUnit(host_node, nlMsg->newLeader, &newRoot);

            if ( newLeader && (newLeader == host_node || oldLeader == host_node || newLeader == oldLeader ||
                               (g_netShared.Active() && newRoot != host_node)) )   // shared: both in one station's tree
            {
                // the station is the root of the tree and no unit leads itself: such a move would make a cycle
                yw_netDropped(yw, NetMsgCheck::BAD_FIELD, UAMSG_NEWLEADER, msg->senderName, 0);
                break;
            }
            if ( newLeader )
            {
                host_node->AddSubject(newLeader);

                while (!oldLeader->_kidList.empty())
                    newLeader->AddSubject( oldLeader->_kidList.front() );

                newLeader->AddSubject( oldLeader );
            }
        }

        if ( yw_netGetUnitsCount(host_node) != unitscnt )
        {
            log_netlog("\n+++ NC: Vehiclecount changed! (%ds)\n", yw->_timeStamp / 1000);
            *err = msg->senderName;
            break;
        }
    }
    break;

    case UAMSG_NEWWEAPON:
    {
        szmsg = sizeof(uamessage_newWeapon);
        uamessage_newWeapon *nwMsg = (uamessage_newWeapon *)msg->data;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;
        if ( SharedPlay::GuestDropsWeapon(nwMsg->launcher) )
            break;   // the host fired this guest's own shot; the guest's vehicle made its own already (src/shared_play.h)

        NC_STACK_ypabact *host_node = yw->yw_getHostByOwner(nwMsg->owner);

        if ( !host_node )
        {
            log_netlog("\n+++ NW: Havent found robo with owner %d (%ds)\n", nwMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        ypaworld_arg146 newWpn;
        newWpn.pos = nwMsg->pos;
        newWpn.vehicle_id = nwMsg->type;

        NC_STACK_ypamissile *weapo = yw->ypaworld_func147(&newWpn);

        if ( !weapo )
        {
            log_netlog("\n+++ NW: Was not able to create weapon %d for owner %d\n", nwMsg->type, nwMsg->owner);
            break;
        }

        NC_STACK_ypabact *weapLauncher = NetGetBactByID(host_node, nwMsg->launcher);
        if ( !weapLauncher )
        {
            log_netlog("\n+++ NW: Havent found vehicle %d (%ds)\n", nwMsg->id, yw->_timeStamp / 1000);
            yw->ypaworld_func144(weapo);
            *err = msg->senderName;
            break;
        }

        weapo->_kidRef.Detach();
        weapo->_parent = NULL;

        weapLauncher->_missiles_list.push_back(weapo);

        weapo->SetLauncherBact(weapLauncher);

        weapo->_owner = nwMsg->owner;
        weapo->_gid = nwMsg->id;
        weapo->_lastFrmStamp = yw->_timeStamp;

        netDebug_AddCreated(host_node->_owner, nwMsg->id);

        weapo->_fly_dir_length = nwMsg->dir.length();
        weapo->_fly_dir = nwMsg->dir;

        if ( weapo->_fly_dir_length > 0.001 )
        {
            weapo->_fly_dir /= weapo->_fly_dir_length;
        }

        weapo->AlignMissile();

        int wpnType = weapo->GetMissileType();

        if ( wpnType == 3 )
        {
            setTarget_msg stargt;
            stargt.tgt_pos = nwMsg->targetPos;
            stargt.priority = 0;
            stargt.tgt_type = nwMsg->targetType;

            if ( stargt.tgt_type == BACT_TGT_TYPE_UNIT )
            {
                NC_STACK_ypabact *ownerhost = yw->yw_getHostByOwner(nwMsg->targetOwner);

                if ( !ownerhost )
                {
                    log_netlog("\n+++ NW: false targetowner %d for weapon\n", nwMsg->targetOwner);
                    *err = msg->senderName;
                    break;
                }

                stargt.tgt.pbact = NetGetBactByID(ownerhost, nwMsg->target);

                if ( !stargt.tgt.pbact )
                    stargt.tgt_type = BACT_TGT_TYPE_NONE;
            }

            weapo->SetTarget(&stargt);

            if ( nwMsg->targetType == BACT_TGT_TYPE_CELL )
                weapo->_primTpos.y = nwMsg->targetPos.y;
        }

        if ( wpnType == 2 )
        {
            weapo->_primTtype = BACT_TGT_TYPE_DRCT;
            weapo->_target_dir = weapo->_fly_dir;
        }

        weapo->_host_station = dynamic_cast<NC_STACK_yparobo*>(host_node);

        if ( nwMsg->targetType == BACT_TGT_TYPE_UNIT )
            break;

        int weapLifeTime = yw->GetWeaponsProtos().at(nwMsg->type).life_time_nt;

        if ( weapLifeTime )
            weapo->SetLifeTime(weapLifeTime);

    }
    break;

    case UAMSG_SETSTATE:
    {
        szmsg = sizeof(uamessage_setState);
        uamessage_setState *ssMsg = (uamessage_setState *)msg->data;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        NC_STACK_ypabact *host_node = yw->yw_getHostByOwner(ssMsg->owner);
        if ( !host_node )
        {
            log_netlog("\n+++ SS: Havent found robo with owner %d (%ds)\n", ssMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        NC_STACK_ypabact *bct = NetGetBactByID(host_node, ssMsg->id);
        if ( !bct )
        {
            log_netlog("\n+++ SS: Havent found vehicle %d (%ds)\n", ssMsg->id, yw->_timeStamp / 1000);
            *err = msg->senderName;
            break;
        }

        setState_msg ststate;
        ststate.newStatus = ssMsg->newStatus;
        ststate.setFlags = ssMsg->setFlags;
        ststate.unsetFlags = ssMsg->unsetFlags;
        bct->SetStateInternal(&ststate);
    }
    break;

    case UAMSG_VHCLDATA_I:
    {
        uamessage_vhclData *vdMsg = (uamessage_vhclData *)msg->data;
        szmsg = msg->_data.size();
        if ( g_netShared.Active() )
            szmsg = vdMsg->hdr.size;   // its own size (checked against its count): messages behind it in the packet count

        if ( senderGone || (plr && plr->UpdateCountDown) || tv481 )
            break;

        if ( yw->_netInterpolate )
        {
            NC_STACK_ypabact *host_node = yw_netVhclStation(yw, vdMsg);

            if ( host_node )
                yw->yw_processVhclDataMsgs(vdMsg, host_node);
            else
                log_netlog("\n+++ VD: Havent found robo with owner %d (%ds)\n", vdMsg->owner, yw->_timeStamp / 1000);
        }
        else
        {
            log_netlog("\n+++ VD: An extrapolate-Program gets interpolate data!!!\n");
        }
    }
    break;

    case UAMSG_VHCLDATA_E:
    {
        uamessage_vhclData *vdMsg = (uamessage_vhclData *)msg->data;
        szmsg = msg->_data.size();
        if ( g_netShared.Active() )
            szmsg = vdMsg->hdr.size;   // its own size (checked against its count): messages behind it in the packet count

        if ( senderGone || (plr && plr->UpdateCountDown) || tv481 )
            break;

        if ( yw->_netInterpolate )
        {
            log_netlog("\n+++ VD: An interpolate-Program gets extrapolate data!!!\n");
        }
        else
        {
            NC_STACK_ypabact *host_node = yw_netVhclStation(yw, vdMsg);

            if ( host_node )
                yw->yw_processVhclDataMsgs(vdMsg, host_node);
            else
                log_netlog("\n+++ VD: Havent found robo with owner %d (%ds)\n", vdMsg->owner, yw->_timeStamp / 1000);
        }
    }
    break;

    case UAMSG_DEAD:
    {
        szmsg = sizeof(uamessage_dead);
        uamessage_dead *ddMsg = (uamessage_dead *)msg->data;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        NC_STACK_ypabact *host_node = yw->yw_getHostByOwner(ddMsg->owner);

        if ( !host_node )
        {
            log_netlog("\n+++ D: Havent found robo with owner %d (%ds)\n", ddMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        NC_STACK_ypabact *fndBact = NULL;

        if ( ddMsg->classID == BACT_TYPES_MISSLE && yw_JoinRunRetired(ddMsg->id) )
            break;   // exploding when this computer joined: never built here (src/join_run_net.h)
        if ( ddMsg->classID == BACT_TYPES_MISSLE )
        {
            fndBact = yw_netGetMissileByID(host_node, ddMsg->id);
            if ( !fndBact && g_netShared.Active() )   // shared: the owner's other stations
                for ( NC_STACK_ypabact *robo : yw->_unitsList )
                    if ( !fndBact && robo != host_node && robo->_bact_type == BACT_TYPES_ROBO && robo->_owner == ddMsg->owner )
                        fndBact = yw_netGetMissileQuiet(robo, ddMsg->id);

            if ( !fndBact )
            {
                log_netlog("\n+++ D: Havent found weapon %d (%ds)\n", ddMsg->id, yw->_timeStamp / 1000);
                *err = msg->senderName;
                break;
            }

        }
        else
        {
            fndBact = yw_netFindUnit(host_node, ddMsg->id, &host_node);

            if ( !fndBact || !host_node )
            {
                log_netlog("\n+++ D: Havent found vehicle %d (%ds)\n", ddMsg->id, yw->_timeStamp / 1000);
                *err = msg->senderName;
                break;
            }
        }

        for ( World::RefBactList::iterator it = fndBact->_kidList.begin(); it != fndBact->_kidList.end(); )
        {
            NC_STACK_ypabact *nd = *it;
            it++;
            
            if ( nd->_status == BACT_STATUS_DEAD )
            {
                if ( fndBact->_parent )
                    fndBact->_parent->AddSubject(nd);
                else
                    yw->ypaworld_func134(nd);
                    

                nd->_status_flg |= BACT_STFLAG_NOMSG;
            }
        }

        if ( ddMsg->newParent == 0 && fndBact->_kidList.empty() )
        {
            NC_STACK_ypabact *hst = yw->getYW_userHostStation();

            int sft = 0;
            if ( fndBact->_bact_type == BACT_TYPES_GUN )
                sft = fndBact->_host_station->getROBO_epSafety();

            if ( hst->_owner == ddMsg->killerOwner && fndBact->IsParentMyRobo() && !sft && !(fndBact->_status_flg & BACT_STFLAG_NOMSG) )
            {
                robo_arg134 rarg134;
                rarg134.unit = fndBact->_killer;
                rarg134.field_4 = 5;
                rarg134.field_8 = sft;
                rarg134.field_C = sft;
                rarg134.field_10 = sft;
                rarg134.field_14 = 36;

                NC_STACK_yparobo *hstt = dynamic_cast<NC_STACK_yparobo *>(host_node);
                if (hstt)
                    hstt->placeMessage(&rarg134);
            }
        }
        else
        {
            NC_STACK_ypabact *np = NULL;

            if ( ddMsg->newParent )
            {
                NC_STACK_ypabact *npRoot = NULL;
                np = yw_netFindUnit(host_node, ddMsg->newParent, &npRoot);
                if ( np && g_netShared.Active() && npRoot != host_node )
                {
                    log_netlog("[SHARED] death of %u: its new leader %u is in another station's tree: not moved\n", ddMsg->id, ddMsg->newParent);
                    np = NULL;
                }
            }

            if ( np != NULL )
            {
                host_node->AddSubject(np);

                while (!fndBact->_kidList.empty())
                {
                    np->AddSubject(fndBact->_kidList.front());
                }
            }
            else
            {
                if ( ddMsg->newParent )
                    log_netlog("\n+++ D: No master (%d) found for my slaves (%ds)\n", ddMsg->newParent, yw->_timeStamp / 1000);
                else
                    log_netlog("\n+++ D: No master given for my slaves (%ds)\n", yw->_timeStamp / 1000);

                *err = msg->senderName;
            }
        }

        if ( fndBact->_parent )
        {
            while ( !fndBact->_missiles_list.empty() )
            {
                NC_STACK_ypamissile* miss = fndBact->_missiles_list.front();
                fndBact->_missiles_list.pop_front();
                
                fndBact->_parent->_missiles_list.push_back(miss);
                miss->SetLauncherBact(fndBact->_parent);
            }
        }
        else
        {
            yw->NetReleaseMissiles(fndBact);
        }
        

        fndBact->_status = BACT_STATUS_DEAD;

        if ( ddMsg->landed )
        {
            setState_msg sst;
            sst.unsetFlags = 0;
            sst.newStatus = BACT_STATUS_NOPE;
            sst.setFlags = BACT_STFLAG_DEATH2;
            fndBact->SetStateInternal(&sst);
        }

        fndBact->CleanAttackersTarget();

        for ( NC_STACK_ypabact* &k : fndBact->_kidList )
            log_netlog("+++ D: I am dead, but I have slave ident %d class %d with state %d (%ds)\n", k->_gid, k->_bact_type, k->_status, yw->_timeStamp / 1000);

        fndBact->_status_flg |= BACT_STFLAG_DEATH1;

        if ( ddMsg->killerOwner )
        {
            NC_STACK_ypabact *v134 = yw->yw_getHostByOwner(ddMsg->killerOwner);

            if ( v134 )
                fndBact->_killer = NetGetBactByID(v134, ddMsg->killer);
            else
                fndBact->_killer = NULL;
        }

        yw->HistoryAktKill(fndBact);

        fndBact->_status_flg |= BACT_STFLAG_DEATH1;
    }
    break;

    case UAMSG_VHCLENERGY:
    {
        szmsg = sizeof(uamessage_vhclEnergy);
        uamessage_vhclEnergy *veMsg = (uamessage_vhclEnergy *)msg->data;

        if ( senderGone )
            break;

        NC_STACK_ypabact *host_node = yw->yw_getHostByOwner(veMsg->owner);
        if ( !host_node )
        {
            log_netlog("\n+++ VE: Havent found robo with owner %d (%ds)\n", veMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        if ( !yw->NetSimulatesRobo(host_node) )   // the machine that simulates the victim decides (versus: its player)
            break;

        NC_STACK_ypabact *fbact = NetGetBactByID(host_node, veMsg->id);

        if ( !fbact )
            break;

        fbact->_energy = (int)std::max<long long>(INT_MIN, std::min<long long>(INT_MAX, (long long)fbact->_energy + veMsg->energy));
        fbact->_killer_owner = veMsg->killerOwner;

        if ( fbact->_energy >= 0 )
            break;

        if ( veMsg->killer )
        {
            NC_STACK_ypabact *khost = yw->yw_getHostByOwner(veMsg->killerOwner);

            if ( !khost )
            {
                log_netlog("\n+++ VE: No robo with owner %d found\n", veMsg->killerOwner);
                break;
            }

            NC_STACK_ypabact *kbact = NetGetBactByID(khost, veMsg->killer);

            fbact->_killer = kbact;

            if ( !kbact )
                log_netlog("\n+++ VE: False killer %d (owner %d) given\n", veMsg->killer, veMsg->killerOwner);
        }
        else
        {
            fbact->_killer = NULL;
        }

        setState_msg v410;
        v410.newStatus = BACT_STATUS_DEAD;
        v410.setFlags = 0;
        v410.unsetFlags = 0;

        fbact->SetState(&v410);
    }
    break;

    case UAMSG_SECTORENERGY:
    {
        szmsg = sizeof(uamessage_sectorEnergy);
        uamessage_sectorEnergy *seMsg = (uamessage_sectorEnergy *)msg->data;

        if ( senderGone )
            break;

        NC_STACK_ypabact *host_node = yw->yw_getHostByOwner(seMsg->owner);

        yw_arg129 arg129;
        if ( host_node )
        {
            arg129.unit = NetGetBactByID(host_node, seMsg->whoHit);
        }
        else
        {
            log_netlog("\n+++ VE: Havent found robo with owner %d (%ds)\n", seMsg->owner, yw->_timeStamp / 1000);
            arg129.unit = 0;
        }

        // sent before the sender learnt of a station's death: the dead owner's sectors went to another owner here
        const int sectOwner = yw->LateHitOwner(seMsg->sectOwner);

        arg129.pos = seMsg->pos;
        arg129.field_10 = seMsg->energy;
        arg129.OwnerID = sectOwner;

        yw->ypaworld_func129(&arg129);

        if ( g_netShared.Guest() )
        {
            // shared station: the sector's owner is the host's (it recounts the units in the sector; this machine's
            // copies of them can stand a little elsewhere)
            yw_130arg si;
            si.pos_x = seMsg->pos.x;
            si.pos_z = seMsg->pos.z;
            if ( yw->GetSectorInfo(&si) && si.pcell && si.pcell->owner != sectOwner && si.pcell->IsGamePlaySector() )
                yw->CellSetOwner(si.pcell, sectOwner);
            if ( si.pcell )
                yw_netTestCellLine(yw, si.CellId.x, si.CellId.y, "hit applied");
        }
    }
    break;

    case UAMSG_STARTBUILD:
    {
        szmsg = sizeof(uamessage_startBuild);
        uamessage_startBuild *sbMsg = (uamessage_startBuild *)msg->data;

        if ( senderGone )
            break;

        // a shared station's guest takes its starts from the host's numbered KIND_START (a late or repeated legacy start
        // could reopen a finished building); this one changes nothing here
        if ( yw->NetIsSharedGuest() )
            break;

        if ( yw->yw_getHostByOwner(sbMsg->owner) )
        {
            ypaworld_arg148 arg148;
            arg148.owner = sbMsg->owner;
            arg148.blg_ID = sbMsg->bproto;
            arg148.field_C = 0;
            arg148.CellId = {sbMsg->sec_x, sbMsg->sec_y};
            arg148.field_18 = 0;
            yw->ypaworld_func148(&arg148);
        }
        else
        {
            log_netlog("\n+++ SB: Havent found robo with owner %d (%ds)\n", sbMsg->owner, yw->_timeStamp / 1000);
        }
    }
    break;

    case UAMSG_BUILDINGVHCL:
    {
        uamessage_bldVhcl *bvMsg = (uamessage_bldVhcl *)msg->data;
        szmsg = sizeof(uamessage_bldVhcl);

        if ( senderGone || (plr && plr->UpdateCountDown) || !bvMsg->vhcl[0].protoID )
            break;

        // shared station: the guns' station id is in the header (the host's first station of that owner)
        NC_STACK_ypabact *bhost = yw_netStationFor(yw, bvMsg->owner, bvMsg->msgCnt);

        if ( bhost )
        {
            ypaworld_arg146 newVhcl;
            newVhcl.vehicle_id = bvMsg->vhcl[0].protoID;
            newVhcl.pos = bvMsg->vhcl[0].pos;

            NC_STACK_ypabact *kmnd = yw->ypaworld_func146(&newVhcl);
            if ( kmnd )
            {
                NC_STACK_ypagun *kmnd_gn = dynamic_cast<NC_STACK_ypagun *>(kmnd);

                if (kmnd_gn)
                    kmnd_gn->ypagun_func128(bvMsg->vhcl[0].base, false);

                setState_msg ssms;
                ssms.newStatus = BACT_STATUS_CREATE;
                ssms.setFlags = 0;
                ssms.unsetFlags = 0;
                kmnd->SetStateInternal(&ssms);

                kmnd->_gid = bvMsg->vhcl[0].id;
                kmnd->_owner = bvMsg->owner;
                kmnd->_host_station = dynamic_cast<NC_STACK_yparobo *>(bhost);

                bhost->AddSubject(kmnd);

                netDebug_AddCreated(bhost->_owner, kmnd->_gid);

                int idid = 1;   // vhcl[0] is the leader made above (the 1998 loop made it a second time)
                while (idid < 8 && bvMsg->vhcl[idid].protoID != 0)
                {
                    newVhcl.vehicle_id = bvMsg->vhcl[idid].protoID;
                    newVhcl.pos = bvMsg->vhcl[idid].pos;

                    NC_STACK_ypabact *slv = yw->ypaworld_func146(&newVhcl);

                    if ( slv )
                    {
                        NC_STACK_ypagun *slv_gn = dynamic_cast<NC_STACK_ypagun *>(slv);

                        if (slv_gn)
                            slv_gn->ypagun_func128(bvMsg->vhcl[idid].base, false);

                        ssms.newStatus = BACT_STATUS_CREATE;
                        ssms.setFlags = 0;
                        ssms.unsetFlags = 0;
                        slv->SetStateInternal(&ssms);

                        slv->_gid = bvMsg->vhcl[idid].id;
                        slv->_owner = bvMsg->owner;
                        slv->_host_station = dynamic_cast<NC_STACK_yparobo *>(bhost);

                        kmnd->AddSubject(slv);

                        netDebug_AddCreated(bhost->_owner, slv->_gid);
                    }
                    idid++;
                }
            }
        }
        else
            log_netlog("\n+++ BV: Havent found robo with owner %d (%ds)\n", bvMsg->owner, yw->_timeStamp / 1000);
    }
    break;

    case UAMSG_VIEWER:
    {
        szmsg = sizeof(uamessage_viewer);
        uamessage_viewer *vwMsg = (uamessage_viewer *)msg->data;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(vwMsg->owner);
        if ( !bhost )
        {
            log_netlog("\n+++ V: Havent found robo with owner %d (%ds)\n", vwMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        NC_STACK_ypabact *fndbct = NULL;

        if ( vwMsg->classID == BACT_TYPES_MISSLE && yw_JoinRunRetired(vwMsg->id) )
            break;   // (as above)
        if ( vwMsg->classID == BACT_TYPES_MISSLE )
        {
            fndbct = yw_netGetMissileOfBact(bhost, vwMsg->id, vwMsg->launcher);
            if ( !fndbct )
            {
                log_netlog("\n+++ V: Havent found weapon %d of rifleman %d (%ds)\n", vwMsg->id, vwMsg->launcher, yw->_timeStamp / 1000);
                *err = msg->senderName;
                break;
            }
        }
        else
        {
            fndbct = NetGetBactByID(bhost, vwMsg->id);
            if ( !fndbct )
            {
                log_netlog("\n+++ V: Havent found vehicle %d (%ds)\n", vwMsg->id, yw->_timeStamp / 1000);
                *err = msg->senderName;
                break;
            }
        }

        if ( vwMsg->view )
            fndbct->_status_flg |= BACT_STFLAG_ISVIEW;
        else
            fndbct->_status_flg &= ~BACT_STFLAG_ISVIEW;
    }
    break;

    case UAMSG_SYNCGM:
    {
        szmsg = sizeof(uamessage_syncgame);
        uamessage_syncgame *sgMsg = (uamessage_syncgame *)msg->data;

        if ( senderGone )
        {
            log_netlog("\n+++SG: received sync of a dead player %s\n", msg->senderName.c_str());
            break;
        }

        if ( g_netShared.Active() )
        {
            // shared station: a loaded receipt. The host counts it only for a binding of the set GO started and only
            // when it names this machine's station id (the same mission built the same ids); a guest only notes the
            // host's (it enters play on the host's BEGIN, src/coop_control.h). A receipt that comes before this machine
            // built the mission is kept, with its station id, for then.
            if ( !g_netShared.loaded )
            {
                if ( msg->senderId && g_netShared.earlyReady.size() < NetShared::kSeats )
                {
                    NetShared::Session::EarlyReady er;
                    er.conn = msg->senderId;
                    er.station = sgMsg->hostID;
                    er.start = msgcnt;
                    g_netShared.earlyReady.push_back(er);
                    printf("[SHARED] %s is ready before this machine built the mission: kept for the start\n", msg->senderName.c_str());
                }
            }
            else if ( seatRec && g_netShared.Host() && JoinRunNet::Provisional(NetSeats::SeatOfWire(g_netShared.SeatOfConn(msg->senderId))) )
            {
                // a friend joining the running mission built it: it waits for its mission state (src/join_run_net.h)
                JoinRunNet::HostLoaded(yw, NetSeats::SeatOfWire(g_netShared.SeatOfConn(msg->senderId)), sgMsg->hostID, msgcnt);
            }
            else if ( seatRec )
            {
                const uint32_t mine = yw->_userRobo ? yw->_userRobo->_gid : 0;
                const bool same = mine != 0 && mine == sgMsg->hostID;
                const NetSeats::Binding b = g_netShared.table.BindingOf(NetSeats::SeatOfWire(g_netShared.SeatOfConn(msg->senderId)));
                const bool started = !g_netShared.Host() ||
                                     std::find(g_netShared.startSet.begin(), g_netShared.startSet.end(), b) != g_netShared.startSet.end();
                const bool thisStart = msgcnt == g_netShared.startId;   // a receipt of an earlier start does not count
                if ( same && started && thisStart )
                    seatRec->ready = true;
                printf("[SHARED] %s is ready (seat %d); shared station id there 0x%08x, here 0x%08x: %s%s%s\n", msg->senderName.c_str(),
                       (int)g_netShared.SeatOfConn(msg->senderId), sgMsg->hostID, mine, same ? "same" : "DIFFERENT (not counted)",
                       started ? "" : "; not one GO started (not counted)",
                       thisStart ? "" : fmt::sprintf("; for start %08x, this is %08x (not counted)", msgcnt, g_netShared.startId).c_str());
            }
            fflush(stdout);
            break;
        }

        NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(sgMsg->owner);
        if ( !bhost )
        {
            log_netlog("\n+++ SG: Havent found robo with owner %d (%ds)\n", sgMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        bhost->_gid = sgMsg->hostID;
        int nmb = 0;

        for(NC_STACK_ypabact* &comm : bhost->_kidList)
        {
            bool rbgun = false;
            if ( comm->_bact_type == BACT_TYPES_GUN )
            {
                NC_STACK_ypagun *gno = dynamic_cast<NC_STACK_ypagun *>(comm);
                if (gno)
                    rbgun = gno->IsRoboGun();
            }

            if ( rbgun )
            {
                // protocol 2: only the guns the sender listed (the 1998 loop read past the list for a 9th gun)
                if ( (uint32_t)nmb < sgMsg->gunCount && nmb < uamessage_syncgame::MAX_GUNS )
                    comm->_gid = sgMsg->gun[nmb];
                else
                    log_netlog("\n+++ SG: owner %d has more station guns here than it sent (%u)\n", sgMsg->owner, sgMsg->gunCount);
                nmb++;
            }
        }

        yw->_GameShell->netPlayers[sgMsg->owner].Ready = true;

        log_netlog("received READY TO PLAY from owner %d\n", sgMsg->owner);
    }
    break;

    case UAMSG_HOSTDIE:
    {
        uamessage_hostDie *hdMsg = (uamessage_hostDie *)msg->data;
        szmsg = sizeof(uamessage_hostDie);

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        // shared station: the dead station's id is in the header (src/net_shared.h kStationIdOffset)
        NC_STACK_ypabact *bhost = yw_netStationFor(yw, hdMsg->owner, hdMsg->msgCnt);

        if ( !bhost )
        {
            log_netlog("\n+++ RD: Havent found robo with owner %d (%ds)\n", hdMsg->owner, yw->_timeStamp / 1000);
            break;
        }
        if ( g_netShared.Active() )
        {
            printf("[SHARED] station 0x%08x (owner %d) destroyed at %d s\n", bhost->_gid, (int)bhost->_owner, yw->_timeStamp / 1000);
            fflush(stdout);
        }

        int last = bhost->getBACT_yourLastSeconds();
        setState_msg stm;

        for ( NC_STACK_ypabact* &cm : bhost->_kidList )
        {
            for ( NC_STACK_ypabact* &un : cm->_kidList )
            {
                un->CleanAttackersTarget();
                yw->NetReleaseMissiles(un);

                stm.newStatus = BACT_STATUS_CREATE;
                stm.unsetFlags = 0;
                stm.setFlags = 0;

                un->SetStateInternal(&stm);
                un->_status = BACT_STATUS_DEAD;

                SFXEngine::SFXe.sub_424000(&un->_soundcarrier, 3);
                SFXEngine::SFXe.startSound(&un->_soundcarrier, 7);

                un->_soundFlags &= 0xFFFFFFF7;
                un->_soundFlags |= 0x80;

                un->setBACT_yourLastSeconds(last);
                un->_status_flg |= BACT_STFLAG_DEATH1;
            }

            cm->CleanAttackersTarget();
            yw->NetReleaseMissiles(cm);

            stm.newStatus = BACT_STATUS_CREATE;
            stm.unsetFlags = 0;
            stm.setFlags = 0;

            cm->SetStateInternal(&stm);
            cm->_status = BACT_STATUS_DEAD;

            SFXEngine::SFXe.sub_424000(&cm->_soundcarrier, 3);
            SFXEngine::SFXe.startSound(&cm->_soundcarrier, 7);

            cm->_soundFlags &= 0xFFFFFFF7;
            cm->_soundFlags |= 0x80;

            cm->setBACT_yourLastSeconds(last);
            cm->_status_flg |= BACT_STFLAG_DEATH1;
        }

        bhost->CleanAttackersTarget();
        yw->NetReleaseMissiles(bhost);

        bhost->_status_flg |= BACT_STFLAG_DEATH1;

        // (a shared mission is a campaign mission: no player left, no "victory" of a versus game)
        if ( !g_netShared.Active() && yw->_GameShell->netPlayerOwner != bhost->_owner )
        {
            int nwee = 0;
            int wee = 0;
            for ( NC_STACK_ypabact* &bnd : yw->_unitsList )
            {
                if ( bnd->_bact_type == BACT_TYPES_ROBO &&
                        yw->_GameShell->netPlayerOwner == bnd->_owner &&
                        bnd->_status != BACT_STATUS_DEAD )
                    wee = 1;

                if ( bnd->_bact_type == BACT_TYPES_ROBO &&
                        yw->_GameShell->netPlayerOwner != bnd->_owner &&
                        bnd->_status != BACT_STATUS_DEAD )
                    nwee = 1;
            }

            if ( wee == 1 && nwee == 0 )
            {
                yw_arg159 arg159;
                arg159.Priority = 10;
                arg159.MsgID = 91;
                arg159.unit = 0;
                yw->ypaworld_func159(&arg159);

                yw->_netEvent.EventType = 1;
                yw->_netEvent.TimeStamp = yw->_timeStamp;
            }
            else
            {
                if ( !hdMsg->killerOwner )
                {
                    yw->_netEvent.EventType = 4;
                    yw->_netEvent.TimeStamp = yw->_timeStamp;

                    yw->_netEvent.PlayerName = msg->senderName;
                }
                else if ( hdMsg->killerOwner == yw->_GameShell->netPlayerOwner )
                {
                    yw->_netEvent.EventType = 2;
                    yw->_netEvent.TimeStamp = yw->_timeStamp;
                    yw->_netEvent.PlayerName = msg->senderName;
                }
                else
                {
                    yw->_netEvent.EventType = 3;
                    yw->_netEvent.TimeStamp = yw->_timeStamp;
                    yw->_netEvent.PlayerName = msg->senderName;

                    yw->_netEvent.Player2Name = yw->_GameShell->netPlayers[hdMsg->killerOwner].Name;
                }

                yw_arg159 arg159;
                arg159.unit = 0;
                arg159.Priority = 50;
                switch ( hdMsg->owner)
                {
                case 3:
                    arg159.MsgID = 90;
                    break;
                case 4:
                    arg159.MsgID = 89;
                    break;
                case 6:
                    arg159.MsgID = 88;
                    break;
                case 1:
                    arg159.MsgID = 87;
                    break;
                case 2:
                case 5:
                    break;
                }
                yw->ypaworld_func159(&arg159);
            }
        }

        if ( hdMsg->killerOwner )
        {
            NC_STACK_ypabact *tmp = yw->yw_getHostByOwner(hdMsg->killerOwner);
            if ( tmp )
                bhost->_killer = NetGetBactByID(tmp, hdMsg->killer);
            else
                bhost->_killer = NULL;
        }
        
        yw->HistoryAktKill(bhost);

        if ( hdMsg->killer && hdMsg->killerOwner == yw->_userRobo->_owner )
        {
            NC_STACK_ypabact *nde = yw->yw_getHostByOwner(hdMsg->killerOwner);

            if ( nde )
            {
                //rarg134.unit = yw_netGetBactByID(nde->bact, hdMsg->killer);
                if ( !NetGetBactByID(nde, hdMsg->killer) )
                    log_netlog("\n+++ RD: unknown ID %d for owner %d\n", hdMsg->killer, hdMsg->killerOwner);
            }
            else
            {
                log_netlog("\n+++ RD: false owner %d for killer %d\n", hdMsg->killerOwner, hdMsg->killer);
                //rarg134.unit = NULL;
            }
        }
        else
        {
            //rarg134.unit = NULL;
        }

        yw_arg177 arg177;
        arg177.field_4 = hdMsg->killerOwner;
        arg177.bact = bhost;
        yw->ypaworld_func177(&arg177);
    }
    break;

    case UAMSG_MESSAGE:
    {
        uamessage_message *msgMsg = (uamessage_message *)msg->data;
        szmsg = sizeof(uamessage_message);

        if ( senderGone )
            break;

#ifdef UA_TEST_HOOKS
        printf("[NET-TEST] chat line from %s: %s\n", msg->senderName.c_str(), msgMsg->message);
#endif

        if ( yw->_netDriver->IsPlayer( msg->senderName ) )
        {
            const long num = strtol(msgMsg->message, 0, 0);   // text checked to end inside its field
            const int nmb = (num > 0 && num < 1000) ? (int)num : 0;

            if (nmb > 0)
            {
                sub_4D9550(yw, nmb);
            }
            else
            {
                if ( yw->_isNetGameStarted )
                {
                    std::string bff = fmt::sprintf("%s: %s", msg->senderName, msgMsg->message);

                    yw_arg159 arg159;
                    arg159.txt = bff;
                    arg159.MsgID = 93;
                    arg159.Priority = 10;
                    arg159.unit = NULL;

                    yw->ypaworld_func159(&arg159);
                }
                else
                {
                    sub_4D0C24(yw, msg->senderName, msgMsg->message);
                }
            }

            break;
        }
    }
    break;

    case UAMSG_KICK:
    {
        uamessage_kick *kcMsg = (uamessage_kick *)msg->data;
        szmsg = sizeof(uamessage_kick);

        if ( senderGone )
            break;

        yw->_GameShell->netProblemOwner = kcMsg->owner;

        yw->_GameShell->netProblemName = kcMsg->text;

        if ( !StriCmp(kcMsg->text, yw->_GameShell->netPlayerName) )
        {
            yw->_GameShell->netPlayers[owner].DestroyFlags = 1;
            yw->_GameShell->noSent = true;
            yw->_GameShell->netProblem = 3;
            yw->_GameShell->netProblemCountDown = 10000;
        }
        else if ( g_netShared.Active() )
        {
            // the name is for the line only: a guest keeps no other guest's record, and the host frees the seat by
            // its connection (src/coop_control.cpp)
            printf("[SHARED] the host removed %s from the session; the station plays on\n", kcMsg->text);
            yw_DestroyPlayer(yw, kcMsg->text);
        }
        else
        {
            yw_cleanPlayer(yw, "", kcMsg->owner, 1);
            yw_DestroyPlayer(yw, kcMsg->text);

            if ( yw->_GameShell->netProblem != 3 )
            {
                yw->_GameShell->netProblem = 4;
                yw->_GameShell->netProblemCountDown = 15000;
            }
        }

        if ( !StriCmp(kcMsg->text, yw->_GameShell->netPlayerName) )
        {
            log_netlog(">>> I was kicked off by the host! (time %d)\n", yw->_timeStamp / 1000);
        }
        else
        {
            log_netlog(">>> Host told me he has kicked off %s (time %d)\n", kcMsg->text, yw->_timeStamp / 1000);
        }
    }
    break;

    case UAMSG_UPGRADE:
    {
        uamessage_upgrade *upMsg = (uamessage_upgrade *)msg->data;
        szmsg = sizeof(uamessage_upgrade);

        if ( senderGone )
            break;

        TMapGem &gemProt = yw->_techUpgrades[upMsg->upgradeID];
        cellArea &cl = yw->SectorAt(gemProt.CellId);

        int vhcl, bld;
        sub_47C1EC(yw, &gemProt, &vhcl, &bld);

        if ( vhcl )
            yw->_vhclProtos[vhcl].disable_enable_bitmask = 0;

        if ( bld )
            yw->_buildProtos[bld].EnableMask = 0;
      
        uint16_t lastVhcl = 0;
        uint16_t lastBuild = 0;

        switch ( yw->_GameShell->netPlayerOwner )
        {
        case 1:
            lastVhcl = gemProt.NwVprotoNum1;
            lastBuild = gemProt.NwBprotoNum1;
            break;
        case 6:
            lastVhcl = gemProt.NwVprotoNum2;
            lastBuild = gemProt.NwBprotoNum2;
            break;
        case 3:
            lastVhcl = gemProt.NwVprotoNum3;
            lastBuild = gemProt.NwBprotoNum3;
            break;
        case 4:
            lastVhcl = gemProt.NwVprotoNum4;
            lastBuild = gemProt.NwBprotoNum4;
            break;
        case 2:
        case 5:
            lastBuild = 0;
            lastVhcl = 0;
            break;
        }

        yw->HistoryEventAdd( World::History::Upgrade(gemProt.CellId.x, gemProt.CellId.y, owner, gemProt.Type, lastVhcl, 0, lastBuild) );

        if ( cl.PurposeType != cellArea::PT_TECHUPGRADE )
        {
            std::string bff = Locale::Text::Feedback(Locale::FEEDBACK_TECHDOWN);
            bff += gemProt.MsgDefault;

            yw_arg159 arg159;
            arg159.Priority = 80;
            arg159.txt = bff;
            arg159.MsgID = 29;
            arg159.unit = NULL;

            yw->ypaworld_func159(&arg159);

        }

        if ( upMsg->enable )
        {
            cl.PurposeType = cellArea::PT_TECHUPGRADE;
            cl.PurposeIndex = upMsg->upgradeID;
        }
        else
        {
            cl.PurposeIndex = 0;
            cl.PurposeType = cellArea::PT_NONE;
        }
    }
    break;

    case UAMSG_FRACTION:
    {
        szmsg = sizeof(uamessage_fraction);
        uamessage_fraction *frMsg = (uamessage_fraction *)msg->data;

        if ( senderGone )
            break;

        // a player's new faction (S8): only a known player's, only one of this map's that nobody else holds, and the one
        // it gives up is the one recorded for it here (the message's freefrac is not used: it could free another's)
        int32_t indx = yw->_netDriver->GetPlayerIndex( msg->senderName );
        if ( indx < 0 || indx >= (int32_t)yw->_GameShell->lobbyPlayers.size() )
            break;
        int freeMask = yw->_GameShell->FreeFraction;
        if ( NetMsgCheck::TakeFaction(yw_netMapFactions(yw), yw_netOthersFactions(yw, indx), yw->_GameShell->lobbyPlayers[indx].NetFraction,
                                      frMsg->newfrac, &freeMask) )
        {
            yw->_GameShell->FreeFraction = freeMask;
            yw->_GameShell->lobbyPlayers[indx].NetFraction = frMsg->newfrac;
        }
        else
            yw_netFactionRefused("FRACTION", msg->senderName, frMsg->newfrac);
    }
    break;

    case UAMSG_WELCOME:
    {
        szmsg = sizeof(uamessage_welcome);
        uamessage_welcome *wmMsg = (uamessage_welcome *)msg->data;

        if ( senderGone )
            break;

        // the sender's faction (S8): taken only when no other player but this computer holds it (this computer gives way
        // below, as before) and it is on this map; else it is not recorded (the rest goes on as before: this
        // computer's own choice is still announced)
        int32_t indx = yw->_netDriver->GetPlayerIndex( msg->senderName );
        if ( indx >= 0 && indx < (int32_t)yw->_GameShell->lobbyPlayers.size() )
        {
            int freeMask = yw->_GameShell->FreeFraction;
            if ( NetMsgCheck::TakeFaction(yw_netMapFactions(yw), yw_netOthersFactions(yw, indx) & ~yw->_GameShell->SelectedFraction,
                                          yw->_GameShell->remoteMode ? yw->_GameShell->lobbyPlayers[indx].NetFraction : 0,
                                          wmMsg->fraction, &freeMask) )
            {
                yw->_GameShell->FreeFraction = freeMask;
                yw->_GameShell->lobbyPlayers[indx].NetFraction = wmMsg->fraction;
            }
            else
                yw_netFactionRefused("WELCOME", msg->senderName, wmMsg->fraction);
            yw->_GameShell->lobbyPlayers[indx].Ready = wmMsg->rdy;
            yw->_GameShell->lobbyPlayers[indx].Welcomed = true;
        }

        if ( yw->_GameShell->SelectedFraction == wmMsg->fraction )
        {
            if ( yw->_GameShell->FreeFraction & World::OWNER_RESIST_BIT )
            {
                yw->_GameShell->SelectedFraction = World::OWNER_RESIST_BIT;
            }
            else if ( yw->_GameShell->FreeFraction & World::OWNER_GHOR_BIT )
            {
                yw->_GameShell->SelectedFraction = World::OWNER_GHOR_BIT;
            }
            else if ( yw->_GameShell->FreeFraction & World::OWNER_MYKO_BIT )
            {
                yw->_GameShell->SelectedFraction = World::OWNER_MYKO_BIT;
            }
            else if ( yw->_GameShell->FreeFraction & World::OWNER_TAER_BIT )
            {
                yw->_GameShell->SelectedFraction = World::OWNER_TAER_BIT;
            }
        }

        yw->_GameShell->FreeFraction &= ~yw->_GameShell->SelectedFraction;

        uamessage_fraction frMsg;
        frMsg.msgID = UAMSG_FRACTION;
        frMsg.freefrac = 0;
        frMsg.newfrac = yw->_GameShell->SelectedFraction;
        frMsg.owner = yw->_GameShell->netPlayerOwner;

        yw->NetBroadcastMessage(&frMsg, sizeof(frMsg), true);
    }
    break;

    case UAMSG_READY:
    {
        uamessage_ready *rdMsg = (uamessage_ready *)msg->data;
        szmsg = sizeof(uamessage_ready);

        if ( senderGone )
            break;

        CoopPage::NoteReady(yw, msg->senderId, msg->senderName, rdMsg->rdy, rdMsg->rp);   // co-op: which briefing the guest shows
        int32_t index = yw->_netDriver->GetPlayerIndex( msg->senderName );
        if ( index >= 0 && index < (int32_t)yw->_GameShell->lobbyPlayers.size() )
        {
            yw->_GameShell->lobbyPlayers[index].Ready = rdMsg->rdy;
            break;
        }
    }
    break;

    case UAMSG_REQUPDATE:
    {
        szmsg = sizeof(uamessage_requpdate);

        if ( senderGone )
            break;

        // per connection in a shared session (two players may share a name)
        const std::string askKey = g_netShared.Active() ? fmt::sprintf("conn:%llx", (unsigned long long)msg->senderId) : msg->senderName;
        if ( !g_updateAnswered.Allow(askKey, SDL_GetTicks(), kUpdateGapMs) )
        {
            log_netlog("+++ UPD: request from %s within %u ms of the last answer: ignored\n", msg->senderName.c_str(), kUpdateGapMs);
            break;
        }

        if ( g_netShared.Host() )
        {
            // the host simulates every station: the guest gets all of them
            int n = 0;
#ifdef UA_TEST_HOOKS
            {
                // UA_TEST_SHARED_BADROOT=1: every second answer names a station that is not there (it must be refused)
                static int answers = 0;
                g_testBadRoot = getenv("UA_TEST_SHARED_BADROOT") && (++answers % 2) == 0;
            }
#endif
            for ( NC_STACK_ypabact *robo : yw->_unitsList )
                if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_owner > 0 && robo->_owner < 8 && robo->_status != BACT_STATUS_DEAD )
                {
#ifdef UA_TEST_HOOKS
                    // UA_TEST_SHARED_DUPID=1: a station whose owner has another station before it reuses that one's
                    // first squad id in its update (the guest must refuse the update)
                    g_testDupId = 0;
                    if ( getenv("UA_TEST_SHARED_DUPID") && yw->_timeStamp > 20000 )
                        for ( NC_STACK_ypabact *first : yw->_unitsList )
                        {
                            if ( first == robo )
                                break;
                            if ( first->_bact_type == BACT_TYPES_ROBO && first->_owner == robo->_owner && !first->_kidList.empty() &&
                                 first->_kidList.front()->_bact_type != BACT_TYPES_GUN )
                            {
                                g_testDupId = first->_kidList.front()->_gid;
                                break;
                            }
                        }
#endif
                    g_netReplyConn = msg->senderId;
                    yw_netSendUpdateOf(yw, robo, msg->senderName.c_str());
                    g_netReplyConn = 0;
                    if ( robo == yw->_userRobo )
                        StationFlightGame::HostRepairSent(yw, msg->senderId);   // its flight's state with it
#ifdef UA_TEST_HOOKS
                    g_testDupId = 0;
#endif
                    if ( robo == yw->_userRobo )
                        yw_netSquadPrint(robo, "full update of, host");
                    n++;
                }
#ifdef UA_TEST_HOOKS
            g_testBadRoot = false;
#endif
            printf("[SHARED] full update of %d stations sent to %s\n", n, msg->senderName.c_str());
            fflush(stdout);
            break;
        }
        if ( g_netShared.Guest() )
            break;   // a guest simulates nothing

        yw_netSendUpdate(yw, yw->_GameShell->netPlayerOwner, msg->senderName.c_str());
    }
    break;

    case UAMSG_UPDATE:
    {
        uamessage_update *updMsg = (uamessage_update *)msg->data;
        szmsg = updMsg->sz;

        if ( senderGone )
        {
            log_netlog("\n+++UPD: got update from DEAD %s (%d)", msg->senderName.c_str(), yw->_timeStamp / 1000);
            if ( plr )
                plr->UpdateCountDown = 0;
        }
        else
        {
            const NetUpdateCheck::Verdict uv = yw_netCheckUpdate(yw, updMsg);
            if ( !g_updateAsked.Within(msg->senderName, SDL_GetTicks(), kUpdateWaitMs) )
            {
                g_updatesRefused++;
                log_netlog("\n+++UPD: update from %s that was not asked for: ignored\n", msg->senderName.c_str());
                break;
            }
            if ( uv.result != NetUpdateCheck::OK )
            {
                g_updatesRefused++;
                yw_netDropped(yw, NetMsgCheck::BAD_FIELD, UAMSG_UPDATE, msg->senderName, 0);
                printf("[NET-CHECK] full update from %s refused at record %u: %s (the old copy stays)\n",
                       msg->senderName.c_str(), uv.at, NetUpdateCheck::Why(uv.result));
                fflush(stdout);
                break;
            }
            if ( g_netShared.Active() )
            {
                // shared station: the update must name a station of that owner that is here, as its first record,
                // and every unit record must carry that owner; else nothing is replaced
                NC_STACK_ypabact *target = yw_netStationById(yw, updMsg->data[0].gid);
                if ( updMsg->num < 2 || updMsg->data[0].type != 1 || !target || target->_owner != updMsg->owner ||
                     target->_vehicleID != updMsg->data[0].vhclID )
                {
                    g_updatesRefused++;
                    printf("[NET-CHECK] full update from %s refused: station 0x%08x of owner %d is not here (the old copy stays)\n",
                           msg->senderName.c_str(), updMsg->data[0].gid, (int)updMsg->owner);
                    fflush(stdout);
                    break;
                }
                // no unit id of the update may belong to another station's tree here (it would be there twice)
                uint32_t clash = 0;
                NC_STACK_ypabact *clashIn = NULL;
                for (uint32_t r = 1; r < updMsg->num && !clash; r++)
                {
                    const vhclUpdData &d = updMsg->data[r];
                    if ( d.type != 2 && d.type != 3 && d.type != 5 )
                        continue;
                    for ( NC_STACK_ypabact *other : yw->_unitsList )
                        if ( other != target && other->_bact_type == BACT_TYPES_ROBO && yw_netTreeHas(other, d.gid) )
                        {
                            clash = d.gid;
                            clashIn = other;
                            break;
                        }
                }
                if ( clash )
                {
                    g_updatesRefused++;
                    printf("[NET-CHECK] full update from %s refused: unit id 0x%08x is already in station 0x%08x (the old copy stays)\n",
                           msg->senderName.c_str(), clash, clashIn->_gid);
                    fflush(stdout);
                    break;
                }
            }
            else
                g_updateAsked.Forget(msg->senderName);   // (shared: one answer is one update per station)

            if ( yw_netRecvUpdate(yw, updMsg, updMsg->owner) )
            {
                g_updatesRestored++;
                if ( g_netShared.Active() && yw->_userRobo && yw->_userRobo->_gid == updMsg->data[0].gid )
                    yw_netSquadPrint(yw->_userRobo, "restored, guest");
                printf("[NET-UPDATE] restored owner %d from %s (%u records; restores %u, refused %u)\n", (int)updMsg->owner,
                       msg->senderName.c_str(), updMsg->num, g_updatesRestored, g_updatesRefused);
            }
            else
            {
                g_updatesRefused++;
                printf("[NET-UPDATE] restore of owner %d from %s FAILED part way (restores %u, failed or refused %u)\n",
                       (int)updMsg->owner, msg->senderName.c_str(), g_updatesRestored, g_updatesRefused);
            }
            fflush(stdout);

            if ( yw )
            {
                log_netlog("Received Update, tried successfully to restore vehicle structure\n");
            }
            else
            {
                log_netlog("DRAMATIC RESTORE ERROR. Couldn't restore data from owner %d\n", updMsg->owner);
            }
        }
    }
    break;

    case UAMSG_IMPULSE:
    {
        szmsg = sizeof(uamessage_impulse);
        uamessage_impulse *impMsg = (uamessage_impulse *)msg->data;

        if ( senderGone )
            break;

        if ( plr && plr->UpdateCountDown )
            break;

        yw_130arg secInfo;
        secInfo.pos_x = impMsg->pos.x;
        secInfo.pos_z = impMsg->pos.z;

        if ( !yw->GetSectorInfo(&secInfo) )
            break;

        bact_arg83 impls;
        impls.pos = impMsg->pos;
        impls.energ = impMsg->impulse;
        impls.pos2 = impMsg->dir;
        impls.force = impMsg->dir_len;
        impls.mass = impMsg->mass;

        for( NC_STACK_ypabact* &curUnit : secInfo.pcell->unitsList )
        {
            if (curUnit->_bact_type != BACT_TYPES_MISSLE &&
                    curUnit->_bact_type != BACT_TYPES_ROBO &&
                    curUnit->_bact_type != BACT_TYPES_TANK &&
                    curUnit->_bact_type != BACT_TYPES_CAR &&
                    curUnit->_bact_type != BACT_TYPES_GUN &&
                    curUnit->_bact_type != BACT_TYPES_HOVER &&
                    !(curUnit->_status_flg & BACT_STFLAG_DEATH2) &&
                    yw->NetSimulates(curUnit->_owner))   // versus: this machine's own units; a shared guest: none
                curUnit->ApplyImpulse(&impls);
        }
    }
    break;

    case UAMSG_LOGMSG:
    {
        szmsg = sizeof(uamessage_logmsg);
        uamessage_logmsg *lgMsg = (uamessage_logmsg *)msg->data;

        if ( senderGone )
            break;

        NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(lgMsg->senderOwner);
        if ( !bhost )
        {
            log_netlog("\n+++ RD: Havent found robo with owner %d (%ds)\n", lgMsg->senderOwner, yw->_timeStamp / 1000);
            break;
        }

        if ( bhost != yw->_userRobo )
            break;

        robo_arg134 rarg134;
        if ( lgMsg->sender )
        {
            rarg134.unit = NetGetBactByID(bhost, lgMsg->sender);

            if ( !rarg134.unit )
                log_netlog("\n+++ LM: sender %d of owner %d not found (message %d)\n", lgMsg->sender, lgMsg->senderOwner, lgMsg->id);
        }
        else
        {
            rarg134.unit = NULL;
        }

        rarg134.field_14 = lgMsg->pri;
        rarg134.field_4 = lgMsg->id;
        rarg134.field_8 = lgMsg->pr1;
        rarg134.field_C = lgMsg->pr2;
        rarg134.field_10 = lgMsg->pr3;

        NC_STACK_yparobo *rbo = dynamic_cast<NC_STACK_yparobo *>(bhost);
        if (rbo)
            rbo->placeMessage(&rarg134);
    }
    break;

    case UAMSG_REORDER:
    {
        uamessage_reorder *ordMsg = (uamessage_reorder *)msg->data;
        szmsg = ordMsg->sz;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(ordMsg->owner);

        if ( !bhost )
        {
            log_netlog("\n+++ NORG: Havent found robo with owner %d (%ds)\n", ordMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        //yw_netGetUnitsCount(bhost->bact); // Not used

        if ( g_netShared.Active() )
        {
            // shared: the commander's own station (several can share an owner); its units must be in that tree
            for ( NC_STACK_ypabact *robo : yw->_unitsList )
                if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_owner == ordMsg->owner && yw_netTreeHas(robo, ordMsg->comm) )
                {
                    bhost = robo;
                    break;
                }
        }

        NC_STACK_ypabact *fnd = yw_netFindReorderUnit(bhost, ordMsg->comm);
        if ( !fnd )
        {
            log_netlog("\n+++ NORG: Commander %d of owner %d not found (%ds)\n", ordMsg->comm, owner, yw->_timeStamp / 1000);
            break;
        }

        // the station is the root: it can be neither the commander nor one of its units (that would make a cycle)
        {
            bool rootMoved = (fnd == bhost);
            for (uint32_t i = 0; i < ordMsg->num && i < 500 && !rootMoved; i++)
                rootMoved = (ordMsg->units[i] == bhost->_gid);
            if ( rootMoved )
            {
                yw_netDropped(yw, NetMsgCheck::BAD_FIELD, UAMSG_REORDER, msg->senderName, 0);
                break;
            }
        }

        // a shared station: an older placement of a unit that a newer one placed already is skipped (late updates)
        const uint32_t rev = g_netShared.Active() ? SharedPlay::ReorderRev(ordMsg->mode) : 0;
        if ( !SharedPlay::TakePlacement(fnd->_gid, rev) )
        {
            log_netlog("[SHARED] reorder revision %u for 0x%08x is older than its last placement: skipped\n", rev, fnd->_gid);
            printf("[SHARED] reorder revision %u for 0x%08x is older than its last placement: skipped\n", rev, fnd->_gid);
            break;
        }
        fnd->_commandID = ordMsg->commID;
        bhost->AddSubject(fnd);
        // the vehicle this player drives changed squad: its squad id for "next squad" follows (shared stations)
        const bool driverMoved = g_netShared.Active() && yw->_userUnit &&
                                 (yw->_userUnit == fnd || yw->_userUnit->_parent == fnd);

        for (uint32_t i = 0; i < ordMsg->num; i++)
        {
            NC_STACK_ypabact *fnds = yw_netFindReorderUnit(bhost, ordMsg->units[i]);
            if ( fnds && !SharedPlay::TakePlacement(fnds->_gid, rev) )
                continue;   // placed by a newer revision already
            if ( fnds )
            {
                fnd->AddSubject(fnds);
                // a shared station: every listed member takes the host's squad id too (the host gave it to them), so a
                // click on a moved vehicle selects the squad it is in now and the next order goes there
                fnds->_commandID = SharedPlay::MemberSquadAfterReorder(g_netShared.Active(), ordMsg->commID, fnds->_commandID);
            }
            else
            {
                log_netlog("\n+++ NORG: Slave %d of Owner %d not found (%ds)\n", ordMsg->units[i], owner, yw->_timeStamp / 1000);
            }
        }
        yw->_vehicleTakenCommandId = SharedPlay::DriverSquadAfterReorder(
            g_netShared.Active(), driverMoved || (yw->_userUnit && yw->_userUnit->_parent == fnd), ordMsg->commID,
            yw->_vehicleTakenCommandId);
    }
    break;

    case UAMSG_LOBBYINIT:
    {
        uamessage_lobbyInit *lobbyMsg = (uamessage_lobbyInit *)msg->data;
        szmsg = sizeof(uamessage_lobbyInit);

        if ( senderGone )
            break;

        yw->_GameShell->netLevelID = lobbyMsg->lvlID;
        yw->_GameShell->netLevelName = yw->GetLevelName(lobbyMsg->lvlID);

        int32_t index = yw->_netDriver->GetPlayerIndex( lobbyMsg->hostName );
        if ( index >= 0 && index < (int32_t)yw->_GameShell->lobbyPlayers.size() )
        {
            yw->_GameShell->lobbyPlayers[index].Ready = true;
            break;
        }

        if ( g_netShared.Active() )
        {
            yw->SendCRC(yw->_GameShell->netLevelID);   // one station for everybody: no faction places to hand out
            break;
        }

        TMapRegionInfo &minf = yw->_globalMapRegions.MapRegions[lobbyMsg->lvlID];
        int plCount = yw->_netDriver->GetPlayerCount();

        index = 0;
        
        if ( minf.IsFraction(World::OWNER_RESIST) )
        {
            if ( plCount > 0 )
            {
                yw->_GameShell->FreeFraction &= ~World::OWNER_RESIST_BIT;
                yw->_GameShell->lobbyPlayers[index].NetFraction = World::OWNER_RESIST_BIT;

                if ( index == yw->_netDriver->GetMyIndex() )
                    yw->_GameShell->SelectedFraction = World::OWNER_RESIST_BIT;

                plCount--;
                index++;
            }
        }
        else
        {
            yw->_GameShell->FreeFraction &= ~World::OWNER_RESIST_BIT;
        }

        if ( minf.IsFraction(World::OWNER_GHOR) )
        {
            if ( plCount > 0 )
            {
                yw->_GameShell->FreeFraction &= ~World::OWNER_GHOR_BIT;
                yw->_GameShell->lobbyPlayers[index].NetFraction = World::OWNER_GHOR_BIT;

                if ( index == yw->_netDriver->GetMyIndex() )
                    yw->_GameShell->SelectedFraction = World::OWNER_GHOR_BIT;

                plCount--;
                index++;
            }
        }
        else
        {
            yw->_GameShell->FreeFraction &= ~World::OWNER_GHOR_BIT;
        }

        if ( minf.IsFraction(World::OWNER_MYKO) )
        {
            if ( plCount > 0 )
            {
                yw->_GameShell->FreeFraction &= ~World::OWNER_MYKO_BIT;
                yw->_GameShell->lobbyPlayers[index].NetFraction = World::OWNER_MYKO_BIT;

                if ( index == yw->_netDriver->GetMyIndex() )
                    yw->_GameShell->SelectedFraction = World::OWNER_MYKO_BIT;

                plCount--;
                index++;
            }
        }
        else
        {
            yw->_GameShell->FreeFraction &= ~World::OWNER_MYKO_BIT;
        }

        if ( minf.IsFraction(World::OWNER_TAER) )
        {
            if ( plCount > 0 )
            {
                yw->_GameShell->FreeFraction &= ~World::OWNER_TAER_BIT;
                yw->_GameShell->lobbyPlayers[index].NetFraction = World::OWNER_TAER_BIT;

                if ( index == yw->_netDriver->GetMyIndex() )
                    yw->_GameShell->SelectedFraction = World::OWNER_TAER_BIT;

                plCount--;
                index++;
            }
        }
        else
        {
            yw->_GameShell->FreeFraction &= ~World::OWNER_TAER_BIT;
        }

        yw->SendCRC(yw->_GameShell->netLevelID);
    }
    break;

    case UAMSG_SETLEVEL:
    {
        uamessage_setLevel *stlvlMsg = (uamessage_setLevel *)msg->data;
        szmsg = sizeof(uamessage_setLevel);

        if ( senderGone )
            break;
        if ( g_netShared.Active() )
            break;   // a shared session's selection comes as CK_SELECTION with its revision (src/coop_control.h)

        yw->_GameShell->netLevelID = stlvlMsg->lvlID;
        yw->_GameShell->netLevelName = yw->GetLevelName(stlvlMsg->lvlID);

        for (UserData::TNetPlayerLobbyData &pl : yw->_GameShell->lobbyPlayers)
            pl.DataChecksum = 0;

        if ( g_netShared.Active() )
        {
            yw_NetSharedNewLevel(yw, stlvlMsg->lvlID);   // the start must name the new mission (UAMSG_LOAD check)
            yw->SendCRC(yw->_GameShell->netLevelID);   // one station for everybody: no faction places to hand out
            break;
        }

        TMapRegionInfo &minf = yw->_globalMapRegions.MapRegions[stlvlMsg->lvlID];
        
        int plCount = yw->_netDriver->GetPlayerCount();
        int32_t index = 0;
        
        if ( minf.IsFraction(World::OWNER_RESIST) )
        {
            if ( plCount )
            {
                yw->_GameShell->FreeFraction &= ~World::OWNER_RESIST_BIT;
                yw->_GameShell->lobbyPlayers[index].NetFraction = World::OWNER_RESIST_BIT;

                if ( index == yw->_netDriver->GetMyIndex() )
                    yw->_GameShell->SelectedFraction = World::OWNER_RESIST_BIT;

                plCount--;
                index++;
            }
        }
        else
        {
            yw->_GameShell->FreeFraction &= ~World::OWNER_RESIST_BIT;
        }

        if ( minf.IsFraction(World::OWNER_GHOR) )
        {
            if ( plCount )
            {
                yw->_GameShell->FreeFraction &= ~World::OWNER_GHOR_BIT;
                yw->_GameShell->lobbyPlayers[index].NetFraction = World::OWNER_GHOR_BIT;

                if ( index == yw->_netDriver->GetMyIndex() )
                    yw->_GameShell->SelectedFraction = World::OWNER_GHOR_BIT;

                plCount--;
                index++;
            }
        }
        else
        {
            yw->_GameShell->FreeFraction &= ~World::OWNER_GHOR_BIT;
        }

        if ( minf.IsFraction(World::OWNER_MYKO) )
        {
            if ( plCount )
            {
                yw->_GameShell->FreeFraction &= ~World::OWNER_MYKO_BIT;
                yw->_GameShell->lobbyPlayers[index].NetFraction = World::OWNER_MYKO_BIT;

                if ( index == yw->_netDriver->GetMyIndex() )
                    yw->_GameShell->SelectedFraction = World::OWNER_MYKO_BIT;

                plCount--;
                index++;
            }
        }
        else
        {
            yw->_GameShell->FreeFraction &= ~World::OWNER_MYKO_BIT;
        }

        if ( minf.IsFraction(World::OWNER_TAER) )
        {
            if ( plCount )
            {
                yw->_GameShell->FreeFraction &= ~World::OWNER_TAER_BIT;
                yw->_GameShell->lobbyPlayers[index].NetFraction = World::OWNER_TAER_BIT;
                
                if ( index == yw->_netDriver->GetMyIndex() )
                    yw->_GameShell->SelectedFraction = World::OWNER_TAER_BIT;

                plCount--;
                index++;
            }
        }
        else
        {
            yw->_GameShell->FreeFraction &= ~World::OWNER_TAER_BIT;
        }

        yw->SendCRC(yw->_GameShell->netLevelID);
    }
    break;

    case UAMSG_STARTPLASMA:
    {
        szmsg = sizeof(uamessage_startPlasma);
        uamessage_startPlasma *plasmaMsg = (uamessage_startPlasma *)msg->data;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(plasmaMsg->owner);
        if ( !bhost )
        {
            log_netlog("\n+++ SP: Havent found robo with owner %d (%ds)\n", plasmaMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        NC_STACK_ypabact *bbact = NetGetBactByID(bhost, plasmaMsg->id);
        if ( !bbact )
        {
            log_netlog("\n+++ SP: vehicle %d doesn't exist\n", plasmaMsg->id);
            break;
        }

        bbact->_scale_time = plasmaMsg->time;
        bbact->_vp_extra[0].scale = plasmaMsg->scale;
        bbact->_vp_extra[0].pos = plasmaMsg->pos;
        bbact->_vp_extra[0].rotate = plasmaMsg->dir;
        bbact->_vp_extra[0].pos = plasmaMsg->pos;

        bbact->_vp_extra[0].SetVP(bbact->_vp_genesis);
        bbact->_vp_extra[0].flags |= EVPROTO_FLAG_ACTIVE | EVPROTO_FLAG_SCALE;

        bbact->_vp_extra_mode = 1;
    }
    break;

    case UAMSG_ENDPLASMA:
    {
        szmsg = sizeof(uamessage_endPlasma);
        uamessage_endPlasma *endpMsg = (uamessage_endPlasma *)msg->data;

        if ( senderGone || (plr && plr->UpdateCountDown) )
            break;

        NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(endpMsg->owner);

        if ( !bhost )
        {
            log_netlog("\n+++ EP: Havent found robo with owner %d (%ds)\n", endpMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        if ( bhost != yw->_userRobo )
            break;

        NC_STACK_ypabact *bbact = NetGetBactByID(bhost, endpMsg->id);
        if ( !bbact )
        {
            log_netlog("\n+++ EP: vehicle %d doesn't exist\n", endpMsg->id);
            break;
        }

        bbact->_vp_extra_mode = 0;
        bbact->_scale_time = -1;
    }
    break;

    case UAMSG_STARTBEAM:
    {
        szmsg = sizeof(uamessage_startBeam);
        uamessage_startBeam *stbmMsg = (uamessage_startBeam *)msg->data;

        if ( senderGone )
            break;

        NC_STACK_ypabact *bhost = yw_netStationFor(yw, stbmMsg->owner, stbmMsg->id);
        if ( !bhost )
        {
            log_netlog("\n+++ STB: Havent found robo with owner %d (%ds)\n", stbmMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        NC_STACK_yparobo *orobo = dynamic_cast<NC_STACK_yparobo *>(bhost);
        if (orobo)
        {
            orobo->_roboBeamPos = stbmMsg->pos;
            orobo->_roboBeamTimePre = 1500;

            SFXEngine::SFXe.startSound(&orobo->_soundcarrier, 9);
            orobo->_vp_extra_mode = 2;
        }
    }
    break;

    case UAMSG_ENDBEAM:
    {
        uamessage_endBeam *enbmMsg = (uamessage_endBeam *)msg->data;
        szmsg = sizeof(uamessage_endBeam);

        if ( senderGone )
            break;

        NC_STACK_ypabact *bhost = yw_netStationFor(yw, enbmMsg->owner, enbmMsg->id);
        if ( !bhost )
        {
            log_netlog("\n+++ EP: Havent found robo with owner %d (%ds)\n", enbmMsg->owner, yw->_timeStamp / 1000);
            break;
        }

        bhost->_vp_extra[0].flags = 0;
        bhost->_vp_extra[1].flags = 0;
        bhost->_vp_extra_mode = 0;
    }
    break;

    case UAMSG_EXIT:
    {
        szmsg = sizeof(uamessage_exit);
        uamessage_exit *exitMsg = (uamessage_exit *)msg->data;

        if ( senderGone && exitMsg->norm )
            break;

        if ( g_netShared.Active() )
        {
            // a guest leaving takes nothing with it; the host leaving ends the session (its end message came first)
            if ( seatRec )
            {
                seatRec->status = 3;
                seatRec->gone = true;
                if ( NetSeats::Slot *sl = g_netShared.table.At(NetSeats::SeatOfWire(g_netShared.SeatOfConn(msg->senderId))) )
                    sl->leftClean = true;
            }
            printf("[SHARED] %s left the mission (%s)\n", msg->senderName.c_str(), exitMsg->norm ? "quit" : "ended");
            fflush(stdout);
            if ( yw->_GameShell->isHost && yw->_isNetGameStarted )
                sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER),
                           fmt::sprintf(Locale::Text::Advanced(Locale::ADV_SHARED_GUEST_LEFT), msg->senderName));
            break;
        }

        if ( exitMsg->norm )
        {
            log_netlog(">>> received ANNOUNCEQUIT from %s at %d\n", msg->senderName.c_str(), yw->_timeStamp / 1000);
            yw->_GameShell->netPlayers[owner].Status = 3;
        }

        NC_STACK_ypabact *bhost = yw->yw_getHostByOwner(exitMsg->owner);

        if ( !bhost || bhost->_status == BACT_STATUS_DEAD )
        {
            if ( exitMsg->norm )
                break;
        }

        yw->_netEvent.EventType = 5;
        yw->_netEvent.TimeStamp = yw->_timeStamp;
        yw->_netEvent.PlayerName = msg->senderName;

        yw_arg159 arg159;
        arg159.Priority = 50;
        arg159.unit = NULL;

        switch ( exitMsg->owner )
        {
        case 3:
            arg159.MsgID = 86;
            break;

        case 4:
            arg159.MsgID = 85;
            break;

        case 6:
            arg159.MsgID = 84;
            break;

        case 1:
            arg159.MsgID = 83;
            break;

        default:
            break;
        }

        yw->ypaworld_func159(&arg159);
    }
    break;

    case UAMSG_CRC:
    {
        szmsg = sizeof(uamessage_crc);
        uamessage_crc *crcMsg = (uamessage_crc *)msg->data;

        if ( senderGone )
            break;

        if ( crcMsg->lvlID != (uint32_t)yw->_GameShell->netLevelID )
        {
            log_netlog("data checksum from %s for level %u, not the current %d: ignored\n", msg->senderName.c_str(),
                       crcMsg->lvlID, yw->_GameShell->netLevelID);
            break;
        }

        // a shared host, a seat in the lobby: a check that differs from the host's and was made before the seat held the
        // host's current campaign state (the host changed it a moment ago), or one that its HELD of that state already
        // answered with the matching check, is not judged and not kept (it came late, from the last campaign)
        if ( g_netShared.Host() && !yw->_isNetGameStarted && yw->_GameShell->netCRC && crcMsg->checksum != yw->_GameShell->netCRC &&
             CoopManifestNet::HostCurrent() )
        {
            const int cs = g_netShared.table.SeatOf(msg->senderId);
            const NetSeats::Slot *csl = g_netShared.table.At(cs);
            if ( csl && csl->state == NetSeats::LOBBY &&
                 (!CoopManifestNet::SeatHolds(cs) || CoopManifestNet::SeatHeldCheck(cs, (int)crcMsg->lvlID, yw->_GameShell->netCRC)) )
            {
                printf("[SHARED] %s: a data check from before the host's campaign state reached it: not judged\n", msg->senderName.c_str());
                fflush(stdout);
                break;
            }
        }

        int32_t index = yw->_netDriver->GetPlayerIndex(msg->senderName);
        if ( index >= 0 && index < (int32_t)yw->_GameShell->lobbyPlayers.size() )
            yw->_GameShell->lobbyPlayers[index].DataChecksum = crcMsg->checksum;
        if ( g_netShared.Host() )
        {
            // kept by connection and level: the start checks the connections that are there at that moment
            NetShared::Session::DataCheck &dc = g_netShared.dataByConnection[msg->senderId];
            dc.level = (int)crcMsg->lvlID;
            dc.checksum = crcMsg->checksum;
        }

        yw->_GameShell->takTime = 0;

        // Different level or rules data: a WARNING on both sides, and the game goes on. Players bring their own
        // copy of the 1998 data (language editions and re-releases differ in comments and titles), so a refusal
        // could lock out a pair that plays fine; the version and build check is what refuses.
        UserData *gs = yw->_GameShell;
        if ( g_netShared.Host() && !yw->_isNetGameStarted && gs->netCRC == 0 )
            yw->SendCRC(gs->netLevelID);   // the host's own first: the guest's must be judged now
        const NetSeats::Slot *crcSeat = g_netShared.Host() ? g_netShared.table.At(g_netShared.table.SeatOf(msg->senderId)) : nullptr;
        const bool lateCheck = crcSeat && crcSeat->late && crcSeat->state == NetSeats::JOINING;   // a friend joining the running mission
        if ( g_netShared.Host() && (!yw->_isNetGameStarted || lateCheck) && gs->netCRC != 0 && crcMsg->checksum != gs->netCRC &&
             StriCmp(msg->senderName, gs->netPlayerName) != 0 )
        {
            // A guest builds the shared world from its own copy of the mission: different (or missing) mission data
            // would give it another world. Refused with the foundation's reason, before the start.
            uamessage_refuse rf;
            rf.msgID = UAMSG_REFUSE;
            rf.owner = 0;
            rf.reason = NetJoin::REFUSE_DATA;
            rf.hostChecksum = gs->netCRC;
            rf.yourChecksum = crcMsg->checksum;
            if ( !CoopControl::MessageToSeat(yw, NetSeats::SeatOfWire(g_netShared.SeatOfConn(msg->senderId)), &rf, sizeof(rf), true) )
                yw->NetSendMessage(&rf, sizeof(rf), msg->senderName, true);
            yw->_netDriver->KickIdLater(msg->senderId, 3000, NC_STACK_windp::kKickData);
            CoopControl::DataChecked(yw, msg->senderId, (int)crcMsg->lvlID, crcMsg->checksum, false);
            // the refusal stands until the connection is gone: its seat is freed now (nothing it sends counts any
            // more, a later matching checksum included) and it is in no briefing or start set
            CoopControl::Detach(yw, g_netShared.table.SeatOf(msg->senderId), "different mission data", Locale::ADV_COOP_LOST, false,
                                NC_STACK_windp::kKickData);
            printf("[SHARED] refused %s: different mission data for level %d (theirs %08x, ours %08x)\n", msg->senderName.c_str(),
                   gs->netLevelID, crcMsg->checksum, gs->netCRC);
            fflush(stdout);
            break;
        }
        if ( g_netShared.Host() && gs->netCRC != 0 && crcMsg->checksum == gs->netCRC )
            CoopControl::DataChecked(yw, msg->senderId, (int)crcMsg->lvlID, crcMsg->checksum, true);   // a joining seat enters the lobby
        if ( !g_netShared.Active() && !yw->_isNetGameStarted && gs->netCRC != 0 && crcMsg->checksum != 0 && crcMsg->checksum != gs->netCRC &&
             StriCmp(msg->senderName, gs->netPlayerName) != 0 )
        {
            static std::set<std::string> warned;   // once per player and level
            static int warnedLevel = -1;
            if ( warnedLevel != gs->netLevelID )
            {
                warned.clear();
                warnedLevel = gs->netLevelID;
            }
            if ( warned.size() < 16 && warned.insert(NetFingerprint::Lower(msg->senderName)).second )
            {
                printf("[MP-NET] different game data: %s (theirs %08x, ours %08x): playing on\n", msg->senderName.c_str(),
                       crcMsg->checksum, gs->netCRC);
                fflush(stdout);
                sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER),
                           fmt::sprintf(Locale::Text::Advanced(Locale::ADV_NET_GUEST_REFUSED), msg->senderName));
                sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), Locale::Text::Advanced(Locale::ADV_NET_DATA_HINT));
            }
        }
    }
    break;

    case UAMSG_REQPING:
    {
        uamessage_ping *pingMsg = (uamessage_ping *)msg->data;
        szmsg = sizeof(uamessage_ping);

        if ( senderGone )
            break;

        uamessage_ping pongMsg;
        pongMsg.owner = yw->_GameShell->netPlayerOwner;
        pongMsg.msgID = UAMSG_PONG;
        pongMsg.timestamp = pingMsg->timestamp;

        yw->NetSendMessage(&pongMsg, sizeof(pongMsg), msg->senderName, true);

        if ( yw->_updateMessage.frameTime >= 3 )
            break;

        yw->_netDriver->FlushBroadcastBuffer();
    }
    break;

    case UAMSG_PONG:
    {
        uamessage_ping *pongMsg = (uamessage_ping *)msg->data;
        szmsg = sizeof(uamessage_ping);

        if ( senderGone )
            break;

        if ( g_netShared.Active() )
        {
            // shared station: only the answer to the host's last ping to that seat counts, once; a guest's latency is
            // logged and never holds the host's world (the host simulates it for everybody)
            uint32_t lat = 0;
            if ( !yw->_GameShell->isHost || !seatRec || !seatRec->ping.Answer(pongMsg->timestamp, yw->_timeStamp, &lat) )
            {
                static uint32_t ignored = 0;
                if ( ++ignored <= 5 || (ignored % 100) == 0 )
                    printf("[SHARED] ping answer from %s ignored (no ping of this time outstanding; %u ignored)\n",
                           msg->senderName.c_str(), ignored);
                break;
            }
            seatRec->latency = lat;
            if ( lat >= 7000 )
                printf("[SHARED] %s answers pings after %u ms; the mission plays on\n", msg->senderName.c_str(), lat);
            break;
        }

        int latency = yw->_GameShell->netPlayers[owner].Latency;

        if (latency)
            yw->_GameShell->netPlayers[owner].Latency = (4 * latency + yw->_timeStamp - pongMsg->timestamp) / 5;
        else
            yw->_GameShell->netPlayers[owner].Latency = yw->_timeStamp - pongMsg->timestamp;

        if ( yw->_GameShell->isHost && yw->_GameShell->netProblem != 1 && yw->_GameShell->netPlayers[owner].Latency >= 7000 )
        {
            yw->_GameShell->netProblem = 1;
            yw->_GameShell->netProblemCountDown = 200;
            yw->_GameShell->latencyCheck = 5;

            uamessage_startproblem prblm;
            prblm.owner = yw->_GameShell->netPlayerOwner;
            prblm.msgID = UAMSG_STARTPROBLEM;
            prblm.problem = 1;

            yw->NetBroadcastMessage(&prblm, sizeof(prblm), true);
        }
    }
    break;

    case UAMSG_STARTPROBLEM:
    {
        uamessage_startproblem *prblmMsg = (uamessage_startproblem *)msg->data;
        szmsg = sizeof(uamessage_startproblem);

        if ( senderGone )
            break;

        yw->_GameShell->netProblem = prblmMsg->problem;

        if ( prblmMsg->problem != 1 )
            break;

        yw->_GameShell->netProblemCountDown = 500;
    }
    break;

    case UAMSG_ENDPROBLEM:
    {
        uamessage_endproblem *eprblmMsg = (uamessage_endproblem *)msg->data;
        szmsg = sizeof(uamessage_endproblem);

        if ( senderGone )
            break;

        yw->_GameShell->netAllOk = eprblmMsg->solved;
        yw->_GameShell->netAllOkCountDown = 3000;

        if ( eprblmMsg->solved == 3 )
            yw->_GameShell->netAllOkCountDown = 0;

        yw->_GameShell->netProblem = 0;
    }
    break;

    case UAMSG_SCORE:
    {
        uamessage_score *scoreMsg = (uamessage_score *)msg->data;
        szmsg = sizeof(uamessage_score);

        yw->_gameplayStats = scoreMsg->status;

    }
    break;

    case UAMSG_REFUSE:
    {
        szmsg = sizeof(uamessage_refuse);
        const uamessage_refuse *rf = (const uamessage_refuse *)msg->data;
        UserData *gs = yw->_GameShell;

        // only the host may refuse, and only before the game starts
        if ( gs->isHost || yw->_isNetGameStarted || msg->senderName.empty() )
            break;

        printf("[MP-NET] refused by the host: reason %d (host data %08x, this game %08x)\n", (int)rf->reason,
               rf->hostChecksum, rf->yourChecksum);
        fflush(stdout);

        gs->yw_netcleanup();                        // leave the session as Back does
        yw->_netDriver->SetMode(false);             // ready to connect again
        yw->_netDriver->SetRefusal(rf->reason, g_netShared.levelMissing ? std::string("mission") : std::string());
        if ( g_netShared.Active() )
            printf("[SHARED] refused by the host: %s\n", g_netShared.levelMissing ? "this computer does not have the mission"
                                                                               : "different mission data");
        fflush(stdout);
        yw_NetSharedSetSession(yw, false, 0);
        gs->netSelMode = UserData::NETSCREEN_ENTER_IP;
        gs->netName = "";
        gs->netNameCurPos = 0;
        return 0;                                   // the session is gone: nothing after this in the packet counts
    }

    case UAMSG_DIGEST:
    {
        szmsg = sizeof(uamessage_digest);
        const uamessage_digest *dg = (const uamessage_digest *)msg->data;

        if ( !yw->_isNetGameStarted || senderGone || dg->owner == 0 )
            break;

        // newer than the last one from that player (sequence and game time; reset at the mission start) or ignored
        // before any work; caps and spacing are only counted (the sender schedules in game time)
        {
            const uint32_t now = SDL_GetTicks();
            int cells = 0;
            bool caps = true;
            for (int o = 0; o < 8; o++)
            {
                cells += dg->sectors[o];
                if ( dg->units[o] > 4096 || dg->energy[o] < 0 )
                    caps = false;
            }
            if ( !caps || cells > yw->_mapSize.x * yw->_mapSize.y )
                yw_netUnproven("summary totals beyond their caps");
            // watermarks per sender: per owner in versus, per seat in a shared mission (one owner, several machines)
            uint32_t &wSeq = seatRec ? seatRec->digestSeq : g_dgSeq[dg->owner];
            uint32_t &wTime = seatRec ? seatRec->digestGameTime : g_dgGameTime[dg->owner];
            uint32_t &wArr = seatRec ? seatRec->digestArrival : g_dgArrival[dg->owner];
            if ( dg->seq <= wSeq || dg->gameTime <= wTime )
            {
                log_netlog("[NET-DIGEST] summary #%u from %s ignored (not newer)\n", dg->seq, msg->senderName.c_str());
                break;
            }
            if ( wArr && now - wArr < NetDigest::kIntervalMs / 2 )
                yw_netUnproven("summaries closer than 5 s");
            wSeq = dg->seq;
            wTime = dg->gameTime;
            wArr = now;
        }

        NetDigest::State theirs;
        for (int o = 0; o < 8; o++)
        {
            theirs.units[o] = dg->units[o];
            theirs.sectors[o] = dg->sectors[o];
            theirs.energy[o] = dg->energy[o];
        }
        const NetDigest::State mine = yw_netLocalDigest(yw);
        // the owners the sender simulates: versus its own; shared: the host all of them, a guest none
        uint32_t authMask = (dg->owner < 8) ? (1u << dg->owner) : 0u;
        if ( g_netShared.Active() )
            authMask = (!yw->_GameShell->isHost && StriCmp(msg->senderName, yw->_netDriver->HostName()) == 0) ? 0xFEu : 0u;
        const NetDigest::Result r = NetDigest::CompareMask(mine, theirs, authMask);
        const bool resync = g_digestTrack.Feed(dg->owner, r);

        std::string verdict = r.InStep() ? "in step" : "OUT OF STEP:";
        if ( r.diff & NetDigest::DIFF_UNITS ) verdict += " units";
        if ( r.unitOwner >= 0 && g_netShared.Active() ) verdict += fmt::sprintf("(owner %d)", r.unitOwner);
        if ( r.diff & NetDigest::DIFF_ENERGY ) verdict += " energy";
        if ( r.diff & NetDigest::DIFF_SECTORS ) verdict += fmt::sprintf(" sectors(owner %d)", r.sectorOwner);

        const std::string line = fmt::sprintf("[NET-DIGEST] t=%d from %s (owner %d, #%u): %s (mine/theirs) -> %s%s;"
                                              " in step %u, out %u, resyncs %u, dropped here %u / there %u, unknown ids %u; limits exceeded (counted only): %s",
                                              yw->_timeStamp / 1000, msg->senderName, (int)dg->owner, dg->seq,
                                              yw_netDigestText(mine, theirs), verdict, resync ? ", requesting update" : "",
                                              g_digestTrack.inStep, g_digestTrack.outOfStep, g_digestTrack.resyncs,
                                              g_netDropped.total, dg->dropped, (unsigned)g_ghostIds.size(), yw_netUnprovenText());
        log_netlog("%s\n", line.c_str());
        printf("%s\n", line.c_str());
        fflush(stdout);

        if ( resync )
            *err = msg->senderName;   // the existing request-update path (rate-limited per player)
    }
    break;

    case UAMSG_SHARED:
    {
        szmsg = sizeof(uamessage_shared);
        const uamessage_shared *sh = (const uamessage_shared *)msg->data;

        if ( !g_netShared.Guest() || senderGone || (int)sh->level != g_netShared.level )
            break;
        if ( sh->kind == uamessage_shared::KIND_BRIEF )
        {
            // co-op campaign (src/coop_page.h): the host's briefing, in the lobby only
            if ( !yw->_isNetGameStarted && !g_netShared.loaded )
                CoopPage::BriefingFromHost(yw, sh->value[0] != 0, sh->value[1], (uint32_t)sh->value[2], (uint32_t)sh->value[3]);
            break;
        }
        if ( !g_netShared.loaded && sh->kind != uamessage_shared::KIND_END )
        {
            log_netlog("[SHARED] state message %d before the mission is built here: dropped\n", (int)sh->kind);
            break;
        }

        if ( sh->kind == uamessage_shared::KIND_STATION || sh->kind == uamessage_shared::KIND_START ||
             sh->kind == uamessage_shared::KIND_BUILT || sh->kind == uamessage_shared::KIND_UPGRADE )
            yw_netGuestSharedWorld(yw, sh);
        else if ( sh->kind == uamessage_shared::KIND_END && sh->value[1] != 0 && (uint32_t)sh->value[1] != g_netShared.startId )
        {
            // the END of another start (an earlier run of this level): nothing here is its business
            printf("[SHARED] an END for start %08x ignored (this computer's start is %08x)\n", (uint32_t)sh->value[1], g_netShared.startId);
            fflush(stdout);
        }
        else if ( sh->kind == uamessage_shared::KIND_END && sh->value[3] != 0 &&
                  (uint32_t)sh->value[3] == g_netShared.endSerial )
        {
            // the same end again (the host re-sends it until answered): answered again, nothing else changes
            SharedPlay::GuestEndAck(yw, (uint32_t)sh->value[3]);
        }
        else if ( sh->kind == uamessage_shared::KIND_END && !(yw->_levelInfo.State == TLevelInfo::STATE_PLAYING ||
                                                              yw->_levelInfo.State == TLevelInfo::STATE_PAUSED) )
        {
            // an end while this mission is already being taken down here (or not started): the result is kept if none
            // is, and it is answered, so the host's wait does not hold for this guest
            if ( SharedPlay::g_guestOutcome.Peek(nullptr) == SharedPlay::OUTCOME_NONE )
            {
                SharedPlay::g_guestOutcome.Set(g_netShared.level, SharedPlay::OutcomeOfEnd(sh->result));
                CoopFlowNet::GuestEndTaken(yw, (uint32_t)g_netShared.level, (uint32_t)sh->value[1],
                                           SharedPlay::OutcomeOfEnd(sh->result), (uint32_t)sh->value[3]);
            }
            g_netShared.endSerial = (uint32_t)sh->value[3];
            SharedPlay::GuestEndAck(yw, (uint32_t)sh->value[3]);
        }
        else if ( sh->kind == uamessage_shared::KIND_END && (yw->_levelInfo.State == TLevelInfo::STATE_PLAYING ||
                                                             yw->_levelInfo.State == TLevelInfo::STATE_PAUSED) )   // also with the menu open
        {
            g_netShared.endSerial = (uint32_t)sh->value[3];   // a guest: the end it took (repeats are only answered)
            uint32_t t = Locale::ADV_SHARED_END_QUIT;
            const char *why = "the host left";
            const uint8_t outcome = SharedPlay::OutcomeOfEnd(sh->result);
            if ( outcome == SharedPlay::OUTCOME_WON ) { t = Locale::ADV_SHARED_END_WON; why = "won"; }
            else if ( outcome == SharedPlay::OUTCOME_LOST ) { t = Locale::ADV_SHARED_END_LOST; why = "lost"; }
            else if ( outcome == SharedPlay::OUTCOME_HOST_ENDED ) { t = Locale::ADV_SHARED_END_ENDED; why = "ended by the host"; }
            else if ( outcome == SharedPlay::OUTCOME_RESTART ) { t = Locale::ADV_FLOW_END_RESTART; why = "restart"; }
            else if ( outcome == SharedPlay::OUTCOME_RETURN ) { t = Locale::ADV_FLOW_END_RETURN; why = "return to the lobby"; }
            // kept for whoever shows the result after the mission (src/shared_play.h g_guestOutcome)
            SharedPlay::g_guestOutcome.Set(g_netShared.level, outcome);
            // the shared debriefing's key and the session flow's result (src/coop_flow_net.h)
            CoopFlowNet::GuestEndTaken(yw, (uint32_t)g_netShared.level, (uint32_t)sh->value[1], outcome, (uint32_t)sh->value[3]);
            sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), Locale::Text::Advanced(t));
            printf("[SHARED] mission end from the host: %s (level %d, t=%d s%s)\n", why, g_netShared.level, yw->_timeStamp / 1000,
                   yw->_levelInfo.State == TLevelInfo::STATE_PAUSED ? ", the menu was open here" : "");
            fflush(stdout);
            SharedPlay::GuestEndAck(yw, (uint32_t)sh->value[3]);   // the host waits for this before it leaves the session
            // the guest's own campaign is untouched: its mission is left, not completed (only the host's profile advances)
            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
            yw_netSharedTestQuit();
        }
    }
    break;

    case UAMSG_SHAREDCMDS:
    {
        szmsg = sizeof(uamessage_sharedCmds);
        const uamessage_sharedCmds *cm = (const uamessage_sharedCmds *)msg->data;
        if ( !g_netShared.Guest() || !g_netShared.loaded || senderGone || (int)cm->level != g_netShared.level )
            break;
        yw_netGuestApplyCmds(yw, cm);
    }
    break;

    case UAMSG_SHAREDCELLS:
    {
        szmsg = sizeof(uamessage_sharedCells);
        const uamessage_sharedCells *sc = (const uamessage_sharedCells *)msg->data;
        // only into a mission built here (a snapshot that arrives in the menu or while loading is dropped)
        if ( !g_netShared.Guest() || !g_netShared.loaded || senderGone || (int)sc->level != g_netShared.level )
            break;
        for (int i = 0; i < sc->count; i++)
            yw_netSharedApplyCell(yw, sc->cells[i]);
    }
    break;

    case UAMSG_GORDER:
    case UAMSG_GRESULT:
    case UAMSG_LEASE:
    case UAMSG_LEASESTATE:
    {
        // playing together (src/shared_play.h): only in a running shared mission, from a seat still in it; the seat is
        // the connection's (never the header byte)
        szmsg = msgID == UAMSG_GORDER ? sizeof(uamessage_gorder) : msgID == UAMSG_GRESULT ? sizeof(uamessage_gresult)
              : msgID == UAMSG_LEASE ? sizeof(uamessage_lease) : sizeof(uamessage_leaseState);
        const uint8_t seat = g_netShared.SeatOfConn(msg->senderId);   // the connection's seat (checked: CheckShared)
        if ( !g_netShared.Active() || !g_netShared.loaded || !yw->_isNetGameStarted || senderGone || !seat )
            break;
        const bool fromHost = msg->senderId != 0 && msg->senderId == yw->_netDriver->HostId();
        if ( g_netShared.Guest() && !fromHost )
            break;   // a guest hears results and lease answers from the host only
        const uint8_t *body = (const uint8_t *)msg->data + sizeof(uamessage_base);
        if ( msgID == UAMSG_GORDER )
            SharedPlay::OnOrder(yw, seat, body);
        else if ( msgID == UAMSG_GRESULT )
            SharedPlay::OnResult(yw, body);
        else if ( msgID == UAMSG_LEASE )
            SharedPlay::OnLease(yw, seat, body);
        else
            SharedPlay::OnState(yw, seat, body);
    }
    break;

    default:
        printf("Make me yw_handleNormMsg :  UAMSG_BASE + %d\n", msgID - UAMSG_BASE);
        break;
    }

    return szmsg;
}

std::string yw_corruptionCheck(UserData *usr)
{
    NC_STACK_ypaworld *ywo = usr->p_YW;
    NC_STACK_ypabact *found = NULL;

    if ( ywo->_timeStamp - usr->deadCheckTime >= 100000 )
    {
        usr->deadCheckTime = ywo->_timeStamp;

        for ( NC_STACK_ypabact* &station : ywo->_unitsList )
        {
            // copies only: versus every station but this machine's own; shared: none on the host, all on a guest
            if ( station->_owner != 0 && (g_netShared.Active() ? !ywo->NetSimulatesRobo(station) : station->_owner != usr->netPlayerOwner) )
            {
                for ( NC_STACK_ypabact* &comm : station->_kidList )
                {
                    for ( NC_STACK_ypabact* &unit : comm->_kidList )
                    {
                        if ( ywo->_timeStamp - unit->_lastFrmStamp > 180000 )
                        {
                            found = unit;
                            break;
                        }
                    }

                    if ( found )
                        break;

                    if ( ywo->_timeStamp - comm->_lastFrmStamp > 180000 )
                    {
                        found = comm;
                        break;
                    }
                }

                if ( found )
                    break;

                if ( ywo->_timeStamp - station->_lastFrmStamp > 180000 )
                {
                    found = station;
                    break;
                }
            }

        }

        if ( found )
        {
            log_netlog("\n+++ CC: found old vehicle id %d, class %d, owner %d at time %d. Request update\n", found->_gid, found->_bact_type, found->_owner, ywo->_timeStamp / 1000);
            if ( g_netShared.Active() )
                return ywo->_netDriver->HostName();   // the host simulates every station
            return usr->netPlayers[found->_owner].Name;
        }
    }
    return "";
}

// ---- test builds: network faults on receive (UA_TEST_NET_FAULT) ----
// UA_TEST_NET_FAULT=<target>:<n>:<action>[:<ms>][,...]: the n-th received message of <target> is dropped, delayed by
// <ms>, or doubled (processed now and again a moment later), or "again" (processed now and once more after <ms>: a
// transport repeat). Targets: ck<k> (co-op control kind k), end (the mission end), brief (a briefing open or close),
// order (a guest order), lease (any lease message), leaseask (a lease request), m<id> (any message id).
#ifdef UA_TEST_HOOKS
namespace {
struct FaultRule { std::string target; int n = 0; int seen = 0; std::string action; uint32_t ms = 0; };
struct Delayed { uint32_t due = 0; std::vector<uint8_t> bytes; uint64_t from = 0; std::string name; };
std::vector<FaultRule> g_faults;
std::vector<Delayed> g_delayed;
bool g_fromDelayed = false;   // the message in hand is a held one delivered now: no rule counts or holds it again
bool g_faultsParsed = false;

std::string yw_netFaultTarget(const uint8_t *p, size_t size)
{
    uint32_t id = 0;
    memcpy(&id, p, 4);
    if ( id == UAMSG_COOP_CONTROL && size >= NetMsgCheck::kControlHeader )
        return fmt::sprintf("ck%d", (int)p[24]);
    if ( id == UAMSG_SHARED && size > 16 && p[16] == uamessage_shared::KIND_END )
        return "end";
    if ( id == UAMSG_SHARED && size > 16 && p[16] == uamessage_shared::KIND_BRIEF )
        return "brief";
    if ( id == UAMSG_GORDER )
        return "order";
    if ( id == UAMSG_LEASE && size > 24 && p[24] == SharedPlay::LK_ASK )
        return "leaseask";
    if ( id == UAMSG_LEASE )
        return "lease";
    return std::string();
}
}

// true = the message was taken away here (dropped, or delayed: it comes back later as a packet of its own)
bool yw_netTestFault(const uint8_t *p, size_t size, const windp_recvMsg &from)
{
    if ( !g_faultsParsed )
    {
        g_faultsParsed = true;
        if ( const char *v = getenv("UA_TEST_NET_FAULT") )
        {
            std::string all = std::string(v) + ",", item;
            for ( char ch : all )
            {
                if ( ch != ',' ) { item += ch; continue; }
                std::vector<std::string> f;
                std::string w;
                for ( char c2 : item + ":" )
                {
                    if ( c2 == ':' ) { f.push_back(w); w.clear(); }
                    else w += c2;
                }
                if ( f.size() >= 3 )
                {
                    FaultRule r;
                    r.target = f[0];
                    r.n = atoi(f[1].c_str());
                    r.action = f[2];
                    r.ms = f.size() >= 4 ? (uint32_t)atoi(f[3].c_str()) : 0;
                    g_faults.push_back(r);
                    printf("[NET-TEST] fault: %s #%d %s %u ms\n", r.target.c_str(), r.n, r.action.c_str(), r.ms);
                }
                item.clear();
            }
        }
    }
    if ( g_faults.empty() || g_fromDelayed )
        return false;
    uint32_t id = 0;
    memcpy(&id, p, 4);
    const std::string t = yw_netFaultTarget(p, size);
    FaultRule *hit = nullptr;
    for ( FaultRule &r : g_faults )   // every rule of this target counts the message, the first due one acts
        if ( (r.target == t || r.target == fmt::sprintf("m%u", id)) && ++r.seen == r.n && !hit )
            hit = &r;
    if ( hit )
    {
        FaultRule &r = *hit;
        printf("[NET-TEST] fault: %s #%d from %s: %s\n", r.target.c_str(), r.n, from.senderName.c_str(), r.action.c_str());
        fflush(stdout);
        if ( r.action == "drop" )
            return true;
        Delayed d;
        d.due = SDL_GetTicks() + (r.action == "dup" ? 50 : r.ms);
        d.bytes.assign(p, p + size);
        d.from = from.senderId;
        d.name = from.senderName;
        g_delayed.push_back(d);
        return r.action != "dup" && r.action != "again";   // doubled / again after <ms>: processed now too
    }
    return false;
}

// a delayed (or doubled) message whose time has come, as a packet of its own from its sender
bool yw_netTestTakeDelayed(windp_recvMsg *m)
{
    g_fromDelayed = false;
    const uint32_t now = SDL_GetTicks();
    for ( size_t i = 0; i < g_delayed.size(); i++ )
        if ( (int32_t)(now - g_delayed[i].due) >= 0 )
        {
            m->msgType = RECVMSG_NORMAL;
            m->_data = g_delayed[i].bytes;
            m->data = m->_data.data();
            m->size = m->_data.size();
            m->senderId = g_delayed[i].from;
            m->senderName = g_delayed[i].name;
            m->cast = 1;
            m->leaveType = 0;
            g_delayed.erase(g_delayed.begin() + i);
            printf("[NET-TEST] fault: a held message (%zu bytes) from %s delivered now\n", m->_data.size(), m->senderName.c_str());
            g_fromDelayed = true;
            return true;
        }
    return false;
}
#else
static inline bool yw_netTestFault(const uint8_t *, size_t, const windp_recvMsg &) { return false; }
static inline bool yw_netTestTakeDelayed(windp_recvMsg *) { return false; }
#endif

void yw_HandleNetMsg(NC_STACK_ypaworld *yw)
{
    UserData *usr = yw->_GameShell;

    // shared session: seats, roster, heartbeats and silence limits (lobby, loading wait and mission alike)
    if ( g_netShared.Active() )
    {
        CoopControl::Frame(yw);
        CoopFlowNet::Frame(yw);   // the session flow: pause resends, the shared report's transfers, returns (coop_flow_net.h)
        JoinRunNet::HostFrame(yw);   // friends joining the running mission (src/join_run_net.h)
        CoopSaveNet::Frame(yw);      // a saved co-op game: the save asked for, its write, the resume's hold (src/coop_save_net.h)
        // ... and their campaign state first (also while the shared pause holds the mission: the network runs)
        CoopManifestNet::HostFrame(yw, false, 0);
        CoopTargets::NetFrame(yw);   // the shared squads' targets: a guest's ageing and asks, a held host's sends
        CoopDifficultyGame::Frame(yw);   // the host's enemy: its test lines (src/coop_difficulty_game.h)
        StationFlightGame::Frame(yw);    // the mission's station movement said once; test aids (src/station_flight_game.h)
        StationTurnGame::Frame(yw);      // the mission's station turning said once (src/station_turn_game.h)
        CoopCombat::Frame(yw);       // the host's friendly-fire option to every seat that does not have it yet
        CoopChat::Frame(yw);         // a guest's chat lines the host did not answer: again, or back to the field
    }

    uint32_t upd_time;

    if ( SPEED_DOWN_NET )
        upd_time = 1400;
    else
        upd_time = usr->update_time_norm;

    if ( yw->_timeStamp - yw->_netUpdateTimeStamp > upd_time && usr->netProblem != 1 )
    {
        uamessage_vhclData *vhcldata;
        if ( yw->_netInterpolate )
        {
            vhcldata = &vhcldata_interpolate;
            vhcldata_interpolate.msgID = UAMSG_VHCLDATA_I;
        }
        else
        {
            vhcldata = &vhcldata_exact;
            vhcldata_exact.msgID = UAMSG_VHCLDATA_E;
        }

        vhcldata->tstamp = yw->_timeStamp;

        auto sendTree = [&]() {
            if ( yw->_netInterpolate )
                vhcldata->hdr.size = ((char *)&vhcldata_interpolate.data[ vhcldata->hdr.number ]) - ((char *)vhcldata);
            else
                vhcldata->hdr.size = ((char *)&vhcldata_exact.data[ vhcldata->hdr.number ]) - ((char *)vhcldata);

            vhcldata->hdr.diffTime = yw->_timeStamp - yw->_netUpdateTimeStamp;

            yw->NetBroadcastMessage(vhcldata, vhcldata->hdr.size, false);
        };

        if ( g_netShared.Host() )
        {
            // the host simulates every station: every station's tree, one message each (split by the network library
            // like the single tree of a versus game). Each goes out as its own packet, unguaranteed: a receiver reads
            // a unit-data message as the rest of its packet, so nothing may be queued behind it
            yw->_netDriver->FlushBroadcastBuffer();
            for ( NC_STACK_ypabact *robo : yw->_unitsList )
            {
                if ( robo->_bact_type != BACT_TYPES_ROBO || robo->_owner == 0 || robo->_owner > 7 )
                    continue;
                if ( yw_prepareVHCLDataOf(yw, vhcldata, robo) )
                {
                    if ( yw->_netInterpolate )
                        vhcldata->hdr.size = ((char *)&vhcldata_interpolate.data[ vhcldata->hdr.number ]) - ((char *)vhcldata);
                    else
                        vhcldata->hdr.size = ((char *)&vhcldata_exact.data[ vhcldata->hdr.number ]) - ((char *)vhcldata);
                    vhcldata->hdr.diffTime = yw->_timeStamp - yw->_netUpdateTimeStamp;
                    NetShared::PutSeat(vhcldata, g_netShared.mySeat);
                    NetShared::PutMode(vhcldata, CoopFlow::StartTag(g_netShared.startId));   // this start's tag (it skips
                                                                                             // the outgoing path)
                    if ( !usr->noSent )
                        yw->_netDriver->BroadcastLowLevel(vhcldata, vhcldata->hdr.size, false);
                    g_sharedVhclMsgs++;
                    g_sharedVhclUnits += vhcldata->hdr.number;
                }
            }
            CoopTargets::HostSend(yw);   // the shared squads' targets and routes that changed (src/coop_targets.h)
        }
        else if ( g_netShared.Guest() )
        {
            // a guest simulates nothing: it sends no unit data
        }
        else if ( yw_prepareVHCLData(yw, vhcldata) )
            sendTree();

        yw->_netUpdateTimeStamp = yw->_timeStamp;
    }

    if ( yw->_isNetGameStarted && usr->netProblem != 1 )
    {
        if ( g_digestNext == 0 )
            g_digestNext = yw->_timeStamp + NetDigest::kIntervalMs;
        else if ( yw->_timeStamp >= g_digestNext )
        {
            g_digestNext = yw->_timeStamp + NetDigest::kIntervalMs;
            yw_netSendDigest(yw);
        }
    }

    if ( g_netShared.Active() && yw->_isNetGameStarted )
        yw_netSharedFrame(yw);

#ifdef UA_TEST_HOOKS
    yw_netTestMissionFrame(yw);
#endif

    if ( usr->isHost )
    {
        if ( yw->_isNetGameStarted )
        {
            if ( usr->sendScoreCountDown < 0 )
            {
                uamessage_score scoreMsg;
                scoreMsg.owner = usr->netPlayerOwner;
                scoreMsg.msgID = UAMSG_SCORE;

                for(int i = 0; i < 8; i++)
                    scoreMsg.status[i] = yw->_gameplayStats[i];

                yw->NetBroadcastMessage(&scoreMsg, sizeof(scoreMsg), false);

                usr->sendScoreCountDown = 1500;
            }
            else
            {
                usr->sendScoreCountDown -= usr->DTime;
            }

        }
    }

    uint32_t msgcount = 0;
    std::string err_sender;

    windp_recvMsg recvMsg;

    int eventBudget = 512;   // at most this many network events per frame; the rest wait for the next frame
    while ( eventBudget-- > 0 && (yw_netTestTakeDelayed(&recvMsg) || yw->_netDriver->Recv(&recvMsg)) )
    {
        if (recvMsg.msgType != RECVMSG_NONE)
        {
            usr->netrecv_count += recvMsg._data.size();
            g_sharedRecv += recvMsg._data.size();

            msgcount++;

            if ( yw->_levelInfo.State != TLevelInfo::STATE_ABORTED || !yw->_isNetGameStarted )
            {
                if ( yw->_netDriver->GetPlayerCount() * 10 >= msgcount )
                {
                    yw->_netInfoOverkill = false;
                }
                else
                {
                    yw->_netInfoOverkill = true;
                    static NetRateLimit::LogLine overkillLog;
                    if ( overkillLog.Take() )
                        log_netlog("Info overkill !!! (msg-count %d at %ds; %u times so far)\n", msgcount, yw->_timeStamp / 1000,
                                   overkillLog.count);
                    usr->problemTimer = 4000;
                }

                err_sender[0] = 0;

                switch ( recvMsg.msgType )
                {
                case RECVMSG_CREATEPLAYER:
                {

                    if ( usr->isHost && usr->remoteMode && usr->netSelMode == UserData::NETSCREEN_INSESSION )
                    {
                        if ( usr->netLevelID > 0 && usr->netLevelID < 256 )
                        {
                            uamessage_lobbyInit lbyMsg;
                            strncpy(lbyMsg.hostName, usr->netPlayerName.c_str(), 64);
                            lbyMsg.msgID = UAMSG_LOBBYINIT;
                            lbyMsg.lvlID = usr->netLevelID;
                            lbyMsg.owner = 0;

                            yw->NetBroadcastMessage(&lbyMsg, sizeof(lbyMsg), true);
                        }
                    }

                    // shared session: the new connection asks the host's registry for a seat (src/net_seats.h); a
                    // fifth player, or one arriving while the mission runs, is refused with its reason there
                    if ( usr->isHost && g_netShared.Host() )
                        CoopControl::Connected(yw, recvMsg.senderId, recvMsg.senderName);

                    // a shared session's lobby rows come from the seat registry: no faction welcome from a guest, no row
                    // written by the transport's count (two join events can see the same final count)
                    if ( g_netShared.Active() && !usr->isHost )
                        break;

                    uamessage_welcome wlcmMsg;
                    wlcmMsg.owner = 0;
                    wlcmMsg.msgID = UAMSG_WELCOME;
                    wlcmMsg.fraction = usr->SelectedFraction;
                    wlcmMsg.rdy = usr->rdyStart;

                    yw->NetSendMessage(&wlcmMsg, sizeof(wlcmMsg), recvMsg.senderName, true);

                    if ( usr->netLevelID )
                        yw->SendCRC(usr->netLevelID);

                    int plid = yw->_netDriver->GetPlayerCount();

                    // the lobby has four places; a count outside them names nobody
                    if ( !g_netShared.Active() && plid >= 1 && plid <= (int)usr->lobbyPlayers.size() )
                    {
                        usr->lobbyPlayers[plid - 1].Name = recvMsg.senderName;
                        usr->lobbyPlayers[plid - 1].Welcomed = true;
                    }
                }
                break;

                case RECVMSG_DESTROYPLAYER:
                {
                    bool itisI = false;
                    bool plFound = false;

                    if ( !StriCmp(usr->netPlayerName, recvMsg.senderName) )
                    {
                        itisI = true;
                        yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
                    }

                    for(size_t i = 0; i < usr->lobbyPlayers.size(); i++)
                    {
                        if ( !StriCmp(usr->lobbyPlayers[i].Name, recvMsg.senderName) )
                        {
                            for (size_t j = i; j < usr->lobbyPlayers.size() - 1; j++)
                                usr->lobbyPlayers[j] = usr->lobbyPlayers[ j + 1 ];

                            plFound = true;
                            break;
                        }
                    }

                    log_netlog(">>> Received a destroy player for %s at %d\n", recvMsg.senderName.c_str(), yw->_timeStamp / 1000);

                    if ( g_netShared.Active() && !itisI )
                    {
                        // shared station: a player leaving takes nothing of the world with it; only its own seat
                        // (by its connection: the name is already gone from the player list) is freed
                        const uint8_t gs = g_netShared.SeatOfConn(recvMsg.senderId);
                        const bool wasHost = !usr->isHost && recvMsg.senderId != 0 && recvMsg.senderId == g_netShared.ConnOf(1);
                        if ( gs )
                        {
                            if ( g_netShared.seats[gs].status != 3 )
                                g_netShared.seats[gs].status = 4;
                            g_netShared.seats[gs].gone = true;
                        }
                        printf("[SHARED] %s is gone from the session (seat %d) at %d s; %s\n", recvMsg.senderName.c_str(), (int)gs,
                               yw->_timeStamp / 1000, usr->isHost ? "the mission plays on" : wasHost ? "the host left" : "another guest left");
                        fflush(stdout);
                        if ( usr->isHost && yw->_isNetGameStarted && plFound && (gs == 0 || g_netShared.seats[gs].status != 3) )
                            sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER),
                                       fmt::sprintf(Locale::Text::Advanced(Locale::ADV_SHARED_GUEST_LEFT), recvMsg.senderName));
                        if ( usr->isHost )
                            CoopControl::Disconnected(yw, recvMsg.senderId, recvMsg.senderName, gs && g_netShared.seats[gs].status == 3);
                        if ( !usr->isHost && (wasHost || (!g_netShared.ConnOf(1) && StriCmp(recvMsg.senderName, yw->_netDriver->HostName()) == 0)) &&
                             yw_netSharedGuestInMission(yw) && yw->_isNetGameStarted )
                        {
                            SharedPlay::g_guestOutcome.Set(g_netShared.level, SharedPlay::OUTCOME_HOST_LEFT);
                            s_sharedGoneKind = NC_STACK_windp::END_HOST_LEFT;   // the host itself left the session
                            // the host is gone without an end message: the mission cannot go on here
                            sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), Locale::Text::Advanced(Locale::ADV_SHARED_END_QUIT));
                            printf("[SHARED] mission end: the host left without an end message (t=%d s%s)\n", yw->_timeStamp / 1000,
                                   yw->_levelInfo.State == TLevelInfo::STATE_PAUSED ? ", the menu was open here" : "");
                            fflush(stdout);
                            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
                            yw_netSharedTestQuit();
                        }
                    }
                    else if ( !usr->HasInited && plFound)
                    {
                        for ( UserData::TNetPlayerData &pl : usr->netPlayers )
                        {
                            if ( !StriCmp(pl.Name, recvMsg.senderName) )
                            {
                                if ( pl.Status != 3 )
                                    pl.Status = 4;
                                break;
                            }
                        }

                        if ( !yw->_isNetGameStarted && !itisI )
                        {
                            if ( usr->netProblem != 3 )
                            {
                                usr->netProblem = 4;
                                usr->netProblemCountDown = 15000;
                            }
                        }

                        yw_cleanPlayer(yw, recvMsg.senderName, 0, 0);
                    }
                    else
                    {
                        if ( plFound )
                            log_netlog("    but netgame was not startet!\n");
                        else
                            log_netlog("    but the player doesn't exist anymore!\n");
                    }
                }
                break;

                case RECVMSG_HOST:
                    usr->isHost = true;
                    if ( !yw->_isNetGameStarted )
                    {
                        int v70 = 0;
                        yw->_netDriver->LockSession(&v70);

                        usr->rdyStart = true;
                        usr->blocked = false;

                        int32_t index = yw->_netDriver->GetMyIndex();
                        if ( index != -1 )
                            usr->lobbyPlayers[index].Ready = true;
                    }
                    break;

                case RECVMSG_NORMAL:
                {
                    size_t msgSizes = 0;
                    uint32_t msgcnt = 0;

                    while ( 1 )
                    {
                        msgcnt++;

                        if ( msgcnt > 100 )
                        {
                            log_netlog("Strange Number of Messages (>100)\n");
                            break;
                        }

                        // nothing in a message is used before it is checked (src/net_msgcheck.h)
                        const size_t left = recvMsg._data.size() - msgSizes;
                        const NetMsgCheck::Verdict vd = NetMsgCheck::Check((const uint8_t *)recvMsg.data, left,
                                                                           MsgLayouts().data(), MsgLayouts().size());
                        if ( vd.result != NetMsgCheck::OK )
                        {
                            yw_netDropped(yw, vd.result, vd.id, recvMsg.senderName, left);
                            break;   // the rest of this packet cannot be trusted
                        }
                        // test builds: a chosen message dropped, delayed or doubled here (UA_TEST_NET_FAULT)
                        if ( yw_netTestFault((const uint8_t *)recvMsg.data, vd.size, recvMsg) )
                        {
                            msgSizes += vd.size;
                            if ( msgSizes >= recvMsg._data.size() )
                                break;
                            recvMsg.data = (char *)recvMsg.data + vd.size;
                            continue;
                        }
                        NetMsgCheck::Result fr = NetMsgCheck::OK;
                        if ( g_netShared.Active() )
                        {
                            // shared session: the co-op control channel is checked and handled by its own module
                            // (src/coop_control.h); the other shared-only messages are framing-checked (direction,
                            // seat, phase, level and mission) before anything below reads them
                            if ( vd.id == UAMSG_COOP_CONTROL )
                            {
                                const size_t used = CoopControl::Receive(yw, (const uint8_t *)recvMsg.data, left, recvMsg.senderId, recvMsg.senderName);
                                if ( used == 0 )
                                    break;
                                msgSizes += used;
                                if ( msgSizes >= recvMsg._data.size() )
                                    break;
                                recvMsg.data = (char *)recvMsg.data + used;
                                continue;
                            }
                            const NetMsgCheck::SharedRule *rule = NetMsgCheck::FindShared(vd.id, SharedRules().data(), SharedRules().size());
                            if ( g_netShared.Host() )
                            {
                                const NetSeats::Slot *sl = g_netShared.table.At(g_netShared.table.SeatOf(recvMsg.senderId));
                                if ( !yw_netHostSeatAllows(sl ? sl->state : (uint8_t)NetSeats::FREE, vd.id) )
                                    fr = NetMsgCheck::WRONG_SEAT;   // no seat, or not in this seat's state
                                // a friend still joining the running mission counts for nothing yet: no order, lease or
                                // summary (src/join_run.h ProvisionalMayOriginate)
                                else if ( sl && sl->provisional && vd.id >= UAMSG_BASE &&
                                          !JoinRunNet::ProvisionalMayOriginate(vd.id - UAMSG_BASE) )
                                    fr = NetMsgCheck::WRONG_SEAT;
                            }
                            if ( fr == NetMsgCheck::OK && rule )
                                fr = NetMsgCheck::CheckShared((const uint8_t *)recvMsg.data, vd.size, *rule,
                                                              yw_NetSharedContext(yw, recvMsg.senderId, (const uint8_t *)recvMsg.data, false));
                            else if ( fr == NetMsgCheck::OK && g_netShared.Guest() && recvMsg.senderId != yw->_netDriver->HostId() &&
                                      !yw_netGuestPeerAllowed(vd.id, !g_netShared.loaded) )
                                fr = NetMsgCheck::WRONG_DIRECTION;   // another guest: not the host's word
                            // while the shared pause holds the world, a guest's drive reports and shots are not
                            // applied (the held world must not move; the next report after the resume is taken)
                            if ( fr == NetMsgCheck::OK && g_netShared.Host() && vd.id == UAMSG_LEASESTATE && CoopFlowNet::Held() )
                                fr = NetMsgCheck::WRONG_PHASE;
                            // a message of an earlier start (the same level started again at once: a retry of the
                            // old start's world, receipts or END on the kept connection) is not this start's
                            // (a friend joining the running mission has no start yet: its untagged checks and receipts are
                            // its own, judged by its seat's step: src/join_run.h)
                            const uint8_t tag = ((const uint8_t *)recvMsg.data)[NetShared::kModeOffset];
                            const NetSeats::Slot *fromSlot = g_netShared.Host() ? g_netShared.table.At(g_netShared.table.SeatOf(recvMsg.senderId)) : nullptr;
                            const bool joinerUntagged = fromSlot && fromSlot->provisional && fromSlot->state == NetSeats::JOINING && tag == 0;
                            if ( fr == NetMsgCheck::OK && g_netShared.loaded && vd.id != UAMSG_LOAD && !joinerUntagged &&
                                 !CoopFlow::StartTagOk(tag, g_netShared.startId) )
                                fr = NetMsgCheck::STALE_EPOCH;
                            // between missions (the session kept, nothing loaded here) old world traffic can still
                            // arrive: only lobby messages are read (src/coop_flow.h LobbyMessage)
                            if ( fr == NetMsgCheck::OK && g_netShared.Guest() && !g_netShared.loaded && vd.id >= UAMSG_BASE &&
                                 !CoopFlow::LobbyMessage(vd.id - UAMSG_BASE, vd.id == UAMSG_SHARED && vd.size > 16
                                                                                 ? ((const uint8_t *)recvMsg.data)[16] : 0) )
                                fr = NetMsgCheck::WRONG_PHASE;
                            // a friend joining the running mission takes nothing of the world before its own mission
                            // state is in and its start committed: lobby messages and the mission's END only
                            // (src/join_run_net.h GuestFenced)
                            if ( fr == NetMsgCheck::OK && g_netShared.loaded && JoinRunNet::GuestFenced() && vd.id >= UAMSG_BASE )
                            {
                                const uint8_t kind = vd.id == UAMSG_SHARED && vd.size > 16 ? ((const uint8_t *)recvMsg.data)[16] : 0;
                                if ( !(vd.id == UAMSG_SHARED && kind == uamessage_shared::KIND_END) &&
                                     !CoopFlow::LobbyMessage(vd.id - UAMSG_BASE, kind) )
                                    fr = NetMsgCheck::WRONG_PHASE;
                            }
                            if ( fr != NetMsgCheck::OK && (++g_sharedFrameDropped <= 40 || (g_sharedFrameDropped % 200) == 0) )
                                log_netlog("[SEATS] message %u from %s dropped before its handler: %s (%u so far)\n", vd.id,
                                           recvMsg.senderName.c_str(), NetMsgCheck::Why(fr), g_sharedFrameDropped);
                        }
                        const NetAuthority::Result ar = fr != NetMsgCheck::OK ? NetAuthority::OK
                                                      : yw_netAuthorize(yw, (const uint8_t *)recvMsg.data, vd.id, recvMsg.senderName, recvMsg.senderId);
                        if ( ar != NetAuthority::OK )
                        {
                            if ( ar == NetAuthority::GUEST_WORLD )
                                g_sharedGuestRefused++;
                            fr = NetMsgCheck::WRONG_SENDER;
                            static NetRateLimit::LogLine authorityLog;
                            if ( authorityLog.Take() )
                                log_netlog("[NET-CHECK] message %u from %s: %s (%u refused so far)\n", vd.id, recvMsg.senderName.c_str(),
                                           NetAuthority::Why(ar), authorityLog.count);
                        }
                        else if ( fr == NetMsgCheck::OK )
                            fr = yw_netCheckFields(yw, (const uint8_t *)recvMsg.data, vd.id, recvMsg.senderName);
                        if ( fr != NetMsgCheck::OK )
                        {
                            yw_netDropped(yw, fr, vd.id, recvMsg.senderName, left);
                            msgSizes += vd.size;   // this message is complete but unusable: skip only it
                            if ( msgSizes >= recvMsg._data.size() )
                                break;
                            recvMsg.data = (char *)recvMsg.data + vd.size;
                            continue;
                        }

                        uint32_t msgID = ((uamessage_base *)recvMsg.data)->msgID;
                        HNDL_MSG[ msgcnt ] = msgID;
                        if ( msgID >= UAMSG_BASE && msgID < UAMSG_BASE + 64 )
                            g_recvCount[msgID - UAMSG_BASE]++;

#ifdef UA_TEST_HOOKS
                        // test builds, a guest at a hold's edges: the world's fingerprint before the message (only a message
                        // that moved it counts as applied)
                        const bool boundary = g_netShared.Guest() && g_netShared.loaded && CoopFlowNet::BoundaryWatched();
                        const uint32_t printBefore = boundary ? CoopFlowNet::WorldPrint(yw) : 0;
#endif
                        size_t msg_size = yw_handleNormMsg(yw, &recvMsg, &err_sender);
#ifdef UA_TEST_HOOKS
                        // test builds, a guest: one of the host's world messages was handled (a hold's fingerprint waits
                        // for the ones the host sent before its hold; those at a hold's edges are printed with their source)
                        if ( boundary && msg_size && msgID >= UAMSG_BASE && msgID != UAMSG_COOP_CONTROL &&
                             !CoopFlow::LobbyMessage(msgID - UAMSG_BASE, 0) )
                            CoopFlowNet::NoteWorldApplied(msgID, ((const uamessage_base *)recvMsg.data)->tstamp, recvMsg.senderName,
                                                          (uint32_t)yw->_timeStamp, CoopFlowNet::WorldPrint(yw) != printBefore);
#endif

                        if ( !msg_size && (msgID == UAMSG_REFUSE || msgID == UAMSG_LOAD) )
                            break;   // the session was left (a refusal, a start that was not agreed)

                        static NetRateLimit::LogLine unknownLog;
                        if ( !msg_size )
                        {
                            if ( unknownLog.Take() )
                            {
                                log_netlog("    unknown message was number %d and message before was type %d\n", msgcnt, HNDL_MSG[ msgcnt - 1 ]);
                                log_netlog("    current offset is %d, size is %d (%u times so far)\n", msgSizes, recvMsg._data.size(),
                                           unknownLog.count);
                            }
                            break;
                        }

                        if ( msg_size < sizeof(uamessage_base) )
                        {
                            if ( unknownLog.Take() )
                                log_netlog("Error: Message %d has strange size %d! (%u times so far)\n", msgID, msg_size, unknownLog.count);
                            break;
                        }


                        msgSizes += msg_size;

                        if ( msgSizes >= recvMsg._data.size() )
                            break;
                        else
                            recvMsg.data = (char *)recvMsg.data + msg_size;
                    }
                    std::string crpt = yw_corruptionCheck(usr);
                    if ( !crpt.empty() )
                        err_sender = crpt;
                }
                break;

                default:
                    break;
                }

                if ( g_netShared.Host() )
                    err_sender.clear();   // a shared station's guest simulates nothing: nothing to ask it for

                if ( !err_sender.empty() )
                {
                    for (UserData::TNetPlayerLobbyData &pl : usr->lobbyPlayers)
                    {
                        if (StriCmp(pl.Name, err_sender) == 0)
                        {
                            if ( pl.UpdateCountDown == 0 && g_updateAsked.Allow(err_sender, SDL_GetTicks(), kUpdateGapMs) )
                            {
                                log_netlog("Drastic Error: Request Update from %s\n", err_sender.c_str());

                                uamessage_requpdate updMsg;
                                updMsg.msgID = UAMSG_REQUPDATE;
                                updMsg.owner = usr->netPlayerOwner;

                                yw->NetSendMessage(&updMsg, sizeof(updMsg), err_sender, true);

                                pl.UpdateCountDown = 2000;
                            }
                            break;
                        }
                    }
                }
            }
        }
    }

    if ( g_netShared.Active() )
    {
        CoopFlowNet::AfterReceive(yw);   // deadlines that an answer read just now may have met (src/coop_flow_net.h)
        JoinRunNet::HostAfterReceive(yw);   // ... and a joiner's: its answer to BEGIN was taken first (src/join_run_net.h)
    }

    usr->netrecv_time += yw->_updateMessage.frameTime;

    if ( usr->netrecv_time > 3000 )
    {
        if ( usr->netrecv_time )
        {
            usr->netrecv_speed = 1000 * usr->netrecv_count / usr->netrecv_time;
            usr->netsend_speed = 1000 * usr->netsend_count / usr->netrecv_time;
        }

        if ( usr->netrecv_bpsMin )
        {
            if ( usr->netrecv_bpsMin > usr->netrecv_speed )
                usr->netrecv_bpsMin = usr->netrecv_speed;
        }
        else
        {
            usr->netrecv_bpsMin = usr->netrecv_speed;
        }

        if ( usr->netsend_bpsMin )
        {
            if ( usr->netsend_bpsMin > usr->netsend_speed )
                usr->netsend_bpsMin = usr->netsend_speed;
        }
        else
        {
            usr->netsend_bpsMin = usr->netsend_speed;
        }

        if ( usr->netrecv_bpsMax < usr->netrecv_speed )
            usr->netrecv_bpsMax = usr->netrecv_speed;

        if ( usr->netsend_bpsMax < usr->netsend_speed )
            usr->netsend_bpsMax = usr->netsend_speed;

        usr->netsend_bpsAvr = (usr->netsend_bpsAvr * usr->net_gcnt + usr->netsend_speed) / (usr->net_gcnt + 1);
        usr->netrecv_bpsAvr = (usr->netrecv_bpsAvr * usr->net_gcnt + usr->netrecv_speed) / (usr->net_gcnt + 1);

        if ( usr->net_packet_cnt )
            usr->net_packet_size = usr->netsend_count / usr->net_packet_cnt;

        usr->net_packet_avr = (usr->net_packet_avr * usr->net_gcnt + usr->net_packet_size) / (usr->net_gcnt + 1);

        usr->net_gcnt++;

        usr->netrecv_count = 0;
        usr->netsend_count = 0;
        usr->net_packet_cnt = 0;
        usr->netrecv_time = 0;
    }
}



bool NC_STACK_ypaworld::yw_NetSetHostStations(const std::vector<MapRobo> &Robos)
{
    _levelInfo.OwnerMask = 0;
    _levelInfo.UserMask = 0;

    for (size_t i = 0; i < _GameShell->netPlayers.size(); i++)
    {
        UserData::TNetPlayerData &pl = _GameShell->netPlayers[i];
        pl.Ready = false;
        pl.Owner = i;
    }

    const MapRobo *selHost = NULL;

    int owner = 0;

    for ( const TDPPlayerData &plData :  _netDriver->GetPlayersData() )
    {
        if ( (size_t)plData.Index >= Robos.size() )
        {
            log_netlog("No Robo declared for player %d\n", Robos.size());
            return false;
        }

        int selFraction;

        if ( plData.IsItMe() )
        {
            selFraction = _GameShell->SelectedFraction;
        }
        else
        {
            selFraction = _GameShell->lobbyPlayers[plData.Index].NetFraction;
        }

        if ( selFraction == 0 )
        {
            log_netlog("Error no race for robo %s found\n", plData.name.c_str());
            return false;
        }

        switch ( selFraction )
        {
        case World::OWNER_RESIST_BIT:
            owner = 1;
            break;
        case World::OWNER_GHOR_BIT:
            owner = 6;
            break;
        case World::OWNER_MYKO_BIT:
            owner = 3;
            break;
        case World::OWNER_TAER_BIT:
            owner = 4;
            break;
        default:
            break;
        }

        selHost = NULL;
        _GameShell->lobbyPlayers[plData.Index].Owner = owner;

        for ( const MapRobo &host: Robos )
        {
            if ( owner == host.Owner )
            {
                selHost = &host;
                break;
            }
        }

        if ( !selHost )
        {
            log_netlog("Oh! No owner %d specified in LDF, but somebody wanted to play it!\n", owner);
            return false;
        }

        vec3d place(selHost->Pos);

        _GameShell->netPlayers[owner].Name = plData.name;

        ypaworld_arg136 arg136;
        arg136.stPos = place.X0Z() - vec3d::OY(30000.0);
        arg136.vect = vec3d::OY(50000.0);
        arg136.flags = 0;

        ypaworld_func136(&arg136);

        if ( arg136.isect )
            place.y += arg136.isectPos.y;
        else
            log_netlog("Warning: Robo placed without y-correction\n");

        ypaworld_arg146 arg146;
        switch ( selFraction )
        {
        case World::OWNER_RESIST_BIT:
            arg146.vehicle_id = 56;
            break;
        case World::OWNER_GHOR_BIT:
            arg146.vehicle_id = 57;
            break;
        case World::OWNER_MYKO_BIT:
            arg146.vehicle_id = 58;
            break;
        case World::OWNER_TAER_BIT:
            arg146.vehicle_id = 60;
            break;
        default:
            break;
        }
        arg146.pos = place;

        NC_STACK_ypabact *hostObj = ypaworld_func146(&arg146);

        if ( !hostObj )
        {
            log_netlog("NetPlaceRobos: Unable to create robo (owner %d, type %d)\n", plData.Index + 1, arg146.vehicle_id);
            return false;
        }

        hostObj->_owner = owner;
        hostObj->_gid |= owner << 24;

        _levelInfo.OwnerMask |= 1 << owner;

        for (NC_STACK_ypabact* &bct :  hostObj->_kidList)
        {
            bct->_gid |= owner << 24;
            bct->_owner = owner;
        }

        if ( plData.IsItMe() )
        {
            hostObj->setBACT_viewer(true);
            hostObj->setBACT_inputting(true);
            _GameShell->netPlayerOwner = owner;
            _levelInfo.UserMask |= 1 << owner;
        }

        ypaworld_func134(hostObj);

        hostObj->setBACT_bactCollisions(1);

        NC_STACK_yparobo *robo = static_cast<NC_STACK_yparobo *>(hostObj);
        robo->setROBO_fillMode(15);

        int enrg = selHost->Energy / 4;

        robo->setROBO_battVehicle(enrg);
        robo->setROBO_battBeam(enrg);
        robo->setROBO_viewAngle(selHost->ViewAngle);

#ifdef UA_TEST_HOOKS
        // Test aid UA_MP_BOT=1: the computer commander plays this machine's own station (builds squads and fights)
        // so a network test has combat with nobody at the keys. It stays the viewer and the station this machine
        // simulates, so the network code sends its units as for a player.
        if ( plData.IsItMe() && getenv("UA_MP_BOT") && atoi(getenv("UA_MP_BOT")) )
        {
            robo->NC_STACK_ypabact::setBACT_inputting(false);
            robo->_roboState &= ~NC_STACK_yparobo::ROBOSTATE_PLAYERROBO;
            robo->setROBO_epConquer(60);
            robo->setROBO_epDefense(30);
            robo->setROBO_epRadar(10);
            robo->setROBO_epPower(30);
            robo->setROBO_epSafety(10);
            robo->setROBO_epChangeplace(0);
            robo->setROBO_epRobo(60);
            robo->setROBO_epReconnoitre(20);
            printf("[NET-TEST] my station (owner %d) is played by the computer commander\n", owner);
            fflush(stdout);
        }
#endif

        hostObj->_energy = enrg;
        hostObj->_energy_max = enrg;

        if ( selHost->ReloadConst )
            hostObj->_reload_const = selHost->ReloadConst;
        else
            hostObj->_reload_const = hostObj->_energy_max;
    }
    return true;
}



size_t NC_STACK_ypaworld::ypaworld_func179(yw_arg161 *arg)
{
    if ( g_netShared.Active() )
        return yw_NetSharedLoadLevel(arg) ? 1 : 0;   // shared station: the campaign mission (src/net_shared.h)

    bact_id = 0x10000;
    
    _particles.Clear();

    TLevelDescription proto;
    bool loadOK = false;

    const bool loaded = LevelCommonLoader(&proto, arg->lvlID, arg->field_4);
    AITune::Apply(true); // a network game: every machine plays the 1998 commander, whatever its switch or file say
    if ( loaded )
    {
        if ( LoadTypeMap(proto.TypStr) )
        {
            if ( LoadOwnerMap(proto.OwnStr) )
            {
                if ( LoadHightMap(proto.HgtStr) )
                {
                    if ( yw_NetSetHostStations(proto.Robos) )
                    {
                        if ( LoadBlgMap(proto.BlgStr) )
                        {
                            for (int y = 0; y < _mapSize.y; y++)
                            {
                                for (int x = 0; x < _mapSize.x; x++)
                                {
                                    CellCheckHealth(&_cells(x, y), World::OWNER_RECALC, NULL);
                                }
                            }

                            yw_InitTechUpgradeBuildings();
                            InitGates();
                            InitSuperItems();
                            UpdatePowerEnergy();
                            
                            PrepareAllFillers();

                            if ( sb_0x451034(this) )
                                loadOK = true;
                        }
                    }
                }
            }
        }
    }

    if ( !loadOK )
    {
        log_netlog("Unable to init network level (1)\n");
        DeleteLevel();
        return 0;
    }

    _lvlPrimevalTypeMap = _lvlTypeMap;
    _lvlPrimevalOwnMap = _lvlOwnMap;

    _GameShell->msgcount = 0;

    for (UserData::TNetPlayerLobbyData &pl : _GameShell->lobbyPlayers)
    {
        pl.Msg.clear();
        pl.IsTrouble = false;
        pl.UpdateCountDown = 0;
    }

    for (UserData::TNetPlayerData &pl : _GameShell->netPlayers)
    {
        pl.DestroyFlags = 0;
        pl.Ready = false;
        pl.LastMessageTime = _timeStamp + 1000;
        pl.TimeStamp = 0;
        pl.Status = 0;
        pl.ProblemCountDown = 0;
    }

    for ( NC_STACK_ypabact* &bct : _unitsList )
        _GameShell->netPlayers[ bct->_owner ].Status = 1;

    NC_STACK_ypabact *fndHost = NULL;
    for ( NC_STACK_ypabact* &host : _unitsList )
    {
        if (host->_owner == _GameShell->netPlayerOwner)
        {
            fndHost = host;
            break;
        }
    }

    _GameShell->netPlayers[ _GameShell->netPlayerOwner ].Ready = true;
    _isNetGameStarted = false;

    _netStartTimer = System::IniConf::NetWaitStart.Get<int>();
    _GameShell->kickTime = System::IniConf::NetKickoff.Get<int>();

    log_netlog("netstarttime was initialized with %d sec\n", _netStartTimer / 1000);
    log_netlog("kickoff was initialized with      %d sec\n", _GameShell->kickTime / 1000);

    if ( fndHost )
    {
        uamessage_syncgame syncMsg;
        syncMsg.owner = _GameShell->netPlayerOwner;
        syncMsg.msgID = UAMSG_SYNCGM;
        syncMsg.hostID = fndHost->_gid;

        int gn = 0;
        int allGuns = 0;
        for(NC_STACK_ypabact* &bct : fndHost->_kidList)
        {
            if (bct->_bact_type == BACT_TYPES_GUN && ((NC_STACK_ypagun *)bct)->IsRoboGun())
                allGuns++;

            if (gn >= uamessage_syncgame::MAX_GUNS)
                continue;

            int rbgun = 0;
            if (bct->_bact_type == BACT_TYPES_GUN)
                rbgun = ((NC_STACK_ypagun *)bct)->IsRoboGun();

            if (rbgun)
            {
                syncMsg.gun[gn] = bct->_gid;
                gn++;
            }
        }

        syncMsg.gunCount = gn;

        NetBroadcastMessage(&syncMsg, sizeof(syncMsg), true);

        _netDriver->FlushBroadcastBuffer();

        log_netlog("Sent a READY TO PLAY to all for my Owner %d (%d station guns, %d sent)\n", _GameShell->netPlayerOwner, allGuns, gn);

        // the ids this machine's station starts with, so an unknown id reported elsewhere can be traced
        std::string ids;
        int n = 0;
        for (NC_STACK_ypabact *k : fndHost->_kidList)
        {
            ids += fmt::sprintf(" 0x%08x:%d", k->_gid, (int)k->_bact_type);
            for (NC_STACK_ypabact *u : k->_kidList)
                ids += fmt::sprintf(" 0x%08x:%d", u->_gid, (int)u->_bact_type);
            if ( ++n >= 40 )
                break;
        }
        printf("[NET-IDS] owner %d station 0x%08x, station guns %d (sent %d), tree:%s\n", _GameShell->netPlayerOwner,
               fndHost->_gid, allGuns, gn, ids.c_str());
        fflush(stdout);

        fndHost->setBACT_viewer(true);
    }

    yw_netMissionCountersReset(this);

    return 1;
}

// A new network mission: the transfer statistics, fresh message-check counters and state summaries
static void yw_netMissionCountersReset(NC_STACK_ypaworld *yw)
{
    NC_STACK_ypaworld *self = yw;
    UserData *_GameShell = yw->_GameShell;
    uint32_t _timeStamp = yw->_timeStamp;
    _GameShell->netsend_count = 0;
    _GameShell->netrecv_count = 0;
    _GameShell->netrecv_time = 0;
    _GameShell->netsend_speed = 0;
    _GameShell->netrecv_speed = 0;
    _GameShell->netrecv_bpsMin = 0;
    _GameShell->netrecv_bpsMax = 0;
    _GameShell->netrecv_bpsAvr = 0;
    _GameShell->netsend_bpsMin = 0;
    _GameShell->netsend_bpsMax = 0;
    _GameShell->netsend_bpsAvr = 0;
    _GameShell->net_gcnt = 0;
    _GameShell->net_packet_size = 0;
    _GameShell->net_packet_min = 0;
    _GameShell->net_packet_max = 0;
    _GameShell->net_packet_cnt = 0;
    _GameShell->net_packet_avr = 0;
    _GameShell->deadCheckTime = _timeStamp + 300000;
    _GameShell->sendScoreCountDown = 3000;

    // a new mission: fresh message-check counters and state summaries
    g_netDropped = NetMsgCheck::Counters();
    g_digestTrack = NetDigest::Tracker();
    g_digestNext = 0;
    g_digestSeq = 0;
    g_ghostIds.clear();
    g_ghostLines = 0;
    g_updateAsked.Clear();
    g_updateAnswered.Clear();
    g_updatesRefused = g_updatesRestored = 0;
    for (int o = 0; o < 8; o++)
        g_dgSeq[o] = g_dgGameTime[o] = g_dgArrival[o] = 0;
    g_unproven.clear();
    memset(g_recvCount, 0, sizeof(g_recvCount));

    self->_playersStats.fill(World::TPlayerStatus());
}


void yw_NetHandleProblems(NC_STACK_ypaworld *yw)
{
    UserData *usr = yw->_GameShell;
    switch ( usr->netProblem )
    {
    case 1:
        usr->ResetInputPeriod = true;
#ifdef __ANDROID__
        usr->netProblemCountDown--;
#else
        {
            // The game is held (ResetInputPeriod), so the countdown counted frames: 200 / 500
            // frames, 3.3 / 8.3 s at 60 fps but 1.4 / 3.5 s at 144. Count 60 fps frames of real
            // time instead (frame_rate.h).
            static float acc = 0.0f;
            acc += NC_STACK_winp::FrameMeasured();
            const int n = (int)(acc / FrameRate::kRefMeasured);
            acc -= n * FrameRate::kRefMeasured;
            usr->netProblemCountDown -= n;
        }
#endif

        if ( usr->netProblemCountDown <= 0 )
        {
            usr->netProblem = 0;
            usr->netAllOk = 3;
            usr->netAllOkCountDown = 0;

            for (UserData::TNetPlayerData &pl : usr->netPlayers)
                pl.Latency = 0;

            if ( usr->isHost )
            {
                uamessage_endproblem eProblm;
                eProblm.owner = usr->netPlayerOwner;
                eProblm.msgID = UAMSG_ENDPROBLEM;
                eProblm.solved = 3;

                yw->NetBroadcastMessage(&eProblm, sizeof(eProblm), true);
            }
        }
        break;

    case 3:
        usr->netProblemCountDown -= yw->_updateMessage.frameTime;
        if ( usr->netProblemCountDown < 0 )
        {
            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
            usr->netProblem = 0;
        }
        break;

    case 4:
        usr->netProblemCountDown -= yw->_updateMessage.frameTime;

        if ( usr->netProblemCountDown < 0 )
        {
            usr->netProblem = 0;
            for (int i = 0; i < 8; i++)
                usr->netPlayers[i].DestroyFlags &= ~2;
        }
        break;

    default:
        break;
    }
}

int yw_NetCheckPlayers(NC_STACK_ypaworld *yw)
{
    if ( g_netShared.Active() )
        return yw_netSharedCheckPlayers(yw);

    int v2 = 0;
    UserData *usr = yw->_GameShell;

    for ( const TDPPlayerData &plData : yw->_netDriver->GetPlayersData() )
    {
        if ( !plData.IsItMe() )
        {
            UserData::TNetPlayerData *plr = NULL;

            for ( UserData::TNetPlayerData &pl : usr->netPlayers )
            {
                if ( StriCmp(pl.Name, plData.name) == 0 )
                {
                    plr = &pl;
                    break;
                }
            }

            if ( plr )
            {
                if ( plr->ProblemCountDown > 0 )
                {
                    plr->ProblemCountDown -= yw->_updateMessage.frameTime;
                    if ( plr->ProblemCountDown <= 0 )
                        plr->Status = 1;
                }

                int tm = yw->_updateMessage.gTime - plr->LastMessageTime;

                if ( yw->_isNetGameStarted && tm > 7000 )
                {
                    SPEED_DOWN_NET = 1;

                    if ( tm / 1000 != (tm - yw->_updateMessage.frameTime) / 1000 )
                    {
                        log_netlog("Waiting for player %s. (time %ds at %ds)\n", plData.name.c_str(), tm / 1000, yw->_timeStamp / 1000);
                        log_netlog("    Reduce data transfer rate\n");
                    }

                    usr->problemTimer = 4000;

                    plr->Status = 2;
                    plr->ProblemCountDown = 5000;

                    if ( (yw->_updateMessage.gTime - (int)plr->LastMessageTime) > usr->kickTime )
                    {
                        if ( usr->isHost )
                        {
                            uamessage_kick msgKk;
                            msgKk.owner = plr->Owner;
                            msgKk.msgID = UAMSG_KICK;
                            snprintf(msgKk.text, sizeof(msgKk.text), "%s", plr->Name.c_str());

                            yw_cleanPlayer(yw, plr->Name, 0, 0);

                            if ( usr->netProblem != 3 )
                            {
                                usr->netProblemName = msgKk.text;
                                usr->netProblem = 4;
                                usr->netProblemCountDown = 15000;
                            }

                            v2 = 1;

                            yw->NetBroadcastMessage(&msgKk, sizeof(msgKk), true);

                            yw_DestroyPlayer(yw, msgKk.text);

                            log_netlog(">>> I have kicked off %s because I haven't heard anything for %d sec (at time %d)\n", msgKk.text, usr->kickTime / 1000, yw->_timeStamp / 1000);
                        }
                    }

                    if ( (yw->_updateMessage.gTime - plr->LastMessageTime) > 20000 )
                    {
                        if ( !usr->isHost )
                        {
                            if ( usr->netProblem != 4 && usr->netProblem != 3 )
                            {
                                usr->netProblem = 5;
                                usr->netProblemCountDown = 10;
                                v2 = 1;
                            }
                        }
                    }

                    plr->ConnectionProblem = 1;
                }
                else
                {
                    plr->ConnectionProblem = 0;
                }
            }
            else
            {
                log_netlog("Warning: No Playerdata for player %s in PlayersOK() (%ds)\n", plData.name.c_str(), yw->_timeStamp / 1000);
            }
        }
    }

    if ( usr->netProblem == 5 && !v2 )
        usr->netProblem = 0;

    return 1;
}

int yw_NetCheckPlayersInGame(NC_STACK_ypaworld *yw)
{
    if ( g_netShared.Active() )
        return yw_netSharedCheckPlayersInGame(yw);

    UserData *usr = yw->_GameShell;

    int numpl = yw->_netDriver->GetPlayerCount();

    if ( yw->_isNetGameStarted )
        return 1;

    int rdypl = 0;
    std::vector<UserData::TNetPlayerData*> wting;
    wting.reserve(World::CVMaxNetPlayers);

    for(UserData::TNetPlayerData &pl : usr->netPlayers)
    {
        if (!pl.Name.empty())
        {
            if ( pl.Ready )
                rdypl++;
            else if (pl.Owner != 0)
                wting.push_back(&pl);
        }
    }

    if ( rdypl == numpl )
    {
        yw->_isNetGameStarted = true;
        return 1;
    }

    SDL_Delay(50);

    TInputState inpt;
    Input::Engine.QueryInput(&inpt);

    CmdStream buf;
    buf.reserve(1024);

    FontUA::select_tileset(&buf, 0);
    FontUA::set_xpos(&buf, 0);
    FontUA::set_ypos(&buf, 0);
    FontUA::copy_position(&buf);
    FontUA::add_txt(&buf, 2 * yw->_screenSize.x / 3 - 1, 1,  Locale::Text::Get(Locale::LBL_WAITINGFOR, Locale::DefaultStrings::WaitingForPlayers) );
    FontUA::next_line(&buf);

    yw->_netStartTimer -= inpt.Period;
    if ( yw->_netStartTimer > 0 )
    {
        std::string timeStr = fmt::sprintf("(%d)", yw->_netStartTimer / 1000);

        FontUA::copy_position(&buf);
        FontUA::add_txt(&buf, yw->_screenSize.x / 3 - 1, 1, timeStr);
        FontUA::next_line(&buf);
    }

    for(UserData::TNetPlayerData *pl : wting)
    {
        if ( yw->_netStartTimer <= 0 && usr->isHost )
        {
            uamessage_kick msgKk;
            snprintf(msgKk.text, sizeof(msgKk.text), "%s", pl->Name.c_str());
            msgKk.msgID = UAMSG_KICK;
            msgKk.owner = pl->Owner;

            yw_cleanPlayer(yw, pl->Name, 0, 0);

            yw->NetBroadcastMessage(&msgKk, sizeof(msgKk), true);

            yw_DestroyPlayer(yw, msgKk.text);

            if ( usr->netProblem != 3 )
            {
                usr->netProblemName = msgKk.text;

                yw->_GameShell->netProblem = 4;
                yw->_GameShell->netProblemCountDown = 15000;
            }
            log_netlog(">>> I have kicked off %s because I didn't heard anything after loading (time %d)\n", msgKk.text, yw->_timeStamp / 1000);
            log_netlog("    netstarttime was %d\n", yw->_netStartTimer);
        }
        else
        {
            std::string tmpstr = "   ";
            tmpstr += pl->Name;

            FontUA::copy_position(&buf);
            FontUA::add_txt(&buf, yw->_screenSize.x - 1, 1, tmpstr);
            FontUA::next_line(&buf);
        }
    }

    if ( yw->_netStartTimer <= 0 )
    {
        if ( yw->_GameShell->isHost )
            return 1;

        FontUA::copy_position(&buf);
        FontUA::add_txt(&buf, yw->_screenSize.x - 1, 1, "WAITING FOR HOST");
        FontUA::next_line(&buf);
    }

    FontUA::set_end(&buf);

    GFX::Engine.BeginFrame();

    GFX::Engine.ProcessDrawSeq(buf);

    GFX::Engine.EndFrame();

    return 0;
}


void yw_NetCheckPing(NC_STACK_ypaworld *yw)
{
    UserData *usr = yw->_GameShell;

    if ( usr->latencyCheck <= 0 && usr->isHost && (usr->netProblem == 0 || usr->netProblem == 1) )
    {
        if ( usr->netProblem == 1 )
            usr->latencyCheck = 5;
        else
            usr->latencyCheck = 2000;

        uamessage_ping rPing;
        rPing.owner = usr->netPlayerOwner;
        rPing.msgID = UAMSG_REQPING;
        rPing.timestamp = yw->_timeStamp;
        if ( g_netShared.Active() )
        {
            if ( rPing.timestamp == 0 )
                rPing.timestamp = 1;
            for (int st = 1; st <= NetShared::kSeats; st++)
                if ( st != g_netShared.mySeat && !g_netShared.seats[st].name.empty() )
                    g_netShared.seats[st].ping.sentAt = rPing.timestamp;
        }

        yw->NetBroadcastMessage(&rPing, sizeof(rPing), true);

        if ( yw->_updateMessage.frameTime < 3 )
        {
            yw->_netDriver->FlushBroadcastBuffer();
        }
    }
    else
    {
        usr->latencyCheck -= yw->_updateMessage.frameTime;
    }
}


// ---------------------------------------------------------------- shared station (src/net_shared.h)

void yw_NetSharedSetSession(NC_STACK_ypaworld *yw, bool host, int level)
{
    g_netShared.Reset();
    CoopControl::Reset();
    CoopFlowNet::SessionEnd();   // nothing of an earlier session's flow
    JoinRunNet::SessionEnd();    // nor of its joins
    CoopCombat::SessionEnd();    // nor its friendly-fire option
    CoopDiag::SessionEnd();      // nor its diagnostics' events
    CoopFlowNet::RegisterKinds();
    JoinRunNet::RegisterKinds();
    CoopCombat::RegisterKinds();
    CoopManifestNet::Reset();        // nor of its manifests
    CoopDifficultyGame::SessionReset();   // nor of its difficulty (the host's last lobby choices)
    StationFlightGame::SessionReset();    // nor of its station movement (Teleports)
    StationFlightGame::RegisterKinds();   // the station's motion record (src/station_flight.h)
    StationTurnGame::SessionReset();      // nor of its turning (Off)
    StationTurnGame::RegisterKinds();     // the station's turn (src/station_turn.h)
    CoopManifestNet::RegisterKinds();
    CoopSaveNet::SessionEnd();            // nor of its saved game chosen for a resume
    CoopSaveNet::RegisterKinds();         // the host's "saved" note (src/coop_save_net.h)
    if ( level <= 0 )
        return;
    if ( level >= 256 )
        return;
    g_netShared.role = host ? NetShared::ROLE_HOST : NetShared::ROLE_GUEST;
    g_netShared.level = level;
    CoopDiag::SessionStart(host);
    if ( !host )
    {
        // this computer must have the very mission: a single-player level of that id
        const TMapRegionInfo &mi = yw->_globalMapRegions.MapRegions[level];
        g_netShared.levelMissing = mi.MapDirectory.empty() || mi.Status == TMapRegionInfo::STATUS_NETWORK;
    }
    printf("[SHARED] session: %s, campaign level %d%s\n", host ? "host" : "guest", level,
           g_netShared.levelMissing ? " (NOT on this computer)" : "");
    fflush(stdout);
}

bool yw_NetSharedTakeSelection(NC_STACK_ypaworld *yw, int level)
{
    if ( !g_netShared.Guest() || !CoopPage::AcceptsLevelChange() || level <= 0 || level >= 256 )
        return false;   // a co-op guest takes a mission change only in its lobby (src/coop_page.h)
    UserData *gs = yw->_GameShell;
    gs->netLevelID = level;
    gs->netLevelName = yw->GetLevelName(level);
    for (UserData::TNetPlayerLobbyData &pl : gs->lobbyPlayers)
        pl.DataChecksum = 0;
    yw_NetSharedNewLevel(yw, level);   // the start must name this mission (UAMSG_LOAD check)
    yw->SendCRC(level);                // its data check for exactly this mission
    return true;
}

void yw_NetSharedRecheck(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Guest() || g_netShared.loaded )
        return;
    UserData *gs = yw->_GameShell;
    const int level = gs->netLevelID;
    if ( level > 0 && level < 256 )
    {
        const TMapRegionInfo &mi = yw->_globalMapRegions.MapRegions[level];
        g_netShared.levelMissing = mi.MapDirectory.empty() || mi.Status == TMapRegionInfo::STATUS_NETWORK;
        gs->netLevelName = yw->GetLevelName(level);
    }
    printf("[SHARED] guest: campaign %s: mission %d looked up again%s, its data check sent\n",
           CoopManifestNet::CampaignName(CoopManifestNet::Campaign()), level, g_netShared.levelMissing ? " (NOT on this computer)" : "");
    fflush(stdout);
    yw->SendCRC(level);
    yw->_netDriver->FlushBroadcastBuffer();
}

void yw_NetSharedNewLevel(NC_STACK_ypaworld *yw, int level)
{
    if ( !g_netShared.Active() || g_netShared.loaded || level <= 0 || level >= 256 )
        return;
    g_netShared.level = level;
    if ( g_netShared.Guest() )
    {
        const TMapRegionInfo &mi = yw->_globalMapRegions.MapRegions[level];
        g_netShared.levelMissing = mi.MapDirectory.empty() || mi.Status == TMapRegionInfo::STATUS_NETWORK;
    }
    else
    {
        // the host: guests are told, its own data checksum and the session name follow the mission
        UserData *gs = yw->_GameShell;
        for (UserData::TNetPlayerLobbyData &pl : gs->lobbyPlayers)
            pl.DataChecksum = 0;
        // a new selection revision: guests take it only when newer than the last they took (a late copy of an older
        // selection cannot send a guest back); a newcomer is told the current one when it gets its seat
        g_netShared.selectionRev = g_netShared.selectionRev + 1 ? g_netShared.selectionRev + 1 : 1;
        uint8_t sel[8];
        NetSeats::PutU32LE(sel, (uint32_t)level);
        NetSeats::PutU32LE(sel + 4, g_netShared.selectionRev);
        CoopControl::SendToGuests(yw, CoopControl::CK_SELECTION, sel, sizeof(sel), true);
        printf("[SEATS] host: every guest told mission %d (revision %u)\n", level, g_netShared.selectionRev);
        yw->SendCRC(level);
        yw->_netDriver->FlushBroadcastBuffer();
        yw->_netDriver->SetSessionName(fmt::sprintf("%s|%s|%s", NetShared::LevelField(level, true), gs->netPlayerName,
                                                    yw->_buildDate).c_str());
    }
    printf("[SHARED] session mission: campaign level %d%s\n", level, g_netShared.levelMissing ? " (NOT on this computer)" : "");
    fflush(stdout);
}

// The campaign mission of a shared session, on every machine. Built exactly as a solo start builds it (the same
// loader with the network flag off, unit ids counted from the same start), so every machine has the same stations
// and units under the same ids; then the network game's id rule (owner in the top byte) on every unit of every tree.
// A guest's carried units of its own campaign are left out (the host's mission is played); its record is kept.
bool NC_STACK_ypaworld::yw_NetSharedLoadLevel(yw_arg161 *arg)
{
    const bool host = g_netShared.Host();
    bact_id = 0x10000;
    _particles.Clear();

    // a guest builds the host's carried units (its manifest): the same units under the same ids as on the host
    const auto ownBuddies = _levelInfo.Buddies;
    if ( !host )
        _levelInfo.Buddies = CoopManifestNet::GuestBuddies();
    _isNetGame = false;
    // the host resuming its saved co-op game builds the mission from the save (src/coop_save_net.h); every other start
    // from the level's data, as before
    const bool fromSave = host && CoopSaveNet::HostLoadsSave();
    const size_t ok = fromSave ? (CoopSaveNet::HostLoad(this, arg) ? 1 : 0) : ypaworld_func161(arg);
    _isNetGame = true;
    if ( !host )
        _levelInfo.Buddies = ownBuddies;

    if ( !ok || !_userRobo )
    {
        log_netlog("Unable to init the shared station's mission %d\n", arg->lvlID);
        printf("[SHARED] mission %d could not be built\n", arg->lvlID);
        fflush(stdout);
        if ( ok )
            DeleteLevel();
        return false;
    }

    _lvlPrimevalTypeMap = _lvlTypeMap;
    _lvlPrimevalOwnMap = _lvlOwnMap;

    // ids: the owner in the top byte, as every network game has them (two owners' units never share an id)
    int robos = 0, units = 0;
    uint32_t idsum = 0;
    for ( NC_STACK_ypabact *robo : _unitsList )
    {
        if ( robo->_bact_type != BACT_TYPES_ROBO )
            continue;
        robos++;
        const uint32_t tag = (uint32_t)robo->_owner << 24;
        robo->_gid = (robo->_gid & 0xFFFFFF) | tag;
        idsum = idsum * 31 + robo->_gid;
        for ( NC_STACK_ypabact *comm : robo->_kidList )
        {
            comm->_gid = (comm->_gid & 0xFFFFFF) | tag;
            idsum = idsum * 31 + comm->_gid;
            units++;
            for ( NC_STACK_ypabact *u : comm->_kidList )
            {
                u->_gid = (u->_gid & 0xFFFFFF) | tag;
                idsum = idsum * 31 + u->_gid;
                units++;
            }
        }
    }

    if ( fromSave )
        CoopSaveNet::HostAfterLoad(this);   // the unit numbering after the 1998 loader (src/coop_save_net.h)

    g_netShared.owner = _userRobo->_owner;
    _GameShell->netPlayerOwner = g_netShared.owner;
    _GameShell->msgcount = 0;

    for (UserData::TNetPlayerLobbyData &pl : _GameShell->lobbyPlayers)
    {
        pl.Msg.clear();
        pl.IsTrouble = false;
        pl.UpdateCountDown = 0;
    }
    for (UserData::TNetPlayerData &pl : _GameShell->netPlayers)
    {
        pl.DestroyFlags = 0;
        pl.Ready = false;
        pl.LastMessageTime = _timeStamp + 1000;
        pl.TimeStamp = 0;
        pl.Status = 0;
        pl.ProblemCountDown = 0;
        pl.Name.clear();
    }
    for ( NC_STACK_ypabact *bct : _unitsList )
        if ( bct->_owner < _GameShell->netPlayers.size() )
            _GameShell->netPlayers[ bct->_owner ].Status = 1;
    _GameShell->netPlayers[g_netShared.owner].Name = _netDriver->HostName();   // the map names the station's host
    _GameShell->netPlayers[g_netShared.owner].Ready = true;

    // the seats: the registry's (src/net_seats.h; the host's own table, a guest's copy of the host's roster), bound to
    // connections; every seat starts the mission with a fresh record (its ready, message order and summaries)
    if ( host && fromSave )
        CoopPage::HostResumeBuilt(this);   // the connections outside the resume's ready group: excluded now (src/coop_page.h)
    if ( host )
        CoopControl::PhaseChanged(this, NetShared::PHASE_LOADING);
    g_netShared.SyncSeats();
    for (int st = 1; st <= NetShared::kSeats; st++)
    {
        NetShared::Seat &r = g_netShared.seats[st];
        if ( r.conn || !r.name.empty() )
        {
            const NetShared::Seat keep = r;
            r = NetShared::Seat();
            r.conn = keep.conn;
            r.generation = keep.generation;
            r.name = keep.name;
            r.gone = keep.gone;
            r.status = keep.status;
        }
    }
    if ( !g_netShared.mySeat )
        printf("[SHARED] this computer has no seat from the host yet (no seat message came): its messages carry none\n");
    for ( const NetShared::Session::EarlyReady &early : g_netShared.earlyReady )
        if ( const uint8_t es = g_netShared.SeatOfConn(early.conn) )
        {
            const NetSeats::Binding eb = g_netShared.table.BindingOf(NetSeats::SeatOfWire(es));
            const bool started = !host || std::find(g_netShared.startSet.begin(), g_netShared.startSet.end(), eb) != g_netShared.startSet.end();
            const bool same = _userRobo && early.station == _userRobo->_gid && early.start == g_netShared.startId;
            if ( same && started )
                g_netShared.seats[es].ready = true;
            printf("[SHARED] %s's ready from before the load %s (seat %d)\n", g_netShared.seats[es].name.c_str(),
                   same && started ? "counts" : "does not count (another station id, or not one GO started)", (int)es);
        }
    g_netShared.earlyReady.clear();
    g_netShared.beginSeen = false;
    g_netShared.beginStation = 0;
    g_netShared.startSerial = 0;   // a new start: BEGIN not sent / not taken yet
    g_netShared.beginSentWall = g_netShared.beginLastWall = 0;
    for ( NetSeats::Slot &sl : g_netShared.table.slots )
        sl.begunSerial = 0;
    if ( host )
    {
        std::string set;
        for ( const NetSeats::Binding &b : g_netShared.startSet )
            set += fmt::sprintf(" seat %d", NetSeats::WireSeat(g_netShared.table.SeatOfBinding(b)) - 1);
        printf("[SHARED] host: the start waits for the loaded receipts of%s\n", set.empty() ? " nobody" : set.c_str());
    }
    for (int st = 1; st <= NetShared::kSeats; st++)
    {
        g_netShared.seats[st].lastHeard = _timeStamp + 1000;
        g_netShared.seats[st].lastHeardWall = SDL_GetTicks();
    }
    g_netShared.loaded = true;
    g_netShared.loadedWall = SDL_GetTicks();
    if ( g_netShared.mySeat )
        g_netShared.seats[g_netShared.mySeat].ready = true;
    g_netShared.endSent = false;

#ifdef UA_TEST_HOOKS
    // Test aid UA_MP_BOT=1 on the host: the computer commander plays the shared station (squads to watch on the guest)
    if ( host && getenv("UA_MP_BOT") && atoi(getenv("UA_MP_BOT")) )
    {
        NC_STACK_yparobo *robo = static_cast<NC_STACK_yparobo *>(_userRobo);
        robo->NC_STACK_ypabact::setBACT_inputting(false);
        robo->_roboState &= ~NC_STACK_yparobo::ROBOSTATE_PLAYERROBO;
        robo->setROBO_epConquer(60);
        robo->setROBO_epDefense(30);
        robo->setROBO_epRadar(10);
        robo->setROBO_epPower(30);
        robo->setROBO_epSafety(10);
        robo->setROBO_epChangeplace(0);
        robo->setROBO_epRobo(60);
        robo->setROBO_epReconnoitre(20);
        printf("[NET-TEST] the shared station (owner %d) is played by the computer commander\n", g_netShared.owner);
    }
#endif

    _isNetGameStarted = false;
    _netStartTimer = System::IniConf::NetWaitStart.Get<int>();
#ifdef UA_TEST_HOOKS
    // UA_TEST_WAITSTART=<ms>: the start deadline (net.waitstart) for this run
    if ( const char *ws = getenv("UA_TEST_WAITSTART") )
        if ( atoi(ws) > 0 )
            _netStartTimer = atoi(ws);
#endif
    // the start deadline of a shared start runs on the wall clock from now (src/coop_flow.h WallWait), in the very
    // milliseconds net.waitstart gives (the countdown below takes no input periods off it)
    g_netShared.loadWaitMs = (uint32_t)std::max(0, _netStartTimer);
    _GameShell->kickTime = System::IniConf::NetKickoff.Get<int>();

#ifdef UA_TEST_HOOKS
    // Test aid UA_TEST_SHARED_DIE_AT_LOAD=1 on the host: the process ends right after building the mission, before
    // its "ready" (the guest is loading or waiting for it)
    if ( host && getenv("UA_TEST_SHARED_DIE_AT_LOAD") )
    {
        printf("[NET-TEST] host process ends while the guest loads\n");
        fflush(stdout);
        std::_Exit(3);
    }
#endif
#ifdef UA_TEST_HOOKS
    yw_netTestGuestWorld(this, "while the host waits for ready");
#endif
    // "ready to play": the shared station's id (every machine must have built the same one)
    uamessage_syncgame syncMsg;
    syncMsg.owner = g_netShared.owner;
    syncMsg.msgID = UAMSG_SYNCGM;
    syncMsg.hostID = _userRobo->_gid;
    syncMsg.gunCount = 0;
    syncMsg.msgCnt = g_netShared.startId;   // the start it is for (the header count field, unused by this message)
    bool sendReady = true;
#ifdef UA_TEST_HOOKS
    // UA_TEST_SHARED_NO_READY=1 on a guest: it builds the mission but never reports loaded (the host's load barrier
    // must detach it at the deadline and start the others)
    if ( !host && getenv("UA_TEST_SHARED_NO_READY") )
    {
        sendReady = false;
        printf("[NET-TEST] guest: the loaded receipt is not sent\n");
    }
#endif
    if ( sendReady )
        NetBroadcastMessage(&syncMsg, sizeof(syncMsg), true);   // a guest's goes to the host alone (src/yw.cpp)
    _netDriver->FlushBroadcastBuffer();

    _userRobo->setBACT_viewer(true);

    printf("[SHARED] mission %d built as %s (seat %d): %d stations, %d units, shared station owner %d id 0x%08x, ids %08x\n",
           arg->lvlID, host ? "host" : "guest", (int)g_netShared.mySeat, robos, units, (int)g_netShared.owner, _userRobo->_gid, idsum);
    fflush(stdout);

    yw_netMissionCountersReset(this);
    if ( fromSave )
        CoopSaveNet::HostAfterCounters(this);   // the saved game's faction totals back (src/coop_save_net.h)
    g_sharedStationNext = g_sharedBwNext = 0;
    g_sharedSeatMismatch = g_sharedGuestRefused = g_sharedSwallowed = 0;
    g_sharedVhclMsgs = g_sharedVhclUnits = 0;
    return true;
}

// ---- shared station: squads and test aids

// The squads of a station as an order-free fingerprint: count and a hash of (id, command id) pairs
static void yw_netSquadPrint(NC_STACK_ypabact *robo, const char *what)
{
    std::vector<std::pair<uint32_t, uint32_t>> v;
    for ( NC_STACK_ypabact *k : robo->_kidList )
        if ( k->_bact_type != BACT_TYPES_GUN )
            v.push_back(std::make_pair(k->_gid, k->_commandID));
    std::sort(v.begin(), v.end());
    uint32_t h = 2166136261u;
    for ( const auto &p : v )
    {
        h = (h ^ p.first) * 16777619u;
        h = (h ^ p.second) * 16777619u;
    }
    printf("[SHARED-SQUADS] %s station 0x%08x (owner %d): %d squads, ids and command ids %08x\n", what, robo->_gid,
           (int)robo->_owner, (int)v.size(), h);
}

#ifdef UA_TEST_HOOKS

static std::vector<int> yw_netTestTimes(const char *env)
{
    std::vector<int> v;
    if ( const char *t = getenv(env) )
        for (const char *c = t; *c; )
        {
            v.push_back(atoi(c));
            while ( *c && *c != ',' && *c != ':' ) c++;
            if ( *c ) c++;
        }
    return v;
}

// Host, UA_TEST_SHARED_BUILD: the moment the test building stands, a hit on it (the guest must not drop it)
static void yw_netTestBuiltHit(NC_STACK_ypaworld *yw, const Common::Point &cellId)
{
    if ( cellId.x != g_testCellX || cellId.y != g_testCellY || !yw->_userRobo )
        return;
    yw_arg129 a;
    a.pos = World::SectorIDToCenterPos3(cellId);
    a.field_10 = 120000;
    a.unit = yw->_userRobo;
    yw->_userRobo->ChangeSectorEnergy(&a);   // applied here and sent as a sector hit
    printf("[NET-TEST] host: the test building at %d,%d stands and is hit at once\n", cellId.x, cellId.y);
    yw_netTestCellLine(yw, cellId.x, cellId.y, "hit");
}

static void yw_netTestRaw(NC_STACK_ypaworld *yw, uamessage_base *m, size_t sz)
{
    NetShared::PutSeat(m, g_netShared.mySeat);
    yw->_netDriver->BroadcastLowLevel(m, sz, true);   // past this game's own filter, as a modified game would send it
}

// Guest, UA_TEST_SHARED_GUESTWORLD: world messages a well-behaved guest never sends (each must be refused)
static void yw_netTestGuestWorld(NC_STACK_ypaworld *yw, const char *when)
{
    if ( !g_netShared.Guest() || !getenv("UA_TEST_SHARED_GUESTWORLD") || !yw->_userRobo )
        return;
    NC_STACK_ypabact *st = yw->_userRobo;
    uamessage_sectorEnergy se;
    se.msgID = UAMSG_SECTORENERGY;
    se.owner = g_netShared.owner;
    se.pos = st->_position;
    se.energy = 5000000;
    se.sectOwner = 0;
    yw_netTestRaw(yw, &se, sizeof(se));
    uamessage_vhclEnergy ve;
    ve.msgID = UAMSG_VHCLENERGY;
    ve.owner = g_netShared.owner;
    ve.id = st->_gid;
    ve.energy = -50000000;
    yw_netTestRaw(yw, &ve, sizeof(ve));
    uamessage_destroyVhcl dv;
    dv.msgID = UAMSG_DESTROYVHCL;
    dv.owner = g_netShared.owner;
    dv.id = st->_kidList.empty() ? st->_gid : st->_kidList.front()->_gid;
    yw_netTestRaw(yw, &dv, sizeof(dv));
    uamessage_startBuild sb;
    sb.msgID = UAMSG_STARTBUILD;
    sb.owner = g_netShared.owner;
    sb.sec_x = (int16_t)st->_cellId.x;
    sb.sec_y = (int16_t)st->_cellId.y;
    yw_netTestRaw(yw, &sb, sizeof(sb));
    yw->_netDriver->FlushBroadcastBuffer();
    printf("[NET-TEST] guest sent 4 world messages past its filter (%s)\n", when);
    fflush(stdout);
}

static void yw_netSharedTestFrame(NC_STACK_ypaworld *yw)
{
    const int sec = yw->_timeStamp / 1000;
    // UA_TEST_HOST_DEAF=<s> on a guest: from that mission second on nothing from the host reaches this computer (the
    // host plays on; this side gives the connection up when the host's pings stop coming)
    if ( g_netShared.Guest() && getenv("UA_TEST_HOST_DEAF") && sec >= atoi(getenv("UA_TEST_HOST_DEAF")) )
    {
        static bool deaf = false;
        if ( !deaf )
        {
            deaf = true;
            printf("[SHARED] test: guest: from %d s on nothing from the host is taken here\n", sec);
            fflush(stdout);
            yw->_netDriver->TestHostDeaf();
        }
    }
    // UA_TEST_DEAF_TO=<name>:<s> on a host: from that mission second on nothing from that player reaches this computer
    // (this host stops hearing it, lets it go when its pings go unanswered, and plays on)
    if ( g_netShared.Host() && getenv("UA_TEST_DEAF_TO") )
    {
        static bool deafTo = false;
        const std::string v = getenv("UA_TEST_DEAF_TO");
        const size_t c = v.find(':');
        if ( !deafTo && c != std::string::npos && sec >= atoi(v.c_str() + c + 1) )
            for ( int s = 1; s < NetSeats::kSeats; s++ )
                if ( g_netShared.table.slots[s].conn && StriCmp(g_netShared.table.slots[s].name, v.substr(0, c)) == 0 )
                {
                    deafTo = true;
                    printf("[SHARED] test: host: from %d s on nothing from %s (seat %d) is taken here\n", sec, v.substr(0, c).c_str(), s);
                    fflush(stdout);
                    yw->_netDriver->TestDeafTo(g_netShared.table.slots[s].conn);
                    break;
                }
    }
    static int lastLevelTime = -1;
    static std::vector<int> build, kill, pong, resync;
    static bool worldSent = false;
    if ( lastLevelTime < 0 || sec < lastLevelTime )
    {
        build = yw_netTestTimes("UA_TEST_SHARED_BUILD");
        kill = yw_netTestTimes("UA_TEST_SHARED_KILL");     // <s>:<owner>:<n-th station of that owner>
        pong = yw_netTestTimes("UA_TEST_SHARED_PONG");
        resync = yw_netTestTimes("UA_TEST_SHARED_RESYNC");
        worldSent = false;
        g_testBadRoot = false;
    }
    lastLevelTime = sec;

    if ( g_netShared.Host() && !build.empty() && sec >= build[0] && yw->_userRobo )
    {
        build.clear();
        // a free sector of the shared station next to it: a power station is started there (as the station builds)
        int proto = -1;
        for (size_t i = 0; i < yw->_buildProtos.size() && proto < 0; i++)
            if ( yw->_buildProtos[i].ModelID == 1 )
                proto = (int)i;
        const Common::Point at = yw->_userRobo->_cellId;
        for (int d = 1; d <= 3 && g_testCellX < 0 && proto >= 0; d++)
            for (int dy = -d; dy <= d && g_testCellX < 0; dy++)
                for (int dx = -d; dx <= d && g_testCellX < 0; dx++)
                {
                    const int x = at.x + dx, y = at.y + dy;
                    if ( x < 1 || y < 1 || x >= yw->_mapSize.x - 1 || y >= yw->_mapSize.y - 1 )
                        continue;
                    cellArea &c = yw->_cells(x, y);
                    if ( c.owner != g_netShared.owner || c.PurposeType != cellArea::PT_NONE || !c.unitsList.empty() )
                        continue;
                    ypaworld_arg148 a;
                    a.owner = g_netShared.owner;
                    a.blg_ID = proto;
                    a.CellId = Common::Point(x, y);
                    a.field_C = 0;
                    a.field_18 = 0;
                    if ( !yw->ypaworld_func148(&a) )
                        continue;
                    g_testCellX = x;
                    g_testCellY = y;
                    uamessage_startBuild sb;
                    sb.msgID = UAMSG_STARTBUILD;
                    sb.owner = g_netShared.owner;
                    sb.bproto = proto;
                    sb.sec_x = (int16_t)x;
                    sb.sec_y = (int16_t)y;
                    yw->NetBroadcastMessage(&sb, sizeof(sb), true);
                    printf("[NET-TEST] host: building %d started at %d,%d\n", proto, x, y);
                }
        if ( g_testCellX < 0 )
            printf("[NET-TEST] host: no sector for the test building\n");
    }
    if ( g_netShared.Host() && kill.size() >= 3 && sec >= kill[0] )
    {
        const int owner = kill[1], nth = kill[2];
        kill.clear();
        int n = 0;
        for ( NC_STACK_ypabact *robo : yw->_unitsList )
            if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_owner == owner && robo->_status != BACT_STATUS_DEAD && ++n == nth )
            {
                printf("[NET-TEST] host: station %d of owner %d (0x%08x) destroyed\n", nth, owner, robo->_gid);
                bact_arg84 e;
                e.energy = -100000000;
                e.unit = NULL;
                robo->ModifyEnergy(&e);
                break;
            }
    }
    if ( g_netShared.Guest() && !pong.empty() && sec >= pong[0] )
    {
        pong.erase(pong.begin());
        for (int i = 0; i < 3; i++)
        {
            uamessage_ping p;
            p.msgID = UAMSG_PONG;
            p.owner = g_netShared.owner;
            p.timestamp = yw->_timeStamp > 60000 ? yw->_timeStamp - 60000 + i : 1 + i;   // a minute old: 60 s latency
            yw->NetSendMessage(&p, sizeof(p), yw->_netDriver->HostName(), true);
        }
        printf("[NET-TEST] guest sent 3 forged ping answers\n");
    }
    if ( g_netShared.Guest() && !resync.empty() && sec >= resync[0] )
    {
        resync.erase(resync.begin());
        const std::string host = yw->_netDriver->HostName();
        if ( g_updateAsked.Allow(host, SDL_GetTicks(), kUpdateGapMs) )
        {
            uamessage_requpdate r;
            r.msgID = UAMSG_REQUPDATE;
            r.owner = g_netShared.owner;
            yw->NetSendMessage(&r, sizeof(r), host, true);
            printf("[NET-TEST] guest asks the host for a full update\n");
            if ( yw->_userRobo )
                yw_netSquadPrint(yw->_userRobo, "before the update, guest");
        }
    }
    static std::vector<int> badcell, tech, stoudson;
    {
        static bool readExtra = false;
        static int extraLevelTime = -1;
        if ( !readExtra || sec < extraLevelTime )
        {
            readExtra = true;
            badcell = yw_netTestTimes("UA_TEST_SHARED_BADCELL");
            tech = yw_netTestTimes("UA_TEST_SHARED_TECH");
            stoudson = yw_netTestTimes("UA_TEST_SHARED_STOUDSON");
        }
        extraLevelTime = sec;
    }
    if ( g_netShared.Host() && !badcell.empty() && sec >= badcell[0] )
    {
        badcell.clear();
        // a 1x1 sector of the playing field with a health in a slot it does not have (the guest must refuse it)
        for (size_t i = 0; i < yw->_cells.size(); i++)
        {
            cellArea &c = yw->_cells(i);
            if ( !c.IsGamePlaySector() || c.SectorType != 1 )
                continue;
            uamessage_sharedCells m;
            m.msgID = UAMSG_SHAREDCELLS;
            m.owner = g_netShared.owner;
            m.level = g_netShared.level;
            m.count = 1;
            m.cells[0].index = (uint16_t)i;
            m.cells[0].owner = c.owner;
            m.cells[0].health[0] = (uint8_t)std::max<int>(0, std::min<int>(255, c.buildings_health.At(0, 0)));
            m.cells[0].health[4] = 100;
            yw->NetBroadcastMessage(&m, sizeof(m), true);
            printf("[NET-TEST] host: sector %d,%d (1x1) sent with a health in slot 4\n", (int)(i % yw->_mapSize.x),
                   (int)(i / yw->_mapSize.x));
            break;
        }
    }
    if ( g_netShared.Host() && !tech.empty() && sec >= tech[0] )
    {
        tech.clear();
        // a tech sector taken without a sector hit message (as by a super item's blast): its owner set to the shared
        // station's and the sector hit directly here
        bool done = false;
        for (int y = 0; y < yw->_mapSize.y && !done; y++)
            for (int x = 0; x < yw->_mapSize.x && !done; x++)
            {
                cellArea &c = yw->_cells(x, y);
                if ( c.PurposeType != cellArea::PT_TECHUPGRADE )
                    continue;
                done = true;
                printf("[NET-TEST] host: tech sector %d,%d (owner %d) taken by a direct hit\n", x, y, (int)c.owner);
                yw_netTestProtoLine(yw, "host before");
                yw->CellSetOwner(&c, g_netShared.owner);
                yw_arg129 a;
                a.pos = World::SectorIDToCenterPos3(Common::Point(x, y));
                a.field_10 = 1;
                a.OwnerID = World::OWNER_RECALC;
                a.unit = NULL;
                yw->ypaworld_func129(&a);
            }
        if ( !done )
            printf("[NET-TEST] host: no tech sector left in this mission\n");
    }
    if ( g_netShared.Host() && !stoudson.empty() && sec >= stoudson[0] && !yw->_levelInfo.SuperItems.empty() )
    {
        stoudson.clear();
        // the first super item armed for the shared station with a short countdown (its blast hits sectors and units
        // on the host only; the guest shows it and takes the result from the host)
        TMapSuperItem &it = yw->_levelInfo.SuperItems[0];
        if ( it.PCell )
        {
            yw->CellSetOwner(it.PCell, g_netShared.owner);
            yw->sub_4D12D8(0, 0);
            it.CountDown = 6000;
            JoinRunNet::HostSuperChanged(yw, 0);   // (the countdown set here, as the guests take it)
            printf("[NET-TEST] host: super item 0 at %d,%d armed for owner %d, 6 s\n", it.CellId.x, it.CellId.y, (int)g_netShared.owner);
        }
    }
    if ( g_netShared.Guest() && !worldSent && sec >= 20 )
    {
        worldSent = true;
        yw_netTestGuestWorld(yw, "in the mission");
    }
    if ( sec % 30 == 0 && getenv("UA_TEST_SHARED_KILL") )
    {
        static int lastList = -1;
        if ( lastList != sec )
        {
            lastList = sec;
            std::string l;
            for ( NC_STACK_ypabact *robo : yw->_unitsList )
                if ( robo->_bact_type == BACT_TYPES_ROBO )
                    l += fmt::sprintf(" 0x%08x:%d:%s:%d", robo->_gid, (int)robo->_owner,
                                      robo->_status == BACT_STATUS_DEAD ? "dead" : "alive", yw_netGetUnitsCount(robo));
            printf("[SHARED-STATIONS] %s t=%d:%s\n", g_netShared.Host() ? "host" : "guest", sec, l.c_str());
        }
    }
    if ( g_testCellX >= 0 && sec % 15 == 0 )
    {
        static int lastLine = -1;
        if ( lastLine != sec )
        {
            lastLine = sec;
            yw_netTestCellLine(yw, g_testCellX, g_testCellY, "now");
        }
    }
}
#endif

// what the factions may build, as a fingerprint (a tech upgrade changes it)
static void yw_netTestProtoLine(NC_STACK_ypaworld *yw, const char *who)
{
#ifdef UA_TEST_HOOKS
    uint32_t h = 2166136261u;
    for ( const auto &v : yw->_vhclProtos )
        h = (h ^ v.disable_enable_bitmask) * 16777619u;
    for ( const auto &b : yw->_buildProtos )
        h = (h ^ b.EnableMask) * 16777619u;
    printf("[SHARED-TECH] %s t=%d: build rights %08x\n", who, yw->_timeStamp / 1000, h);
#else
    (void)yw; (void)who;
#endif
}

static void yw_netTestCellLine(NC_STACK_ypaworld *yw, int x, int y, const char *when)
{
#ifdef UA_TEST_HOOKS
    if ( x != g_testCellX || y != g_testCellY || x < 0 )
        return;
    cellArea &c = yw->_cells(x, y);
    std::string h;
    for (int yy = 0; yy < 3; yy++)
        for (int xx = 0; xx < 3; xx++)
            h += fmt::sprintf("%s%d", h.empty() ? "" : ",", (int)c.buildings_health.At(xx, yy));
    printf("[SHARED-CELL] %s t=%d %s: sector %d,%d owner %d purpose %d health %s\n", g_netShared.Host() ? "host" : "guest",
           yw->_timeStamp / 1000, when, x, y, (int)c.owner, (int)c.PurposeType, h.c_str());
    fflush(stdout);
#else
    (void)yw; (void)x; (void)y; (void)when;
#endif
}

// ---- shared station: buildings and sector state from the host

bool yw_NetSharedDataConfirmed(NC_STACK_ypaworld *yw, std::string *waitingFor, const std::set<uint64_t> *only)
{
    // every guest seat (by its connection; a seat still joining counts: it is not checked yet); with `only`, just the
    // seats on those connections (the start's checked set: a newcomer outside it is refused at the start, not waited for)
    UserData *gs = yw->_GameShell;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &g = g_netShared.table.slots[s];
        if ( g.state == NetSeats::FREE || g.state == NetSeats::LEAVING )
            continue;
        if ( only && !only->count(g.conn) )
            continue;
        if ( CoopManifestNet::SeatSitsOut(s) )
            continue;   // it cannot play the host's campaign: out of the start (told why), never waited for
        auto it = g_netShared.dataByConnection.find(g.conn);
        if ( g.conn == 0 || gs->netCRC == 0 || it == g_netShared.dataByConnection.end() || it->second.level != gs->netLevelID ||
             it->second.checksum != gs->netCRC || g.state == NetSeats::JOINING || !g.seatAcked || !yw->_netDriver->Connected(g.conn) )
        {
            if ( waitingFor )
                *waitingFor = g.name;
            return false;
        }
    }
    return true;
}

void yw_NetSharedUpgrade(NC_STACK_ypaworld *yw, int x, int y, int upgrade)
{
    if ( !g_netShared.Host() || !yw->_isNetGame )
        return;
    uamessage_shared m;
    m.msgID = UAMSG_SHARED;
    m.owner = g_netShared.owner;
    m.kind = uamessage_shared::KIND_UPGRADE;
    m.level = g_netShared.level;
    m.value[0] = x;
    m.value[1] = y;
    m.value[2] = upgrade;
    m.value[3] = g_netShared.owner;
    const int to = CoopControl::MessageToGuests(yw, &m, sizeof(m), true);   // each guest seat, by connection
    JoinRunNet::NoteUpgrade(x, y, upgrade, g_netShared.owner);   // the mission's journal (a late joiner replays it)
    printf("[SHARED] tech upgrade %d at %d,%d taken: sent to %d guest(s)\n", upgrade, x, y, to);
    yw_netTestProtoLine(yw, "host");
}

void yw_NetSharedBuilt(NC_STACK_ypaworld *yw, const Common::Point &cellId, int owner, uint8_t buildID)
{
    if ( !g_netShared.Host() || !yw->_isNetGame )
        return;
    uamessage_shared m;
    m.msgID = UAMSG_SHARED;
    m.owner = g_netShared.owner;
    m.kind = uamessage_shared::KIND_BUILT;
    m.level = g_netShared.level;
    m.value[0] = cellId.x;
    m.value[1] = cellId.y;
    m.value[2] = buildID;
    m.value[3] = owner;
    const uint16_t seq = SharedPlay::NextBuildSeq(cellId.x, cellId.y);
    m.result = (uint8_t)seq;
    m.shp = (uint8_t)(seq >> 8);
    yw->NetBroadcastMessage(&m, sizeof(m), true);
    JoinRunNet::NoteBuilt(cellId.x, cellId.y, buildID, owner, seq);   // the mission's journal (a late joiner replays it)
#ifdef UA_TEST_HOOKS
    yw_netTestBuiltHit(yw, cellId);
#endif
}

void yw_NetSharedBuildStart(NC_STACK_ypaworld *yw, const Common::Point &cellId, int owner, uint8_t buildID)
{
    if ( !g_netShared.Host() || !yw->_isNetGame )
        return;
    uamessage_shared m;
    m.msgID = UAMSG_SHARED;
    m.owner = g_netShared.owner;
    m.kind = uamessage_shared::KIND_START;
    m.level = g_netShared.level;
    m.value[0] = cellId.x;
    m.value[1] = cellId.y;
    m.value[2] = buildID;
    m.value[3] = owner;
    const uint16_t seq = SharedPlay::NextBuildSeq(cellId.x, cellId.y);
    m.result = (uint8_t)seq;
    m.shp = (uint8_t)(seq >> 8);
    yw->NetBroadcastMessage(&m, sizeof(m), true);
    JoinRunNet::NoteStarted(cellId.x, cellId.y, buildID, owner, seq);   // its build number (a late joiner's construction)
    printf("[SHARED] building %d started at %d,%d (build number %u)\n", (int)buildID, cellId.x, cellId.y, (unsigned)seq);
}

static void yw_netCellBytes(cellArea &c, uint8_t out[10])
{
    out[0] = c.owner;
    int k = 1;
    for (int yy = 0; yy < 3; yy++)
        for (int xx = 0; xx < 3; xx++)
            out[k++] = (uint8_t)std::max<int>(0, std::min<int>(255, c.buildings_health.At(xx, yy)));
}

// Guest: one sector as the host has it (owner; each building's health, through the model steps a hit would take)
static void yw_netSharedApplyCell(NC_STACK_ypaworld *yw, const uamessage_sharedCells::Cell &c)
{
    const int x = c.index % yw->_mapSize.x, y = c.index / yw->_mapSize.x;
    cellArea &cell = yw->_cells((size_t)c.index);
    // a health only where the sector has a building slot: one slot (0) in a 1x1 sector, nine in a 3x3, none outside
    // the playing field; anything else is refused whole
    {
        bool fits = true;
        for (int k = 0; k < 9 && fits; k++)
        {
            const bool slot = cell.IsGamePlaySector() && (cell.SectorType != 1 || k == 0);
            if ( !slot && c.health[k] != (uint8_t)std::max<int>(0, std::min<int>(255, cell.buildings_health.At(k % 3, k / 3))) )
                fits = false;
        }
        if ( !fits )
        {
            static uint32_t refused = 0;
            if ( ++refused <= 10 )
                printf("[SHARED] sector %d,%d from the host refused: a building health outside its layout (%s)\n", x, y,
                       cell.IsGamePlaySector() ? (cell.SectorType == 1 ? "1x1" : "3x3") : "outside the playing field");
            return;
        }
    }
    bool changed = false;
    int k = 0;
    for (int yy = 0; yy < 3; yy++)
        for (int xx = 0; xx < 3; xx++, k++)
        {
            const int was = cell.buildings_health.At(xx, yy), now = c.health[k];
            if ( was == now )
                continue;
            int a = yw->_buildHealthModelId[std::max(0, std::min(255, was))], b = yw->_buildHealthModelId[now];
            while ( a > b ) { sub_44FD6C(yw, cell, xx, yy); a--; }
            while ( a < b ) { sub_44FD6C(yw, cell, xx, yy); a++; }
            cell.buildings_health.At(xx, yy) = now;
            changed = true;
        }
    if ( changed )
        yw->CellCheckHealth(&cell, World::OWNER_NOCHANGE, NULL);   // a power station's output follows its health
    if ( cell.owner != c.owner && cell.IsGamePlaySector() )
    {
        yw->CellSetOwner(&cell, c.owner);
        changed = true;
    }
    if ( changed )
    {
        static uint32_t fixes = 0;
        if ( ++fixes <= 10 || (fixes % 100) == 0 )
            printf("[SHARED] sector %d,%d set as the host has it (owner %d; %u sectors so far)\n", x, y, (int)c.owner, fixes);
    }
}

// Host: every 250 ms the sectors that changed since they were last sent, and once a second some more in turn (a guest
// that drifted anywhere comes back within one sweep of the map)
static void yw_netSharedSendCells(NC_STACK_ypaworld *yw)
{
    static std::vector<uint8_t> sent;
    static size_t sweep = 0;
    static uint32_t next = 0, nextSweep = 0;
    static int lastLevel = -1;
    static uint32_t lastTime = 0;
    const size_t n = yw->_cells.size();
    const bool fresh = lastLevel != g_netShared.level || sent.size() != n * 10 || yw->_timeStamp < lastTime;
    lastTime = yw->_timeStamp;
    if ( fresh )   // a new mission (its game time starts again)
    {
        lastLevel = g_netShared.level;
        sent.assign(n * 10, 0);
        for (size_t i = 0; i < n; i++)
            yw_netCellBytes(yw->_cells[i], &sent[i * 10]);   // both machines built the same mission
        sweep = 0;
        next = yw->_timeStamp + 250;
        nextSweep = yw->_timeStamp + 1000;
        return;
    }
    if ( yw->_timeStamp < next )
        return;
    next = yw->_timeStamp + 250;

    uamessage_sharedCells m;
    m.msgID = UAMSG_SHAREDCELLS;
    m.owner = g_netShared.owner;
    m.level = g_netShared.level;
    auto add = [&](size_t i, const uint8_t *b) {
        uamessage_sharedCells::Cell &c = m.cells[m.count++];
        c.index = (uint16_t)i;
        c.owner = b[0];
        memcpy(c.health, b + 1, 9);
        memcpy(&sent[i * 10], b, 10);
    };
    uint8_t b[10];
    for (size_t i = 0; i < n && m.count < uamessage_sharedCells::kCells; i++)
    {
        yw_netCellBytes(yw->_cells[i], b);
        if ( memcmp(b, &sent[i * 10], 10) != 0 )
            add(i, b);
    }
    if ( yw->_timeStamp >= nextSweep )
    {
        nextSweep = yw->_timeStamp + 1000;
        for (int k = 0; k < 16 && m.count < uamessage_sharedCells::kCells && n > 0; k++)
        {
            sweep = (sweep + 1) % n;
            if ( !yw->_cells[sweep].IsGamePlaySector() )
                continue;
            yw_netCellBytes(yw->_cells[sweep], b);
            add(sweep, b);
        }
    }
    if ( m.count )
        yw->NetBroadcastMessage(&m, sizeof(m), true);
}

// Every frame of a running shared mission
static void yw_netSharedFrame(NC_STACK_ypaworld *yw)
{
    const uint32_t now = yw->_timeStamp;

    if ( g_netShared.Host() )
        yw_netSharedSendCells(yw);
#ifdef UA_TEST_HOOKS
    yw_netSharedTestFrame(yw);
#endif

    if ( g_netShared.Host() && now >= g_sharedStationNext )
    {
        g_sharedStationNext = now + 1000;
        NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
        if ( r )
        {
            uamessage_shared m;
            m.msgID = UAMSG_SHARED;
            m.owner = g_netShared.owner;
            m.kind = uamessage_shared::KIND_STATION;
            m.level = g_netShared.level;
            m.fillMode = (uint8_t)r->getROBO_fillMode();
            m.value[0] = r->_energy;
            m.value[1] = r->_energy_max;
            m.value[2] = r->getROBO_battVehicle();
            m.value[3] = r->getROBO_battBeam();
            yw->NetBroadcastMessage(&m, sizeof(m), false);
        }
    }

    // bandwidth (game time; the sender side counts what this game hands to the network library)
    if ( g_sharedBwNext == 0 )
    {
        g_sharedBwNext = now + 10000;
        g_sharedBwFrom = now;
        g_sharedBwSent0 = yw->_netDriver->BytesHandedOut();
        g_sharedBwCast0 = yw->_netDriver->BytesBroadcast();
        for ( int st = 0; st < NetSeats::kSeats; st++ )
            g_sharedBwSeat0[st] = CoopControl::Sent().bytesTo[st];
        g_sharedBwRecv0 = g_sharedRecv;
    }
    else if ( now >= g_sharedBwNext )
    {
        const uint32_t ms = std::max<uint32_t>(1, now - g_sharedBwFrom);
        const uint64_t sent = yw->_netDriver->BytesHandedOut() - g_sharedBwSent0;
        const uint64_t recv = g_sharedRecv - g_sharedBwRecv0;
        int stations = 0, units = 0;
        for ( NC_STACK_ypabact *robo : yw->_unitsList )
            if ( robo->_bact_type == BACT_TYPES_ROBO )
            {
                stations++;
                units += yw_netGetUnitsCount(robo);
            }
        printf("[SHARED-BW] t=%u s %s: sent %llu B/s, received %llu B/s over %u ms; stations %d, units %d; unit-data messages %u"
               " (%u records); refused from guests %u, orders swallowed %u, seat mismatches %u\n",
               now / 1000, g_netShared.Host() ? "host" : "guest", (unsigned long long)(sent * 1000 / ms),
               (unsigned long long)(recv * 1000 / ms), ms, stations, units, g_sharedVhclMsgs, g_sharedVhclUnits,
               g_sharedGuestRefused, g_sharedSwallowed, g_sharedSeatMismatch);
        if ( g_netShared.Host() )
        {
            // what leaves the host on the wire: a broadcast goes once to each mirror, a targeted send once
            const uint64_t cast = yw->_netDriver->BytesBroadcast() - g_sharedBwCast0;
            const int mirrors = g_netShared.table.Guests();
            std::string per;
            for ( int st = 1; st < NetSeats::kSeats; st++ )
                if ( g_netShared.table.slots[st].Admitted() )
                    per += fmt::sprintf(" seat%d %llu B/s", st, (unsigned long long)((CoopControl::Sent().bytesTo[st] - g_sharedBwSeat0[st]) * 1000 / ms));
            printf("[SEATS-BW] t=%u s host: %d mirror(s); on the wire about %llu B/s (broadcast %llu B/s x %d + targeted%s)\n",
                   now / 1000, mirrors, (unsigned long long)(((cast * (uint64_t)std::max(1, mirrors)) + (sent - cast)) * 1000 / ms),
                   (unsigned long long)(cast * 1000 / ms), mirrors, per.empty() ? " none" : per.c_str());
        }
        fflush(stdout);
        g_sharedBwNext = now + 10000;
        g_sharedBwFrom = now;
        g_sharedBwSent0 = yw->_netDriver->BytesHandedOut();
        g_sharedBwCast0 = yw->_netDriver->BytesBroadcast();
        for ( int st = 0; st < NetSeats::kSeats; st++ )
            g_sharedBwSeat0[st] = CoopControl::Sent().bytesTo[st];
        g_sharedBwRecv0 = g_sharedRecv;
        g_sharedVhclMsgs = g_sharedVhclUnits = 0;
    }

    // a guest whose host is gone (the connection itself closed): the mission cannot go on here. Its line says how, from
    // the cause taken with the closed connection (src/windp.h Ended): the host left; the connection was lost; the host
    // let this computer go, removed it or left it behind (the host plays on)
    if ( g_netShared.Guest() && !yw->_netDriver->IsConnected() && yw_netSharedGuestInMission(yw) )
    {
        SharedPlay::g_guestOutcome.Set(g_netShared.level, SharedPlay::OUTCOME_HOST_LEFT);
        s_sharedGoneKind = yw_netSharedEndKind(yw);
        const std::string line = CoopFlowNet::GoneLine(yw, s_sharedGoneKind, true);
        sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), line);
        printf("[SHARED] mission end: the connection to the host closed (t=%u s%s; end %d, reason %d): %s\n", now / 1000,
               yw->_levelInfo.State == TLevelInfo::STATE_PAUSED ? ", the menu was open here" : "", s_sharedGoneKind,
               (int)yw->_netDriver->EndKick(), line.c_str());
        fflush(stdout);
        yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
        yw_netSharedTestQuit();
    }
}

// Silence per seat: the host removes a guest it has not heard from for net.kickoff (the world stays); a guest whose
// host is silent that long ends its mission
static int yw_netSharedCheckPlayers(NC_STACK_ypaworld *yw)
{
    UserData *usr = yw->_GameShell;
    if ( !yw->_isNetGameStarted )
        return 1;
    for (int st = 1; st <= NetShared::kSeats; st++)
    {
        NetShared::Seat &seat = g_netShared.seats[st];
        if ( st == g_netShared.mySeat || seat.name.empty() || seat.gone )
            continue;
        // a friend still joining builds the mission (and is held to its own limits: src/join_run.h)
        if ( usr->isHost && JoinRunNet::Provisional(NetSeats::SeatOfWire((uint8_t)st)) )
            continue;
        // a guest also counts the host's silence by the wall clock (its menu may hold its own mission time)
        const int gameTm = (int)(yw->_updateMessage.gTime - seat.lastHeard);
        // the host too while the shared pause holds its game clock (src/coop_flow_net.h): liveness goes on held
        const int tm = (usr->isHost && !CoopFlowNet::Held()) ? gameTm : std::max(gameTm, (int)(SDL_GetTicks() - seat.lastHeardWall));
        if ( tm <= 7000 )
            continue;
        if ( tm / 1000 != (tm - (int)yw->_updateMessage.frameTime) / 1000 )
            log_netlog("[SHARED] waiting for %s (seat %d): %d s\n", seat.name.c_str(), st, tm / 1000);
        usr->problemTimer = 4000;
        if ( tm <= usr->kickTime )
            continue;
        if ( usr->isHost )
        {
            // that seat only, by its connection; the others and the mission go on
            uamessage_kick msgKk;
            msgKk.owner = g_netShared.owner;
            msgKk.msgID = UAMSG_KICK;
            strncpy(msgKk.text, seat.name.c_str(), sizeof(msgKk.text) - 1);   // the name is for the lines only
            seat.gone = true;
            CoopControl::MessageToGuests(yw, &msgKk, sizeof(msgKk), true);
            printf("[SHARED] removed %s (seat %d, silent for %d s); the mission plays on\n", seat.name.c_str(), st, tm / 1000);
            fflush(stdout);
            CoopControl::Detach(yw, NetSeats::SeatOfWire((uint8_t)st), "silent in the mission",
                                CoopFlowNet::LostText(NetSeats::SeatOfWire((uint8_t)st)), false, NC_STACK_windp::kKickTimedOut);
        }
        else if ( st == 1 && yw_netSharedGuestInMission(yw) )   // seat 1 on the wire: the host
        {
            SharedPlay::g_guestOutcome.Set(g_netShared.level, SharedPlay::OUTCOME_HOST_LEFT);
            s_sharedGoneKind = NC_STACK_windp::END_LOST;   // silent, not gone: the host did not leave as far as this computer knows
            seat.gone = true;
            sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), CoopFlowNet::GoneLine(yw, NC_STACK_windp::END_LOST, true));
            printf("[SHARED] mission end: the host was silent for %d s%s\n", tm / 1000,
                   yw->_levelInfo.State == TLevelInfo::STATE_PAUSED ? " (the menu was open here)" : "");
            fflush(stdout);
            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
            yw_netSharedTestQuit();
        }
    }
    return 1;
}

// The start: every seat said "ready" (a guest that never does is removed by the host after net.waitstart)
static int yw_netSharedCheckPlayersInGame(NC_STACK_ypaworld *yw)
{
    UserData *usr = yw->_GameShell;
    if ( yw->_isNetGameStarted )
        return 1;

    // a guest whose host is gone while it waits (the connection closed, the host left, or nothing heard for a long
    // time): the mission is taken down here and the menu comes back
    if ( g_netShared.Guest() && yw->_levelInfo.State == TLevelInfo::STATE_PLAYING )
    {
        const uint8_t hs = g_netShared.SeatOfConn(yw->_netDriver->HostId());
        const uint32_t quiet = hs ? SDL_GetTicks() - g_netShared.seats[hs].lastHeardWall : 0;
        const uint32_t limit = std::max<uint32_t>(30000, (uint32_t)std::max(0, usr->kickTime));
        // the host's start waits for every guest up to net.waitstart: this guest waits for it a little longer
        const uint32_t beginLimit = (uint32_t)std::max(0, System::IniConf::NetWaitStart.Get<int>()) + 30000;
        // a late join waits for its turn in the host's queue and its hold instead; the host tells it when those run out
        const uint32_t waitLimit = JoinRunNet::GuestLateStart() ? JoinRun::LateBeginWaitMs() : std::max(limit, beginLimit);
        const bool neverBegan = !g_netShared.beginSeen && SDL_GetTicks() - g_netShared.loadedWall > waitLimit;
        const bool wrongStation = g_netShared.beginSeen && (!yw->_userRobo || g_netShared.beginStation != yw->_userRobo->_gid);
        const char *why = !yw->_netDriver->IsConnected()
                              ? (!JoinRunNet::GuestRefused().empty() ? "the host let this computer go: it refused the host's mission state"
                                 : "the connection to the host closed")
                        : (!hs || g_netShared.seats[hs].gone) ? "the host left"
                        : quiet > limit ? "the host is silent"
                        : neverBegan ? "the host's start never came"
                        : wrongStation ? "the host started another station (the worlds differ)" : NULL;
        if ( why )
        {
            // this start's own result: the host is gone (it never began); never the previous mission's
            SharedPlay::g_guestOutcome.Set(g_netShared.level, SharedPlay::OUTCOME_HOST_LEFT);
            s_sharedGoneKind = !yw->_netDriver->IsConnected() ? yw_netSharedEndKind(yw)
                             : (!hs || g_netShared.seats[hs].gone) ? (int)NC_STACK_windp::END_HOST_LEFT : (int)NC_STACK_windp::END_LOST;
            printf("[SHARED] mission end while waiting for the host: %s (silent %u ms; end %d, reason %d)\n", why, quiet,
                   s_sharedGoneKind, (int)yw->_netDriver->EndKick());
            fflush(stdout);
            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
            yw_netSharedTestQuit();
            return 1;
        }
    }

    // the load barrier. A guest enters play only on the host's BEGIN. The host sends BEGIN when every binding of the
    // set GO started has reported loaded with this station's id, or was detached at the deadline (net.waitstart:
    // its seat freed and its connection closed by id); with no guest left the start is cancelled.
    bool startNow = false;
    if ( g_netShared.Guest() )
        startNow = g_netShared.beginSeen && JoinRunNet::GuestMayBegin();   // (a late join: its mission state in place first)
    else if ( g_netShared.startSet.empty() && CoopSaveNet::AloneStarting() )
    {
        // the host starts alone: a resumed saved game (its guests enter the running mission as friends joining it do) or
        // a fresh restart of a mission the host played alone (src/coop_save_net.h)
        CoopCombat::HostStartPrepare(yw);
        g_netShared.startSerial = (SDL_GetTicks() * 2654435761u) ^ 0xB3617u;
        if ( !g_netShared.startSerial )
            g_netShared.startSerial = 1;
        startNow = true;
        printf("[SHARED] host: %s: the mission starts here (start serial %08x)\n",
               CoopSaveNet::ResumeStarting() ? "the saved game is resumed, its guests join it" : "a fresh start alone", g_netShared.startSerial);
    }
    else
    {
        // the members as they are this moment: the seat still holds the binding and the transport itself still lists
        // the connection (a member that reported loaded and then went away is not counted)
        std::set<uint64_t> live;
        for ( uint64_t id : yw->_netDriver->FreshMemberIds() )
            live.insert(id);
        const std::vector<NetSeats::Binding> set = g_netShared.startSet;   // a copy: removals below never shift it
        // the start's friendly-fire value (src/coop_combat.h): fixed and sent for a start just made; a member counts as
        // loaded only once its current binding answered for this start and revision, so the load deadline also
        // releases a member that never answered
        CoopCombat::HostStartPrepare(yw);
        std::vector<bool> unanswered(set.size(), false);
        std::vector<NetShared::StartMember> members;
        for ( const NetSeats::Binding &b : set )
        {
            const int seat = g_netShared.table.SeatOfBinding(b);
            NetShared::StartMember mb;
            mb.present = seat != NetSeats::kNone && !g_netShared.seats[NetSeats::WireSeat(seat)].gone && live.count(b.conn);
            mb.loaded = mb.present && g_netShared.seats[NetSeats::WireSeat(seat)].ready;
            if ( mb.loaded && g_netShared.startSerial == 0 && !CoopCombat::HostSeatConfirmed(b) )
            {
                mb.loaded = false;
                unanswered[members.size()] = true;
            }
            mb.begun = mb.present && g_netShared.startSerial != 0 && g_netShared.table.slots[seat].begunSerial == g_netShared.startSerial;
            members.push_back(mb);
        }
        const uint32_t now = SDL_GetTicks();
        const bool beginSent = g_netShared.startSerial != 0;
        const NetShared::StartPlan plan = NetShared::StartDecide(members, beginSent,
                                                                 CoopFlow::Deadline(now, g_netShared.loadedWall, g_netShared.loadWaitMs),
                                                                 beginSent && now - g_netShared.beginSentWall > NetShared::kBeginDeadlineMs);
        // the bindings to remove, resolved once from the copy; then each removed by its binding (disconnected now)
        std::vector<NetSeats::Binding> gone;
        std::vector<bool> goneUnanswered;
        for ( size_t i : plan.remove )
        {
            gone.push_back(set[i]);
            goneUnanswered.push_back(unanswered[i]);
        }
        for ( size_t gi = 0; gi < gone.size(); gi++ )
        {
            const NetSeats::Binding &b = gone[gi];
            const int seat = g_netShared.table.SeatOfBinding(b);
            if ( seat == NetSeats::kNone )
                continue;
            const std::string name = g_netShared.table.slots[seat].name;
            uamessage_kick msgKk;
            msgKk.owner = g_netShared.owner;
            msgKk.msgID = UAMSG_KICK;
            strncpy(msgKk.text, name.c_str(), sizeof(msgKk.text) - 1);   // the name is for the lines only
            CoopControl::MessageToGuests(yw, &msgKk, sizeof(msgKk), true);
            const char *why = beginSent ? "no acknowledgement of the start by its deadline"
                             : goneUnanswered[gi] ? "no answer for the start's friendly-fire setting by the start deadline"
                                                  : "no loaded receipt by the start deadline";
            printf("[SHARED] removed %s (seat %d): %s\n", name.c_str(), seat, why);
            fflush(stdout);
            // told why on the disconnect itself (src/coop_flow.h Release): it is left behind, the others start
            CoopControl::Detach(yw, seat, why, Locale::ADV_FLOW_LEFT_NOTE, true,
                                (uint8_t)(NC_STACK_windp::kKickReleased + (beginSent ? CoopFlow::REL_NO_BEGIN : CoopFlow::REL_NO_LOAD)));
        }
        // the set from now on: the members that still hold their binding (and, once BEGIN is out, have loaded)
        std::vector<NetSeats::Binding> keep;
        for ( const NetSeats::Binding &b : set )
        {
            const int seat = g_netShared.table.SeatOfBinding(b);
            if ( seat != NetSeats::kNone && (!beginSent || g_netShared.seats[NetSeats::WireSeat(seat)].ready) )
                keep.push_back(b);
        }
        g_netShared.startSet = keep;
        auto sendBegin = [&](bool all) {
            uint8_t mask = 1;   // the host's own seat
            for ( const NetSeats::Binding &b : g_netShared.startSet )
                mask |= (uint8_t)(1u << g_netShared.table.SeatOfBinding(b));
            uint8_t pl[16] = {0};
            NetSeats::PutU32LE(pl, yw->_userRobo ? yw->_userRobo->_gid : 0);
            pl[4] = mask;
            NetSeats::PutU32LE(pl + 8, g_netShared.startSerial);
            NetSeats::PutU32LE(pl + 12, g_netShared.startId);
            int n = 0;
            for ( const NetSeats::Binding &b : g_netShared.startSet )
            {
                const int seat = g_netShared.table.SeatOfBinding(b);
                if ( all || g_netShared.table.slots[seat].begunSerial != g_netShared.startSerial )
                    n += CoopControl::SendToBinding(yw, b, CoopControl::CK_BEGIN, pl, sizeof(pl), true) ? 1 : 0;
            }
            yw->_netDriver->FlushBroadcastBuffer();
            g_netShared.beginLastWall = now;
            return n;
        };
        if ( plan.step == NetShared::START_CANCEL )
        {
            printf("[SHARED] host: the start is cancelled: no other player is %s\n", beginSent ? "starting with it" : "finished loading");
            fflush(stdout);
            CoopPage::StartCancelled(yw, Locale::Text::Advanced(Locale::ADV_COOP_START_CANCELLED));
            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
            return 1;
        }
        if ( plan.step == NetShared::START_SEND_BEGIN )
        {
            g_netShared.startSerial = (now * 2654435761u) ^ 0xB3617u;
            if ( !g_netShared.startSerial )
                g_netShared.startSerial = 1;
            g_netShared.beginSentWall = now;
            const int n = sendBegin(true);
            printf("[SHARED] host: every started seat reported loaded: BEGIN %08x to %d seat(s); waiting for their answers\n",
                   g_netShared.startSerial, n);
            fflush(stdout);
        }
        else if ( plan.step == NetShared::START_WAIT && beginSent && now - g_netShared.beginLastWall >= NetShared::kBeginResendMs )
        {
            const int n = sendBegin(false);
            if ( n )
                printf("[SHARED] host: BEGIN %08x again to %d seat(s) that have not answered\n", g_netShared.startSerial, n);
        }
        else if ( plan.step == NetShared::START_COMMIT )
        {
            startNow = true;
            printf("[SHARED] host: every starting seat answered BEGIN %08x: the mission starts\n", g_netShared.startSerial);
        }
    }

    if ( startNow )
    {
        yw->_isNetGameStarted = true;
        if ( g_netShared.Host() )
            CoopControl::PhaseChanged(yw, NetShared::PHASE_MISSION);
        std::string others;
        for (int st = 1; st <= NetShared::kSeats; st++)
            if ( st != g_netShared.mySeat && !g_netShared.seats[st].name.empty() && !g_netShared.seats[st].gone )
                others += (others.empty() ? "" : ", ") + g_netShared.seats[st].name;
        printf("[SHARED] mission %d started as %s with %s\n", g_netShared.level, usr->isHost ? "host" : "guest", others.c_str());
        fflush(stdout);
        // a friend joining the running mission: its world part is in place already (applied when staged, while the host
        // holds); the replication state, the pause and the drivers once the session's play state is on, below
        SharedPlay::MissionStart(yw);   // the guest's orders and the drive lease (src/shared_play.h)
        CoopFlowNet::MissionStarted(yw);   // the shared pause, the kill tally's roster (src/coop_flow_net.h)
        JoinRunNet::MissionStarted(yw);    // joining a running mission (src/join_run_net.h)
        CoopSaveNet::HostMissionStarted(yw);   // a resumed saved game: its guests taken in (src/coop_save_net.h)
        CoopDiag::Event(CoopDiag::EV_MISSION_START, g_netShared.level, 0);
        CoopCombat::MissionStarted(yw);    // the friendly-fire option fixed for the mission (src/coop_combat.h)
        JoinRunNet::GuestApplySession(yw);
        if ( g_netShared.Guest() )
            CoopControl::SendBeginAck(yw);   // in the mission now: the host may turn to it (src/coop_control.cpp OnBegin)
        sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER),
                   fmt::sprintf(Locale::Text::Advanced(usr->isHost ? Locale::ADV_SHARED_START_HOST : Locale::ADV_SHARED_START_GUEST),
                                usr->isHost ? others : yw->_netDriver->HostName()));
        return 1;
    }

    SDL_Delay(50);
    TInputState inpt;
    Input::Engine.QueryInput(&inpt);
    // what is left of the start deadline, on the wall clock (shown below; the decision above uses the same clock)
    {
        const uint32_t gone = SDL_GetTicks() - g_netShared.loadedWall;
        yw->_netStartTimer = gone >= g_netShared.loadWaitMs ? 0 : (int)(g_netShared.loadWaitMs - gone);
    }

    CmdStream buf;
    buf.reserve(1024);
    FontUA::select_tileset(&buf, 0);
    FontUA::set_xpos(&buf, 0);
    FontUA::set_ypos(&buf, 0);
    FontUA::copy_position(&buf);
    FontUA::add_txt(&buf, 2 * yw->_screenSize.x / 3 - 1, 1, Locale::Text::Get(Locale::LBL_WAITINGFOR, Locale::DefaultStrings::WaitingForPlayers));
    FontUA::next_line(&buf);
    if ( yw->_netStartTimer > 0 )
    {
        FontUA::copy_position(&buf);
        FontUA::add_txt(&buf, yw->_screenSize.x / 3 - 1, 1, fmt::sprintf("(%d)", yw->_netStartTimer / 1000));
        FontUA::next_line(&buf);
    }
    for (int st = 1; st <= NetShared::kSeats; st++)
    {
        NetShared::Seat &seat = g_netShared.seats[st];
        // the host lists the seats it still waits for; a guest waits for the host only (its start comes from it)
        if ( seat.name.empty() || seat.gone || (g_netShared.Host() ? seat.ready : (st != 1 || g_netShared.beginSeen)) )
            continue;
        FontUA::copy_position(&buf);
        FontUA::add_txt(&buf, yw->_screenSize.x - 1, 1, "   " + seat.name);
        FontUA::next_line(&buf);
    }
    if ( yw->_netStartTimer <= 0 && !usr->isHost )
    {
        FontUA::copy_position(&buf);
        FontUA::add_txt(&buf, yw->_screenSize.x - 1, 1, Locale::Text::Advanced(Locale::ADV_COOP_WAIT_HOST));
        FontUA::next_line(&buf);
    }
    if ( JoinRunNet::GuestReceiving() )
    {
        FontUA::copy_position(&buf);
        FontUA::add_txt(&buf, yw->_screenSize.x - 1, 1, JoinRunNet::GuestWaitLine());
        FontUA::next_line(&buf);
    }
    FontUA::set_end(&buf);
    GFX::Engine.BeginFrame();
    GFX::Engine.ProcessDrawSeq(buf);
    GFX::Engine.EndFrame();
    return 0;
}

// The host's wait for the end acknowledgements (src/shared_play.cpp HostEndWait): the network is read as usual and
// every control message goes through the same checks and dispatcher as in play (CoopControl::Receive: direction,
// seat, policy phase, mission); a player leaving frees its seat. Other game messages are no longer used (the mission
// is over) and are only measured past. Returns true when anything was read.
bool yw_NetEndWaitPump(NC_STACK_ypaworld *yw)
{
    bool any = false;
    windp_recvMsg m;
    for ( int budget = 256; budget > 0 && yw->_netDriver->Recv(&m); budget-- )
    {
        any = true;
        if ( m.msgType == RECVMSG_DESTROYPLAYER )
        {
            CoopControl::Disconnected(yw, m.senderId, m.senderName, false);
            continue;
        }
        if ( m.msgType != RECVMSG_NORMAL )
            continue;
        const uint8_t *p = (const uint8_t *)m.data;
        size_t left = m._data.size();
        for ( int n = 0; n < 100 && left >= sizeof(uamessage_base); n++ )
        {
            const NetMsgCheck::Verdict vd = NetMsgCheck::Check(p, left, MsgLayouts().data(), MsgLayouts().size());
            if ( vd.result != NetMsgCheck::OK )
                break;
            size_t used = vd.size;
            if ( vd.id == UAMSG_COOP_CONTROL )
            {
                used = CoopControl::Receive(yw, p, left, m.senderId, m.senderName);
                if ( used == 0 )
                    break;
            }
            if ( used >= left )
                break;
            p += used;
            left -= used;
        }
    }
    return any;
}

uamessage_shared g_netEndMsg;   // the host: the mission's END as sent (its number included)

void yw_NetSharedResendEnd(NC_STACK_ypaworld *yw, const NetSeats::Binding &b)
{
    if ( g_netShared.Host() && g_netEndMsg.kind == uamessage_shared::KIND_END )
    {
        uamessage_shared m = g_netEndMsg;
        CoopControl::MessageToBinding(yw, b, &m, sizeof(m), true);
        yw->_netDriver->FlushBroadcastBuffer();
    }
}

void yw_NetSharedMissionEnd(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Host() || g_netShared.endSent || !yw->_isNetGame || !g_netShared.loaded )
        return;
    g_netShared.endSent = true;
    uamessage_shared m;
    m.msgID = UAMSG_SHARED;
    m.owner = g_netShared.owner;
    m.kind = uamessage_shared::KIND_END;
    m.level = g_netShared.level;
    const TLevelInfo &li = yw->GetLevelInfo();
    // the menu's Exit Mission (and the end timer) leave the level aborted: the host stays and its lobby reopens, so the
    // guest is told the mission was ended and rejoins; a window closed mid-mission leaves it playing: the host left
    static_assert((int)uamessage_shared::END_ENDED == (int)SharedPlay::END_RESULT_ENDED &&
                  (int)uamessage_shared::END_QUIT == (int)SharedPlay::END_RESULT_QUIT, "end result values");
    m.result = SharedPlay::EndResultFor(li.State == TLevelInfo::STATE_COMPLETED, yw->_playerHSDestroyed,
                                        li.State == TLevelInfo::STATE_ABORTED);
    // a friend still joining is in no ending barrier: into the kept lobby when the session goes on (it gets this END
    // too, below), else dropped with the reason; decided before any seat turns to its ending state
    JoinRunNet::HostMissionEnding(yw, CoopFlow::HostKeepsSession(CoopFlowNet::HostEndResultPreview(m.result)));
    // the end carries a serial each guest echoes (CK_END_ACK); every bound guest seat waits in the ending state, where
    // only that acknowledgement (and leaving) is taken from it
    g_netShared.endSerial = (SDL_GetTicks() * 2654435761u) ^ (uint32_t)g_netShared.level ^ 0x5eedu;
    if ( !g_netShared.endSerial )
        g_netShared.endSerial = 1;
    m.value[3] = (int32_t)g_netShared.endSerial;
    m.value[1] = (int32_t)g_netShared.startId;   // the start it ends (a guest takes no END of another start)
    for ( int st = 1; st < NetSeats::kSeats; st++ )
    {
        NetSeats::Slot &sl = g_netShared.table.slots[st];
        if ( sl.state == NetSeats::LOADING || sl.state == NetSeats::MISSION )
            g_netShared.table.Move(st, NetSeats::ENDING);   // (from loading: the end came during the start)
    }
    // the host's menu may have asked for a restart or a return to the lobby (src/coop_flow_net.h): that is the result
    // then, and a restart names its level; the ending seats are the ones a restart waits for
    {
        uint32_t restartLevel = 0;
        m.result = CoopFlowNet::HostEndResult(m.result, &restartLevel);
        m.value[0] = (int32_t)restartLevel;
    }
    // the shared debriefing: the END summary goes first, on the same channel, then the full report after the END
    CoopFlowNet::HostSendReports(yw);
    g_netEndMsg = m;   // kept: the end wait sends the very same END again to those that have not answered
    CoopControl::MessageToGuests(yw, &m, sizeof(m), true);
    yw->_netDriver->FlushBroadcastBuffer();
    JoinRunNet::HostMissionEndSent(yw, &m, sizeof(m));
    CoopFlowNet::HostEndSent();
    // the session is closed right after this (yw_netcleanup): wait until every guest confirmed the end (or a time limit),
    // so the guest shows won or lost and not a closed connection (src/shared_play.h)
    SharedPlay::HostEndWait(yw);
    printf("[SHARED] mission end sent to the guests: %s (level %d, t=%d s)\n",
           m.result == uamessage_shared::END_WON ? "won" : m.result == uamessage_shared::END_LOST ? "lost" :
           m.result == uamessage_shared::END_ENDED ? "ended by the host" : m.result == uamessage_shared::END_RESTART ? "restart" :
           m.result == uamessage_shared::END_RETURN ? "return to the lobby" : "the host left",
           g_netShared.level, yw->_timeStamp / 1000);
    fflush(stdout);
}

// A shared station's guest simulates nothing but the vehicle it drives, so no unit's own update sets the camera
// (src/ypabact.cpp Update does it for the viewer): every frame it is placed on this machine's viewer as that unit's
// update would place it. In the station the guest turns its own turret view with the station's controls (this machine
// only; src/shared_play.h), so it can look around, pick squads and click orders on the map and in the world.
//
// The host of a shared mission whose world is held: no unit's update ran this frame either, so the camera is placed the
// same way (as the viewer's own update placed it; a resumed world is held from its very first frame, before any update
// ever set the camera in this run).
void yw_NetSharedGuestView(NC_STACK_ypaworld *yw, bool held)
{
    const bool guest = yw->NetIsSharedGuest();
    if ( !guest && !(held && g_netShared.Active() && g_netShared.Host()) )
        return;
    static TF::TForm3D cam;
    if ( guest )
        SharedPlay::GuestStationView(yw);
    NC_STACK_ypabact *v = yw->_viewerBact ? yw->_viewerBact : (yw->_userUnit ? yw->_userUnit : yw->_userRobo);
    if ( v )
    {
        if ( v->_oflags & BACT_OFLAG_EXTRAVIEW )
        {
            cam.Pos = v->_position + v->_rotation.Transpose().Transform(v->_viewer_position);
            cam.SclRot = v->_viewer_rotation;
        }
        else
        {
            cam.Pos = v->_position;
            cam.SclRot = v->_rotation;
        }
        GFX::Engine.matrixAspectCorrection(cam.SclRot, false);
    }
    TF::Engine.SetViewPoint(&cam);
}

bool yw_NetSharedSwallowOrders(NC_STACK_ypaworld *yw)
{
    if ( !yw->NetIsSharedGuest() )
        return false;
#ifdef UA_TEST_HOOKS
    // Test aid UA_SHARED_TRY_ORDER=<s>[,<s>...] on a guest: at those seconds of mission the interface's move order for
    // the station's first squad to its own sector is filled in, as a click on the map fills it (it goes to the host as
    // an order record; src/shared_play.h). Called before the order capture.
    if ( yw->_updateMessage.user_action == World::DOACTION_0 )
    {
        static std::vector<int> at, all;
        static bool read = false;
        static int lastSec = 0;
        if ( !read )
        {
            read = true;
            if ( const char *t = getenv("UA_SHARED_TRY_ORDER") )
                for (const char *c = t; *c; )
                {
                    at.push_back(atoi(c));
                    while ( *c && *c != ',' ) c++;
                    if ( *c ) c++;
                }
            all = at;
        }
        const int sec = yw->_timeStamp / 1000;
        if ( sec < lastSec && getenv("UA_TEST_EVERY_MISSION") )
            at = all;   // a new mission's clock: the same seconds again (UA_TEST_EVERY_MISSION=1)
        lastSec = sec;
        if ( !at.empty() && sec >= at.front() && yw->_userRobo && !yw->_userRobo->_kidList.empty() )
        {
            at.erase(at.begin());
            NC_STACK_ypabact *sq = NULL;
            for (NC_STACK_ypabact *k : yw->_userRobo->_kidList)
                if ( k->_bact_type != BACT_TYPES_GUN && k->_status != BACT_STATUS_DEAD )
                {
                    sq = k;
                    break;
                }
            if ( sq )
            {
                yw->_updateMessage.user_action = World::DOACTION_2;
                yw->_updateMessage.selectBact = sq;
                yw->_updateMessage.target_Sect = sq->_pSector;
                yw->_updateMessage.target_point = sq->_position;
                yw->_updateMessage.target_Bact = NULL;
                printf("[NET-TEST] guest order filled at %d s: move squad 0x%08x\n", sec, sq->_gid);
            }
        }
    }
#endif
    return true;
}

// After the order capture (src/remote_orders.h) a guest executes nothing here: an interface action that is not an order
// is dropped (logged)
void yw_NetSharedDropLeftover(NC_STACK_ypaworld *yw)
{
    if ( !yw->NetIsSharedGuest() || yw->_updateMessage.user_action == World::DOACTION_0 )
        return;
    g_sharedSwallowed++;
    log_netlog("[SHARED] interface action %d is not an order: not done on the guest (%u so far)\n",
               (int)yw->_updateMessage.user_action, g_sharedSwallowed);
    yw->_updateMessage.user_action = World::DOACTION_0;
}

void yw_NetMsgHndlLoop(NC_STACK_ypaworld *yw)
{
    while ( 1 )
    {
        if ( yw->_GameShell->netProblem != 0 )
            yw_NetHandleProblems(yw);

        yw->_GameShell->netAllOkCountDown -= yw->_updateMessage.frameTime;

        yw_HandleNetMsg(yw);

        if ( yw->_levelInfo.State == TLevelInfo::STATE_ABORTED )
            break;

        SPEED_DOWN_NET = 0;

        if ( yw_NetCheckPlayers(yw) && yw_NetCheckPlayersInGame(yw) )
        {
            yw_NetCheckPing(yw);

            if ( yw->_GameShell->problemTimer > 0 )
                yw->_GameShell->problemTimer -= yw->_updateMessage.frameTime;
            break;
        }
    }
}


void yw_NetDrawStats(NC_STACK_ypaworld *yw)
{
    bool toDraw = false;

    std::string t[16];

    UserData *usr = yw->_GameShell;

    TileMap *font29 = yw->_guiTiles[29];
    CmdStream drawbuf;
    drawbuf.reserve(2000);

    FontUA::select_tileset(&drawbuf, 29);
    FontUA::set_center_xpos(&drawbuf, font29->h - (yw->_screenSize.x / 2) );
    FontUA::set_center_ypos(&drawbuf, font29->h - (yw->_screenSize.y / 2) );

    if ( usr->disconnected == false && usr->problemTimer > 0 )
    {
        if ( (yw->_updateMessage.gTime / 300) & 1 )
        {
            FontUA::store_u8(&drawbuf, 65);
        }
    }

    FontUA::set_end(&drawbuf);

    GFX::Engine.ProcessDrawSeq(drawbuf);

    int numelm = 0;

    if ( usr->netProblem )
    {
        toDraw = true;

        switch ( usr->netProblem )
        {
        case 1:
            if ( usr->isHost )
            {
                t[0] = Locale::Text::Advanced(Locale::ADV_HOSTLATENCY);
                t[1] = fmt::sprintf("%s %d", Locale::Text::Advanced(Locale::ADV_WAIT1), usr->netProblemCountDown);
                numelm = 2;
            }
            else
            {
                t[0] = Locale::Text::Advanced(Locale::ADV_CLILATENCY);
                t[1] = fmt::sprintf("%s %d", Locale::Text::Advanced(Locale::ADV_WAIT2), usr->netProblemCountDown);
                numelm = 2;
            }
            break;

        case 3:
            t[0] = Locale::Text::Advanced(Locale::ADV_KICKEDPROBLEM);
            t[1] = fmt::sprintf("%s %d", Locale::Text::Advanced(Locale::ADV_LVLAUTOFINISH), usr->netProblemCountDown / 1000);
            numelm = 2;
            break;

        case 4:
            t[0] = Locale::Text::Advanced(Locale::ADV_PLREMOVED);
            t[1] = fmt::sprintf(Locale::Text::Advanced(Locale::ADV_COZNETPROBLEM));
            numelm = 2;

            for(UserData::TNetPlayerData &pl : usr->netPlayers)
            {
                if (pl.DestroyFlags & 2)
                {
                    t[numelm] = pl.Name;
                    numelm++;
                }
            }
            break;

        case 5:
            t[0] = Locale::Text::Advanced(Locale::ADV_NOCONNTOPL);
            t[1] = fmt::sprintf(Locale::Text::Advanced(Locale::ADV_FINISHIFNOT));
            numelm = 2;

            for(UserData::TNetPlayerData &pl : usr->netPlayers)
            {
                if ( (yw->_updateMessage.gTime - pl.LastMessageTime) > 20000 )
                {
                    if ( pl.Ready )
                    {
                        if ( StriCmp(pl.Name, usr->netPlayerName) )
                        {
                            t[numelm] = pl.Name;
                            numelm++;
                        }
                    }
                }
            }
            break;

        default:
            break;
        }
    }
    else
    {
        if ( usr->netAllOkCountDown > 0 )
        {
            numelm = 1;
            toDraw = true;

            if ( usr->netAllOk == 1 )
            {
                t[0] = Locale::Text::Advanced(Locale::ADV_NETISOK);
            }
            else if ( usr->netAllOk == 2 )
            {
                t[0] = Locale::Text::Advanced(Locale::ADV_UNRESPROBLM);
            }
            else if ( usr->netAllOk == 3 )
            {
                t[0] = "   ";
                toDraw = false;
            }
            else
            {
                t[0] = "???";
            }
        }
    }

    if ( toDraw )
    {
        TileMap *font0 = yw->_guiTiles[0];
        drawbuf.clear();

        FontUA::select_tileset(&drawbuf, 0);
        FontUA::set_center_xpos(&drawbuf, yw->_screenSize.x / 4 - yw->_screenSize.x / 2);
        FontUA::set_center_ypos(&drawbuf, 12 - yw->_screenSize.y / 2);

        GuiBase::FormateTitle(yw, yw->_screenSize.x / 4 - yw->_screenSize.x / 2,
                                    12 - yw->_screenSize.y / 2,
                                    yw->_screenSize.x / 2,
                                    Locale::Text::Advanced(Locale::ADV_NETSTATUS),
                                    &drawbuf, 0, 0);

        FontUA::next_line(&drawbuf);

        FontUA::select_tileset(&drawbuf, 0);

        for(int i = 0; i < numelm; i++)
        {
            FontUA::store_u8(&drawbuf, '{');

            FontUA::copy_position(&drawbuf);
            FontUA::op17(&drawbuf, yw->_screenSize.x / 2 - font0->map['}'].w);

            FontUA::store_u8(&drawbuf, ' ');
            FontUA::store_u8(&drawbuf, '}');

            FontUA::add_txt(&drawbuf, yw->_screenSize.x / 2 - 2 * font0->map['W'].w, 4, t[i] );

            FontUA::next_line(&drawbuf);
        }

        FontUA::set_yoff(&drawbuf, font0->h - 1);

        FontUA::store_u8(&drawbuf, 'x');
        FontUA::op17(&drawbuf, yw->_screenSize.y / 2 - font0->map['z'].w);
        FontUA::store_u8(&drawbuf, 'y');
        FontUA::store_u8(&drawbuf, 'z');

        FontUA::set_end(&drawbuf);

        GFX::Engine.ProcessDrawSeq(drawbuf);
    }
}

// for src/shared_play.cpp (the helpers above are this file's own)
const std::vector<NetMsgCheck::Layout> &yw_netSharedLayouts()
{
    return MsgLayoutsShared();
}

bool yw_netPosOnMapPublic(NC_STACK_ypaworld *yw, const vec3d &v)
{
    return yw_netPosSafe(v) && yw_netPosOnMap(yw, v);
}


// ---------------------------------------------------------------- joining a running shared mission (src/join_run_net.h)
// The host's world for one late joiner as typed records (sectors, power stations, station trees with their guns by
// mount, command ids, loose actors, every actor's live state, beams, super items, the pools), and the joiner's intake,
// validation and installation of them. The trees and command ids are the very messages play sends and are measured as
// the receive path measures them.

namespace {
// one embedded message, copied so that the structs read it at their own alignment
std::vector<uint8_t> yw_netAlignedCopy(const uint8_t *p, size_t n)
{
    std::vector<uint64_t> buf((n + 7) / 8 + 1, 0);
    memcpy(buf.data(), p, n);
    return std::vector<uint8_t>((const uint8_t *)buf.data(), (const uint8_t *)buf.data() + n);
}
const uamessage_update *yw_netAsUpdate(const std::vector<uint8_t> &b) { return (const uamessage_update *)b.data(); }

bool yw_netBaselineStation(NC_STACK_ypabact *robo)
{
    return robo->_bact_type == BACT_TYPES_ROBO && robo->_owner > 0 && robo->_owner < 8 && robo->_status != BACT_STATUS_DEAD;
}
// an actor of no station that the wire still names (not an effect: owner 0 debris and explosions stay local)
bool yw_netLooseActor(NC_STACK_ypabact *u)
{
    return u->_bact_type != BACT_TYPES_ROBO && u->_bact_type != BACT_TYPES_MISSLE && u->_owner > 0 && u->_owner < 8;
}
int32_t yw_netCellOf(NC_STACK_ypaworld *yw, const cellArea *c)
{
    return c ? c->CellId.y * yw->_mapSize.x + c->CellId.x : -1;
}
bool yw_netUnitTarget(uint8_t t) { return t == BACT_TGT_TYPE_UNIT || t == BACT_TGT_TYPE_UNIT_IND; }
bool yw_netCellTarget(uint8_t t) { return t == BACT_TGT_TYPE_CELL || t == BACT_TGT_TYPE_CELL_IND; }

JoinRun::Actor yw_netActorOf(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u)
{
    JoinRun::Actor a;
    a.id = u->_gid;
    a.aggr = (uint8_t)std::min<int>(100, u->_aggr);
    a.primType = u->_primTtype <= 6 ? u->_primTtype : 0;
    a.secType = u->_secndTtype <= 6 ? u->_secndTtype : 0;
    if ( yw_netUnitTarget(a.primType) )
        a.primUnit = u->_primT.pbact ? u->_primT.pbact->_gid : 0;
    else if ( yw_netCellTarget(a.primType) )
        a.primCell = yw_netCellOf(yw, u->_primT.pcell);
    if ( yw_netUnitTarget(a.secType) )
        a.secUnit = u->_secndT.pbact ? u->_secndT.pbact->_gid : 0;
    else if ( yw_netCellTarget(a.secType) )
        a.secCell = yw_netCellOf(yw, u->_secndT.pcell);
    const vec3d pp = u->_primTpos, sp = u->_sencdTpos, fd = u->_fly_dir;
    const float pv[3] = {(float)pp.x, (float)pp.y, (float)pp.z}, sv[3] = {(float)sp.x, (float)sp.y, (float)sp.z};
    const float fv[3] = {(float)fd.x, (float)fd.y, (float)fd.z};
    for ( int i = 0; i < 3; i++ )
    {
        a.primPos[i] = std::isfinite(pv[i]) ? pv[i] : 0.0f;
        a.secPos[i] = std::isfinite(sv[i]) ? sv[i] : 0.0f;
        a.flyDir[i] = std::isfinite(fv[i]) ? fv[i] : 0.0f;
    }
    a.flyLen = std::isfinite(u->_fly_dir_length) ? (float)u->_fly_dir_length : 0.0f;
    a.wpCount = (uint8_t)std::max<int>(0, std::min<int>((int)JoinRun::kMaxWaypoints, u->_waypoints_count));
    for ( int w = 0; w < a.wpCount; w++ )
    {
        a.wp[w][0] = (float)u->_waypoints[w].x;
        a.wp[w][1] = (float)u->_waypoints[w].y;
        a.wp[w][2] = (float)u->_waypoints[w].z;
    }
    a.curWp = (int16_t)std::max<int>(-1, std::min<int>(31, u->_current_waypoint));
    a.status = u->_status;
    a.vpMode = (uint8_t)std::max(0, std::min(2, u->_vp_extra_mode));
    a.flags = (uint32_t)u->_status_flg;
    a.deadAge = (u->_status_flg & BACT_STFLAG_DEATH1) ? std::max(0, std::min(36000000, u->_clock - u->_dead_time)) : -1;
    a.beamAge = u->_beam_time ? std::max(0, std::min(36000000, u->_clock - u->_beam_time)) : -1;
    a.scaleTime = u->_scale_time;
    a.scaleDuration = u->_scale_duration;
    a.scalePos = u->_scale_pos;
    a.scaleStart = std::isfinite(u->_scale_start) ? u->_scale_start : 0.0f;
    a.scaleSpeed = std::isfinite(u->_scale_speed) ? u->_scale_speed : 0.0f;
    a.scaleAccel = std::isfinite(u->_scale_accel) ? u->_scale_accel : 0.0f;
    a.energyMax = std::max(0, std::min(100000000, u->_energy_max));
    a.scaleDelay = std::max(-60000, std::min(60000, u->_scale_delay));
    a.primCmd = u->_primT_cmdID;   // the squad a lost target belonged to (the 1998 AI looks for it again)
    a.secCmd = u->_secndT_cmdID;
    return a;
}

// every actor of a station tree (station, its commanders and guns, their members), in tree order
void yw_netTreeActors(NC_STACK_ypabact *robo, std::vector<NC_STACK_ypabact *> *out)
{
    out->push_back(robo);
    for ( NC_STACK_ypabact *c : robo->_kidList )
    {
        out->push_back(c);
        for ( NC_STACK_ypabact *u : c->_kidList )
            out->push_back(u);
    }
}
}

// projectile ids the mission state named as exploding (src/join_run_net.h yw_JoinRunRetired)
static std::set<uint32_t> g_joinRetired;

bool yw_JoinRunCaptureWorld(NC_STACK_ypaworld *yw, JoinRun::Writer *w, std::string *why)
{
    // every sector: layout (model, sector type, purpose, building), owner, power, health
    if ( yw->_cells.size() > JoinRun::kMaxCells )
        return *why = "the map has more sectors than a mission state carries", false;
    for ( size_t i = 0; i < yw->_cells.size(); i++ )
    {
        cellArea &c = yw->_cells[i];
        JoinRun::Cell r;
        r.index = (uint16_t)i;
        r.owner = c.owner;
        r.sectorType = c.SectorType;
        r.typeId = c.type_id;
        r.purpose = c.PurposeType;
        r.building = yw->_lvlBuildingsMap(c.CellId);
        r.purposeIndex = c.PurposeIndex;
        r.power = std::max(0, std::min(1000000, c.energy_power));
        int k = 0;
        for ( int yy = 0; yy < 3; yy++ )
            for ( int xx = 0; xx < 3; xx++ )
                r.health[k++] = (uint8_t)std::max<int>(0, std::min<int>(255, c.buildings_health.At(xx, yy)));
        uint8_t b[JoinRun::kCellBytes];
        JoinRun::EncodeCell(r, b);
        w->Add(JoinRun::REC_CELL, b, sizeof(b));
    }
    // the power station registry, removals included (it is the whole registry)
    for ( const auto &kv : yw->_powerStations )
    {
        JoinRun::Power p;
        p.x = (uint16_t)kv.second.CellId.x;
        p.y = (uint16_t)kv.second.CellId.y;
        p.power = std::max(0, std::min(1000000, kv.second.Power));
        p.effective = std::max(0, std::min(1000000, kv.second.EffectivePower));
        uint8_t b[JoinRun::kPowerBytes];
        JoinRun::EncodePower(p, b);
        w->Add(JoinRun::REC_POWER, b, sizeof(b));
    }
    // the stations and their trees (projectiles apart: their own records below), each checked to fit one full update
    std::vector<NC_STACK_ypabact *> robos, actors;
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
        if ( yw_netBaselineStation(robo) )
            robos.push_back(robo);
    if ( robos.empty() || robos.size() > JoinRun::kMaxStations )
        return *why = fmt::sprintf("%d stations alive (1..%d can be carried)", (int)robos.size(), (int)JoinRun::kMaxStations), false;
    {
        std::vector<uint8_t> b(4 + 4 * robos.size(), 0);
        JoinRun::PutU16(b.data(), (uint16_t)robos.size());
        for ( size_t i = 0; i < robos.size(); i++ )
            JoinRun::PutU32(b.data() + 4 + 4 * i, robos[i]->_gid);
        w->Add(JoinRun::REC_STATIONS, b.data(), b.size());
    }
    static uamessage_update updinf;
    for ( NC_STACK_ypabact *robo : robos )
    {
        size_t records = 1;
        for ( NC_STACK_ypabact *c : robo->_kidList )
        {
            records += 1 + c->_kidList.size();
            for ( NC_STACK_ypabact *u : c->_kidList )
                if ( !u->_kidList.empty() )
                    return *why = fmt::sprintf("unit 0x%08x of station 0x%08x has units of its own (deeper than a tree carries)",
                                               u->_gid, robo->_gid), false;
        }
        if ( records > JoinRun::kMaxTreeRecords )
            return *why = fmt::sprintf("station 0x%08x has %d actors (at most %d in one tree)", robo->_gid, (int)records,
                                       (int)JoinRun::kMaxTreeRecords), false;
        yw_netBuildUpdateOf(robo, updinf, false);
        w->Add(JoinRun::REC_MESSAGE, &updinf, updinf.sz);
        yw_netCmdsOf(robo, [&](uamessage_sharedCmds &m) {
            m.msgID = UAMSG_SHAREDCMDS;
            w->Add(JoinRun::REC_MESSAGE, &m, sizeof(m));
        }, true);
        yw_netTreeActors(robo, &actors);
    }
    // actors of no station
    for ( NC_STACK_ypabact *u : yw->_unitsList )
    {
        if ( !yw_netLooseActor(u) )
            continue;
        if ( !u->_kidList.empty() )
            return *why = fmt::sprintf("actor 0x%08x of no station has units of its own", u->_gid), false;
        JoinRun::Loose l;
        l.id = u->_gid;
        l.owner = u->_owner;
        l.proto = u->_vehicleID;
        l.status = u->_status;
        l.flags = (uint32_t)u->_status_flg;
        l.energy = u->_energy;
        l.pos[0] = (float)u->_position.x;
        l.pos[1] = (float)u->_position.y;
        l.pos[2] = (float)u->_position.z;
        const vec3d e = u->_rotation.GetEuler();
        l.rot[0] = (int8_t)(e.x * C_127_2PI);
        l.rot[1] = (int8_t)(e.y * C_127_2PI);
        l.rot[2] = (int8_t)(e.z * C_127_2PI);
        uint8_t b[JoinRun::kLooseBytes];
        JoinRun::EncodeLoose(l, b);
        w->Add(JoinRun::REC_LOOSE, b, sizeof(b));
        actors.push_back(u);
    }
    // every actor's live state: targets, aggression, route and its progress, motion, phase ages, maximum energy
    std::vector<uint8_t> ab;
    for ( NC_STACK_ypabact *u : actors )
    {
        JoinRun::EncodeActor(yw_netActorOf(yw, u), &ab);
        w->Add(JoinRun::REC_ACTOR, ab.data(), ab.size());
    }
    // projectiles on every carrier's list: in flight with their timers, carrier, emitter and target; an exploding one
    // (its hit dealt) only as an id the joiner retires
    {
        std::set<uint32_t> known;
        for ( NC_STACK_ypabact *u : actors )
            known.insert(u->_gid);
        for ( NC_STACK_ypabact *u : actors )
            for ( NC_STACK_ypamissile *ms : u->_missiles_list )
            {
                JoinRun::Missile x;
                x.id = ms->_gid;
                x.carrier = u->_gid;
                NC_STACK_ypabact *l = ms->GetLauncherBact();
                x.launcher = l && known.count(l->_gid) ? l->_gid : u->_gid;
                x.proto = (uint16_t)std::max<int>(0, std::min<int>(65535, ms->_vehicleID));
                x.owner = (uint8_t)std::min(7, (int)ms->_owner);
                x.status = ms->_status;
                const vec3d &q = ms->_position, &d = ms->_fly_dir, &tp = ms->_primTpos, &td = ms->_target_dir;
                const double pv[12] = {q.x, q.y, q.z, d.x, d.y, d.z, tp.x, tp.y, tp.z, td.x, td.y, td.z};
                float fv[12];
                for ( int i = 0; i < 12; i++ )
                    fv[i] = std::isfinite((float)pv[i]) ? (float)pv[i] : 0.0f;
                for ( int i = 0; i < 3; i++ )
                {
                    x.pos[i] = fv[i];
                    x.dir[i] = fv[3 + i];
                    x.tgtPos[i] = fv[6 + i];
                    x.tgtDir[i] = fv[9 + i];
                }
                x.speed = std::isfinite((float)ms->_fly_dir_length) ? (float)ms->_fly_dir_length : 0.0f;
                const mat3x3 &r = ms->_rotation;
                const double rv[9] = {r.m00, r.m01, r.m02, r.m10, r.m11, r.m12, r.m20, r.m21, r.m22};
                for ( int i = 0; i < 9; i++ )
                    x.rot[i] = std::isfinite((float)rv[i]) ? (float)rv[i] : 0.0f;
                x.energy = ms->_energy;
                x.life = std::max(-60000, std::min(3600000, ms->GetLifeTime()));
                x.drive = std::max(-60000, std::min(3600000, ms->GetDriveTime()));
                x.delay = std::max(-60000, std::min(3600000, ms->GetDelay()));
                x.flags = ms->GetFlagsRaw();
                x.startHeight = std::isfinite(ms->GetStartHeight()) ? ms->GetStartHeight() : 0.0f;
                x.type = std::max(0, std::min(16, ms->GetMissileType()));
                x.drag = std::isfinite((float)ms->_airconst) ? (float)ms->_airconst : 0.0f;
                x.dragStatic = std::isfinite((float)ms->_airconst_static) ? (float)ms->_airconst_static : 0.0f;
                if ( ms->_primTtype == BACT_TGT_TYPE_UNIT && ms->_primT.pbact && known.count(ms->_primT.pbact->_gid) )
                {
                    x.tgtType = BACT_TGT_TYPE_UNIT;
                    x.tgtUnit = ms->_primT.pbact->_gid;
                }
                else if ( ms->_primTtype == BACT_TGT_TYPE_CELL || ms->_primTtype == BACT_TGT_TYPE_DRCT )
                    x.tgtType = ms->_primTtype;
                else if ( ms->_primTtype == BACT_TGT_TYPE_UNIT )
                    printf("[JOIN] host: projectile %08x targets unit %08x outside the mission state: it flies on unguided there\n",
                           ms->_gid, ms->_primT.pbact ? ms->_primT.pbact->_gid : 0);
                uint8_t b[JoinRun::kMissileBytes];
                JoinRun::EncodeMissile(x, b);
                w->Add(JoinRun::REC_MISSILE, b, sizeof(b));
            }
    }
    // stations beaming: the destination, the time left and the effect's phase
    for ( NC_STACK_ypabact *robo : robos )
        if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(robo) )
            if ( r->_roboBeamTimePre > 0 && r->_roboBeamTimePre <= 1500 )
            {
                JoinRun::Beam m;
                m.station = r->_gid;
                m.left = r->_roboBeamTimePre;
                m.fx = std::max(-1500, std::min(1500, r->_roboBeamFXTime));
                m.pos[0] = (float)r->_roboBeamPos.x;
                m.pos[1] = (float)r->_roboBeamPos.y;
                m.pos[2] = (float)r->_roboBeamPos.z;
                m.slotFrom = (uint8_t)(r->_vp_extra[0].flags & (EVPROTO_FLAG_ACTIVE | EVPROTO_FLAG_SCALE));
                m.slotTo = (uint8_t)(r->_vp_extra[1].flags & (EVPROTO_FLAG_ACTIVE | EVPROTO_FLAG_SCALE));
                uint8_t b[JoinRun::kBeamBytes];
                JoinRun::EncodeBeam(m, b);
                w->Add(JoinRun::REC_BEAM, b, sizeof(b));
            }
    // every super item: state, activating owner, countdown, ages (durations, not the host's clock), blast radius
    for ( size_t i = 0; i < yw->_levelInfo.SuperItems.size(); i++ )
    {
        const TMapSuperItem &it = yw->_levelInfo.SuperItems[i];
        JoinRun::Super su;
        su.index = (uint16_t)i;
        su.state = (uint8_t)std::max(0, std::min(3, it.State));
        su.owner = std::min<uint32_t>(7, it.ActivateOwner);
        su.countDown = it.CountDown;
        su.lastTen = it.LastTenSec;
        su.lastSec = it.LastSec;
        su.activeAge = it.State != TMapSuperItem::STATE_INACTIVE ? std::max(0, std::min(36000000, (int)yw->_timeStamp - it.ActiveTime)) : -1;
        su.triggerAge = it.TriggerTime ? std::max(0, std::min(36000000, (int)yw->_timeStamp - it.TriggerTime)) : -1;
        su.radius = std::max(0, it.CurrentRadius);
        su.lastRadius = std::max(0, it.LastRadius);
        su.timer = it.TimerValue;
        uint8_t b[JoinRun::kSuperBytes];
        JoinRun::EncodeSuper(su, b);
        w->Add(JoinRun::REC_SUPER, b, sizeof(b));
    }
    // the shared station's pools
    if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo) )
    {
        uamessage_shared m;
        m.msgID = UAMSG_SHARED;
        m.owner = g_netShared.owner;
        m.kind = uamessage_shared::KIND_STATION;
        m.level = g_netShared.level;
        m.fillMode = (uint8_t)r->getROBO_fillMode();
        m.value[0] = r->_energy;
        m.value[1] = r->_energy_max;
        m.value[2] = r->getROBO_battVehicle();
        m.value[3] = r->getROBO_battBeam();
        w->Add(JoinRun::REC_MESSAGE, &m, sizeof(m));
    }
    if ( w->overflow )
        return *why = "the mission state is larger than a baseline may be", false;
    if ( yw->_userRobo )
        yw_netSquadPrint(yw->_userRobo, "mission state of, host");
    return true;
}

bool yw_JoinRunStageRecord(NC_STACK_ypaworld *yw, const JoinRun::Record &r, JoinRunModel *m, std::string *why)
{
    (void)yw;
    switch ( r.type )
    {
    case JoinRun::REC_HEADER:
    case JoinRun::REC_END:
        return true;
    case JoinRun::REC_TECH:
    {
        JoinRun::Tech t;
        if ( !JoinRun::DecodeTech(r.p, r.n, &t) || m->tech.size() >= JoinRun::kMaxTech )
            return *why = "a technology record does not decode", false;
        m->tech.push_back(t);
        return true;
    }
    case JoinRun::REC_CELL:
    {
        JoinRun::Cell c;
        if ( !JoinRun::DecodeCell(r.p, r.n, &c) || m->cells.size() >= JoinRun::kMaxCells )
            return *why = "a sector record does not decode", false;
        m->cells.push_back(c);
        return true;
    }
    case JoinRun::REC_POWER:
    {
        JoinRun::Power p;
        if ( !JoinRun::DecodePower(r.p, r.n, &p) || m->power.size() >= 4096 )
            return *why = "a power station record does not decode", false;
        m->power.push_back(p);
        return true;
    }
    case JoinRun::REC_CONSTRUCT:
    {
        JoinRun::Construct c;
        if ( !JoinRun::DecodeConstruct(r.p, r.n, &c) || m->builds.size() >= 1024 )
            return *why = "a construction record does not decode", false;
        m->builds.push_back(c);
        return true;
    }
    case JoinRun::REC_STATIONS:
        if ( !JoinRun::DecodeStations(r.p, r.n, &m->stations) )
            return *why = "the station list does not decode", false;
        return true;
    case JoinRun::REC_MESSAGE:
    {
        std::vector<uint8_t> b = yw_netAlignedCopy(r.p, r.n);
        const uint32_t id = ((const uamessage_base *)b.data())->msgID;
        if ( id == UAMSG_UPDATE )
            m->updates.push_back(b);
        else if ( id == UAMSG_SHAREDCMDS )
            m->cmds.push_back(b);
        else if ( id == UAMSG_SHARED && m->pools.empty() )
            m->pools = b;
        else
            return *why = fmt::sprintf("message %u is not one a mission state carries (or a second station message)", id), false;
        return true;
    }
    case JoinRun::REC_LOOSE:
    {
        JoinRun::Loose l;
        if ( !JoinRun::DecodeLoose(r.p, r.n, &l) || m->loose.size() >= 1024 )
            return *why = "a loose actor record does not decode", false;
        m->loose.push_back(l);
        return true;
    }
    case JoinRun::REC_ACTOR:
    {
        JoinRun::Actor a;
        if ( !JoinRun::DecodeActor(r.p, r.n, &a) || m->actors.size() >= 8 * 1024 + 1024 )
            return *why = "an actor record does not decode", false;
        m->actors.push_back(a);
        return true;
    }
    case JoinRun::REC_BEAM:
    {
        JoinRun::Beam b;
        if ( !JoinRun::DecodeBeam(r.p, r.n, &b) || m->beams.size() >= JoinRun::kMaxStations )
            return *why = "a beam record does not decode", false;
        m->beams.push_back(b);
        return true;
    }
    case JoinRun::REC_MISSILE:
    {
        JoinRun::Missile x;
        if ( !JoinRun::DecodeMissile(r.p, r.n, &x) || m->missiles.size() >= JoinRun::kMaxRecords )
            return *why = "a projectile record does not decode", false;
        m->missiles.push_back(x);
        return true;
    }
    case JoinRun::REC_SUPER:
    {
        JoinRun::Super su;
        if ( !JoinRun::DecodeSuper(r.p, r.n, &su) || m->supers.size() >= 256 )
            return *why = "a super item record does not decode", false;
        m->supers.push_back(su);
        return true;
    }
    case JoinRun::REC_WATERMARK:
        if ( !JoinRun::DecodeWatermark(r.p, r.n, &m->watermark) )
            return *why = "the build number record does not decode", false;
        return true;
    case JoinRun::REC_OCCUPANCY:
        m->occupancy.assign(r.p, r.p + r.n);
        return true;
    case JoinRun::REC_EXTENSION:
    {
        const uint16_t id = JoinRun::GetU16(r.p);
        if ( r.p[2] || r.p[3] )
            return *why = "an extension record with reserved bytes set", false;
        for ( const auto &e : m->exts )
            if ( e.first == id )
                return *why = fmt::sprintf("extension %u twice", id), false;
        m->exts.push_back(std::make_pair(id, std::vector<uint8_t>(r.p + 4, r.p + r.n)));
        return true;
    }
    default:
        return *why = fmt::sprintf("record type %d is not one this game takes", (int)r.type), false;
    }
}

bool yw_JoinRunValidate(NC_STACK_ypaworld *yw, JoinRunModel *m, std::string *why)
{
    const int W = yw->_mapSize.x, H = yw->_mapSize.y;
    const size_t cellsN = yw->_cells.size();
    auto inMap = [&](int x, int y) { return x >= 0 && y >= 0 && x < W && y < H; };
    // technology: known, on a sector that holds it in this mission as loaded here, each sector once, in order
    {
        std::set<int> seen;
        for ( const JoinRun::Tech &t : m->tech )
        {
            if ( !inMap(t.x, t.y) || t.upgrade >= yw->_techUpgrades.size() || !seen.insert(t.y * W + t.x).second )
                return *why = fmt::sprintf("technology %d at %d,%d is not this mission's (or twice)", (int)t.upgrade, t.x, t.y), false;
            if ( yw->_cells(t.x, t.y).PurposeType != cellArea::PT_TECHUPGRADE )
                return *why = fmt::sprintf("sector %d,%d holds no technology here", t.x, t.y), false;
        }
    }
    // sectors: exactly one per sector, in order, a model this mission knows, a sector type that is the model's own
    if ( m->cells.size() != cellsN )
        return *why = fmt::sprintf("%d sector records for %d sectors", (int)m->cells.size(), (int)cellsN), false;
    for ( size_t i = 0; i < cellsN; i++ )
    {
        const JoinRun::Cell &c = m->cells[i];
        if ( c.index != i )
            return *why = fmt::sprintf("sector record %d names sector %d", (int)i, (int)c.index), false;
        if ( c.typeId < 0 || (size_t)c.typeId >= 256 || c.sectorType != yw->_secTypeArray[c.typeId].SectorType )
            return *why = fmt::sprintf("sector %d: model %d with sector type %d does not fit this mission's data", (int)i, c.typeId,
                                       (int)c.sectorType), false;
        // a known building, or none; an unowned border sector may hold any number, as the mission's own map has it
        // (255 on the border of levels 44 and 54): no building is ever placed there, as in the level loader and in a
        // saved game's building map (src/save_safety.h BuildingCellOk)
        const int bx = (int)(i % W), by = (int)(i / W);
        const bool border = bx == 0 || by == 0 || bx == W - 1 || by == H - 1;
        if ( c.building != 0 && !SaveSafety::BuildingCellOk(c.building, c.owner, border, (int)yw->_buildProtos.size()) )
            return *why = fmt::sprintf("sector %d: building %d unknown", (int)i, (int)c.building), false;
        // (a sector under construction shows the building's layout while its nine health values stay: all nine are taken)
        if ( c.purpose == cellArea::PT_GATECLOSED || c.purpose == cellArea::PT_GATEOPENED )
            if ( c.purposeIndex < 0 || (size_t)c.purposeIndex >= yw->_levelInfo.Gates.size() )
                return *why = fmt::sprintf("sector %d: a gate this mission does not have", (int)i), false;
        if ( c.purpose == cellArea::PT_STOUDSON && (c.purposeIndex < 0 || (size_t)c.purposeIndex >= yw->_levelInfo.SuperItems.size()) )
            return *why = fmt::sprintf("sector %d: a super item this mission does not have", (int)i), false;
    }
    // power stations: on sectors whose purpose says so, each once
    {
        std::set<int> seen;
        for ( const JoinRun::Power &p : m->power )
            if ( !inMap(p.x, p.y) || m->cells[p.y * W + p.x].purpose != cellArea::PT_POWERSTATION || !seen.insert(p.y * W + p.x).second )
                return *why = fmt::sprintf("power station at %d,%d does not fit its sector", p.x, p.y), false;
        for ( const JoinRun::Cell &c : m->cells )
            if ( c.purpose == cellArea::PT_POWERSTATION && !seen.count(c.index) )
                return *why = fmt::sprintf("sector %d is a power station with no registry entry", (int)c.index), false;
    }
    // constructions: on sectors under construction, a known building, each once; every such sector has one
    {
        std::set<int> seen;
        for ( const JoinRun::Construct &b : m->builds )
            if ( !inMap(b.x, b.y) || b.building >= yw->_buildProtos.size() || m->cells[b.y * W + b.x].purpose != cellArea::PT_CONSTRUCTING ||
                 !seen.insert(b.y * W + b.x).second )
                return *why = fmt::sprintf("construction at %d,%d does not fit its sector", b.x, b.y), false;
        for ( const JoinRun::Cell &c : m->cells )
            if ( c.purpose == cellArea::PT_CONSTRUCTING && !seen.count(c.index) )
                return *why = fmt::sprintf("sector %d is under construction with no construction record", (int)c.index), false;
    }
    // stations: every listed one is here; exactly one full update each
    if ( m->stations.empty() )
        return *why = "no station list", false;
    for ( uint32_t st : m->stations )
        if ( !yw_JoinRunStationHere(yw, st) )
            return *why = fmt::sprintf("station %08x is not in this mission", st), false;
    if ( m->updates.size() != m->stations.size() )
        return *why = fmt::sprintf("%d trees for %d stations", (int)m->updates.size(), (int)m->stations.size()), false;
    std::set<uint32_t> ids(m->stations.begin(), m->stations.end());
    std::map<uint32_t, std::set<uint32_t>> treeOf;   // station -> its units
    std::set<uint32_t> treeStations;
    for ( const std::vector<uint8_t> &b : m->updates )
    {
        const NetMsgCheck::Verdict vd = NetMsgCheck::Check(b.data(), b.size(), MsgLayouts().data(), MsgLayouts().size());
        if ( vd.result != NetMsgCheck::OK || vd.size != b.size() )
            return *why = "a full update does not measure", false;
        if ( yw_netCheckFields(yw, b.data(), UAMSG_UPDATE, "mission state") != NetMsgCheck::OK )
            return *why = "a full update has a field out of range", false;
        const uamessage_update *u = yw_netAsUpdate(b);
        const NetUpdateCheck::Verdict uv = yw_netCheckUpdate(yw, u);
        if ( uv.result != NetUpdateCheck::OK )
            return *why = fmt::sprintf("a full update (station %08x, owner %d) refused at record %u (unit %08x): %s", u->data[0].gid,
                                       (int)u->owner, uv.at, uv.at < u->num ? u->data[uv.at].gid : 0u, NetUpdateCheck::Why(uv.result)), false;
        NC_STACK_ypabact *target = yw_netStationById(yw, u->data[0].gid);
        NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(target);
        if ( u->num < 2 || u->data[0].type != 1 || !std::count(m->stations.begin(), m->stations.end(), u->data[0].gid) || !robo ||
             robo->_owner != u->owner || robo->_vehicleID != u->data[0].vhclID || !treeStations.insert(u->data[0].gid).second )
            return *why = fmt::sprintf("the tree of station %08x does not fit a station here (or comes twice)", u->data[0].gid), false;
        std::set<int> mounts;
        std::set<uint32_t> &mine = treeOf[u->data[0].gid];
        for ( uint32_t r = 1; r + 1 < u->num; r++ )
        {
            const vhclUpdData &d = u->data[r];
            if ( d.type == 4 )
                return *why = "a projectile in a tree (a mission state carries them as records of their own)", false;
            if ( d.type == 5 )
            {
                if ( !d.pp[0] || (size_t)(d.pp[0] - 1) >= robo->GetGuns().size() || !mounts.insert(d.pp[0] - 1).second || d.pp[1] )
                    return *why = fmt::sprintf("station %08x: a gun with no mount of its own (mount %d)", robo->_gid, (int)d.pp[0] - 1), false;
                if ( robo->GetGuns()[d.pp[0] - 1].robo_gun_type != d.vhclID )
                    return *why = fmt::sprintf("station %08x: the gun on mount %d is prototype %d; this station places %d there", robo->_gid,
                                               (int)d.pp[0] - 1, (int)d.vhclID, (int)robo->GetGuns()[d.pp[0] - 1].robo_gun_type), false;
            }
            else if ( d.pp[0] || d.pp[1] )
                return *why = "spare bytes set on a unit that is not a station gun", false;
            if ( !d.gid || !ids.insert(d.gid).second )
                return *why = fmt::sprintf("unit id %08x is in two trees (or 0)", d.gid), false;
            mine.insert(d.gid);
        }
    }
    // command ids: of units of that station's tree, each unit exactly once
    {
        std::map<uint32_t, std::set<uint32_t>> named;
        for ( const std::vector<uint8_t> &b : m->cmds )
        {
            const NetMsgCheck::Verdict vd = NetMsgCheck::Check(b.data(), b.size(), MsgLayouts().data(), MsgLayouts().size());
            const uamessage_sharedCmds *c = (const uamessage_sharedCmds *)b.data();
            if ( vd.result != NetMsgCheck::OK || vd.size != b.size() || yw_netCheckFields(yw, b.data(), UAMSG_SHAREDCMDS, "mission state") != NetMsgCheck::OK ||
                 (int)c->level != g_netShared.level || !treeOf.count(c->station) )
                return *why = "command ids of another level or of a station without a tree", false;
            for ( int i = 0; i < c->count; i++ )
                if ( (c->pairs[i].id != c->station && !treeOf[c->station].count(c->pairs[i].id)) ||
                     !named[c->station].insert(c->pairs[i].id).second )
                    return *why = fmt::sprintf("command id of unit %08x, not in station %08x's tree (or twice)", c->pairs[i].id, c->station), false;
        }
        for ( const auto &kv : treeOf )
            if ( named[kv.first].size() != kv.second.size() + 1 || !named[kv.first].count(kv.first) )
                return *why = fmt::sprintf("station %08x: %d of %d units (the station included) have a command id", kv.first,
                                           (int)named[kv.first].size(), (int)kv.second.size() + 1), false;
    }
    // loose actors: known prototypes, ids nowhere else
    for ( const JoinRun::Loose &l : m->loose )
        if ( l.proto >= yw->_vhclProtos.size() || !ids.insert(l.id).second )
            return *why = fmt::sprintf("loose actor %08x does not fit (prototype %d, or its id elsewhere)", l.id, (int)l.proto), false;
    // actors: exactly one per tree or loose actor; targets name actors of the mission state or sectors of the map
    {
        std::set<uint32_t> seen;
        for ( const JoinRun::Actor &a : m->actors )
        {
            if ( !ids.count(a.id) || !seen.insert(a.id).second )
                return *why = fmt::sprintf("actor state of %08x, which is no actor of the mission state (or twice)", a.id), false;
            if ( (yw_netUnitTarget(a.primType) && a.primUnit && !ids.count(a.primUnit)) ||
                 (yw_netUnitTarget(a.secType) && a.secUnit && !ids.count(a.secUnit)) )
                return *why = fmt::sprintf("actor %08x targets a unit the mission state does not have", a.id), false;
            if ( (yw_netCellTarget(a.primType) && (a.primCell < 0 || (size_t)a.primCell >= cellsN)) ||
                 (yw_netCellTarget(a.secType) && (a.secCell < 0 || (size_t)a.secCell >= cellsN)) )
                return *why = fmt::sprintf("actor %08x targets a sector off the map", a.id), false;
            if ( !JoinRun::RememberedCmdsOk(a.primType, a.primCmd) )
                return *why = fmt::sprintf("actor %08x remembers target squad %u with a primary target of type %d", a.id, a.primCmd,
                                           (int)a.primType), false;
            // a route is its points: a looped one needs at least one, and a followed one's progress is within it
            if ( ((a.flags & BACT_STFLAG_WAYPOINTCCL) && a.wpCount == 0) ||
                 ((a.flags & BACT_STFLAG_WAYPOINT) && a.wpCount && (a.curWp < 0 || a.curWp > a.wpCount)) )
                return *why = fmt::sprintf("actor %08x: a route of %d points with progress %d and flags %x", a.id, (int)a.wpCount,
                                           (int)a.curWp, (unsigned)(a.flags & (BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL))), false;
        }
        if ( seen.size() != ids.size() )
            return *why = fmt::sprintf("%d actor states for %d actors", (int)seen.size(), (int)ids.size()), false;
    }
    // projectiles: ids nowhere else, carried and launched by actors of the mission state, known weapons, unit targets in it
    {
        std::set<uint32_t> seen;
        for ( const JoinRun::Missile &x : m->missiles )
        {
            if ( ids.count(x.id) || !seen.insert(x.id).second )
                return *why = fmt::sprintf("projectile %08x: its id is elsewhere in the mission state (or twice)", x.id), false;
            if ( !ids.count(x.carrier) || !ids.count(x.launcher) )
                return *why = fmt::sprintf("projectile %08x: carrier %08x or emitter %08x is no actor of the mission state", x.id,
                                           x.carrier, x.launcher), false;
            if ( x.status != BACT_STATUS_DEAD && x.proto >= yw->GetWeaponsProtos().size() )
                return *why = fmt::sprintf("projectile %08x: weapon %d is not in this mission", x.id, (int)x.proto), false;
            if ( x.tgtType == BACT_TGT_TYPE_UNIT && !ids.count(x.tgtUnit) )
                return *why = fmt::sprintf("projectile %08x targets a unit the mission state does not have", x.id), false;
        }
    }
    // beams of listed stations, once each; every super item once, in order
    {
        std::set<uint32_t> seen;
        for ( const JoinRun::Beam &b : m->beams )
            if ( !std::count(m->stations.begin(), m->stations.end(), b.station) || !seen.insert(b.station).second )
                return *why = fmt::sprintf("a beam of station %08x, not listed (or twice)", b.station), false;
    }
    if ( m->supers.size() != yw->_levelInfo.SuperItems.size() )
        return *why = fmt::sprintf("%d super item records for %d super items", (int)m->supers.size(), (int)yw->_levelInfo.SuperItems.size()), false;
    for ( size_t i = 0; i < m->supers.size(); i++ )
        if ( m->supers[i].index != i || (m->supers[i].state != 0 && yw->_levelInfo.SuperItems[i].Type == 0) )
            return *why = fmt::sprintf("super item record %d does not fit", (int)i), false;
    // the pools, the build numbers, the drivers
    if ( m->pools.size() != sizeof(uamessage_shared) )
        return *why = "no station pools", false;
    {
        const uamessage_shared *sh = (const uamessage_shared *)m->pools.data();
        if ( sh->kind != uamessage_shared::KIND_STATION || (int)sh->level != g_netShared.level || sh->value[1] <= 0 || sh->value[0] < 0 ||
             sh->value[2] < 0 || sh->value[3] < 0 )
            return *why = "the station pools do not fit", false;
    }
    for ( const auto &q : m->watermark.seqs )
        if ( (q.first & 0xff) >= W || (q.first >> 8) >= H )
            return *why = fmt::sprintf("a build number for sector index %d, off the map", (int)q.first), false;
    m->unitIds.assign(ids.begin(), ids.end());
    return true;
}

bool yw_JoinRunApply(NC_STACK_ypaworld *yw, const JoinRunModel &m, std::string *why)
{
    const int W = yw->_mapSize.x;
    g_joinRetired.clear();
    // 1. technology taken so far, in the order taken, without its news
    for ( const JoinRun::Tech &t : m.tech )
        yw->yw_ActivateWunderstein(&yw->_cells(t.x, t.y), t.upgrade, true);
    // 2. the sector layout and the power stations, then health and owners, then the power values (the sweep starts over)
    yw->_powerStations.clear();
    for ( size_t i = 0; i < m.cells.size(); i++ )
    {
        const JoinRun::Cell &r = m.cells[i];
        cellArea &c = yw->_cells(i);
        c.type_id = r.typeId;
        c.SectorType = r.sectorType;
        c.PurposeType = r.purpose;
        c.PurposeIndex = r.purposeIndex;
        yw->_lvlTypeMap(c.CellId) = (uint8_t)r.typeId;
        yw->_lvlBuildingsMap(c.CellId) = r.building;
    }
    for ( const JoinRun::Power &p : m.power )
    {
        cellArea &c = yw->_cells(p.x, p.y);
        TPowerStationInfo &ps = yw->_powerStations[c.Id];
        ps.CellId = c.CellId;
        ps.pCell = &c;
        ps.Power = p.power;
        ps.EffectivePower = p.effective;
    }
    yw->_inBuildProcess.clear();
    for ( const JoinRun::Construct &b : m.builds )
    {
        cellArea &c = yw->_cells(b.x, b.y);
        NC_STACK_ypaworld::TConstructInfo &ci = yw->_inBuildProcess[c.Id];
        ci.CellID = c.CellId;
        ci.Time = b.time;
        ci.EndTime = b.total;
        ci.Owner = b.owner;
        ci.BuildID = b.building;
    }
    for ( size_t i = 0; i < m.cells.size(); i++ )
    {
        const JoinRun::Cell &r = m.cells[i];
        cellArea &c = yw->_cells(i);
        int k = 0;
        for ( int yy = 0; yy < 3; yy++ )
            for ( int xx = 0; xx < 3; xx++ )
                c.buildings_health.At(xx, yy) = r.health[k++];
        if ( c.owner != r.owner )
        {
            if ( c.IsGamePlaySector() )
                yw->CellSetOwner(&c, r.owner);
            else
                c.owner = r.owner;
        }
        c.energy_power = r.power;
    }
    yw->ResetAccumMap();
    yw->_nextPSForUpdate = 0;
    // 3. the station trees (guns by mount), their command ids, the loose actors; a station the host no longer has goes
    for ( const std::vector<uint8_t> &b : m.updates )
    {
        std::vector<uint8_t> copy = b;
        uamessage_update *u = (uamessage_update *)copy.data();
        const bool shared = yw->_userRobo && u->data[0].gid == yw->_userRobo->_gid;
        if ( !yw_netRecvUpdate(yw, u, u->owner) )
            return *why = fmt::sprintf("the tree of station %08x could not be built whole", u->data[0].gid), false;
        {
            // every unit the tree names is in it now, under the parent its record's place names (a type-2 or station-gun
            // record: the station; a member: the record of type 2 or 5 before it). One that is elsewhere (the dead
            // cache, or under an object there) is put back and said so; one that is nowhere fails the join.
            NC_STACK_ypabact *st = yw_netStationById(yw, u->data[0].gid);
            if ( !st )
                return *why = fmt::sprintf("station %08x is not here after its tree was built", u->data[0].gid), false;
            std::map<uint32_t, std::pair<NC_STACK_ypabact *, const char *>> where;
            std::function<void(NC_STACK_ypabact *, const char *)> scan = [&](NC_STACK_ypabact *x, const char *place) {
                if ( !where.count(x->_gid) )
                    where[x->_gid] = std::make_pair(x, place);
                for ( NC_STACK_ypabact *k : x->_kidList )
                    scan(k, place);
            };
            for ( NC_STACK_ypabact *r : yw->_unitsList )
                scan(r, "the world");
            for ( NC_STACK_ypabact *d : yw->_deadCacheList )
                scan(d, "the dead cache");
            uint32_t parentGid = u->data[0].gid;
            for ( uint32_t r = 1; r + 1 < u->num; r++ )
            {
                const vhclUpdData &d = u->data[r];
                const uint32_t wantParent = d.type == 3 ? parentGid : u->data[0].gid;
                if ( d.type == 2 || d.type == 5 )
                    parentGid = d.gid;
                auto me = where.find(d.gid);
                auto par = where.find(wantParent);
                if ( me == where.end() || par == where.end() )
                    return *why = fmt::sprintf("station %08x: record %u (type %d, prototype %d, status %d) is nowhere after its tree "
                                               "was built", u->data[0].gid, r, (int)d.type, (int)d.vhclID, (int)d.status), false;
                NC_STACK_ypabact *x = me->second.first;
                // its energy as the host has it (a dying unit's state may set its own value, depending on the object the
                // dead-unit cache handed back)
                x->_energy = d.engy;
                if ( x->_parent != par->second.first || strcmp(me->second.second, "the world") )
                {
                    printf("[JOIN] guest: station %08x: record %u (type %d, prototype %d, status %d, flags %x) was in %s under %08x: "
                           "put back under %08x\n", u->data[0].gid, r, (int)d.type, (int)d.vhclID, (int)d.status, (unsigned)d.status_flg,
                           me->second.second, x->_parent ? x->_parent->_gid : 0, wantParent);
                    const bool cached = !strcmp(me->second.second, "the dead cache");
                    par->second.first->AddSubject(x);
                    if ( cached && x->_status_flg & BACT_STFLAG_NORENDER && (int)(x->_position.y) <= -49000 )
                    {
                        // it was put away (far below the map, not drawn): back at its place
                        x->_status_flg &= ~BACT_STFLAG_NORENDER;
                        bact_arg80 a;
                        a.pos = d.pos;
                        a.field_C = 2;
                        x->SetPosition(&a);
                    }
                    std::function<void(NC_STACK_ypabact *)> mark = [&](NC_STACK_ypabact *y) {
                        where[y->_gid].second = "the world";
                        for ( NC_STACK_ypabact *k : y->_kidList )
                            mark(k);
                    };
                    mark(x);
                }
            }
        }
        if ( shared )
        {
            // the station object stays (this computer's viewer): its place through the sector-aware path, its turn
            NC_STACK_ypabact *r = yw->_userRobo;
            bact_arg80 a;
            a.pos = u->data[0].pos;
            a.field_C = 2;
            r->SetPosition(&a);
            r->_rotation = mat3x3::Euler(vec3d(u->data[0].rot_x, u->data[0].rot_y, u->data[0].rot_z) * C_2PI_127);
        }
    }
    for ( const std::vector<uint8_t> &b : m.cmds )
        yw_netGuestApplyCmds(yw, (const uamessage_sharedCmds *)b.data(), true);
    for ( const JoinRun::Loose &l : m.loose )
    {
        ypaworld_arg146 nv;
        nv.pos = vec3d(l.pos[0], l.pos[1], l.pos[2]);
        nv.vehicle_id = l.proto;
        NC_STACK_ypabact *u = yw->ypaworld_func146(&nv);
        if ( !u )
            return *why = fmt::sprintf("loose actor %08x could not be made", l.id), false;
        vhclUpdData d;
        d.status = l.status;
        d.status_flg = l.flags;
        d.gid = l.id;
        d.engy = l.energy;
        d.rot_x = l.rot[0];
        d.rot_y = l.rot[1];
        d.rot_z = l.rot[2];
        yw->ypaworld_func134(u);   // out of the dead-unit cache before its state (see yw_netRecvUpdate)
        yw_netUpdDataVhcl(&d, u, l.owner, NULL);
    }
    yw_JoinRunKeepStations(yw, m.stations);
    // 4. the full id graph is in place: targets, routes, motion, phase ages (as durations on each actor's own clock)
    std::map<uint32_t, NC_STACK_ypabact *> byId;
    for ( NC_STACK_ypabact *u : yw->_unitsList )
    {
        if ( u->_bact_type == BACT_TYPES_ROBO )
        {
            std::vector<NC_STACK_ypabact *> t;
            yw_netTreeActors(u, &t);
            for ( NC_STACK_ypabact *x : t )
                byId[x->_gid] = x;
        }
        else if ( yw_netLooseActor(u) )
            byId[u->_gid] = u;
    }
    for ( const JoinRun::Actor &a : m.actors )
    {
        auto it = byId.find(a.id);
        if ( it == byId.end() )
        {
            // where it went (a unit made from a tree record and then gone from the tree says how)
            std::string where = "nowhere";
            for ( NC_STACK_ypabact *u : yw->_deadCacheList )
                if ( u->_gid == a.id )
                    where = fmt::sprintf("in the dead cache (status %d, flags %x, parent %08x)", (int)u->_status, u->_status_flg,
                                         u->_parent ? u->_parent->_gid : 0);
            std::function<void(NC_STACK_ypabact *, int)> look = [&](NC_STACK_ypabact *x, int depth) {
                if ( x->_gid == a.id )
                    where = fmt::sprintf("at depth %d (status %d, flags %x, parent %08x, class %d)", depth, (int)x->_status,
                                         x->_status_flg, x->_parent ? x->_parent->_gid : 0, (int)x->_bact_type);
                for ( NC_STACK_ypabact *k : x->_kidList )
                    look(k, depth + 1);
            };
            for ( NC_STACK_ypabact *r : yw->_unitsList )
                look(r, 0);
            return *why = fmt::sprintf("actor %08x is not in the world after its tree was built (%s)", a.id, where), false;
        }
        NC_STACK_ypabact *u = it->second;
        u->_aggr = a.aggr;
        // both directions of a unit target together: the old targets forget this attacker, the new ones register it
        // (a target's death clears exactly its registered attackers), with no order passed on to this actor's units
        if ( u->_primTtype == BACT_TGT_TYPE_UNIT && u->_primT.pbact )
            u->_primT.pbact->DeleteAttacker(u, 0);
        if ( u->_secndTtype == BACT_TGT_TYPE_UNIT && u->_secndT.pbact )
            u->_secndT.pbact->DeleteAttacker(u, 1);
        u->_primTtype = a.primType;
        u->_primT.pbact = NULL;
        if ( yw_netUnitTarget(a.primType) )
        {
            auto t = byId.find(a.primUnit);
            u->_primT.pbact = t != byId.end() ? t->second : NULL;
            u->_primTtype = u->_primT.pbact ? BACT_TGT_TYPE_UNIT : BACT_TGT_TYPE_NONE;
            if ( u->_primT.pbact )
                u->_primT.pbact->AddAttacker(u, 0);
        }
        else if ( yw_netCellTarget(a.primType) )
            u->_primT.pcell = &yw->_cells(a.primCell);
        u->_primTpos = vec3d(a.primPos[0], a.primPos[1], a.primPos[2]);
        u->_secndTtype = a.secType;
        u->_secndT.pbact = NULL;
        if ( yw_netUnitTarget(a.secType) )
        {
            auto t = byId.find(a.secUnit);
            u->_secndT.pbact = t != byId.end() ? t->second : NULL;
            u->_secndTtype = u->_secndT.pbact ? BACT_TGT_TYPE_UNIT : BACT_TGT_TYPE_NONE;
            if ( u->_secndT.pbact )
                u->_secndT.pbact->AddAttacker(u, 1);
        }
        else if ( yw_netCellTarget(a.secType) )
            u->_secndT.pcell = &yw->_cells(a.secCell);
        u->_sencdTpos = vec3d(a.secPos[0], a.secPos[1], a.secPos[2]);
        u->_primT_cmdID = a.primCmd;
        u->_secndT_cmdID = a.secCmd;
        u->_waypoints_count = a.wpCount;
        for ( int w = 0; w < a.wpCount; w++ )
            u->_waypoints[w] = vec3d(a.wp[w][0], a.wp[w][1], a.wp[w][2]);
        u->_current_waypoint = a.curWp;
        const int routeBits = BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL;
        u->_status_flg = (u->_status_flg & ~routeBits) | ((int)a.flags & routeBits);
        u->_fly_dir = vec3d(a.flyDir[0], a.flyDir[1], a.flyDir[2]);
        u->_fly_dir_length = a.flyLen;
        if ( a.deadAge >= 0 )
            u->_dead_time = u->_clock - a.deadAge;
        if ( a.beamAge >= 0 )
        {
            u->_beam_time = u->_clock - a.beamAge;
            if ( !u->_beam_time )
                u->_beam_time = -1;   // (0 means "none")
        }
        else
            u->_beam_time = 0;
        u->_scale_time = a.scaleTime;
        u->_scale_duration = a.scaleDuration;
        u->_scale_pos = a.scalePos;
        u->_scale_start = a.scaleStart;
        u->_scale_speed = a.scaleSpeed;
        u->_scale_accel = a.scaleAccel;
        if ( a.energyMax > 0 )
            u->_energy_max = a.energyMax;
        u->_scale_delay = a.scaleDelay;
        u->_vp_extra_mode = 0;   // (a guest's presentation mode: a beaming station gets 2 from its beam record below)
    }
    // 4b. projectiles in flight on their carriers (an exploding one is retired: a later message about it asks for nothing)
    for ( const JoinRun::Missile &x : m.missiles )
    {
        if ( x.status == BACT_STATUS_DEAD )
        {
            g_joinRetired.insert(x.id);
            continue;
        }
        NC_STACK_ypabact *carrier = byId.count(x.carrier) ? byId[x.carrier] : NULL;
        NC_STACK_ypabact *launcher = byId.count(x.launcher) ? byId[x.launcher] : NULL;
        if ( !carrier || !launcher )
            return *why = fmt::sprintf("projectile %08x: its carrier or emitter is not in the world", x.id), false;
        ypaworld_arg146 a;
        a.vehicle_id = x.proto;
        a.pos = vec3d(x.pos[0], x.pos[1], x.pos[2]);
        NC_STACK_ypamissile *w = yw->ypaworld_func147(&a);
        if ( !w )
            return *why = fmt::sprintf("projectile %08x (weapon %d) could not be made", x.id, (int)x.proto), false;
        w->_gid = x.id;
        w->_owner = x.owner;
        w->SetLauncherBact(launcher);
        w->_host_station = carrier->_host_station;
        w->_kidRef.Detach();
        w->_parent = NULL;
        carrier->_missiles_list.push_back(w);
        w->_fly_dir = vec3d(x.dir[0], x.dir[1], x.dir[2]);
        w->_fly_dir_length = x.speed;
        w->_rotation = mat3x3(x.rot[0], x.rot[1], x.rot[2], x.rot[3], x.rot[4], x.rot[5], x.rot[6], x.rot[7], x.rot[8]);
        w->_energy = x.energy;
        w->SetLifeTime(x.life);
        w->SetDriveTime(x.drive);
        w->SetDelay(x.delay);
        w->SetFlagsRaw(x.flags);
        w->SetStartHeight(x.startHeight);
        w->SetMissileType(x.type);
        w->_airconst = x.drag;
        w->_airconst_static = x.dragStatic;
        if ( x.tgtType == BACT_TGT_TYPE_UNIT || x.tgtType == BACT_TGT_TYPE_CELL )
        {
            // through the engine's own target path: a unit target registers this projectile as its attacker
            setTarget_msg t;
            t.priority = 0;
            t.tgt_type = x.tgtType;
            t.tgt_pos = vec3d(x.tgtPos[0], x.tgtPos[1], x.tgtPos[2]);
            t.tgt.pbact = x.tgtType == BACT_TGT_TYPE_UNIT ? byId[x.tgtUnit] : NULL;
            w->SetTarget(&t);
            if ( x.tgtType == BACT_TGT_TYPE_CELL )
                w->_primTpos.y = x.tgtPos[1];
        }
        else
        {
            w->_primTtype = x.tgtType;
            w->_primTpos = vec3d(x.tgtPos[0], x.tgtPos[1], x.tgtPos[2]);
        }
        w->_target_dir = vec3d(x.tgtDir[0], x.tgtDir[1], x.tgtDir[2]);
    }
    // 5. station beams (destination, time left, effect phase), super items (phase, owner, countdown, ages, radius)
    for ( const JoinRun::Beam &b : m.beams )
        if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw_netStationById(yw, b.station)) )
        {
            r->_roboBeamPos = vec3d(b.pos[0], b.pos[1], b.pos[2]);
            r->_roboBeamTimePre = b.left;
            r->_roboBeamFXTime = b.fx;
            r->_vp_extra_mode = 2;
            // the two effect slots as the host shows them (the phase counts towards their next toggle)
            r->_vp_extra[0].pos = r->_position;
            r->_vp_extra[0].rotate = r->_rotation;
            r->_vp_extra[0].scale = 1.25;
            r->_vp_extra[0].SetVP(r->_vp_genesis);
            r->_vp_extra[0].flags = b.slotFrom;
            r->_vp_extra[1].pos = r->_roboBeamPos;
            r->_vp_extra[1].rotate = r->_rotation;
            r->_vp_extra[1].SetVP(r->_vp_genesis);
            r->_vp_extra[1].flags = b.slotTo;
        }
    for ( size_t i = 0; i < m.supers.size(); i++ )
    {
        const JoinRun::Super &su = m.supers[i];
        TMapSuperItem &it = yw->_levelInfo.SuperItems[i];
        it.State = su.state;
        it.ActivateOwner = su.owner;
        it.CountDown = su.countDown;
        it.LastTenSec = su.lastTen;
        it.LastSec = su.lastSec;
        it.ActiveTime = su.activeAge >= 0 ? (int32_t)yw->_timeStamp - su.activeAge : 0;
        it.TriggerTime = su.triggerAge >= 0 ? (int32_t)yw->_timeStamp - su.triggerAge : 0;
        if ( su.triggerAge >= 0 && !it.TriggerTime )
            it.TriggerTime = -1;
        it.CurrentRadius = su.radius;
        it.LastRadius = su.lastRadius;
    }
    // 6. the shared station's pools
    yw_netGuestSharedWorld(yw, (const uamessage_shared *)m.pools.data());
    (void)W;
    if ( yw->_userRobo )
        yw_netSquadPrint(yw->_userRobo, "mission state in place, guest");
    yw_netTestProtoLine(yw, "guest after the mission state");
    return true;
}

bool yw_JoinRunRetired(uint32_t id)
{
    return g_netShared.Guest() && g_joinRetired.count(id);
}

void yw_JoinRunForget()
{
    g_joinRetired.clear();
}

bool yw_JoinRunStationHere(NC_STACK_ypaworld *yw, uint32_t gid)
{
    NC_STACK_ypabact *r = yw_netStationById(yw, gid);
    return r && r->_owner > 0 && r->_owner < 8;
}

void yw_JoinRunKeepStations(NC_STACK_ypaworld *yw, const std::vector<uint32_t> &stations)
{
    std::vector<NC_STACK_ypabact *> gone;
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
        if ( robo->_bact_type == BACT_TYPES_ROBO && robo != yw->_userRobo &&
             std::find(stations.begin(), stations.end(), robo->_gid) == stations.end() )
            gone.push_back(robo);
    for ( NC_STACK_ypabact *robo : gone )
    {
        printf("[JOIN] guest: station %08x (owner %d) is gone on the host: removed here\n", robo->_gid, (int)robo->_owner);
        yw->NetRemove(robo);
    }
}

#ifdef UA_TEST_HOOKS
// the world by category, as both sides compare it after a join (src/join_run_net.h): every row of the coverage
void yw_JoinRunCategories(NC_STACK_ypaworld *yw, std::vector<std::pair<std::string, uint32_t>> *out)
{
    out->clear();
    uint32_t h = 2166136261u;
    auto mix = [&h](uint32_t v) { for ( int i = 0; i < 4; i++ ) h = (h ^ ((v >> (8 * i)) & 0xff)) * 16777619u; };
    auto put = [&](const char *name) { out->push_back(std::make_pair(std::string(name), h)); h = 2166136261u; };
    // places travel as 32-bit floats: both sides round the value as it travels (a host's double just below a half unit
    // and the joiner's float of it then round alike)
    auto nearest = [](double v) { return (uint32_t)(int32_t)lround((double)(float)v); };
    auto nearest100 = [](double v) { return (uint32_t)(int32_t)lround((double)(float)v * 100.0); };
    // sectors
    for ( cellArea &c : yw->_cells )
        mix(c.owner);
    put("sector owners");
    for ( cellArea &c : yw->_cells )
        for ( int yy = 0; yy < 3; yy++ )
            for ( int xx = 0; xx < 3; xx++ )
                mix((uint32_t)std::max<int>(0, std::min<int>(255, c.buildings_health.At(xx, yy))));
    put("sector health");
    for ( cellArea &c : yw->_cells )
    {
        mix((uint32_t)c.type_id);
        mix(c.SectorType);
        mix(c.PurposeType);
        mix((uint32_t)c.PurposeIndex);
        mix(yw->_lvlBuildingsMap(c.CellId));
    }
    put("sector layout, buildings, gates");
    for ( cellArea &c : yw->_cells )
        mix((uint32_t)c.energy_power);
    put("sector power");
    for ( const auto &kv : yw->_powerStations )
    {
        mix((uint32_t)kv.first);
        mix((uint32_t)kv.second.Power);
        mix((uint32_t)kv.second.EffectivePower);
    }
    put("power stations");
    for ( const auto &kv : yw->_inBuildProcess )
    {
        mix((uint32_t)kv.first);
        mix(kv.second.BuildID);
        mix((uint32_t)kv.second.Owner);
        mix((uint32_t)(kv.second.Time / 100));
        mix((uint32_t)kv.second.EndTime);
    }
    put("constructions");
    for ( size_t i = 0; i < 65536 && i < (size_t)(yw->_mapSize.y * 256); i++ )
        if ( const uint16_t q = SharedPlay::BuildSeqOf((uint32_t)i) )
        {
            mix((uint32_t)i);
            mix(q);
        }
    put("build numbers");
    // actors: stations alive, every tree and loose actor (projectiles apart)
    std::vector<NC_STACK_ypabact *> robos, all;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
        if ( yw_netBaselineStation(r) )
            robos.push_back(r);
    std::sort(robos.begin(), robos.end(), [](NC_STACK_ypabact *a, NC_STACK_ypabact *b) { return a->_gid < b->_gid; });
    for ( NC_STACK_ypabact *r : robos )
    {
        mix(r->_gid);
        mix(r->_owner);
        yw_netTreeActors(r, &all);
    }
    put("stations alive");
    for ( NC_STACK_ypabact *u : yw->_unitsList )
        if ( yw_netLooseActor(u) )
            all.push_back(u);
    std::sort(all.begin(), all.end(), [](NC_STACK_ypabact *a, NC_STACK_ypabact *b) { return a->_gid < b->_gid; });
    for ( NC_STACK_ypabact *u : all )
    {
        mix(u->_gid);
        mix(u->_parent ? u->_parent->_gid : 0);
        mix(u->_vehicleID);
        mix(u->_owner);
    }
    put("actor ids, owners and parents");
    for ( NC_STACK_ypabact *u : all )
    {
        mix((uint32_t)u->_energy);
        mix((uint32_t)u->_energy_max);
    }
    put("actor energy and maximum");
    for ( NC_STACK_ypabact *u : all )
    {
        mix(u->_status);
        mix((uint32_t)u->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2 | BACT_STFLAG_LAND | BACT_STFLAG_FIRE));
    }
    put("actor status and death");
    for ( NC_STACK_ypabact *u : all )
        mix(u->_commandID);
    put("squads (command ids)");
    for ( NC_STACK_ypabact *u : all )
    {
        const bool gun = yw_netIsRoboGun(u);
        if ( gun )
            continue;   // (a station gun's place follows its station on the station's next frame)
        mix(nearest(u->_position.x));
        mix(nearest(u->_position.z));
    }
    put("actor places");
    for ( NC_STACK_ypabact *u : all )
    {
        mix(u->_primTtype);
        mix(yw_netUnitTarget(u->_primTtype) && u->_primT.pbact ? u->_primT.pbact->_gid : 0);
        mix(yw_netCellTarget(u->_primTtype) ? (uint32_t)yw_netCellOf(yw, u->_primT.pcell) : 0);
        mix(u->_secndTtype);
        mix(yw_netUnitTarget(u->_secndTtype) && u->_secndT.pbact ? u->_secndT.pbact->_gid : 0);
        mix(nearest(u->_primTpos.x));
        mix(nearest(u->_primTpos.z));
    }
    put("targets");
    for ( NC_STACK_ypabact *u : all )
        mix(u->_aggr);
    put("aggression");
    for ( NC_STACK_ypabact *u : all )
    {
        mix((uint32_t)u->_waypoints_count);
        mix((uint32_t)u->_current_waypoint);
        mix((uint32_t)u->_status_flg & (BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL));
        for ( int w = 0; w < u->_waypoints_count && w < 32; w++ )
        {
            mix(nearest(u->_waypoints[w].x));
            mix(nearest(u->_waypoints[w].z));
        }
    }
    put("routes and progress");
    for ( NC_STACK_ypabact *u : all )
    {
        mix(nearest100(u->_fly_dir.x));
        mix(nearest100(u->_fly_dir.z));
        mix(nearest(u->_fly_dir_length));
    }
    put("motion");
    for ( NC_STACK_ypabact *u : all )
    {
        mix((u->_status_flg & BACT_STFLAG_DEATH1) ? (uint32_t)((u->_clock - u->_dead_time) / 100) : 0xffffffffu);
        mix(u->_beam_time ? (uint32_t)((u->_clock - u->_beam_time) / 100) : 0xffffffffu);
        mix((uint32_t)(u->_scale_time / 100));
        mix((uint32_t)(u->_scale_delay / 100));
        // (the presentation mode is a guest's own: the host's is 0 while a guest shows a beam with 2; the beam itself is
        // compared under "station beams")
    }
    put("phases (dying, creating, beaming)");
    for ( NC_STACK_ypabact *r : robos )
        for ( NC_STACK_ypabact *k : r->_kidList )
            if ( yw_netIsRoboGun(k) )
            {
                const int mount = static_cast<NC_STACK_ypagun *>(k)->_roboMount;
                mix(r->_gid);
                mix((uint32_t)mount);
                mix(k->_gid);
                mix(k->_status);
                // the mount carries it (a live gun) or not (a dying one, which stays where it is)
                NC_STACK_yparobo *rb = dynamic_cast<NC_STACK_yparobo *>(r);
                const bool carried = rb && mount >= 0 && (size_t)mount < rb->GetGuns().size() && rb->GetGuns()[mount].gun_obj == k;
                mix(carried ? 1u : 0u);
                if ( !carried )
                {
                    mix(nearest(k->_position.x));
                    mix(nearest(k->_position.y));
                    mix(nearest(k->_position.z));
                    mix(k->_pSector ? (uint32_t)yw_netCellOf(yw, k->_pSector) : 0xffffffffu);
                }
            }
    put("station guns by mount");
    {
        // projectiles in flight (an exploding one is the host's alone), by id
        std::vector<std::pair<uint32_t, std::pair<NC_STACK_ypabact *, NC_STACK_ypamissile *>>> ms;
        for ( NC_STACK_ypabact *u : all )
            for ( NC_STACK_ypamissile *w : u->_missiles_list )
                if ( w->_status != BACT_STATUS_DEAD )
                    ms.push_back(std::make_pair(w->_gid, std::make_pair(u, w)));
        std::sort(ms.begin(), ms.end(), [](const decltype(ms)::value_type &a, const decltype(ms)::value_type &b) { return a.first < b.first; });
        for ( const auto &e : ms )
        {
            NC_STACK_ypamissile *w = e.second.second;
            mix(w->_gid);
            mix(e.second.first->_gid);
            mix(w->GetLauncherBact() ? w->GetLauncherBact()->_gid : 0);
            mix(w->_vehicleID);
            mix(w->_owner);
            mix(w->_primTtype);
            mix(w->_primTtype == BACT_TGT_TYPE_UNIT && w->_primT.pbact ? w->_primT.pbact->_gid : 0);
            mix((uint32_t)(w->GetLifeTime() / 20));
            mix(nearest(w->_position.x));
            mix(nearest(w->_position.z));
        }
        mix((uint32_t)ms.size());
    }
    put("projectiles");
    for ( NC_STACK_ypabact *r : robos )
        if ( NC_STACK_yparobo *rb = dynamic_cast<NC_STACK_yparobo *>(r) )
        {
            mix(r->_gid);
            mix((uint32_t)(rb->_roboBeamTimePre / 20));
            mix(rb->_roboBeamTimePre > 0 ? (uint32_t)(rb->_vp_extra[0].flags & 3) | ((uint32_t)(rb->_vp_extra[1].flags & 3) << 2) : 0);
            mix(rb->_roboBeamTimePre > 0 ? nearest(rb->_roboBeamPos.x) : 0);
            mix(rb->_roboBeamTimePre > 0 ? nearest(rb->_roboBeamPos.z) : 0);
        }
    put("station beams");
    for ( const TMapSuperItem &it : yw->_levelInfo.SuperItems )
    {
        mix((uint32_t)it.State);
        mix(it.ActivateOwner);
        mix((uint32_t)(it.CountDown / 20));
        mix(it.State ? (uint32_t)((((int)yw->_timeStamp + JoinRunNet::MissionTimeOrigin()) - (it.ActiveTime + JoinRunNet::MissionTimeOrigin())) / 20) : 0);
        mix((uint32_t)(it.CurrentRadius / 10));
    }
    put("super items");
    if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo) )
    {
        mix((uint32_t)r->_energy);
        mix((uint32_t)r->_energy_max);
        mix((uint32_t)r->getROBO_battVehicle());
        mix((uint32_t)r->getROBO_battBeam());
        mix((uint32_t)r->getROBO_fillMode());
    }
    put("station pools");
    for ( const auto &v : yw->_vhclProtos )
        mix(v.disable_enable_bitmask);
    for ( const auto &b : yw->_buildProtos )
        mix(b.EnableMask);
    for ( cellArea &c : yw->_cells )
        mix(c.PurposeType == cellArea::PT_TECHDEACTIVE ? 1u : 0u);
    put("technology taken and build rights");
    {
        uint32_t rev = 0;
        for ( NC_STACK_ypabact *u : all )
            rev = std::max(rev, g_netShared.Host() ? SharedPlay::CurrentReorderRev() : SharedPlay::PlacementOf(u->_gid));
        mix(rev);
    }
    put("regroup revision");
    {
        const SharedPlay::Occupancy o = SharedPlay::Drivers();
        for ( int i = 0; i < o.count; i++ )
        {
            mix(o.who[i].seat);
            mix(o.who[i].unit);
        }
    }
    put("drivers");
    mix(CoopFlowNet::PauseRevision());
    mix(CoopFlowNet::Held() ? 1 : 0);
    put("pause");
    mix((uint32_t)(((int)yw->_timeStamp + JoinRunNet::MissionTimeOrigin()) / 100));
    put("mission time");
}

// every tree and loose actor's targets, by id (both sides print them where "targets" differs)
void yw_JoinRunTargetRows(NC_STACK_ypaworld *yw, std::vector<JoinRunTargetRow> *out)
{
    out->clear();
    std::vector<NC_STACK_ypabact *> all;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
        if ( yw_netBaselineStation(r) )
            yw_netTreeActors(r, &all);
    for ( NC_STACK_ypabact *u : yw->_unitsList )
        if ( yw_netLooseActor(u) )
            all.push_back(u);
    std::sort(all.begin(), all.end(), [](NC_STACK_ypabact *a, NC_STACK_ypabact *b) { return a->_gid < b->_gid; });
    for ( NC_STACK_ypabact *u : all )
    {
        JoinRunTargetRow t;
        t.id = u->_gid;
        t.primType = (uint8_t)u->_primTtype;
        t.secType = (uint8_t)u->_secndTtype;
        t.primUnit = yw_netUnitTarget(u->_primTtype) && u->_primT.pbact ? u->_primT.pbact->_gid
                   : yw_netCellTarget(u->_primTtype) ? (uint32_t)yw_netCellOf(yw, u->_primT.pcell) : 0;
        t.secUnit = yw_netUnitTarget(u->_secndTtype) && u->_secndT.pbact ? u->_secndT.pbact->_gid : 0;
        t.x = (int32_t)lround((double)(float)u->_primTpos.x);
        t.z = (int32_t)lround((double)(float)u->_primTpos.z);
        out->push_back(t);
    }
}
#else
void yw_JoinRunCategories(NC_STACK_ypaworld *, std::vector<std::pair<std::string, uint32_t>> *out)
{
    out->clear();
}
void yw_JoinRunTargetRows(NC_STACK_ypaworld *, std::vector<JoinRunTargetRow> *out)
{
    out->clear();
}
#endif
