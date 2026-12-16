#include "station_log.h"

#ifdef UA_TEST_HOOKS
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <algorithm>
#include "yw.h"
#include "yparobo.h"
#include "yw_net.h"

namespace StationLog
{
const char *g_path = NULL;
float g_base = 0.0f, g_div = 0.0f;

namespace
{
int s_on = -1;
int s_nextSec = 0;
int s_hits = 0, s_lost = 0;
int s_frames = 0, s_maxDt = 0;
int s_gunFireFrames = 0;
int s_firstEnemy = -1;     // game s an enemy unit first came within 2400 of the station
const NC_STACK_ypabact *s_startOf = NULL;   // the station the start line was printed for

bool On()
{
    if ( s_on == -1 )
        s_on = getenv("UA_STATION_LOG") ? std::max(0, atoi(getenv("UA_STATION_LOG"))) : 0;
    return s_on >= 1;
}

bool Playing(NC_STACK_ypaworld *yw)
{
    return yw->_userRobo && (yw->_levelInfo.State == TLevelInfo::STATE_PLAYING || yw->_levelInfo.State == TLevelInfo::STATE_PAUSED);
}

const char *Role()
{
    return g_netShared.Host() ? "shared-host" : g_netShared.Guest() ? "shared-guest" : "solo";
}
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !On() || !Playing(yw) )
        return;
    s_frames++;
    s_maxDt = std::max(s_maxDt, (int)yw->_updateMessage.frameTime);
    if ( NC_STACK_yparobo *st = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo) )
    {
        for ( World::TRoboGun &g : st->GetGuns() )
            if ( g.gun_obj && g.gun_obj->_status != BACT_STATUS_DEAD && (g.gun_obj->_status_flg & BACT_STFLAG_FIRE) )
                s_gunFireFrames++;
        if ( s_startOf != st )
        {
            // once per mission: what the level started the station with
            s_startOf = st;
            s_firstEnemy = -1;
            int squads = 0, units = 0, guns = 0, sectors = 0, power = 0;
            for ( NC_STACK_ypabact *k : st->_kidList )
            {
                if ( k->_bact_type == BACT_TYPES_GUN )
                    continue;
                squads++;
                units += 1 + (int)k->_kidList.size();
            }
            for ( World::TRoboGun &g : st->GetGuns() )
                guns += g.gun_obj && g.gun_obj->_status != BACT_STATUS_DEAD;
            for ( const cellArea &c : yw->_cells )
                if ( c.owner == st->_owner )
                {
                    sectors++;
                    power += c.PurposeType == cellArea::PT_POWERSTATION;
                }
            printf("[STATION] start %s level=%d owner=%d energy=%d max=%d reload=%d shield=%d batt_vehicle=%d batt_beam=%d "
                   "life=%d squads=%d units=%d guns=%d gun_shield=%d sectors=%d powerstations=%d viewer=%d input=%d player=%d "
                   "mp_bot=%s\n", Role(), yw->_levelInfo.LevelID, st->_owner, st->_energy, st->_energy_max, st->_reload_const,
                   st->_shield, st->getROBO_battVehicle(), st->getROBO_battBeam(), st->_roboEnergyLife, squads, units, guns,
                   (!st->GetGuns().empty() && st->GetGuns()[0].gun_obj) ? st->GetGuns()[0].gun_obj->_shield : -1, sectors,
                   power, (st->_oflags & BACT_OFLAG_VIEWER) ? 1 : 0, st->getBACT_inputting() ? 1 : 0, st->IsPlayerRobo() ? 1 : 0,
                   getenv("UA_MP_BOT") ? getenv("UA_MP_BOT") : "unset");
        }
    }
    const int sec = (int)(yw->_timeStamp / 1000);
    if ( sec < s_nextSec )
        return;
    s_nextSec = sec + 1;
    NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !r )
        return;
    int nearbyCount = 0;
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
    {
        if ( robo->_owner == r->_owner )
            continue;
        auto look = [&](NC_STACK_ypabact *u) {
            if ( u->_status == BACT_STATUS_DEAD || (u->_position - r->_position).XZ().length() >= 2400.0f )
                return;
            nearbyCount++;
            if ( s_on < 2 )
                return;
            auto tgt = [](uint8_t t, const BactTarget &b) -> uint32_t {
                return (t == BACT_TGT_TYPE_UNIT || t == BACT_TGT_TYPE_UNIT_IND) && b.pbact ? b.pbact->_gid : 0; };
            printf("[STATION]   enemy t=%d 0x%08x type=%d vhcl=%d dist=%.0f energy=%d status=%d flg=0x%x prim=%d:0x%08x "
                   "secnd=%d:0x%08x aggr=%d\n", (int)(yw->_timeStamp / 1000), u->_gid, u->_bact_type, u->_vehicleID,
                   (u->_position - r->_position).XZ().length(), u->_energy, u->_status, u->_status_flg, u->_primTtype,
                   tgt(u->_primTtype, u->_primT), u->_secndTtype, tgt(u->_secndTtype, u->_secndT), u->_aggr);
        };
        for ( NC_STACK_ypabact *sq : robo->_kidList )
        {
            look(sq);
            for ( NC_STACK_ypabact *f : sq->_kidList )
                look(f);
        }
    }
    int gunsAlive = 0;
    for ( World::TRoboGun &g : r->GetGuns() )
        gunsAlive += g.gun_obj && g.gun_obj->_status != BACT_STATUS_DEAD;
    if ( nearbyCount && s_firstEnemy < 0 )
        s_firstEnemy = sec;
    printf("[STATION] t=%d %s owner=%d gid=0x%08x energy=%d max=%d reload=%d life=%d move=%d batt=%d shield=%d "
           "viewer=%d input=%d player=%d userunit=%s state=0x%x fill=%d sec_owner=%d sec_power=%d enemies_near=%d "
           "hits=%d lost=%d status=%d frames=%d maxdt=%d rate=%s guns=%d gunfire=%d first_enemy=%d\n",
           sec, Role(), r->_owner, r->_gid, r->_energy, r->_energy_max, r->_reload_const, r->_roboEnergyLife,
           r->_roboEnergyMove, r->getROBO_battVehicle(), r->_shield, (r->_oflags & BACT_OFLAG_VIEWER) ? 1 : 0,
           r->getBACT_inputting() ? 1 : 0, r->IsPlayerRobo() ? 1 : 0,
           yw->_userUnit == r ? "station" : yw->_userUnit ? "other" : "none", r->_roboState, r->_roboFillMode,
           r->_pSector ? r->_pSector->owner : -1, r->_pSector ? r->_pSector->energy_power : -1, nearbyCount, s_hits, s_lost,
           r->_status, s_frames, s_maxDt, yw->HighRate() ? "high" : "1998", gunsAlive, s_gunFireFrames, s_firstEnemy);
    s_hits = s_lost = 0;
    s_frames = s_maxDt = s_gunFireFrames = 0;
    fflush(stdout);
}

void Hit(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim, const bact_arg84 *arg, int energyBefore)
{
    const char *path = g_path;
    const float base = g_base, div = g_div;
    g_path = NULL;
    if ( !On() || !Playing(yw) || victim != yw->_userRobo )
        return;
    s_hits++;
    s_lost += energyBefore - victim->_energy;
    const NC_STACK_ypabact *u = arg->unit;
    printf("[STATION] hit t=%.2f %s amount=%d energy %d->%d path=%s base=%.0f div=%.0f shield=%d viewer=%d input=%d "
           "from=0x%08x owner=%d type=%d vhcl=%d dist=%.0f\n",
           yw->_timeStamp / 1000.0, Role(), arg->energy, energyBefore, victim->_energy, path ? path : "other", base,
           div, victim->_shield, (victim->_oflags & BACT_OFLAG_VIEWER) ? 1 : 0, victim->getBACT_inputting() ? 1 : 0,
           u ? u->_gid : 0, u ? u->_owner : -1, u ? u->_bact_type : -1, u ? u->_vehicleID : -1,
           u ? (u->_position - victim->_position).length() : -1.0f);
    fflush(stdout);
}
}
#endif
