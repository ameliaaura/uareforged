// Orders from a shared-station guest (remote_orders.h): capture on the guest, checks and execution on the host, the
// answer back on the guest. Nothing runs until the network side binds a sink (or the test loopback does).
#include "remote_orders.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>

#include "coop_targets.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "order_queue.h"
#include "shared_play.h"
#include "station_flight_game.h"
#include "relations.h"
#include "route_queue.h"
#include "utils.h"
#include "yw.h"
#include "yw_internal.h"
#include "yparobo.h"
#include "ypagun.h"
#include "world/tools.h"

extern bzd bzda;   // yw_game_ui.cpp: the bottom bar (its create / add mode)

namespace RemoteOrders
{
static_assert(World::CVSectorLength == 1200.0f, "Check() measures sectors of 1200");
namespace
{
// the guest
SendFn s_send = nullptr;
void *s_sendCtx = nullptr;
uint32_t s_seq = 0;                       // this guest's last order number
std::map<uint32_t, uint8_t> s_outstanding; // sent orders awaiting their result: seq -> action
const size_t OUTSTANDING_MAX = 256;

// the host
ReplyFn s_reply = nullptr;
void *s_replyCtx = nullptr;
struct Pending
{
    int seat;
    Order o;
};
std::deque<Pending> s_inbox;              // arrival order, all seats
int s_inboxOf[MAX_SEAT + 1] = {};
const int INBOX_PER_SEAT = 16;            // a seat with this many orders waiting gets "too many orders"
const int RUN_PER_FRAME = 16;
const int RUN_PER_SEAT = 6;              // one seat's share of a frame (three guests: 18 > 16, every seat gets a turn)
RateGate s_rate;
Claims s_claims;
LogGate s_badOrderLog[MAX_SEAT + 1];      // malformed records per seat: one line per 10 s, the rest counted
// "too many orders" answers per seat: 2 at once, one more per 500 ms; the refusals past that get no answer (the
// guest's own throttle shows one line for a burst anyway) and are counted into one line per 10 s
RateGate s_tooManyReplies(2, 500);
LogGate s_tooManyLog[MAX_SEAT + 1];
int s_now = 0;                            // the host's game time at its last order point (records arrive between frames)
int s_lastLocalLine = INT_MIN;            // GuestRefusesLocal: one line per 2 s
int s_lastShown[WHY_COUNT];               // the guest's refusal lines: each reason at most once per 2 s
bool s_lastShownInit = false;
// the guest's diagnostics for results it drops (malformed, duplicate, for no order of ours): one line per 10 s
LogGate s_badResultLog;
NewSquadWait s_wait;                      // the guest's New Squad in flight (remote_orders.h)

int g_loopMode = 0;                       // 1 = same frame, same player; 2 = results 30 frames late, host as remote
#ifdef UA_TEST_HOOKS
bool g_loopback = false;                  // UA_TEST_HOOKS loopback: guest and host are this same player
NC_STACK_ypaworld *s_yw = nullptr;        // the loopback's world (its reply needs one)
#endif

bool Alive(const NC_STACK_ypabact *u)
{
    return u && u->_status != BACT_STATUS_DEAD && !(u->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2));
}

NC_STACK_ypabact *UnitById(NC_STACK_ypaworld *yw, uint32_t gid)
{
    if ( !gid )
        return nullptr;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        if ( r->_gid == gid )
            return r;
        for ( NC_STACK_ypabact *c : r->_kidList )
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

// the shared station's own squad: a squad leader directly under it, made by it, alive (what the squad list offers)
NC_STACK_ypabact *SquadOf(NC_STACK_yparobo *robo, uint32_t gid)
{
    if ( !gid )
        return nullptr;
    for ( NC_STACK_ypabact *c : robo->_kidList )
        if ( c->_gid == gid )
            return (c->_bact_type != BACT_TYPES_GUN && Alive(c) && c->_owner == robo->_owner && c->_parent == robo &&
                    c->_host_station == robo) ? c : nullptr;
    return nullptr;
}

bool SectorOk(NC_STACK_ypaworld *yw, int x, int y)
{
    return x >= 0 && y >= 0 && yw->IsGamePlaySector(Common::Point(x, y));
}

std::string Adv(int id) { return Locale::Text::Advanced(id); }

void Line(NC_STACK_ypaworld *yw, const std::string &text)
{
    if ( !yw || text.empty() )
        return;
    yw_arg159 msg;
    msg.unit = nullptr;
    msg.Priority = 60;
    msg.MsgID = 0;    // text only: no voice
    msg.txt = text;
    yw->ypaworld_func159(&msg);
}

int ReasonText(uint8_t why)
{
    switch ( why )
    {
    case WHY_ENERGY: return Locale::ADV_RORD_ENERGY;
    case WHY_SQUAD: return Locale::ADV_RORD_SQUAD;
    case WHY_TARGET: return Locale::ADV_RORD_TARGET;
    case WHY_NOT_ALLOWED: return Locale::ADV_RORD_NOT_ALLOWED;
    case WHY_TOO_MANY: return Locale::ADV_RORD_TOO_MANY;
    case WHY_BLOCKED: return Locale::ADV_RORD_BLOCKED;
    case WHY_TYPE: return Locale::ADV_RORD_TYPE;
    case WHY_NO_STATION: return Locale::ADV_RORD_NO_STATION;
    case WHY_UNIT_LIMIT: return Locale::ADV_RORD_UNIT_LIMIT;
    case WHY_PLACE: return Locale::ADV_CTRL_PLACE;
    case WHY_BUSY: return Locale::ADV_CTRL_BUSY;
    case WHY_UNSEEN: return Locale::ADV_CTRL_UNSEEN;
    case WHY_FORBIDDEN: return Locale::ADV_CTRL_FORBIDDEN;
    case WHY_NO_LEADER: return Locale::ADV_CTRL_NO_LEADER;
    case WHY_ROUTE: return Locale::ADV_RORD_ROUTE;
    case WHY_FLY_STALE: return Locale::ADV_STN_WHY_STALE;
    case WHY_FLY_CLOSE: return Locale::ADV_STN_WHY_CLOSE;
    case WHY_FLY_SITE: return Locale::ADV_STN_WHY_SITE;
    default: return -1;
    }
}

void Reply(int seat, const Order &o, uint8_t why, uint32_t made, int now)
{
    Result r;
    r.action = o.action;
    r.why = why;
    r.seq = o.seq;
    r.made = (o.action == ACT_NEW_SQUAD && why == WHY_OK) ? made : 0;
    printf("[RORD] t=%d seat %d seq %u %s%s -> %s%s\n", now, seat, o.seq, ActionName(o.action),
           o.squad ? fmt::sprintf(" squad %u", o.squad).c_str() : "", WhyName(why),
           r.made ? fmt::sprintf(" (leader %u)", r.made).c_str() : "");
    fflush(stdout);
    std::vector<uint8_t> b;
    if ( s_reply && EncodeResult(r, &b) )
        s_reply(seat, b.data(), b.size(), s_replyCtx);
}

// "too many orders": answered within the per-seat answer budget, otherwise only counted (one line per 10 s)
void RefuseTooMany(int seat, const Order &o, int now)
{
    if ( s_tooManyReplies.Take(seat, now) )
    {
        Reply(seat, o, WHY_TOO_MANY, 0, now);
        return;
    }
    long held = 0;
    if ( s_tooManyLog[seat].Allow(now, &held) )
    {
        printf("[RORD] t=%d seat %d: orders refused as too many without an answer (%ld more since the last line)\n", now,
               seat, held + 1);
        fflush(stdout);
    }
}

std::vector<uint32_t> KidIds(const NC_STACK_ypabact *u)
{
    std::vector<uint32_t> v;
    for ( NC_STACK_ypabact *k : u->_kidList )
        v.push_back(k->_gid);
    return v;
}

// the viewer's largest distance from the station's centre: its own viewer offset, or a station gun the player sits in
// (creation works from the station's view and from its guns, sub_4C3A54)
double ViewerOffsetMax(NC_STACK_yparobo *robo)
{
    double off = robo->getBACT_extraViewer() ? robo->_viewer_position.length() : 0.0;
    for ( NC_STACK_ypabact *k : robo->_kidList )
    {
        if ( k->_bact_type != BACT_TYPES_GUN || !Alive(k) )
            continue;
        NC_STACK_ypagun *gun = dynamic_cast<NC_STACK_ypagun *>(k);
        if ( !gun || !gun->IsRoboGun() )
            continue;
        const double d = (k->_position - robo->_position).length() + (k->getBACT_extraViewer() ? k->_viewer_position.length() : 0.0);
        off = std::max(off, d);
    }
    return off;
}

// the topmost surface (ground or building) at x, z: the first hit straight down from far above (the collision the
// creation search uses); false off the map
bool TopSurface(NC_STACK_ypaworld *yw, double x, double z, double *y)
{
    ypaworld_arg136 down;
    down.stPos = vec3d(x, -50000.0, z);   // y grows downwards: from far above the map
    down.vect = vec3d(0.0, 100000.0, 0.0);
    down.flags = 0;
    yw->ypaworld_func149(&down);
    if ( down.isect )
        *y = down.isectPos.y;
    return down.isect;
}

// the ground at x, z without buildings: a sector's floor is flat at its height, the 300-wide strips between sectors
// slope between the sectors they touch; the highest of those floors (y grows downwards: the smallest)
bool TerrainHigh(NC_STACK_ypaworld *yw, double x, double z, double *y)
{
    const int dx = (int)std::floor((x + 150.0) / 300.0), dz = (int)std::floor((-z + 150.0) / 300.0);
    std::vector<Common::Point> cells;
    const int sx = dx / 4, sz = dz / 4;
    if ( dx % 4 && dz % 4 )
        cells.push_back(Common::Point(sx, sz));
    else
        for ( int stepZ = (dz % 4 ? 0 : -1); stepZ <= 0; stepZ++ )
            for ( int stepX = (dx % 4 ? 0 : -1); stepX <= 0; stepX++ )
                cells.push_back(Common::Point(sx + stepX, sz + stepZ));
    bool any = false;
    for ( const Common::Point &c : cells )
    {
        if ( c.x < 0 || c.y < 0 || c.x >= yw->_mapSize.x || c.y >= yw->_mapSize.y )
            continue;
        const double h = yw->SectorAt(c.x, c.y).height;
        *y = any ? std::min(*y, h) : h;
        any = true;
    }
    return any;
}

// the place in the host's world now (SpotPlan, remote_orders.h); madeY = the height to make the vehicle at
int SpotAt(NC_STACK_ypaworld *yw, const vec3d &at, double radius, double *madeY)
{
    double top, ground;
    *madeY = at.y;
    if ( !TopSurface(yw, at.x, at.z, &top) )
        return SPOT_OPEN;    // nothing of the map below or above it (it is in reach of the station, so over the map)
    if ( !TerrainHigh(yw, at.x, at.z, &ground) )
        ground = top;
    return SpotPlan(at.y, top, ground, radius, madeY);
}

// the beam click's facts at the order's point, on the host's own ground (the record's height and any price a guest may
// have worked out are never used): the ground under the point, the distance from the station, the price, the 7 x 7
// probe around the point (57.14 apart, as the click) and the landing point (the lowest ground minus the station's
// height, as the click sets it)
void BeamPlan(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const Order &o, Facts *f, vec3d *landing)
{
    const cellArea &c = yw->SectorAt(o.sx, o.sy);
    f->stationMoving = (robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE) || robo->_status != BACT_STATUS_NORMAL;
    f->gateExit = GateExitBlocksBeam(true, robo->_pSector && robo->_pSector->PurposeType == cellArea::PT_GATEOPENED);
    double top = 0.0;
    vec3d at(o.px, 0.0, o.pz);
    if ( TopSurface(yw, o.px, o.pz, &top) )
        at.y = top;
    else
        at.y = c.height;
    f->beamDist = (float)(at - robo->_position).length();
    f->beamCost = Orders::BeamCost(f->beamDist, c.PurposeType, c.owner, robo->_owner);
    f->beamBattery = robo->getROBO_battBeam();
    f->otherStation = false;
    for ( NC_STACK_ypabact *u : c.unitsList )
        f->otherStation = f->otherStation || (u->_bact_type == BACT_TYPES_ROBO && u->_status != BACT_STATUS_DEAD && u->_owner != robo->_owner);
    float lo = 100000.0f, hi = -100000.0f;
    ypaworld_arg136 probe;
    probe.vect = vec3d(0, 50000.0, 0);
    probe.flags = 0;
    for ( int j = -3; j <= 3; j++ )
        for ( int i = -3; i <= 3; i++ )
        {
            probe.stPos = vec3d(o.px - j * 57.14285714285715, -25000.0, o.pz - i * 57.14285714285715);
            yw->ypaworld_func136(&probe);
            if ( probe.isect )
            {
                lo = std::min(lo, (float)probe.isectPos.y);
                hi = std::max(hi, (float)probe.isectPos.y);
            }
        }
    f->groundFound = lo < 100000.0f;
    f->heightSpan = f->groundFound ? hi - lo : 0.0f;
    f->mapX = yw->_mapLength.x;
    f->mapY = yw->_mapLength.y;
    if ( landing )
        *landing = vec3d(o.px, lo - robo->_height, o.pz);
}

// a unit of the shared station's tree that can be regrouped: a squad leader or member (no gun, no station, no
// missile), alive, not being made or beaming
NC_STACK_ypabact *RegroupUnit(NC_STACK_yparobo *robo, uint32_t gid)
{
    if ( !gid )
        return nullptr;
    for ( NC_STACK_ypabact *c : robo->_kidList )
    {
        NC_STACK_ypabact *hit = c->_gid == gid ? c : nullptr;
        if ( !hit )
            for ( NC_STACK_ypabact *k : c->_kidList )
                if ( k->_gid == gid )
                    hit = k;
        if ( !hit )
            continue;
        if ( hit->_bact_type == BACT_TYPES_GUN || hit->_bact_type == BACT_TYPES_ROBO || hit->_bact_type == BACT_TYPES_MISSLE ||
             !Alive(hit) || hit->_status == BACT_STATUS_CREATE || hit->_status == BACT_STATUS_BEAM ||
             hit->_owner != robo->_owner || hit->_host_station != robo )
            return nullptr;
        return hit;
    }
    return nullptr;
}

// a squad leader may leave its members (a merge of the leader alone) only when one of them can lead them in its place
// (the engine's rule, LeaderReplaceable)
bool LeaderCanLeave(const NC_STACK_ypabact *u)
{
    int live = 0, nonUfo = 0;
    for ( NC_STACK_ypabact *k : u->_kidList )
        if ( k->_status != BACT_STATUS_DEAD )
        {
            live++;
            nonUfo += k->_bact_type != BACT_TYPES_UFO ? 1 : 0;
        }
    return LeaderReplaceable(u->_bact_type == BACT_TYPES_UFO, live, nonUfo);
}

// the host's verdict on a regroup against the live tree (both units the station's own and alive, the move makes a
// change, no loop: a squad never joins itself)
uint8_t RegroupFacts(NC_STACK_ypaworld *, NC_STACK_yparobo *robo, const Order &o, NC_STACK_ypabact **uOut, NC_STACK_ypabact **dOut)
{
    NC_STACK_ypabact *u = RegroupUnit(robo, o.squad);
    if ( !u )
        return WHY_SQUAD;
    const bool leads = u->_parent == robo;
    NC_STACK_ypabact *d = nullptr;
    if ( o.value == RG_MERGE_ONE || o.value == RG_MERGE_TAIL )
    {
        d = SquadOf(robo, o.unit);
        if ( !d || d == u || d->_status == BACT_STATUS_CREATE || d->_status == BACT_STATUS_BEAM )
            return WHY_SQUAD;
        const NC_STACK_ypabact *leader = leads ? u : u->_parent;
        if ( leader == d )
            return WHY_BLOCKED;   // already in that squad: nothing to do
    }
    switch ( o.value )
    {
    case RG_SPLIT_ONE:
        if ( leads && u->_kidList.empty() )
            return WHY_BLOCKED;   // a squad of one: already on its own
        break;
    case RG_MERGE_ONE:
        if ( leads && !LeaderCanLeave(u) )
            return WHY_NO_LEADER;   // its members would get no new leader (and would hang out of every lookup)
        break;
    case RG_SPLIT_TAIL:
    case RG_PROMOTE:
        if ( leads )
            return WHY_BLOCKED;   // the leader already leads
        break;
    default:
        break;
    }
    if ( uOut )
        *uOut = u;
    if ( dOut )
        *dOut = d;
    return WHY_OK;
}

// what the host finds in its world for one order (Facts, remote_orders.h); the squad and target unit it resolved
Facts Gather(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const Order &o, NC_STACK_ypabact **sqOut, NC_STACK_ypabact **tOut)
{
    Facts f;
    f.station = robo != nullptr;
    NC_STACK_ypabact *sq = robo ? SquadOf(robo, o.squad) : nullptr;
    f.squad = sq != nullptr;
    if ( o.sx != NONE16 )
        f.sectorOnMap = SectorOk(yw, o.sx, o.sy);
    NC_STACK_ypabact *t = nullptr;
    if ( o.action == ACT_ATTACK_UNIT && robo )
    {
        // as a click finds it: alive, seen by the station's side, not a friend (an own unit is "select", an
        // ally's is never an attack target)
        t = UnitById(yw, o.unit);
        f.targetAlive = Alive(t);
        // the interface's picker offers no unit being made or beaming, and no missile (yw_game_ui.cpp, the pointer's
        // unit search)
        f.targetPickable = t && t->_status != BACT_STATUS_CREATE && t->_status != BACT_STATUS_DEAD &&
                           t->_status != BACT_STATUS_BEAM && t->_bact_type != BACT_TYPES_MISSLE;
        f.targetSeen = f.targetAlive && Orders::SideSees(yw, t, robo->_owner);
        f.targetFriendly = t && Relations::Friendly(robo->_owner, t->_owner);
    }
    // the squad's route as it is now (a waypoint click that adds a stop or makes a loop needs one)
    f.routeActive = sq && (sq->_status_flg & BACT_STFLAG_WAYPOINT) && sq->_waypoints_count >= 1 &&
                    sq->_waypoints_count <= RouteQueue::MAX_WAYPOINTS;
    const vec3d at(o.px, o.py, o.pz);
    if ( (o.action == ACT_NEW_SQUAD || o.action == ACT_ADD_UNIT) && robo )
    {
        f.typeEnabled = o.type < yw->_vhclProtos.size() && (yw->_vhclProtos[o.type].disable_enable_bitmask & (1 << robo->_owner));
        // the unit count as it is now, not as it was at the start of the frame: the host's own click and earlier
        // guest orders of this frame count (the limit and the count-based price are network-game rules only)
        if ( yw->_isNetGame )
            yw->ypaworld_func64__sub6__sub0();
        f.unitLimit = robo->_owner >= 0 && robo->_owner < 8 &&
                      RemoteOrders::UnitLimitReached(yw->_isNetGame, yw->_levelUnitLimitType, yw->_levelUnitLimit,
                                                     yw->_countUnitsPerOwner[robo->_owner]);
        if ( f.typeEnabled )
            f.cost = dround(yw->sub_4498F4() * (2 * yw->_vhclProtos[o.type].energy));   // the click's figure
        // the click compares with the vehicle battery; its click path takes the energy from the station's life
        f.battery = std::min(robo->getROBO_battVehicle(), robo->_roboEnergyLife);
        // the guest ran the creation search on its own copy of the world and sent the spot it found: the host bounds it
        // by that search's farthest reach from the station and checks the spot itself in its own world now
        f.createDist = (at - robo->_position).length();
        if ( f.typeEnabled )
            f.createReach = CreateReach(yw->_vhclProtos[o.type].radius, ViewerOffsetMax(robo));
        f.createY = at.y;
        if ( f.typeEnabled )
            f.createSpot = SpotAt(yw, at, yw->_vhclProtos[o.type].radius, &f.createY);
    }
    if ( (o.action == ACT_BUILD || o.action == ACT_BEAM) && robo && f.sectorOnMap )
    {
        const cellArea &c = yw->SectorAt(o.sx, o.sy);
        f.cellSeen = Orders::SideSeesCell(c.view_mask, robo->_owner);
        f.cellOwner = c.owner;
        f.stationOwner = robo->_owner;
        f.purpose = c.PurposeType;
        f.netGame = yw->_isNetGame;
        if ( o.action == ACT_BUILD )
        {
            // what the mission lets the station build (the bar's list: the building's enable mask for this side)
            f.buildEnabled = o.type < yw->_buildProtos.size() && (yw->_buildProtos[o.type].EnableMask & (1 << robo->_owner));
            const Common::Point d = c.CellId.AbsDistance(robo->_cellId);
            f.dx = d.x;
            f.dy = d.y;
            f.buildRunning = yw->IsAnyBuildingProcess(robo->_owner);
            f.multiBuild = yw->_allowMultiBuildLevel;
            if ( f.buildEnabled )
                f.buildCost = dround(yw->sub_4498F4() * yw->_buildProtos[o.type].Energy);   // the click's figure
            // the click compares with the vehicle battery; its click path takes the energy from the station's life
            f.buildBattery = std::min(robo->getROBO_battVehicle(), robo->_roboEnergyLife);
            // nothing is built over a player's vehicle: the host's own and every vehicle or gun a guest drives
            for ( NC_STACK_ypabact *n : c.unitsList )
                f.drivenInCell = f.drivenInCell || n == yw->_userUnit || SharedPlay::DrivenByGuest(n);
            // (the leased units by their current positions: the sector lists move only in the later unit update)
            f.drivenInCell = f.drivenInCell || SharedPlay::AnyLeaseAt(SharedPlay::LeaseCells(), o.sx, o.sy);
            // (a station that flies: nothing is built under its hull, also across a sector's edge)
            f.drivenInCell = f.drivenInCell || StationFlightGame::HullOver(yw, o.sx, o.sy);
        }
        else
        {
            // the landing point must lie in the sector the order names, by the engine's own rule, before anything is
            // judged about that sector (visibility, construction, another station, the free beams, the price)
            const Common::Point at = World::PositionToSectorID((float)o.px, (float)o.pz);
            f.landingSectorOk = at.x == (int)o.sx && at.y == (int)o.sy;
            // a shared mission on Flies: the order flies the station there, with the flight's own checks
            f.flies = StationFlightGame::Hosts(robo);
            if ( f.landingSectorOk && f.flies )
                f.fly = StationFlightGame::OrderCheck(yw, robo, o.px, o.pz);
            else if ( f.landingSectorOk )
                BeamPlan(yw, robo, o, &f, nullptr);
        }
    }
    if ( o.action == ACT_REGROUP && robo )
        f.regroup = RegroupFacts(yw, robo, o, nullptr, nullptr);
    if ( sqOut )
        *sqOut = sq;
    if ( tOut )
        *tOut = t;
    return f;
}

// a regroup as the squad list's drag does it (yw_game_ui.cpp ypaworld_func64__sub7__sub3__sub3, and the "make leader"
// key ypaworld_func64__sub7__sub2__sub7), with the units the host resolved; the 1998 reorganisation tells every machine
void Regroup(uint8_t what, NC_STACK_ypabact *u, NC_STACK_ypabact *d)
{
    bact_arg109 a;
    switch ( what )
    {
    case RG_SPLIT_ONE:
        a.field_0 = 3;
        a.field_4 = nullptr;
        u->ReorganizeGroup(&a);
        break;
    case RG_SPLIT_TAIL:
    case RG_MERGE_TAIL:
    {
        if ( what == RG_MERGE_TAIL && u->_host_station == u->_parent )
        {
            a.field_0 = 1;   // the leader: its whole squad joins
            a.field_4 = d;
            u->ReorganizeGroup(&a);
            break;
        }
        World::RefBactList *kidlist = u->_kidRef.PList();
        if ( !kidlist )
            break;
        NC_STACK_ypabact *lead = nullptr;
        World::RefBactList::iterator it = u->_kidRef;
        while ( it != kidlist->end() )
        {
            NC_STACK_ypabact *itbact = *it;
            it++;
            if ( what == RG_MERGE_TAIL )
            {
                a.field_0 = 1;
                a.field_4 = d;
                itbact->ReorganizeGroup(&a);
            }
            else if ( lead )
            {
                a.field_0 = 4;
                a.field_4 = itbact;
                lead->ReorganizeGroup(&a);
            }
            else
            {
                a.field_0 = 3;
                a.field_4 = nullptr;
                lead = itbact;
                lead->ReorganizeGroup(&a);
            }
        }
        break;
    }
    case RG_MERGE_ONE:
        a.field_0 = 4;
        a.field_4 = u;
        d->ReorganizeGroup(&a);
        break;
    case RG_PROMOTE:
        a.field_0 = 2;
        a.field_4 = u->_parent;
        u->ReorganizeGroup(&a);
        break;
    default:
        break;
    }
}

// one guest order against the live world, through the station's click path; returns the reason (WHY_OK = done)
uint8_t Execute(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int seat, const Order &o, uint32_t *made)
{
    *made = 0;
    NC_STACK_ypabact *sq = nullptr, *t = nullptr;
    const Facts f = Gather(yw, robo, o, &sq, &t);
    const vec3d at(o.px, o.py, o.pz);
    const uint8_t why = Check(o, f);
    if ( why != WHY_OK )
        return why;

    update_msg m = yw->_updateMessage;
    m.selectBact = sq;
    m.target_Sect = o.sx != NONE16 ? &yw->SectorAt(o.sx, o.sy) : nullptr;
    m.target_Bact = t;
    m.target_point = at;
    m.energy = 0;
    m.protoID = 0;
    if ( o.action == ACT_NEW_SQUAD || o.action == ACT_ADD_UNIT )
    {
        m.protoID = o.type;
        m.energy = f.cost;
        if ( f.createSpot == SPOT_LIFT )
        {
            m.target_point.y = f.createY;   // onto the ground, straight above the place the guest's search found
            printf("[RORD] t=%d seat %d seq %u: the place was %.0f under the ground; made %.0f higher, on it\n",
                   yw->_timeStamp, seat, o.seq, at.y - f.createY - (yw->_vhclProtos[o.type].radius + LIFT_MARGIN),
                   at.y - f.createY);
        }
    }

    // the last order for a squad wins; say so when it came from another seat than the one before
    if ( sq )
    {
        const int before = s_claims.Note(sq->_gid, seat);
        if ( before >= 0 )
        {
            printf("[RORD] t=%d seat %d took squad %u (last ordered by seat %d)\n", yw->_timeStamp, seat, sq->_gid, before);
            Line(yw, fmt::sprintf(Adv(Locale::ADV_RORD_TOOK), seat, before));
        }
    }

    switch ( o.action )
    {
    case ACT_MOVE:
    case ACT_ATTACK_UNIT:
    {
        m.user_action = World::DOACTION_2;
        robo->_queuedMoveRouted = 1;
        robo->QueuedCommand(&m);
        return robo->_queuedMoveRouted ? WHY_OK : WHY_BLOCKED;   // the click path found no route
    }

    case ACT_NEW_SQUAD:
    {
        const int32_t selectBefore = yw->_cmdrIdToSelect;
        const std::vector<uint32_t> before = KidIds(robo);
        m.user_action = World::DOACTION_ADD_UNIT1;
        robo->QueuedCommand(&m);
        // the click selects the new squad for the host's own interface; a guest's squad leaves the host's selection
        // alone (the loopback is the same player: the click's own behaviour)
        if ( g_loopMode != 1 )
            yw->_cmdrIdToSelect = selectBefore;
        *made = Orders::NewLeader(before, KidIds(robo));
        return *made ? WHY_OK : WHY_BLOCKED;
    }

    case ACT_ADD_UNIT:
    {
        const size_t kids = sq->_kidList.size();
        m.user_action = World::DOACTION_ADD_UNIT2;
        robo->QueuedCommand(&m);
        return sq->_kidList.size() > kids ? WHY_OK : WHY_BLOCKED;
    }

    case ACT_WP_BEGIN:
    case ACT_WP_ADD:
    case ACT_WP_CYCLE:
    case ACT_WP_AFTER:
    case ACT_WP_APPEND:
    {
        static const int act[] = {World::DOACTION_WP_BEGIN, World::DOACTION_WP_ADD, World::DOACTION_WP_CYCLE,
                                  World::DOACTION_WP_AFTER, World::DOACTION_WP_APPEND};
        // a shared guest's click runs only on the route it was decided on (src/coop_targets.h RouteTag): another
        // player's (or the host's own) change in between refuses it before anything changes
#ifdef UA_TEST_HOOKS
        if ( o.tag )
            CoopTargets::TestRouteRace(yw, sq);
#endif
        if ( o.tag && !CoopTargets::HostRouteMatches(yw, seat, sq, o.tag) )
        {
            CoopTargets::HostRouteEdited(yw, seat, o.seq, sq, false);
            return WHY_ROUTE;
        }
        const int n = sq->_waypoints_count;
        m.user_action = act[o.action - ACT_WP_BEGIN];
        robo->QueuedCommand(&m);
        // an added stop that did not fit (32 points) or a route that was not there: refused as the click refuses it
        const bool blocked = (o.action == ACT_WP_ADD || o.action == ACT_WP_APPEND) && sq->_waypoints_count == n;
        if ( o.tag )
            CoopTargets::HostRouteEdited(yw, seat, o.seq, sq, !blocked);
        return blocked ? WHY_BLOCKED : WHY_OK;
    }

    case ACT_AGGR:
        sq->setBACT_aggression(o.value);   // as the keys 1..5 / the squad list's bar on a selected squad
        return WHY_OK;

    case ACT_BUILD:
    {
        // the build click's own path: it charges the station once, starts the building and tells every machine
        cellArea &c = yw->SectorAt(o.sx, o.sy);
        m.user_action = World::DOACTION_6;
        m.protoID = o.type;
        m.energy = f.buildCost;
        m.target_Sect = &c;
        m.target_point = World::SectorIDToCenterPos3(c.CellId);
        const int lifeBefore = robo->_roboEnergyLife;
        robo->QueuedCommand(&m);
        printf("[RORD] t=%d seat %d seq %u build %d at %d,%d: price %d, station energy %d -> %d\n", yw->_timeStamp, seat, o.seq,
               (int)o.type, o.sx, o.sy, f.buildCost, lifeBefore, robo->_roboEnergyLife);
        // started = that sector is under construction now (it was not: BuildCheck)
        return c.PurposeType == cellArea::PT_CONSTRUCTING ? WHY_OK : WHY_BLOCKED;
    }

    case ACT_BEAM:
    {
        if ( StationFlightGame::Hosts(robo) )
        {
            // Flies: the station flies there, free; the player who ordered it flies it now (src/station_flight_game.h).
            // Never an order given before another player's newer one, nor one older than this seat's last flight order
            if ( StationFlightGame::OrderFence(seat, o.seq, o.tag) )
                return WHY_FLY_STALE;
            const bool flying = StationFlightGame::Order(yw, robo, vec3d(o.px, 0.0, o.pz), seat);
            printf("[RORD] t=%d seat %d seq %u fly to %.0f,%.0f (sector %d,%d): %s\n", yw->_timeStamp, seat, o.seq, o.px, o.pz, o.sx,
                   o.sy, flying ? "flying" : "not flying");
            return flying ? WHY_OK : WHY_BLOCKED;
        }
        Facts plan = f;
        vec3d landing;
        BeamPlan(yw, robo, o, &plan, &landing);
        m.user_action = World::DOACTION_10;
        m.energy = plan.beamCost;
        m.target_Sect = &yw->SectorAt(o.sx, o.sy);
        m.target_point = landing;
        const int beamBefore = robo->getROBO_battBeam();
        robo->QueuedCommand(&m);
        printf("[RORD] t=%d seat %d seq %u beam to %.0f,%.0f (sector %d,%d): price %d, beam battery %d -> %d\n", yw->_timeStamp,
               seat, o.seq, o.px, o.pz, o.sx, o.sy, plan.beamCost, beamBefore, robo->getROBO_battBeam());
        // started = the station moves now (it did not: BeamCheck); the price came off its beam battery once
        return (robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE) ? WHY_OK : WHY_BLOCKED;
    }

    case ACT_FILL:
    {
        const int bank = o.value & 0x7F;
        const int mode = robo->getROBO_fillMode();
        robo->setROBO_fillMode((o.value & FILL_ON) ? (mode | bank) : (mode & ~bank));
        return WHY_OK;
    }

    case ACT_REGROUP:
    {
        NC_STACK_ypabact *u = nullptr, *d = nullptr;
        const uint8_t why = RegroupFacts(yw, robo, o, &u, &d);
        if ( why != WHY_OK )
            return why;
        Regroup(o.value, u, d);
        // the host's own vehicle may have changed squad: "next squad" goes on from its squad now
        if ( yw->_userUnit && yw->_userUnit != robo && yw->_userUnit->_bact_type != BACT_TYPES_GUN )
            yw->_vehicleTakenCommandId = yw->_userUnit->_commandID;
        return WHY_OK;
    }

    default:
        return WHY_NOT_ALLOWED;
    }
}

bool FromClick(const update_msg *msg, Order *o)
{
    const NC_STACK_ypabact *sq = msg->selectBact;
    switch ( msg->user_action )
    {
    case World::DOACTION_2:
        if ( !sq )
            return false;
        o->squad = sq->_gid;
        if ( msg->target_Sect )
        {
            o->action = ACT_MOVE;
            o->sx = (uint16_t)msg->target_Sect->CellId.x;
            o->sy = (uint16_t)msg->target_Sect->CellId.y;
            o->px = msg->target_point.x;
            o->py = msg->target_point.y;
            o->pz = msg->target_point.z;
        }
        else if ( msg->target_Bact )
        {
            o->action = ACT_ATTACK_UNIT;
            o->unit = msg->target_Bact->_gid;
        }
        else
            return false;
        return true;

    case World::DOACTION_ADD_UNIT1:
    case World::DOACTION_ADD_UNIT2:
        o->action = msg->user_action == World::DOACTION_ADD_UNIT1 ? ACT_NEW_SQUAD : ACT_ADD_UNIT;
        if ( o->action == ACT_ADD_UNIT )
        {
            if ( !sq )
                return false;
            o->squad = sq->_gid;
        }
        if ( msg->protoID < 0 || msg->protoID >= NONE16 )
            return false;
        o->type = (uint16_t)msg->protoID;
        o->px = msg->target_point.x;
        o->py = msg->target_point.y;
        o->pz = msg->target_point.z;
        return true;

    case World::DOACTION_WP_BEGIN:
    case World::DOACTION_WP_ADD:
    case World::DOACTION_WP_AFTER:
    case World::DOACTION_WP_APPEND:
    case World::DOACTION_WP_CYCLE:
    {
        if ( !sq )
            return false;
        o->squad = sq->_gid;
        o->tag = CoopTargets::g_guest ? CoopTargets::GuestRouteTag(sq->_gid) : 0;   // the route it was decided on
        const int a = msg->user_action;
        o->action = a == World::DOACTION_WP_BEGIN ? ACT_WP_BEGIN : a == World::DOACTION_WP_ADD ? ACT_WP_ADD
                  : a == World::DOACTION_WP_AFTER ? ACT_WP_AFTER : a == World::DOACTION_WP_APPEND ? ACT_WP_APPEND
                  : ACT_WP_CYCLE;
        if ( o->action == ACT_WP_CYCLE )
            return true;
        o->px = msg->target_point.x;
        o->py = msg->target_point.y;
        o->pz = msg->target_point.z;
        // the sector under the point (the click names it only when the pointer was on the map)
        const int x = msg->target_Sect ? msg->target_Sect->CellId.x : (int)std::floor(o->px / World::CVSectorLength);
        const int y = msg->target_Sect ? msg->target_Sect->CellId.y : (int)std::floor(-o->pz / World::CVSectorLength);
        if ( x < 0 || y < 0 || x >= NONE16 || y >= NONE16 )
            return false;
        o->sx = (uint16_t)x;
        o->sy = (uint16_t)y;
        return true;
    }

    case World::DOACTION_6:
    case World::DOACTION_10:
        if ( !msg->target_Sect )
            return false;
        o->action = msg->user_action == World::DOACTION_6 ? ACT_BUILD : ACT_BEAM;
        o->sx = (uint16_t)msg->target_Sect->CellId.x;
        o->sy = (uint16_t)msg->target_Sect->CellId.y;
        o->px = msg->target_point.x;
        o->py = msg->target_point.y;
        o->pz = msg->target_point.z;
        // a guest's move order on Flies names the flight revision it was given on (late orders: src/station_flight.h)
        if ( o->action == ACT_BEAM && StationFlightGame::Flies() && IsGuest() )
            o->tag = StationFlight::OrderTag(StationFlightGame::Revision());
        if ( o->action == ACT_BUILD )
        {
            if ( msg->protoID < 0 || msg->protoID >= NONE16 )
                return false;
            o->type = (uint16_t)msg->protoID;
        }
        return true;

    default:
        return false;
    }
}

// the click actions that reach the station's click path (doUserCommands); the others are interface-only
bool IsOrderAction(int a)
{
    switch ( a )
    {
    case World::DOACTION_2:
    case World::DOACTION_ADD_UNIT1:
    case World::DOACTION_ADD_UNIT2:
    case World::DOACTION_6:
    case World::DOACTION_10:
    case World::DOACTION_WP_BEGIN:
    case World::DOACTION_WP_ADD:
    case World::DOACTION_WP_CYCLE:
    case World::DOACTION_WP_AFTER:
    case World::DOACTION_WP_APPEND:
        return true;
    default:
        return false;
    }
}

// the guest's send: number it, encode it, hand it to the sink, remember it until its result comes
bool Send(Order &o, int now)
{
    if ( !s_send )
        return false;
    o.seq = ++s_seq;
    if ( !o.seq )
        o.seq = ++s_seq;   // 0 is never used
    std::vector<uint8_t> b;
    if ( !EncodeOrder(o, &b) )
    {
        printf("[RORD] t=%d guest: order %s not sent (out of range: %s)\n", now, ActionName(o.action),
               DecodeErrorName(CheckShape(o)));
        return false;
    }
    // the sink first: an order it cannot take (its startup queue is full) is not tracked, so nothing waits for it
    if ( !s_send(b.data(), b.size(), s_sendCtx) )
    {
        printf("[RORD] t=%d guest: seq %u %s not taken by the sink: not tracked\n", now, o.seq, ActionName(o.action));
        return false;
    }
    if ( s_outstanding.size() >= OUTSTANDING_MAX )
        s_outstanding.erase(s_outstanding.begin());
    s_outstanding[o.seq] = o.action;
    if ( o.action == ACT_NEW_SQUAD )
        s_wait.Sent(o.seq, now);   // the interface's automatic Add pick waits for this squad (NewSquadWait)
    if ( o.action >= ACT_WP_BEGIN && o.action <= ACT_WP_APPEND )
    {
        // a route click: drawn as pending on this guest's map until the host's state shows it (src/coop_targets.h)
        static const uint8_t kind[] = {CoopTargets::E_BEGIN, CoopTargets::E_ADD, CoopTargets::E_CYCLE, CoopTargets::E_AFTER,
                                       CoopTargets::E_APPEND};
        CoopTargets::GuestEditSent(o.squad, o.seq, kind[o.action - ACT_WP_BEGIN], (float)o.px, (float)o.pz);
    }
    printf("[RORD] t=%d guest: sent seq %u %s\n", now, o.seq, ActionName(o.action));
    return true;
}
}

void BindGuest(SendFn send, void *ctx)
{
    s_send = send;
    s_sendCtx = ctx;
    s_outstanding.clear();
}

void UnbindGuest()
{
    s_send = nullptr;
    s_sendCtx = nullptr;
    s_outstanding.clear();
    s_wait.Clear();
}

bool IsGuest() { return s_send != nullptr; }

void BindHost(ReplyFn reply, void *ctx)
{
    s_reply = reply;
    s_replyCtx = ctx;
    MissionReset();
}

void UnbindHost()
{
    s_reply = nullptr;
    s_replyCtx = nullptr;
    MissionReset();
}

bool IsHost() { return s_reply != nullptr; }

void MissionReset()
{
    s_inbox.clear();
    for ( int i = 0; i <= MAX_SEAT; i++ )
        s_inboxOf[i] = 0;
    s_rate.Reset();
    s_claims.Clear();
    s_outstanding.clear();
    s_tooManyReplies.Reset();
    for ( int i = 0; i <= MAX_SEAT; i++ )
    {
        s_badOrderLog[i].Reset();
        s_tooManyLog[i].Reset();
    }
    s_badResultLog.Reset();
    s_wait.Clear();
    // clocks of the mission that ended: the host's order-point time and the guest's refusal-line times
    s_now = 0;
    s_lastLocalLine = INT_MIN;
    for ( int &v : s_lastShown )
        v = INT_MIN;
    s_lastShownInit = true;
}

void SeatGone(int seat)
{
    for ( auto it = s_inbox.begin(); it != s_inbox.end(); )
        it = it->seat == seat ? s_inbox.erase(it) : it + 1;
    if ( seat >= 0 && seat <= MAX_SEAT )
        s_inboxOf[seat] = 0;
}

void DeliverOrder(int seat, const uint8_t *data, size_t len)
{
    if ( !IsHost() || seat < 1 || seat > MAX_SEAT )
        return;
    Order o;
    const DecodeError e = DecodeOrder(data, len, &o);
    if ( e != DEC_OK )
    {
        // nothing in it can be trusted, not even its number: dropped, no answer; one line per 10 s per seat
        long held = 0;
        if ( s_badOrderLog[seat].Allow(s_now, &held) )
            printf("[RORD] t=%d seat %d: dropped a bad order record (%s, %zu bytes; %ld more since the last line)\n", s_now,
                   seat, DecodeErrorName(e), len, held);
        return;
    }
    if ( s_inboxOf[seat] >= INBOX_PER_SEAT )
    {
        RefuseTooMany(seat, o, s_now);
        return;
    }
    s_inbox.push_back({seat, o});
    s_inboxOf[seat]++;
}

void HostRun(NC_STACK_ypaworld *yw)
{
    if ( !IsHost() )
        return;
    s_now = yw->_timeStamp;
    if ( s_inbox.empty() )
        return;
    NC_STACK_yparobo *robo = nullptr;
    if ( yw->_userRobo && yw->_userRobo->_bact_type == BACT_TYPES_ROBO && Alive(yw->_userRobo) &&
         yw->_userRobo->_status == BACT_STATUS_NORMAL )
        robo = static_cast<NC_STACK_yparobo *>(yw->_userRobo);
    // one at a time, in arrival order across every seat; each seat runs at most RUN_PER_SEAT orders per frame (the rest
    // of its orders wait in place for the next frame), so one busy player never uses up the others' turn (FairPick)
    std::vector<int> seats;
    seats.reserve(s_inbox.size());
    for ( const Pending &q : s_inbox )
        seats.push_back(q.seat);
    const std::vector<size_t> pick = FairPick(seats, RUN_PER_SEAT, RUN_PER_FRAME);
    std::vector<Pending> run;
    run.reserve(pick.size());
    for ( size_t i : pick )
        run.push_back(s_inbox[i]);
    for ( size_t k = pick.size(); k-- > 0; )
        s_inbox.erase(s_inbox.begin() + (std::ptrdiff_t)pick[k]);
    // the station's move orders of this frame run lower seat first, in the places they had among the others (of two
    // given on the same flight revision the lower seat's is in force; src/station_flight.h RunsFirst)
    if ( StationFlightGame::Flies() )
    {
        std::vector<size_t> at;
        std::vector<Pending> moves;
        for ( size_t i = 0; i < run.size(); i++ )
            if ( run[i].o.action == ACT_BEAM )
            {
                at.push_back(i);
                moves.push_back(run[i]);
            }
        std::stable_sort(moves.begin(), moves.end(), [](const Pending &a, const Pending &b) { return StationFlight::RunsFirst(a.seat, b.seat); });
        for ( size_t i = 0; i < at.size(); i++ )
            run[at[i]] = moves[i];
    }
    for ( const Pending &p : run )
    {
        s_inboxOf[p.seat]--;
        if ( !s_rate.Take(p.seat, yw->_timeStamp) )
        {
            RefuseTooMany(p.seat, p.o, yw->_timeStamp);
            continue;
        }
        uint32_t made = 0;
        const uint8_t why = Execute(yw, robo, p.seat, p.o, &made);
        Reply(p.seat, p.o, why, made, yw->_timeStamp);
    }
}

void DeliverResult(NC_STACK_ypaworld *yw, const uint8_t *data, size_t len)
{
    if ( !IsGuest() )
        return;
    Result r;
    const int now = yw ? yw->_timeStamp : 0;
    const DecodeError e = DecodeResult(data, len, &r);
    auto it = e == DEC_OK ? s_outstanding.find(r.seq) : s_outstanding.end();
    if ( e != DEC_OK || it == s_outstanding.end() || it->second != r.action )
    {
        // malformed, a second answer, or an answer to nothing we sent: dropped; the host decides how many of these
        // arrive, so they share one line per 10 s
        long held = 0;
        if ( s_badResultLog.Allow(now, &held) )
            printf("[RORD] t=%d guest: dropped a result record (%s; %ld more since the last line)\n", now,
                   e != DEC_OK ? DecodeErrorName(e) : "no order of ours", held);
        return;
    }
    s_outstanding.erase(it);
    if ( r.action == ACT_NEW_SQUAD )
        s_wait.Result(r.seq, r.why, r.made);
    if ( r.action >= ACT_WP_BEGIN && r.action <= ACT_WP_APPEND )
        CoopTargets::GuestEditResult(r.seq, r.why == WHY_OK);
    printf("[RORD] t=%d guest: seq %u %s -> %s\n", yw ? yw->_timeStamp : -1, r.seq, ActionName(r.action), WhyName(r.why));
    if ( !yw )
        return;
    // the same reason again within 2 s is not shown again (a burst of refused orders is one line, not a full log)
    if ( !s_lastShownInit )
    {
        for ( int &v : s_lastShown )
            v = INT_MIN;
        s_lastShownInit = true;
    }
    int &last = s_lastShown[r.why];
    if ( last != INT_MIN && yw->_timeStamp >= last && (long long)yw->_timeStamp - last < 2000 )
        return;
    last = yw->_timeStamp;
    // an accepted order is said too (the guest sees its order went through; one line per 2 s like the refusals)
    // (the station's move order on Flies: its flight started)
    const bool flight = r.why == WHY_OK && r.action == ACT_BEAM && StationFlightGame::Flies();
    Line(yw, Adv(flight ? (int)Locale::ADV_STN_FLY_STARTED : r.why == WHY_OK ? (int)Locale::ADV_PLAY_ORDER_OK : ReasonText(r.why)));
}

// the guest's New Squad in flight: once its leader is in this machine's squad list, select it and go back to Add mode
// (where the local click ends up), unless the player picked a squad himself meanwhile
static void GuestNewSquadFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_wait.Holds() )
        return;
    int index = -1;
    if ( s_wait.leader )
        for ( size_t i = 0; i < yw->_cmdrsRemap.size(); i++ )
            if ( yw->_cmdrsRemap[i]->_gid == s_wait.leader && Alive(yw->_cmdrsRemap[i]) )
                index = (int)i;
    const uint32_t gid = s_wait.leader;
    // the acknowledged leader already selected (the squad list's own pick of it) is not the player's pick
    const bool leaderSelected = index >= 0 && yw->_activeCmdrID == yw->_cmdrsRemap[index]->_commandID;
    const bool picked = yw->_activeCmdrID != 0 && !leaderSelected;
    switch ( s_wait.Frame(index >= 0, picked, yw->_timeStamp) )
    {
    case NewSquadWait::SELECT:
        yw->_activeCmdrRemapIndex = index;
        yw->_activeCmdrID = yw->_cmdrsRemap[index]->_commandID;
        // Add mode only now, with the new squad selected (the guest stayed in Select while it waited)
        if ( bzda.field_1D0 == 1 )
            bzda.field_1D0 = 4;
        printf("[RORD] t=%d guest: the new squad %u is here, selected (mode %d)\n", yw->_timeStamp, gid, (int)bzda.field_1D0);
        break;
    case NewSquadWait::RELEASE:
        printf("[RORD] t=%d guest: the new squad wait ended (%s; mode %d)\n", yw->_timeStamp,
               picked ? "the player picked a squad" : "no answer in time", (int)bzda.field_1D0);
        break;
    default:
        break;
    }
}

bool GuestHoldsAutoPick() { return IsGuest() && s_wait.Holds(); }

bool BeforeUserCommands(NC_STACK_ypaworld *yw, update_msg *msg)
{
    if ( IsGuest() )
    {
        // this frame's click first, then the New Squad wait: a second New Squad replaces the first wait before the
        // first leader's arrival could be taken for the player's own pick (with two in flight, the newest New Squad
        // decides: its leader is selected, an earlier one's is not)
        bool sent = false;
        const bool captured = IsOrderAction(msg->user_action);
        if ( captured )
        {
            const bool newSquad = msg->user_action == World::DOACTION_ADD_UNIT1;
            Order o;
            const bool routeClick = msg->user_action == World::DOACTION_WP_BEGIN || msg->user_action == World::DOACTION_WP_ADD ||
                                    msg->user_action == World::DOACTION_WP_AFTER || msg->user_action == World::DOACTION_WP_APPEND ||
                                    msg->user_action == World::DOACTION_WP_CYCLE;
            const bool built = FromClick(msg, &o);
            if ( built && routeClick && CoopTargets::g_guest && !o.tag )
            {
                // the host's state of that squad is not known here yet (or no longer): a route click would be decided on
                // nothing; not sent, the hold starts over and the host's state is asked for
                printf("[RORD] t=%d guest: route click not sent: the squad's route is not known here\n", yw->_timeStamp);
                CoopTargets::GuestRouteUnknown();
                Line(yw, Adv(Locale::ADV_RORD_ROUTE));
            }
            else if ( built )
                sent = Send(o, yw->_timeStamp);
            else
                printf("[RORD] t=%d guest: click %d not sent (no squad or target)\n", yw->_timeStamp, msg->user_action);
            // the click put the bar in Add mode with no squad picked: the guest stays in Select until the new squad
            // is here and selected (an answer that refuses or never comes leaves it in Select)
            // (an order not taken leaves it in Select too: no newest existing squad gets picked for Add)
            if ( newSquad && (bzda.field_1D0 & 4) )
                bzda.field_1D0 = 1;
            msg->user_action = World::DOACTION_0;   // never executed on the guest
        }
        GuestNewSquadFrame(yw);
        return captured;
    }
    if ( IsHost() && IsOrderAction(msg->user_action) && msg->selectBact )
    {
        // the host's own click: seat 0 holds that squad now (logged only; the host sees its own click)
        const int before = s_claims.Note(msg->selectBact->_gid, 0);
        if ( before >= 0 )
            printf("[RORD] t=%d seat 0 took squad %u (last ordered by seat %d)\n", yw->_timeStamp, msg->selectBact->_gid, before);
    }
    return false;
}

bool GuestAggression(NC_STACK_ypaworld *yw, NC_STACK_ypabact *squad, int value)
{
    if ( !IsGuest() )
        return false;
    if ( squad && value >= 0 && value <= 100 )
    {
        Order o;
        o.action = ACT_AGGR;
        o.squad = squad->_gid;
        o.value = (uint8_t)value;
        Send(o, yw->_timeStamp);
    }
    return true;
}

bool GuestFill(NC_STACK_ypaworld *yw, int bank, bool on)
{
    if ( !IsGuest() )
        return false;
    Order o;
    o.action = ACT_FILL;
    o.value = (uint8_t)((bank & 0x7F) | (on ? FILL_ON : 0));
    if ( FillValueOk(o.value) )
        Send(o, yw->_timeStamp);
    return true;
}

bool GuestRegroup(NC_STACK_ypaworld *yw, NC_STACK_ypabact *unit, NC_STACK_ypabact *into, uint8_t what)
{
    if ( !IsGuest() )
        return false;
    if ( unit && what > RG_NONE && what < RG_COUNT )
    {
        Order o;
        o.action = ACT_REGROUP;
        o.squad = unit->_gid;
        o.unit = (what == RG_MERGE_ONE || what == RG_MERGE_TAIL) && into ? into->_gid : 0;
        o.value = what;
        Send(o, yw->_timeStamp);   // numbers it, checks its shape and says so when it does not fit
    }
    return true;
}

bool HostRefusesLeaderMerge(NC_STACK_ypaworld *yw, NC_STACK_ypabact *leader)
{
    if ( !IsHost() || !leader || leader->_parent != leader->_host_station || LeaderCanLeave(leader) )
        return false;
    printf("[RORD] t=%d host: the leader %u cannot leave its squad alone: its members could not get a new leader\n",
           yw->_timeStamp, leader->_gid);
    Line(yw, Adv(Locale::ADV_CTRL_NO_LEADER));
    return true;
}

bool GuestRefusesLocal(NC_STACK_ypaworld *yw)
{
    if ( !IsGuest() )
        return false;
    if ( s_lastLocalLine == INT_MIN || yw->_timeStamp - s_lastLocalLine >= 2000 || yw->_timeStamp < s_lastLocalLine )
    {
        s_lastLocalLine = yw->_timeStamp;
        printf("[RORD] t=%d guest: a squad made from a box selection refused here\n", yw->_timeStamp);
        Line(yw, Adv(Locale::ADV_RORD_NOT_ALLOWED));
    }
    return true;
}

#ifdef UA_TEST_HOOKS
namespace
{
bool LoopSend(const uint8_t *data, size_t len, void *)
{
    DeliverOrder(1, data, len);
    return true;
}
// seat 1 is this machine's own guest side; answers to other seats (inject) are only logged by Reply
// loop mode 2: answers wait 30 frames, as over a network
struct Late
{
    int due;
    std::vector<uint8_t> bytes;
};
std::deque<Late> s_late;
int s_loopFrame = 0;
int s_lateFrames = 30;   // UA_RORD_LATE
void LoopReply(int seat, const uint8_t *data, size_t len, void *)
{
    if ( seat != 1 )
        return;
    if ( g_loopMode == 2 && s_lateFrames > 0 )
        s_late.push_back({s_loopFrame + s_lateFrames, std::vector<uint8_t>(data, data + len)});
    else
        DeliverResult(s_yw, data, len);   // mode 2 with UA_RORD_LATE=0: at once, in the frame of the order
}

// a second New Squad armed to go in the frame the first one's answer arrives (script "newrace")
struct Race
{
    bool armed = false;
    uint32_t seq = 0;
    int type = 0;
} s_race;

// an order record made by the script for seat 1 counts as sent by this guest (its answer is shown)
void Deliver(int seat, const Order &o)
{
    std::vector<uint8_t> b;
    if ( !EncodeOrder(o, &b) )
    {
        printf("[RORD] script: record not encodable (%s)\n", DecodeErrorName(CheckShape(o)));
        return;
    }
    if ( seat == 1 && g_loopback )
        s_outstanding[o.seq] = o.action;
    DeliverOrder(seat, b.data(), b.size());
}

uint32_t s_scriptKid = 0;   // the unit movekid moved (clickkid clicks it)

NC_STACK_ypabact *ScriptSquad(NC_STACK_ypaworld *yw, const std::string &w)
{
    if ( !yw->_userRobo )
        return nullptr;
    NC_STACK_yparobo *robo = static_cast<NC_STACK_yparobo *>(yw->_userRobo);
    NC_STACK_ypabact *best = nullptr;
    for ( NC_STACK_ypabact *c : robo->_kidList )
    {
        if ( c->_bact_type == BACT_TYPES_GUN || !Alive(c) || c->_parent != robo || c->_host_station != robo )
            continue;
        if ( w == "first" )
            return c;
        if ( w == "newest" )
        {
            if ( !best || c->_gid > best->_gid )
                best = c;
            continue;
        }
        if ( c->_gid == (uint32_t)strtoul(w.c_str(), nullptr, 10) )
            return c;
    }
    return best;
}

uint32_t ScriptGid(NC_STACK_ypaworld *yw, const std::string &w)
{
    NC_STACK_ypabact *s = ScriptSquad(yw, w);
    return s ? s->_gid : (uint32_t)strtoul(w.c_str(), nullptr, 10);
}

// "<x>-<y>", or "r<dx>,<dy>" from the player's station's sector
bool Sector(NC_STACK_ypaworld *yw, const std::string &w, int *x, int *y)
{
    if ( w == "gate" && !yw->_levelInfo.Gates.empty() )
    {
        *x = yw->_levelInfo.Gates[0].CellId.x;   // the first gate
        *y = yw->_levelInfo.Gates[0].CellId.y;
        return true;
    }
    if ( w == "far" && yw->_userRobo )
    {
        // the map corner two sectors in that lies farthest from the station (a long flight)
        const int cx[2] = {2, yw->_mapSize.x - 3}, cy[2] = {2, yw->_mapSize.y - 3};
        long best = -1;
        for ( int i = 0; i < 2; i++ )
            for ( int j = 0; j < 2; j++ )
            {
                const long dx = cx[i] - yw->_userRobo->_cellId.x, dy = cy[j] - yw->_userRobo->_cellId.y;
                if ( dx * dx + dy * dy > best )
                {
                    best = dx * dx + dy * dy;
                    *x = cx[i];
                    *y = cy[j];
                }
            }
        return true;
    }
    if ( !w.empty() && w[0] == 'r' )
    {
        int dx, dy;
        if ( sscanf(w.c_str() + 1, "%d,%d", &dx, &dy) != 2 || !yw->_userRobo )
            return false;
        *x = yw->_userRobo->_cellId.x + dx;
        *y = yw->_userRobo->_cellId.y + dy;
        return true;
    }
    return sscanf(w.c_str(), "%d-%d", x, y) == 2;
}

// the nearest enemy unit the station's side sees (a click on it)
NC_STACK_ypabact *NearestEnemy(NC_STACK_ypaworld *yw)
{
    NC_STACK_ypabact *best = nullptr;
    float bd = 1e30f;
    const int own = yw->_userRobo->_owner;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        if ( Relations::Friendly(own, r->_owner) )
            continue;
        auto look = [&](NC_STACK_ypabact *u) {
            if ( u->_bact_type == BACT_TYPES_MISSLE || !Alive(u) || !Orders::SideSees(yw, u, own) )
                return;
            const float d = (u->_position - yw->_userRobo->_position).length();
            if ( d < bd )
            {
                bd = d;
                best = u;
            }
        };
        look(r);
        for ( NC_STACK_ypabact *c : r->_kidList )
        {
            look(c);
            for ( NC_STACK_ypabact *k : c->_kidList )
                look(k);
        }
    }
    return best;
}

void SectorClick(NC_STACK_ypaworld *yw, update_msg &m, int x, int y)
{
    m.target_Sect = &yw->SectorAt(x, y);
    m.target_point = World::SectorIDToCenterPos3(Common::Point(x, y));
    m.target_point.y = m.target_Sect->height;
    m.target_Bact = nullptr;
}

// the scripted clicks' spots: in front of the station, stepping sideways (-180 .. +180) so that a new vehicle is not put
// where the previous one still stands
vec3d ScriptSpot(NC_STACK_ypaworld *, NC_STACK_yparobo *robo)
{
    static int n = 0;
    const double side = ((n++ % 5) - 2) * 90.0;
    vec3d at = robo->_position;
    at.x += robo->_rotation.m20 * 300.0 + robo->_rotation.m00 * side;
    at.z += robo->_rotation.m22 * 300.0 + robo->_rotation.m02 * side;
    return at;
}

// a New Squad click as the interface makes it (ypaworld_func64__sub21__sub5); in mode 2 also the bar's state it leaves:
// Add mode, no squad picked
bool ScriptNewSquad(NC_STACK_ypaworld *yw, int t)
{
    if ( t < 0 || (size_t)t >= yw->_vhclProtos.size() || !yw->_userRobo || yw->_updateMessage.user_action != World::DOACTION_0 )
        return false;
    NC_STACK_yparobo *robo = static_cast<NC_STACK_yparobo *>(yw->_userRobo);
    update_msg &m = yw->_updateMessage;
    m.user_action = World::DOACTION_ADD_UNIT1;
    m.protoID = t;
    m.target_point = ScriptSpot(yw, robo);
    m.energy = dround(yw->sub_4498F4() * (2 * yw->_vhclProtos[t].energy));
    if ( g_loopMode == 2 )
    {
        bzda.field_1D0 = 4;
        yw->_activeCmdrRemapIndex = -1;
        yw->_activeCmdrID = 0;
    }
    return true;
}

// the host's verdict on a New Squad at `at` (the checks only; nothing is made): "ok", "lifted" or why not
const char *Verdict(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int type, const vec3d &at, double *dist, double *reach,
                    double *lift = nullptr)
{
    Order o;
    o.action = ACT_NEW_SQUAD;
    o.seq = 1;
    o.type = (uint16_t)type;
    o.px = at.x;
    o.py = at.y;
    o.pz = at.z;
    const Facts f = Gather(yw, robo, o, nullptr, nullptr);
    *dist = f.createDist;
    *reach = f.createReach;
    if ( lift )
        *lift = at.y - f.createY;
    const uint8_t why = Check(o, f);
    if ( why == WHY_OK )
        return f.createSpot == SPOT_LIFT ? "lifted" : "ok";
    if ( why != WHY_BLOCKED )
        return WhyName(why);
    if ( f.createDist > f.createReach )
        return "out of reach";
    return f.createSpot == SPOT_ROOF ? "under a building" : f.createSpot == SPOT_DEEP ? "too deep" : "?";
}

bool Accepted(const char *v) { return strcmp(v, "ok") == 0 || strcmp(v, "lifted") == 0; }

// probe <type>: (1) the local creation search itself (yw_MouseFindCreationPoint) from the station's view turned to 12
// headings x 3 pitches, at 7 x 7 pointer positions over the whole screen: every spot it finds goes to the host's checks;
// (2) spots that must be refused: out of reach in 8 directions, under building roofs within reach, deeper than the
// lift limit under open ground; (3) spots that must be accepted: 40 under the ground (lifted), clear spots beside
// buildings, on other units
void ProbePlacement(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int type)
{
    int idx = -1;
    for ( int i = 0; i < bzda.field_8E0 && i < 256; i++ )
        if ( bzda.field_2DC[i] == type )
            idx = i;
    if ( idx < 0 || (size_t)type >= yw->_vhclProtos.size() )
    {
        printf("[RORD] probe: vehicle %d is not in the bar's list\n", type);
        return;
    }
    const double radius = yw->_vhclProtos[type].radius;
    const mat3x3 rot0 = yw->_viewerRotation;
    const vec3d mv0 = yw->_mouseVector;
    const float msd0 = yw->_mouseSelDistance;
    const int ec0 = bzda.field_8EC;
    bzda.field_8EC = idx;
    std::map<std::string, int> tally;
    int found = 0, accepted = 0;
    double farthest = 0.0, reach = 0.0, maxLift = 0.0, maxUnderTop = 0.0, minOverGround = 1e30;
    for ( int h = 0; h < 12; h++ )
        for ( int pi = 0; pi < 3; pi++ )
        {
            const double yaw = h * C_2PI / 12.0, pitch = pi * 0.35;   // 0, 20, 40 degrees down
            vec3d fwd(std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch));
            vec3d right(std::cos(yaw), 0.0, -std::sin(yaw));
            vec3d up(fwd.y * right.z - fwd.z * right.y, fwd.z * right.x - fwd.x * right.z, fwd.x * right.y - fwd.y * right.x);
            mat3x3 r;
            r.m00 = right.x; r.m01 = right.y; r.m02 = right.z;
            r.m10 = up.x;    r.m11 = up.y;    r.m12 = up.z;
            r.m20 = fwd.x;   r.m21 = fwd.y;   r.m22 = fwd.z;
            yw->_viewerRotation = r;
            for ( int gy = 0; gy < 7; gy++ )
                for ( int gx = 0; gx < 7; gx++ )
                {
                    TClickBoxInf winp;
                    winp.move.ScreenPos.x = gx * (yw->_screenSize.x - 1) / 6;
                    winp.move.ScreenPos.y = gy * (yw->_screenSize.y - 1) / 6;
                    if ( !yw->yw_MouseFindCreationPoint(&winp) )
                        continue;
                    const vec3d at = yw->_mouseVector * yw->_mouseSelDistance + yw->_viewerPosition;
                    double d, rc, lift = 0.0;
                    const char *v = Verdict(yw, robo, type, at, &d, &rc, &lift);
                    found++;
                    tally[v]++;
                    accepted += Accepted(v);
                    if ( strcmp(v, "lifted") == 0 )
                        maxLift = std::max(maxLift, lift);
                    farthest = std::max(farthest, d);
                    reach = rc;
                    if ( !Accepted(v) )
                    {
                        double top = 0.0, ground = 0.0;
                        TopSurface(yw, at.x, at.z, &top);
                        TerrainHigh(yw, at.x, at.z, &ground);
                        const cellArea *cell = yw->GetSector(Common::Point((int)(at.x / World::CVSectorLength),
                                                                           (int)(-at.z / World::CVSectorLength)));
                        maxUnderTop = std::max(maxUnderTop, at.y - top);
                        minOverGround = std::min(minOverGround, ground - top);
                        if ( tally[v] <= 3 )
                            printf("[RORD] probe: the local search's spot %.0f,%.0f,%.0f (heading %d, pitch %d, pointer %d,%d) "
                                   "refused: %s (%.0f from the station, reach %.0f; %.0f under the top surface, which is %.0f "
                                   "over the ground; sector purpose %d)\n", at.x, at.y, at.z, h * 30, pi * 20, gx, gy, v, d, rc,
                                   at.y - top, ground - top, cell ? (int)cell->PurposeType : -1);
                    }
                }
        }
    yw->_viewerRotation = rot0;
    yw->_mouseVector = mv0;
    yw->_mouseSelDistance = msd0;
    bzda.field_8EC = ec0;
    std::string t;
    for ( auto &kv : tally )
        t += fmt::sprintf(" %s=%d", kv.first.c_str(), kv.second);
    printf("[RORD] probe: vehicle %d (radius %.0f, lift limit %.0f): the local search found %d spots, the host accepted %d "
           "(%.1f %%), refused %d (%.1f %%);%s; largest lift %.0f; farthest %.0f from the station, host reach %.0f "
           "(viewer offset %.0f)\n", type, radius, LiftLimit(radius), found, accepted, found ? 100.0 * accepted / found : 0.0,
           found - accepted, found ? 100.0 * (found - accepted) / found : 0.0, t.c_str(), maxLift, farthest, reach,
           ViewerOffsetMax(robo));
    if ( found > accepted )
        printf("[RORD] probe: vehicle %d: the refused local spots lie up to %.0f under a top surface that is at least %.0f "
               "over the ground there\n", type, maxUnderTop, minOverGround);

    const vec3d c = robo->_position;
    double d, rc;
    Verdict(yw, robo, type, c, &d, &rc);
    const double rcAll = rc;
    // out of reach
    int n = 0, refused = 0;
    for ( int k = 0; k < 8; k++ )
    {
        const double a = k * C_2PI / 8.0;
        const char *v = Verdict(yw, robo, type, vec3d(c.x + std::sin(a) * (rcAll + 50.0), c.y, c.z + std::cos(a) * (rcAll + 50.0)), &d, &rc);
        n++;
        refused += !Accepted(v);
    }
    printf("[RORD] probe: out of reach (%.0f), 8 directions: %d of %d refused\n", rcAll + 50.0, refused, n);
    // 40 under the ground, and deeper than the lift limit, 300 out in 8 directions where the surface is ground
    int lifted = 0, lt = 0, deep = 0, dt = 0;
    for ( int k = 0; k < 8; k++ )
    {
        const double a = k * C_2PI / 8.0;
        const double x = c.x + std::sin(a) * 300.0, z = c.z + std::cos(a) * 300.0;
        double top, ground;
        if ( !TopSurface(yw, x, z, &top) || !TerrainHigh(yw, x, z, &ground) || top < ground - ROOF_TOLERANCE )
            continue;
        lt++;
        lifted += strcmp(Verdict(yw, robo, type, vec3d(x, top + 40.0, z), &d, &rc), "lifted") == 0;
        dt++;
        const char *v = Verdict(yw, robo, type, vec3d(x, top + radius + LIFT_MARGIN + LiftLimit(radius) + 20.0, z), &d, &rc);
        deep += strcmp(v, "too deep") == 0;
    }
    printf("[RORD] probe: 40 under open ground, 8 directions: %d of %d lifted and accepted\n", lifted, lt);
    printf("[RORD] probe: deeper than the lift limit (%.0f) under open ground: %d of %d refused as too deep\n",
           LiftLimit(radius) + 20.0, deep, dt);
    // buildings: the topmost surface more than ROOF_TOLERANCE above the ground at that spot
    int roofs = 0, roofRefused = 0, beside = 0, besideOk = 0;
    for ( double dz = -rcAll; dz <= rcAll; dz += 60.0 )
        for ( double dx = -rcAll; dx <= rcAll; dx += 60.0 )
        {
            if ( dx * dx + dz * dz > (rcAll - 20.0) * (rcAll - 20.0) )
                continue;
            const double x = c.x + dx, z = c.z + dz;
            double top, ground;
            if ( !TopSurface(yw, x, z, &top) || !TerrainHigh(yw, x, z, &ground) || top >= ground - ROOF_TOLERANCE )
                continue;
            const char *v = Verdict(yw, robo, type, vec3d(x, top + 20.0, z), &d, &rc);
            roofs++;
            roofRefused += !Accepted(v);
            if ( roofs <= 2 || (Accepted(v) && roofs - roofRefused <= 3) )
                printf("[RORD] probe: 20 under a building's top at %.0f,%.0f,%.0f (%.0f over the ground): %s\n", x, top + 20.0,
                       z, ground - top, v);
            // beside it in the open: 60 over open ground within 120 of the building spot (walls and corners)
            const double off[8][2] = {{120, 0}, {-120, 0}, {0, 120}, {0, -120}, {85, 85}, {-85, 85}, {85, -85}, {-85, -85}};
            for ( auto &o : off )
            {
                const double bx = x + o[0], bz = z + o[1];
                double btop, bground;
                if ( !TopSurface(yw, bx, bz, &btop) || !TerrainHigh(yw, bx, bz, &bground) || btop < bground - ROOF_TOLERANCE )
                    continue;   // not open ground
                const char *bv = Verdict(yw, robo, type, vec3d(bx, btop - 60.0, bz), &d, &rc);
                if ( d > rc )
                    continue;
                beside++;
                besideOk += Accepted(bv);
                if ( !Accepted(bv) && beside - besideOk <= 3 )
                    printf("[RORD] probe: beside a building at %.0f,%.0f,%.0f refused: %s\n", bx, btop - 60.0, bz, bv);
            }
        }
    printf("[RORD] probe: buildings within reach: %d spots under their tops, %d refused; %d clear spots beside them "
           "(walls, corners), %d accepted\n", roofs, roofRefused, beside, besideOk);
    n = 0;
    int ok = 0;
    for ( NC_STACK_ypabact *u : yw->_unitsList )
    {
        auto one = [&](NC_STACK_ypabact *k) {
            if ( k == robo || !Alive(k) || k->_bact_type == BACT_TYPES_MISSLE || (k->_bact_type == BACT_TYPES_GUN && k->_parent == robo) )
                return;
            const char *v = Verdict(yw, robo, type, k->_position, &d, &rc);
            if ( d > rc )
                return;
            n++;
            ok += Accepted(v);
        };
        one(u);
        for ( NC_STACK_ypabact *k : u->_kidList )
        {
            one(k);
            for ( NC_STACK_ypabact *kk : k->_kidList )
                one(kk);
        }
    }
    printf("[RORD] probe: on other units within reach: %d of %d accepted (no unit test, as the local click)\n", ok, n);
}

// sink <type>: what the 1998 game does with a vehicle made under the ground: a New Squad click straight into the
// station's click path (no loop) 40 under the ground in front of it, then the new leader's height against the ground
// every 10 frames for 3 s
uint32_t s_sinkGid = 0;
int s_sinkFrames = 0;
std::vector<uint32_t> s_sinkBefore;

// one scripted click into the frame's interface message (as ypaworld_func64__sub21__sub5 fills it), or an order
// record straight to the host's door (inject, flood, junk: what a network peer could send)
void ScriptItem(NC_STACK_ypaworld *yw, const std::string &line)
{
    std::vector<std::string> w;
    {
        std::string cur;
        for ( char c : line + " " )
        {
            if ( c == ' ' )
            {
                if ( !cur.empty() )
                    w.push_back(cur);
                cur.clear();
            }
            else
                cur += c;
        }
    }
    if ( w.empty() || !yw->_userRobo )
        return;
    NC_STACK_yparobo *robo = static_cast<NC_STACK_yparobo *>(yw->_userRobo);
    update_msg &m = yw->_updateMessage;
    const std::string &cmd = w[0];
    int x = 0, y = 0;
    printf("[RORD] t=%d script: %s\n", yw->_timeStamp, line.c_str());

    if ( cmd == "inject" && w.size() >= 3 )
    {
        // inject <seat> <action> ...: a record built here, delivered as from that seat
        Order o;
        static uint32_t injected = 0;
        o.seq = 0x70000000u + ++injected;   // unique, apart from the guest's own numbers
        const int seat = atoi(w[1].c_str());
        const std::string &a = w[2];
        if ( a == "move" && w.size() >= 5 && Sector(yw, w[4], &x, &y) )
        {
            o.action = ACT_MOVE;
            o.squad = ScriptGid(yw, w[3]);
            o.sx = (uint16_t)x;
            o.sy = (uint16_t)y;
            const vec3d c = World::SectorIDToCenterPos3(Common::Point(x, y));
            o.px = c.x;
            o.pz = c.z;
        }
        else if ( a == "attack" && w.size() >= 5 )
        {
            o.action = ACT_ATTACK_UNIT;
            o.squad = ScriptGid(yw, w[3]);
            o.unit = (uint32_t)strtoul(w[4].c_str(), nullptr, 10);
        }
        else if ( a == "new" && w.size() >= 4 )
        {
            // inject <seat> new <type> [down|far]: beside the station as the script's click, or straight down 270 (in
            // the ground under a low station), or 2000 away (out of the creation search's reach)
            o.action = ACT_NEW_SQUAD;
            o.type = (uint16_t)atoi(w[3].c_str());
            o.px = robo->_position.x + robo->_rotation.m20 * 300.0;
            o.py = robo->_position.y;
            o.pz = robo->_position.z + robo->_rotation.m22 * 300.0;
            if ( w.size() >= 5 && w[4] == "down" )
            {
                // 40 below the ground under the station (y grows downwards): inside the terrain
                ypaworld_arg136 g;
                g.stPos = vec3d(robo->_position.x, -50000.0, robo->_position.z);
                g.vect = vec3d(0, 100000.0, 0);
                g.flags = 0;
                yw->ypaworld_func136(&g);
                o.px = robo->_position.x;
                o.py = (g.isect ? g.isectPos.y : robo->_position.y + 300.0) + 40.0;
                o.pz = robo->_position.z;
            }
            else if ( w.size() >= 5 && w[4] == "far" )
            {
                o.px = robo->_position.x + robo->_rotation.m20 * 2000.0;
                o.pz = robo->_position.z + robo->_rotation.m22 * 2000.0;
            }
            // the ground under the point (evidence for the placement check)
            ypaworld_arg136 g;
            g.stPos = vec3d(o.px, -50000.0, o.pz);
            g.vect = vec3d(0, 100000.0, 0);
            g.flags = 0;
            yw->ypaworld_func136(&g);
            const double reach = o.type < yw->_vhclProtos.size()
                               ? CreateReach(yw->_vhclProtos[o.type].radius, robo->_viewer_position.length()) : 0.0;
            printf("[RORD] script: new at %.0f,%.0f,%.0f, ground there at y=%.0f (station y=%.0f), %.0f from the station, "
                   "creation reach %.0f\n", o.px, o.py, o.pz, g.isect ? g.isectPos.y : 0.0, robo->_position.y,
                   (vec3d(o.px, o.py, o.pz) - robo->_position).length(), reach);
        }
        else if ( a == "build" && w.size() >= 5 && Sector(yw, w[4], &x, &y) )
        {
            o.action = ACT_BUILD;
            o.type = (uint16_t)atoi(w[3].c_str());
            o.sx = (uint16_t)x;
            o.sy = (uint16_t)y;
            const vec3d c = World::SectorIDToCenterPos3(Common::Point(x, y));
            o.px = c.x;
            o.pz = c.z;
        }
        else
            return;
        Deliver(seat, o);
        return;
    }
    if ( cmd == "flood" && w.size() >= 4 )
    {
        // flood <seat> <n> <squad>: n moves to the squad's own sector at once (rate limit, queue limit)
        const int seat = atoi(w[1].c_str()), n = atoi(w[2].c_str());
        NC_STACK_ypabact *sq = ScriptSquad(yw, w[3]);
        if ( !sq )
            return;
        for ( int i = 0; i < n; i++ )
        {
            Order o;
            o.action = ACT_MOVE;
            o.seq = 0x60000000u + (uint32_t)i;
            o.squad = sq->_gid;
            o.sx = (uint16_t)sq->_cellId.x;
            o.sy = (uint16_t)sq->_cellId.y;
            const vec3d c = World::SectorIDToCenterPos3(sq->_cellId);
            o.px = c.x;
            o.pz = c.z;
            Deliver(seat, o);
        }
        return;
    }
    if ( cmd == "sink" && w.size() >= 2 )
    {
        const int t = atoi(w[1].c_str());
        if ( t < 0 || (size_t)t >= yw->_vhclProtos.size() || m.user_action != World::DOACTION_0 )
            return;
        vec3d at = robo->_position;
        at.x += robo->_rotation.m20 * 300.0;
        at.z += robo->_rotation.m22 * 300.0;
        double top = at.y;
        TopSurface(yw, at.x, at.z, &top);
        at.y = top + 40.0;
        printf("[RORD] sink: a New Squad click 40 under the ground at %.0f,%.0f,%.0f (ground %.0f)\n", at.x, at.y, at.z, top);
        m.user_action = World::DOACTION_ADD_UNIT1;
        m.protoID = t;
        m.target_point = at;
        m.energy = dround(yw->sub_4498F4() * (2 * yw->_vhclProtos[t].energy));
        s_sinkBefore = KidIds(robo);
        s_sinkGid = 0;
        s_sinkFrames = 1;
        return;
    }
    if ( cmd == "probe" && w.size() >= 2 )
    {
        ProbePlacement(yw, robo, atoi(w[1].c_str()));
        return;
    }
    if ( cmd == "rjunk" && w.size() >= 2 )
    {
        // rjunk <n>: n bad result records at the guest's door (random bytes, right-length junk, answers to nothing)
        const int n = atoi(w[1].c_str());
        uint32_t s = 777;
        for ( int i = 0; i < n; i++ )
        {
            s = s * 1103515245u + 12345u;
            std::vector<uint8_t> b(i % 2 ? RESULT_BYTES : (s >> 16) % 40);
            for ( uint8_t &c : b )
            {
                s = s * 1103515245u + 12345u;
                c = (uint8_t)(s >> 16);
            }
            if ( i % 4 == 1 )
            {
                Result r;   // well formed, for an order never sent
                r.action = ACT_MOVE;
                r.why = WHY_OK;
                r.seq = 0x50000000u + (uint32_t)i;
                EncodeResult(r, &b);
            }
            DeliverResult(yw, b.data(), b.size());
        }
        return;
    }
    if ( cmd == "junk" && w.size() >= 3 )
    {
        // junk <seat> <n>: n random byte strings (random lengths 0..64) at the host's door
        const int seat = atoi(w[1].c_str()), n = atoi(w[2].c_str());
        uint32_t s = 12345;
        for ( int i = 0; i < n; i++ )
        {
            s = s * 1103515245u + 12345u;
            std::vector<uint8_t> b((s >> 16) % 65);
            for ( uint8_t &c : b )
            {
                s = s * 1103515245u + 12345u;
                c = (uint8_t)(s >> 16);
            }
            if ( i % 3 == 0 && b.size() >= 2 )
            {
                b.resize(ORDER_BYTES);   // the right length and header, random fields
                b[0] = VERSION;
                b[1] = KIND_ORDER;
            }
            DeliverOrder(seat, b.data(), b.size());
        }
        return;
    }

    // clicks: only into a frame where the interface made none
    if ( m.user_action != World::DOACTION_0 )
    {
        printf("[RORD] script: the interface already has a click this frame; %s skipped\n", cmd.c_str());
        return;
    }
    if ( cmd == "new" && w.size() >= 2 )
        ScriptNewSquad(yw, atoi(w[1].c_str()));
    else if ( cmd == "newrace" && w.size() >= 3 )
    {
        // newrace <t1> <t2>: a New Squad now, and a second one in the frame the first one's answer arrives (mode 2)
        if ( ScriptNewSquad(yw, atoi(w[1].c_str())) )
        {
            s_race.armed = true;
            s_race.seq = s_seq + 1;   // the number the guest gives this click when it sends it, later in this frame
            s_race.type = atoi(w[2].c_str());
        }
    }
    else if ( cmd == "uiclick" )
    {
        // a click on a free spot in front of the station, doing what the bar's current mode does with it
        printf("[RORD] t=%d script: uiclick in mode %d, selected squad index %d (command %u)\n", yw->_timeStamp,
               (int)bzda.field_1D0, yw->_activeCmdrRemapIndex, yw->_activeCmdrID);
        if ( bzda.field_1D0 == 4 && yw->_activeCmdrRemapIndex >= 0 && (size_t)yw->_activeCmdrRemapIndex < yw->_cmdrsRemap.size() )
        {
            NC_STACK_ypabact *sq = yw->_cmdrsRemap[yw->_activeCmdrRemapIndex];
            printf("[RORD] script: uiclick adds a WIESEL to squad %u\n", sq->_gid);
            m.user_action = World::DOACTION_ADD_UNIT2;
            m.selectBact = sq;
            m.protoID = 1;
            m.target_point = ScriptSpot(yw, robo);
            m.energy = dround(yw->sub_4498F4() * (2 * yw->_vhclProtos[1].energy));
        }
        else if ( bzda.field_1D0 == 2 )
            ScriptNewSquad(yw, 1);
        else
            printf("[RORD] script: uiclick in Select mode: nothing made, no energy spent\n");
    }
    else if ( cmd == "pick" && w.size() >= 2 )
    {
        // a squad picked in the squad list (its command id becomes the active one)
        NC_STACK_ypabact *sq = ScriptSquad(yw, w[1]);
        if ( sq )
            yw->_activeCmdrID = sq->_commandID;
    }
    else if ( cmd == "add" && w.size() >= 3 )
    {
        const int t = atoi(w[1].c_str());
        NC_STACK_ypabact *sq = ScriptSquad(yw, w[2]);
        if ( !sq || t < 0 || (size_t)t >= yw->_vhclProtos.size() )
            return;
        m.user_action = World::DOACTION_ADD_UNIT2;
        m.selectBact = sq;
        m.protoID = t;
        m.target_point = ScriptSpot(yw, robo);
        m.energy = dround(yw->sub_4498F4() * (2 * yw->_vhclProtos[t].energy));
    }
    else if ( (cmd == "move" || cmd == "wp" || cmd == "wpadd" || cmd == "wpafter" || cmd == "wpappend") && w.size() >= 3 &&
              Sector(yw, w[2], &x, &y) )
    {
        NC_STACK_ypabact *sq = ScriptSquad(yw, w[1]);
        if ( !sq || !SectorOk(yw, x, y) )
            return;
        m.user_action = cmd == "move" ? World::DOACTION_2 : cmd == "wp" ? World::DOACTION_WP_BEGIN
                      : cmd == "wpadd" ? World::DOACTION_WP_ADD : cmd == "wpafter" ? World::DOACTION_WP_AFTER
                      : World::DOACTION_WP_APPEND;
        m.selectBact = sq;
        SectorClick(yw, m, x, y);
    }
    else if ( cmd == "wpcycle" && w.size() >= 2 )
    {
        NC_STACK_ypabact *sq = ScriptSquad(yw, w[1]);
        if ( !sq )
            return;
        m.user_action = World::DOACTION_WP_CYCLE;
        m.selectBact = sq;
    }
    else if ( cmd == "attack" && w.size() >= 3 )
    {
        NC_STACK_ypabact *sq = ScriptSquad(yw, w[1]);
        NC_STACK_ypabact *t = w[2] == "nearest" ? NearestEnemy(yw) : UnitById(yw, (uint32_t)strtoul(w[2].c_str(), nullptr, 10));
        if ( !sq || !t )
        {
            printf("[RORD] script: attack: no squad or no target\n");
            return;
        }
        printf("[RORD] script: attack target %u (owner %d)\n", t->_gid, t->_owner);
        m.user_action = World::DOACTION_2;
        m.selectBact = sq;
        m.target_Sect = nullptr;
        m.target_Bact = t;
    }
    else if ( cmd == "aggr" && w.size() >= 3 )
    {
        // the squad list's bar: through the same check the interface makes
        NC_STACK_ypabact *sq = ScriptSquad(yw, w[1]);
        const int v = atoi(w[2].c_str());
        if ( sq && !GuestAggression(yw, sq, v) )
            sq->setBACT_aggression(v);
    }
    else if ( cmd == "build" && w.size() >= 3 && Sector(yw, w[2], &x, &y) )
    {
        if ( !SectorOk(yw, x, y) )
            return;
        m.user_action = World::DOACTION_6;
        m.protoID = atoi(w[1].c_str());
        SectorClick(yw, m, x, y);
    }
    else if ( cmd == "buildany" && w.size() >= 2 && Sector(yw, w[1], &x, &y) )
    {
        // a building the station's bar offers (the cheapest, or with "dear" the most expensive), at that sector
        if ( !SectorOk(yw, x, y) )
            return;
        const bool dear = w.size() >= 3 && w[2] == "dear";
        int best = -1;
        for ( int i = 0; i < bzda.field_8E4 && i < 128; i++ )
        {
            const int b = bzda.field_3DC[i];
            if ( b < 0 || (size_t)b >= yw->_buildProtos.size() )
                continue;
            if ( best < 0 || (dear ? yw->_buildProtos[b].Energy > yw->_buildProtos[best].Energy
                                   : yw->_buildProtos[b].Energy < yw->_buildProtos[best].Energy) )
                best = b;
        }
        printf("[RORD] script: the bar offers %d buildings; %s: %d (energy %d), battery %d\n", (int)bzda.field_8E4,
               dear ? "dearest" : "cheapest", best, best >= 0 ? (int)yw->_buildProtos[best].Energy : 0, robo->getROBO_battVehicle());
        if ( best < 0 )
            return;
        m.user_action = World::DOACTION_6;
        m.protoID = best;
        SectorClick(yw, m, x, y);
    }
    else if ( cmd == "beamedge" && w.size() >= 2 && Sector(yw, w[1], &x, &y) )
    {
        // a beam click claiming sector x, y at half a unit outside its west edge (in the neighbour), or with "in" half
        // a unit inside it: the host must judge the sector the point lies in
        if ( !SectorOk(yw, x, y) )
            return;
        const bool in = w.size() >= 3 && w[2] == "in";
        m.user_action = World::DOACTION_10;
        SectorClick(yw, m, x, y);
        m.target_point.x = x * World::CVSectorLength + (in ? 0.5 : -0.5);
        printf("[RORD] script: beam at x=%.1f claiming sector %d,%d (%s its edge)\n", m.target_point.x, x, y, in ? "inside" : "outside");
    }
    else if ( cmd == "movekid" && w.size() >= 3 )
    {
        // the first member of squad <from> joins squad <into> (the squad list's single drag); remembered for clickkid
        NC_STACK_ypabact *from = w[1] == "older" ? nullptr : ScriptSquad(yw, w[1]);
        if ( w[1] == "older" )   // the second newest squad
        {
            NC_STACK_ypabact *newest = ScriptSquad(yw, "newest");
            for ( NC_STACK_ypabact *c : robo->_kidList )
                if ( c != newest && c->_bact_type != BACT_TYPES_GUN && Alive(c) && c->_parent == robo && (!from || c->_gid > from->_gid) )
                    from = c;
        }
        NC_STACK_ypabact *into = ScriptSquad(yw, w[2]);
        if ( !from || !into || from == into || from->_kidList.empty() )
        {
            printf("[RORD] script: movekid: no member to move (%s -> %s)\n", w[1].c_str(), w[2].c_str());
            return;
        }
        NC_STACK_ypabact *kid = from->_kidList.front();
        s_scriptKid = kid->_gid;
        printf("[RORD] script: movekid: unit %u of squad %u (squad id %u) to squad %u (squad id %u)\n", kid->_gid, from->_gid,
               kid->_commandID, into->_gid, into->_commandID);
        if ( !GuestRegroup(yw, kid, into, RG_MERGE_ONE) )
        {
            bact_arg109 a;
            a.field_0 = 4;
            a.field_4 = kid;
            into->ReorganizeGroup(&a);
        }
    }
    else if ( cmd == "clickkid" && w.size() >= 2 && Sector(yw, w[1], &x, &y) && s_scriptKid )
    {
        // a click on the moved unit selects the squad its squad id names (yw_game_ui.cpp, DOACTION_8), then a move order
        NC_STACK_ypabact *kid = UnitById(yw, s_scriptKid);
        NC_STACK_ypabact *sel = nullptr;
        for ( NC_STACK_ypabact *c : yw->_cmdrsRemap )
            if ( kid && c->_commandID == kid->_commandID )
                sel = c;
        printf("[RORD] script: clickkid: unit %u has squad id %u here -> squad %u (its parent here %u)\n", s_scriptKid,
               kid ? kid->_commandID : 0, sel ? sel->_gid : 0, kid && kid->_parent ? kid->_parent->_gid : 0);
        if ( !sel || !SectorOk(yw, x, y) )
            return;
        m.user_action = World::DOACTION_2;
        m.selectBact = sel;
        SectorClick(yw, m, x, y);
    }
    else if ( cmd == "beam" && w.size() >= 2 && Sector(yw, w[1], &x, &y) )
    {
        if ( !SectorOk(yw, x, y) )
            return;
        m.user_action = World::DOACTION_10;
        SectorClick(yw, m, x, y);
    }
    else if ( cmd == "merge" )
    {
        // a squad list change (not an order): refused on a guest, nothing done here either way
        GuestRefusesLocal(yw);
    }
}
}
#endif

#ifdef UA_TEST_HOOKS
uint8_t TestRunNow(NC_STACK_ypaworld *yw, int seat, Order o)
{
    if ( !IsHost() || !yw->_userRobo )
        return WHY_NO_STATION;
    o.seq = 990000 + (uint32_t)(yw->_timeStamp % 9999);
    uint32_t made = 0;
    const uint8_t why = Execute(yw, static_cast<NC_STACK_yparobo *>(yw->_userRobo), seat, o, &made);
    printf("[RORD] t=%d test: seat %d's %s run now -> %s\n", yw->_timeStamp, seat, ActionName(o.action), WhyName(why));
    return why;
}
#endif

void TestFrame(NC_STACK_ypaworld *yw)
{
#ifdef UA_TEST_HOOKS
    // test runs only: in a mission on this machine alone, or on a shared station's guest (its clicks go to the host)
    if ( yw->_isNetGame && !IsGuest() )
        return;
    static int lastLevel = -1, lastT = -1, t0 = 0;
    static std::vector<std::pair<int, std::string>> plan;
    static size_t next = 0;
    if ( yw->_levelInfo.LevelID != lastLevel || yw->_timeStamp < lastT )
    {
        lastLevel = yw->_levelInfo.LevelID;
        t0 = yw->_timeStamp;   // script times count from the mission's first frame here
        plan.clear();
        next = 0;
        const char *loop = getenv("UA_RORD_LOOP");
        if ( loop && (atoi(loop) == 1 || atoi(loop) == 2) && (!IsGuest() || g_loopback) )
        {
            g_loopback = true;
            g_loopMode = atoi(loop);
            s_late.clear();
            if ( const char *late = getenv("UA_RORD_LATE") )
                s_lateFrames = std::max(0, atoi(late));
            s_yw = yw;
            BindGuest(LoopSend, nullptr);
            BindHost(LoopReply, nullptr);
            printf("[RORD] loopback on (level %d, mode %d): this machine's clicks go through the guest order path\n",
                   lastLevel, g_loopMode);
        }
        if ( const char *e = getenv("UA_RORD_SCRIPT") )
        {
            std::string all = e, item;
            all += ';';
            for ( char c : all )
            {
                if ( c != ';' )
                {
                    item += c;
                    continue;
                }
                const size_t colon = item.find(':');
                if ( colon != std::string::npos )
                    plan.push_back({atoi(item.c_str()), item.substr(colon + 1)});
                item.clear();
            }
            printf("[RORD] script: %zu items (level %d)\n", plan.size(), lastLevel);
            if ( yw->_userRobo )
            {
                std::string v;
                for ( size_t i = 0; i < yw->_vhclProtos.size(); i++ )
                    if ( yw->_vhclProtos[i].disable_enable_bitmask & (1 << yw->_userRobo->_owner) )
                        v += fmt::sprintf(" %zu:%s(%d)", i, yw->_vhclProtos[i].name.c_str(),
                                          dround(yw->sub_4498F4() * (2 * yw->_vhclProtos[i].energy)));
                printf("[RORD] station %u owner %d at %d-%d, map %dx%d, vehicle battery %d; vehicles%s\n", yw->_userRobo->_gid,
                       yw->_userRobo->_owner, yw->_userRobo->_cellId.x, yw->_userRobo->_cellId.y, yw->_mapSize.x, yw->_mapSize.y,
                       static_cast<NC_STACK_yparobo *>(yw->_userRobo)->getROBO_battVehicle(), v.c_str());
            }
        }
    }
    lastT = yw->_timeStamp;
    if ( g_loopback )
        s_yw = yw;
    if ( s_sinkFrames > 0 && yw->_userRobo )
    {
        // the sink aid's vehicle (made by last frame's click): its height against the ground
        if ( !s_sinkGid )
            s_sinkGid = Orders::NewLeader(s_sinkBefore, KidIds(yw->_userRobo));
        NC_STACK_ypabact *u = UnitById(yw, s_sinkGid);
        if ( u && (s_sinkFrames - 1) % 10 == 0 )
        {
            double top = 0.0;
            TopSurface(yw, u->_position.x, u->_position.z, &top);
            printf("[RORD] sink: frame %d: unit %u status %d y %.1f, ground %.1f (%s by %.1f)\n", s_sinkFrames - 1, u->_gid,
                   u->_status, u->_position.y, top, u->_position.y > top ? "under" : "over", std::fabs(u->_position.y - top));
        }
        if ( ++s_sinkFrames > 181 )
            s_sinkFrames = 0;
    }
    if ( g_loopMode == 2 )
    {
        // late answers, and what the squad list has selected (the New Squad wait's evidence)
        s_loopFrame++;
        while ( !s_late.empty() && s_late.front().due <= s_loopFrame )
        {
            const std::vector<uint8_t> b = s_late.front().bytes;
            s_late.pop_front();
            DeliverResult(yw, b.data(), b.size());
            Result r;
            if ( s_race.armed && DecodeResult(b.data(), b.size(), &r) == DEC_OK && r.seq == s_race.seq &&
                 ScriptNewSquad(yw, s_race.type) )
            {
                s_race.armed = false;
                printf("[RORD] t=%d script: second New Squad (type %d) in the frame the first one's answer arrived\n",
                       yw->_timeStamp, s_race.type);
            }
        }
        static uint32_t shown = 0xFFFFFFFFu;
        if ( yw->_activeCmdrID != shown )
        {
            shown = yw->_activeCmdrID;
            uint32_t gid = 0;
            for ( NC_STACK_ypabact *c : yw->_userRobo->_kidList )
                if ( c->_commandID == shown )
                    gid = c->_gid;
            printf("[RORD] t=%d selected squad: command %u (leader %u)%s\n", yw->_timeStamp, shown, gid,
                   s_wait.Holds() ? ", new squad in flight" : "");
        }
    }
    // one scripted click per frame (a click is one per frame); records (inject, flood, junk) do not wait
    while ( next < plan.size() && yw->_timeStamp - t0 >= plan[next].first * 1000 )
    {
        const std::string &it = plan[next].second;
        const bool record = it.compare(0, 6, "inject") == 0 || it.compare(0, 5, "flood") == 0 || it.compare(0, 4, "junk") == 0 ||
                            it.compare(0, 5, "rjunk") == 0 || it.compare(0, 5, "probe") == 0;
        if ( !record && yw->_updateMessage.user_action != World::DOACTION_0 )
            break;
        ScriptItem(yw, it);
        next++;
        if ( !record )
            break;
    }
#else
    (void)yw;
#endif
}
}
