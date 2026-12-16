// The engine side of the Host Station's movement in a shared co-op campaign (src/station_flight_game.h; rules
// src/station_flight.h).
//
// 2026-12-06: the flight's look ahead (Top, LookAhead), its turn (Turn, ViewKeep) and the frame (Update) are adapted in
// part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (its NC_STACK_yparobo::CoopFlyTop, CoopFlyTurn,
// CoopViewKeep and CoopFlyUpdate), rebuilt on this game's session option, one-pilot rule and order checks.
#include "station_flight_game.h"
#include "station_turn_game.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "coop_chat.h"
#include "coop_control.h"
#include "remote_orders.h"
#include "shared_play.h"
#include "coop_manifest_net.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "log.h"
#include "net_seats.h"
#include "net_shared.h"
#include "yparobo.h"
#include "yw.h"
#include "yw_net.h"

#ifdef UA_TEST_HOOKS
#include <unistd.h>
#endif

namespace StationFlightGame
{
bool g_flies = false;

namespace
{
using StationFlight::Flight;

uint8_t s_host = StationFlight::TELEPORTS;      // the host's choice in this session
uint8_t s_mission = StationFlight::TELEPORTS;   // the running mission's (fixed at its start)
bool s_inMission = false;
bool s_announced = false;
NC_STACK_ypaworld *s_yw = nullptr;
int s_orderSeat = 0;

// the host's flight of the shared station in this mission
struct Air
{
    uint32_t gid = 0;
    Flight f;
    double vx = 0.0, vz = 0.0;   // horizontal velocity
    double vy = 0.0;             // vertical speed of the hover height
    double wantY = 0.0;          // the hover height it goes for (up is -y)
    double maxSpd = 0.0;         // the fastest what lies ahead allows
    int probeMs = 0;             // to the next look ahead
    int ms = 0;                  // in the air on this leg
    bool flown = false;          // it has flown in this mission (from is valid)
    vec3d from;                  // its last take-off point that was not on a gate (y: the hover height)
    int turnSide = 0, turnMs = 0;
    int legs = 0, stops = 0;
    vec3d lastClear;             // its last pose with the hull clear
    bool blockLogged = false;
    uint32_t retreatWall = 0;    // the last refresh of the squads retreating to it
    bool retreatDue = false;
    bool low = false;            // (test aid "low": no climbing on this leg)
    int winMs = 0;               // the headway window (simulated ms) ...
    double winProgress = 0.0;    // ... its progress toward the destination ...
    double winClimb = 0.0;       // ... and its height change
    int settleBlockMs = 0;       // a settle held back from coming down, in a row (simulated ms)
    vec3d blockAt;               // where the current blockage began
};
Air s_air;
constexpr double kClearAway = 50.0;   // a blockage is over once the hull moved this far from where it began
constexpr double kHeadway = 30.0;     // less progress and height change than this in kBlockedLimitMs: no headway
#ifdef UA_TEST_HOOKS
bool s_testLongFrame = false;   // test aid "longframe": the next flight frame counts 500 ms
double s_testBlast = 0.0;       // test aid "blast <speed>": a blast's push on the next flight frame
struct Cost { double us = 0.0, max = 0.0; int frames = 0; uint32_t wall0 = 0; int netFrames = 0; };
Cost s_cost;                    // the flight's own work per frame and the frames' wall time, per log line
#endif
StationFlight::SeqFence s_fence;   // each seat's newest flight order run (the host)
#ifdef UA_TEST_HOOKS
bool s_testLow = false;            // (test aid: the next order's leg flies low)
#endif

void Log(const std::string &s)
{
#ifdef UA_TEST_HOOKS
    printf("[FLY] %s\n", s.c_str());
    fflush(stdout);
    ypa_log_out("[FLY] %s\n", s.c_str());
#else
    (void)s;
#endif
}

bool OnGate(const cellArea *c)
{
    return c && (c->PurposeType == cellArea::PT_GATEOPENED || c->PurposeType == cellArea::PT_GATECLOSED);
}

// the hull's horizontal reach (its script radius, kept within sane bounds)
double HullRadius(const NC_STACK_yparobo *robo)
{
    return std::max(100.0, std::min(600.0, (double)robo->_radius));
}

// ---- what is near the flight: one scan per look ahead, one per frame for the hull's pieces --------------------------
// A unit the hull keeps clear of: alive and solid, not this station, its own guns, a missile, nor one of the players'
// own side (their docking and retreating vehicles come close to it as they always did: they never pin the station)
bool Blocker(const NC_STACK_yparobo *robo, const NC_STACK_ypabact *u)
{
    return u != robo && u->_bact_type != BACT_TYPES_ROBO && u->_bact_type != BACT_TYPES_MISSLE && u->_status != BACT_STATUS_DEAD &&
           u->_status != BACT_STATUS_CREATE && u->_status != BACT_STATUS_BEAM && !(u->_status_flg & BACT_STFLAG_DEATH1) &&
           u->_owner != robo->_owner && !(u->_bact_type == BACT_TYPES_GUN && u->_parent == robo);
}
struct Near
{
    std::vector<NC_STACK_ypabact *> units;      // blockers (Blocker)
    std::vector<NC_STACK_ypabact *> stations;   // other live stations (it keeps 750 over them)
};
Near s_probeNear, s_frameNear;
// every blocker and station within `reach` of (x, z), from the sector lists around it (scanned once)
void Gather(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, double x, double z, double reach, Near *n)
{
    n->units.clear();
    n->stations.clear();
    const Common::Point c = World::PositionToSectorID((float)x, (float)z);
    const int k = std::min(6, (int)std::ceil(reach / World::CVSectorLength));
    for ( int dy = -k; dy <= k; dy++ )
        for ( int dx = -k; dx <= k; dx++ )
        {
            const Common::Point p(c.x + dx, c.y + dy);
            if ( !yw->IsSector(p) )
                continue;
            for ( NC_STACK_ypabact *u : yw->SectorAt(p).unitsList )
            {
                if ( u != robo && u->_bact_type == BACT_TYPES_ROBO && u->_status != BACT_STATUS_DEAD )
                    n->stations.push_back(u);
                else if ( Blocker(robo, u) )
                    n->units.push_back(u);
            }
        }
}

// how deep a unit is inside the hull at (x, z) with its centre at height y (0: not inside): the hull reaches its
// radius sideways and half its height above, 0.7 of it below the centre (up is -y)
double Depth(const NC_STACK_yparobo *robo, const NC_STACK_ypabact *u, double x, double z, double y)
{
    const double reach = HullRadius(robo) + std::max(0.0f, u->_radius);
    const double ux = u->_position.x - x, uz = u->_position.z - z;
    const double d = std::sqrt(ux * ux + uz * uz);
    if ( d >= reach )
        return 0.0;
    const double top = y - robo->_height * 0.5 - u->_radius, bottom = y + robo->_height * 0.7 + u->_radius;
    if ( u->_position.y <= top || u->_position.y >= bottom )
        return 0.0;
    return std::min(reach - d, std::min(u->_position.y - top, bottom - u->_position.y));
}

// the hull moved from a to b (place and height): along the way (four looks a piece) no unit may come deeper inside
// it than it was at a; a move that only takes the hull away from a unit already touching it is always allowed
NC_STACK_ypabact *UnitsInWay(const NC_STACK_yparobo *robo, const Near &n, double ax, double az, double ay, double bx, double bz, double by)
{
    for ( NC_STACK_ypabact *u : n.units )
    {
        const double d0 = Depth(robo, u, ax, az, ay);
        for ( int k = 1; k <= 4; k++ )
        {
            const double t = k / 4.0;
            if ( Depth(robo, u, ax + (bx - ax) * t, az + (bz - az) * t, ay + (by - ay) * t) > d0 + 0.5 )
                return u;
        }
    }
    return nullptr;
}

// The highest hover height (up is -y) the station may have over a point: its own height over the highest thing there,
// 750 over any other station within 650, and clear over any blocker within its reach that is not above it (so a unit
// in the way makes it climb over it as scenery does). side = nullptr: a 3 x 3 look around the point, 171 apart; else
// three looks across the way, 190 apart, along that unit vector. `n`: what is near (one scan per look ahead).
constexpr double kUnitGap = 40.0;   // kept between the hull and a unit it flies over
double Top(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, double x, double z, const vec2d *side, const Near &n)
{
    double top = 100000.0;
    auto look = [&](double px, double pz)
    {
        ypaworld_arg136 ray;
        ray.stPos = vec3d(px, -25000.0, pz);
        ray.vect = vec3d(0.0, 50000.0, 0.0);
        ray.flags = 0;
        yw->ypaworld_func136(&ray);
        if ( ray.isect && ray.isectPos.y < top )
            top = ray.isectPos.y;
    };
    if ( side )
    {
        for ( int i = -1; i <= 1; i++ )
            look(x + side->x * i * 190.0, z + side->y * i * 190.0);
    }
    else
    {
        for ( int j = -1; j <= 1; j++ )
            for ( int i = -1; i <= 1; i++ )
                look(x + i * 171.0, z + j * 171.0);
    }
    if ( top > 99999.0 )
        top = robo->_roboYPos;
    else
        top -= robo->_height;
    for ( NC_STACK_ypabact *b : n.stations )
    {
        const double dx = b->_position.x - x, dz = b->_position.z - z;
        if ( dx * dx + dz * dz < 650.0 * 650.0 )
            top = std::min(top, (double)b->_position.y - 750.0);
    }
    const double r = HullRadius(robo);
    for ( NC_STACK_ypabact *u : n.units )
    {
        const double dx = u->_position.x - x, dz = u->_position.z - z, reach = r + std::max(0.0f, u->_radius);
        if ( dx * dx + dz * dz >= reach * reach )
            continue;
        if ( u->_position.y + u->_radius < robo->_roboYPos - robo->_height * 0.5 - kUnitGap )
            continue;   // above the hull: not in its way
        top = std::min(top, (double)u->_position.y - u->_radius - kUnitGap - robo->_height * 0.7);
    }
    return top;
}

// what lies ahead, ten times a second: the hover height it goes for and the fastest it may go (it must be over whatever
// is ahead before it gets there). Every 120 units along the way (a tower between two looks was seen too late), as far
// as min(distance, max(1800, speed x 5.5)); while it still goes another way than the target (a redirect), also along its
// stopping way; and straight ahead at two heights of what must be free below it (masts thinner than the looks).
void LookAhead(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const StationFlight::Engine &e, double ux, double uz, double dist)
{
    Air &a = s_air;
    const double spd = std::sqrt(a.vx * a.vx + a.vz * a.vz);
    // what is near the way: one scan for the whole look ahead (its samples reuse it)
    const double lookReach = std::max(std::min(dist, std::max(1800.0, spd * 5.5)), spd * spd / (2.0 * StationFlight::kBrakeFactor * e.acc) + 500.0);
    Gather(yw, robo, robo->_position.x, robo->_position.z, lookReach + HullRadius(robo) + 300.0, &s_probeNear);
    a.maxSpd = e.top;
    a.wantY = Top(yw, robo, robo->_position.x, robo->_position.z, nullptr, s_probeNear);
    auto need = [&](double y, double d)
    {
        if ( y < a.wantY )
            a.wantY = y;
        a.maxSpd = StationFlight::ClimbCap(a.maxSpd, robo->_roboYPos - y, d);
    };
    for ( int way = 0; way < 2; way++ )
    {
        double wx = ux, wz = uz;
        double until = std::min(dist, std::max(1800.0, spd * 5.5));
        if ( way == 1 )
        {
            if ( spd < 60.0 )
                break;
            wx = a.vx / spd;
            wz = a.vz / spd;
            if ( wx * ux + wz * uz > 0.98 )
                break;
            until = spd * spd / (2.0 * StationFlight::kBrakeFactor * e.acc) + 500.0;
        }
        const vec2d side(-wz, wx);
        const double step = StationFlight::LookStep(until);   // (bounded: at most kLookMax samples a way)
        for ( double d = std::min(step, until);; d = std::min(d + step, until) )
        {
            need(Top(yw, robo, robo->_position.x + wx * d, robo->_position.z + wz * d, &side, s_probeNear), d);
            if ( d >= until )
                break;
        }
        for ( int k = -4; k <= 4 && until > 10.0; k += 2 )
            for ( int h = 0; h < 2; h++ )
            {
                ypaworld_arg136 ray;
                ray.stPos = vec3d(robo->_position.x + side.x * k * 48.0, robo->_roboYPos + robo->_height * (h ? 0.85 : 0.35),
                                  robo->_position.z + side.y * k * 48.0);
                ray.vect = vec3d(wx * until, 0.0, wz * until);
                ray.flags = 0;
                yw->ypaworld_func136(&ray);
                if ( !ray.isect )
                    continue;
                const double d = (ray.isectPos.XZ() - ray.stPos.XZ()).length();
                double top = ray.isectPos.y;
                for ( double in : {3.0, 12.0} )
                {
                    ypaworld_arg136 down;
                    down.stPos = vec3d(ray.isectPos.x + wx * in, -25000.0, ray.isectPos.z + wz * in);
                    down.vect = vec3d(0.0, 50000.0, 0.0);
                    down.flags = 0;
                    yw->ypaworld_func136(&down);
                    if ( down.isect )
                        top = std::min(top, (double)down.isectPos.y);
                }
                need(top - robo->_height, d);
            }
    }
}

// the station turned by `angle`: whoever looks from it goes on looking at the same place
void ViewKeep(NC_STACK_yparobo *robo, float angle)
{
    robo->_viewer_horiz_angle -= angle;
    if ( robo->_viewer_max_side < 3.15 )
        robo->_viewer_horiz_angle = std::max(-robo->_viewer_max_side, std::min(robo->_viewer_max_side, robo->_viewer_horiz_angle));
    else if ( robo->_viewer_horiz_angle > C_PI )
        robo->_viewer_horiz_angle -= C_2PI;
    else if ( robo->_viewer_horiz_angle < -C_PI )
        robo->_viewer_horiz_angle += C_2PI;
}

// as the enemy stations turn: only the heading, at most its turn rate, from a tenth of it to all of it within a second
// of turning the same way; the guns turn with it
void Turn(NC_STACK_yparobo *robo, double dx, double dz, double dt)
{
    const vec2d ahead = robo->_rotation.AxisZ().XZ();
    const vec2d dir(dx, dz);
    const float la = ahead.length(), ld = dir.length();
    if ( la <= 0.0001 || ld <= 0.0001 )
        return;
    float angle = clp_acos(dir.dot(ahead) / (la * ld));
    if ( std::fabs(angle) < 0.001 )
    {
        s_air.turnSide = 0;
        return;
    }
    angle = std::min(angle, (float)(robo->_maxrot * dt));
    if ( ahead.cross(dir) < 0.0 )
        angle = -angle;
    const int side = angle <= 0.0 ? -1 : 1;
    if ( side != s_air.turnSide )
        s_air.turnMs = 0;
    s_air.turnSide = side;
    s_air.turnMs += (int)(dt * 1000.0);
    angle *= std::min(1.0f, s_air.turnMs * 0.0009f + 0.1f);
    robo->FlightTurn(angle);
    robo->_roboColls.field_0 = 0.0;   // (that is for the collision push, which does not run while it flies)
    ViewKeep(robo, angle);
}

std::string SeatName(int seat)
{
    if ( seat >= 0 && seat < NetSeats::kSeats )
        return g_netShared.table.slots[seat].name;
    return std::string();
}

// ---- where the station is: its sector registration (one place for its id, pointer and the sector's list) ----------
// after every committed flight step, so builds, reach checks, recharge, ownership and sight all use the sector it is
// really in from the next order on; true when the sector changed
bool Register(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo)
{
    yw_130arg si;
    si.pos_x = robo->_position.x;
    si.pos_z = robo->_position.z;
    if ( !yw->GetSectorInfo(&si) || !si.pcell )
        return false;
    if ( robo->_pSector == si.pcell && robo->_cellId == si.CellId )
        return false;
    if ( robo->_pSector )
        robo->_cellRef.Detach();
    robo->_cellRef = si.pcell->unitsList.push_back(robo);
    robo->_pSector = si.pcell;
    robo->_cellId = si.CellId;
    return true;
}

// ---- the swept hull --------------------------------------------------------------------------------------------------

// the hull swept from (ax, az) to (bx, bz) at hover height y: three rays across it (its middle and 0.7 of its reach to
// each side, a half reach ahead beyond the end) at three heights (its centre, 0.35 and 0.7 of its height below) against
// the terrain and the buildings; false = blocked
bool SweepClear(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, double ax, double az, double bx, double bz, double y)
{
    const double dx = bx - ax, dz = bz - az, len = std::sqrt(dx * dx + dz * dz);
    if ( len <= 0.01 )
        return true;
    const double ux = dx / len, uz = dz / len, r = HullRadius(robo);
    for ( double side : {0.0, -0.7, 0.7} )
        for ( double h : {0.0, 0.35, 0.7} )
        {
            ypaworld_arg136 ray;
            ray.stPos = vec3d(ax - uz * side * r, y + robo->_height * h, az + ux * side * r);
            const double reach = len + r * 0.5;
            ray.vect = vec3d(ux * reach, 0.0, uz * reach);
            ray.flags = 0;
            yw->ypaworld_func136(&ray);
            if ( ray.isect )
                return false;
        }
    return true;
}

// the hull's height changed from y0 to y1 at (x, z): five vertical rays (its middle and 0.7 of its reach out on both
// axes) from the hull's edge in the way it moves (its top climbing, its bottom descending) across the change; false =
// terrain or a building in the way
bool VerticalClear(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, double x, double z, double y0, double y1)
{
    if ( std::fabs(y1 - y0) < 0.01 )
        return true;
    const double r = HullRadius(robo) * 0.7;
    const bool down = y1 > y0;   // (up is -y)
    const double edge = down ? robo->_height * 0.7 : -robo->_height * 0.5;
    const double offs[5][2] = {{0, 0}, {r, 0}, {-r, 0}, {0, r}, {0, -r}};
    for ( const auto &o : offs )
    {
        ypaworld_arg136 ray;
        ray.stPos = vec3d(x + o[0], y0 + edge, z + o[1]);
        ray.vect = vec3d(0.0, y1 - y0, 0.0);
        ray.flags = 0;
        yw->ypaworld_func136(&ray);
        if ( ray.isect )
            return false;
    }
    return true;
}

// the level box every unit is kept in (as NC_STACK_ypabact::CorrectPositionInLevelBox)
void ClampToBox(const NC_STACK_yparobo *robo, double *x, double *z)
{
    const double m = World::CVSectorLength + 10.0;
    *x = std::max(m, std::min(*x, (double)robo->_wrldSize.x - m));
    *z = std::min(-m, std::max(*z, (double)robo->_wrldSize.y + m));
}

// the destination's site as the station's side sees it (fog-safe: an unseen sector is never judged): under construction,
// or another side's live station within 650 of the point
bool SiteTaken(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, double x, double z)
{
    const Common::Point at = World::PositionToSectorID((float)x, (float)z);
    if ( !yw->IsSector(at) )
        return false;
    const cellArea &c = yw->SectorAt(at);
    if ( !c.IsCanSee(robo->_owner) )
        return false;
    if ( c.PurposeType == cellArea::PT_CONSTRUCTING )
        return true;
    for ( NC_STACK_ypabact *b : yw->_unitsList )
        if ( b != robo && b->_bact_type == BACT_TYPES_ROBO && b->_status != BACT_STATUS_DEAD && b->_owner != robo->_owner )
        {
            const double ux = b->_position.x - x, uz = b->_position.z - z;
            if ( ux * ux + uz * uz < 650.0 * 650.0 )
            {
                const Common::Point bc = World::PositionToSectorID(b->_position);
                if ( yw->IsSector(bc) && yw->SectorAt(bc).IsCanSee(robo->_owner) )
                    return true;
            }
        }
    return false;
}

// ---- a ground squad retreating to the station: its route again when the station has moved to another sector ---------
// (at most every kRetreatMs; air squads and unit targets follow the live position already)
constexpr int kRetreatMs = 2000;
void RefreshRetreats(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo)
{
    int n = 0;
    for ( NC_STACK_ypabact *c : robo->_kidList )
    {
        if ( c->_status == BACT_STATUS_DEAD || c->_bact_type == BACT_TYPES_GUN || !(c->_status_flg & BACT_STFLAG_ESCAPE) ||
             !c->IsNeedsWaypoints() || c->_m_cmdID != robo->_commandID )
            continue;
        bact_arg124 a;
        a.steps_cnt = 32;
        a.from = c->_position.XZ();
        a.to = robo->_position.XZ();
        a.field_12 = 1;
        if ( !c->PathFinder(&a) )
            continue;
        if ( a.steps_cnt > 1 )
        {
            a.steps_cnt = 32;
            c->SetPath(&a);
            c->_m_cmdID = robo->_commandID;
            c->_m_owner = robo->_owner;
        }
        else
        {
            setTarget_msg t;
            t.tgt.pbact = robo;
            t.priority = 0;
            t.tgt_type = BACT_TGT_TYPE_UNIT;
            c->SetTarget(&t);
        }
        n++;
    }
    if ( n )
        Log(fmt::sprintf("host: %d retreating ground squad(s) given a route to the station's new sector %d,%d", n,
                         robo->_cellId.x, robo->_cellId.y));
    (void)yw;
}

// ---- the motion record: what every seat shows (the host's own state; a guest's held copy) -----------------------------
StationFlight::Motion HostMotion()
{
    StationFlight::Motion m;
    m.state = s_air.f.state;
    m.reason = s_air.f.reason;
    m.pilot = s_air.f.pilot >= 0 && s_air.f.pilot < 4 ? (uint8_t)s_air.f.pilot : 0xFF;
    m.flags = s_air.f.toGate ? 1 : 0;
    m.rev = s_air.f.rev;
    m.tx = (float)s_air.f.tx;
    m.tz = (float)s_air.f.tz;
    return m;
}

struct ShownMotion
{
    StationFlight::Motion m;
    bool have = false;
    uint32_t changedWall = 0;   // when its state or reason last changed here (the map keeps a stop's line a while)
};
ShownMotion s_shown;
StationFlight::Motion s_sent;   // the host's last record sent (its sequence: the number of changes)
StationFlight::Motion s_joinMotion;   // a joining guest: the record its snapshot gave before its mission started
bool s_joinMotionHeld = false;
uint32_t s_sentWall = 0;

// a stop's line over the game, once per change, on every seat (the host when it decides it, a guest when it hears it)
void Announce(uint8_t reason)
{
    int id = -1;
    if ( reason == StationFlight::R_NO_ROUTE )
        id = Locale::ADV_STN_NO_ROUTE;
    else if ( reason == StationFlight::R_SITE )
        id = Locale::ADV_STN_SITE_TAKEN;
    else if ( reason == StationFlight::R_PILOT_LEFT && g_netShared.Guest() )
        id = Locale::ADV_STN_PILOT_LEFT;   // (the host's line names the player: SeatGone)
    if ( id >= 0 )
        CoopChat::MissionNotice(Locale::Text::Advanced(id));
}

void Show(const StationFlight::Motion &m)
{
    const bool changed = !s_shown.have || s_shown.m.state != m.state || s_shown.m.reason != m.reason || s_shown.m.rev != m.rev;
    const uint8_t before = s_shown.have ? s_shown.m.reason : (uint8_t)StationFlight::R_NONE;
    s_shown.m = m;
    if ( changed )
    {
        s_shown.changedWall = SDL_GetTicks();
        if ( m.reason != before || !s_shown.have )
            Announce(s_shown.have ? m.reason : (uint8_t)StationFlight::R_NONE);
    }
    s_shown.have = true;
}

void Publish(NC_STACK_ypaworld *yw)
{
    StationFlight::Motion m = HostMotion();
    const uint32_t now = SDL_GetTicks();
    const bool changed = s_sent.seq == 0 || !(m == s_sent);
    if ( !changed && now - s_sentWall < (uint32_t)StationFlight::kMotionRepeatMs )
        return;
    m.seq = changed ? s_sent.seq + 1 : s_sent.seq;
    if ( m.seq == 0 )
        m.seq = 1;
    uint8_t b[StationFlight::kMotionBytes];
    StationFlight::EncodeMotion(m, b);
    CoopControl::SendToActive(yw, StationFlight::kMotionKind, b, StationFlight::kMotionBytes, changed);
    if ( changed )
        Log(fmt::sprintf("host: motion %u: %s, %s, pilot %d, revision %u, destination %.0f, %.0f", m.seq, StationFlight::StateName(m.state),
                         StationFlight::ReasonName(m.reason), m.pilot == 0xFF ? -1 : (int)m.pilot, m.rev, m.tx, m.tz));
    s_sent = m;
    s_sentWall = now;
    Show(m);
}

void SendTo(NC_STACK_ypaworld *yw, int seat, const char *why)
{
    if ( s_sent.seq == 0 )
        return;
    uint8_t b[StationFlight::kMotionBytes];
    StationFlight::EncodeMotion(s_sent, b);
    CoopControl::SendToSeat(yw, seat, StationFlight::kMotionKind, b, StationFlight::kMotionBytes, true);
    Log(fmt::sprintf("host: motion %u to seat %d (%s)", s_sent.seq, seat, why));
}

bool OnMotion(const CoopControl::Inbound &in)
{
    StationFlight::Motion m;
    if ( !g_netShared.Guest() || !SharedPlay::MissionNumber() || in.msg.mission != SharedPlay::MissionNumber() ||
         !StationFlight::DecodeMotion(in.msg.payload, in.msg.payloadBytes, &m) )
        return false;
    if ( !s_inMission || !StationFlight::MotionNewer(s_shown.have ? s_shown.m.seq : 0, m.seq) )
        return true;   // (an older or repeated one: nothing changes)
    const bool fresh = !s_shown.have || !(m == s_shown.m);
    if ( fresh )
        Log(fmt::sprintf("guest: motion %u: %s, %s, pilot %d, revision %u, destination %.0f, %.0f", m.seq, StationFlight::StateName(m.state),
                         StationFlight::ReasonName(m.reason), m.pilot == 0xFF ? -1 : (int)m.pilot, m.rev, m.tx, m.tz));
    Show(m);
    return true;
}

#ifdef UA_TEST_HOOKS
// UA_TEST_FLIGHT="log <ms>;<s>:<step>;..." (mission seconds of this computer): the station's place in the log every <ms>
// on every seat. Steps: "fly <where> [low]" the host's own move click there (the station's click path; "low": no
// climbing on that leg, so what stands in the way must stop it); <where> = x-y, rDX,DY (from the station's sector), far
// (the farthest map corner two sectors in) or gate (the first gate); "build <where>" the host starts a building there
// as the game's build path does (a landing site taken mid-flight); "buildcross" the next time the station enters a new
// sector, a build order (as seat 0's order record) for the sector it entered and one for the sector it left, at once;
// "vanish" this computer leaves at once without a word (a dropped connection); "vanishongate" (a guest) leaves the
// mission as Exit Mission does (the host hears it at once) the moment the station stands over the first gate's sector;
// "pair" (the host) two guests' move orders delivered in one frame; "longframe" the next flight frame counts 500 ms;
// "blast <speed>" a blast's push on the next flight frame (that speed along its way); "park <hull|gate|rDX,DY> <s>" the
// nearest enemy unit held for <s> seconds against the hull (inside its reach), on the ground of the first gate under its
// arrival, or low over that sector's centre (in the way of a descent there); "pos" one place line now
struct Step
{
    int at = 0;
    std::string what;
    bool done = false;
};
std::vector<Step> s_steps;
int s_logMs = 0;
bool s_stepsRead = false;
int32_t s_t0 = 0, s_nextLog = 0;
bool s_buildCross = false;
bool s_vanishOnGate = false;
struct Park { uint32_t gid = 0; vec3d at; int until = 0; };
Park s_park;
Common::Point s_prevCell(-1, -1);

void ReadSteps()
{
    s_stepsRead = true;
    const char *e = getenv("UA_TEST_FLIGHT");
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
        if ( item.compare(0, 4, "log ") == 0 )
            s_logMs = std::max(50, atoi(item.c_str() + 4));
        else if ( item.find(':') != std::string::npos )
        {
            Step s;
            s.at = atoi(item.c_str());
            s.what = item.substr(item.find(':') + 1);
            s_steps.push_back(s);
        }
        item.clear();
    }
}

void PlaceLine(NC_STACK_ypaworld *yw, const char *why)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !robo )
        return;
    const bool host = g_netShared.Host();
    const StationFlight::Motion &m = s_shown.m;
    printf("[FLY] place %s seat %d t=%d station %u at %.1f %.1f y %.1f cell %d,%d owner %d energy %d state %s shown %u:%s:%s:%.0f,%.0f%s\n",
           host ? "host" : "guest", NetSeats::SeatOfWire(g_netShared.mySeat), (int)(yw->_timeStamp - s_t0), robo->_gid, robo->_position.x,
           robo->_position.z, robo->_position.y, robo->_cellId.x, robo->_cellId.y, robo->_pSector ? robo->_pSector->owner : -1,
           robo->_energy, host ? StationFlight::StateName(s_air.f.state) : "-", s_shown.have ? m.seq : 0,
           s_shown.have ? StationFlight::StateName(m.state) : "-", s_shown.have ? StationFlight::ReasonName(m.reason) : "-", m.tx, m.tz, why);
    // the flight's own work per frame (host) and the frames' wall time since the last line
    const uint32_t wall = SDL_GetTicks();
    if ( host && s_cost.wall0 && s_cost.netFrames > 0 )
        printf("[FLY] cost t=%d flight %.1f us a frame (max %.1f us, %d flight frames), frame %.1f ms (%d frames), state %s, units near %d\n",
               (int)(yw->_timeStamp - s_t0), s_cost.frames ? s_cost.us / s_cost.frames : 0.0, s_cost.max, s_cost.frames,
               (wall - s_cost.wall0) / (double)s_cost.netFrames, s_cost.netFrames, StationFlight::StateName(s_air.f.state),
               (int)(s_frameNear.units.size() + s_probeNear.units.size()));
    s_cost = Cost();
    s_cost.wall0 = wall;
    fflush(stdout);
}

bool Where(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const std::string &where, int *x, int *y)
{
    if ( where == "far" )
    {
        long best = -1;
        for ( int cx : {2, yw->_mapSize.x - 3} )
            for ( int cy : {2, yw->_mapSize.y - 3} )
            {
                const long dx = cx - robo->_cellId.x, dy = cy - robo->_cellId.y;
                if ( dx * dx + dy * dy > best )
                {
                    best = dx * dx + dy * dy;
                    *x = cx;
                    *y = cy;
                }
            }
    }
    else if ( where == "gate" )
    {
        if ( yw->_levelInfo.Gates.empty() )
            return false;
        *x = yw->_levelInfo.Gates[0].CellId.x;
        *y = yw->_levelInfo.Gates[0].CellId.y;
    }
    else if ( where.size() > 1 && where[0] == 'r' )
    {
        int dx = 0, dy = 0;
        if ( sscanf(where.c_str() + 1, "%d,%d", &dx, &dy) != 2 )
            return false;
        *x = robo->_cellId.x + dx;
        *y = robo->_cellId.y + dy;
    }
    else if ( sscanf(where.c_str(), "%d-%d", x, y) != 2 )
        return false;
    return *x >= 1 && *y >= 1 && *x < yw->_mapSize.x - 1 && *y < yw->_mapSize.y - 1;
}

void HostClick(NC_STACK_ypaworld *yw, const std::string &arg)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !robo )
        return;
    const size_t sp = arg.find(' ');
    const std::string where = arg.substr(0, sp);
    const bool low = sp != std::string::npos && arg.substr(sp + 1) == "low";
    int x = 0, y = 0;
    if ( !Where(yw, robo, where, &x, &y) )
        return;
    update_msg m = yw->_updateMessage;
    m.user_action = World::DOACTION_10;
    m.energy = 0;
    m.selectBact = nullptr;
    m.target_Bact = nullptr;
    m.target_Sect = &yw->SectorAt(x, y);
    m.target_point = World::SectorIDToCenterPos3(Common::Point(x, y));
    m.target_point.y = m.target_Sect->height - robo->_height;
    const uint8_t why = OrderCheck(yw, robo, m.target_point.x, m.target_point.z);
    printf("[FLY] test: the host's move click on sector %d,%d%s: check %d\n", x, y, low ? " (low)" : "", (int)why);
    fflush(stdout);
    s_testLow = low;
    if ( why == StationFlight::FLY_OK || !Flies() )
        robo->QueuedCommand(&m);
    s_testLow = false;
}

// the cheapest building the station may build (-1: none)
int TestBuildProto(NC_STACK_ypaworld *yw, int owner)
{
    int best = -1;
    for ( size_t i = 0; i < yw->_buildProtos.size(); i++ )
        if ( (yw->_buildProtos[i].EnableMask & (1 << owner)) && (best < 0 || yw->_buildProtos[i].Energy < yw->_buildProtos[best].Energy) )
            best = (int)i;
    return best;
}

// two guests' move orders delivered in one frame, the higher seat's first, both on the revision in force (the
// tie-break: the lower seat's runs first and is in force, the other is refused)
void TestPair(NC_STACK_ypaworld *yw)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !robo )
        return;
    static uint32_t seq = 900000;
    for ( int seat : {2, 1} )
    {
        const Common::Point c(robo->_cellId.x + (seat == 2 ? 3 : 2), robo->_cellId.y);
        if ( !yw->IsSector(c) )
            continue;
        RemoteOrders::Order o;
        o.action = RemoteOrders::ACT_BEAM;
        o.seq = ++seq;
        o.sx = (uint16_t)c.x;
        o.sy = (uint16_t)c.y;
        const vec3d p = World::SectorIDToCenterPos3(c);
        o.px = p.x;
        o.py = yw->SectorAt(c).height;
        o.pz = p.z;
        o.tag = StationFlight::OrderTag(s_air.f.rev);
        std::vector<uint8_t> b;
        if ( RemoteOrders::EncodeOrder(o, &b) )
            RemoteOrders::DeliverOrder(seat, b.data(), b.size());
        printf("[FLY] test: seat %d's move order %u to sector %d,%d on revision %u delivered (one frame)\n", seat, o.seq, c.x, c.y,
               s_air.f.rev);
    }
    fflush(stdout);
}

void HostBuild(NC_STACK_ypaworld *yw, const std::string &where)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    int x = 0, y = 0;
    if ( !robo || !Where(yw, robo, where, &x, &y) )
        return;
    const int proto = TestBuildProto(yw, robo->_owner);
    ypaworld_arg148 a;
    a.owner = robo->_owner;
    a.blg_ID = proto;
    a.CellId = Common::Point(x, y);
    a.field_C = 0;
    a.field_18 = 0;
    const bool ok = proto >= 0 && yw->ypaworld_func148(&a);
    if ( ok )
        yw_NetSharedBuildStart(yw, Common::Point(x, y), robo->_owner, (uint8_t)proto);
    printf("[FLY] test: a building %d started at %d,%d: %s (purpose now %d, seen %d)\n", proto, x, y, ok ? "yes" : "no",
           (int)yw->SectorAt(x, y).PurposeType, (int)yw->SectorAt(x, y).IsCanSee(robo->_owner));
    fflush(stdout);
}

uint8_t TestBuildOrder(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const Common::Point &c)
{
    RemoteOrders::Order o;
    o.action = RemoteOrders::ACT_BUILD;
    o.sx = (uint16_t)c.x;
    o.sy = (uint16_t)c.y;
    const vec3d p = World::SectorIDToCenterPos3(c);
    o.px = p.x;
    o.py = yw->SectorAt(c).height;
    o.pz = p.z;
    o.type = (uint16_t)std::max(0, TestBuildProto(yw, robo->_owner));
    return RemoteOrders::TestRunNow(yw, 0, o);
}

void TestCrossed(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo)
{
    const Common::Point left = s_prevCell;
    s_prevCell = robo->_cellId;
    printf("[FLY] host: the station entered sector %d,%d (from %d,%d): its sector, pointer and list are that sector's now (in "
           "its list: %d)\n", robo->_cellId.x, robo->_cellId.y, left.x, left.y,
           (int)(std::find(robo->_pSector->unitsList.begin(), robo->_pSector->unitsList.end(), robo) != robo->_pSector->unitsList.end()));
    fflush(stdout);
    if ( !s_buildCross || left.x < 0 )
        return;
    s_buildCross = false;
    robo->setROBO_battVehicle(std::max(robo->getROBO_battVehicle(), 100000));   // (energy is not what is tested here)
    {
        const int p = TestBuildProto(yw, robo->_owner);
        printf("[FLY] test: building %d (energy %d) to be ordered; vehicle battery %d, station energy %d\n", p,
               p >= 0 ? yw->_buildProtos[p].Energy : -1, robo->getROBO_battVehicle(), robo->_roboEnergyLife);
    }
    const uint8_t in = TestBuildOrder(yw, robo, robo->_cellId);
    const uint8_t out = TestBuildOrder(yw, robo, left);
    printf("[FLY] test: right after the crossing: a build in the sector entered %d,%d -> %s; in the sector left %d,%d -> %s\n",
           robo->_cellId.x, robo->_cellId.y, RemoteOrders::WhyName(in), left.x, left.y, RemoteOrders::WhyName(out));
    fflush(stdout);
}

void TestPark(NC_STACK_ypaworld *yw, const std::string &arg, int sec)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !robo )
        return;
    const size_t sp = arg.find(' ');
    const std::string where = arg.substr(0, sp);
    const int secs = sp == std::string::npos ? 30 : atoi(arg.c_str() + sp + 1);
    vec3d at = robo->_position;
    if ( where == "hull" )
    {
        at.x += HullRadius(robo) * 0.6;
        at.y = robo->_roboYPos + robo->_height * 0.3;
    }
    else
    {
        int x = 0, y = 0;
        if ( !Where(yw, robo, where, &x, &y) )
            return;
        at = World::SectorIDToCenterPos3(Common::Point(x, y));
        ypaworld_arg136 ray;
        ray.stPos = vec3d(at.x, -25000.0, at.z);
        ray.vect = vec3d(0.0, 50000.0, 0.0);
        ray.flags = 0;
        yw->ypaworld_func136(&ray);
        const double ground = ray.isect ? ray.isectPos.y : yw->SectorAt(x, y).height;
        at.y = where == "gate" ? ground - 40.0 : ground - robo->_height * 0.6;
    }
    NC_STACK_ypabact *best = nullptr;
    double bd = 1e18;
    for ( NC_STACK_ypabact *u : yw->_unitsList )
        for ( NC_STACK_ypabact *k : u->_kidList )
            for ( NC_STACK_ypabact *v : k->_kidList.empty() ? std::vector<NC_STACK_ypabact *>{k} : std::vector<NC_STACK_ypabact *>(k->_kidList.begin(), k->_kidList.end()) )
                if ( Blocker(robo, v) && v->_bact_type != BACT_TYPES_GUN )
                {
                    const double d = (v->_position - at).length();
                    if ( d < bd )
                    {
                        bd = d;
                        best = v;
                    }
                }
    if ( !best )
    {
        printf("[FLY] test: no enemy unit to park\n");
        fflush(stdout);
        return;
    }
    s_park.gid = best->_gid;
    s_park.at = at;
    s_park.until = sec + secs;
    printf("[FLY] test: enemy unit %u (kind %d, owner %d, radius %.0f) parked at %.0f %.0f %.0f for %d s (%s); the station at %.0f %.0f %.0f, "
           "hull reach %.0f, height %.0f\n", best->_gid, (int)best->_bact_type, best->_owner, best->_radius, at.x, at.y, at.z, secs,
           where.c_str(), robo->_position.x, robo->_roboYPos, robo->_position.z, HullRadius(robo), robo->_height);
    fflush(stdout);
}

void TestHoldPark(NC_STACK_ypaworld *yw, int sec)
{
    if ( !s_park.gid )
        return;
    if ( sec >= s_park.until )
    {
        printf("[FLY] test: the parked unit %u is let go\n", s_park.gid);
        fflush(stdout);
        s_park = Park();
        return;
    }
    for ( NC_STACK_ypabact *u : yw->_unitsList )
        for ( NC_STACK_ypabact *k : u->_kidList )
        {
            auto hold = [&](NC_STACK_ypabact *v)
            {
                if ( v->_gid != s_park.gid )
                    return;
                v->_position = s_park.at;
                v->_old_pos = s_park.at;
                v->_fly_dir_length = 0.0;
            };
            hold(k);
            for ( NC_STACK_ypabact *v : k->_kidList )
                hold(v);
        }
}

void TestFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_stepsRead )
        ReadSteps();
    if ( !s_inMission )
        return;
    if ( NC_STACK_ypabact *r = yw->_userRobo )
        if ( s_prevCell.x < 0 )
            s_prevCell = r->_cellId;
    const int sec = (int)((yw->_timeStamp - s_t0) / 1000);
    for ( Step &s : s_steps )
    {
        if ( s.done || sec < s.at )
            continue;
        s.done = true;
        if ( s.what.compare(0, 4, "fly ") == 0 && g_netShared.Host() )
            HostClick(yw, s.what.substr(4));
        else if ( s.what.compare(0, 6, "build ") == 0 && g_netShared.Host() )
            HostBuild(yw, s.what.substr(6));
        else if ( s.what == "buildcross" && g_netShared.Host() )
            s_buildCross = true;
        else if ( s.what == "pair" && g_netShared.Host() )
            TestPair(yw);
        else if ( s.what == "longframe" && g_netShared.Host() )
            s_testLongFrame = true;
        else if ( s.what.compare(0, 6, "blast ") == 0 && g_netShared.Host() )
            s_testBlast = atof(s.what.c_str() + 6);
        else if ( s.what.compare(0, 5, "park ") == 0 && g_netShared.Host() )
            TestPark(yw, s.what.substr(5), sec);
        else if ( s.what == "vanish" && g_netShared.Guest() )
        {
            printf("[FLY] test: this guest leaves at once (no word to the host)\n");
            fflush(stdout);
            _exit(0);
        }
        else if ( s.what == "vanishongate" && g_netShared.Guest() )
            s_vanishOnGate = true;
        else if ( s.what == "pos" )
            PlaceLine(yw, " (asked)");
    }
    if ( s_vanishOnGate && yw->_userRobo && !yw->_levelInfo.Gates.empty() && yw->_userRobo->_cellId == yw->_levelInfo.Gates[0].CellId )
    {
        // as the menu's Exit Mission: the host hears this guest leave at once
        s_vanishOnGate = false;
        PlaceLine(yw, " (over the gate: this guest leaves the mission now)");
        yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
        yw->NetSendExitMsg(1);
    }
    TestHoldPark(yw, sec);
    s_cost.netFrames++;
    if ( s_logMs > 0 && yw->_timeStamp - s_t0 >= s_nextLog )
    {
        s_nextLog = (int32_t)(yw->_timeStamp - s_t0) + s_logMs;
        PlaceLine(yw, "");
    }
}
#endif
} // namespace

// ---- the session ----
void SessionReset()
{
    s_joinMotionHeld = false;
    s_host = StationFlight::TELEPORTS;
    s_mission = StationFlight::TELEPORTS;
    s_inMission = false;
    g_flies = false;
}

uint8_t HostMode()
{
    return s_host;
}

bool HostSet(uint8_t mode, const char *why)
{
    if ( !g_netShared.Host() || !StationFlight::ValidMode(mode) )
        return false;
    if ( s_inMission )
    {
        Log(fmt::sprintf("host: station movement %s asked during the mission (%s): refused, the mission keeps %s",
                         StationFlight::Name(mode), why, StationFlight::Name(s_mission)));
        return false;
    }
    if ( mode == s_host )
        return false;
    s_host = mode;
    Log(fmt::sprintf("host: station movement %s (%s)", StationFlight::Name(mode), why));
    return true;
}

uint8_t Shown()
{
    if ( s_inMission )
        return s_mission;
    if ( g_netShared.Guest() && CoopManifestNet::GuestHeldId() )
        return CoopManifestNet::GuestHeld().station;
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
    return Locale::Text::Advanced(mode == StationFlight::FLIES ? Locale::ADV_STN_FLIES : Locale::ADV_STN_TELEPORTS);
}

std::string PanelLine()
{
    if ( !g_netShared.Active() || !ShownKnown() )
        return std::string();
    return fmt::sprintf(Locale::Text::Advanced(Locale::ADV_STN_LINE), ModeText(Shown()));
}

// ---- a mission ----
void MissionStart(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    s_inMission = true;
    s_announced = false;
    s_yw = yw;
    s_air = Air();
    s_orderSeat = 0;
    s_fence.Clear();
    s_shown = ShownMotion();
    s_sent = StationFlight::Motion();
    s_sentWall = 0;
    GuestViewReset();
    if ( s_joinMotionHeld )
    {
        Show(s_joinMotion);
        s_joinMotionHeld = false;
        Log(fmt::sprintf("guest: motion %u from the join's mission state shown from the mission's start", s_joinMotion.seq));
    }
    if ( g_netShared.Host() )
        // the manifest the starting seats were admitted with (the one every guest holds); the host's own choice only
        // when no manifest could be built
        s_mission = CoopManifestNet::HostCurrent() ? CoopManifestNet::HostCurrentStation() : s_host;
    else
        s_mission = CoopManifestNet::GuestHeldId() ? CoopManifestNet::GuestHeld().station : (uint8_t)StationFlight::TELEPORTS;
    g_flies = s_mission == StationFlight::FLIES;
    Log(fmt::sprintf("%s: the mission's station movement is %s (manifest %u)", g_netShared.Host() ? "host" : "guest",
                     StationFlight::Name(s_mission), g_netShared.Host() ? CoopManifestNet::HostCurrent() : CoopManifestNet::GuestHeldId()));
#ifdef UA_TEST_HOOKS
    if ( !s_stepsRead )
        ReadSteps();
    for ( Step &s : s_steps )
        s.done = false;
    s_t0 = yw ? yw->_timeStamp : 0;
    s_nextLog = 0;
    s_buildCross = false;
    s_vanishOnGate = false;
    s_prevCell = Common::Point(-1, -1);
#endif
}

void MissionStop(NC_STACK_ypaworld *)
{
    if ( !s_inMission )
        return;
    if ( g_netShared.Host() && g_flies )
        Log(fmt::sprintf("host: mission over: %d flight(s), %d stopped for a player who left", s_air.legs, s_air.stops));
    s_inMission = false;
    g_flies = false;
    s_air = Air();
    s_shown = ShownMotion();
    s_sent = StationFlight::Motion();
    s_yw = nullptr;
}

bool InMission()
{
    return s_inMission;
}

uint8_t Mission()
{
    return s_mission;
}

// ---- the host's flight ----
bool Hosts(const NC_STACK_yparobo *robo)
{
    return g_flies && robo && s_yw && robo == s_yw->_userRobo && g_netShared.Host();
}

bool Flown(const NC_STACK_yparobo *robo)
{
    return Hosts(robo) && s_air.gid == robo->_gid && s_air.flown;
}

bool InAir(const NC_STACK_yparobo *robo)
{
    return Hosts(robo) && s_air.gid == robo->_gid && s_air.f.InAir();
}

bool HullOver(NC_STACK_ypaworld *yw, int cellX, int cellY)
{
    if ( !g_flies || !yw || !yw->_userRobo || yw->_userRobo->_bact_type != BACT_TYPES_ROBO )
        return false;
    const NC_STACK_yparobo *robo = static_cast<const NC_STACK_yparobo *>(yw->_userRobo);
    if ( robo->_status == BACT_STATUS_DEAD )
        return false;
    const double L = World::CVSectorLength, r = HullRadius(robo);
    const double x0 = cellX * L, x1 = x0 + L, z1 = -cellY * L, z0 = z1 - L;
    const double nx = std::max(x0, std::min((double)robo->_position.x, x1)), nz = std::max(z0, std::min((double)robo->_position.z, z1));
    const double dx = robo->_position.x - nx, dz = robo->_position.z - nz;
    return dx * dx + dz * dz < r * r;
}

bool GateMayTake(const NC_STACK_yparobo *robo)
{
    // only the flying shared station's gate exit is held back (every other station, and Teleports, as before)
    if ( !Hosts(robo) )
        return true;
    return s_air.gid == robo->_gid && StationFlight::GateMayTake(s_air.f);
}

bool SavePlace(const NC_STACK_yparobo *robo, vec3d *at)
{
    if ( !Flown(robo) )
        return false;
    *at = s_air.from;
    return true;
}

void SetOrderSeat(int seat)
{
    s_orderSeat = seat;
}

int OrderSeat()
{
    return s_orderSeat;
}

uint8_t OrderCheck(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, double x, double z)
{
    StationFlight::Facts f;
    f.normal = robo && robo->_status == BACT_STATUS_NORMAL && !(robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE);
    if ( !f.normal )
        return StationFlight::Check(f);
    f.gateExit = robo->_beam_time != 0;
    // the destination the flight would really have (kept inside the map), judged as the station's side sees it
    StationFlight::ClampTarget(&x, &z, yw->_mapLength.x, yw->_mapLength.y);
    const double dx = x - robo->_position.x, dz = z - robo->_position.z;
    f.distance = std::sqrt(dx * dx + dz * dz);
    const Common::Point at = World::PositionToSectorID((float)x, (float)z);
    if ( yw->IsSector(at) )
    {
        const cellArea &c = yw->SectorAt(at);
        f.seen = c.IsCanSee(robo->_owner);
        f.constructing = c.PurposeType == cellArea::PT_CONSTRUCTING;
        f.otherStation = SiteTaken(yw, robo, x, z) && !f.constructing;
        f.gateHere = c.PurposeType == cellArea::PT_GATEOPENED && at == robo->_cellId;
    }
    return StationFlight::Check(f);
}

uint16_t Revision()
{
    if ( g_netShared.Host() )
        return s_air.f.rev;
    return s_shown.have ? s_shown.m.rev : (uint16_t)1;
}

uint8_t OrderFence(int seat, uint32_t seq, uint16_t tag)
{
    if ( !g_flies || !g_netShared.Host() )
        return 0;
    // first its own order: one older than this binding's last flight order never runs (whatever revision it names)
    const uint32_t lastSeq = seat >= 0 && seat < StationFlight::SeqFence::kSeats ? s_fence.last[seat] : 0;
    if ( lastSeq && (int32_t)(seq - lastSeq) <= 0 )
    {
        Log(fmt::sprintf("host: seat %d's flight order %u is older than its last one (%u): refused", seat, seq, lastSeq));
        return 2;
    }
    if ( StationFlight::Superseded(tag, s_air.f.rev) )
    {
        Log(fmt::sprintf("host: seat %d's flight order %u was given on revision %u, %u is in force: refused", seat, seq, tag & 0x7FFF,
                         s_air.f.rev));
        s_fence.Take(seat, seq);   // (it counts as this seat's newest: an even older one stays refused)
        return 1;
    }
    if ( !s_fence.Take(seat, seq) )
        return 2;
    return 0;
}

bool Order(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const vec3d &to, int seat)
{
    if ( !Hosts(robo) || robo->_beam_time || robo->_status != BACT_STATUS_NORMAL )   // (going through the gate: no flight)
        return false;
    double x = to.x, z = to.z;
    StationFlight::ClampTarget(&x, &z, yw->_mapLength.x, yw->_mapLength.y);
    Air &a = s_air;
    if ( a.gid != robo->_gid )
    {
        a = Air();
        a.gid = robo->_gid;
    }
    if ( !a.f.InAir() )
    {
        // a new leg: from rest (its height where it is); the won state is saved from its last take-off point that was
        // not on a gate (kept through redirects, stops and cancelled legs)
        a.vx = a.vz = a.vy = 0.0;
        a.wantY = robo->_roboYPos;
        a.maxSpd = 0.0;
        if ( !a.flown || !OnGate(robo->_pSector) )
        {
            a.from = robo->_position;
            a.from.y = robo->_roboYPos;
        }
        a.flown = true;
        a.ms = 0;
        a.turnSide = 0;
        a.legs++;
    }
    const int before = a.f.pilot;
    const Common::Point sc = World::PositionToSectorID((float)x, (float)z);
    const bool toGate = yw->IsSector(sc) && OnGate(&yw->SectorAt(sc));
    StationFlight::Ordered(&a.f, seat, x, z, toGate);
    a.probeMs = 0;
    a.lastClear = robo->_position;
    a.blockLogged = false;
    a.winMs = 0;
    a.winProgress = a.winClimb = 0.0;
    a.settleBlockMs = 0;
#ifdef UA_TEST_HOOKS
    a.low = s_testLow;
    s_testLow = false;
#endif
    Log(fmt::sprintf("host: seat %d flies the station to sector %d,%d (%.0f, %.0f)%s, %.0f away, from %d,%d%s; revision %u, energy %d", seat,
                     sc.x, sc.y, x, z, toGate ? " (a gate)" : "",
                     std::sqrt((x - robo->_position.x) * (x - robo->_position.x) + (z - robo->_position.z) * (z - robo->_position.z)),
                     robo->_cellId.x, robo->_cellId.y,
                     before >= 0 && before != seat ? fmt::sprintf(" (it took over from seat %d)", before) : std::string(), a.f.rev,
                     robo->_energy));
    Publish(yw);
    return true;
}

namespace
{
// the leg ends where the station is: braking to rest is not needed (blocked: it stands still already; destroyed)
void HaltHere(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, uint8_t reason, const char *what)
{
    Air &a = s_air;
    StationFlight::Halt(&a.f, reason);
    a.vx = a.vz = 0.0;
    if ( robo )
    {
        robo->_fly_dir_length = 0.0;
        Log(fmt::sprintf("host: the flight stopped at sector %d,%d (%.0f, %.0f): %s%s", robo->_cellId.x, robo->_cellId.y,
                         robo->_position.x, robo->_position.z, StationFlight::ReasonName(reason), what ? fmt::sprintf(" (%s)", what) : std::string()));
    }
    Publish(yw);
}

// the stop by braking along its way to where braking ends (a lost pilot, a site taken before arrival)
void BrakeHere(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, uint8_t reason)
{
    StationFlight::Body b;
    b.x = robo->_position.x;
    b.z = robo->_position.z;
    b.vx = s_air.vx;
    b.vz = s_air.vz;
    double tx = b.x, tz = b.z;
    StationFlight::StopPoint(b, StationFlight::EngineOf(robo->_force, robo->_mass, robo->_airconst_static), &tx, &tz);
    StationFlight::ClampTarget(&tx, &tz, yw->_mapLength.x, yw->_mapLength.y);
    StationFlight::Stop(&s_air.f, tx, tz);
    s_air.f.reason = reason;
    s_air.probeMs = 0;
    Log(fmt::sprintf("host: the station brakes (%s): it stops at (%.0f, %.0f), %.0f ahead of (%.0f, %.0f) at %.0f",
                     StationFlight::ReasonName(reason), tx, tz, std::sqrt((tx - b.x) * (tx - b.x) + (tz - b.z) * (tz - b.z)), b.x, b.z,
                     std::sqrt(b.vx * b.vx + b.vz * b.vz)));
    Publish(yw);
}
} // namespace

namespace
{
void UpdateBody(NC_STACK_yparobo *robo, update_msg *arg)
{
    if ( !Hosts(robo) || s_air.gid != robo->_gid )
        return;
    Air &a = s_air;
    if ( a.f.state == StationFlight::IDLE )
        return;
    NC_STACK_ypaworld *yw = s_yw;
    if ( robo->_beam_time || robo->_status != BACT_STATUS_NORMAL )
    {
        // its gate exit began, or it is no longer in its normal state: the leg is over where it is
        HaltHere(yw, robo, StationFlight::R_DESTROYED, robo->_beam_time ? "the gate's exit" : "not normal");
        a.vy = 0.0;
        a.wantY = robo->_roboYPos;
        return;
    }
    int frameMs = arg->frameTime;
#ifdef UA_TEST_HOOKS
    if ( s_testLongFrame )
    {
        s_testLongFrame = false;
        frameMs = 500;
        Log("test: this frame of the flight counts 500 ms");
    }
    if ( s_testBlast > 0.0 )
    {
        // a blast wave's push: the station's speed set as a blast sets it (along its way now, or east when at rest)
        const double v = std::sqrt(a.vx * a.vx + a.vz * a.vz);
        robo->_fly_dir = v > 1.0 ? vec3d(a.vx / v, 0.0, a.vz / v) : vec3d(1.0, 0.0, 0.0);
        robo->_fly_dir_length = (float)(s_testBlast / 6.0);
        Log(fmt::sprintf("test: a blast pushes the station at %.0f along (%.2f, %.2f)", s_testBlast, robo->_fly_dir.x, robo->_fly_dir.z));
        s_testBlast = 0.0;
    }
#endif
    // simulated time: the step's own length (a long frame counts kMaxStepMs at most; a pause counts nothing)
    const double dt = StationFlight::StepSeconds(frameMs);
    if ( dt <= 0.0 )
        return;
    const int simMs = (int)(dt * 1000.0 + 0.5);
    const StationFlight::Engine e = StationFlight::EngineOf(robo->_force, robo->_mass, robo->_airconst_static);
    const double r = HullRadius(robo);
    robo->_old_pos = robo->_position;
    a.probeMs -= simMs;
    const bool probe = a.probeMs <= 0;
    if ( probe )
        a.probeMs = 100;
    // what is near this frame's moves: one scan, used by every piece and the height step
    Gather(yw, robo, robo->_position.x, robo->_position.z, r + 300.0 + StationFlight::kSubstep * StationFlight::kMaxSubsteps, &s_frameNear);
    const double y0 = robo->_roboYPos;
    double progress = 0.0;
    if ( a.f.InAir() )
    {
        a.ms += simMs;
        // (the handbrake and blast waves change the speed)
        const double flySpd = robo->_fly_dir_length * 6.0;
        const double cur = std::sqrt(a.vx * a.vx + a.vz * a.vz);
        if ( std::fabs(flySpd - cur) > 1.0 || (flySpd > 1.0 && robo->_fly_dir.x * a.vx + robo->_fly_dir.z * a.vz < 0.0) )
        {
            a.vx = robo->_fly_dir.x * flySpd;
            a.vz = robo->_fly_dir.z * flySpd;
        }
        const double dx = a.f.tx - robo->_position.x, dz = a.f.tz - robo->_position.z;
        const double dist = std::sqrt(dx * dx + dz * dz);
        const double ux = dist > 0.001 ? dx / dist : 0.0, uz = dist > 0.001 ? dz / dist : 0.0;
        if ( probe )
        {
            LookAhead(yw, robo, e, ux, uz, dist);
#ifdef UA_TEST_HOOKS
            if ( a.low )
            {
                a.wantY = std::max(a.wantY, (double)robo->_roboYPos);   // test aid "low": no climbing on this leg, and
                a.maxSpd = e.top;                                        // no slowing for it: the hull meets what is there
            }
#endif
            // the destination taken meanwhile (as its side sees it): brake and stop short of it
            if ( a.f.state == StationFlight::FLYING && dist < 2500.0 && SiteTaken(yw, robo, a.f.tx, a.f.tz) )
            {
                BrakeHere(yw, robo, StationFlight::R_SITE);
                return;
            }
        }
        StationFlight::Body b;
        b.x = robo->_position.x;
        b.z = robo->_position.z;
        b.vx = a.vx;
        b.vz = a.vz;
        bool there = StationFlight::Step(&b, a.f.tx, a.f.tz, e, a.maxSpd, dt);
        // the real move of this frame, bounded: never more than kMaxSubsteps pieces of kSubstep (a long frame or a blast's
        // speed never stretches the pieces); what is cut off is not flown
        double mx = b.x - robo->_position.x, mz = b.z - robo->_position.z;
        double move = std::sqrt(mx * mx + mz * mz);
        const double maxMove = StationFlight::kSubstep * StationFlight::kMaxSubsteps;
        if ( move > maxMove )
        {
            mx *= maxMove / move;
            mz *= maxMove / move;
            move = maxMove;
            there = false;
            const double vv = std::sqrt(b.vx * b.vx + b.vz * b.vz);
            if ( vv > maxMove / dt )
            {
                b.vx *= maxMove / dt / vv;   // (its speed no faster than what it may fly in a frame)
                b.vz *= maxMove / dt / vv;
            }
        }
        const int n = StationFlight::Substeps(move);
        double px = robo->_position.x, pz = robo->_position.z;
        const char *what = nullptr;
        static std::string whatUnit;
        bool blocked = false;
        for ( int k = 1; k <= n; k++ )
        {
            double qx = robo->_position.x + mx * k / n, qz = robo->_position.z + mz * k / n;
            ClampToBox(robo, &qx, &qz);   // (the level box first: the piece checked is the one committed)
            if ( !SweepClear(yw, robo, px, pz, qx, qz, robo->_roboYPos) )
            {
                blocked = true;
                what = "terrain or a building";
                break;
            }
            if ( NC_STACK_ypabact *u = UnitsInWay(robo, s_frameNear, px, pz, robo->_roboYPos, qx, qz, robo->_roboYPos) )
            {
                blocked = true;
                whatUnit = fmt::sprintf("a unit (%u, kind %d, owner %d)", u->_gid, (int)u->_bact_type, u->_owner);
                what = whatUnit.c_str();
                break;
            }
            px = qx;
            pz = qz;
        }
        if ( blocked || px != b.x || pz != b.z )
            there = false;
        robo->_position.x = px;
        robo->_position.z = pz;
        progress = dist - std::sqrt((a.f.tx - px) * (a.f.tx - px) + (a.f.tz - pz) * (a.f.tz - pz));
        // a blockage ends only once the hull got clear of where it began (a creep along it is still blocked); while it
        // climbs over what blocks it the time does not count
        const double away = std::sqrt((px - a.blockAt.x) * (px - a.blockAt.x) + (pz - a.blockAt.z) * (pz - a.blockAt.z));
        const int blockMs = a.vy < -5.0 ? 0 : simMs;
        bool counted = false;
        if ( !blocked && a.f.blockedMs > 0 && away < kClearAway && !there )
        {
            counted = true;
            if ( StationFlight::Blocked(&a.f, blockMs) )
            {
                blocked = true;
                what = "still in the way";
            }
        }
        if ( blocked )
        {
            a.vx = a.vz = 0.0;
            if ( !a.blockLogged )
            {
                a.blockLogged = true;
                a.blockAt = vec3d(px, robo->_roboYPos, pz);
                Log(fmt::sprintf("host: the station's way is blocked by %s at (%.0f, %.0f): it waits, climbing if it can", what, px, pz));
            }
            if ( counted ? a.f.blockedMs >= StationFlight::kBlockedLimitMs : StationFlight::Blocked(&a.f, blockMs) )
            {
                HaltHere(yw, robo, StationFlight::R_NO_ROUTE, what);
                a.wantY = std::min(a.wantY, (double)robo->_roboYPos);   // (it settles no lower than it is)
            }
        }
        else
        {
            if ( a.f.blockedMs == 0 || away >= kClearAway || there )
            {
                a.f.blockedMs = 0;
                a.blockLogged = false;
            }
            a.vx = b.vx;
            a.vz = b.vz;
            a.lastClear = robo->_position;
            if ( there )
            {
                const bool stopped = a.f.state == StationFlight::STOPPING;
                StationFlight::Arrived(&a.f);
                Gather(yw, robo, robo->_position.x, robo->_position.z, r + 300.0, &s_probeNear);
                a.wantY = Top(yw, robo, robo->_position.x, robo->_position.z, nullptr, s_probeNear);
                a.settleBlockMs = 0;
                const Common::Point sc = World::PositionToSectorID(robo->_position);
                Log(fmt::sprintf("host: the station %s at sector %d,%d (%.0f, %.0f) after %d ms, energy %d, height %.0f -> %.0f",
                                 stopped ? "stopped" : "arrived", sc.x, sc.y, robo->_position.x, robo->_position.z, a.ms, robo->_energy,
                                 robo->_roboYPos, a.wantY));
                Publish(yw);
            }
            else if ( dist >= StationFlight::kTurnFrom && !StationTurnGame::InForce(yw) )
                Turn(robo, ux, uz, dt);   // (the player turns it while station turning is on)
        }
        const double v = std::sqrt(a.vx * a.vx + a.vz * a.vz);
        robo->_fly_dir_length = v / 6.0;
        if ( robo->_fly_dir_length > 0.0001 )
            robo->_fly_dir = vec3d(a.vx / v, 0.0, a.vz / v);
        else
            robo->_fly_dir_length = 0.0;
        // the engine can be heard
        robo->_soundcarrier.Sounds[0].Pitch = robo->_pitch + (int)(6000.0 * std::min(1.0, e.top > 0.0 ? v / e.top : 0.0));
    }
    else if ( probe )
    {
        // settling: what is below, again
        Gather(yw, robo, robo->_position.x, robo->_position.z, r + 300.0, &s_probeNear);
        a.wantY = Top(yw, robo, robo->_position.x, robo->_position.z, nullptr, s_probeNear);
    }
    // the height: the change checked against the scenery and the units first; a move away from a unit is always allowed
    double y = robo->_roboYPos;
    bool level = StationFlight::StepHeight(&y, &a.vy, a.wantY, dt);
    bool vetoed = false;
    if ( y != robo->_roboYPos && (!VerticalClear(yw, robo, robo->_position.x, robo->_position.z, robo->_roboYPos, y) ||
                                  UnitsInWay(robo, s_frameNear, robo->_position.x, robo->_position.z, robo->_roboYPos,
                                             robo->_position.x, robo->_position.z, y)) )
    {
        y = robo->_roboYPos;
        a.vy = 0.0;
        level = false;
        vetoed = true;
    }
    robo->_roboYPos = (float)y;
    robo->CorrectPositionInLevelBox(nullptr);
    if ( Register(yw, robo) )
    {
        // a new sector: the squads retreating to the station follow it (at most every kRetreatMs; a refresh held back
        // by that is made later, also once it is at rest: Frame)
        const uint32_t now = SDL_GetTicks();
        if ( now - a.retreatWall >= (uint32_t)kRetreatMs || a.retreatWall == 0 )
        {
            a.retreatWall = now;
            a.retreatDue = false;
            RefreshRetreats(yw, robo);
        }
        else
            a.retreatDue = true;
#ifdef UA_TEST_HOOKS
        TestCrossed(yw, robo);
#endif
    }
    // no headway over the time it should make some (cumulative, simulated time): as blocked, it stops
    if ( a.f.InAir() )
    {
        a.winMs += simMs;
        a.winProgress += progress;
        a.winClimb += std::fabs(y - y0);
        if ( a.winMs >= StationFlight::kBlockedLimitMs )
        {
            if ( a.winProgress < kHeadway && a.winClimb < kHeadway )
            {
                HaltHere(yw, robo, StationFlight::R_NO_ROUTE, "no headway");
                a.wantY = std::min(a.wantY, (double)robo->_roboYPos);
            }
            a.winMs = 0;
            a.winProgress = a.winClimb = 0.0;
        }
    }
    // a settle that cannot come down (a unit or scenery under it) ends after the same time as a retryable stop: no
    // safe route, the gate's exit not armed; a new order may try again
    if ( a.f.state == StationFlight::SETTLING )
    {
        a.settleBlockMs = vetoed ? a.settleBlockMs + simMs : 0;
        if ( a.settleBlockMs >= StationFlight::kBlockedLimitMs )
        {
            a.f.reason = StationFlight::R_NO_ROUTE;
            StationFlight::Settled(&a.f, false);
            a.settleBlockMs = 0;
            Log(fmt::sprintf("host: the station cannot come down at sector %d,%d (%.0f, %.0f): stopped there, no safe route",
                             robo->_cellId.x, robo->_cellId.y, robo->_position.x, robo->_position.z));
            Publish(yw);
            return;
        }
    }
    if ( level && a.f.state == StationFlight::SETTLING )
    {
        StationFlight::Settled(&a.f, robo->_pSector && robo->_pSector->PurposeType == cellArea::PT_GATEOPENED);
        if ( a.f.armed )
            Log(fmt::sprintf("host: the station settled on the open gate %d,%d after a leg onto it: its exit may begin",
                             robo->_cellId.x, robo->_cellId.y));
        Publish(yw);
    }
}
} // namespace

void Update(NC_STACK_yparobo *robo, update_msg *arg)
{
#ifdef UA_TEST_HOOKS
    const uint64_t t0 = SDL_GetPerformanceCounter();
    UpdateBody(robo, arg);
    if ( Hosts(robo) )
    {
        const double us = (SDL_GetPerformanceCounter() - t0) * 1e6 / (double)SDL_GetPerformanceFrequency();
        s_cost.us += us;
        s_cost.max = std::max(s_cost.max, us);
        s_cost.frames++;
    }
#else
    UpdateBody(robo, arg);
#endif
}

bool HostLeg(float *x, float *z)
{
    if ( !g_flies || !g_netShared.Host() || !s_inMission || s_air.f.state != StationFlight::FLYING )
        return false;
    *x = (float)s_air.f.tx;
    *z = (float)s_air.f.tz;
    return true;
}

bool ResumeLeg(NC_STACK_ypaworld *yw, float x, float z)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !g_flies || !g_netShared.Host() || !robo )
        return false;
    vec3d to = robo->_position;
    to.x = x;
    to.z = z;
    const bool ok = Order(yw, robo, to, 0);
    Log(fmt::sprintf("host: the saved game's leg to %.0f, %.0f %s", x, z, ok ? "is flown on" : "could not be flown on (the station stays)"));
    return ok;
}

void SeatGone(NC_STACK_ypaworld *yw, int seat, const std::string &name)
{
    s_fence.Forget(seat);   // a new binding of that seat starts its numbers afresh
    if ( !g_flies || !g_netShared.Host() || !StationFlight::LostPilot(s_air.f, seat) )
        return;
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !robo || robo->_gid != s_air.gid )
        return;
    s_air.stops++;
    Log(fmt::sprintf("host: seat %d (%s) flew the station and left", seat, name));
    BrakeHere(yw, robo, StationFlight::R_PILOT_LEFT);
    CoopChat::MissionNotice(fmt::sprintf(Locale::Text::Advanced(Locale::ADV_STN_LOST_PILOT), name.empty() ? SeatName(seat) : name));
}

void HostJoinCommitted(NC_STACK_ypaworld *yw, int seat)
{
    if ( g_flies && g_netShared.Host() && s_inMission )
        SendTo(yw, seat, "its join");
}

void HostRepairSent(NC_STACK_ypaworld *yw, uint64_t conn)
{
    if ( g_flies && g_netShared.Host() && s_inMission )
    {
        const int seat = g_netShared.table.SeatOf(conn);
        if ( seat > 0 )
            SendTo(yw, seat, "its full update");
    }
}

std::vector<uint8_t> JoinCapture(NC_STACK_ypaworld *yw)
{
    (void)yw;
    std::vector<uint8_t> b(1, 0);
    if ( g_flies && g_netShared.Host() && s_inMission )
    {
        // the record as it is at the capture (the one the world's pose belongs to)
        StationFlight::Motion m = HostMotion();
        m.seq = s_sent.seq ? s_sent.seq : 1;
        b.assign(1 + StationFlight::kMotionBytes, 0);
        b[0] = 1;
        StationFlight::EncodeMotion(m, b.data() + 1);
        Log(fmt::sprintf("host: the join's mission state carries motion %u: %s, %s, revision %u", m.seq, StationFlight::StateName(m.state),
                         StationFlight::ReasonName(m.reason), m.rev));
    }
    return b;
}

bool JoinCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    (void)yw;
    StationFlight::Motion m;
    return (n == 1 && p[0] == 0) || (n == 1 + StationFlight::kMotionBytes && p[0] == 1 && StationFlight::DecodeMotion(p + 1, n - 1, &m));
}

void JoinApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    (void)yw;
    StationFlight::Motion m;
    if ( n != 1 + StationFlight::kMotionBytes || p[0] != 1 || !StationFlight::DecodeMotion(p + 1, n - 1, &m) )
        return;
    if ( !s_inMission )
    {
        // (this computer's mission starts after the snapshot: the record is shown from its start)
        s_joinMotion = m;
        s_joinMotionHeld = true;
        return;
    }
    if ( StationFlight::MotionNewer(s_shown.have ? s_shown.m.seq : 0, m.seq) )
        Show(m);
    Log(fmt::sprintf("guest: the join's mission state gave motion %u (%s, revision %u)", m.seq, StationFlight::StateName(m.state), m.rev));
}

void RegisterKinds()
{
    static bool done = false;
    if ( done )
        return;
    done = true;
    NetMsgCheck::ControlKind k;
    k.kind = StationFlight::kMotionKind;
    k.version = 1;
    k.minPayload = k.maxPayload = StationFlight::kMotionBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = true;   // on change; the periodic repeat goes unreliable
    k.name = "station motion";
    if ( !CoopControl::Register(k, OnMotion) )
        printf("[FLY] the station motion control kind %d could not be registered\n", (int)StationFlight::kMotionKind);
}

bool MapMark(float *x, float *z, std::string *line)
{
    if ( !g_flies || !s_inMission || !s_shown.have )
        return false;
    const StationFlight::Motion &m = s_shown.m;
    int id = -1;
    if ( m.state == StationFlight::FLYING )
        id = Locale::ADV_STN_MAP_FLYING;
    else if ( m.state == StationFlight::STOPPING || m.reason == StationFlight::R_NO_ROUTE || m.reason == StationFlight::R_SITE ||
              m.reason == StationFlight::R_PILOT_LEFT )
    {
        // a stop's line stays while it brakes and settles, and for a while after
        if ( m.state == StationFlight::IDLE && SDL_GetTicks() - s_shown.changedWall > 15000 )
            return false;
        id = m.reason == StationFlight::R_NO_ROUTE ? Locale::ADV_STN_MAP_NO_ROUTE
           : m.reason == StationFlight::R_SITE ? Locale::ADV_STN_MAP_SITE : Locale::ADV_STN_MAP_PILOT;
    }
    else if ( m.state == StationFlight::SETTLING )
        id = Locale::ADV_STN_MAP_SETTLING;
    else if ( m.reason == StationFlight::R_ARRIVED && SDL_GetTicks() - s_shown.changedWall < 5000 )
        id = Locale::ADV_STN_MAP_ARRIVED;
    if ( id < 0 )
        return false;
    *x = m.tx;
    *z = m.tz;
    *line = Locale::Text::Advanced(id);
    return true;
}

void GuestKeepView(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r, bool viewing)
{
    // the station's turn since the last frame, taken off this machine's view as the host does for its own (the view
    // keeps looking at the same place); seeded anew whenever this machine was not looking from the station
    static bool seeded = false;
    static float last = 0.0f;
    if ( !g_flies || !viewing || !r )
    {
        seeded = false;
        return;
    }
    const float yaw = std::atan2(-r->_rotation.m20, r->_rotation.m22);
    if ( seeded )
    {
        float d = yaw - last;
        if ( d > C_PI )
            d -= C_2PI;
        else if ( d < -C_PI )
            d += C_2PI;
        if ( d != 0.0f )
            ViewKeep(r, d);
    }
    last = yaw;
    seeded = true;
    (void)yw;
}

void GuestViewReset()
{
    GuestKeepView(nullptr, nullptr, false);
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( s_inMission && !s_announced && g_flies )
    {
        // the mission's movement over the game, once per mission (only when it is not the 1998 one)
        s_announced = true;
        CoopChat::MissionNotice(fmt::sprintf(Locale::Text::Advanced(Locale::ADV_STN_MISSION), ModeText(s_mission)));
    }
    if ( s_inMission && g_flies && g_netShared.Host() )
    {
        NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
        // the station destroyed (or gone) during a leg: the leg is cancelled at once (its update no longer runs)
        if ( s_air.f.state != StationFlight::IDLE && (!robo || robo->_gid != s_air.gid || robo->_status != BACT_STATUS_NORMAL) )
            HaltHere(yw, robo && robo->_gid == s_air.gid ? robo : nullptr, StationFlight::R_DESTROYED, "the station is not normal");
        // a retreat refresh held back by its cadence is made once the time is up, also when the station is at rest
        if ( s_air.retreatDue && robo && robo->_gid == s_air.gid && SDL_GetTicks() - s_air.retreatWall >= (uint32_t)kRetreatMs )
        {
            s_air.retreatDue = false;
            s_air.retreatWall = SDL_GetTicks();
            RefreshRetreats(yw, robo);
        }
        Publish(yw);
    }
#ifdef UA_TEST_HOOKS
    TestFrame(yw);
#endif
}

} // namespace StationFlightGame
