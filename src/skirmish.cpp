// SKIRMISH: a multiplayer map as a solo game with an optional computer ally (skirmish.h). Test builds add the switch,
// the test aids and the counters.
#include "skirmish.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <new>
#include <string>
#include <vector>

#include "relations.h"
#include "skirmish_config.h"
#include "yw.h"
#include "yparobo.h"
#include "world/history.h"
#include "locale/locale.h"
#include "system/gfx.h"

namespace Skirmish
{
namespace
{
using SkirmishConfig::Config;

struct SetupState
{
    bool valid = false;     // a checked Config was set
    Config cfg;
};

SetupState g_setup;
bool g_armed = false;       // the next load of cfg.map is the skirmish start
bool g_active = false;      // the mission in progress is that start
bool g_startFailed = false; // the last armed start could not create every station
bool g_starting = false;    // an armed start is being loaded (until its first frame)
Result g_result;            // the last skirmish's outcome, until the page takes it
bool g_resultReady = false;
std::map<int, std::vector<SkirmishSetup::Station>> g_mapStations;

// What a skirmish must leave as it found it (skirmish.h "Nothing of a skirmish stays").
// - The vehicle, weapon and building definitions: a multiplayer map's level file includes its own definition scripts
//   (other buildings, power, costs, station guns, weapon lifetimes ...), which change the shared tables. An aborted
//   mission only takes back what the profile saves (the pre-mission copy) and what the level's restart file holds (never
//   written in a skirmish), so the rest stayed for the next campaign mission. When the skirmish's level is taken down,
//   every slot is emptied through its own destructor (it owns its sounds and models) and the game-start definition
//   script is read again; the pre-mission copy then puts the profile's campaign values on top: the tables a fresh start
//   of this profile has.
// - The map and squad windows' places (saved with the profile) and the multiplayer callsign (the pre-mission copy's
//   parser replaces a set callsign with "Unnamed").
struct Kept
{
    bool definitions = false;   // reset the definitions whenever the level is taken down, until AfterMission
    bool failed = false;        // the reset could not read the start script: the tables are not usable
    bool after = false;         // put the windows and the callsign back after the pre-mission copy
    TMFWinStatus roboMap, roboFinder, vhclMap, vhclFinder;
    std::string callsign;
};
Kept g_kept;

// one mission's state
struct Run
{
    int level = -1;
    bool started = false;
    uint32_t wonAt = 0, lostAt = 0;   // game time the end was seen (0 = not yet)
    bool ended = false;               // the end rule ended the mission
#ifdef UA_TEST_HOOKS
    uint32_t nextStatus = 0;
    bool killedEnemies = false, killedMe = false, berserkOn = false, movedOntoAlly = false, orderedAlly = false,
         killedAlly = false;
    bool lastLine = false;            // the "mission ended" status line was printed
    bool endShot = false;             // the picture of the end was taken
    // [attacker owner][target owner]
    long long targets[8][8] = {};
    long long hits[8][8] = {};
    long long damage[8][8] = {};
    long long kills[8][8] = {};
    long long flips[8][8] = {};
    long long forbidden[F_COUNT] = {};
    int forbiddenLines = 0;
    long long dropped = 0;
    int droppedLines = 0;
#endif
};

Run g_run;

bool Listed(const std::vector<int> &v, int o)
{
    for ( int x : v )
        if ( x == o )
            return true;
    return false;
}

const Config &Cfg()
{
    return g_setup.cfg;
}

std::vector<int> Side()
{
    std::vector<int> s{Cfg().me};
    s.insert(s.end(), Cfg().allies.begin(), Cfg().allies.end());
    return s;
}

std::vector<int> Seats()
{
    std::vector<int> s = Side();
    s.insert(s.end(), Cfg().enemies.begin(), Cfg().enemies.end());
    return s;
}

// the faction's own host station, as a network game picks it (yw_net.cpp yw_NetSetHostStations)
int StationVehicle(int owner, int fallback)
{
    switch ( owner )
    {
    case 1: return 56;
    case 6: return 57;
    case 3: return 58;
    case 4: return 60;
    default: return fallback;
    }
}

// default commander for the computer stations (multiplayer maps carry no budgets): a mid-campaign enemy, the
// station attack a few minutes in, no change of place (the station stays at its start, as the player's does)
void DefaultBudget(MapRobo &r)
{
    r.ConBudget = 95; r.ConDelay = 0;
    r.DefBudget = 99; r.DefDelay = 0;
    r.RecBudget = 90; r.RecDelay = 30000;
    r.RobBudget = 90; r.RobDelay = 240000;
    r.PowBudget = 90; r.PowDelay = 0;
    r.RadBudget = 50; r.RadDelay = 60000;
    r.SafBudget = 50; r.SafDelay = 60000;
    r.CplBudget = 0;  r.CplDelay = 0;
}

int OwnerOf(const NC_STACK_ypabact *b)
{
    return b ? (b->_owner & 7) : 0;
}

uint32_t Ms(int secs)
{
    return (uint32_t)secs * 1000u;    // secs <= 86400 (checked): fits
}

NC_STACK_ypabact *LiveRobo(NC_STACK_ypaworld *yw, int owner)
{
    for ( NC_STACK_ypabact *r : yw->_unitsList )
        if ( r->_bact_type == BACT_TYPES_ROBO && r->_owner == owner && r->_status != BACT_STATUS_DEAD )
            return r;
    return NULL;
}

std::string List(const std::vector<int> &v)
{
    std::string s;
    for ( int o : v )
        s += (s.empty() ? "" : ",") + std::to_string(o);
    return s.empty() ? "-" : s;
}

// this mission's units destroyed and sectors taken per owner, from its own history (as the debriefing reads it), into
// a table of our own: the profile's score is not touched
void Score(NC_STACK_ypaworld *yw, Result *r)
{
    std::array<World::TPlayerStatus, World::CVFractionsCount> st;
    auto reader = yw->_history.GetReader();
    World::History::Instance decoders;
    bool run = true;
    while ( run && !reader.Eof() )
    {
        World::History::Record *d = decoders[reader.ReadU8()];
        if ( !d )
            break;
        World::History::FillDecoderBStrm(d, &reader);
        switch ( d->type )
        {
        case World::History::TYPE_FRAME:
            break;
        case World::History::TYPE_CONQ:
        case World::History::TYPE_VHCLKILL:
        case World::History::TYPE_VHCLCREATE:
        case World::History::TYPE_POWERST:
        case World::History::TYPE_UPGRADE:
            d->AddScore(&st);
            break;
        default:
            run = false;
            break;
        }
    }
    for ( int o = 0; o < 8 && o < (int)st.size(); o++ )
    {
        r->destroyed[o] = st[o].DestroyedUnits;
        r->sectors[o] = st[o].SectorsTaked;
    }
}

#ifdef UA_TEST_HOOKS
// test builds: a checksum over every definition's values (names, numbers, effects, sound names and settings, station
// layout, building guns; not the loaded sound and model objects themselves), per table and in all
struct Hash
{
    uint64_t h = 1469598103934665603ULL;
    void B(const void *p, size_t n) { const uint8_t *c = (const uint8_t *)p; for ( size_t i = 0; i < n; i++ ) h = (h ^ c[i]) * 1099511628211ULL; }
    template <class T> void V(const T &v) { B(&v, sizeof(v)); }
    void S(const std::string &s) { V(s.size()); B(s.data(), s.size()); }
    void P(const vec3d &v) { V(v.x); V(v.y); V(v.z); }
};

void HashFx(Hash &x, const std::vector<World::DestFX> &fx)
{
    x.V(fx.size());
    for ( const World::DestFX &f : fx )
    {
        x.V(f.Type); x.V(f.ModelID); x.P(f.Pos); x.V(f.Accel);
    }
}

void HashSnd(Hash &x, const World::TVhclSound &s)
{
    x.S(s.MainSample.Name);
    x.V(s.ExtSamples.size());
    for ( const auto &e : s.ExtSamples )
        x.S(e.Name);
    x.V(s.volume); x.V(s.pitch);
    x.V(s.sndPrm.time); x.V(s.sndPrm.slot); x.V(s.sndPrm.mag0); x.V(s.sndPrm.mag1);
    x.V(s.sndPrm_shk.time); x.V(s.sndPrm_shk.slot); x.V(s.sndPrm_shk.mag0); x.V(s.sndPrm_shk.mag1);
    x.V(s.sndPrm_shk.mute); x.P(s.sndPrm_shk.pos);
}

std::vector<uint64_t> g_slotHash[3], g_slotBefore[3];   // per slot of each table (the last summary; the "before" one)
std::vector<std::string> g_slotText[3], g_slotTextBefore[3]; // a few values per slot, to say what differs

std::string DefinitionsSummary(NC_STACK_ypaworld *yw)
{
    Hash hv, hw, hb;
    for ( auto &v : g_slotHash )
        v.clear();
    for ( auto &v : g_slotText )
        v.clear();
    for ( const World::TVhclProto &v : yw->_vhclProtos )
    {
        Hash one;
        Hash &x = one;
        x.V(v.Index); x.V(v.model_id); x.V(v.disable_enable_bitmask); x.V(v.weapon); x.V(v.field_4); x.V(v.mgun);
        x.V(v.type_icon); x.S(v.name);
        x.V(v.vp_normal); x.V(v.vp_fire); x.V(v.vp_dead); x.V(v.vp_wait); x.V(v.vp_megadeth); x.V(v.vp_genesis);
        HashFx(x, v.dest_fx); HashFx(x, v.ExtDestroyFX);
        for ( const World::TVhclSound &s : v.sndFX )
            HashSnd(x, s);
        x.V(v.vo_type); x.V(v.max_pitch); x.V(v.field_1D6D); x.V(v.field_1D6F); x.V(v.shield); x.V(v.energy);
        x.V(v.field_1D79); x.V(v.adist_sector); x.V(v.adist_bact); x.V(v.sdist_sector); x.V(v.sdist_bact); x.V(v.radar);
        x.V(v.mass); x.V(v.force); x.V(v.airconst); x.V(v.maxrot); x.V(v.height); x.V(v.radius); x.V(v.overeof);
        x.V(v.vwr_radius); x.V(v.vwr_overeof); x.V(v.gun_angle); x.V(v.fire_x); x.V(v.fire_y); x.V(v.fire_z);
        x.V(v.num_weapons); x.V(v.gun_power); x.V(v.gun_radius); x.V(v.kill_after_shot);
        x.V(v.scale_fx_p0); x.V(v.scale_fx_p1); x.V(v.scale_fx_p2); x.V(v.scale_fx_p3); x.V(v.scale_fx_pXX);
        x.V(v.job_fighttank); x.V(v.job_fighthelicopter); x.V(v.job_fightflyer); x.V(v.job_fightrobo);
        x.V(v.job_conquer); x.V(v.job_reconnoitre);
        x.V(v.wireframe != NULL); x.V(v.hud_wireframe != NULL); x.V(v.mg_wireframe != NULL);
        x.V(v.wpn_wireframe_1 != NULL); x.V(v.wpn_wireframe_2 != NULL);
        x.V(v.hidden); x.V(v.unhideRadar);
        x.V(v.RoboProto != NULL);
        if ( const World::TRoboProto *r = v.RoboProto )
        {
            x.P(r->viewer); x.V(r->field_30); x.V(r->field_34);
            x.V(r->robo_viewer_max_up); x.V(r->robo_viewer_max_down); x.V(r->robo_viewer_max_side);
            x.V(r->guns.size());
            for ( const World::TRoboGun &g : r->guns )
            {
                x.P(g.pos); x.P(g.dir); x.S(g.robo_gun_name); x.V(g.robo_gun_type);
            }
            x.P(r->dock); x.V(r->coll.field_0); x.V(r->coll.roboColls.size());
            for ( const World::TRoboColl &c : r->coll.roboColls )
            {
                x.V(c.robo_coll_radius); x.P(c.coll_pos); x.P(c.field_10);
            }
        }
        g_slotHash[0].push_back(one.h);
        char t0[256];
        snprintf(t0, sizeof(t0), "model %d mask %02x shield %d energy %d mass %.1f force %.1f weapon %d snd '%s' wire %d robo %d",
                 v.model_id, v.disable_enable_bitmask, v.shield, v.energy, v.mass, v.force, v.weapon,
                 v.sndFX[0].MainSample.Name.c_str(), v.wireframe != NULL, v.RoboProto != NULL);
        g_slotText[0].push_back(v.name + ": " + t0);
        hv.V(one.h);
    }
    for ( const World::TWeapProto &w : yw->_weaponProtos )
    {
        Hash one;
        Hash &x = one;
        x.V(w.unitID); x.V(w.enable_mask); x.V(w._weaponFlags); x.V(w.type_icon); x.S(w.name);
        x.V(w.vp_normal); x.V(w.vp_fire); x.V(w.vp_dead); x.V(w.vp_wait); x.V(w.vp_megadeth); x.V(w.vp_genesis);
        HashFx(x, w.dfx); HashFx(x, w.ExtDestroyFX);
        for ( const World::TVhclSound &s : w.sndFXes )
            HashSnd(x, s);
        x.V(w.energy); x.V(w.life_time); x.V(w.life_time_nt); x.V(w.drive_time); x.V(w.delay_time);
        x.V(w.adistSector); x.V(w.adistBact); x.V(w.shot_time); x.V(w.shot_time_user); x.V(w.salve_shots);
        x.V(w.salve_delay); x.V(w.energy_heli); x.V(w.energy_tank); x.V(w.energy_flyer); x.V(w.energy_robo);
        x.V(w.radius_heli); x.V(w.radius_tank); x.V(w.radius_flyer); x.V(w.radius_robo); x.V(w.mass); x.V(w.force);
        x.V(w.airconst); x.V(w.maxrot); x.V(w.heightStd); x.V(w.radius); x.V(w.overeof); x.V(w.vwr_radius);
        x.V(w.vwr_overeof); x.V(w.start_speed); x.V(w.wireframe != NULL);
        g_slotHash[1].push_back(one.h);
        char t1[200];
        snprintf(t1, sizeof(t1), "unit %d mask %02x energy %d life %d shot %d/%d wire %d", w.unitID, w.enable_mask, w.energy,
                 w.life_time, w.shot_time, w.shot_time_user, w.wireframe != NULL);
        g_slotText[1].push_back(w.name + ": " + t1);
        hw.V(one.h);
    }
    for ( const World::TBuildingProto &b : yw->_buildProtos )
    {
        Hash one;
        Hash &x = one;
        x.V(b.Index); x.V(b.SecType); x.V(b.EnableMask); x.V(b.ModelID); x.V(b.Power); x.V(b.TypeIcon); x.S(b.Name);
        x.V(b.Energy); HashSnd(x, b.SndFX);
        x.V(b.Guns.size());
        for ( const World::TBuildingProto::TGun &g : b.Guns )
        {
            x.V(g.VhclID); x.P(g.Pos); x.P(g.Dir);
        }
        g_slotHash[2].push_back(one.h);
        char t2[160];
        snprintf(t2, sizeof(t2), "icon %d mask %02x power %d energy %d sec %d guns %d", b.TypeIcon, b.EnableMask, b.Power, b.Energy,
                 b.SecType, (int)b.Guns.size());
        g_slotText[2].push_back(b.Name + ": " + t2);
        hb.V(one.h);
    }
    Hash all;
    all.V(hv.h); all.V(hw.h); all.V(hb.h);
    char out[160];
    snprintf(out, sizeof(out), "all %016llx (vehicles %016llx, weapons %016llx, buildings %016llx)", (unsigned long long)all.h,
             (unsigned long long)hv.h, (unsigned long long)hw.h, (unsigned long long)hb.h);
    return out;
}
// the slots whose values differ from the "before" summary (first 12 per table)
std::string DefinitionsDiff()
{
    static const char *kTable[3] = {"vehicle", "weapon", "building"};
    std::string out;
    int total = 0;
    for ( int t = 0; t < 3; t++ )
    {
        int n = 0;
        for ( size_t i = 0; i < g_slotHash[t].size() && i < g_slotBefore[t].size(); i++ )
            if ( g_slotHash[t][i] != g_slotBefore[t][i] )
            {
                if ( n++ < 12 )
                    out += std::string(" ") + kTable[t] + " " + std::to_string(i);
                if ( n == 1 && i < g_slotText[t].size() && i < g_slotTextBefore[t].size() )
                    out += std::string(" [before: ") + g_slotTextBefore[t][i] + " | after: " + g_slotText[t][i] + "]";
                total++;
            }
    }
    return total ? std::to_string(total) + " slots differ:" + out : "no slot differs";
}
#endif

#ifdef UA_TEST_HOOKS
const char *kForbiddenName[F_COUNT] = {"mg_hit", "fight_decision", "unit_target", "gun_fire", "missile_steer",
                                       "order_target", "station_reward", "enemy_report"};

void Line(NC_STACK_ypaworld *yw, const char *what)
{
    const Config &c = Cfg();
    std::vector<int> owners = Side();
    owners.insert(owners.end(), c.enemies.begin(), c.enemies.end());

    std::string per;
    for ( int o : owners )
    {
        int squads = 0, units = 0, robo = 0, alive = 0;
        for ( NC_STACK_ypabact *r : yw->_unitsList )
        {
            if ( r->_bact_type != BACT_TYPES_ROBO || r->_owner != o )
                continue;
            if ( r->_status != BACT_STATUS_DEAD )
                alive = 1, robo += r->_energy;
            for ( NC_STACK_ypabact *cm : r->_kidList )
            {
                if ( cm->_status == BACT_STATUS_DEAD || cm->_bact_type == BACT_TYPES_GUN )
                    continue;
                squads++;
                units++;
                for ( NC_STACK_ypabact *k : cm->_kidList )
                    if ( k->_status != BACT_STATUS_DEAD )
                        units++;
            }
        }
        char b[200];
        snprintf(b, sizeof(b), " o%d:%s,st=%d,energy=%d,sectors=%u,squads=%d,units=%d", o,
                 o == c.me ? "me" : (Listed(c.allies, o) ? "ally" : "enemy"), alive, robo,
                 yw->_countSectorsPerOwner[o], squads, units);
        per += b;
    }

    // between the player's side (me + allies): targets, hits, kills, sector changes
    long long sideTgt = 0, sideHits = 0, sideKills = 0, sideFlips = 0, sideDmg = 0;
    // the ally's work against the enemies
    long long allyTgtEnemy = 0, allyHitsEnemy = 0, allyKillsEnemy = 0, meTgtEnemy = 0, meKillsEnemy = 0;
    const std::vector<int> side = Side();
    for ( int a : side )
        for ( int b : side )
        {
            if ( a == b )
                continue;
            sideTgt += g_run.targets[a][b];
            sideHits += g_run.hits[a][b];
            sideDmg += g_run.damage[a][b];
            sideKills += g_run.kills[a][b];
            sideFlips += g_run.flips[a][b];
        }
    for ( int e : c.enemies )
    {
        for ( int a : c.allies )
        {
            allyTgtEnemy += g_run.targets[a][e];
            allyHitsEnemy += g_run.hits[a][e];
            allyKillsEnemy += g_run.kills[a][e];
        }
        meTgtEnemy += g_run.targets[c.me][e];
        meKillsEnemy += g_run.kills[c.me][e];
    }
    std::string fb;
    for ( int i = 0; i < F_COUNT; i++ )
        fb += std::string(" ") + kForbiddenName[i] + "=" + std::to_string(g_run.forbidden[i]);
    printf("[SKIRMISH] %s t=%u%s | side: targets=%lld hits=%lld damage=%lld kills=%lld sector_changes=%lld | ally->enemy: "
           "targets=%lld hits=%lld kills=%lld | me->enemy: targets=%lld kills=%lld | forbidden:%s | ally targets dropped=%lld\n",
           what, yw->_timeStamp, per.c_str(), sideTgt, sideHits, sideDmg, sideKills, sideFlips, allyTgtEnemy, allyHitsEnemy,
           allyKillsEnemy, meTgtEnemy, meKillsEnemy, fb.c_str(), g_run.dropped);
    fflush(stdout);
}

void Kill(NC_STACK_ypabact *victim, NC_STACK_ypabact *by)
{
    bact_arg84 a;
    a.energy = -(victim->_energy_max + 1000000);
    a.unit = by;
    victim->ModifyEnergy(&a);
}

// the player's squads (commanders), live
std::vector<NC_STACK_ypabact *> PlayerSquads(NC_STACK_ypaworld *yw)
{
    std::vector<NC_STACK_ypabact *> out;
    for ( NC_STACK_ypabact *cm : yw->_userRobo->_kidList )
        if ( cm->_status != BACT_STATUS_DEAD && cm->_bact_type != BACT_TYPES_GUN )
            out.push_back(cm);
    return out;
}

void Aids(NC_STACK_ypaworld *yw, uint32_t t)
{
    const Config &c = Cfg();

    if ( c.killEnemiesAt >= 0 && !g_run.killedEnemies && t >= Ms(c.killEnemiesAt) )
    {
        g_run.killedEnemies = true;
        NC_STACK_ypabact *by = NULL;
        for ( int o : c.allies )
            if ( (by = LiveRobo(yw, o)) )
                break;
        if ( !by )
            by = yw->_userRobo;
        for ( int o : c.enemies )
            if ( NC_STACK_ypabact *r = LiveRobo(yw, o) )
            {
                printf("[SKIRMISH] test aid: enemy station of owner %d destroyed by owner %d\n", o, OwnerOf(by));
                Kill(r, by);
            }
        fflush(stdout);
    }
    if ( c.killMeAt >= 0 && !g_run.killedMe && t >= Ms(c.killMeAt) && yw->_userRobo->_status != BACT_STATUS_DEAD )
    {
        g_run.killedMe = true;
        NC_STACK_ypabact *by = NULL;
        for ( int o : c.enemies )
            if ( (by = LiveRobo(yw, o)) )
                break;
        printf("[SKIRMISH] test aid: the player's station destroyed by owner %d\n", OwnerOf(by));
        fflush(stdout);
        Kill(yw->_userRobo, by);
    }
    if ( c.killAllyAt >= 0 && !g_run.killedAlly && t >= Ms(c.killAllyAt) && yw->_userRobo->_status != BACT_STATUS_DEAD )
    {
        g_run.killedAlly = true;
        NC_STACK_ypabact *ally = LiveRobo(yw, c.allies[0]);
        if ( ally )
        {
            const uint32_t allySec = yw->_countSectorsPerOwner[c.allies[0]], meSec = yw->_countSectorsPerOwner[c.me];
            const int beam = yw->_beamEnergyCapacity;
            printf("[SKIRMISH] test aid: the ally station (owner %d) destroyed by the player's station (owner %d): before "
                   "ally sectors=%u, player sectors=%u, beam capacity=%d\n", c.allies[0], c.me, allySec, meSec, beam);
            Kill(ally, yw->_userRobo);
            const uint32_t allySec2 = yw->_countSectorsPerOwner[c.allies[0]], meSec2 = yw->_countSectorsPerOwner[c.me];
            printf("[SKIRMISH] allied station death: after ally sectors=%u, player sectors=%u, beam capacity=%d (%s)\n",
                   allySec2, meSec2, yw->_beamEnergyCapacity,
                   (meSec2 == meSec && yw->_beamEnergyCapacity == beam) ? "no transfer, no bonus" : "CHANGED");
            if ( meSec2 != meSec || yw->_beamEnergyCapacity != beam )
                NoteForbidden(F_STATION_REWARD, yw->_userRobo, c.allies[0]);
            fflush(stdout);
        }
    }

    // forced aggression: every squad of the player's side fights at full aggression from then on (re-applied every
    // update: the commanders set their own)
    if ( c.berserkAt >= 0 && t >= Ms(c.berserkAt) )
    {
        if ( !g_run.berserkOn )
        {
            g_run.berserkOn = true;
            printf("[SKIRMISH] test aid: berserk on for owner %d and its allies\n", c.me);
            fflush(stdout);
        }
        for ( int o : Side() )
            for ( NC_STACK_ypabact *r : yw->_unitsList )
                if ( r->_bact_type == BACT_TYPES_ROBO && r->_owner == o && r->_status != BACT_STATUS_DEAD )
                    for ( NC_STACK_ypabact *cm : r->_kidList )
                    {
                        if ( cm->_bact_type == BACT_TYPES_GUN || cm->_status == BACT_STATUS_DEAD )
                            continue;
                        if ( cm->getBACT_aggression() < 100 )
                            cm->setBACT_aggression(100);
                        for ( NC_STACK_ypabact *k : cm->_kidList )
                            if ( k->getBACT_aggression() < 100 )
                                k->setBACT_aggression(100);
                    }
    }

    // a move order onto the ally station's sector: with full aggression the units arrive at an allied sector
    if ( c.allyMoveAt >= 0 && !g_run.movedOntoAlly && t >= Ms(c.allyMoveAt) )
    {
        g_run.movedOntoAlly = true;
        NC_STACK_ypabact *ally = LiveRobo(yw, c.allies[0]);
        int n = 0;
        if ( ally )
            for ( NC_STACK_ypabact *cm : PlayerSquads(yw) )
            {
                setTarget_msg m;
                m.tgt_type = BACT_TGT_TYPE_CELL;
                m.tgt_pos = ally->_position;
                m.priority = 0;
                cm->SetTarget(&m);
                n++;
            }
        printf("[SKIRMISH] test aid: %d player squads ordered onto the ally station's sector\n", n);
        fflush(stdout);
    }

    // an attack order on the ally station through the player's order path (as a click or the VR board sends it)
    if ( c.allyOrderAt >= 0 && !g_run.orderedAlly && t >= Ms(c.allyOrderAt) )
    {
        NC_STACK_ypabact *ally = LiveRobo(yw, c.allies[0]);
        std::vector<NC_STACK_ypabact *> sq = PlayerSquads(yw);
        if ( ally && !sq.empty() )
        {
            g_run.orderedAlly = true;
            update_msg m = yw->_updateMessage;
            m.user_action = World::DOACTION_2;
            m.selectBact = sq[0];
            m.target_Sect = NULL;
            m.target_Bact = ally;
            printf("[SKIRMISH] test aid: player squad %u ordered against the ally station (owner %d)\n", sq[0]->_gid,
                   c.allies[0]);
            fflush(stdout);
            static_cast<NC_STACK_yparobo *>(yw->_userRobo)->HandleUserCommands(&m);
            printf("[SKIRMISH] after the order: squad target type %d (%s)\n", (int)sq[0]->_primTtype,
                   sq[0]->_primTtype == BACT_TGT_TYPE_UNIT ? "UNIT" : "not a unit");
            fflush(stdout);
        }
    }
}
#endif
}

std::string FactionName(int owner)
{
    switch ( owner )
    {
    case 1: return Locale::Text::Advanced(Locale::ADV_RESIST);
    case 2: return Locale::Text::Advanced(Locale::ADV_SULG);
    case 3: return Locale::Text::Advanced(Locale::ADV_MYKO);
    case 4: return Locale::Text::Advanced(Locale::ADV_TAER);
    case 5: return Locale::Text::Advanced(Locale::ADV_BLKSCT);
    case 6: return Locale::Text::Advanced(Locale::ADV_GHOR);
    default: return "?";
    }
}

std::string FillName(const std::string &format, const std::string &name)
{
    std::string s = format;
    const size_t p = s.find("%s");
    if ( p != std::string::npos )
        s.replace(p, 2, name);
    return s;
}

namespace
{
std::string Names(const std::vector<int> &owners)
{
    std::string s;
    for ( int o : owners )
        s += (s.empty() ? "" : ", ") + FactionName(o);
    return s;
}
}

std::string MapTitle(const std::string &base)
{
    if ( !g_active || Cfg().allies.empty() )
        return base;
    return base + "  " + FillName(Locale::Text::Advanced(Locale::ADV_SKIRMISH_MAP_ALLY), Names(Cfg().allies));
}

void Set(const Config &c)
{
    g_setup.cfg = c;
    g_setup.valid = true;
}

bool HasSetup()
{
    return g_setup.valid;
}

const Config &Setup()
{
    return g_setup.cfg;
}

void Arm()
{
    g_armed = g_setup.valid;
    g_starting = g_armed;
}

bool Active()
{
    return g_active;
}

void OnLevelLoad(NC_STACK_ypaworld *yw, int levelId)
{
    // a skirmish is only the armed start; whatever loads next (restart, a save, a replay, another mission) is not
    g_active = g_armed && g_setup.valid && levelId == g_setup.cfg.map;
    g_armed = false;
    g_run = Run();
    g_run.level = levelId;
#ifdef UA_TEST_HOOKS
    if ( !g_active )
        printf("[SKIRMISH] definitions at the load of level %d: %s\n", levelId, DefinitionsSummary(yw).c_str());
#endif
    if ( !g_active )
    {
        g_kept = Kept(); // an ordinary mission: nothing of an earlier skirmish is pending any more
        return;
    }
    g_kept = Kept();
    g_kept.definitions = true;
    g_kept.after = true;
    g_kept.roboMap = yw->_roboMapStatus;
    g_kept.roboFinder = yw->_roboFinderStatus;
    g_kept.vhclMap = yw->_vhclMapStatus;
    g_kept.vhclFinder = yw->_vhclFinderStatus;
    if ( yw->_GameShell )
        g_kept.callsign = yw->_GameShell->netPlayerName;
#ifdef UA_TEST_HOOKS
    printf("[SKIRMISH] definitions before the skirmish: %s\n", DefinitionsSummary(yw).c_str());
    for ( int t = 0; t < 3; t++ )
    {
        g_slotBefore[t] = g_slotHash[t];
        g_slotTextBefore[t] = g_slotText[t];
    }
    fflush(stdout);
#endif
    const Config &c = Cfg();
    for ( int a : c.allies )
    {
        Relations::SetAllied(c.me, a);
        for ( int b : c.allies )
            if ( a != b )
                Relations::SetAllied(a, b);
    }
}

std::vector<MapRobo> Robos(const std::vector<MapRobo> &fromMap)
{
    const Config &c = Cfg();
    std::vector<MapRobo> out;
    for ( int o : Seats() )
    {
        for ( const MapRobo &r : fromMap )
            if ( r.Owner == o )
            {
                MapRobo s = r;
                s.VhclID = StationVehicle(o, s.VhclID);
#ifdef UA_TEST_HOOKS
                if ( o == c.failStation )
                    s.VhclID = 9999; // test aid: no such vehicle, the station cannot be created
#endif
                DefaultBudget(s);
                out.push_back(s);
                break;
            }
    }
    printf("[SKIRMISH] map %d: %d of %d stations (player owner %d first)\n", c.map, (int)out.size(), (int)fromMap.size(), c.me);
    fflush(stdout);
    return out;
}

bool RefuseLook(const char *what)
{
    if ( !g_active )
        return false;
    printf("[SKIRMISH] look switch (%s) is off in a skirmish (nothing written)\n", what);
    fflush(stdout);
    return true;
}

void StartFailed(const char *why)
{
    printf("[SKIRMISH] start refused: %s; back to the title menu\n", why);
    fflush(stdout);
    g_startFailed = true;
    g_active = false;
    g_result = Result();
    g_resultReady = false;
    Relations::Reset();
}

int TakeStartFailure()
{
    const int f = g_startFailed ? FAIL_STATIONS : (g_starting ? FAIL_LOAD : FAIL_NONE);
    if ( f == FAIL_LOAD )
    {
        printf("[SKIRMISH] start refused: the map could not be loaded; back to the title menu\n");
        fflush(stdout);
        g_active = false;
        Relations::Reset();
    }
    g_startFailed = false;
    g_starting = false;
    g_armed = false;
    return f;
}

bool RefuseSave(const char *what)
{
    if ( !g_active )
        return false;
    printf("[SKIRMISH] %s is off in a skirmish (nothing written)\n", what);
    fflush(stdout);
    return true;
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !g_active || g_run.ended || !yw->_userRobo || yw->_levelInfo.State != TLevelInfo::STATE_PLAYING )
        return;
    const Config &c = Cfg();
    const uint32_t t = yw->_timeStamp;

    if ( !g_run.started )
    {
        g_run.started = true;
        g_starting = false;
        // the roster as created: the player's station must be the requested owner's, every seat present
        bool rosterOk = yw->_userRobo->_owner == c.me;
        for ( int o : Seats() )
            rosterOk = rosterOk && LiveRobo(yw, o) != NULL;
        printf("[SKIRMISH] start map=%d me=%d ally=%s enemy=%s roster=%s relations: friendly(me,ally)=%d sight(me)=0x%02x\n",
               c.map, c.me, List(c.allies).c_str(), List(c.enemies).c_str(), rosterOk ? "ok" : "INCOMPLETE",
               c.allies.empty() ? 0 : (int)Relations::Friendly(c.me, c.allies[0]), (unsigned)Relations::SightMask(c.me));
        fflush(stdout);
        if ( !rosterOk )
        {
            // cannot happen after the check at the start; never play a half-built skirmish
            printf("[SKIRMISH] the stations do not match the request: mission ended\n");
            fflush(stdout);
            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
            g_run.ended = true;
            return;
        }
        // who is who, in the message log: the enemies, then the ally (the last line is the one on screen)
        yw_arg159 legend;
        legend.unit = NULL;
        legend.Priority = 10;
        legend.MsgID = 0;
        legend.txt = FillName(Locale::Text::Advanced(Locale::ADV_SKIRMISH_LEGEND_ENEMY), Names(c.enemies));
        if ( !c.allies.empty() )
            legend.txt += "\n" + FillName(Locale::Text::Advanced(Locale::ADV_SKIRMISH_LEGEND), Names(c.allies));
        yw->ypaworld_func159(&legend);
    }

    // the team rule: lost when the player's station is gone; won when every enemy station is gone
    if ( !g_run.lostAt && !g_run.wonAt && yw->_userRobo->_status == BACT_STATUS_DEAD )
    {
        g_run.lostAt = t ? t : 1;
        printf("[SKIRMISH] the player's station is destroyed at t=%u\n", t);
        fflush(stdout);
    }
    if ( !g_run.lostAt && !g_run.wonAt )
    {
        bool enemyLeft = false;
        for ( int o : c.enemies )
            enemyLeft = enemyLeft || LiveRobo(yw, o) != NULL;
        if ( !enemyLeft )
        {
            g_run.wonAt = t ? t : 1;
            printf("[SKIRMISH] every enemy station is destroyed at t=%u\n", t);
            fflush(stdout);
            yw_arg159 msg;   // the network game's "VICTORY" voice, and the line in the log
            msg.unit = NULL;
            msg.Priority = 10;
            msg.MsgID = 91;
            msg.txt = Locale::Text::Advanced(Locale::ADV_SKIRMISH_WON);
            yw->ypaworld_func159(&msg);
        }
    }

    // a few seconds to see it, then the mission ends as "left": no campaign progress, no debriefing; the title shows
    // the result on the SKIRMISH page
    if ( (g_run.lostAt && t - g_run.lostAt >= 4000) || (g_run.wonAt && t - g_run.wonAt >= 6000) )
    {
        if ( g_run.lostAt )
            yw->_playerHSDestroyed = true;
        yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
        g_run.ended = true;
    }
}

void MissionEnded(NC_STACK_ypaworld *yw)
{
    if ( !g_active )
        return;
#ifdef UA_TEST_HOOKS
    if ( g_run.started && !g_run.lastLine )
    {
        g_run.lastLine = true;
        Line(yw, "mission ended");
    }
#endif
    Result r;
    r.cfg = Cfg();
    r.outcome = g_run.wonAt ? OUT_WON : (g_run.lostAt ? OUT_LOST : OUT_LEFT);
    r.gameMs = (uint32_t)yw->_timeStamp;
    for ( int o = 1; o < 8; o++ )
        r.stationAlive[o] = LiveRobo(yw, o) != NULL;
    Score(yw, &r);
    printf("[SKIRMISH] result %s at t=%u (map %d, me %d:", r.outcome == OUT_WON ? "won" : (r.outcome == OUT_LOST ? "lost" : "left"),
           r.gameMs, r.cfg.map, r.cfg.me);
    for ( int o : Seats() )
        printf(" o%d destroyed=%d sectors=%d station=%s", o, r.destroyed[o], r.sectors[o], r.stationAlive[o] ? "up" : "gone");
    printf(")\n");
    fflush(stdout);
    g_result = r;
    g_resultReady = true;
    g_active = false;
}

bool KeepsCallsignFile()
{
    return g_starting || g_active;
}

bool DefinitionsPending()
{
    return g_kept.definitions;
}

// The invariant (coordinator's decision): after a skirmish the definitions equal what a FRESH GAME START with this profile
// has: the game-start definitions plus the profile's saved state (its campaign unlocks and upgrades, put on top by the
// pre-mission copy right after this). They need not equal the live tables of the session before the skirmish (values an
// earlier mission's script left in memory and the profile does not save); a campaign player who quits and starts the game
// again is in exactly this state, so it is a legitimate campaign state.
// Every teardown until AfterMission runs this again (a returned loader failure tears the level down twice: the second run
// starts from the tables the first one made and ends in the same state). If the start script cannot be read, the tables
// are not usable: TakeDefinitionsFailed tells the caller, which ends the game without saving (main.cpp).
void ReloadDefinitions(NC_STACK_ypaworld *yw)
{
    if ( !g_kept.definitions )
        return;
    // no sound of a definition may still play or be referenced (as the network game's teardown does first)
    yw->ProtosFreeSounds();
    // every slot destroyed by its own destructor (its sounds, models and station layout with it) and made new in place
    for ( World::TVhclProto &v : yw->_vhclProtos )
    {
        v.~TVhclProto();
        new (&v) World::TVhclProto();
    }
    for ( World::TWeapProto &w : yw->_weaponProtos )
    {
        w.~TWeapProto();
        new (&w) World::TWeapProto();
    }
    for ( World::TBuildingProto &b : yw->_buildProtos )
    {
        b.~TBuildingProto();
        new (&b) World::TBuildingProto();
    }
    std::string script = yw->_initScriptFilePath;
#ifdef UA_TEST_HOOKS
    if ( getenv("UA_TEST_DEFS_FAIL") ) // test aid: the start script cannot be read when a skirmish is taken down
        script = "data:scripts/no_such_start_script.scr";
#endif
    const bool ok = yw->LoadProtosScript(script);
    printf("[SKIRMISH] definitions read again from %s after the skirmish: %s\n", script.c_str(), ok ? "ok" : "FAILED");
    fflush(stdout);
    if ( !ok )
    {
        g_kept.definitions = false;   // no second try: the game ends
        g_kept.failed = true;
    }
}

bool TakeDefinitionsFailed()
{
    const bool f = g_kept.failed;
    g_kept.failed = false;
    return f;
}

void AfterMission(NC_STACK_ypaworld *yw)
{
    g_kept.definitions = false;
    if ( !g_kept.after )
        return;
    g_kept.after = false;
    yw->_roboMapStatus = g_kept.roboMap;
    yw->_roboFinderStatus = g_kept.roboFinder;
    yw->_vhclMapStatus = g_kept.vhclMap;
    yw->_vhclFinderStatus = g_kept.vhclFinder;
    if ( yw->_GameShell )
        yw->_GameShell->netPlayerName = g_kept.callsign;
    printf("[SKIRMISH] after the skirmish: map and squad windows and the callsign as before it\n");
#ifdef UA_TEST_HOOKS
    printf("[SKIRMISH] definitions after the skirmish: %s\n", DefinitionsSummary(yw).c_str());
    printf("[SKIRMISH] definitions after against before: %s\n", DefinitionsDiff().c_str());
#endif
    fflush(stdout);
}

bool TakeResult(Result *out)
{
    if ( !g_resultReady )
        return false;
    g_resultReady = false;
    if ( out )
        *out = g_result;
    return true;
}

void NoteMapStations(int levelId, const std::vector<MapRobo> &robos)
{
    std::vector<SkirmishSetup::Station> &v = g_mapStations[levelId];
    v.clear();
    for ( const MapRobo &r : robos )
    {
        SkirmishSetup::Station s;
        s.owner = r.Owner;
        s.x = r.Pos.x;
        s.z = r.Pos.z;
        v.push_back(s);
    }
}

const std::vector<SkirmishSetup::Station> &MapStations(int levelId)
{
    static const std::vector<SkirmishSetup::Station> kNone;
    auto it = g_mapStations.find(levelId);
    return it == g_mapStations.end() ? kNone : it->second;
}

#ifdef UA_TEST_HOOKS
std::string DefinitionsDigest(NC_STACK_ypaworld *yw)
{
    return DefinitionsSummary(yw);
}

void NoteForbidden(Forbidden kind, const NC_STACK_ypabact *who, int otherOwner)
{
    if ( !g_active )
        return;
    g_run.forbidden[kind]++;
    if ( g_run.forbiddenLines < 20 )
    {
        g_run.forbiddenLines++;
        printf("[SKIRMISH] forbidden %s: owner %d unit %u (type %d) against owner %d\n", kForbiddenName[kind], OwnerOf(who),
               who ? who->_gid : 0, who ? (int)who->_bact_type : -1, otherOwner);
        fflush(stdout);
    }
}

void NoteDropped(const char *what)
{
    if ( !g_active )
        return;
    g_run.dropped++;
    if ( g_run.droppedLines < 10 )
    {
        g_run.droppedLines++;
        printf("[SKIRMISH] ally target dropped: %s\n", what);
        fflush(stdout);
    }
}

int MapToStart(NC_STACK_ypaworld *yw)
{
    static bool parsed = false;
    static int map = 0;
    if ( !parsed )
    {
        parsed = true;
        const char *e = getenv("UA_SKIRMISH");
        if ( !e )
            return 0;
        std::string why;
        Config c;
        if ( !SkirmishConfig::Parse(e, &c, &why) )
            printf("[SKIRMISH] refused: UA_SKIRMISH='%s': %s; the normal menu stays\n", e, why.c_str());
        else
        {
            const TMapRegionInfo &m = yw->_globalMapRegions.MapRegions[c.map];
            if ( !SkirmishConfig::CheckMap(c, m.Status == TMapRegionInfo::STATUS_NETWORK, m.FractionsBits, &why) )
                printf("[SKIRMISH] refused: UA_SKIRMISH='%s': %s; the normal menu stays\n", e, why.c_str());
            else
            {
                Set(c);
                map = c.map;
            }
        }
        fflush(stdout);
    }
    return map;
}

void AddTestAids(Config *c)
{
    const char *e = getenv("UA_SKIRMISH_AIDS");
    if ( !e || !*e )
        return;
    std::string text = std::to_string(c->map) + ",me=" + std::to_string(c->me);
    if ( !c->allies.empty() )
        text += ",ally=" + List(c->allies);
    text += ",enemy=" + List(c->enemies) + "," + e;
    Config t;
    std::string why;
    if ( !SkirmishConfig::Parse(text.c_str(), &t, &why) )
    {
        printf("[SKIRMISH] test aids refused: UA_SKIRMISH_AIDS='%s': %s\n", e, why.c_str());
        fflush(stdout);
        return;
    }
    c->bot = t.bot;
    c->statusSecs = t.statusSecs;
    c->killEnemiesAt = t.killEnemiesAt;
    c->killMeAt = t.killMeAt;
    c->berserkAt = t.berserkAt;
    c->allyMoveAt = t.allyMoveAt;
    c->allyOrderAt = t.allyOrderAt;
    c->killAllyAt = t.killAllyAt;
    c->failStation = t.failStation;
    printf("[SKIRMISH] test aids for the page's start: %s\n", e);
    fflush(stdout);
}

bool PlayerBot()
{
    return g_active && Cfg().bot;
}

void Update(NC_STACK_ypaworld *yw)
{
    if ( !g_active || g_run.ended || !yw->_userRobo || yw->_levelInfo.State != TLevelInfo::STATE_PLAYING )
        return;
    const uint32_t t = yw->_timeStamp;
    if ( !g_run.started )
        return; // Frame prints the start line first
    if ( !g_run.nextStatus )
    {
        g_run.nextStatus = t + Ms(Cfg().statusSecs);
        Line(yw, "status");
    }
    Aids(yw, t);
    // a picture of the end (the victory line, or the destroyed station) two seconds after it was seen (UA_SHOT_DIR)
    const uint32_t endAt = g_run.wonAt ? g_run.wonAt : g_run.lostAt;
    if ( endAt && !g_run.endShot && t - endAt >= 2000 && getenv("UA_SHOT_DIR") )
    {
        g_run.endShot = true;
        GFX::Engine.SaveScreenshot(std::string("skirmish-end-") + (g_run.wonAt ? "won" : "lost"));
        printf("[SKIRMISH] test aid: a picture of the end at t=%u\n", t);
        fflush(stdout);
    }
    if ( t >= g_run.nextStatus )
    {
        g_run.nextStatus = t + Ms(Cfg().statusSecs);
        Line(yw, "status");
    }
}

void NoteTarget(const NC_STACK_ypabact *attacker, const NC_STACK_ypabact *target)
{
    if ( !g_active || !attacker || !target )
        return;
    const int a = OwnerOf(attacker), b = OwnerOf(target);
    g_run.targets[a][b]++;
    if ( Relations::Allied(a, b) )
        NoteForbidden(F_UNIT_TARGET, attacker, b);
}

void NoteDamage(const NC_STACK_ypabact *shooter, const NC_STACK_ypabact *victim, int energy, bool killed)
{
    if ( !g_active || !victim || energy >= 0 )
        return;
    const int a = OwnerOf(shooter), b = OwnerOf(victim);
    g_run.hits[a][b]++;
    g_run.damage[a][b] -= (long long)energy;
    if ( killed )
        g_run.kills[a][b]++;
}

void NoteSector(int oldOwner, int newOwner)
{
    if ( !g_active )
        return;
    g_run.flips[oldOwner & 7][newOwner & 7]++;
}
#endif
}
