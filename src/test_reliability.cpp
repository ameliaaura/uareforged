// TEST ONLY: staged cases for the station hand-over and the rock sled's blast (test_reliability.h). Empty unless
// UA_TEST_HOOKS.
#include "test_reliability.h"

#ifdef UA_TEST_HOOKS

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>
#include <algorithm>
#include "includes.h"
#include "yw.h"
#include "yparobo.h"
#include "ypacar.h"
#include "mg_sight.h"

extern uint64_t g_mgSightRays, g_mgSightBlocked, g_mgSightTicks, g_mgShots, g_mgUnitHits; // ypabact.cpp
extern uint64_t g_mislScans, g_mislScanTicks; // ypamissile.cpp

namespace
{

int OwnerSectors(NC_STACK_ypaworld *yw, int owner)
{
    int n = 0;
    for (int y = 0; y < yw->_mapSize.y; y++)
        for (int x = 0; x < yw->_mapSize.x; x++)
            if ( yw->_cells(x, y).owner == owner )
                n++;
    return n;
}

struct Target
{
    const char *where;
    NC_STACK_ypabact *u;
};

NC_STACK_ypabact *SpawnFor(NC_STACK_ypaworld *yw, int vid, const vec3d &pos, bool tough, NC_STACK_ypabact *host = NULL);

// the scenery on the straight line a -> b: the distance to the first hit, or -1 for none
float SceneryOn(NC_STACK_ypaworld *yw, const vec3d &a, const vec3d &b)
{
    ypaworld_arg136 r;
    r.stPos = a;
    r.vect = b - a;
    r.flags = 0;
    yw->ypaworld_func149(&r);
    return r.isect ? (float)(r.isectPos - a).length() : -1.0f;
}

// nothing solid within 120 of the spot in eight directions (not inside or against a building)
bool ClearAround(NC_STACK_ypaworld *yw, const vec3d &p)
{
    for (int a = 0; a < 8; a++)
        if ( SceneryOn(yw, p, p + vec3d(std::cos(a * 0.785398f) * 120.0, 0.0, std::sin(a * 0.785398f) * 120.0)) >= 0.0f )
            return false;
    return true;
}

// the collision ground (terrain or a roof) under x,z: its height, from a trace straight down (y grows downward)
float GroundY(NC_STACK_ypaworld *yw, float x, float z, float fallback)
{
    float d;
    const vec3d top(x, fallback - 3000.0, z);
    if ( yw->SceneryTrace(top, vec3d(x, fallback + 3000.0, z), &d) )
        return top.y + d;
    return fallback;
}

// keep a unit on its spot (all three coordinates: standing on the ground, as placed)
void Hold(NC_STACK_ypabact *u, const vec3d &at)
{
    u->_position = at;
    u->_old_pos = at;
    u->_fly_dir_length = 0.0;
}

// a spot standing on the ground: `overeof` (the unit's own height over the ground) above the collision ground
vec3d OnGround(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u, const vec3d &p)
{
    return vec3d(p.x, GroundY(yw, p.x, p.z, p.y) - (u ? u->_overeof : 0.0), p.z);
}

void Face(NC_STACK_ypabact *u, const vec3d &at)
{
    vec3d z = at - u->_position;
    z.y = 0.0;
    if ( z.length() < 1.0 )
        return;
    z.normalise();
    const vec3d y(0.0, 1.0, 0.0);
    const vec3d x(z.z, 0.0, -z.x); // y x z
    u->_rotation.SetX(x);
    u->_rotation.SetY(y);
    u->_rotation.SetZ(z);
}

void MgProbe(NC_STACK_ypaworld *yw, int sec)
{
    static int at = -2, gunVid = 1, tgtVid = 1, mode = 0, stage = 0, costEvery = 0, costNext = 0;
    static NC_STACK_ypabact *gun = NULL, *hidden = NULL, *open = NULL;
    static int eHidden = 0, eOpen = 0;
    static uint32_t frames = 0;
    static uint64_t rays0 = 0, blk0 = 0, ticks0 = 0, shots0 = 0, hits0 = 0;
    static vec3d holdGun, holdHidden, holdOpen;
    static int stress = 0;
    static std::vector<NC_STACK_ypabact *> extra; // UA_TEST_MG_STRESS: more guns around the gun, same targets
    static std::vector<vec3d> holdExtra;
    if ( at == -2 )
    {
        at = -1;
        if ( const char *e = getenv("UA_TEST_MG") )
            sscanf(e, "%d:%d:%d:%d", &at, &gunVid, &tgtVid, &mode);
        if ( const char *e = getenv("UA_TEST_MG_COST") )
            costEvery = atoi(e);
        if ( const char *e = getenv("UA_TEST_MG_STRESS") )
            stress = std::max(0, std::min(200, atoi(e)));
        costNext = costEvery;
    }
    frames++;
    if ( costEvery > 0 && sec >= costNext )
    {
        const double us = (g_mgSightTicks - ticks0) * 1e6 / (double)SDL_GetPerformanceFrequency();
        printf("[TEST-MGCOST] t=%d level %d high-rate %d: %u frames, %llu machine-gun shots, %llu unit hits, %llu sight "
               "rays (%llu blocked), %.0f us in them = %.2f us a frame, %.2f us a ray\n", yw->_timeStamp,
               yw->_levelInfo.LevelID, (int)yw->HighRate(), frames, (unsigned long long)(g_mgShots - shots0),
               (unsigned long long)(g_mgUnitHits - hits0), (unsigned long long)(g_mgSightRays - rays0),
               (unsigned long long)(g_mgSightBlocked - blk0), us, frames ? us / frames : 0.0,
               g_mgSightRays > rays0 ? us / (g_mgSightRays - rays0) : 0.0);
        fflush(stdout);
        static uint64_t scans0 = 0, scanTicks0 = 0;
        printf("[TEST-MGCOST] t=%d missile added-station scans: %llu, %.0f us in them (%.3f us a scan)\n", yw->_timeStamp,
               (unsigned long long)(g_mislScans - scans0), (g_mislScanTicks - scanTicks0) * 1e6 / (double)SDL_GetPerformanceFrequency(),
               g_mislScans > scans0 ? (g_mislScanTicks - scanTicks0) * 1e6 / (double)SDL_GetPerformanceFrequency() / (g_mislScans - scans0) : 0.0);
        scans0 = g_mislScans; scanTicks0 = g_mislScanTicks;
        frames = 0; rays0 = g_mgSightRays; blk0 = g_mgSightBlocked; ticks0 = g_mgSightTicks;
        shots0 = g_mgShots; hits0 = g_mgUnitHits;
        costNext = sec + costEvery;
    }
    if ( at < 0 )
        return;

    const int me = yw->_userRobo->_owner;
    if ( stage == 0 && sec >= at )
    {
        stage = 1;
        NC_STACK_ypabact *enemyRobo = NULL;
        for ( NC_STACK_ypabact *r : yw->_unitsList )
            if ( r->_bact_type == BACT_TYPES_ROBO && r->_owner != me && r->_owner != 0 && r->_status != BACT_STATUS_DEAD )
                enemyRobo = r;
        if ( !enemyRobo )
        {
            at = -1;
            return;
        }
        const int enemy = enemyRobo->_owner;
        const Common::Point rc = yw->_userRobo->_cellId;
        bool found = false;
        vec3d P, H, O;
        for (int d = 0; d <= 6 && !found; d++)
            for (int cy = rc.y - d; cy <= rc.y + d && !found; cy++)
                for (int cx = rc.x - d; cx <= rc.x + d && !found; cx++)
                {
                    if ( std::max(abs(cx - rc.x), abs(cy - rc.y)) != d || cx < 2 || cy < 2 || cx > yw->_mapSize.x - 3 || cy > yw->_mapSize.y - 3 )
                        continue;
                    for (int sub = 0; sub < 9 && !found; sub++)
                    {
                        const float px = (cx + 0.5f) * World::CVSectorLength + (sub % 3 - 1) * 300.0f;
                        const float pz = -(cy + 0.5f) * World::CVSectorLength - (sub / 3 - 1) * 300.0f;
                        cellArea *pc = yw->GetSector(Common::Point(cx, cy));
                        P = vec3d(px, pc->height - 60.0, pz);
                        bool haveH = false, haveO = false;
                        if ( mode == 2 )
                        {
                            // a gun right against a wall: the wall within 30 of the spot, the target 500 beyond it
                            for (int a = 0; a < 16 && !haveH; a++)
                                for (float back = 0.0f; back <= 60.0f && !haveH; back += 5.0f)
                                {
                                    const float ang = a * 0.3926991f;
                                    const vec3d d(std::cos(ang), 0.0, std::sin(ang));
                                    const vec3d Q = P - d * back;
                                    const float w = SceneryOn(yw, Q, Q + d * 40.0);
                                    if ( !(w > 0.0f && w <= 30.0f) )
                                        continue;
                                    const vec3d T0 = Q + d * 520.0;
                                    cellArea *tc = yw->GetSector(World::PositionToSectorID(T0));
                                    if ( !tc )
                                        continue;
                                    const vec3d T(T0.x, tc->height - 60.0, T0.z);
                                    if ( !ClearAround(yw, T) )
                                        continue;
                                    P = Q;
                                    H = T;
                                    haveH = true;
                                }
                            if ( !haveH )
                                continue;
                        }
                        else if ( !ClearAround(yw, P) )
                            continue;
                        for (int a = 0; a < 16 && !(haveH && haveO); a++)
                            for (float dist : {450.0f, 650.0f})
                            {
                                const float ang = a * 0.3926991f;
                                const float tx = px + std::cos(ang) * dist, tz = pz + std::sin(ang) * dist;
                                cellArea *tc = yw->GetSector(World::PositionToSectorID(vec3d(tx, 0.0, tz)));
                                if ( !tc )
                                    continue;
                                const vec3d T(tx, tc->height - 60.0, tz);
                                if ( !ClearAround(yw, T) )
                                    continue;
                                const float hit = SceneryOn(yw, P, T);
                                const float back = SceneryOn(yw, T, P);
                                if ( mode != 2 && !haveH && hit > 0.0f && hit < dist * 0.6f && back > 0.0f && back < dist * 0.6f )
                                    { H = T; haveH = true; }   // an obstacle in the middle, open around both ends
                                else if ( !haveO && hit < 0.0f && fabs(tc->height - pc->height) < 50.0 )
                                    { O = T; haveO = true; }
                            }
                        found = haveH && haveO;
                    }
                }
        if ( !found )
        {
            printf("[TEST-MG] t=%d no spot with a hidden and an open target found near the station\n", yw->_timeStamp);
            fflush(stdout);
            at = -1;
            return;
        }
        gun = SpawnFor(yw, gunVid, P, true);
        hidden = SpawnFor(yw, tgtVid, H, true, enemyRobo);
        open = SpawnFor(yw, tgtVid, O, true, enemyRobo);
        // each on the collision ground under its spot, at its own height over it (not sunk into a raised tile)
        if ( gun ) P = OnGround(yw, gun, P);
        if ( hidden ) H = OnGround(yw, hidden, H);
        if ( open ) O = OnGround(yw, open, O);
        for ( NC_STACK_ypabact *u : {gun, hidden, open} )
            if ( u )
                Hold(u, u == gun ? P : (u == hidden ? H : O));
        for ( NC_STACK_ypabact *u : {gun, hidden, open} )
            if ( u )
                u->setBACT_aggression(mode == 3 && u != gun ? 100 : 0); // mode 3: the two enemy tanks are the shooters
        holdGun = P;
        holdHidden = H;
        holdOpen = O;
        if ( mode == 3 )
            for ( NC_STACK_ypabact *s : {hidden, open} )
                if ( s && gun )
                {
                    setTarget_msg t;
                    t.tgt_type = BACT_TGT_TYPE_UNIT;
                    t.tgt.pbact = gun;
                    t.tgt_pos = gun->_position;
                    t.priority = 0;
                    s->SetTarget(&t);
                }
        for (int n = 0; n < stress; n++) // in a ring around the gun (not stacked on one spot)
        {
            const float ang = n * 6.2831853f / std::max(1, stress);
            const vec3d at1 = P + vec3d(std::cos(ang), 0.0, std::sin(ang)) * (90.0f + 40.0f * (n % 3));
            if ( NC_STACK_ypabact *g = SpawnFor(yw, gunVid, at1, true) )
            {
                const vec3d at2 = OnGround(yw, g, at1);
                Hold(g, at2);
                g->setBACT_aggression(0);
                extra.push_back(g);
                holdExtra.push_back(at2);
            }
        }
        printf("[TEST-MG] t=%d gun at %.0f,%.0f,%.0f (mgun %d); hidden target (owner %d) at %.0f,%.0f,%.0f, open target "
               "at %.0f,%.0f,%.0f\n", yw->_timeStamp, P.x, P.y, P.z, gun ? gun->_mgun : -2, enemy, H.x, H.y, H.z, O.x, O.y, O.z);
        fflush(stdout);
        return;
    }
    if ( !gun || !hidden || !open || stage == 0 || stage >= 4 )
        return;

    Hold(gun, holdGun);
    Hold(hidden, holdHidden);
    Hold(open, holdOpen);
    NC_STACK_ypabact *tgt = (sec < at + 5) ? hidden : open;
    if ( stage == 1 && sec >= at + 3 )
    {
        stage = 2;
        eHidden = hidden->_energy;
        eOpen = open->_energy;
        printf("[TEST-MG] t=%d high-rate %d: firing at the hidden target; scenery on the line gun->target at %.0f of %.0f\n",
               yw->_timeStamp, (int)yw->HighRate(), SceneryOn(yw, gun->_position, hidden->_position),
               (hidden->_position - gun->_position).length());
        fflush(stdout);
    }
    if ( stage == 2 && sec >= at + 5 )
    {
        stage = 3;
        printf("[TEST-MG] t=%d hidden target: energy %d -> %d (%s); now firing at the open target; scenery on the line at "
               "%.0f of %.0f\n", yw->_timeStamp, eHidden, hidden->_energy, hidden->_energy < eHidden ? "HIT" : "not hit",
               SceneryOn(yw, gun->_position, open->_position), (open->_position - gun->_position).length());
        fflush(stdout);
    }
    if ( stage == 3 && sec >= at + 7 )
    {
        stage = 4;
        printf("[TEST-MG] t=%d open target: energy %d -> %d (%s)\n", yw->_timeStamp, eOpen, open->_energy,
               open->_energy < eOpen ? "HIT" : "not hit");
        fflush(stdout);
        return;
    }
    if ( stage >= 1 && mode == 3 )
    {
        // the computer's tanks decide for themselves; the hidden one may fire only from stage 2, the open one from 3
        static int lastLog = -1;
        if ( sec != lastLog )
        {
            lastLog = sec;
            for ( NC_STACK_ypabact *s : {hidden, open} )
            {
                // the tank's own shot line (its facing): how far beside the gun it passes, and the scenery on it
                const vec3d dz = s->_rotation.AxisZ();
                const vec3d to = gun->_position - s->_position;
                const float entry = MgSight::EntryDistance(to.dot(dz), (dz * to).length(), gun->_radius);
                float fd = -1.0f;
                if ( !yw->SceneryTrace(s->_position, s->_position + dz * entry, &fd) ) fd = -1.0f;
                printf("[TEST-MG] t=%d AI %s tank: target %s, covered %d, machine-gun shots so far %u; its shot line passes "
                       "%.0f beside the gun (gun radius %.0f), scenery on it at %.0f of %.0f; the gun's energy %d\n",
                       yw->_timeStamp, s == hidden ? "hidden" : "open",
                       (s->_primTtype == BACT_TGT_TYPE_UNIT && s->_primT.pbact == gun) ? "the gun" :
                       (s->_primTtype == BACT_TGT_TYPE_UNIT ? "another unit" : "none"), (int)s->_mgCoverBlocked,
                       s->_mgShotsTest, (dz * to).length(), gun->_radius, fd, entry, gun->_energy);
            }
            fflush(stdout);
        }
        return;
    }
    if ( stage >= 2 )
    {
        bact_arg105 a;
        a.field_C = yw->_updateMessage.frameTime / 1000.0f;
        // the shot line: at the target, or (mode 1) off its centre by 90 % of its radius, sideways
        auto aim = [&](NC_STACK_ypabact *g) {
            vec3d at2 = tgt->_position;
            if ( mode == 1 )
            {
                vec3d to = tgt->_position - g->_position;
                vec3d side(-to.z, 0.0, to.x);
                if ( side.normalise() > 0.0 )
                    at2 += side * (0.9 * tgt->_radius);
            }
            Face(g, at2);
            vec3d dir = at2 - g->_position;
            dir.normalise();
            a.field_0 = dir;
            a.field_10 = g->_clock;
        };
        const uint64_t r0 = g_mgSightRays, b0 = g_mgSightBlocked;
        const int e0 = tgt->_energy;
        aim(gun);
        gun->FireMinigun(&a);
        for (size_t n = 0; n < extra.size(); n++)
        {
            Hold(extra[n], holdExtra[n]);
            aim(extra[n]);
            extra[n]->FireMinigun(&a);
        }
        static int lastLog = -1;
        if ( sec != lastLog ) // one line a second: this frame's sight ray and damage
        {
            lastLog = sec;
            aim(gun);
            const vec3d to = tgt->_position - gun->_position;
            const float entry = MgSight::EntryDistance(to.dot(a.field_0), (a.field_0 * to).length(), tgt->_radius);
            float fd = -1.0f, rd = -1.0f;
            const vec3d E = gun->_position + a.field_0 * entry;
            if ( !yw->SceneryTrace(gun->_position, E, &fd) ) fd = -1.0f;
            if ( !yw->SceneryTrace(E, gun->_position, &rd) ) rd = -1.0f;
            printf("[TEST-MG] t=%d frame: %s target, mode %d, %d guns, sight rays %d (blocked %d), damage %d | gun's line: "
                   "entry %.0f, out %.0f, back %.0f; ground under gun %.0f, under target %.0f (y down)\n", yw->_timeStamp,
                   tgt == hidden ? "hidden" : "open", mode, 1 + (int)extra.size(), (int)(g_mgSightRays - r0),
                   (int)(g_mgSightBlocked - b0), e0 - tgt->_energy, entry, fd, rd,
                   GroundY(yw, gun->_position.x, gun->_position.z, gun->_position.y) - gun->_position.y,
                   GroundY(yw, tgt->_position.x, tgt->_position.z, tgt->_position.y) - tgt->_position.y);
            fflush(stdout);
        }
    }
}

NC_STACK_ypabact *SpawnFor(NC_STACK_ypaworld *yw, int vid, const vec3d &pos, bool tough, NC_STACK_ypabact *host)
{
    ypaworld_arg146 a;
    a.vehicle_id = vid;
    a.pos = pos;
    NC_STACK_ypabact *u = yw->ypaworld_func146(&a);
    if ( !u )
        return NULL;
    static uint32_t cmd = 0x7e0000;
    u->_commandID = cmd++;
    if ( !host )
        host = yw->_userRobo;
    u->_owner = host->_owner;
    u->_host_station = dynamic_cast<NC_STACK_yparobo *>(host);
    host->AddSubject(u);
    setState_msg s;
    s.newStatus = BACT_STATUS_NORMAL;
    s.setFlags = 0;
    s.unsetFlags = 0;
    u->SetState(&s);
    if ( tough )
    {
        u->_energy_max *= 100;
        u->_energy = u->_energy_max;
    }
    return u;
}

}

void ypaworld_ReliabilityProbe(NC_STACK_ypaworld *yw)
{
    static bool read = false;
    static int killAt = -1, killOwner = 0, killLeft = 0, killReportAt = -1;
    static int sledAt = -1, sledVid = 11, targetVid = 1;
    static int sledStage = 0;
    static NC_STACK_ypacar *sled = NULL;
    static NC_STACK_ypabact *killable = NULL;
    static int stationSledAt = -2, stationBlasts = 3, sectorsEvery = 0, sectorsNext = 0;
    static NC_STACK_ypacar *stationSled = NULL;
    static std::vector<Target> targets;

    if ( !read )
    {
        read = true;
        if ( const char *e = getenv("UA_TEST_STATION_KILL") )
            if ( sscanf(e, "%d:%d:%d", &killAt, &killOwner, &killLeft) != 3 )
                killAt = -1;
        if ( const char *e = getenv("UA_TEST_SLED") )
            sscanf(e, "%d:%d:%d", &sledAt, &sledVid, &targetVid);
    }
    if ( !yw->_userRobo )
        return;

    // seconds since this mission's first frame (a mission loaded from a save starts at its saved game time)
    static int level = -1;
    static uint32_t t0 = 0;
    if ( level != yw->_levelInfo.LevelID || (uint32_t)yw->_timeStamp < t0 )
    {
        level = yw->_levelInfo.LevelID;
        t0 = yw->_timeStamp;
    }
    const int sec = (yw->_timeStamp - t0) / 1000;
    const int me = yw->_userRobo->_owner;
    MgProbe(yw, sec);

    if ( killAt >= 0 && sec >= killAt && killLeft > 0 )
    {
        for ( NC_STACK_ypabact *robo : yw->_unitsList )
            if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_owner == killOwner && robo->_status != BACT_STATUS_DEAD
                 && !(robo->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2)) )
            {
                const uint32_t gid = robo->_gid;
                bact_arg84 e;
                e.energy = -100000000;
                e.unit = yw->_userRobo;
                robo->ModifyEnergy(&e);
                killLeft--;
                printf("[TEST-STATION] t=%d station 0x%08x of owner %d destroyed by the player (%d more): owner %d has %d "
                       "sectors, the player %d\n", yw->_timeStamp, gid, killOwner, killLeft, killOwner,
                       OwnerSectors(yw, killOwner), OwnerSectors(yw, me));
                fflush(stdout);
                break;
            }
        killReportAt = sec + 3;
    }
    if ( killReportAt >= 0 && sec >= killReportAt && killLeft <= 0 )
    {
        int living = 0, wrecks = 0;
        for ( NC_STACK_ypabact *robo : yw->_unitsList )
            if ( robo->_bact_type == BACT_TYPES_ROBO && robo->_owner == killOwner )
                (robo->_status == BACT_STATUS_DEAD || (robo->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2)) ? wrecks : living)++;
        printf("[TEST-STATION] t=%d 3 s later: owner %d has %d sectors (%d living stations, %d wrecks in the unit list), "
               "the player %d\n", yw->_timeStamp, killOwner, OwnerSectors(yw, killOwner), living, wrecks, OwnerSectors(yw, me));
        fflush(stdout);
        killReportAt = -1;
    }

    // UA_TEST_SLED_STATION=<s>[:<blasts>]: a sled of this player set off <blasts> times, one frame apart, 100 from the
    // first living station of another owner (in versus: the other player's); UA_TEST_SECTORS=<s>: every <s> seconds
    // each owner's sectors and stations
    if ( stationSledAt == -2 )
    {
        stationSledAt = -1;
        if ( const char *e = getenv("UA_TEST_SLED_STATION") )
            sscanf(e, "%d:%d", &stationSledAt, &stationBlasts);
        if ( const char *e = getenv("UA_TEST_SECTORS") )
            sectorsEvery = atoi(e);
    }
    if ( stationSledAt >= 0 && sec >= stationSledAt && stationBlasts > 0 )
    {
        NC_STACK_ypabact *foe = NULL;
        for ( NC_STACK_ypabact *r : yw->_unitsList )
            if ( r->_bact_type == BACT_TYPES_ROBO && r->_owner != me && r->_owner != 0 && r->_status != BACT_STATUS_DEAD )
                foe = r;
        if ( !stationSled && foe )
        {
            stationSled = dynamic_cast<NC_STACK_ypacar *>(SpawnFor(yw, sledVid, foe->_position + vec3d(100.0, 0.0, 0.0), false));
            printf("[TEST-SLED] t=%d a sled of owner %d placed 100 from station 0x%08x of owner %d (energy %d)\n", yw->_timeStamp,
                   me, foe->_gid, foe->_owner, foe->_energy);
            fflush(stdout);
        }
        else if ( stationSled && sec >= stationSledAt + 1 )
        {
            stationSled->DoKamikaze();
            stationBlasts--;
            printf("[TEST-SLED] t=%d blast %s (station of the other owner here: %s)\n", yw->_timeStamp,
                   stationBlasts ? "set off" : "set off, the last", foe ? "alive" : "gone");
            fflush(stdout);
        }
    }
    if ( sectorsEvery > 0 && sec >= sectorsNext )
    {
        sectorsNext = sec + sectorsEvery;
        std::string line;
        for (int o = 1; o < 8; o++)
        {
            const int n = OwnerSectors(yw, o);
            int alive = 0, gone = 0;
            for ( NC_STACK_ypabact *r : yw->_unitsList )
                if ( r->_bact_type == BACT_TYPES_ROBO && r->_owner == o )
                    (r->_status == BACT_STATUS_DEAD || (r->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2)) ? gone : alive)++;
            if ( n || alive || gone )
                line += " owner " + std::to_string(o) + ": " + std::to_string(n) + " sectors, " + std::to_string(alive) +
                        " stations" + (gone ? " (" + std::to_string(gone) + " dead)" : "") + ";";
        }
        printf("[TEST-SECTORS] t=%d me %d:%s\n", yw->_timeStamp, me, line.c_str());
        fflush(stdout);
    }

    if ( sledAt >= 0 && sledStage == 0 && sec >= sledAt )
    {
        sledStage = 1;
        const Common::Point rc = yw->_userRobo->_cellId;
        const int cx = std::max(3, std::min((int)yw->_mapSize.x - 4, rc.x));
        const int cy = std::max(3, std::min((int)yw->_mapSize.y - 4, rc.y + 3 < yw->_mapSize.y - 3 ? rc.y + 3 : rc.y - 3));
        const vec3d c((cx + 0.5) * World::CVSectorLength, yw->_userRobo->_position.y, -(cy + 0.5) * World::CVSectorLength);
        sled = dynamic_cast<NC_STACK_ypacar *>(SpawnFor(yw, sledVid, c, false));
        // +x is right; the sector row grows as z falls, so +z is "behind" (row - 1)
        const struct { const char *where; float dx, dz; } at[] = {
            {"right (+1300 x)", 1300, 0}, {"left (-1300 x)", -1300, 0}, {"behind (+1300 z)", 0, 1300},
            {"behind-left (-1000 x, +1000 z)", -1000, 1000}, {"in front (-1300 z)", 0, -1300} };
        for (const auto &a : at)
            targets.push_back({a.where, SpawnFor(yw, targetVid, c + vec3d(a.dx, 0.0, a.dz), true)});
        // and one of the enemy's own units with its normal energy, 300 to the left: the blast kills it
        NC_STACK_ypabact *foe = NULL;
        for ( NC_STACK_ypabact *r : yw->_unitsList )
            if ( r->_bact_type == BACT_TYPES_ROBO && r->_owner != me && r->_owner != 0 && r->_status != BACT_STATUS_DEAD )
                foe = r;
        if ( foe )
            killable = SpawnFor(yw, targetVid, c + vec3d(-300.0, 0.0, 0.0), false, foe);
        printf("[TEST-SLED] t=%d sled %s (vehicle %d, blast %d) placed at sector %d,%d\n", yw->_timeStamp,
               sled ? "ok" : "NOT MADE", sledVid, sled ? sled->getCAR_blast() : 0, cx, cy);
        fflush(stdout);
    }
    else if ( sledStage == 1 && sec >= sledAt + 1 )
    {
        sledStage = 2;
        if ( !sled )
            return;
        std::vector<int> before;
        for (const Target &t : targets)
            before.push_back(t.u ? t.u->_energy : 0);
        sled->DoKamikaze();
        if ( killable )
            printf("[TEST-SLED] t=%d killable enemy unit 0x%08x (owner %d): status %d, energy %d, killer %s (sled 0x%08x), "
                   "killer owner %d\n", yw->_timeStamp, killable->_gid, killable->_owner, killable->_status, killable->_energy,
                   killable->_killer == sled ? "the sled" : (killable->_killer ? "another unit" : "none"), sled->_gid,
                   killable->_killer_owner);
        for (size_t i = 0; i < targets.size(); i++)
        {
            const Target &t = targets[i];
            if ( !t.u )
                continue;
            const Common::Point d = t.u->_cellId - sled->_cellId;
            printf("[TEST-SLED] t=%d %-31s sector offset %+d,%+d distance %6.0f energy %d -> %d (%s)\n", yw->_timeStamp,
                   t.where, d.x, d.y, (t.u->_position - sled->_position).length(), before[i], t.u->_energy,
                   t.u->_energy < before[i] ? "HIT" : "not hit");
        }
        fflush(stdout);
    }
}

#endif
