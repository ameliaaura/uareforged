// The engine side of a saved co-op game: src/coop_save_net.h (the rules: src/coop_save.h).
#include "coop_save_net.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <atomic>
#include <map>
#include <set>
#include <thread>

#include "coop_combat.h"
#include "coop_control.h"
#include "coop_difficulty_game.h"
#include "coop_flow_net.h"
#include "coop_manifest_net.h"
#include "coop_page.h"
#include "fmtlib/printf.h"
#include "join_run_net.h"
#include "locale/locale.h"
#include "net_msgcheck.h"
#include "net_shared.h"
#include "save_import.h"
#include "save_safety.h"
#include "utils.h"
#include "env.h"
#include "shared_play.h"
#include "station_flight_game.h"
#include "version.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "yparobo.h"
#include "ypagun.h"

extern uint32_t bact_id;   // src/yw.cpp: the next unit id of a mission
uint32_t yw_NetMissionCheck(NC_STACK_ypaworld *yw, int lvlid);   // src/yw_net.cpp

namespace CoopSaveNet
{
namespace
{
void Log(const std::string &s)
{
    printf("[COOP-SAVE] %s\n", s.c_str());
    fflush(stdout);
}

std::string Adv(int id)
{
    return Locale::Text::Advanced(id);
}

struct Chosen
{
    bool on = false;
    std::string path;
    CoopSave::Header h;
    std::string bytes;      // the very bytes checked when chosen: checked again before GO and loaded as they are
    CoopSave::Records rec;
};
Chosen s_chosen;                    // the host: the save the next start resumes
bool s_wrapping = false;            // SaveGame is writing a co-op save now (its header in front)
CoopSave::Header s_wrapHeader;
bool s_startAlone = false;          // the host's start being made is a resume (no start message to the guests)
bool s_loadsSave = false;           // ... and the shared loader builds the mission from the save
std::vector<NetSeats::Binding> s_resumeSet;   // the guests that resume with the host
Chosen s_starting;                  // the save of the start under way (the choice itself is given up once it starts)
bool s_enterPending = false;        // the host's mission was built from the save: the guests are taken in once it is in play
bool s_resumed = false;             // the running mission was resumed from a save (the host)
bool s_loadFailed = false;
bool s_aloneFresh = false;          // the host starts a mission fresh alone (a restart of a mission it played alone)
std::vector<NetSeats::Binding> s_holdSet;     // the resume's guests the restored world waits for
#ifdef UA_TEST_HOOKS
bool s_testHitDue = false;          // UA_TEST_RESUME_WEAK: the station's last hit is due on the world's first simulation step
#endif
decltype(NC_STACK_ypaworld::_playersStats) s_loadedStats;   // the faction totals the save carried (before the start clears them)
std::string s_capture;              // SaveGame's bytes of the save being made (this frame)

// the save being written off the frame: its bytes are fixed, the worker writes, syncs and reads them back
struct Writing
{
    bool busy = false;
    std::atomic<int> result{0};     // 0 running, 1 on disk and read back whole, 2 not written, 3 written but not read back
    int stage = -1, err = 0;
    std::string path;               // save:<profile>/coop_<n>.sgm
    std::string prefixed, real;     // ... as the file layer names it, and on disk
    CoopSave::Header h;
    uint32_t startWall = 0, bytes = 0;
    std::string how;
};
Writing s_writing;
bool s_saveAsked = false;           // the host's menu asked for a save: taken at the next network frame
std::string s_saveHow;
bool s_guestResumed = false;        // a guest: the running (or last) mission was resumed from the host's save

std::string ProfileFile(NC_STACK_ypaworld *yw, const std::string &name)
{
    return fmt::sprintf("save:%s/%s", yw->_GameShell->UserName, name);
}

bool ReadBytes(const std::string &path, std::string *out)
{
    out->clear();
    if ( !uaFileExist(path) )
        return false;
    FSMgr::FileHandle *f = uaOpenFileAlloc(path, "rb");
    if ( !f )
        return false;
    char buf[16384];
    size_t n;
    while ( (n = f->read(buf, sizeof(buf))) > 0 && out->size() < 64u * 1024 * 1024 )
        out->append(buf, n);
    delete f;
    return true;
}

CoopSave::Here HereNow(NC_STACK_ypaworld *yw, int level)
{
    CoopSave::Here h;
    h.version = Common::PortVersion;
    h.campaign = CoopManifestNet::Campaign();
    h.content = CoopManifestNet::ContentNow();
    h.rules = CoopManifestNet::RulesNow(yw);
    h.progress = CoopPage::CampaignDigest();
    h.mission = level >= 1 && level <= 255 ? yw_NetMissionCheck(yw, level) : 0;
    return h;
}

// A save's bytes: its verdict for a resume (the header, its own digest and the body's, the co-op records, the mission's
// data check now, the 1998 body itself, the level its name gives)
int JudgeBytes(NC_STACK_ypaworld *yw, int level, const std::string &bytes, CoopSave::Header *h, CoopSave::Records *rec)
{
    const int parse = CoopSave::Parse(bytes, h);
    int v = CoopSave::CheckForCoop(g_netShared.Host(), parse, *h, HereNow(yw, parse == CoopSave::PARSE_OK ? h->level : 0));
    if ( v == CoopSave::V_OK && (h->level != level || SaveImport::SaveFileLevel(bytes) != level || !CoopSave::ParseRecords(bytes, rec)) )
        v = CoopSave::V_DAMAGED;   // the file's name, its header and its body must name the same mission; its records whole
    return v;
}

int Judge(NC_STACK_ypaworld *yw, int level, const std::string &path, CoopSave::Header *h, std::string *bytes = nullptr,
          CoopSave::Records *rec = nullptr)
{
    std::string b;
    CoopSave::Records r;
    if ( !ReadBytes(path, &b) )
        return CoopSave::V_DAMAGED;
    const int v = JudgeBytes(yw, level, b, h, &r);
    if ( bytes )
        bytes->swap(b);
    if ( rec )
        *rec = r;
    return v;
}

bool OnNote(const CoopControl::Inbound &in)
{
    const uint8_t what = in.msg.payloadBytes == kNoteBytes ? in.msg.payload[0] : 0;
    if ( !g_netShared.Guest() || in.msg.payloadBytes != kNoteBytes || what < NOTE_SAVED || what > NOTE_LOAD_FAILED || in.msg.payload[1] ||
         in.msg.payload[2] || in.msg.payload[3] )
        return false;
    const uint32_t ms = (uint32_t)in.msg.payload[4] | ((uint32_t)in.msg.payload[5] << 8) | ((uint32_t)in.msg.payload[6] << 16) |
                        ((uint32_t)in.msg.payload[7] << 24);
    if ( what == NOTE_RESUMED )
    {
        s_guestResumed = true;
        Log(fmt::sprintf("guest: this mission is resumed from the host's saved game (saved at mission time %u ms)", ms));
        return true;
    }
    if ( what == NOTE_LOAD_FAILED )
    {
        CoopPage::Note(Adv(Locale::ADV_SAVE_LOAD_FAILED_GUEST), true);
        Log("guest: the host's saved game could not be loaded: this computer stays in the lobby");
        return true;
    }
    if ( !in.yw->_isNetGameStarted )
        return true;   // (a mission that is not in play here: nothing to show)
    yw_arg159 m;   // on the message lines, as a single-player "Game saved"
    m.unit = NULL;
    m.Priority = 10;
    m.txt = Adv(Locale::ADV_SAVE_HOST_SAVED);
    m.MsgID = 0;
    in.yw->ypaworld_func159(&m);
    Log(fmt::sprintf("guest: the host saved the game (mission time %u ms)", ms));
    return true;
}

void PutNote(uint8_t *b, uint8_t what, uint32_t ms)
{
    memset(b, 0, kNoteBytes);
    b[0] = what;
    b[4] = (uint8_t)ms;
    b[5] = (uint8_t)(ms >> 8);
    b[6] = (uint8_t)(ms >> 16);
    b[7] = (uint8_t)(ms >> 24);
}

// ---- what the 1998 format does not keep: the co-op records of the host's world now ----
std::vector<NC_STACK_ypabact *> AllUnits(NC_STACK_ypaworld *yw)
{
    std::vector<NC_STACK_ypabact *> all;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        all.push_back(r);
        for ( NC_STACK_ypabact *c : r->_kidList )
        {
            all.push_back(c);
            for ( NC_STACK_ypabact *u : c->_kidList )
                all.push_back(u);
        }
    }
    return all;
}

bool Alive(const NC_STACK_ypabact *u)
{
    return u && u->_status != BACT_STATUS_DEAD && !(u->_status_flg & BACT_STFLAG_DEATH1);
}

CoopSave::Records CaptureRecords(NC_STACK_ypaworld *yw)
{
    CoopSave::Records r;
    for ( NC_STACK_ypabact *st : yw->_unitsList )
    {
        NC_STACK_yparobo *robo = st->_bact_type == BACT_TYPES_ROBO ? dynamic_cast<NC_STACK_yparobo *>(st) : nullptr;
        if ( !robo || !Alive(robo) )
            continue;
        const auto &guns = robo->GetGuns();
        for ( size_t m = 0; m < guns.size() && m < 64; m++ )
            if ( Alive(guns[m].gun_obj) )
            {
                CoopSave::Gun g;
                g.station = robo->_gid;
                g.mount = (int)m;
                g.id = guns[m].gun_obj->_gid;
                g.energy = guns[m].gun_obj->_energy;
                r.guns.push_back(g);
            }
    }
    for ( NC_STACK_ypabact *u : AllUnits(yw) )
    {
        if ( !Alive(u) )
            continue;
        const bool p = u->_primTtype == BACT_TGT_TYPE_UNIT && u->_primT.pbact;
        const bool q = u->_secndTtype == BACT_TGT_TYPE_UNIT && u->_secndT.pbact;
        if ( !p && !q )
            continue;
        CoopSave::Target t;
        t.unit = u->_gid;
        t.primType = p ? BACT_TGT_TYPE_UNIT : 0;
        t.prim = p ? u->_primT.pbact->_gid : 0;
        t.secType = q ? BACT_TGT_TYPE_UNIT : 0;
        t.sec = q ? u->_secndT.pbact->_gid : 0;
        r.targets.push_back(t);
    }
    for ( const auto &kv : yw->_inBuildProcess )
    {
        CoopSave::Build b;
        b.x = kv.second.CellID.x;
        b.y = kv.second.CellID.y;
        b.building = kv.second.BuildID;
        b.owner = kv.second.Owner;
        b.time = std::max(0, kv.second.Time);
        b.total = std::max(0, kv.second.EndTime);
        r.builds.push_back(b);
    }
    // the protected sectors: every technology, gate and super item sector of the mission whatever its purpose now (a used
    // technology sector may carry a building built since; the 1998 loader sets all of them up again from the mission's
    // map), and any other sector with such a purpose: its purpose and its own layout and health
    std::set<int> guarded;
    for ( const TMapGem &g : yw->_techUpgrades )
        if ( yw->IsSector(g.CellId) )
            guarded.insert((int)yw->_cells(g.CellId).Id);
    for ( const TMapGate &g : yw->_levelInfo.Gates )
        if ( yw->IsSector(g.CellId) )
            guarded.insert((int)yw->_cells(g.CellId).Id);
    for ( const TMapSuperItem &g : yw->_levelInfo.SuperItems )
        if ( g.Type != 0 && yw->IsSector(g.CellId) )
            guarded.insert((int)yw->_cells(g.CellId).Id);
    for ( cellArea &c : yw->_cells )
    {
        if ( guarded.count((int)c.Id) || (c.PurposeType >= cellArea::PT_TECHUPGRADE && c.PurposeType <= cellArea::PT_STOUDSON) )
        {
            CoopSave::Sector k;
            k.index = (int)c.Id;
            k.purpose = c.PurposeType;
            k.purposeIndex = c.PurposeIndex;
            r.sectors.push_back(k);
            CoopSave::Layout l;
            l.index = (int)c.Id;
            l.model = (int)c.type_id;
            l.building = (int)yw->_lvlBuildingsMap(c.CellId);
            int n = 0;
            for ( int yy = 0; yy < 3; yy++ )
                for ( int xx = 0; xx < 3; xx++ )
                    l.health[n++] = std::max<int>(0, std::min<int>(255, c.buildings_health.At(xx, yy)));
            r.layouts.push_back(l);
        }
        r.power.push_back(std::max(0, std::min(1000000, (int)c.energy_power)));
    }
    for ( const JoinRun::Tech &t : JoinRunNet::HostTechJournal() )
    {
        CoopSave::Tech k;
        k.x = t.x;
        k.y = t.y;
        k.upgrade = t.upgrade;
        k.owner = t.owner;
        r.tech.push_back(k);
    }
    for ( int o = 0; o < 8; o++ )
    {
        const World::TPlayerStatus &p = yw->_gameplayStats[o];
        CoopSave::Stats k;
        k.owner = o;
        k.v[0] = p.DestroyedUnits; k.v[1] = p.DestroyedByUser; k.v[2] = p.ElapsedTime; k.v[3] = p.SectorsTaked;
        k.v[4] = p.Score; k.v[5] = p.Power; k.v[6] = p.Upgrades;
        r.stats.push_back(k);
    }
    return r;
}

#ifdef UA_TEST_HOOKS
// the world as the shared hold's fingerprint and the join's categories count it (the same aids every seat prints)
void TestPrint(NC_STACK_ypaworld *yw, const char *when)
{
    std::vector<std::pair<std::string, uint32_t>> cats;
    yw_JoinRunCategories(yw, &cats);
    std::string t;
    for ( const auto &c : cats )
        t += fmt::sprintf("%s%s %08x", t.empty() ? "" : ", ", c.first, c.second);
    printf("[SAVE-TEST] %s: world fingerprint %08x at game time %u ms; by category: %s\n", when, CoopFlowNet::WorldPrint(yw),
           (uint32_t)yw->_timeStamp, t.c_str());
    // UA_TEST_SAVE_CELLS=1: every sector (index, owner, type, sector type, purpose, purpose index, building map, power)
    if ( getenv("UA_TEST_SAVE_CELLS") )
        for ( cellArea &c : yw->_cells )
            printf("[SAVE-CELLS] %s: %d o%d t%d s%d p%d i%d b%d e%d\n", when, (int)c.Id, (int)c.owner, (int)c.type_id, (int)c.SectorType,
                   (int)c.PurposeType, (int)c.PurposeIndex, (int)yw->_lvlBuildingsMap(c.CellId), (int)c.energy_power);
    fflush(stdout);
}
#endif

#ifdef UA_TEST_HOOKS
// the protected sectors and the power stations as they are now (the save's own records name the sectors)
void TestSectors(NC_STACK_ypaworld *yw, const char *when, const CoopSave::Records &rec)
{
    for ( const CoopSave::Layout &l : rec.layouts )
    {
        if ( l.index < 0 || (size_t)l.index >= yw->_cells.size() )
            continue;
        cellArea &c = yw->_cells(l.index);
        std::string h;
        for ( int yy = 0; yy < 3; yy++ )
            for ( int xx = 0; xx < 3; xx++ )
                h += fmt::sprintf("%s%d", h.empty() ? "" : ",", (int)c.buildings_health.At(xx, yy));
        printf("[SAVE-TEST] %s: protected sector %d (%d,%d) owner %d purpose %d/%d model %d building %d health %s\n", when, l.index,
               c.CellId.x, c.CellId.y, (int)c.owner, (int)c.PurposeType, (int)c.PurposeIndex, (int)c.type_id,
               (int)yw->_lvlBuildingsMap(c.CellId), h.c_str());
    }
    std::string ps;
    for ( const auto &kv : yw->_powerStations )
        if ( kv.second.pCell )
            ps += fmt::sprintf(" %d,%d(purpose %d)", kv.second.pCell->CellId.x, kv.second.pCell->CellId.y, (int)kv.second.pCell->PurposeType);
    printf("[SAVE-TEST] %s: power stations:%s\n", when, ps.c_str());
    fflush(stdout);
}
#endif

// The world after the 1998 loader and the shared loader's owner byte, put right with the co-op records, before the first
// tick: every station gun by its station and mount gets the id and energy it had (a gun that was gone at the save goes
// again); the counter goes past every number in use (the saved units and guns keep theirs, a gun the records do not name
// gets a free one); every unit's unit targets by id against the completed trees (the 1998 lookup gives a gun's or a
// squad member's station instead); the constructions with their progress; the sector purposes the 1998 load does not
// rebuild (super items, gates, used technology); every sector's power.
void RestoreAfterLoad(NC_STACK_ypaworld *yw, const CoopSave::Records &rec)
{
    std::map<std::pair<uint32_t, int>, const CoopSave::Gun *> gunAt;
    for ( const CoopSave::Gun &g : rec.guns )
        gunAt[std::make_pair(g.station, g.mount)] = &g;
    std::vector<NC_STACK_ypabact *> gone;
    std::set<NC_STACK_ypabact *> restored;
    int guns = 0, kept = 0;
    for ( NC_STACK_ypabact *st : yw->_unitsList )
    {
        NC_STACK_yparobo *robo = st->_bact_type == BACT_TYPES_ROBO ? dynamic_cast<NC_STACK_yparobo *>(st) : nullptr;
        if ( !robo )
            continue;
        const auto &mounts = robo->GetGuns();
        for ( size_t m = 0; m < mounts.size(); m++ )
        {
            NC_STACK_ypabact *g = mounts[m].gun_obj;
            if ( !g )
                continue;
            guns++;
            auto it = gunAt.find(std::make_pair(robo->_gid, (int)m));
            if ( it == gunAt.end() )
            {
                if ( Alive(robo) )
                    gone.push_back(g);   // that mount's gun was gone at the save
                continue;
            }
            g->_gid = it->second->id;
            g->_energy = std::max(1, std::min(it->second->energy, g->_energy_max));
            restored.insert(g);
            kept++;
        }
    }
    const std::vector<NC_STACK_ypabact *> all = AllUnits(yw);
    uint32_t top = 0x10000;
    std::set<uint32_t> taken;
    for ( NC_STACK_ypabact *u : all )
    {
        top = std::max(top, u->_gid & 0xFFFFFFu);
        NC_STACK_ypagun *g = u->_bact_type == BACT_TYPES_GUN ? dynamic_cast<NC_STACK_ypagun *>(u) : nullptr;
        if ( !(g && g->IsRoboGun()) || restored.count(u) )
            taken.insert(u->_gid);   // the saved units and the restored guns keep their numbers
    }
    int renumbered = 0;
    for ( NC_STACK_ypabact *u : all )
    {
        NC_STACK_ypagun *g = u->_bact_type == BACT_TYPES_GUN ? dynamic_cast<NC_STACK_ypagun *>(u) : nullptr;
        if ( !(g && g->IsRoboGun()) || restored.count(u) || taken.insert(u->_gid).second )
            continue;
        u->_gid = (++top & 0xFFFFFFu) | (u->_gid & 0xFF000000u);
        taken.insert(u->_gid);
        renumbered++;
    }
    bact_id = top + 1;
    for ( NC_STACK_ypabact *g : gone )
    {
        bact_arg84 a;
        a.energy = -(g->_energy + 100000);
        a.unit = NULL;   // (nobody's kill)
        g->ModifyEnergy(&a);
    }
    // targets by id
    std::map<uint32_t, NC_STACK_ypabact *> byId;
    for ( NC_STACK_ypabact *u : AllUnits(yw) )
        byId[u->_gid] = u;
    int targets = 0, missing = 0;
    for ( const CoopSave::Target &t : rec.targets )
    {
        auto u = byId.find(t.unit);
        if ( u == byId.end() || !Alive(u->second) )
        {
            missing++;
            continue;
        }
        if ( t.primType == BACT_TGT_TYPE_UNIT )
        {
            auto o = byId.find(t.prim);
            if ( o != byId.end() && Alive(o->second) )
            {
                setTarget_msg a;
                a.tgt_type = BACT_TGT_TYPE_UNIT_IND;
                a.priority = 0;
                a.tgt.pbact = o->second;
                u->second->SetTarget(&a);
                targets++;
            }
            else
                missing++;
        }
        if ( t.secType == BACT_TGT_TYPE_UNIT )
        {
            auto o = byId.find(t.sec);
            if ( o != byId.end() && Alive(o->second) )
            {
                setTarget_msg a;
                a.tgt_type = BACT_TGT_TYPE_UNIT;
                a.priority = 1;
                a.tgt.pbact = o->second;
                u->second->SetTarget(&a);
                targets++;
            }
            else
                missing++;
        }
    }
    // constructions, protected sectors (layout, health, purpose), power
    int builds = 0, plants = 0;
    for ( const CoopSave::Build &b : rec.builds )
    {
        if ( b.x >= yw->_mapSize.x || b.y >= yw->_mapSize.y || (size_t)b.building >= yw->_buildProtos.size() )
            continue;
        cellArea *c = &yw->_cells(b.x, b.y);
        // a construction over a power station of the mission's map: the job took the station off when it began (its
        // registry entry and its building number); the 1998 loader put it back from the map (the saved health kept it):
        // off again, the sector's saved layout and health stay
        if ( yw->_powerStations.erase(c->Id) )
            plants++;
        if ( yw->BuildingConstructBegin(c, (uint8_t)b.building, b.owner, b.total) )
        {
            yw->_inBuildProcess[c->Id].Time = b.time;
            yw->_inBuildProcess[c->Id].EndTime = b.total;
            builds++;
        }
    }
    // the protected sectors' own layout and health, after the 1998 loader's technology and gate set-up (which builds
    // each from the mission's map): a used technology sector keeps the building built on it, an open gate its open
    // building; the gate and technology references to the sector stay as the loader made them
    int layouts = 0;
    for ( const CoopSave::Layout &l : rec.layouts )
        if ( l.index >= 0 && (size_t)l.index < yw->_cells.size() && (size_t)l.model < 256 )
        {
            cellArea &c = yw->_cells(l.index);
            c.type_id = l.model;
            c.SectorType = yw->_secTypeArray[l.model].SectorType;
            yw->_lvlTypeMap(c.CellId) = (uint8_t)l.model;
            yw->_lvlBuildingsMap(c.CellId) = l.building;
            int n = 0;
            for ( int yy = 0; yy < 3; yy++ )
                for ( int xx = 0; xx < 3; xx++ )
                    c.buildings_health.At(xx, yy) = l.health[n++];
            layouts++;
        }
    int sectors = 0;
    for ( const CoopSave::Sector &k : rec.sectors )
        if ( k.index >= 0 && (size_t)k.index < yw->_cells.size() )
        {
            cellArea &c = yw->_cells(k.index);
            c.PurposeType = (uint8_t)k.purpose;
            c.PurposeIndex = k.purposeIndex;
            sectors++;
        }
    // a power station registry entry on a sector that is no power station any more (a protected sector's own purpose
    // put back over one the loader made): off
    for ( auto it = yw->_powerStations.begin(); it != yw->_powerStations.end(); )
        if ( it->second.pCell && it->second.pCell->PurposeType != cellArea::PT_POWERSTATION )
        {
            it = yw->_powerStations.erase(it);
            plants++;
        }
        else
            ++it;
    // every sector's power as saved, which the corrected registry produced (the sweep goes on from it)
    if ( rec.power.size() == yw->_cells.size() )
        for ( size_t i = 0; i < rec.power.size(); i++ )
            yw->_cells(i).energy_power = rec.power[i];
    yw->ResetAccumMap();
    yw->_nextPSForUpdate = 0;
    Log(fmt::sprintf("host: the world after the load put right: %d of %d station guns by mount (%d gone at the save, %d numbered anew), the "
                     "next number %06x; %d unit targets by id (%d not found); %d construction(s), %d power station(s) taken off, %d protected "
                     "sector(s) with %d layout(s), power of %d sectors",
                     kept, guns, (int)gone.size(), renumbered, bact_id, targets, missing, builds, plants, sectors, layouts,
                     rec.power.size() == yw->_cells.size() ? (int)rec.power.size() : 0));
#ifdef UA_TEST_HOOKS
    for ( const CoopSave::Target &t : rec.targets )
    {
        auto u = byId.find(t.unit);
        if ( u == byId.end() )
            continue;
        NC_STACK_ypabact *x = u->second;
        printf("[SAVE-TEST] host after the load: unit %08x targets %08x (primary) %08x (secondary)\n", x->_gid,
               x->_primTtype == BACT_TGT_TYPE_UNIT && x->_primT.pbact ? x->_primT.pbact->_gid : 0u,
               x->_secndTtype == BACT_TGT_TYPE_UNIT && x->_secndT.pbact ? x->_secndT.pbact->_gid : 0u);
    }
    for ( NC_STACK_ypabact *st : yw->_unitsList )
        if ( NC_STACK_yparobo *robo = st->_bact_type == BACT_TYPES_ROBO ? dynamic_cast<NC_STACK_yparobo *>(st) : nullptr )
            for ( size_t m = 0; m < robo->GetGuns().size(); m++ )
                if ( NC_STACK_ypabact *g = robo->GetGuns()[m].gun_obj )
                    printf("[SAVE-TEST] host after the load: station %08x mount %d gun %08x energy %d\n", robo->_gid, (int)m, g->_gid, g->_energy);
    for ( const auto &kv : yw->_inBuildProcess )
        printf("[SAVE-TEST] host after the load: building %d at %d,%d (owner %d) %d of %d ms\n", (int)kv.second.BuildID, kv.second.CellID.x,
               kv.second.CellID.y, kv.second.Owner, kv.second.Time, kv.second.EndTime);
    TestSectors(yw, "host after the load", rec);
    fflush(stdout);
#endif
}
// The build rights of every owner as the host's tables have them (join extension kRightsExt): u16 vehicles, u16 weapons,
// u16 buildings, u16 0, then one enable mask per vehicle, weapon and building slot (bit per owner; owner 0 never set).
// A friend joining gets the host's campaign tables from the manifest and the technology taken in this mission from the
// join's journal; a mission resumed from a save has the rights the save wrote, which may hold more than those two give
// (whatever changed them before the save), so the rights themselves travel with the mission state.
constexpr uint16_t kRightsExt = 51;
std::vector<uint8_t> RightsCapture(NC_STACK_ypaworld *yw)
{
    const size_t nv = yw->_vhclProtos.size(), nw = yw->_weaponProtos.size(), nb = yw->_buildProtos.size();
    std::vector<uint8_t> b(8 + nv + nw + nb, 0);
    b[0] = (uint8_t)nv; b[1] = (uint8_t)(nv >> 8);
    b[2] = (uint8_t)nw; b[3] = (uint8_t)(nw >> 8);
    b[4] = (uint8_t)nb; b[5] = (uint8_t)(nb >> 8);
    size_t at = 8;
    for ( const auto &v : yw->_vhclProtos )
        b[at++] = (uint8_t)(v.disable_enable_bitmask & 0xfe);
    for ( const auto &w : yw->_weaponProtos )
        b[at++] = (uint8_t)(w.enable_mask & 0xfe);
    for ( const auto &d : yw->_buildProtos )
        b[at++] = (uint8_t)(d.EnableMask & 0xfe);
    return b;
}
bool RightsCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    if ( n < 8 || p[6] || p[7] )
        return false;
    const size_t nv = p[0] | (p[1] << 8), nw = p[2] | (p[3] << 8), nb = p[4] | (p[5] << 8);
    if ( nv != yw->_vhclProtos.size() || nw != yw->_weaponProtos.size() || nb != yw->_buildProtos.size() || n != 8 + nv + nw + nb )
        return false;
    for ( size_t i = 8; i < n; i++ )
        if ( p[i] & 1 )
            return false;
    return true;
}
void RightsApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n)
{
    if ( !RightsCheck(yw, p, n) )
        return;
    size_t at = 8, changed = 0;
    auto take = [&](uint8_t &m) {
        const uint8_t want = (uint8_t)((m & 1) | p[at++]);
        changed += want != m;
        m = want;
    };
    for ( auto &v : yw->_vhclProtos )
        take(v.disable_enable_bitmask);
    for ( auto &w : yw->_weaponProtos )
        take(w.enable_mask);
    for ( auto &d : yw->_buildProtos )
        take(d.EnableMask);
    Log(fmt::sprintf("guest: the host's build rights taken with the mission state (%d of %d slots differed here)", (int)changed,
                     (int)(n - 8)));
}
} // namespace

void RegisterKinds()
{
    static bool done = false;
    if ( done )
        return;
    done = true;
    NetMsgCheck::ControlKind k;
    k.kind = CK_SAVE_NOTE;
    k.version = 1;
    k.minPayload = k.maxPayload = kNoteBytes;
    k.phases = NetMsgCheck::PB_ANY;   // saved (a mission), resumed (a resume's joiner while it loads), load failed (the lobby)
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = false;
    k.reliable = true;
    k.name = "the host saved";
    if ( !CoopControl::Register(k, OnNote) )
        Log("the save note's control kind could not be registered");
    // the build rights in a friend's mission state (a resumed mission's come from its save)
    if ( !JoinRunNet::RegisterExtension(kRightsExt, RightsCapture, RightsCheck, RightsApply) )
        Log("the build rights' join extension could not be registered");
}

void SessionEnd()
{
    if ( s_chosen.on )
        Log("the session ends: the saved game is no longer chosen");
    s_chosen = Chosen();
    s_starting = Chosen();
    s_startAlone = s_loadsSave = s_enterPending = s_resumed = false;
    s_resumeSet.clear();
}

// ---- saving ------------------------------------------------------------------------------------------------------
bool MenuRowShown(NC_STACK_ypaworld *yw)
{
    return g_netShared.Host() && yw->_isNetGame && yw->_isNetGameStarted && g_netShared.loaded && !g_netShared.endSent;
}

std::string MenuRowLabel()
{
    return Adv(Locale::ADV_SAVE_MENU_ROW);
}

bool Wrapping()
{
    return s_wrapping;
}

void Capture(const std::string &body)
{
    s_capture = body;
}

std::string Wrap(const std::string &body)
{
    return CoopSave::Compose(s_wrapHeader, body);
}

#ifdef UA_TEST_HOOKS
void TestAim(NC_STACK_ypaworld *yw, bool atSave = false);
#endif

bool HostSave(NC_STACK_ypaworld *yw, const char *how)
{
    // taken at the next network frame (after the frame's incoming state, before the next orders run)
    if ( s_saveAsked || s_writing.busy )
    {
        Log(fmt::sprintf("host: not saved (%s): a save is being written", how));
        sub_4D0C24(yw, Adv(Locale::ADV_COMPUTER), Adv(Locale::ADV_SAVE_NOT_NOW));
        return false;
    }
    s_saveAsked = true;
    s_saveHow = how;
    return true;
}

namespace
{
// the worker: the fixed bytes written in one step (temp file, checked write, flush, sync, rename: src/save_safety.h); the
// synced temp file is read back whole and compared (a CR before a LF left out, as Windows writes text) BEFORE it is put
// in place, so a file that does not read back never replaces the previous save of the mission
void WriteJob(Writing *w, std::string real, std::string data, std::string expect, bool failReadBack)
{
#if defined(WIN32) && !defined(__WINE__)
    const bool windows = true;
#else
    const bool windows = false;
#endif
    auto readBack = [&](const std::string &tmp)
    {
        std::string back, norm;
        if ( FILE *f = fopen(tmp.c_str(), "rb") )
        {
            char buf[16384];
            size_t n;
            while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 )
                back.append(buf, n);
            fclose(f);
        }
        for ( size_t i = 0; i < back.size(); i++ )
            if ( !(back[i] == '\r' && i + 1 < back.size() && back[i + 1] == '\n') )
                norm += back[i];
        return norm == expect && !failReadBack;
    };
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_SAVE_SLOW_WRITE=<ms>: the write takes that much longer (a slow disk: the game may quit meanwhile)
    if ( const char *slow = getenv("UA_TEST_SAVE_SLOW_WRITE") )
        SDL_Delay((uint32_t)std::max(0, atoi(slow)));
#endif
    const SaveSafety::WriteResult r = SaveSafety::WriteSaveEx(real, SaveSafety::TextModeBytes(data, windows), false, readBack);
    w->stage = r.stage;
    w->err = r.err;
    w->result = r.Ok() ? 1 : (r.stage == SaveSafety::WS_VERIFY ? 3 : 2);
}
// the one save being written: joined when its result is taken, when the game quits (Shutdown) and, on any other way
// out, when the program's statics go (never left running or detached)
struct Writer
{
    std::thread t;
    void Join()
    {
        if ( t.joinable() )
            t.join();
    }
    ~Writer() { Join(); }
};
Writer s_writer;
}

// the save asked for: the world's bytes now (one frame), the folder made, the write started off the frame
void TakeSave(NC_STACK_ypaworld *yw)
{
    s_saveAsked = false;
    const char *how = s_saveHow.c_str();
    const bool playing = yw->_levelInfo.State == TLevelInfo::STATE_PLAYING || yw->_levelInfo.State == TLevelInfo::STATE_PAUSED;
    std::string why;
    if ( !MenuRowShown(yw) || !playing )
        why = "the mission is not in play (or is ending)";
    else if ( !yw->_userRobo || yw->_userRobo->_status == BACT_STATUS_DEAD )
        why = "the shared station is gone";
    else if ( yw->_practiceReplay )
        why = "a practice replay is never saved (its progress is never kept)";
    CoopSave::Header h;
    const int level = yw->_levelInfo.LevelID;
    const CoopSave::Here here = HereNow(yw, level);
    h.version = here.version;
    h.campaign = here.campaign;
    h.content = here.content;
    h.rules = here.rules;
    h.mission = here.mission;
    h.progress = here.progress;
    h.level = level;
    if ( why.empty() && (!h.content || !h.rules || !h.mission || h.level < 1 || h.level > 255) )
        why = fmt::sprintf("the campaign's or the mission's identity is not known (content %08x, rules %08x, mission %08x)", h.content,
                           h.rules, h.mission);
    if ( !why.empty() )
    {
        Log("host: not saved (" + std::string(how) + "): " + why);
        sub_4D0C24(yw, Adv(Locale::ADV_COMPUTER), Adv(Locale::ADV_SAVE_NOT_NOW));
        return;
    }
    const CoopDifficulty::Options o = CoopDifficultyGame::Mission();
    h.difficulty = o.level;
    h.flags = o.flags & 1;
    h.ff = CoopCombat::Shown() == CoopCombat::FF_ON ? 1 : 0;
    h.station = StationFlightGame::Mission();
    float tx = 0, tz = 0;
    h.flying = StationFlightGame::HostLeg(&tx, &tz);
    h.tx = tx;
    h.tz = tz;
    h.time = (uint32_t)yw->_timeStamp;
    h.date = (uint32_t)time(nullptr);
    const std::string path = ProfileFile(yw, CoopSave::FileName(h.level));
    const uint32_t t0 = SDL_GetTicks();
#ifdef UA_TEST_HOOKS
    TestAim(yw, true);   // (UA_TEST_SAVE_AIM=save: in the capture's own frame)
#endif
    const CoopSave::Records rec = CaptureRecords(yw);
    s_capture.clear();
    s_wrapping = true;
    s_wrapHeader = h;
    const bool built = yw->SaveGame(path) != 0 && !s_capture.empty();
    s_wrapping = false;
    if ( !built )
    {
        Log(fmt::sprintf("host: the co-op save %s could NOT be built (%s; the older one, if any, is kept)", path, how));
        SaveSafety::NoteFailure(path, SDL_GetTicks());
        return;
    }
    const std::string body = CoopSave::EncodeRecords(rec) + s_capture;
    const std::string bytes = CoopSave::Compose(h, body);
    s_capture.clear();
    // the folder of the active campaign's profile (a commander's first save in a campaign it switched to: not there yet);
    // nothing else of the profile is written
    uaCreateDir("save:");
    uaCreateDir(fmt::sprintf("save:%s", yw->_GameShell->UserName));
    CoopSave::Header parsed;
    CoopSave::Parse(bytes, &parsed);
    s_writing.busy = true;
    s_writing.result = 0;
    s_writing.stage = -1;
    s_writing.err = 0;
    s_writing.path = path;
    s_writing.h = parsed;
    s_writing.startWall = t0;
    s_writing.bytes = (uint32_t)bytes.size();
    s_writing.how = how;
    bool failReadBack = false;
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_SAVE_READBACK_FAIL=1: the file reads back other bytes than were written (a failing disk)
    failReadBack = getenv("UA_TEST_SAVE_READBACK_FAIL") != nullptr;
#endif
    // the disk path resolved here, on the main thread (the file layer's tree is not touched by the worker)
    const std::string prefixed = correctSeparatorAndExt(Common::Env.ApplyPrefix(path));
    std::string real;
    if ( !FSMgr::iDir::replaceTarget(prefixed, &real) )
    {
        s_writing.busy = false;
        SaveSafety::SetLastFailStage(SaveSafety::WS_TEMP_FAILED);
        SaveSafety::NoteFailure(path, SDL_GetTicks());
        sub_4D0C24(yw, Adv(Locale::ADV_COMPUTER), Adv(Locale::ADV_SAVE_NO_FOLDER));
        Log(fmt::sprintf("host: the co-op save %s FAILED: its profile folder is not there and could not be made", path));
        return;
    }
    s_writing.prefixed = prefixed;
    s_writing.real = real;
    s_writer.Join();   // the last one finished (busy was false)
    s_writer.t = std::thread(WriteJob, &s_writing, real, bytes, bytes, failReadBack);
    Log(fmt::sprintf("host: the save of mission %d taken at mission time %u ms in %u ms (%d bytes: %d guns, %d targets, %d constructions, "
                     "%d sectors, %d power values, %d technology); written off the frame to %s", h.level, h.time, SDL_GetTicks() - t0,
                     (int)bytes.size(), (int)rec.guns.size(), (int)rec.targets.size(), (int)rec.builds.size(), (int)rec.sectors.size(),
                     (int)rec.power.size(), (int)rec.tech.size(), real));
#ifdef UA_TEST_HOOKS
    TestPrint(yw, "host at the save");
    for ( const CoopSave::Target &t : rec.targets )
        printf("[SAVE-TEST] host at the save: unit %08x targets %08x (primary) %08x (secondary)\n", t.unit, t.prim, t.sec);
    for ( const CoopSave::Gun &g : rec.guns )
        printf("[SAVE-TEST] host at the save: station %08x mount %d gun %08x energy %d\n", g.station, g.mount, g.id, g.energy);
    for ( const CoopSave::Build &b : rec.builds )
        printf("[SAVE-TEST] host at the save: building %d at %d,%d (owner %d) %d of %d ms\n", b.building, b.x, b.y, b.owner, b.time, b.total);
    TestSectors(yw, "host at the save", rec);
    fflush(stdout);
#endif
}

// the write's result, in the host's frame: success only once the bytes are on disk and read back whole
void SaveFinished(NC_STACK_ypaworld *yw)
{
    if ( !s_writing.busy || s_writing.result == 0 )
        return;
    s_writer.Join();   // its result is set as its last step
    s_writing.busy = false;
    const CoopSave::Header &h = s_writing.h;
    const uint32_t took = SDL_GetTicks() - s_writing.startWall;
    if ( s_writing.result != 1 )
    {
        const bool noFolder = s_writing.result == 2 && s_writing.stage == SaveSafety::WS_TEMP_FAILED;
        const std::string why = Adv(s_writing.result == 3 ? Locale::ADV_SAVE_NO_READBACK
                                    : noFolder ? Locale::ADV_SAVE_NO_FOLDER : Locale::ADV_SAVE_NOT_NOW);
        // a write that stopped at a step: the save notice names the step (disk full, file in use, folder not writable);
        // a file that was written but did not read back is no such step: its own line says so
        if ( s_writing.result == 2 )
        {
            SaveSafety::SetLastFailStage(s_writing.stage);
            SaveSafety::NoteFailure(s_writing.path, SDL_GetTicks());
        }
        yw_arg159 f;   // on the message lines, where "Game saved" would be
        f.unit = NULL;
        f.Priority = 10;
        f.txt = why;
        f.MsgID = 0;
        yw->ypaworld_func159(&f);
        sub_4D0C24(yw, Adv(Locale::ADV_COMPUTER), why);
        Log(fmt::sprintf("host: the co-op save %s FAILED after %u ms: %s (stage %d, error %d); the older one, if any, is kept%s; the guests are not "
                         "told", s_writing.path, took, s_writing.result == 3 ? "it did not read back whole before it was put in place"
                                                                              : "it could not be written",
                         s_writing.stage, s_writing.err, ""));
        return;
    }
    FSMgr::iDir::replaceDone(s_writing.prefixed, s_writing.real);   // a new file: known to the file layer from now on
    uint8_t note[kNoteBytes];
    PutNote(note, NOTE_SAVED, h.time);
    const int told = yw->_isNetGameStarted ? CoopControl::SendToActive(yw, CK_SAVE_NOTE, note, sizeof(note), true) : 0;
    yw_arg159 m;   // on the message lines, as a single-player "Game saved"
    m.unit = NULL;
    m.Priority = 10;
    m.txt = fmt::sprintf(Adv(Locale::ADV_SAVE_SAVED_HOST), yw->GetLevelName(h.level));
    m.MsgID = 0;
    yw->ypaworld_func159(&m);
    Log(fmt::sprintf("host: saved (%s) mission %d at mission time %u ms into %s: %u bytes, on disk and read back whole after %u ms, "
                     "campaign %d, content %08x, rules %08x, mission data %08x, progress %08x, difficulty %d (scaling %d), friendly fire %d, "
                     "station %d, flying %d to %.0f, %.0f; %d guest(s) told", s_writing.how, h.level, h.time, s_writing.path, s_writing.bytes, took,
                     h.campaign, h.content, h.rules, h.mission, h.progress, h.difficulty, h.flags, h.ff, h.station, h.flying ? 1 : 0, h.tx, h.tz,
                     told));
}

void Shutdown()
{
    if ( !s_writing.busy )
        return;
    s_writer.Join();   // a save accepted before the game quits is finished, not abandoned
    s_writing.busy = false;
    Log(fmt::sprintf("the game quits: the co-op save %s being written %s", s_writing.path,
                     s_writing.result == 1 ? "is on disk and read back whole" : "FAILED (the older one, if any, is kept)"));
}

// ---- the lobby ---------------------------------------------------------------------------------------------------
std::vector<CoopSave::Entry> HostList(NC_STACK_ypaworld *yw)
{
    std::vector<CoopSave::Entry> v;
    if ( !g_netShared.Host() || !yw->_GameShell )
        return v;
    for ( int level = 1; level <= 255; level++ )
    {
        const std::string path = ProfileFile(yw, CoopSave::FileName(level));
        if ( !uaFileExist(path) )
            continue;
        CoopSave::Header h;
        CoopSave::Entry e;
        e.level = level;
        e.verdict = Judge(yw, level, path, &h);
        e.date = e.verdict == CoopSave::V_DAMAGED ? 0 : h.date;
        v.push_back(e);
    }
    // the profile's single-player save: listed so the host sees why it is not offered here
    if ( uaFileExist(ProfileFile(yw, "0.sgm")) )
    {
        CoopSave::Entry e;
        e.level = 0;
        e.verdict = CoopSave::V_SINGLE_IN_COOP;
        v.push_back(e);
    }
    CoopSave::Sort(&v);
    std::string t;
    for ( const CoopSave::Entry &e : v )
        t += fmt::sprintf(" %s%d:%s", e.level ? "" : "single-player ", e.level, CoopSave::VerdictName(e.verdict));
    Log(fmt::sprintf("host: the saved games of campaign %d in %s's profile:%s", CoopManifestNet::Campaign(), yw->_GameShell->UserName,
                     t.empty() ? " none" : t.c_str()));
    return v;
}

bool HostChoose(NC_STACK_ypaworld *yw, int level, std::string *why, bool *readyTakenBack)
{
    why->clear();
    if ( readyTakenBack )
        *readyTakenBack = false;
    if ( level <= 0 )
    {
        if ( level == 0 && uaFileExist(ProfileFile(yw, "0.sgm")) && why )
        {
            // the single-player save of the list (its row): refused with its reason
            *why = VerdictText(CoopSave::V_SINGLE_IN_COOP);
            Log("host: the single-player save is not offered for a resume: " + std::string(CoopSave::VerdictName(CoopSave::V_SINGLE_IN_COOP)));
            return false;
        }
        HostDrop("the host chose a new start");
        return true;
    }
    const std::string path = ProfileFile(yw, CoopSave::FileName(level));
    CoopSave::Header h;
    std::string bytes;
    CoopSave::Records rec;
    const int v = Judge(yw, level, path, &h, &bytes, &rec);
    if ( v != CoopSave::V_OK )
    {
        *why = VerdictText(v);
        Log(fmt::sprintf("host: the saved game of mission %d is refused: %s", level, CoopSave::VerdictName(v)));
        return false;
    }
    s_chosen.on = true;
    s_chosen.path = path;
    s_chosen.h = h;
    s_chosen.bytes.swap(bytes);
    s_chosen.rec = rec;
    // the session's options as the saved game was played (fixed while it is chosen): the difficulty, its enemy scaling by
    // players, friendly fire (a change of it asks every guest for READY again by itself) and the station's movement
    CoopDifficultyGame::HostSet(h.difficulty, "the saved game");
    CoopDifficultyGame::HostSetScaling(h.flags != 0, "the saved game");
    const bool ff = CoopCombat::HostSet(yw, h.ff ? CoopCombat::FF_ON : CoopCombat::FF_OFF);
    if ( readyTakenBack )
        *readyTakenBack = ff;
    StationFlightGame::HostSet((uint8_t)h.station, "the saved game");
    Log(fmt::sprintf("host: the saved game of mission %d is chosen (saved %s at mission time %u ms; difficulty %d, friendly fire %d, "
                     "station %d, flying %d): offer %08x", level, DateText(h.date), h.time, h.difficulty, h.ff, h.station, h.flying ? 1 : 0,
                     CoopSave::OfferId(h)));
    return true;
}

bool HostChosen()
{
    return s_chosen.on;
}

int HostChosenLevel()
{
    return s_chosen.on ? s_chosen.h.level : 0;
}

const CoopSave::Header &HostChosenHeader()
{
    return s_chosen.h;
}

CoopSave::Offer HostOffer()
{
    CoopSave::Offer o;
    if ( !s_chosen.on )
        return o;
    o.id = CoopSave::OfferId(s_chosen.h);
    o.date = s_chosen.h.date;
    o.level = (uint16_t)s_chosen.h.level;
    return o;
}

bool HostDelete(NC_STACK_ypaworld *yw, int level, std::string *why)
{
    why->clear();
    if ( !g_netShared.Host() || !yw->_GameShell || level < 1 || level > 255 )
        return false;
    if ( s_saveAsked || s_writing.busy )
    {
        *why = Adv(Locale::ADV_SAVE_DELETE_FAILED);
        Log(fmt::sprintf("host: the saved game of mission %d is not deleted: a save is being written", level));
        return false;
    }
    const std::string name = CoopSave::FileName(level);
    const std::string path = ProfileFile(yw, name);
    std::string real;
    const SaveSafety::RemoveCheck rc = uaFileExist(path) && FSMgr::iDir::replaceTarget(correctSeparatorAndExt(Common::Env.ApplyPrefix(path)), &real)
                                           ? SaveSafety::CheckRemovable(real, name) : SaveSafety::RC_MISSING;
    if ( rc != SaveSafety::RC_OK )
    {
        *why = Adv(Locale::ADV_SAVE_DELETE_FAILED);
        Log(fmt::sprintf("host: the saved game of mission %d is not deleted: %s is %s", level, path, SaveSafety::RemoveCheckName(rc)));
        return false;
    }
    // the chosen save stops being chosen only once its file is gone: a failed delete leaves the lobby as it was
    const bool chosen = s_chosen.on && s_chosen.h.level == level;
    if ( !SaveSafety::RemoveThen([&path]() { return uaDeleteFile(path); },
                                 [chosen]() { if ( chosen ) HostDrop("it was deleted"); }) )
    {
        *why = Adv(Locale::ADV_SAVE_DELETE_FAILED);
        Log(fmt::sprintf("host: the saved game of mission %d could NOT be deleted (%s)", level, real));
        return false;
    }
    Log(fmt::sprintf("host: the saved game of mission %d deleted (%s; nothing else touched)", level, real));
    return true;
}

void HostDrop(const char *why)
{
    if ( !s_chosen.on )
        return;
    Log(fmt::sprintf("host: the saved game of mission %d is no longer chosen (%s)", s_chosen.h.level, why));
    s_chosen = Chosen();
}

std::string VerdictText(int verdict)
{
    switch ( verdict )
    {
    case CoopSave::V_SINGLE_IN_COOP: return Adv(Locale::ADV_SAVE_V_SINGLE);
    case CoopSave::V_COOP_IN_SINGLE: return Adv(Locale::ADV_SAVE_V_COOP);
    case CoopSave::V_NEWER: return Adv(Locale::ADV_SAVE_V_NEWER);
    case CoopSave::V_OTHER_CAMPAIGN: return Adv(Locale::ADV_SAVE_V_CAMPAIGN);
    case CoopSave::V_OTHER_CONTENT: return Adv(Locale::ADV_SAVE_V_CONTENT);
    case CoopSave::V_OTHER_RULES: return Adv(Locale::ADV_SAVE_V_RULES);
    case CoopSave::V_PROGRESS: return Adv(Locale::ADV_SAVE_V_PROGRESS);
    case CoopSave::V_NOT_HOST: return Adv(Locale::ADV_SAVE_V_HOST);
    default: return Adv(Locale::ADV_SAVE_V_DAMAGED);
    }
}

std::string DateText(uint32_t date)
{
    if ( !date )
        return "-";
    const time_t t = (time_t)date;
    struct tm lt;
#ifdef _WIN32
    if ( localtime_s(&lt, &t) != 0 )
        return "-";
#else
    if ( !localtime_r(&t, &lt) )
        return "-";
#endif
    char b[32];
    strftime(b, sizeof(b), "%Y-%m-%d %H:%M", &lt);
    return b;
}

std::string EntryText(NC_STACK_ypaworld *yw, int level, uint32_t date)
{
    if ( level <= 0 )
        return Adv(Locale::ADV_SAVE_SINGLE);
    // a long mission name is cut (with room for the date); UTF-8 characters stay whole
    std::string name = yw->GetLevelName(level);
    const size_t kMaxChars = 26;
    size_t chars = 0, at = 0;
    while ( at < name.size() && chars < kMaxChars )
    {
        const uint8_t b = (uint8_t)name[at];
        at += b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 1;
        chars++;
    }
    if ( at < name.size() )
        name = name.substr(0, std::min(at, name.size())) + "...";
    return name + " - " + DateText(date);
}

// ---- starting a resume ---------------------------------------------------------------------------------------------
bool HostCheckAgain(NC_STACK_ypaworld *yw, std::string *why)
{
    why->clear();
    if ( !s_chosen.on )
        return false;
    // the file again, whole: the very bytes chosen (the header, the records, the body), judged again against the
    // campaign, rules, progress and the mission's data as they are now; the load then uses these bytes, not the path
    CoopSave::Header h;
    CoopSave::Records rec;
    std::string now;
    int v = ReadBytes(s_chosen.path, &now) ? JudgeBytes(yw, s_chosen.h.level, now, &h, &rec) : (int)CoopSave::V_DAMAGED;
    if ( v == CoopSave::V_OK && now != s_chosen.bytes )
        v = CoopSave::V_DAMAGED;   // the file changed since it was chosen: chosen again, or not at all
    if ( v != CoopSave::V_OK )
    {
        *why = fmt::sprintf(Adv(Locale::ADV_SAVE_REFUSED), VerdictText(v));
        Log(fmt::sprintf("host: the resume of mission %d is refused before anything is taken down: %s", s_chosen.h.level,
                         CoopSave::VerdictName(v)));
        HostDrop("it can no longer be resumed");
        return false;
    }
    return true;
}

void HostStartResume(NC_STACK_ypaworld *yw, const std::vector<int> &seats)
{
    s_startAlone = true;
    s_loadsSave = true;
    s_loadFailed = false;
    s_starting = s_chosen;
    s_resumeSet.clear();
    std::string t;
    for ( int seat : seats )
    {
        const NetSeats::Binding b = g_netShared.table.BindingOf(seat);
        if ( g_netShared.table.MoveResume(seat) )
        {
            s_resumeSet.push_back(b);
            t += " " + g_netShared.table.slots[seat].name;
        }
    }
    g_netShared.SyncSeats();
    Log(fmt::sprintf("host: resumes mission %d from %s with%s", s_starting.h.level, s_starting.path, t.empty() ? " nobody (alone)" : t.c_str()));
    (void)yw;
}

void HostStartUndone(NC_STACK_ypaworld *yw)
{
    s_startAlone = s_loadsSave = false;
    s_loadFailed = true;
    ClearLoadFailed();   // (the same way back: the seats in the lobby again)
    (void)yw;
    Log("host: the resume's start was held: its guests are in the lobby again");
}

bool HostStartsAlone()
{
    return s_startAlone;
}

bool HostLoadsSave()
{
    return g_netShared.Host() && s_loadsSave;
}

bool HostLoad(NC_STACK_ypaworld *yw, yw_arg161 *arg)
{
    s_loadsSave = false;
    s_startAlone = false;
    bool ok = false;
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_RESUME_FAIL=1: the host's load of the saved game fails (everyone back in the lobby)
    if ( getenv("UA_TEST_RESUME_FAIL") )
        Log("test aid: the load of the saved game fails here");
    else
#endif
    {
        // the very bytes checked before GO (never the path again); the session's callsign is not the profile's (the 1998
        // user block reads the profile's callsign file into it)
        const std::string name = yw->_GameShell->netPlayerName;
        ok = yw->LoadGameText(s_starting.path, s_starting.bytes) != 0 && yw->_userRobo && yw->_levelInfo.LevelID == arg->lvlID;
        yw->_GameShell->netPlayerName = name;
        s_loadedStats = yw->_playersStats;   // the mission's player totals so far (the network start clears them)
        // the debriefing's faction totals so far (the level loader cleared them; the history the save carries is not scored
        // again): every seat's debriefing counts the whole mission
        if ( ok )
            for ( const CoopSave::Stats &t : s_starting.rec.stats )
            {
                World::TPlayerStatus &p = yw->_gameplayStats[t.owner];
                p.DestroyedUnits = t.v[0]; p.DestroyedByUser = t.v[1]; p.ElapsedTime = t.v[2]; p.SectorsTaked = t.v[3];
                p.Score = t.v[4]; p.Power = t.v[5]; p.Upgrades = t.v[6];
            }
    }
    if ( !ok )
    {
        s_loadFailed = true;   // before the level goes: the session is kept (src/coop_flow_net.h KeepsSession)
        if ( yw->_userRobo )
            yw->DeleteLevel();
        yw->_userRobo = NULL;
        yw->_userUnit = NULL;
        Log(fmt::sprintf("host: the saved game %s could NOT be loaded: everyone back to the lobby, the session stays", s_starting.path));
        return false;
    }
    s_enterPending = true;
    Log(fmt::sprintf("host: mission %d built from the saved game at mission time %u ms", arg->lvlID, (uint32_t)yw->_timeStamp));
    return true;
}

void HostAfterLoad(NC_STACK_ypaworld *yw)
{
    RestoreAfterLoad(yw, s_starting.rec);
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_RESUME_WEAK=<energy>: the shared station resumes with this energy (one hit from its end)
    if ( const char *w = getenv("UA_TEST_RESUME_WEAK") )
        if ( yw->_userRobo )
        {
            yw->_userRobo->_energy = std::max(1, atoi(w));
            s_testHitDue = true;
            Log(fmt::sprintf("test aid: the shared station resumes with %d energy; its last hit is due on the world's first "
                             "simulation step", yw->_userRobo->_energy));
        }
#endif
}

void HostAfterCounters(NC_STACK_ypaworld *yw)
{
    // the network start cleared the faction totals: the save's come back (the debriefing counts the whole mission)
    yw->_playersStats = s_loadedStats;
    std::string t;
    for ( int o = 1; o < 8; o++ )
        t += fmt::sprintf(" %d:%d/%d/%d", o, yw->_gameplayStats[o].DestroyedUnits, yw->_gameplayStats[o].SectorsTaked, yw->_gameplayStats[o].Score);
    Log(fmt::sprintf("host: the faction totals of the saved game are back for the debriefing (owner:destroyed/sectors/score):%s", t));
}

bool ResumeStarting()
{
    return g_netShared.Host() && s_enterPending;
}

bool LoadFailed()
{
    return s_loadFailed;
}

void ClearLoadFailed()
{
    if ( !s_loadFailed )
        return;
    s_loadFailed = false;
    // the resume's guests are lobby seats again (they never got a start)
    for ( const NetSeats::Binding &b : s_resumeSet )
    {
        const int seat = g_netShared.table.SeatOfBinding(b);
        if ( seat != NetSeats::kNone && g_netShared.table.Move(seat, NetSeats::LOBBY) )
            Log(fmt::sprintf("host: %s (seat %d) is back in the lobby", g_netShared.table.slots[seat].name, seat));
    }
    g_netShared.SyncSeats();
    s_resumeSet.clear();
}

void HostMissionStarted(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Host() )
        return;
    s_resumed = false;   // (set again below for a resume)
    if ( s_aloneFresh )
    {
        s_aloneFresh = false;
        Log(fmt::sprintf("host: mission %d started fresh, alone (friends may join it as always)", yw->_levelInfo.LevelID));
    }
    if ( !s_enterPending )
        return;
    s_enterPending = false;
    s_resumed = true;
    // the technology taken before the save, in the order taken: the join's journal (a guest's tables get the same upgrades)
    for ( const CoopSave::Tech &t : s_starting.rec.tech )
        JoinRunNet::NoteUpgrade(t.x, t.y, t.upgrade, t.owner);
    // the constructions: fresh build numbers of this start, the same on every seat (the joiners take them with the state)
    for ( const CoopSave::Build &b : s_starting.rec.builds )
        JoinRunNet::NoteStarted(b.x, b.y, b.building, b.owner, SharedPlay::NextBuildSeq(b.x, b.y));
    // the leg the station was flying
    bool flown = false;
    if ( s_starting.h.flying && StationFlightGame::Flies() )
        flown = StationFlightGame::ResumeLeg(yw, s_starting.h.tx, s_starting.h.tz);
    // the restored world waits until its ready group entered (the joins' own deadlines bound it; a seat that does not
    // make it is released with the reason and the others go on). It is held from here, the start itself: this very frame
    // is held (src/yw.cpp: a hold that came in the frame's messages takes the frame back before any unit, order, timer
    // or outcome check), so the world never runs a step before its ready group is in or released. The camera of a held
    // frame is placed by the world (yw_NetSharedHeldView), not by a unit's update.
    s_holdSet = s_resumeSet;
    if ( !s_holdSet.empty() )
    {
        CoopFlowNet::SetResumeHold(yw, true);
        Log(fmt::sprintf("host: the restored world is held from mission time %u ms (its start) until its ready group entered",
                         (uint32_t)yw->_timeStamp));
    }
    int entering = 0;
    for ( const NetSeats::Binding &b : s_resumeSet )
    {
        const int seat = g_netShared.table.SeatOfBinding(b);
        if ( seat == NetSeats::kNone )
            continue;
        JoinRunNet::HostResumeEnter(yw, seat);
        entering++;
    }
    s_resumeSet.clear();
    sub_4D0C24(yw, Adv(Locale::ADV_COMPUTER), fmt::sprintf(Adv(Locale::ADV_SAVE_RESUMED), yw->GetLevelName(s_starting.h.level)));
    Log(fmt::sprintf("host: mission %d resumed from the saved game in play at mission time %u ms: %d technology of the journal, %d "
                     "construction(s) numbered for this start, the flight's leg %s, %d guest(s) entering%s", s_starting.h.level,
                     (uint32_t)yw->_timeStamp, (int)s_starting.rec.tech.size(), (int)s_starting.rec.builds.size(),
                     s_starting.h.flying ? (flown ? "flown on" : "not flown on") : "none", entering,
                     entering ? " (the world is held until they are in)" : ""));
    HostDrop("its start was made");
#ifdef UA_TEST_HOOKS
    TestPrint(yw, "host after the resume");
#endif
}

#ifdef UA_TEST_HOOKS
// test aid UA_TEST_SAVE_AIM=<mission s> | save: once, in the first mission played here, at that mission time (or in the frame
// the save is taken, right before its capture, so the AI has no time to choose other targets) the shared station's
// first squad attacks an enemy station's gun (its first live mount) and its second squad an enemy vehicle, and the station's
// gun on mount 1 is left with half its energy (what the save must keep: targets by id, a damaged gun)
// test aid UA_TEST_SAVE_PROTECTED=<s>: at that second of a shared mission the host takes the mission's first technology
// sector not yet its own (as a conquest takes it: the technology, the guests told, the journal), finishes a building
// over it (UA_TEST_SAVE_PROTECTED_BUILDING, default 3); the first gate: TestGate
void TestProtected(NC_STACK_ypaworld *yw)
{
    static bool done = false;
    const char *v = getenv("UA_TEST_SAVE_PROTECTED");
    if ( done || !v || !yw->_isNetGameStarted || !yw->_userRobo || s_resumed || yw->_timeStamp < (uint32_t)std::max(0, atoi(v)) * 1000 )
        return;
    done = true;
    const uint8_t me = yw->_userRobo->_owner;
    for ( size_t i = 0; i < yw->_techUpgrades.size(); i++ )
    {
        cellArea &c = yw->_cells(yw->_techUpgrades[i].CellId);
        if ( c.owner == me || c.PurposeType != cellArea::PT_TECHUPGRADE )
            continue;
        yw->CellSetOwner(&c, me);
        const int gem = c.PurposeIndex;
        yw->yw_ActivateWunderstein(&c, gem);
        yw_NetSharedUpgrade(yw, c.CellId.x, c.CellId.y, gem);
        const char *b = getenv("UA_TEST_SAVE_PROTECTED_BUILDING");
        ypaworld_arg148 a;
        a.owner = me;
        a.blg_ID = b ? atoi(b) : 3;
        a.CellId = c.CellId;
        a.field_C = 1;
        a.field_18 = 0;
        const bool built = yw->ypaworld_func148(&a) != 0;
        Log(fmt::sprintf("test aid: technology sector %d,%d (gem %d) taken; building %d finished over it: %s (purpose %d, model %d)",
                         c.CellId.x, c.CellId.y, gem, a.blg_ID, built ? "yes" : "no", (int)c.PurposeType, (int)c.type_id));
        break;
    }
}

// ... the first gate: from that second on, until the save is resumed, its sector and key sectors are the host's every
// frame (enemies standing in them would take them back), so the game's own gate check opens it and it is open at the save
void TestGate(NC_STACK_ypaworld *yw)
{
    static bool said = false, open = false;
    const char *v = getenv("UA_TEST_SAVE_PROTECTED");
    if ( !v || !yw->_isNetGameStarted || !yw->_userRobo || s_resumed || yw->_levelInfo.Gates.empty() ||
         yw->_timeStamp < (uint32_t)std::max(0, atoi(v)) * 1000 )
        return;
    const uint8_t me = yw->_userRobo->_owner;
    TMapGate &g = yw->_levelInfo.Gates[0];
    if ( g.PCell && g.PCell->owner != me )
        yw->CellSetOwner(g.PCell, me);
    for ( TMapKeySector &k : g.KeySectors )
        if ( k.PCell && k.PCell->owner != me )
            yw->CellSetOwner(k.PCell, me);
    if ( !said )
    {
        said = true;
        Log(fmt::sprintf("test aid: gate 0 at %d,%d and its %d key sector(s) are the host's until the save (the gate check opens it)",
                         g.CellId.x, g.CellId.y, (int)g.KeySectors.size()));
    }
    if ( !open && g.PCell && g.PCell->PurposeType == cellArea::PT_GATEOPENED )
    {
        open = true;
        Log(fmt::sprintf("test aid: gate 0 is open at mission time %u ms (model %d)", (uint32_t)yw->_timeStamp, (int)g.PCell->type_id));
    }
}

void TestAim(NC_STACK_ypaworld *yw, bool atSave)
{
    static bool done = false;
    const char *v = getenv("UA_TEST_SAVE_AIM");
    if ( done || !v || !yw->_isNetGameStarted || !g_netShared.loaded )
        return;
    if ( strcmp(v, "save") == 0 ? !atSave : (int)(yw->_timeStamp / 1000) < atoi(v) )
        return;
    NC_STACK_yparobo *mine = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !mine )
        return;
    done = true;
    std::vector<NC_STACK_ypabact *> squads;
    for ( NC_STACK_ypabact *c : mine->_kidList )
        if ( c->_bact_type != BACT_TYPES_GUN && Alive(c) )
            squads.push_back(c);
    NC_STACK_ypabact *gun = nullptr, *vehicle = nullptr;
    for ( NC_STACK_ypabact *st : yw->_unitsList )
    {
        NC_STACK_yparobo *r = st->_bact_type == BACT_TYPES_ROBO ? dynamic_cast<NC_STACK_yparobo *>(st) : nullptr;
        if ( !r || r->_owner == mine->_owner || !Alive(r) )
            continue;
        for ( const auto &m : r->GetGuns() )
            if ( !gun && Alive(m.gun_obj) )
                gun = m.gun_obj;
        for ( NC_STACK_ypabact *c : r->_kidList )
            if ( !vehicle && c->_bact_type != BACT_TYPES_GUN && Alive(c) )
                vehicle = c;
    }
    auto aim = [](NC_STACK_ypabact *u, NC_STACK_ypabact *t) {
        setTarget_msg a;
        a.tgt_type = BACT_TGT_TYPE_UNIT_IND;
        a.priority = 0;
        a.tgt.pbact = t;
        u->SetTarget(&a);
    };
    if ( squads.size() >= 1 && gun )
        aim(squads[0], gun);
    if ( squads.size() >= 2 && vehicle )
        aim(squads[1], vehicle);
    NC_STACK_ypabact *g1 = mine->GetGuns().size() > 1 ? mine->GetGuns()[1].gun_obj : nullptr;
    if ( g1 )
        g1->_energy = std::max(1, g1->_energy_max / 2);
    printf("[SAVE-TEST] host: aimed: squad %08x at the gun %08x (mount of station %08x), squad %08x at the vehicle %08x; the station's gun "
           "%08x on mount 1 left with %d of %d energy\n", squads.size() >= 1 ? squads[0]->_gid : 0u, gun ? gun->_gid : 0u,
           gun && gun->_parent ? gun->_parent->_gid : 0u, squads.size() >= 2 ? squads[1]->_gid : 0u, vehicle ? vehicle->_gid : 0u,
           g1 ? g1->_gid : 0u, g1 ? g1->_energy : 0, g1 ? g1->_energy_max : 0);
    fflush(stdout);
}
#endif

#ifdef UA_TEST_HOOKS
// UA_TEST_RESUME_WEAK: the world's simulation step (src/yw.cpp, before the units run): the hit that was due since the load
void TestStep(NC_STACK_ypaworld *yw)
{
    if ( !s_testHitDue )
        return;
    s_testHitDue = false;
    if ( !yw->_userRobo || !Alive(yw->_userRobo) )
        return;
    Log(fmt::sprintf("test aid: the world's first simulation step at mission time %u ms: the shared station's last hit (%d energy)",
                     (uint32_t)yw->_timeStamp, yw->_userRobo->_energy));
    bact_arg84 a;
    a.energy = -(yw->_userRobo->_energy + 1000);
    a.unit = NULL;
    yw->_userRobo->ModifyEnergy(&a);
}
#endif

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Host() )
        return;
#ifdef UA_TEST_HOOKS
    TestAim(yw);
    TestProtected(yw);
    TestGate(yw);
#endif
    if ( s_saveAsked )
        TakeSave(yw);
    SaveFinished(yw);
    // the resume's hold (on from the start, HostMissionStarted): off once no seat of its ready group is still entering
    // (in play, or released with its reason)
    if ( CoopFlowNet::ResumeHeld() )
    {
        int entering = 0;
        for ( const NetSeats::Binding &b : s_holdSet )
        {
            const int seat = g_netShared.table.SeatOfBinding(b);
            if ( seat != NetSeats::kNone && g_netShared.table.slots[seat].provisional )
                entering++;
        }
        if ( !entering )
        {
            Log(fmt::sprintf("host: every player of the resume is in play (%d of the ready group): the restored world goes on",
                             (int)s_holdSet.size()));
            s_holdSet.clear();
            CoopFlowNet::SetResumeHold(yw, false);
        }
    }
}

void NoteResumed(NC_STACK_ypaworld *yw, const NetSeats::Binding &b)
{
    uint8_t note[kNoteBytes];
    PutNote(note, NOTE_RESUMED, s_starting.h.time);
    CoopControl::SendToBinding(yw, b, CK_SAVE_NOTE, note, sizeof(note), true);
}

void HostTellLoadFailed(NC_STACK_ypaworld *yw)
{
    uint8_t note[kNoteBytes];
    PutNote(note, NOTE_LOAD_FAILED, 0);
    const int n = CoopControl::SendToGuests(yw, CK_SAVE_NOTE, note, sizeof(note), true);
    Log(fmt::sprintf("host: %d guest(s) told the saved game could not be loaded", n));
}

void HostAloneFresh()
{
    s_aloneFresh = true;
    s_startAlone = false;
}

bool AloneStarting()
{
    return g_netShared.Host() && (s_enterPending || s_aloneFresh);
}

void GuestStartAccepted()
{
    s_guestResumed = false;
}

bool ResumedShown()
{
    return g_netShared.Host() ? s_resumed : s_guestResumed;
}

void MissionStopped(NC_STACK_ypaworld *yw)
{
    (void)yw;
    s_enterPending = false;
    s_holdSet.clear();
    // (s_resumed stays for the debriefing: the next start clears it)
}

bool ResumedMission()
{
    return s_resumed;
}

// ---- a guest -----------------------------------------------------------------------------------------------------
CoopSave::Offer GuestOffer()
{
    // nothing while a newer manifest of the host's is on its way (the offer it replaces may be gone with it)
    if ( !g_netShared.Guest() || !CoopManifestNet::GuestHeldId() || CoopManifestNet::GuestNewerAnnounced() )
        return CoopSave::Offer();
    return CoopManifestNet::GuestHeld().resume;
}

std::string PanelLine(NC_STACK_ypaworld *yw)
{
    CoopSave::Offer o = g_netShared.Host() ? HostOffer() : GuestOffer();
    if ( !o.id )
        return std::string();
    std::string l = fmt::sprintf(Adv(Locale::ADV_SAVE_MAP_LINE), EntryText(yw, o.level, o.date));
    if ( g_netShared.Host() )
        l += "  " + Adv(Locale::ADV_SAVE_MAP_HINT);
    return l;
}

// ---- single player -----------------------------------------------------------------------------------------------
bool SingleMayLoad(const std::string &path)
{
    std::string head;
    FSMgr::FileHandle *f = uaOpenFileAlloc(path, "rb");
    if ( f )
    {
        char b[4096];   // (the header line and the first co-op records)
        const size_t n = f->read(b, sizeof(b));
        head.assign(b, n);
        delete f;
    }
    if ( CoopSave::CheckForSingle(head) == CoopSave::V_OK )
        return true;
    Log(fmt::sprintf("%s is a saved co-op game: refused in single player", path));
    return false;
}

std::string RefusedSingleText()
{
    return VerdictText(CoopSave::V_COOP_IN_SINGLE);
}

} // namespace CoopSaveNet
