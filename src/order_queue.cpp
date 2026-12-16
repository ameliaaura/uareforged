// The order queue (order_queue.h): orders for a named station, run through that station's click path.
#include "order_queue.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>

#include "fmtlib/printf.h"
#include "relations.h"
#include "skirmish.h"
#include "yw.h"
#include "yparobo.h"
#include "station_flight_game.h"
#include "world/tools.h"

namespace Orders
{
static_assert((int)PURPOSE_CONSTRUCTING == (int)cellArea::PT_CONSTRUCTING &&
              (int)PURPOSE_POWERSTATION == (int)cellArea::PT_POWERSTATION &&
              (int)PURPOSE_TECHUPGRADE == (int)cellArea::PT_TECHUPGRADE && (int)PURPOSE_GATECLOSED == (int)cellArea::PT_GATECLOSED &&
              (int)PURPOSE_GATEOPENED == (int)cellArea::PT_GATEOPENED &&
              (int)PURPOSE_TECHDEACTIVE == (int)cellArea::PT_TECHDEACTIVE && (int)PURPOSE_STOUDSON == (int)cellArea::PT_STOUDSON,
              "sector purposes as in cellArea");
namespace
{
std::deque<Order> s_queue;
std::vector<Result> s_results;
int s_mission = 0;   // bumped by Clear(): an order never runs in another mission than the one it was given in
bool s_hold = false; // the player's hold for the allied station (SetHold)

bool Alive(const NC_STACK_ypabact *u)
{
    return u && u->_status != BACT_STATUS_DEAD && !(u->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2));
}

// the exact station: by unit id when the order names one, else the live station of the owner (test scripts)
NC_STACK_yparobo *Robo(NC_STACK_ypaworld *yw, int owner, uint32_t gid)
{
    for ( NC_STACK_ypabact *u : yw->_unitsList )
        if ( u->_bact_type == BACT_TYPES_ROBO && u->_owner == owner && Alive(u) && (!gid || u->_gid == gid) )
            return static_cast<NC_STACK_yparobo *>(u);
    return nullptr;
}

// the station's own squad: a squad leader under it, made by it, alive
NC_STACK_ypabact *SquadOf(NC_STACK_yparobo *robo, const Order &o)
{
    NC_STACK_ypabact *newest = nullptr;
    for ( NC_STACK_ypabact *c : robo->_kidList )
    {
        if ( c->_bact_type == BACT_TYPES_GUN || !Alive(c) || c->_owner != robo->_owner || c->_parent != robo ||
             c->_host_station != robo )
            continue;
        if ( o.squadNewest )
        {
            if ( !newest || c->_gid > newest->_gid )
                newest = c;
            continue;
        }
        if ( o.squadFirst || c->_gid == o.squad )
            return c;
    }
    return newest;
}

NC_STACK_ypabact *UnitById(NC_STACK_ypaworld *yw, uint32_t gid)
{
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

bool SectorOk(NC_STACK_ypaworld *yw, int x, int y)
{
    return x >= 0 && y >= 0 && yw->IsGamePlaySector(Common::Point(x, y));
}

// what the energy check of a click compares with (the station's vehicle or beam battery), minus the reserve
bool Affords(int cost, int battery, int reserve)
{
    return cost >= 0 && (long long)cost + reserve <= (long long)battery;
}

Result Done(const Order &o, Why w)
{
    Result r;
    r.tag = o.tag;
    r.source = o.source;
    r.order = o;
    r.why = w;
    return r;
}

std::vector<uint32_t> KidIds(const NC_STACK_ypabact *u)
{
    std::vector<uint32_t> v;
    for ( NC_STACK_ypabact *k : u->_kidList )
        v.push_back(k->_gid);
    return v;
}
}

NC_STACK_ypabact *Station(NC_STACK_ypaworld *yw, int owner)
{
    return yw ? Robo(yw, owner, 0) : nullptr;
}

bool SideSeesCell(int viewMask, int owner)
{
    return (viewMask & Relations::SightMask(owner)) != 0;
}

bool SideSees(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u, int owner)
{
    if ( !u || !u->_pSector || !yw->IsGamePlaySector(u->_cellId) || !SideSeesCell(u->_pSector->view_mask, owner) )
        return false;
    // not hidden from at least one owner whose sight this side shares
    const int mask = Relations::SightMask(owner);
    for ( int o = 1; o < Relations::MAX_OWNERS; o++ )
        if ( ((mask >> o) & 1) && !u->IsHiddenFor((uint8_t)o) )
            return true;
    return false;
}

bool Push(const Order &o)
{
    if ( s_queue.size() >= QUEUE_MAX )
    {
        s_results.push_back(Done(o, WHY_QUEUE_FULL));
        return false;
    }
    s_queue.push_back(o);
    s_queue.back().mission = s_mission;
    return true;
}

size_t Pending() { return s_queue.size(); }

int PendingOf(int source)
{
    int n = 0;
    for ( const Order &o : s_queue )
        n += o.source == source;
    return n;
}

void Cancel(int source)
{
    for ( auto it = s_queue.begin(); it != s_queue.end(); )
        it = it->source == source ? s_queue.erase(it) : it + 1;
}

void SetHold(bool on) { s_hold = on; }

void Clear()
{
    s_queue.clear();
    s_results.clear();
    s_mission++;
}

std::vector<Result> TakeResults()
{
    std::vector<Result> r;
    r.swap(s_results);
    return r;
}

Result Execute(NC_STACK_ypaworld *yw, const Order &o)
{
    std::string err;
    if ( !ShapeOk(o, &err) )
        return Done(o, WHY_TARGET);
    if ( o.mission >= 0 && o.mission != s_mission )
        return Done(o, WHY_NO_STATION);
    // test scripts may command any station, but only in a skirmish on this machine alone
    if ( o.source == SRC_SCRIPT && (yw->_isNetGame || !Skirmish::Active()) )
        return Done(o, WHY_NOT_ALLOWED);
    if ( o.source != SRC_SCRIPT && !o.stationGid )
        return Done(o, WHY_NOT_ALLOWED);
    NC_STACK_yparobo *robo = Robo(yw, o.owner, o.stationGid);
    if ( !robo || robo->_status != BACT_STATUS_NORMAL )
        return Done(o, WHY_NO_STATION);
    const bool players = robo == yw->_userRobo;
    // the teammate and the ally's answers command only an allied computer station, never the player's
    if ( o.source != SRC_SCRIPT &&
         (players || !yw->_userRobo || !Relations::Allied(yw->_userRobo->_owner, robo->_owner) || yw->_isNetGame) )
        return Done(o, WHY_NOT_ALLOWED);
    if ( Expired(o, yw->_timeStamp) )
        return Done(o, WHY_STALE);
    if ( HeldBack(o, s_hold) )
        return Done(o, WHY_BLOCKED);   // the player asked the ally to hold
    // the target is still what the order was for, as this side sees it now
    if ( o.intent != I_NONE && o.sx >= 0 )
    {
        if ( !SectorOk(yw, o.sx, o.sy) )
            return Done(o, WHY_TARGET);
        const cellArea &c = yw->SectorAt(o.sx, o.sy);
        if ( !SideSeesCell(c.view_mask, robo->_owner) || !StillFits(o.intent, Relations::Friendly(robo->_owner, c.owner), c.owner) )
            return Done(o, WHY_TARGET);
    }
    // what was offered is still there (the advertised unit in that sector and seen, the sector's owner and purpose)
    if ( (o.targetGid || o.targetOwner >= 0 || o.targetPurpose >= 0) && o.sx >= 0 )
    {
        if ( !SectorOk(yw, o.sx, o.sy) )
            return Done(o, WHY_TARGET);
        const cellArea &c = yw->SectorAt(o.sx, o.sy);
        bool unitThere = false;
        if ( o.targetGid )
        {
            NC_STACK_ypabact *t = UnitById(yw, o.targetGid);
            unitThere = Alive(t) && t->_cellId.x == o.sx && t->_cellId.y == o.sy && SideSees(yw, t, robo->_owner);
        }
        if ( !SideSeesCell(c.view_mask, robo->_owner) || !TargetStill(o, c.owner, c.PurposeType, unitThere) )
            return Done(o, WHY_TARGET);
    }

    update_msg m = yw->_updateMessage;
    m.selectBact = nullptr;
    m.target_Sect = nullptr;
    m.target_Bact = nullptr;
    m.energy = 0;
    m.protoID = 0;

    switch ( o.act )
    {
    case A_MOVE:
    {
        NC_STACK_ypabact *sq = SquadOf(robo, o);
        if ( !sq )
            return Done(o, WHY_NO_SQUAD);
        m.user_action = World::DOACTION_2;
        m.selectBact = sq;
        if ( o.unit )
        {
            // a unit target as a click finds it: alive, in the game area, seen by this side, not a friend
            NC_STACK_ypabact *t = UnitById(yw, o.unit);
            if ( !Alive(t) || Relations::Friendly(robo->_owner, t->_owner) || !SideSees(yw, t, robo->_owner) )
                return Done(o, WHY_TARGET);
            m.target_Bact = t;
        }
        else
        {
            if ( !SectorOk(yw, o.sx, o.sy) )
                return Done(o, WHY_TARGET);
            m.target_Sect = &yw->SectorAt(o.sx, o.sy);
            m.target_point = World::SectorIDToCenterPos3(Common::Point(o.sx, o.sy));
            m.target_point.y = m.target_Sect->height;
        }
        robo->_queuedMoveRouted = 1;
        robo->QueuedCommand(&m);
        // the click path could not route the squad there (a ground squad with no path): refused, not "done"
        return Done(o, robo->_queuedMoveRouted ? WHY_OK : WHY_BLOCKED);
    }

    case A_AGGR:
    {
        NC_STACK_ypabact *sq = SquadOf(robo, o);
        if ( !sq )
            return Done(o, WHY_NO_SQUAD);
        sq->setBACT_aggression(AggrLevelValue(o.level)); // as the keys 1..5 on a selected squad
        return Done(o, WHY_OK);
    }

    case A_NEW:
    {
        if ( o.type < 0 || (size_t)o.type >= yw->_vhclProtos.size() ||
             !(yw->_vhclProtos[o.type].disable_enable_bitmask & (1 << robo->_owner)) )
            return Done(o, WHY_TYPE);
        if ( !SectorOk(yw, o.sx, o.sy) )
            return Done(o, WHY_TARGET);
        const int each = (int)std::lround(yw->sub_4498F4() * 2 * yw->_vhclProtos[o.type].energy);
        if ( !Affords(each * o.count, robo->getROBO_battVehicle(), o.reserve) )
            return Done(o, WHY_ENERGY);

        // made beside the station (a click chooses a free spot near the pointer; the creation itself still refuses
        // a spot it cannot use)
        vec3d at = robo->_position;
        at.x += robo->_rotation.m20 * 150.0;
        at.z += robo->_rotation.m22 * 150.0;

        const std::vector<uint32_t> before = KidIds(robo);
        m.user_action = World::DOACTION_ADD_UNIT1;
        m.protoID = o.type;
        m.energy = each;
        m.target_point = at;
        robo->QueuedCommand(&m);
        // the leader is the one squad that was not there before (the click path puts it at the front of the list)
        const uint32_t leaderId = NewLeader(before, KidIds(robo));
        NC_STACK_ypabact *leader = nullptr;
        for ( NC_STACK_ypabact *c : robo->_kidList )
            if ( c->_gid == leaderId )
                leader = c;
        if ( !leaderId || !leader || leader->_bact_type == BACT_TYPES_GUN )
            return Done(o, WHY_BLOCKED);
        int made = 1;
        for ( int i = 1; i < o.count; i++ )
        {
            if ( !Affords(each, robo->getROBO_battVehicle(), o.reserve) )
                break;
            const size_t kids = leader->_kidList.size();
            update_msg a = m;
            a.user_action = World::DOACTION_ADD_UNIT2;
            a.selectBact = leader;
            a.target_point = at;
            a.target_point.x += 40.0 * i;
            robo->QueuedCommand(&a);
            if ( leader->_kidList.size() > kids )
                made++;
        }
        update_msg mv = m;
        mv.user_action = World::DOACTION_2;
        mv.selectBact = leader;
        mv.protoID = 0;
        mv.energy = 0;
        mv.target_Sect = &yw->SectorAt(o.sx, o.sy);
        mv.target_point = World::SectorIDToCenterPos3(Common::Point(o.sx, o.sy));
        mv.target_point.y = mv.target_Sect->height;
        robo->QueuedCommand(&mv);
        Result r = Done(o, WHY_OK);
        r.made = leaderId;
        r.units = made;
        return r;
    }

    case A_BUILD:
    {
        if ( o.type < 0 || (size_t)o.type >= yw->_buildProtos.size() ||
             !(yw->_buildProtos[o.type].EnableMask & (1 << robo->_owner)) )
            return Done(o, WHY_TYPE);
        if ( !SectorOk(yw, o.sx, o.sy) )
            return Done(o, WHY_TARGET);
        cellArea &c = yw->SectorAt(o.sx, o.sy);
        if ( !SideSeesCell(c.view_mask, robo->_owner) )
            return Done(o, WHY_TARGET);
        // the build click's rules (NC_STACK_ypaworld::UserActBuildCheck), for this station
        const Common::Point d = c.CellId.AbsDistance(robo->_cellId);
        const Why rule = BuildRule(c.owner, robo->_owner, d.x, d.y, c.PurposeType, yw->IsAnyBuildingProcess(robo->_owner),
                                   yw->_allowMultiBuildLevel, yw->_isNetGame);
        if ( rule != WHY_OK )
            return Done(o, rule);
        const int cost = (int)std::lround(yw->sub_4498F4() * yw->_buildProtos[o.type].Energy);
        if ( !Affords(cost, robo->getROBO_battVehicle(), o.reserve) )
            return Done(o, WHY_ENERGY);
        const int battery = robo->getROBO_battVehicle();
        m.user_action = World::DOACTION_6;
        m.protoID = o.type;
        m.energy = cost;
        m.target_Sect = &c;
        m.target_point = World::SectorIDToCenterPos3(c.CellId);
        robo->QueuedCommand(&m);
        // started = the click path charged the battery (ypaworld_func148 accepted it)
        return Done(o, robo->getROBO_battVehicle() < battery || cost == 0 ? WHY_OK : WHY_BLOCKED);
    }

    case A_BEAM:
    {
        if ( !SectorOk(yw, o.sx, o.sy) )
            return Done(o, WHY_TARGET);
        cellArea &c = yw->SectorAt(o.sx, o.sy);
        if ( StationFlightGame::Hosts(robo) )
        {
            // a shared mission on Flies: the order flies the station there with the flight's own checks; it started when
            // the station is in the air now (src/station_flight_game.h)
            const vec3d at = World::SectorIDToCenterPos3(c.CellId);
            if ( StationFlightGame::OrderCheck(yw, robo, at.x, at.z) != StationFlight::FLY_OK )
                return Done(o, WHY_BLOCKED);
            m.user_action = World::DOACTION_10;
            m.energy = 0;
            m.target_Sect = &c;
            m.target_point = at;
            m.target_point.y = c.height - robo->_height;
            robo->QueuedCommand(&m);
            return Done(o, StationFlightGame::InAir(robo) ? WHY_OK : WHY_BLOCKED);
        }
        if ( robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE )
            return Done(o, WHY_BLOCKED);
        // the beam click's rules (NC_STACK_ypaworld::ypaworld_func64__sub21__sub3) at the sector's centre
        vec3d to = World::SectorIDToCenterPos3(c.CellId);
        float lo = 100000.0, hi = -100000.0;
        ypaworld_arg136 probe;
        probe.vect = vec3d(0, 50000.0, 0);
        probe.flags = 0;
        for ( int j = -3; j <= 3; j++ )
            for ( int i = -3; i <= 3; i++ )
            {
                probe.stPos = vec3d(to.x - j * 57.14285714285715, -25000.0, to.z - i * 57.14285714285715);
                yw->ypaworld_func136(&probe);
                if ( probe.isect )
                {
                    lo = std::min(lo, (float)probe.isectPos.y);
                    hi = std::max(hi, (float)probe.isectPos.y);
                }
            }
        if ( lo >= 100000.0 )
            return Done(o, WHY_BLOCKED);   // the probe found no ground there: the click refuses that too
        to.y = lo;
        const float dist = (to - robo->_position).length();
        const int cost = BeamCost(dist, c.PurposeType, c.owner, robo->_owner);
        bool other = false;
        for ( NC_STACK_ypabact *u : c.unitsList )
            other = other || (u->_bact_type == BACT_TYPES_ROBO && u->_status != BACT_STATUS_DEAD && u->_owner != robo->_owner);
        const Why rule = BeamRule(SideSeesCell(c.view_mask, robo->_owner), c.PurposeType, dist, cost, robo->getROBO_battBeam(),
                                  o.reserve, other, hi - lo, to.x, to.z, yw->_mapLength.x, yw->_mapLength.y);
        if ( rule != WHY_OK )
            return Done(o, rule);
        to.y = lo - robo->_height;   // the landing height, as the click sets it
        m.user_action = World::DOACTION_10;
        m.energy = cost;
        m.target_Sect = &c;
        m.target_point = to;
        robo->QueuedCommand(&m);
        return Done(o, (robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE) ? WHY_OK : WHY_BLOCKED);
    }

    default:
        return Done(o, WHY_TARGET);
    }
}

void Run(NC_STACK_ypaworld *yw)
{
    if ( s_queue.empty() )
        return;
    // a few per frame: a long script never costs one frame much
    for ( int n = 0; n < 4 && !s_queue.empty(); n++ )
    {
        const Order o = s_queue.front();
        s_queue.pop_front();
        const Result r = Execute(yw, o);
        if ( o.source == SRC_SCRIPT )
        {
            printf("[ORDERS] t=%d %s -> %s%s\n", yw->_timeStamp, Format(o).c_str(), r.ok() ? "done" : WhyName(r.why),
                   o.act == A_NEW && r.ok() ? fmt::sprintf(" (leader %u, %d of %d made)", r.made, r.units, o.count).c_str() : "");
            fflush(stdout);
        }
        s_results.push_back(r);
        if ( s_results.size() > 32 )
            s_results.erase(s_results.begin());
    }
}

void ScriptUpdate(NC_STACK_ypaworld *yw)
{
#ifdef UA_TEST_HOOKS
    // UA_ORDERS="<game s>:<order>;..." (test runs; read once per mission): only in a skirmish on this machine alone;
    // anywhere else nothing is read, logged or run
    if ( !Skirmish::Active() || yw->_isNetGame )
        return;
    static int lastLevel = -1, lastT = -1;
    static std::vector<std::pair<int, std::string>> plan;
    static size_t next = 0;
    if ( yw->_levelInfo.LevelID != lastLevel || yw->_timeStamp < lastT )
    {
        lastLevel = yw->_levelInfo.LevelID;
        plan.clear();
        next = 0;
        if ( const char *e = getenv("UA_ORDERS") )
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
            printf("[ORDERS] script: %zu orders\n", plan.size());
            // the type numbers a script may use, per station
            for ( NC_STACK_ypabact *r : yw->_unitsList )
            {
                if ( r->_bact_type != BACT_TYPES_ROBO )
                    continue;
                std::string v, b;
                for ( size_t i = 0; i < yw->_vhclProtos.size(); i++ )
                    if ( yw->_vhclProtos[i].disable_enable_bitmask & (1 << r->_owner) )
                        v += " " + std::to_string(i) + ":" + yw->_vhclProtos[i].name;
                for ( size_t i = 0; i < yw->_buildProtos.size(); i++ )
                    if ( yw->_buildProtos[i].EnableMask & (1 << r->_owner) )
                        b += " " + std::to_string(i) + ":" + yw->_buildProtos[i].Name;
                printf("[ORDERS] station %d at %d-%d: vehicles%s; buildings%s\n", r->_owner, r->_cellId.x, r->_cellId.y,
                       v.c_str(), b.c_str());
            }
        }
    }
    lastT = yw->_timeStamp;
    while ( next < plan.size() && yw->_timeStamp >= plan[next].first * 1000 )
    {
        Order o;
        std::string err;
        if ( Parse(plan[next].second, &o, &err) )
        {
            o.source = SRC_SCRIPT;
            o.tag = (int)next;
            Push(o);
        }
        else
            printf("[ORDERS] t=%d refused \"%s\": %s\n", yw->_timeStamp, plan[next].second.c_str(), err.c_str());
        next++;
    }
#else
    (void)yw;
#endif
}
}
