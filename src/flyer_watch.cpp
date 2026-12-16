// TEST ONLY: stuck-aircraft finder and route orders (flyer_watch.h). Empty unless UA_TEST_HOOKS.
#include "flyer_watch.h"

#ifdef UA_TEST_HOOKS

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
#include "includes.h"
#include "yw.h"
#include "yparobo.h"
#include "ypaufo.h"
#include "flyer_stuck.h"
#include "flyer_recovery.h"

extern int dword_5B1128; // yparobo.cpp: the next squad number

namespace
{

int EnvInt(const char *name, int def)
{
    const char *v = getenv(name);
    return (v && v[0]) ? atoi(v) : def;
}

bool IsAircraft(const NC_STACK_ypabact *u)
{
    return u->IsAircraft();
}

const char *TypeName(const NC_STACK_ypabact *u)
{
    switch ( u->_bact_type )
    {
    case BACT_TYPES_BACT: return "heli";
    case BACT_TYPES_FLYER: return "flyer";
    case BACT_TYPES_UFO: return "ufo";
    default: return "other";
    }
}

// one leg target of the route aid
struct Goal
{
    float x, z;
    std::string kind;
};

struct Routed
{
    std::vector<int> legs;   // indexes into the level's goal list
    size_t leg = 0;
    bool chain = false;      // legs given as one waypoint chain
    int32_t orderedAt = 0;
    bool spawned = false;
};

struct Watched
{
    FlyerStuck::Track track;
    int vehicle = 0;
    // one sample per second of game time for the last window: path length and climbing range
    std::vector<vec3d> samples;
    int32_t nextSample = 0;
    int32_t nextLog = 0;
    int32_t stuckLogAt = 0;
    int32_t nextFollow = 0;
    uint64_t lastSeen = 0; // observer frame the unit was last found in the unit tree
    int recover = 0;       // the game's recovery mode last seen (NC_STACK_ypabact::FlyerUnstick)
    int recoverCount = 0;  // and its recovery count
    int stillLines = 0;
};

struct LevelState
{
    int level = -1;
    int32_t startedAt = 0;
    bool spawned = false;
    std::vector<Goal> goals;
    std::map<uint32_t, Routed> routed;     // by commander gid
    std::map<uint32_t, Watched> watched;   // by unit gid
    int32_t nextRoute = 0;
    int32_t nextTrace = 0;
    int32_t lastTime = 0;
    uint64_t frame = 0;
    // summary
    int episodes = 0, freed = 0, arrivals = 0, timeouts = 0, recoveries = 0;
    double watchSecs = 0.0, stuckSecs = 0.0, arriveSecs = 0.0;
    std::map<uint32_t, bool> seen;
    std::map<std::string, double> why;      // aircraft-seconds per reason a unit was not watched
};

LevelState g;

// the same rules as the game's own recovery (NC_STACK_ypabact::FlyerUnstick); the window can be changed for tests
FlyerStuck::Params ParamsFor(const NC_STACK_ypabact *u, bool follower)
{
    static const uint32_t window = (uint32_t)EnvInt("UA_FLYER_STUCK_SECS", 30) * 1000u;
    static const float progress = (float)EnvInt("UA_FLYER_PROGRESS", 200);
    return FlyerStuck::ParamsFor(follower, u->TopSpeed(), window, progress);
}

void BuildGoals(NC_STACK_ypaworld *yw)
{
    g.goals.clear();
    const int w = yw->_mapSize.x, h = yw->_mapSize.y;
    if ( w < 3 || h < 3 )
        return;
    auto add = [&](int sx, int sy, const char *kind) {
        vec3d c = World::SectorIDToCenterPos3(Common::Point(sx, sy));
        g.goals.push_back(Goal{(float)c.x, (float)c.z, kind});
    };
    add(1, 1, "corner");
    add(w - 2, 1, "corner");
    add(w - 2, h - 2, "corner");
    add(1, h - 2, "corner");
    add(w / 2, 1, "edge");
    add(w - 2, h / 2, "edge");
    add(w / 2, h - 2, "edge");
    add(1, h / 2, "edge");
    // highest, lowest and steepest sector (y grows downwards: higher ground = smaller height)
    int hx = 1, hy = 1, lx = 1, ly = 1, cx = 1, cy = 1;
    float best = 1e9f, worst = -1e9f, steep = -1.0f;
    for ( int y = 1; y < h - 1; y++ )
        for ( int x = 1; x < w - 1; x++ )
        {
            const cellArea &c = yw->SectorAt(x, y);
            if ( c.height < best ) { best = c.height; hx = x; hy = y; }
            if ( c.height > worst ) { worst = c.height; lx = x; ly = y; }
            const int nx[4] = {1, -1, 0, 0}, ny[4] = {0, 0, 1, -1};
            for ( int k = 0; k < 4; k++ )
            {
                const int ax = x + nx[k], ay = y + ny[k];
                if ( ax < 1 || ay < 1 || ax > w - 2 || ay > h - 2 )
                    continue;
                const float d = c.height - yw->SectorAt(ax, ay).height;
                if ( d > steep ) { steep = d; cx = ax; cy = ay; } // (ax, ay) is the cliff top
            }
            if ( c.PurposeType == cellArea::PT_POWERSTATION )
                add(x, y, "power");
            else if ( c.PurposeType == cellArea::PT_GATECLOSED || c.PurposeType == cellArea::PT_GATEOPENED )
                add(x, y, "gate");
            else if ( c.PurposeType == cellArea::PT_TECHUPGRADE || c.PurposeType == cellArea::PT_TECHDEACTIVE )
                add(x, y, "tech");
        }
    add(hx, hy, "highest");
    add(lx, ly, "lowest");
    add(cx, cy, "clifftop");
    printf("flywatch: level %d map %dx%d goals=%d\n", yw->_levelInfo.LevelID, w, h, (int)g.goals.size());
    for ( size_t i = 0; i < g.goals.size(); i++ )
    {
        Common::Point s = World::PositionToSectorID(g.goals[i].x, g.goals[i].z);
        printf("flywatch: goal %d %s sec=(%d,%d)\n", (int)i, g.goals[i].kind.c_str(), s.x, s.y);
    }
}

// deterministic leg list for squad number n
std::vector<int> LegsFor(int n)
{
    std::vector<int> legs;
    const int cnt = (int)g.goals.size();
    if ( !cnt )
        return legs;
    int step = 1 + (n % 5);
    while ( cnt > 1 && step % cnt == 0 )
        step++;
    for ( int i = 0; i < cnt; i++ )
        legs.push_back((n * 7 + i * step) % cnt);
    return legs;
}

void OrderLeg(NC_STACK_ypaworld *yw, NC_STACK_ypabact *cmdr, Routed &r)
{
    if ( r.legs.empty() )
        return;
    const Goal &gl = g.goals[r.legs[r.leg % r.legs.size()]];
    setTarget_msg t;
    t.priority = 0;
    t.tgt_type = BACT_TGT_TYPE_CELL;
    t.tgt.pbact = nullptr;
    t.tgt_pos = vec3d(gl.x, 0.0, gl.z);
    cmdr->_status_flg &= ~(BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL);
    cmdr->_m_cmdID = 0;
    if ( r.chain )
    {   // this leg and the next two as one waypoint chain (shift-click orders)
        cmdr->_status_flg |= BACT_STFLAG_WAYPOINT;
        int n = 0;
        for ( size_t k = 0; k < 3; k++ )
        {
            const Goal &w = g.goals[r.legs[(r.leg + k) % r.legs.size()]];
            cmdr->_waypoints[n++] = vec3d(w.x, 0.0, w.z);
        }
        cmdr->_waypoints_count = n;
        cmdr->_current_waypoint = 0;
    }
    cmdr->SetTarget(&t);
    // as a player's order: the squad's own fights and waypoints are dropped
    setTarget_msg none;
    none.tgt_type = BACT_TGT_TYPE_NONE;
    none.priority = 1;
    cmdr->SetTarget(&none);
    for ( NC_STACK_ypabact *k : cmdr->_kidList )
    {
        k->_waypoints_count = cmdr->_waypoints_count;
        k->_current_waypoint = 0;
        for ( int i = 0; i < 32; i++ )
            k->_waypoints[i] = cmdr->_waypoints[i];
        if ( r.chain )
            k->_status_flg |= BACT_STFLAG_WAYPOINT;
        else
            k->_status_flg &= ~(BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL);
        k->SetTarget(&none);
    }
    r.orderedAt = yw->_timeStamp;
    Common::Point s = World::PositionToSectorID(gl.x, gl.z);
    printf("flywatch: ORDER t=%.1f gid=%u veh=%d '%s' leg=%d %s sec=(%d,%d)%s\n", yw->_timeStamp / 1000.0, cmdr->_gid,
           (int)cmdr->_vehicleID, yw->_vhclProtos[cmdr->_vehicleID].name.c_str(), (int)r.leg, gl.kind.c_str(), s.x, s.y,
           r.chain ? " chain" : "");
}

void SpawnSquads(NC_STACK_ypaworld *yw)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !robo || g.goals.empty() )
        return;
    const int squad = std::max(1, std::min(8, EnvInt("UA_FLYER_SQUAD", 3)));
    const int aggr = EnvInt("UA_FLYER_AGGR", 25);
    const bool tough = EnvInt("UA_FLYER_TOUGH", 0) == 1;
    std::string only = getenv("UA_FLYER_TYPES") ? getenv("UA_FLYER_TYPES") : "";
    int n = 0;
    for ( int id = 0; id < NC_STACK_ypaworld::NUM_VHCL_PROTO; id++ )
    {
        const World::TVhclProto &p = yw->_vhclProtos[id];
        if ( p.name.empty() || p.energy <= 0 )
            continue;
        if ( p.model_id != BACT_TYPES_BACT && p.model_id != BACT_TYPES_FLYER && p.model_id != BACT_TYPES_UFO )
            continue;
        if ( !only.empty() && ("," + only + ",").find("," + std::to_string(id) + ",") == std::string::npos )
            continue;
        NC_STACK_ypabact *cmdr = nullptr;
        for ( int k = 0; k < squad; k++ )
        {
            ypaworld_arg146 a;
            a.vehicle_id = id;
            const float ang = (n * 0.61f + k * 0.21f);
            a.pos = robo->_position + vec3d(std::cos(ang) * (700.0f + 60.0f * k), -150.0f, std::sin(ang) * (700.0f + 60.0f * k));
            NC_STACK_ypabact *u = yw->ypaworld_func146(&a);
            if ( !u )
                break;
            setState_msg st;
            st.newStatus = BACT_STATUS_CREATE;
            st.setFlags = 0;
            st.unsetFlags = 0;
            u->SetState(&st);
            u->_scale_time = u->_energy_max * 0.2;
            u->_owner = robo->_owner;
            u->_host_station = robo;
            u->setBACT_aggression(aggr);
            u->setBACT_bactCollisions(robo->getBACT_bactCollisions());
            if ( tough )
            {
                u->_energy_max *= 100;
                u->_energy = u->_energy_max;
            }
            if ( !cmdr )
            {
                u->_commandID = dword_5B1128++;
                robo->AddSubject(u);
                cmdr = u;
            }
            else
            {
                u->_commandID = cmdr->_commandID;
                cmdr->AddSubject(u);
            }
        }
        if ( cmdr )
        {
            Routed r;
            r.legs = LegsFor(n);
            r.chain = (n % 2) == 1;
            r.spawned = true;
            r.orderedAt = 0; // ordered once it is built
            g.routed[cmdr->_gid] = r;
            printf("flywatch: SPAWN gid=%u veh=%d '%s' %s squad=%d\n", cmdr->_gid, id, p.name.c_str(), TypeName(cmdr), squad);
            n++;
        }
    }
    printf("flywatch: spawned %d squads\n", n);
}

std::string Probe(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u, float gx, float gz)
{
    char buf[256];
    vec3d dir(gx - u->_position.x, 0.0, gz - u->_position.z);
    float len = dir.length();
    if ( len > 0.0f )
        dir *= 300.0f / len;
    ypaworld_arg136 f;
    f.stPos = u->_position;
    f.vect = dir;
    f.flags = 0;
    yw->ypaworld_func136(&f);
    ypaworld_arg136 d;
    d.stPos = u->_position;
    d.vect = vec3d(0.0, 3000.0, 0.0);
    d.flags = 0;
    yw->ypaworld_func136(&d);
    float fy = 0.0f;
    if ( f.isect && f.skel )
        fy = f.skel->polygons[f.polyID].Normal().y;
    const cellArea *c = u->_pSector;
    snprintf(buf, sizeof(buf), "front=%s%.0f(ny=%.2f) agl=%.0f secH=%.0f secPT=%d secType=%d",
             f.isect ? "hit@" : "clear", f.isect ? f.tVal * 300.0f : 0.0f, fy, d.isect ? d.tVal * 3000.0f : -1.0f,
             c ? c->height : 0.0f, c ? (int)c->PurposeType : -1, c ? (int)c->SectorType : -1);
    return buf;
}

void LogUnit(NC_STACK_ypaworld *yw, const char *tag, NC_STACK_ypabact *u, Watched &w, bool follower, float gx, float gz, float dist)
{
    Common::Point s = World::PositionToSectorID(u->_position);
    Common::Point gs = World::PositionToSectorID(gx, gz);
    // the last window: path flown, net move, climb range
    float path = 0.0f, ymin = 1e9f, ymax = -1e9f;
    for ( size_t i = 0; i < w.samples.size(); i++ )
    {
        if ( i )
            path += (w.samples[i] - w.samples[i - 1]).length();
        ymin = std::min(ymin, (float)w.samples[i].y);
        ymax = std::max(ymax, (float)w.samples[i].y);
    }
    float net = w.samples.size() > 1 ? (w.samples.back() - w.samples.front()).length() : 0.0f;
    const bool outside = gs.x < 1 || gs.y < 1 || gs.x > yw->_mapSize.x - 2 || gs.y > yw->_mapSize.y - 2;
    printf("flywatch: %s lvl=%d t=%.1f gid=%u veh=%d '%s' %s owner=%d %s pos=(%.0f,%.0f,%.0f) sec=(%d,%d) goal=(%.0f,%.0f) "
           "gsec=(%d,%d)%s dist=%.0f closing=%.0f prim=%d secnd=%d flg=0x%x%s%s speed=%.1f dir=(%.2f,%.2f,%.2f) h=%.0f r=%.0f "
           "win[path=%.0f net=%.0f yrange=%.0f] %s\n",
           tag, yw->_levelInfo.LevelID, yw->_timeStamp / 1000.0, u->_gid, (int)u->_vehicleID,
           yw->_vhclProtos[u->_vehicleID].name.c_str(), TypeName(u), (int)u->_owner, follower ? "follower" : "leader",
           u->_position.x, u->_position.y, u->_position.z, s.x, s.y, gx, gz, gs.x, gs.y, outside ? " OUTSIDE" : "", dist,
           FlyerStuck::Judge(w.track, (uint32_t)yw->_timeStamp, ParamsFor(u, follower).WindowMs).Closing, (int)u->_primTtype, (int)u->_secndTtype, (unsigned)u->_status_flg,
           (u->_status_flg & BACT_STFLAG_DODGE_LEFT) ? " dodgeL" : "", (u->_status_flg & BACT_STFLAG_DODGE_RIGHT) ? " dodgeR" : "",
           u->_fly_dir_length, u->_fly_dir.x, u->_fly_dir.y, u->_fly_dir.z, u->_height, u->_radius,
           path, net, w.samples.empty() ? 0.0f : ymax - ymin, Probe(yw, u, gx, gz).c_str());
}

void Summary(NC_STACK_ypaworld *yw)
{
    if ( g.level < 0 )
        return;
    printf("flywatch: SUMMARY lvl=%d gameSecs=%.0f aircraft=%d watchSecs=%.0f episodes=%d freed=%d stuckSecs=%.0f "
           "arrivals=%d meanArrive=%.1f timeouts=%d recoveries=%d\n",
           g.level, (g.lastTime - g.startedAt) / 1000.0, (int)g.seen.size(), g.watchSecs, g.episodes, g.freed, g.stuckSecs,
           g.arrivals, g.arrivals ? g.arriveSecs / g.arrivals : 0.0, g.timeouts, g.recoveries);
    std::string w;
    for ( auto &kv : g.why )
        w += " " + kv.first + "=" + std::to_string((int)kv.second);
    printf("flywatch: NOTWATCHED lvl=%d%s\n", g.level, w.c_str());
    (void)yw;
    fflush(stdout);
}

void CloseEpisode(NC_STACK_ypaworld *yw, uint32_t gid, Watched &w, const char *how)
{
    if ( !w.track.Stuck )
        return;
    g.freed++;
    printf("flywatch: FREED lvl=%d t=%.1f gid=%u veh=%d after=%.1f how=%s\n", yw->_levelInfo.LevelID, yw->_timeStamp / 1000.0,
           gid, w.vehicle, ((uint32_t)yw->_timeStamp - w.track.StuckSince) / 1000.0, how);
    w.track.Stuck = false;
}

void Watch(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u, double dt)
{
    if ( !IsAircraft(u) )
        return;
    if ( u->_status == BACT_STATUS_DEAD )
    {   // an episode of a unit that died ends here (it is no longer stuck, nor did it get anywhere)
        auto it = g.watched.find(u->_gid);
        if ( it != g.watched.end() )
        {
            CloseEpisode(yw, u->_gid, it->second, "dead");
            g.watched.erase(it);
        }
        return;
    }
    g.seen[u->_gid] = true;
    Watched &w = g.watched[u->_gid];
    w.lastSeen = g.frame;
    w.vehicle = u->_vehicleID;
    bool follower;
    float gx = 0.0f, gz = 0.0f;
    const char *why;
    const bool has = u->FlyerGoal(gx, gz, follower, why);
    const float dist = has ? std::hypot(gx - u->_position.x, gz - u->_position.z) : 0.0f;
    const FlyerStuck::Params p = ParamsFor(u, follower);
    if ( yw->_timeStamp >= w.nextSample )
    {
        w.nextSample = yw->_timeStamp + 1000;
        w.samples.push_back(u->_position);
        const size_t keep = p.WindowMs / 1000 + 1;
        if ( w.samples.size() > keep )
            w.samples.erase(w.samples.begin(), w.samples.begin() + (w.samples.size() - keep));
    }
    if ( has && dist > p.ArriveRadius )
        g.watchSecs += dt;
    else
        g.why[has ? "arrived" : why] += dt;
    static const std::string follow = getenv("UA_FLYER_FOLLOW") ? std::string(",") + getenv("UA_FLYER_FOLLOW") + "," : "";
    if ( !follow.empty() && follow.find("," + std::to_string(u->_gid) + ",") != std::string::npos &&
         yw->_timeStamp >= w.nextFollow )
    {   // one line per 250 ms of game time for the units named (by gid)
        w.nextFollow = yw->_timeStamp + 250;
        const vec3d z = u->_rotation.AxisZ();
        std::string extra;
        if ( NC_STACK_ypaufo *ufo = dynamic_cast<NC_STACK_ypaufo *>(u) )
            extra = " ufo[flags=" + std::to_string(ufo->_ufoFlags) + " togo=" + std::to_string((int)ufo->_ufoTogoRisidue) +
                    " ang=" + std::to_string(ufo->_ufoProcAngle) + "]";
        // what it overlaps: other units of its sector, host station collision spheres
        for ( NC_STACK_ypabact *b : u->_pSector->unitsList )
        {
            if ( b == u || b->_status == BACT_STATUS_DEAD )
                continue;
            World::rbcolls *rc = b->getBACT_collNodes();
            if ( rc )
            {
                for ( size_t i = 0; i < rc->roboColls.size(); i++ )
                {
                    const World::TRoboColl &c = rc->roboColls[i];
                    if ( c.robo_coll_radius < 0.01 )
                        continue;
                    vec3d cp = b->_position + b->_rotation.Transpose().Transform(c.coll_pos);
                    float dd = (u->_position - cp).length();
                    if ( dd <= u->_radius + c.robo_coll_radius )
                        extra += " in[robo" + std::to_string(b->_gid) + "/" + std::to_string(i) + " d=" + std::to_string((int)dd) +
                                 " r=" + std::to_string((int)c.robo_coll_radius) + "]";
                }
            }
            else if ( (u->_position - b->_position).length() <= 2 * u->_radius )
                extra += " near[" + std::to_string(b->_gid) + "]";
        }
        printf("flyfollow: t=%.2f gid=%u st=%d prim=%d secnd=%d flg=0x%x has=%d why=%s dist=%.0f fol=%d pos=(%.0f,%.0f,%.0f) "
               "az=(%.2f,%.2f,%.2f) fly=(%.2f,%.2f,%.2f)x%.1f tdir=(%.2f,%.2f,%.2f)%s %s\n",
               yw->_timeStamp / 1000.0, u->_gid, (int)u->_status, (int)u->_primTtype, (int)u->_secndTtype, (unsigned)u->_status_flg,
               (int)has, why, dist, (int)follower, u->_position.x, u->_position.y, u->_position.z, z.x, z.y, z.z,
               u->_fly_dir.x, u->_fly_dir.y, u->_fly_dir.z, u->_fly_dir_length, u->_target_dir.x, u->_target_dir.y,
               u->_target_dir.z, extra.c_str(), has ? Probe(yw, u, gx, gz).c_str() : "");
    }
    if ( u->_unstickCount != w.recoverCount )
    {   // the game's own recovery of a stuck unit (NC_STACK_ypabact::FlyerUnstick): which action it took
        static const char *kinds[] = {"RECOVER-NONE", "RECOVER-CLIMB", "RECOVER-TURN", "RECOVER-?"};
        if ( u->_unstickLast != 0 )
            g.recoveries++;
        LogUnit(yw, kinds[u->_unstickLast & 3], u, w, follower, gx, gz, dist);
        w.recoverCount = u->_unstickCount;
    }
    if ( u->_unstickMode != w.recover )
    {   // a climb or turn ended: done, cancelled (no longer applies) or turned into a turn after the climb
        if ( !u->_unstickMode || w.recover )
            printf("flywatch: RECOVER-END lvl=%d t=%.1f gid=%u veh=%d mode=%d->%d end=%s has=%d why=%s pos=(%.0f,%.0f,%.0f) dist=%.0f\n",
                   yw->_levelInfo.LevelID, yw->_timeStamp / 1000.0, u->_gid, (int)u->_vehicleID, w.recover, u->_unstickMode,
                   u->_unstickMode ? "climb-then-turn" : (u->_unstickEnd == 2 ? "cancelled-or-deadline" : u->_unstickEnd == 3 ? "climb-15s-up" : u->_unstickEnd == 4 ? "climb-high-above-ground" : w.recover == 2 ? "turn-done" : "climb-way-clear"), (int)has, why,
                   u->_position.x, u->_position.y, u->_position.z, dist);
        w.recover = u->_unstickMode;
    }
    static const bool samples = EnvInt("UA_FLYER_SAMPLES", 0) == 1;
    if ( samples && yw->_timeStamp >= w.nextLog )
    {   // one line per second of game time and aircraft: the raw input of the stuck test (threshold studies)
        w.nextLog = yw->_timeStamp + 1000;
        printf("fs: lvl=%d t=%d gid=%u veh=%d k=%s o=%d f=%d w=%d d=%.0f x=%.0f z=%.0f gx=%.0f gz=%.0f ts=%.1f\n",
               yw->_levelInfo.LevelID, (int)yw->_timeStamp, u->_gid, (int)u->_vehicleID, TypeName(u), (int)u->_owner,
               (int)follower, (int)has, dist, u->_position.x, u->_position.z, gx, gz, u->TopSpeed());
    }
    const bool wasStuck = w.track.Stuck;
    const uint32_t since = w.track.StuckSince;
    const float oldGx = w.track.GoalX, oldGz = w.track.GoalZ;
    const bool wasActive = w.track.Active;
    const FlyerStuck::Event e = FlyerStuck::Update(w.track, p, (uint32_t)yw->_timeStamp, has, gx, gz, dist, u->_position.x, u->_position.z,
                                                   follower ? (uintptr_t)u->_parent : 0);
    if ( w.track.Stuck )
        g.stuckSecs += dt;
    if ( e == FlyerStuck::Event::Started )
    {
        g.episodes++;
        w.stuckLogAt = yw->_timeStamp + 5000;
        w.stillLines = 0;
        LogUnit(yw, "STUCK", u, w, follower, gx, gz, dist);
    }
    else if ( e == FlyerStuck::Event::Freed && wasStuck )
    {
        g.freed++;
        const bool newGoal = wasActive && !follower && std::hypot(gx - oldGx, gz - oldGz) > p.Progress;
        const char *how = !has ? why : (dist <= p.ArriveRadius ? "arrived" : (newGoal ? "newgoal" : "progress"));
        printf("flywatch: FREED lvl=%d t=%.1f gid=%u veh=%d after=%.1f how=%s\n", yw->_levelInfo.LevelID, yw->_timeStamp / 1000.0,
               u->_gid, (int)u->_vehicleID, ((uint32_t)yw->_timeStamp - since) / 1000.0, how);
    }
    else if ( w.track.Stuck && yw->_timeStamp >= w.stuckLogAt && w.stillLines < 6 )
    {
        w.stuckLogAt = yw->_timeStamp + 10000;
        w.stillLines++;
        LogUnit(yw, "STILL", u, w, follower, gx, gz, dist);
    }
}

void RouteAll(NC_STACK_ypaworld *yw)
{
    NC_STACK_ypabact *robo = yw->_userRobo;
    if ( !robo )
        return;
    const int32_t legMs = EnvInt("UA_FLYER_LEG_SECS", 150) * 1000;
    int n = (int)g.routed.size();
    std::map<uint32_t, bool> alive;
    for ( NC_STACK_ypabact *cmdr : robo->_kidList )
    {
        if ( !IsAircraft(cmdr) || cmdr->_status == BACT_STATUS_DEAD )
            continue;
        alive[cmdr->_gid] = true;
        auto it = g.routed.find(cmdr->_gid);
        if ( it == g.routed.end() )
        {   // a squad the level or the player made: route it too
            Routed r;
            r.legs = LegsFor(n);
            r.chain = (n % 2) == 1;
            it = g.routed.emplace(cmdr->_gid, r).first;
            n++;
        }
        Routed &r = it->second;
        if ( cmdr->_status == BACT_STATUS_CREATE || cmdr->_status == BACT_STATUS_BEAM )
            continue;
        if ( r.orderedAt == 0 )
        {
            OrderLeg(yw, cmdr, r);
            continue;
        }
        const Goal &gl = g.goals[r.legs[r.leg % r.legs.size()]];
        const float d = std::hypot(gl.x - cmdr->_position.x, gl.z - cmdr->_position.z);
        const bool timeout = yw->_timeStamp - r.orderedAt > legMs;
        if ( d < 450.0f || timeout )
        {
            const double secs = (yw->_timeStamp - r.orderedAt) / 1000.0;
            if ( timeout && d >= 450.0f )
            {
                g.timeouts++;
                printf("flywatch: TIMEOUT lvl=%d t=%.1f gid=%u veh=%d leg=%d %s dist=%.0f after=%.1f\n", yw->_levelInfo.LevelID,
                       yw->_timeStamp / 1000.0, cmdr->_gid, (int)cmdr->_vehicleID, (int)r.leg, gl.kind.c_str(), d, secs);
            }
            else
            {
                g.arrivals++;
                g.arriveSecs += secs;
                printf("flywatch: ARRIVE lvl=%d t=%.1f gid=%u veh=%d '%s' leg=%d %s after=%.1f\n", yw->_levelInfo.LevelID,
                       yw->_timeStamp / 1000.0, cmdr->_gid, (int)cmdr->_vehicleID, yw->_vhclProtos[cmdr->_vehicleID].name.c_str(),
                       (int)r.leg, gl.kind.c_str(), secs);
            }
            r.leg++;
            if ( r.chain && !timeout && (cmdr->_status_flg & BACT_STFLAG_WAYPOINT) && cmdr->_waypoints_count > 1 &&
                 cmdr->_current_waypoint < cmdr->_waypoints_count - 1 )
                r.orderedAt = yw->_timeStamp; // the chain carries on by itself; time the next leg
            else
                OrderLeg(yw, cmdr, r);
        }
    }
    for ( auto it = g.routed.begin(); it != g.routed.end(); )
        it = alive.count(it->first) ? std::next(it) : g.routed.erase(it);
}

void Trace(NC_STACK_ypaworld *yw, int every)
{
    if ( yw->_timeStamp < g.nextTrace )
        return;
    g.nextTrace = yw->_timeStamp + every;
    auto line = [&](NC_STACK_ypabact *u) {
        printf("utrace: lvl=%d t=%d gid=%u veh=%d type=%d owner=%d st=%d pos=%.2f,%.2f,%.2f\n", yw->_levelInfo.LevelID,
               (int)yw->_timeStamp, u->_gid, (int)u->_vehicleID, (int)u->_bact_type, (int)u->_owner, (int)u->_status,
               u->_position.x, u->_position.y, u->_position.z);
    };
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
    {
        line(robo);
        for ( NC_STACK_ypabact *c : robo->_kidList )
        {
            line(c);
            for ( NC_STACK_ypabact *k : c->_kidList )
                line(k);
        }
    }
}

}

void ypaworld_FlyerWatch(NC_STACK_ypaworld *yw)
{
    static const bool watch = EnvInt("UA_FLYER_WATCH", 0) == 1;
    static const bool routes = EnvInt("UA_FLYER_ROUTES", 0) == 1;
    static const int trace = EnvInt("UA_UNIT_TRACE", 0);
    if ( !watch && !routes && trace <= 0 )
        return;
    if ( yw->_levelInfo.State != TLevelInfo::STATE_PLAYING )
        return;

    if ( g.level != yw->_levelInfo.LevelID || yw->_timeStamp < g.lastTime )
    {
        Summary(yw);
        g = LevelState();
        g.level = yw->_levelInfo.LevelID;
        g.startedAt = yw->_timeStamp;
        g.lastTime = yw->_timeStamp;
        if ( routes || watch )
            BuildGoals(yw);
        printf("flywatch: level %d recovery switch=%s active=%d net=%d\n", g.level, FlyerRecovery::Key(FlyerRecovery::Choice()),
               (int)FlyerRecovery::Active(yw->_isNetGame), (int)yw->_isNetGame);
    }
    const double dt = (yw->_timeStamp - g.lastTime) / 1000.0;
    g.lastTime = yw->_timeStamp;

    if ( trace > 0 )
        Trace(yw, trace);

    if ( routes )
    {
        if ( !g.spawned && yw->_timeStamp - g.startedAt > 3000 )
        {
            g.spawned = true;
            SpawnSquads(yw);
        }
        if ( g.spawned && yw->_timeStamp >= g.nextRoute && !g.goals.empty() )
        {
            g.nextRoute = yw->_timeStamp + 500;
            RouteAll(yw);
        }
    }

    if ( watch )
    {
        g.frame++;
        for ( NC_STACK_ypabact *robo : yw->_unitsList )
            for ( NC_STACK_ypabact *c : robo->_kidList )
            {
                Watch(yw, c, dt);
                for ( NC_STACK_ypabact *k : c->_kidList )
                    Watch(yw, k, dt);
            }
        for ( auto it = g.watched.begin(); it != g.watched.end(); )
        {   // a unit no longer in the unit tree (removed, recycled): its episode ends here
            if ( it->second.lastSeen != g.frame )
            {
                CloseEpisode(yw, it->first, it->second, "gone");
                it = g.watched.erase(it);
            }
            else
                ++it;
        }
        static int32_t nextSum = 0;
        if ( yw->_timeStamp >= nextSum || yw->_timeStamp + 120000 < nextSum )
        {
            nextSum = yw->_timeStamp + 60000;
            Summary(yw);
        }
    }

    // the mission end, after this update was watched (an episode that ended in it is closed, not listed open)
    static const int endSecs = EnvInt("UA_FLYER_END_SECS", 0);
    if ( endSecs > 0 && yw->_timeStamp - g.startedAt >= endSecs * 1000 )
    {   // end the mission after this much GAME time (UA_AUTOSTART_SECONDS counts real time)
        Summary(yw);
        for ( auto &kv : g.watched )
            if ( kv.second.track.Stuck )   // still stuck, and alive, when the mission ends
                printf("flywatch: OPEN lvl=%d t=%.1f gid=%u veh=%d after=%.1f\n", g.level, yw->_timeStamp / 1000.0, kv.first,
                       kv.second.vehicle, ((uint32_t)yw->_timeStamp - kv.second.track.StuckSince) / 1000.0);
        printf("flywatch: END lvl=%d after %d game seconds\n", g.level, endSecs);
        fflush(stdout);
        TLevelInfo &li = yw->_levelInfo;
        if ( !li.Gates.empty() )
        {
            li.GateCompleteID = 0;
            li.State = TLevelInfo::STATE_COMPLETED;
        }
        else
            li.State = TLevelInfo::STATE_ABORTED;
        g.level = -1; // no second summary
        return;
    }
}

#endif
