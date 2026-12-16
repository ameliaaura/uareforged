// The look switch's mission snapshot (src/look_switch.h, namespace LookSnapshot): the game's own save
// written in snapshot mode (SaveLookSnapshot: no profile file touched, every write checked, end marker)
// plus a sidecar with what the 1998 save format does not keep (LookLogic::Ext): missiles in flight with
// their live flight state, every unit's weapon timing, buildings under construction, the host stations'
// energy-reload reading. Units are named by keys that survive the reload (LookLogic, "u<ident>" /
// "g<station>.<slot>") and bound back only when a key maps to exactly one unit of the same owner and kind.
// The checked bytes stay in memory as the checkpoint until the caller drops it, so a reload never depends
// on the files surviving on disk; if no look loads, a recovery copy is kept (ENV/look_recovery_*).

#include "look_switch.h"

#include <SDL2/SDL.h>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#endif

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "yparobo.h"
#include "ypagun.h"
#include "ypamissile.h"
#include "gfxsettings.h"
#include "save_safety.h"
#include "look_logic.h"
#include "env.h"
#include "utils.h"
#include "log.h"

namespace LookSnapshot
{

namespace
{

bool s_held = false;
int s_level = 0;
std::string s_sgm, s_lex;
std::string s_sgmBytes, s_lexBytes;   // the checked checkpoint (kept until Drop)
LookLogic::Ext s_ext;
LookLogic::WorldState s_before;
bool s_cleaned = false;
std::string s_step;                   // which step is running (fault knob UA_LOOK_FAULT)
std::string s_recovery;               // where the last recovery copy went
int s_unresolved = 0;                 // last reload: missiles whose launcher could not be bound
int s_restoreIssues = 0;              // last reload: missiles not restored + unit timings without their unit

int Pid()
{
#ifdef _WIN32
    return (int)GetCurrentProcessId();
#else
    return (int)getpid();
#endif
}

// 1 alive, 0 gone, -1 unknown (then nothing is deleted)
int PidAlive(int pid)
{
#ifdef _WIN32
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if ( !h )
        return GetLastError() == ERROR_INVALID_PARAMETER ? 0 : -1;
    DWORD code = 0;
    const bool ok = GetExitCodeProcess(h, &code) != 0;
    CloseHandle(h);
    return ok ? (code == STILL_ACTIVE ? 1 : 0) : -1;
#else
    if ( kill((pid_t)pid, 0) == 0 )
        return 1;
    return errno == ESRCH ? 0 : -1;
#endif
}

// snapshots left behind by a crash: exactly ENV/look_<pid>.sgm|.lex of a process that is certainly gone
void CleanStale()
{
    if ( s_cleaned )
        return;
    s_cleaned = true;
    FSMgr::DirIter dir = uaOpenDir("env:");
    if ( !dir )
        return;
    std::vector<std::string> gone;
    FSMgr::iNode *n;
    while ( dir.getNext(&n) )
    {
        if ( n->getType() != FSMgr::iNode::NTYPE_FILE )
            continue;
        const std::string name = n->getName();
        int pid = 0;
        char ext[8] = "";
        if ( sscanf(name.c_str(), "look_%d.%3s", &pid, ext) != 2 || pid <= 0 || pid == Pid() )
            continue;
        const std::string lower = fmt::sprintf("look_%d.%s", pid, ext);
        if ( StriCmp(name, lower) || (StriCmp(ext, "sgm") && StriCmp(ext, "lex")) ) // exact names only (no .bak etc.)
            continue;
        if ( PidAlive(pid) == 0 )
            gone.push_back(name);
    }
    for (const std::string &g : gone)
    {
        uaDeleteFile("env:" + g);
        printf("look switch: removed a stale snapshot %s\n", g.c_str());
    }
}

bool ReadAll(const std::string &vpath, std::string *out)
{
    out->clear();
    FSMgr::FileHandle f = uaOpenFile(vpath, "rb");
    if ( !f.OK() )
        return false;
    char buf[8192];
    size_t n;
    while ( (n = f.read(buf, sizeof(buf))) > 0 )
    {
        out->append(buf, n);
        if ( out->size() > (64u << 20) )
            return false;
    }
    return true;
}

bool WriteAll(const std::string &vpath, const std::string &data)
{
    FSMgr::FileHandle *f = uaOpenFileAlloc(vpath, "wb");
    bool ok = f && f->OK() && f->write(data.data(), data.size()) == data.size();
    ok = (f && f->CloseChecked()) && ok;
    delete f;
    return ok;
}

bool Fault(const char *step, bool both)
{
    static std::string fault = getenv("UA_LOOK_FAULT") ? getenv("UA_LOOK_FAULT") : "";
    if ( fault.empty() )
        return false;
    const std::string want = std::string(step) + (both ? ":both" : "");
    return fault == want || (!both && fault == std::string(step) + ":both");
}

template <typename F> void EachUnit(NC_STACK_ypaworld *yw, F f)
{
    for (NC_STACK_ypabact *st : yw->_unitsList)
    {
        f(st, 0);
        for (NC_STACK_ypabact *c : st->_kidList)
        {
            f(c, 1);
            for (NC_STACK_ypabact *s : c->_kidList)
                f(s, 2);
        }
    }
}

int RoboGunSlot(NC_STACK_ypabact *b)
{
    if ( b->_bact_type != BACT_TYPES_GUN )
        return -1;
    NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(b);
    NC_STACK_yparobo *st = dynamic_cast<NC_STACK_yparobo *>(b->_host_station);
    if ( !g || !g->IsRoboGun() || !st )
        return -1;
    for (size_t i = 0; i < st->_roboGuns.size(); i++)
        if ( st->_roboGuns[i].gun_obj == b )
            return (int)i;
    return -1;
}

// the key that survives the reload: a saved unit keeps its ident; a station's own gun is regenerated with a new
// id, so it is named by its station's ident and its slot
std::string Key(NC_STACK_ypabact *b)
{
    if ( !b )
        return "-";
    const int slot = RoboGunSlot(b);
    if ( slot >= 0 )
        return fmt::sprintf("g%u.%d", (unsigned)b->_host_station->_gid, slot);
    return fmt::sprintf("u%u", (unsigned)b->_gid);
}

struct KeyMap
{
    std::map<std::string, NC_STACK_ypabact *> map;
    std::set<std::string> ambiguous;

    explicit KeyMap(NC_STACK_ypaworld *yw)
    {
        EachUnit(yw, [&](NC_STACK_ypabact *b, int) {
            const std::string k = Key(b);
            if ( map.count(k) )
                ambiguous.insert(k);
            else
                map[k] = b;
        });
    }
    // exactly one unit with that key, of the same owner and kind; else nothing
    NC_STACK_ypabact *Find(const std::string &k, int owner, int type) const
    {
        if ( k == "-" || ambiguous.count(k) )
            return nullptr;
        auto it = map.find(k);
        if ( it == map.end() || it->second->_owner != owner || it->second->_bact_type != type )
            return nullptr;
        return it->second;
    }
};

LookLogic::ExtUnit Timing(NC_STACK_ypabact *b)
{
    LookLogic::ExtUnit u;
    u.key = Key(b);
    u.owner = b->_owner;
    u.type = b->_bact_type;
    u.weaponAge = b->_weapon_time ? b->_clock - b->_weapon_time : LookLogic::kNeverFired;
    u.mgunAge = b->_clock - b->_mgun_time;
    u.salve = b->_salve_counter;
    if ( NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(b) )
    {
        u.gunFire = g->_gunFireCount;
        u.gunDownAge = b->_clock - g->_gunDownTime;
    }
    return u;
}

void ApplyTiming(NC_STACK_ypabact *b, const LookLogic::ExtUnit &u)
{
    if ( u.weaponAge == LookLogic::kNeverFired )
        b->_weapon_time = 0;
    else
    {
        b->_weapon_time = b->_clock - u.weaponAge;
        if ( b->_weapon_time == 0 )
            b->_weapon_time = 1; // 0 means "never fired": 1 ms later instead, never earlier
    }
    b->_mgun_time = b->_clock - u.mgunAge;
    b->_salve_counter = u.salve;
    if ( NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(b) )
    {
        g->_gunFireCount = u.gunFire;
        g->_gunDownTime = b->_clock - u.gunDownAge;
    }
}

LookLogic::ExtMissile MissileOf(NC_STACK_ypamissile *m, NC_STACK_ypabact *holder)
{
    LookLogic::ExtMissile x;
    x.weapon = m->_vehicleID;
    x.launcher = Key(holder); // the game keeps a missile's emitter = the unit carrying it (ypabact.cpp, launcher death)
    x.launcherOwner = holder->_owner;
    x.launcherType = holder->_bact_type;
    if ( m->GetLauncherBact() != holder )
        printf("look switch: note: missile w%d carried by %s, emitter %s\n", x.weapon, x.launcher.c_str(), Key(m->GetLauncherBact()).c_str());
    x.owner = m->_owner;
    x.pos[0] = m->_position.x; x.pos[1] = m->_position.y; x.pos[2] = m->_position.z;
    x.dir[0] = m->_fly_dir.x; x.dir[1] = m->_fly_dir.y; x.dir[2] = m->_fly_dir.z;
    x.speed = m->_fly_dir_length;
    const mat3x3 &r = m->_rotation;
    const float rot[9] = {(float)r.m00, (float)r.m01, (float)r.m02, (float)r.m10, (float)r.m11, (float)r.m12,
                          (float)r.m20, (float)r.m21, (float)r.m22};
    std::copy(rot, rot + 9, x.rot);
    x.energy = m->_energy;
    x.life = m->GetLifeTime();
    x.drive = m->GetDriveTime();
    x.delay = m->GetDelay();
    x.flags = m->GetFlagsRaw();
    x.startHeight = m->GetStartHeight();
    x.type = m->GetMissileType();
    x.drag = m->_airconst;
    x.dragStatic = m->_airconst_static;
    x.tgtType = m->_primTtype;
    if ( m->_primTtype == BACT_TGT_TYPE_UNIT && m->_primT.pbact )
    {
        x.tgt = Key(m->_primT.pbact);
        x.tgtOwner = m->_primT.pbact->_owner;
        x.tgtBactType = m->_primT.pbact->_bact_type;
    }
    x.tgtPos[0] = m->_primTpos.x; x.tgtPos[1] = m->_primTpos.y; x.tgtPos[2] = m->_primTpos.z;
    x.tgtDir[0] = m->_target_dir.x; x.tgtDir[1] = m->_target_dir.y; x.tgtDir[2] = m->_target_dir.z;
    return x;
}

template <typename F> void EachMissile(NC_STACK_ypaworld *yw, F f)
{
    EachUnit(yw, [&](NC_STACK_ypabact *b, int) { // every launcher, a station's own guns too
        for (NC_STACK_ypamissile *m : b->_missiles_list)
            if ( m->_status != BACT_STATUS_DEAD ) // exploding: its hit has been dealt already, the rest is a picture
                f(m, b);
    });
}

LookLogic::Ext BuildExt(NC_STACK_ypaworld *yw)
{
    LookLogic::Ext e;
    e.level = yw->_levelInfo.LevelID;
    for (const auto &kv : yw->_inBuildProcess)
    {
        const NC_STACK_ypaworld::TConstructInfo &c = kv.second;
        LookLogic::ExtBuild b;
        b.x = c.CellID.x;
        b.y = c.CellID.y;
        b.time = c.Time;
        b.endTime = c.EndTime;
        b.owner = c.Owner;
        b.buildId = c.BuildID;
        e.builds.push_back(b);
    }
    for (NC_STACK_ypabact *st : yw->_unitsList)
        if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(st) )
        {
            LookLogic::ExtRobo x;
            x.ident = (int)r->_gid;
            x.reloadPS = r->_roboEnergyReloadPS;
            e.robos.push_back(x);
        }
    EachUnit(yw, [&](NC_STACK_ypabact *b, int) { e.units.push_back(Timing(b)); });
    EachMissile(yw, [&](NC_STACK_ypamissile *m, NC_STACK_ypabact *h) { e.missiles.push_back(MissileOf(m, h)); });
    return e;
}

bool ApplyExt(NC_STACK_ypaworld *yw, const LookLogic::Ext &e)
{
    const KeyMap keys(yw);
    for (const LookLogic::ExtBuild &b : e.builds)
    {
        if ( b.x < 0 || b.y < 0 || b.x >= yw->_mapSize.x || b.y >= yw->_mapSize.y )
            continue;
        cellArea &cell = yw->_cells((uint32_t)b.x, (uint32_t)b.y);
        NC_STACK_ypaworld::TConstructInfo &c = yw->_inBuildProcess[cell.Id];
        c.CellID = Common::Point(b.x, b.y);
        c.Time = b.time;
        c.EndTime = b.endTime;
        c.Owner = b.owner;
        c.BuildID = (uint8_t)b.buildId;
        cell.PurposeType = cellArea::PT_CONSTRUCTING;
    }
    for (const LookLogic::ExtRobo &x : e.robos)
    {
        auto it = keys.map.find(fmt::sprintf("u%u", (unsigned)x.ident));
        if ( it != keys.map.end() && !keys.ambiguous.count(it->first) )
            if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(it->second) )
                r->_roboEnergyReloadPS = x.reloadPS;
    }
    int timingMissed = 0;
    for (const LookLogic::ExtUnit &u : e.units)
    {
        if ( NC_STACK_ypabact *b = keys.Find(u.key, u.owner, u.type) )
            ApplyTiming(b, u);
        else
            timingMissed++;
    }
    s_unresolved = 0;
    int unguided = 0;
    for (const LookLogic::ExtMissile &x : e.missiles)
    {
        NC_STACK_ypabact *launcher = keys.Find(x.launcher, x.launcherOwner, x.launcherType);
        if ( !launcher )
        {
            // never another unit or host: the shot cannot be given back without a wrong owner / collision rules
            s_unresolved++;
            printf("look switch: missile w%d: launcher %s not found unambiguously; not restored\n", x.weapon, x.launcher.c_str());
            continue;
        }
        ypaworld_arg146 a;
        a.vehicle_id = x.weapon;
        a.pos = vec3d(x.pos[0], x.pos[1], x.pos[2]);
        NC_STACK_ypamissile *w = yw->ypaworld_func147(&a);
        if ( !w )
        {
            s_unresolved++;
            continue;
        }
        w->SetLauncherBact(launcher);
        w->_owner = x.owner;
        w->_host_station = launcher->_host_station;
        w->_kidRef.Detach();
        w->_parent = NULL;
        launcher->_missiles_list.push_back(w);
        w->_fly_dir = vec3d(x.dir[0], x.dir[1], x.dir[2]);
        w->_fly_dir_length = x.speed;
        w->_rotation = mat3x3(x.rot[0], x.rot[1], x.rot[2], x.rot[3], x.rot[4], x.rot[5], x.rot[6], x.rot[7], x.rot[8]);
        w->_energy = x.energy;
        w->SetLifeTime(x.life);
        w->SetDriveTime(x.drive);
        w->SetDelay(x.delay);
        w->SetFlagsRaw(x.flags);
        w->SetStartHeight(x.startHeight);
        // the live flight state, not the prototype's: burnt out = bomb with drag 10, impacted = internal
        w->SetMissileType(x.type);
        w->_airconst = x.drag;
        w->_airconst_static = x.dragStatic;
        if ( x.tgtType == BACT_TGT_TYPE_UNIT || x.tgtType == BACT_TGT_TYPE_CELL )
        {
            setTarget_msg t;
            t.priority = 0;
            t.tgt_type = (uint8_t)x.tgtType;
            t.tgt_pos = vec3d(x.tgtPos[0], x.tgtPos[1], x.tgtPos[2]);
            t.tgt.pbact = nullptr;
            if ( x.tgtType == BACT_TGT_TYPE_UNIT )
            {
                t.tgt.pbact = keys.Find(x.tgt, x.tgtOwner, x.tgtBactType);
                if ( !t.tgt.pbact )
                {
                    t.tgt_type = BACT_TGT_TYPE_NONE; // not bound to a wrong unit: flies on unguided
                    unguided++;
                    printf("look switch: missile w%d: target %s not found unambiguously; flies on unguided\n", x.weapon, x.tgt.c_str());
                }
            }
            w->SetTarget(&t);
            if ( x.tgtType == BACT_TGT_TYPE_CELL )
                w->_primTpos.y = x.tgtPos[1];
        }
        else
        {
            w->_primTtype = x.tgtType;
            w->_primTpos = vec3d(x.tgtPos[0], x.tgtPos[1], x.tgtPos[2]);
        }
        w->_target_dir = vec3d(x.tgtDir[0], x.tgtDir[1], x.tgtDir[2]); // the heading flight uses while unguided
    }
    s_restoreIssues = s_unresolved + timingMissed;
    if ( s_unresolved || unguided || timingMissed )
        printf("look switch: restore: %d missiles not restored, %d unguided, %d unit timings without their unit\n", s_unresolved,
               unguided, timingMissed);
    return true;
}

// the disk copy is the checked one; else write it again from the checkpoint bytes
bool EnsureFiles(LookLogic::Ext *ext)
{
    std::string sgm, lex;
    if ( ReadAll(s_sgm, &sgm) && ReadAll(s_lex, &lex) && sgm == s_sgmBytes && lex == s_lexBytes &&
         LookLogic::ParseExt(lex, ext) )
        return true;
    printf("look switch: snapshot files changed or gone on disk; writing them again from the checkpoint\n");
    if ( !WriteAll(s_sgm, s_sgmBytes) || !WriteAll(s_lex, s_lexBytes) )
        return false;
    return ReadAll(s_sgm, &sgm) && ReadAll(s_lex, &lex) && sgm == s_sgmBytes && lex == s_lexBytes && LookLogic::ParseExt(lex, ext);
}

// no look loaded: the checkpoint is kept for a retry as ENV/look_recovery_<level>_<n>.sgm|.lex (never cleaned)
void KeepRecovery()
{
    s_recovery.clear();
    for (int n = 1; n < 100 && s_recovery.empty(); n++)
    {
        const std::string base = fmt::sprintf("env:look_recovery_%d_%d", s_level, n);
        if ( uaFileExist(base + ".sgm") )
            continue;
        if ( WriteAll(base + ".sgm", s_sgmBytes) && WriteAll(base + ".lex", s_lexBytes) )
            s_recovery = fmt::sprintf("ENV/look_recovery_%d_%d.sgm", s_level, n);
        else
            break;
    }
    printf("look switch: no look could be loaded; recovery checkpoint %s\n",
           s_recovery.empty() ? "COULD NOT BE WRITTEN (the snapshot files are left in ENV)" : s_recovery.c_str());
    if ( s_recovery.empty() )
        s_sgm.clear(); // keep look_<pid>.* on disk: Drop must not delete them
}

} // namespace

LookLogic::WorldState Collect(NC_STACK_ypaworld *yw)
{
    LookLogic::WorldState s;
    EachUnit(yw, [&](NC_STACK_ypabact *b, int depth) {
        // what the reload brings back: living host stations, every squad member, a station's own guns
        if ( depth == 0 && b->_status == BACT_STATUS_DEAD )
            return;
        LookLogic::StateUnit u;
        u.key = Key(b);
        u.owner = b->_owner;
        u.status = b->_status;
        u.energy = b->_energy;
        u.pos[0] = b->_position.x;
        // a station's height is its own (saved separately); its guns' height follows it every frame
        u.pos[1] = (depth == 0 || RoboGunSlot(b) >= 0) ? 0.0f : (float)b->_position.y;
        u.pos[2] = b->_position.z;
        u.timing = Timing(b);
        s.units.push_back(u);
    });
    EachMissile(yw, [&](NC_STACK_ypamissile *m, NC_STACK_ypabact *h) { s.missiles.push_back(MissileOf(m, h)); });
    s.builds = BuildExt(yw).builds;
    for (int y = 0; y < yw->_mapSize.y; y++)
        for (int x = 0; x < yw->_mapSize.x; x++)
            s.cellOwners.push_back(yw->_cells((uint32_t)x, (uint32_t)y).owner);
    return s;
}

void SetStep(const char *step)
{
    s_step = step ? step : "";
}

const std::string &RecoveryName()
{
    return s_recovery;
}

bool Take(NC_STACK_ypaworld *yw)
{
    Drop();
    CleanStale();
    s_level = yw->_levelInfo.LevelID;
    s_sgm = fmt::sprintf("env:look_%d.sgm", Pid());
    s_lex = fmt::sprintf("env:look_%d.lex", Pid());
    s_before = Collect(yw);
    bool ok = yw->SaveLookSnapshot(s_sgm) && !Fault("take", false);
    s_ext = BuildExt(yw);
    const std::string lexText = LookLogic::SerializeExt(s_ext);
    ok = ok && WriteAll(s_lex, lexText);
    // UA_LOOK_TRUNCATE=1 (regression runs only): cut the written snapshot in half, as a full disk would, to show
    // the read-back check refuses it and the running mission is never torn down. Inert unless set.
    if ( ok && getenv("UA_LOOK_TRUNCATE") )
    {
        std::string text;
        if ( ReadAll(s_sgm, &text) )
        {
            WriteAll(s_sgm, text.substr(0, text.size() / 2));
            printf("look switch: dev aid UA_LOOK_TRUNCATE: snapshot cut to %zu of %zu bytes\n", text.size() / 2, text.size());
        }
    }
    LookLogic::Ext check;
    if ( ok )
        ok = ReadAll(s_sgm, &s_sgmBytes) && LookLogic::SnapshotTextValid(s_sgmBytes, s_level) && ReadAll(s_lex, &s_lexBytes) &&
             s_lexBytes == lexText && LookLogic::ParseExt(s_lexBytes, &check) && check.level == s_level;
    if ( !ok )
    {
        uaDeleteFile(s_sgm);
        uaDeleteFile(s_lex);
        s_sgmBytes.clear();
        s_lexBytes.clear();
        printf("look switch: snapshot could not be written or read back; the mission goes on unchanged\n");
        return false;
    }
    s_held = true;
    std::string detail;
    for (const LookLogic::ExtMissile &m : s_ext.missiles)
        detail += fmt::sprintf(" missile w%d %s life %d ms type %d;", m.weapon, m.launcher.c_str(), m.life, m.type);
    for (const LookLogic::ExtBuild &b : s_ext.builds)
        detail += fmt::sprintf(" construction %d,%d %d of %d ms;", b.x, b.y, b.time, b.endTime);
    printf("look switch: snapshot of level %d: %d units, %d missiles, %d constructions;%s\n", s_level, (int)s_before.units.size(),
           (int)s_ext.missiles.size(), (int)s_ext.builds.size(), detail.c_str());
    if ( getenv("UA_LOOK_VERBOSE") )
    {
        for (const LookLogic::ExtMissile &m : s_before.missiles)
            printf("look switch: world before: missile %s\n", LookLogic::DescribeMissile(m).c_str());
        for (const LookLogic::StateUnit &u : s_before.units)
            if ( u.timing.weaponAge != LookLogic::kNeverFired || u.timing.gunFire || u.timing.salve )
                printf("look switch: world before: unit %s\n", LookLogic::DescribeTiming(u.timing).c_str());
    }
    return true;
}

bool Held()
{
    return s_held;
}

void Abandon(NC_STACK_ypaworld *yw)
{
    KeepRecovery();
    yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
}

bool FaultKnob(const char *step)
{
    return Fault(step, false);
}

Result Reload(NC_STACK_ypaworld *yw, int peek, int fallbackPeek)
{
    if ( !s_held )
        return NOCHANGE;
    // UA_LOOK_FAULT=lostfile (regression runs only): the snapshot files vanish before the second compare reload
    if ( s_step == "swap2" && Fault("lostfile", false) )
    {
        uaDeleteFile(s_sgm);
        uaDeleteFile(s_lex);
        printf("look switch: fault knob: snapshot files deleted before %s\n", s_step.c_str());
    }
    LookLogic::Ext ext;
    if ( !EnsureFiles(&ext) ) // never tear down without a checked snapshot on disk
    {
        printf("look switch: snapshot could not be put back on disk; the mission goes on unchanged\n");
        return NOCHANGE;
    }
    const uint32_t t0 = SDL_GetTicks();
    const int attempts[2] = {peek, fallbackPeek};
    for (int i = 0; i < 2; i++)
    {
        GfxSettings::SetLookPeek(attempts[i]);
        LookSwitch::NoteReload();
        yw->DeleteLevel();
        const bool faulted = !s_step.empty() && Fault(s_step.c_str(), i == 1); // UA_LOOK_FAULT=<step>[:both]
        bool ok = false;
        if ( faulted )
            printf("look switch: fault knob: load %d of %s fails\n", i + 1, s_step.c_str());
        else
        {
            yw->_loadLookSnapshot = true; // a missing file is an error here, not an empty success
            ok = yw->LoadGame(s_sgm) != 0 && yw->_levelInfo.LevelID == s_level;
            yw->_loadLookSnapshot = false;
        }
        if ( ok )
            ok = getenv("UA_LOOK_NOEXT") ? true : ApplyExt(yw, ext); // UA_LOOK_NOEXT: without the side file, regression runs only
        LookReloadHousekeeping();
        if ( ok )
        {
            const LookLogic::WorldState after = Collect(yw);
            const std::string diff = LookLogic::CompareStates(s_before, after, 0.011f);
            printf("look switch: level %d reloaded in %s in %u ms%s; round trip %s\n", s_level,
                   GfxSettings::PresetKey(GfxSettings::LookPreset()), SDL_GetTicks() - t0,
                   i ? " (second attempt)" : "",
                   diff.empty() ? "identical (units + weapon timing, missiles + flight state, constructions, sectors)"
                                : ("DIFFERS: " + diff).c_str());
            if ( getenv("UA_LOOK_VERBOSE") )
            {
                for (const LookLogic::ExtMissile &m : after.missiles)
                    printf("look switch: world after: missile %s\n", LookLogic::DescribeMissile(m).c_str());
                for (const LookLogic::StateUnit &u : after.units)
                    if ( u.timing.weaponAge != LookLogic::kNeverFired || u.timing.gunFire || u.timing.salve )
                        printf("look switch: world after: unit %s\n", LookLogic::DescribeTiming(u.timing).c_str());
            }
            return i == 0 ? TARGET : RECOVERED;
        }
        printf("look switch: reload in %s failed\n", GfxSettings::PresetKey(attempts[i]));
    }
    KeepRecovery();
    LookSwitch::ReloadFailed();
    yw->_levelInfo.State = TLevelInfo::STATE_ABORTED; // as a failed Load does: back to the menu
    return FAILED;
}

namespace
{
const char *kResumeSgm = "env:look_resume.sgm";
const char *kResumeLex = "env:look_resume.lex";
const char *kResumeTxt = "env:look_resume.txt";
const char *kResumeTry = "env:look_resume.try";   // a start is loading it: there at the next start = that start died
int s_resumeState = 0;                // 0 not checked, 1 pending, 2 none
LookLogic::ResumeInfo s_resume;
std::string s_resumeLexBytes;

void DeleteResume()
{
    uaDeleteFile(kResumeSgm);
    uaDeleteFile(kResumeLex);
    uaDeleteFile(kResumeTxt);
    uaDeleteFile(kResumeTry);
}

// the kept mission could not be brought back: a copy stays as ENV/look_recovery_resume_<n>.sgm|.lex|.txt (never
// cleaned up; a player or a helper can load it), the automatic files go
// the saving-failed notice (menu and mission) for a file in ENV that could not be written
void NoteEnvFailure(const std::string &what)
{
    SaveSafety::NoteFailure(what, SDL_GetTicks());
}

// returns false when a copy was needed and could not be written: then nothing is removed (the kept mission and the
// attempt marker stay, so no start loads it automatically; a later start tries the copy again)
bool KeepResumeRecovery(const char *why)
{
    std::string sgm, lex, txt;
    std::string kept;
    if ( ReadAll(kResumeSgm, &sgm) && !sgm.empty() )
    {
        ReadAll(kResumeLex, &lex);
        ReadAll(kResumeTxt, &txt);
        for (int n = 1; n < 100 && kept.empty(); n++)
        {
            const std::string base = fmt::sprintf("env:look_recovery_resume_%d", n);
            if ( uaFileExist(base + ".sgm") )
                continue;
            if ( WriteAll(base + ".sgm", sgm) && WriteAll(base + ".lex", lex) && WriteAll(base + ".txt", txt) )
                kept = fmt::sprintf("ENV/look_recovery_resume_%d.sgm", n);
            else
                break;
        }
    }
    if ( kept.empty() && !sgm.empty() )
    {
        // no copy could be written (disk full, ENV not writable): everything stays as it is, the attempt marker too
        if ( !uaFileExist(kResumeTry) )
            WriteAll(kResumeTry, "not brought back\n");
        NoteEnvFailure("env:look_recovery_resume");
        printf("restart: the kept mission was not brought back (%s); no recovery copy could be written: its files stay in ENV "
               "(look_resume.*), not loaded automatically\n", why);
        return false;
    }
    DeleteResume();
    printf("restart: the kept mission was not brought back (%s); recovery copy %s\n", why, kept.empty() ? "(none: no file)" : kept.c_str());
    return true;
}
}

bool WriteResume(NC_STACK_ypaworld *yw, const std::string &user)
{
    SetStep("resume");
    if ( !Take(yw) )
        return false;
    // an earlier kept mission that was never brought back is never overwritten: it moves to a recovery name first
    if ( uaFileExist(kResumeSgm) && !KeepResumeRecovery("a new mission is being kept") )
    {
        Drop();
        return false;
    }
    LookLogic::ResumeInfo info;
    info.user = user;
    info.level = s_level;
    info.practice = yw->_practiceReplay;      // a practice replay stays practice after the restart
    info.wonState = yw->_wonStateLoaded;
    info.offerReplay = yw->_offerReplayChoice;
    const std::string txt = LookLogic::SerializeResume(info);
    std::string a, b, c;
    uaDeleteFile(kResumeTry);
    const bool ok = WriteAll(kResumeSgm, s_sgmBytes) && WriteAll(kResumeLex, s_lexBytes) && WriteAll(kResumeTxt, txt) &&
                    ReadAll(kResumeSgm, &a) && a == s_sgmBytes && ReadAll(kResumeLex, &b) && b == s_lexBytes &&
                    ReadAll(kResumeTxt, &c) && c == txt;
    printf("restart: mission %d of profile '%s'%s %s\n", s_level, user.c_str(), info.practice ? " (practice replay)" : "",
           ok ? "kept for the new start" : "COULD NOT be kept");
    if ( !ok )
        DeleteResume();
    Drop();
    return ok;
}

bool ResumePending(const std::string &user)
{
    if ( s_resumeState )
        return s_resumeState == 1;
    if ( user.empty() )
        return false;                 // no profile yet: ask again later
    s_resumeState = 2;
    std::string txt;
    if ( !ReadAll(kResumeTxt, &txt) )
        return false;
    if ( uaFileExist(kResumeTry) )
    {
        // the last start that tried to load it never finished (crash, killed): no second automatic try
        KeepResumeRecovery("the last start died while loading it");
        return false;
    }
    LookLogic::ResumeInfo info;
    std::string sgm;
    LookLogic::Ext ext;
    const bool valid = LookLogic::ParseResume(txt, &info) && ReadAll(kResumeSgm, &sgm) &&
                       LookLogic::SnapshotTextValid(sgm, info.level) && ReadAll(kResumeLex, &s_resumeLexBytes) &&
                       LookLogic::ParseExt(s_resumeLexBytes, &ext) && ext.level == info.level;
    if ( !valid )
    {
        KeepResumeRecovery("not complete");
        return false;
    }
    if ( StriCmp(info.user, user) )
    {
        printf("restart: the kept mission belongs to profile '%s', not '%s'; left as it is\n", info.user.c_str(), user.c_str());
        return false;
    }
    // the attempt is marked before anything is loaded; no marker, no load (a start that dies while loading must not
    // load it again)
    if ( !WriteAll(kResumeTry, "loading\n") || !uaFileExist(kResumeTry) )
    {
        NoteEnvFailure(kResumeTry);
        printf("restart: the attempt marker could not be written; the kept mission is left for a later start\n");
        return false;
    }
    s_resume = info;
    s_resumeState = 1;
    printf("restart: mission %d of profile '%s'%s comes back\n", info.level, user.c_str(), info.practice ? " (practice replay)" : "");
    return true;
}

bool LoadResume(NC_STACK_ypaworld *yw)
{
    if ( s_resumeState != 1 )
        return false;
    s_resumeState = 2;
    // the attempt is marked first; the checkpoint itself stays until the world and the side file are back (a start
    // that dies here finds the marker and keeps a recovery copy instead of trying again). Loaded from its own name:
    // the stale-snapshot cleanup only ever removes look_<pid>.* files.
    // (the attempt marker was written by ResumePending)
    // UA_RESUME_FAULT=crash (regression runs only): the start dies here, as a crash while loading would
    if ( getenv("UA_RESUME_FAULT") && !strcmp(getenv("UA_RESUME_FAULT"), "crash") )
    {
        printf("restart: fault knob: dying while loading the kept mission\n");
        fflush(stdout);
        abort();
    }
    LookLogic::Ext ext;
    bool ok = LookLogic::ParseExt(s_resumeLexBytes, &ext);
    if ( ok )
    {
        yw->_loadLookSnapshot = true;
        ok = yw->LoadGame(kResumeSgm) != 0 && yw->_levelInfo.LevelID == s_resume.level;
        yw->_loadLookSnapshot = false;
    }
    // UA_RESUME_FAULT=load|ext|crash (regression runs only): the world / the side file does not come back
    const char *fault = getenv("UA_RESUME_FAULT");
    if ( ok && fault && !strcmp(fault, "load") )
        ok = false;
    bool extOk = ok && !(fault && !strcmp(fault, "ext")) && ApplyExt(yw, ext);
    if ( ok )
    {
        // how the mission was started (practice replay of a won mission, won end state): the end rules follow it
        yw->_practiceReplay = s_resume.practice;
        yw->_wonStateLoaded = s_resume.wonState;
        yw->_offerReplayChoice = s_resume.offerReplay;
        yw->_askReplayNow = false;
        if ( extOk )
        {
            // a few missiles or unit timings that could not be bound are normal; keep one copy of the checkpoint then
            // (look_recovery_last.*, overwritten each time) before the originals go
            if ( s_restoreIssues > 0 )
            {
                std::string a, b, c;
                ReadAll(kResumeSgm, &a);
                ReadAll(kResumeLex, &b);
                ReadAll(kResumeTxt, &c);
                const bool kept = WriteAll("env:look_recovery_last.sgm", a) && WriteAll("env:look_recovery_last.lex", b) &&
                                  WriteAll("env:look_recovery_last.txt", c);
                printf("restart: %d items not restored; checkpoint copy %s\n", s_restoreIssues,
                       kept ? "ENV/look_recovery_last.sgm" : "COULD NOT be written");
            }
            DeleteResume();
        }
        else
            KeepResumeRecovery("the side file (missiles in flight, weapon timing) did not apply; the mission plays on");
    }
    else
        KeepResumeRecovery("it did not load");
    printf("restart: mission %d %s (look %s)%s\n", s_resume.level, ok ? "loaded again" : "COULD NOT be loaded",
           GfxSettings::PresetKey(GfxSettings::LookPreset()), ok && s_resume.practice ? ", practice replay: campaign progress unchanged" : "");
    s_resumeLexBytes.clear();
    return ok;
}

void Drop()
{
    if ( !s_sgm.empty() )
    {
        uaDeleteFile(s_sgm);
        uaDeleteFile(s_lex);
    }
    s_sgm.clear();
    s_lex.clear();
    s_sgmBytes.clear();
    s_lexBytes.clear();
    s_held = false;
}

}
