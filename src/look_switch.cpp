#include "look_switch.h"
#include "display_fit.h"
#include "skirmish.h"
DisplayLayout::Box yw_SaveNoticeBox(NC_STACK_ypaworld *yw); // yw.cpp
// yw_game_ui.cpp: the windows, message lines, frame rate, destruction caption, tooltip, damaged-save line
int yw_CardAvoidBoxes(NC_STACK_ypaworld *yw, DisplayLayout::Box *out, int max, int *nWin);

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <atomic>
#include <string>
#include <cstdlib>
#include <sys/stat.h>
#include <vector>
#include <fcntl.h>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <io.h>
#else
#include <errno.h>
#include <unistd.h>
#include <limits.h>
#include <stdlib.h>
#endif

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "ypamissile.h"
#include "yparobo.h"
#include "ypagun.h"
#include "font.h"
#include "log.h"
#include "env.h"
#include "winp.h"
#include "gfxsettings.h"
#include "gfx_look.h"
#include "app_restart.h"
#include "bitmap.h"
#include "look_logic.h"
#include "profile_patch.h"
#include "system/gfx.h"
#include "system/movie.h"
#include "system/inpt.h"
#include "utils.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif

namespace LookSwitch
{

namespace
{

LookLogic::Prefs s_prefs;
bool s_prefsLoaded = false;
std::string s_prefsPath;

// hint
bool s_hintVisible = false;            // due this mission: on screen, or waiting for room (s_hint.due)
LookLogic::HintRun s_hint;             // counted on its first frame on screen (LookLogic::HintOnDraw)
const uint32_t kHintKeyGraceMs = 1000; // a key in the first second does not hide it (still flying in)
const uint32_t kCardSettleMs = 1500;   // a card that moved aside goes back once its own place stays clear this long
// where the hint and the tip card on screen sit (DisplayFit::PlaceCard): kept for that one card, reset when it goes
// (TipCardGone, HideHint) and at every mission start and end
DisplayFit::CardSpot s_hintSpot;
DisplayFit::CardSpot s_tipSpot;

// requests and the compare screenshot
Action s_request = ACT_NONE;
enum Phase { PH_IDLE = 0, PH_CMP_WAIT_A, PH_CMP_SWAP1, PH_CMP_WAIT_B, PH_CMP_SWAP2 };
Phase s_phase = PH_IDLE;
int s_phaseFrames = 0;
LookLogic::ReloadMark s_reload;        // the next mission start is a look reload (look_logic.h)
bool s_stepOnce = false;               // compare: one game step right after a reload (see HoldsMission)
std::vector<uint8_t> s_shotA, s_shotB; // top-down RGB
int s_shotW = 0, s_shotH = 0;
bool s_shotAReforged = false;
int s_cmpPeek = GfxSettings::PRESET_NONE; // the player's look when the compare started (always restored)
uint32_t s_cmpT0 = 0;
const int kSettleFrames = 6;           // held frames before a capture (front buffer, loading screen gone)

// PNG writer (joinable) -> main thread message
SDL_Thread *s_writer = nullptr;
std::atomic<int> s_writeDone{0};       // 0 none, 1 ok, 2 failed
std::string s_writeShown;              // where it went, full path (set by the worker before s_writeDone)
std::string s_writeDir, s_writeName;   // ... as folder + file name (the message fits them to the screen)

std::string PrefsPath()
{
    if ( const char *f = getenv("UA_LOOK_FILE") )
        if ( f[0] )
            return f;
    // next to the graphics settings (SAVE/gfx.txt): per device, not per profile
    const char *dirs[] = {"SAVE", "Save", "save"};
    for (const char *d : dirs)
    {
        struct stat st;
        if ( stat(d, &st) == 0 && S_ISDIR(st.st_mode) )
            return std::string(d) + "/look.txt";
    }
    return "look.txt";
}

void Message(NC_STACK_ypaworld *yw, const std::string &txt)
{
    yw_arg159 m;
    m.txt = txt;
    m.unit = NULL;
    m.Priority = 100;
    m.MsgID = 0;
    yw->ypaworld_func159(&m);
}

std::string Fill(const std::string &fmtStr, const std::string &a, const std::string &b = std::string())
{
    std::string s = fmtStr;
    size_t p = s.find("%s");
    if ( p != std::string::npos )
    {
        s.replace(p, 2, a);
        p = s.find("%s", p + a.size());
        if ( p != std::string::npos )
            s.replace(p, 2, b);
    }
    return s;
}

std::string LookName(bool reforged)
{
    return Locale::Text::Advanced(reforged ? Locale::ADV_LOOK_REFORGED : Locale::ADV_LOOK_1998);
}

bool RoboGunSlotOf(NC_STACK_ypabact *b)
{
    NC_STACK_ypagun *g = b->_bact_type == BACT_TYPES_GUN ? dynamic_cast<NC_STACK_ypagun *>(b) : nullptr;
    return g && g->IsRoboGun();
}

bool UnitAlive(NC_STACK_ypaworld *yw)
{
    // not while the player rides a missile camera (the save format has no missile viewer)
    return yw->_userUnit && yw->_userUnit->_status != BACT_STATUS_DEAD && yw->_userUnit->_bact_type != BACT_TYPES_MISSLE;
}

// the other look: 1998 from Reforged; from 1998 the player's own Reforged preset, or High
int OtherLook()
{
    if ( ReforgedNow() )
        return GfxSettings::PRESET_ORIGINAL;
    return GfxSettings::ReforgedPreset(); // the player's quality (High before any is set)
}

bool Capture(std::vector<uint8_t> *out, int *w, int *h)
{
    int bw = 0, bh = 0;
    uint8_t *buf = GFX::Engine.MakeScreenCopy(&bw, &bh); // bottom-up, tightly packed RGB (pack alignment 1)
    const bool ok = buf && bw > 0 && bh > 0 && LookLogic::FlipRows(buf, bw, bh, (size_t)bw * 3, out);
    free(buf);
    *w = bw;
    *h = bh;
    return ok;
}

// ------------------------------------------------------------------ files (UTF-8 paths)
#ifdef _WIN32
std::wstring W(const std::string &s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if ( n > 1 )
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}
std::string U8(const wchar_t *w)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if ( n > 1 )
        WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, NULL, NULL);
    return s;
}
#endif

bool IsDir(const std::string &p)
{
#ifdef _WIN32
    DWORD a = GetFileAttributesW(W(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

bool MakeDir(const std::string &p)
{
    if ( IsDir(p) )
        return true;
#ifdef _WIN32
    return CreateDirectoryW(W(p).c_str(), NULL) != 0 || IsDir(p);
#else
    return mkdir(p.c_str(), 0755) == 0 || IsDir(p);
#endif
}

std::string Env(const char *k)
{
    const char *v = getenv(k);
    return (v && v[0]) ? v : "";
}

// the user's Pictures folder (macOS ~/Pictures, Windows the Pictures known folder, Linux XDG_PICTURES_DIR)
std::string PicturesDir()
{
#if defined(_WIN32)
    PWSTR p = NULL;
    std::string r;
    if ( SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, NULL, &p)) && p )
        r = U8(p);
    if ( p )
        CoTaskMemFree(p);
    return r;
#elif defined(__APPLE__)
    const std::string home = Env("HOME");
    return home.empty() ? "" : home + "/Pictures";
#else
    const std::string home = Env("HOME");
    std::string pics = Env("XDG_PICTURES_DIR");
    if ( pics.empty() && !home.empty() )
    {
        std::string cfg = Env("XDG_CONFIG_HOME");
        if ( cfg.empty() )
            cfg = home + "/.config";
        if ( FILE *f = fopen((cfg + "/user-dirs.dirs").c_str(), "rb") )
        {
            std::string text;
            char buf[2048];
            size_t n;
            while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 && text.size() < 65536 )
                text.append(buf, n);
            fclose(f);
            pics = LookLogic::PicturesFromUserDirs(text, home);
        }
    }
    if ( pics.empty() && !home.empty() )
        pics = home + "/Pictures";
    return pics;
#endif
}

// the game's own screenshots folder (ENV/SNAPS of the running game copy) as a disk path
std::string SnapsDir()
{
    FSMgr::iNode *n = FSMgr::iDir::findNode(correctSeparatorAndExt(Common::Env.ApplyPrefix("env:snaps")));
    if ( !n )
        return std::string();
    // as a full path: the message names this folder to the player ("./ENV/SNAPS" says nothing)
    const std::string p = n->getPath();
#if defined(_WIN32)
    wchar_t full[1024];
    if ( _wfullpath(full, W(p).c_str(), 1024) )
        return U8(full);
#else
    char full[PATH_MAX];
    if ( realpath(p.c_str(), full) )
        return full;
#endif
    return p;
}

#ifdef _WIN32
const char *const kSep = "\\";
#else
const char *const kSep = "/";
#endif

struct Target
{
    std::string dir;   // disk folder
    std::string shown; // how the message names it
};

// write data to a new file <dir>/compare_NNNN.png without ever replacing one (temp file, then a
// no-overwrite link / move); fills *name. False = nothing published (the temp file is removed).
bool Publish(const std::string &dir, const std::vector<uint8_t> &data, std::string *name)
{
    char tmpName[64];
    snprintf(tmpName, sizeof(tmpName), ".compare-%u-%lu.tmp", (unsigned)SDL_GetTicks(), (unsigned long)SDL_ThreadID());
    const std::string tmp = dir + "/" + tmpName;
#ifdef _WIN32
    int fd = _wopen(W(tmp).c_str(), _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    FILE *f = fd >= 0 ? _fdopen(fd, "wb") : NULL;
#else
    int fd = open(tmp.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
    FILE *f = fd >= 0 ? fdopen(fd, "wb") : NULL;
#endif
    if ( !f )
    {
        if ( fd >= 0 )
            close(fd);
        return false;
    }
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = fflush(f) == 0 && ok;
    ok = (fclose(f) == 0) && ok;
    for (int n = 1; ok && n < 10000; n++)
    {
        char nm[32];
        snprintf(nm, sizeof(nm), "compare_%04d.png", n);
        const std::string fin = dir + "/" + nm;
#ifdef _WIN32
        if ( MoveFileExW(W(tmp).c_str(), W(fin).c_str(), MOVEFILE_WRITE_THROUGH) ) // no REPLACE_EXISTING: never overwrites
        {
            *name = nm;
            return true;
        }
        const DWORD e = GetLastError();
        if ( e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS )
            break;
#else
        if ( link(tmp.c_str(), fin.c_str()) == 0 ) // fails if the name exists: never overwrites
        {
            unlink(tmp.c_str());
            *name = nm;
            return true;
        }
        if ( errno != EEXIST )
            break;
#endif
    }
#ifdef _WIN32
    _wremove(W(tmp).c_str());
#else
    unlink(tmp.c_str());
#endif
    return false;
}

// ------------------------------------------------------------------ PNG writer thread
struct WriteJob
{
    std::vector<uint8_t> classic, reforged;
    int w = 0, h = 0;
    std::vector<Target> targets;
    std::string label1998, labelReforged;
};

size_t RwWrite(SDL_RWops *ctx, const void *ptr, size_t size, size_t num)
{
    std::vector<uint8_t> *v = (std::vector<uint8_t> *)ctx->hidden.unknown.data1;
    const uint8_t *p = (const uint8_t *)ptr;
    v->insert(v->end(), p, p + size * num);
    return num;
}
Sint64 RwSize(SDL_RWops *) { return -1; }
Sint64 RwSeek(SDL_RWops *ctx, Sint64, int) { return (Sint64)((std::vector<uint8_t> *)ctx->hidden.unknown.data1)->size(); }
size_t RwRead(SDL_RWops *, void *, size_t, size_t) { return 0; }
int RwClose(SDL_RWops *ctx) { SDL_FreeRW(ctx); return 0; }

int WriteThread(void *arg)
{
    WriteJob *job = (WriteJob *)arg;
    const uint32_t t0 = SDL_GetTicks();
    bool ok = false;
    std::vector<uint8_t> img, png;
    int W = 0, H = 0;
    if ( LookLogic::ComposeSideBySide(job->classic.data(), job->reforged.data(), job->w, job->h, job->label1998,
                                      job->labelReforged, &img, &W, &H) )
    {
        SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(img.data(), W, H, 24, W * 3, SDL_PIXELFORMAT_RGB24);
        SDL_RWops *rw = SDL_AllocRW();
        if ( s && rw )
        {
            rw->type = SDL_RWOPS_UNKNOWN;
            rw->hidden.unknown.data1 = &png;
            rw->write = RwWrite;
            rw->size = RwSize;
            rw->seek = RwSeek;
            rw->read = RwRead;
            rw->close = RwClose;
            ok = IMG_SavePNG_RW(s, rw, 1) == 0 && !png.empty(); // frees rw
            rw = nullptr;
        }
        if ( rw )
            SDL_FreeRW(rw);
        if ( s )
            SDL_FreeSurface(s);
    }
    std::string where;
    if ( ok )
    {
        ok = false;
        for (const Target &t : job->targets)
        {
            std::string name;
            if ( MakeDir(t.dir) && Publish(t.dir, png, &name) )
            {
                where = t.dir + kSep + name; // the folder that really took it (a redirected Pictures, the ENV/SNAPS fallback)
                s_writeDir = t.dir;
                s_writeName = name;
                ok = true;
                break;
            }
            printf("look switch: compare screenshot: cannot write to %s, next place\n", t.shown.c_str());
        }
    }
    printf("look switch: compare screenshot %s %dx%d, %zu KB, %s, %u ms (background)\n", ok ? "saved" : "NOT SAVED", W, H,
           png.size() / 1024, ok ? where.c_str() : "-", SDL_GetTicks() - t0);
    delete job;
    s_writeShown = where;
    s_writeDone = ok ? 1 : 2;
    return 0;
}

void JoinWriter()
{
    if ( s_writer )
    {
        SDL_WaitThread(s_writer, NULL);
        s_writer = nullptr;
    }
}

void StartWrite()
{
    JoinWriter();
    WriteJob *job = new WriteJob();
    job->w = s_shotW;
    job->h = s_shotH;
    job->classic.swap(s_shotAReforged ? s_shotB : s_shotA);
    job->reforged.swap(s_shotAReforged ? s_shotA : s_shotB);
    s_shotA.clear();
    s_shotB.clear();
    job->label1998 = LookName(false);
    job->labelReforged = LookName(true);
    // where: UA_SHOT_DIR (test runs), else Pictures/UA Reforged, else the game's ENV/SNAPS
    const std::string shotDir = Env("UA_SHOT_DIR");
    if ( !shotDir.empty() )
        job->targets.push_back({shotDir, "UA_SHOT_DIR"});
    else
    {
        const std::string pics = PicturesDir();
        if ( !pics.empty() && IsDir(pics) )
            job->targets.push_back({pics + kSep + "UA Reforged", "Pictures/UA Reforged"});
        const std::string snaps = SnapsDir();
        if ( !snaps.empty() )
            job->targets.push_back({snaps, "ENV/SNAPS"});
    }
    s_writeDone = 0;
    s_writer = SDL_CreateThread(WriteThread, "look-compare", job);
    if ( !s_writer )
        WriteThread(job); // no thread: write here (a short stall)
}

void HideHint()
{
    if ( s_hintVisible )
        GFX::Engine.PanelDrop(); // its textures are not needed again
    s_hintVisible = false;
    s_hint.due = false;
    s_hintSpot = DisplayFit::CardSpot();
}

// a gate transfer in progress (units or a host station beaming): its timers are not in the save, so no snapshot
bool BeamInProgress(NC_STACK_ypaworld *yw)
{
    for (NC_STACK_ypabact *st : yw->_unitsList)
    {
        if ( st->_status == BACT_STATUS_BEAM )
            return true;
        if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(st) )
            if ( r->_roboBeamTimePre > 0 )
                return true;
        for (NC_STACK_ypabact *c : st->_kidList)
        {
            if ( c->_status == BACT_STATUS_BEAM )
                return true;
            for (NC_STACK_ypabact *k : c->_kidList)
                if ( k->_status == BACT_STATUS_BEAM )
                    return true;
        }
    }
    return false;
}

void LostMessage(NC_STACK_ypaworld *yw)
{
    const std::string &where = LookSnapshot::RecoveryName();
    printf("look switch: mission could not be reloaded in any look; recovery %s\n", where.empty() ? "(not written)" : where.c_str());
    Message(yw, Fill(Locale::Text::Advanced(Locale::ADV_LOOK_LOST), where.empty() ? std::string("ENV") : where));
}

void AbortCompare(NC_STACK_ypaworld *yw, const char *why)
{
    printf("look switch: compare screenshot cancelled: %s\n", why);
    s_phase = PH_IDLE;
    s_shotA.clear();
    s_shotB.clear();
    LookSnapshot::Drop();
    if ( yw )
        Message(yw, Locale::Text::Advanced(Locale::ADV_LOOK_CMPFAIL));
}

// one 1998 list row (same as the CONTROLLER BUTTONS page's message box)
void Row(NC_STACK_ypaworld *yw, CmdStream *c, int width, const std::string &txt)
{
    FontUA::ColumnItem col;
    col.txt = txt;
    col.width = width - 2 * yw->_fontBorderW + 1;
    col.fontID = 0;
    col.spaceChar = 102;
    col.prefixChar = 102;
    col.postfixChar = 102;
    col.flags = 37;
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '{');
    const SDL_Color &clr = yw->_iniColors[61];
    FontUA::set_txtColor(c, clr.r, clr.g, clr.b);
    FontUA::FormateColumnItem(yw, c, 1, &col);
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '}');
    FontUA::next_line(c);
}

// Dev aid UA_LOOK_STAGE=<frame> (regression runs only; inert unless set): at that mission frame start a long
// construction on a free sector of the player's, launch a missile from the player's host station that burns out
// 50 ms later, fire a targeted shot from one of the host station's own guns at another faction's unit, and put
// two squad units mid-cooldown / mid-salvo, so the round-trip check covers all of them in the next switch.
NC_STACK_ypamissile *StageMissile(NC_STACK_ypaworld *yw, NC_STACK_ypabact *from, int flagsWanted, const vec3d &pos)
{
    for (size_t wi = 1; wi < yw->_weaponProtos.size(); wi++)
    {
        if ( !(yw->_weaponProtos[wi]._weaponFlags & 1) || (flagsWanted && yw->_weaponProtos[wi]._weaponFlags != flagsWanted) )
            continue;
        ypaworld_arg146 a;
        a.vehicle_id = (int)wi;
        a.pos = pos;
        NC_STACK_ypamissile *m = yw->ypaworld_func147(&a);
        if ( !m )
            continue;
        m->SetLauncherBact(from);
        m->_owner = from->_owner;
        m->_host_station = from->_host_station;
        m->_kidRef.Detach();
        m->_parent = NULL;
        from->_missiles_list.push_back(m);
        m->_fly_dir = vec3d(0.0, 0.0, 1.0);
        m->_fly_dir_length = 5.0;
        m->SetLifeTime(60000);
        return m;
    }
    return nullptr;
}

void StageForTest(NC_STACK_ypaworld *yw)
{
    if ( !yw->_userRobo )
        return;
    const int owner = yw->_userRobo->_owner;
    int built = 0;
    for (int y = 1; y < yw->_mapSize.y - 1 && !built; y++)
        for (int x = 1; x < yw->_mapSize.x - 1 && !built; x++)
        {
            cellArea &c = yw->_cells((uint32_t)x, (uint32_t)y);
            if ( c.owner == owner && c.PurposeType == cellArea::PT_NONE && !c.IsBorder() &&
                 yw->_inBuildProcess.find(c.Id) == yw->_inBuildProcess.end() )
                for (size_t b = 1; b < yw->_buildProtos.size() && !built; b++)
                    if ( !yw->_buildProtos[b].Name.empty() && yw->BuildingConstructBegin(&c, (uint8_t)b, owner, 120000) )
                    {
                        yw->_inBuildProcess[c.Id].Time = 4321; // part-way, so a reset to 0 would show
                        built = 1;
                        printf("look switch: dev aid UA_LOOK_STAGE: construction %zu at %d,%d (4321 of 120000 ms)\n", b, x, y);
                    }
        }
    // a powered missile high above the host station that burns out after 50 ms (then a bomb with drag 10)
    if ( NC_STACK_ypamissile *m = StageMissile(yw, yw->_userRobo, 0, yw->_userRobo->_position + vec3d(0.0, -3000.0, 0.0)) )
    {
        m->SetMissileType(NC_STACK_ypamissile::MISL_DIRECT);
        m->SetDriveTime(50);
        printf("look switch: dev aid UA_LOOK_STAGE: missile w%d from the host station, burns out in 50 ms\n", m->_vehicleID);
    }
    // a targeted shot from the host station's own gun at another faction's unit
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    NC_STACK_ypabact *gun = nullptr;
    if ( robo )
        for (World::TRoboGun &g : robo->_roboGuns)
            if ( g.gun_obj )
            {
                gun = g.gun_obj;
                break;
            }
    NC_STACK_ypabact *enemy = nullptr;
    for (NC_STACK_ypabact *st : yw->_unitsList)
        if ( st->_owner != owner && st->_status != BACT_STATUS_DEAD )
        {
            enemy = st;
            for (NC_STACK_ypabact *c : st->_kidList)
                if ( c->_status != BACT_STATUS_DEAD )
                {
                    enemy = c;
                    break;
                }
            break;
        }
    if ( gun && enemy )
        if ( NC_STACK_ypamissile *m = StageMissile(yw, gun, 7, gun->_position + vec3d(0.0, -200.0, 0.0)) )
        {
            setTarget_msg t;
            t.priority = 0;
            t.tgt_type = BACT_TGT_TYPE_UNIT;
            t.tgt.pbact = enemy;
            t.tgt_pos = enemy->_position;
            m->SetTarget(&t);
            m->SetLifeTime(20000);
            if ( NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(gun) )
            {
                g->_gunFireCount = 3000; // the gun mid-burst: fire time left (counts down)
                g->_weapon_time = g->_clock ? g->_clock - 250 : -250;
                g->_salve_counter = 1;
            }
            printf("look switch: dev aid UA_LOOK_STAGE: targeted missile w%d from a station gun at unit %u (owner %d)\n",
                   m->_vehicleID, (unsigned)enemy->_gid, enemy->_owner);
        }
    // two squad units mid-cooldown and mid-salvo
    int n = 0;
    for (NC_STACK_ypabact *c : yw->_userRobo->_kidList)
    {
        if ( n >= 2 || c->_status == BACT_STATUS_DEAD || RoboGunSlotOf(c) )
            continue;
        c->_weapon_time = c->_clock ? c->_clock - 300 - 100 * n : -300;
        c->_salve_counter = 1 + n;
        printf("look switch: dev aid UA_LOOK_STAGE: unit %u fired %d ms ago, salvo %d\n", (unsigned)c->_gid, 300 + 100 * n, 1 + n);
        n++;
    }
}

} // namespace

// ------------------------------------------------------------------ prefs

const LookLogic::Prefs &Prefs()
{
    if ( !s_prefsLoaded )
    {
        s_prefsLoaded = true;
        s_prefsPath = PrefsPath();
        LookLogic::LoadPrefs(s_prefsPath, &s_prefs);
    }
    return s_prefs;
}

void SavePrefs()
{
    Prefs();
    if ( !LookLogic::SavePrefs(s_prefsPath, s_prefs) )
        printf("look switch: cannot write %s (kept as it was)\n", s_prefsPath.c_str());
}

void NoteMoviePlayed(const std::string &file)
{
#ifndef __ANDROID__
    Prefs();
    if ( LookLogic::MarkSeen(&s_prefs, LookLogic::MovieKey(file)) )
        SavePrefs();
#else
    (void)file;
#endif
}

// ------------------------------------------------------------------ state

bool Available(NC_STACK_ypaworld *yw)
{
#ifdef __ANDROID__
    (void)yw;
    return false; // the Quest app has its own LOOK row
#else
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return false;
#endif
    if ( Skirmish::Active() )
        return false; // a skirmish: the look switch is off (skirmish.h)
    return yw && !yw->_isNetGame && yw->_GameShell && GfxSettings::PackPresent() && !GfxSettings::BenchRunning();
#endif
}

bool KeyFree(NC_STACK_ypaworld *yw)
{
    if ( !yw || !yw->_GameShell )
        return true;
    for (size_t i = 0; i < yw->_GameShell->InputConfig.size(); i++)
    {
        // the ally's rows (src/ally_keys.h) never take F10 from the look switch: they work only in a skirmish, where
        // the look switch is off and F10 goes to the ally
        if ( (int)i >= World::INPUT_BIND_ALLY_HELP && (int)i <= World::INPUT_BIND_ALLY_TALK )
            continue;
        const UserData::TInputConf &c = yw->_GameShell->InputConfig[i];
        if ( c.PKeyCode == Input::KC_F10 || c.NKeyCode == Input::KC_F10 )
            return false;
    }
    return true;
}

int PlayerPeek()
{
    return s_phase != PH_IDLE ? s_cmpPeek : GfxSettings::LookPeek();
}

bool ReforgedNow()
{
    return GfxSettings::LookPreset() != GfxSettings::PRESET_ORIGINAL;
}

std::string KeyName()
{
    const std::string &k = Input::Engine.KeyTitle.at(Input::KC_F10);
    return k.empty() ? std::string("F10") : k;
}

namespace
{
// "SHIFT" -> "Shift" (a key name in capitals reads as shouting next to the Title Case rows)
std::string KeyWord(const std::string &k)
{
    bool caps = k.size() > 1;
    for (char c : k)
        if ( !(c >= 'A' && c <= 'Z') )
            caps = false;
    if ( !caps )
        return k;
    std::string r = k;
    for (size_t i = 1; i < r.size(); i++)
        r[i] = (char)(r[i] - 'A' + 'a');
    return r;
}
}

std::string CompareKeyName()
{
    const std::string &s = Input::Engine.KeyTitle.at(Input::KC_SHIFT);
    return KeyWord(s.empty() ? std::string("SHIFT") : s) + "+" + KeyName();
}

void NoteReload()
{
    s_reload.Arm();
    s_stepOnce = s_phase != PH_IDLE;
}

bool TakeReloadStart()
{
    return s_reload.Take();
}

void ReloadFailed()
{
    s_reload.Clear(); // the mission is lost: the next mission start is a new one
}

void MissionEntered()
{
    NC_STACK_winp::NoteMissionEntered(s_reload.armed);
}

bool HoldsMission()
{
    // A reloaded mission has its units back where they were but not yet placed for drawing (models, map
    // markers): one game step of the reload's 2 ms tick does that, then it holds again.
    return s_phase != PH_IDLE && !s_stepOnce;
}

bool InterceptMissionExit(NC_STACK_ypaworld *yw)
{
    const int st = yw->_levelInfo.State;
    if ( (s_phase != PH_CMP_WAIT_B && s_phase != PH_CMP_SWAP2) || st == TLevelInfo::STATE_PLAYING || st == TLevelInfo::STATE_PAUSED )
        return false;
    // the temporary look's step ended the mission: that moment is not the player's; put the checkpoint back
    printf("look switch: mission end (state %d) during the temporary look; restoring the checkpoint first\n", st);
    LookSnapshot::SetStep("exit-restore");
    const LookSnapshot::Result r = LookSnapshot::Reload(yw, s_cmpPeek, s_cmpPeek);
    if ( r == LookSnapshot::NOCHANGE )
        LookSnapshot::Abandon(yw);
    const bool back = r == LookSnapshot::TARGET || r == LookSnapshot::RECOVERED;
    AbortCompare(back ? yw : nullptr, "the mission ended during the temporary look");
    if ( !back )
        LostMessage(yw);
    return back;
}

void MissionEnded()
{
    if ( s_phase != PH_IDLE )
        printf("look switch: mission ended during a compare screenshot; nothing saved\n");
    if ( (s_phase == PH_CMP_WAIT_B || s_phase == PH_CMP_SWAP2) && GfxSettings::LookPeek() != s_cmpPeek )
        GfxSettings::SetLookPeek(s_cmpPeek); // never leave the temporary look as the player's
    s_phase = PH_IDLE;
    s_request = ACT_NONE;
    s_stepOnce = false;
    s_reload.Clear();
    s_shotA.clear();
    s_shotB.clear();
    LookSnapshot::Drop();
    HideHint();
    s_hintSpot = DisplayFit::CardSpot();
    s_tipSpot = DisplayFit::CardSpot();
}

void Shutdown()
{
    JoinWriter(); // a compare PNG still being written is finished, never cut off
    LookSnapshot::Drop();
}

void MissionStarted(NC_STACK_ypaworld *yw, bool reload)
{
    if ( reload )
        return;
    printf("look switch: mission start of level %d\n", yw->_levelInfo.LevelID);
    MissionEnded(); // (a press from before the mission was made stale by its entry: MissionEntered)
    NC_STACK_winp::NoteMissionStarted(); // a look press made while the mission loaded is acted on from now (this frame)
    if ( LookLogic::HintDue(Prefs(), Available(yw) && KeyFree(yw), ReforgedNow()) )
    {
        // counted once it is on screen (Draw): a mission where it never got room does not use one of its shows
        s_hintVisible = true;
        LookLogic::HintStart(&s_hint, SDL_GetTicks());
        s_hintSpot = DisplayFit::CardSpot();
    }
}

void Request(Action a)
{
    s_request = a;
    HideHint();
}

void HandleInput(NC_STACK_ypaworld *yw, TInputState *inpt)
{
#ifdef __ANDROID__
    (void)yw;
    (void)inpt;
    return;
#else
    // F10: first keydown only (repeats while it is held never count), Shift read from that keydown; a press made
    // before this mission was entered (on the last frame of the one before, read only now) does not count
    bool stale = false;
    const int press = NC_STACK_winp::TakeLookKeyPress(&stale);
    if ( stale )
        printf("look switch: a look key press from before the mission is not used\n");
    if ( s_phase != PH_IDLE )
    {
        // taking a compare screenshot: the mission holds, keys wait
        inpt->KbdLastHit = Input::KC_NONE;
        inpt->KbdLastDown = Input::KC_NONE;
        inpt->HotKeyID = -1;
        return;
    }
    if ( !KeyFree(yw) )
        return; // the player's own binding: F10 is theirs (the menu rows still work)
    if ( inpt->KbdLastHit == Input::KC_F10 || inpt->KbdLastDown == Input::KC_F10 )
    {
        inpt->KbdLastHit = Input::KC_NONE;
        inpt->KbdLastDown = Input::KC_NONE;
    }
    if ( press && s_request == ACT_NONE )
    {
        Request(press == 2 ? ACT_COMPARE : ACT_TOGGLE);
        return;
    }
    if ( inpt->KbdLastHit != Input::KC_NONE && s_hintVisible && s_hint.drawn && SDL_GetTicks() - s_hint.t0 >= kHintKeyGraceMs )
        HideHint(); // any other key: the player is busy, the hint goes
#endif
}

// the folder + file name as one message line that fits the screen (a log line also holds 125 bytes at most): the
// folder shortened in its middle as far as needed, the file name always whole
static std::string FitPath(NC_STACK_ypaworld *yw, const std::string &dir, const std::string &name)
{
    const int room = yw->_screenSize.x - 4 * yw->_fontH; // the log's left margin and a little to spare
    for (size_t max = 120; ; max -= 4)
    {
        const std::string p = LookLogic::ShortPath(dir, kSep, name, max);
        int w = GFX::Engine.TextWidth(p);
        if ( w < 0 )
            w = yw->_guiTiles[0]->GetWidth(p);
        if ( w <= room || max <= 24 )
            return p;
    }
}

void Frame(NC_STACK_ypaworld *yw)
{
    // the background writer finished: say where (main thread)
    const int done = s_writeDone.exchange(0);
    if ( done )
    {
        JoinWriter();
        // two log lines (a line holds 125 bytes): the caption, then where it went, the file name always whole
        Message(yw, done == 1 ? Locale::Text::Advanced(Locale::ADV_LOOK_SAVED) + "\n" + FitPath(yw, s_writeDir, s_writeName)
                              : Locale::Text::Advanced(Locale::ADV_LOOK_CMPFAIL));
    }

    if ( s_hintVisible )
    {
        const LookLogic::HintStep st = LookLogic::HintOnFrame(&s_hint, SDL_GetTicks());
        if ( st == LookLogic::HINT_GIVEUP )
            printf("look switch: hint had no room for %u s; not shown, not counted\n", LookLogic::kHintWaitMs / 1000);
        if ( st != LookLogic::HINT_KEEP )
            HideHint();
    }

    // dev aid: UA_LOOK_AT=<frame>[:compare][,<frame>[:compare]...] requests switches / compare screenshots at
    // those mission frames (counted over the run; synthetic keys never reach SDL on macOS). Inert unless set.
    {
        static bool parsed = false;
        static std::vector<std::pair<int, Action>> at;
        static int frames = 0;
        if ( !parsed )
        {
            parsed = true;
            if ( const char *v = getenv("UA_LOOK_AT") )
                for (const char *c = v; *c;)
                {
                    const int f = atoi(c);
                    const char *e = strchr(c, ',');
                    const std::string item(c, e ? (size_t)(e - c) : strlen(c));
                    if ( f > 0 )
                        at.push_back({f, item.find("compare") != std::string::npos ? ACT_COMPARE
                                       : (item.find("keep") != std::string::npos ? ACT_KEEP
#ifdef UA_TEST_HOOKS
                                       : (item.find("restart") != std::string::npos ? ACT_NONE : ACT_TOGGLE))});
#else
                                       : ACT_TOGGLE)});
#endif
                    if ( !e )
                        break;
                    c = e + 1;
                }
        }
        ++frames;
        static int stageAt = getenv("UA_LOOK_STAGE") ? atoi(getenv("UA_LOOK_STAGE")) : 0;
        if ( stageAt > 0 && frames == stageAt )
            StageForTest(yw); // dev aid UA_LOOK_STAGE=<frame> (inert unless set)
        for (const auto &a : at)
            if ( a.first == frames )
            {
                printf("look switch: dev aid UA_LOOK_AT: %s at frame %d\n",
                       a.second == ACT_COMPARE ? "compare" : (a.second == ACT_KEEP ? "keep" : (a.second == ACT_NONE ? "restart" : "switch")), frames);
#ifdef UA_TEST_HOOKS
                // test builds: "<frame>:restart" answers RESTART NOW as the menu's box does
                if ( a.second == ACT_NONE )
                {
                    RestartForLook(yw);
                    continue;
                }
#endif
                if ( a.second == ACT_KEEP )
                {
                    // as the menu row: opens the menu's RESTART NOW TO FINISH? box when the interface must follow
                    if ( KeepFromMenu(yw) )
                        yw->OpenRestartBox();
                }
                else
                    Request(a.second);
            }
    }

    if ( s_phase == PH_IDLE )
    {
        const Action a = s_request;
        s_request = ACT_NONE;
        if ( a == ACT_NONE )
            return;
        if ( !Available(yw) )
        {
            Skirmish::RefuseLook(a == ACT_COMPARE ? "Shift+F10 compare" : (a == ACT_KEEP ? "keep this look" : "F10 switch"));
            Message(yw, Locale::Text::Advanced(Locale::ADV_LOOK_UNAVAIL));
            return;
        }
        if ( !UnitAlive(yw) )
            return; // between a unit's death and the next one, or on a missile camera: no snapshot then
        if ( BeamInProgress(yw) )
        {
            Message(yw, Locale::Text::Advanced(Locale::ADV_LOOK_BEAM));
            return;
        }
        if ( a == ACT_TOGGLE )
        {
            const int from = GfxSettings::LookPeek();
            LookSnapshot::SetStep("toggle");
            if ( !LookSnapshot::Take(yw) )
            {
                Message(yw, Locale::Text::Advanced(Locale::ADV_LOOK_FAILED));
                return;
            }
            const LookSnapshot::Result r = LookSnapshot::Reload(yw, OtherLook(), from);
            LookSnapshot::Drop();
            if ( r == LookSnapshot::TARGET )
                Message(yw, Fill(Locale::Text::Advanced(Locale::ADV_LOOK_NOW), LookName(ReforgedNow()), KeyName()));
            else if ( r == LookSnapshot::FAILED )
                LostMessage(yw);
            else
                Message(yw, Locale::Text::Advanced(Locale::ADV_LOOK_FAILED));
            return;
        }
        // compare: hold, let the hint / menu leave the screen, then capture
        s_phase = PH_CMP_WAIT_A;
        s_phaseFrames = 0;
        s_stepOnce = false;
        s_cmpPeek = GfxSettings::LookPeek();
        s_cmpT0 = SDL_GetTicks();
        printf("look switch: compare screenshot started (look %s)\n", GfxSettings::PresetKey(GfxSettings::LookPreset()));
        return;
    }

    s_phaseFrames++;
    s_stepOnce = false; // the step after a reload has run (Frame comes after the frame's Process)
    switch ( s_phase )
    {
    case PH_CMP_WAIT_A:
        if ( s_phaseFrames >= kSettleFrames )
        {
            s_shotAReforged = ReforgedNow();
            if ( !Capture(&s_shotA, &s_shotW, &s_shotH) )
                return AbortCompare(yw, "no frame to read");
            LookSnapshot::SetStep("take");
            if ( !LookSnapshot::Take(yw) )
                return AbortCompare(yw, "snapshot not written");
            s_phase = PH_CMP_SWAP1;
        }
        break;
    case PH_CMP_SWAP1:
    {
        LookSnapshot::SetStep("swap1");
        const LookSnapshot::Result r = LookSnapshot::Reload(yw, OtherLook(), s_cmpPeek);
        if ( r == LookSnapshot::TARGET )
        {
            s_phase = PH_CMP_WAIT_B;
            s_phaseFrames = 0;
        }
        else if ( r == LookSnapshot::FAILED ) // recovery checkpoint kept, the mission ends as a failed Load
        {
            AbortCompare(nullptr, "no look could be loaded");
            LostMessage(yw);
        }
        else // RECOVERED: back in the player's look from the checkpoint; NOCHANGE: untouched
            return AbortCompare(yw, "the other look did not load");
        break;
    }
    case PH_CMP_WAIT_B:
        // UA_LOOK_FAULT=exit (regression runs only): the mission ends during the temporary look
        if ( s_phaseFrames == 1 && LookSnapshot::FaultKnob("exit") )
        {
            printf("look switch: fault knob: mission end during the temporary look\n");
            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
            break;
        }
        if ( s_phaseFrames >= kSettleFrames )
        {
            int w = 0, h = 0;
            if ( !Capture(&s_shotB, &w, &h) || w != s_shotW || h != s_shotH )
            {
                printf("look switch: compare screenshot: second frame missing or another size\n");
                s_shotB.clear();
            }
            s_phase = PH_CMP_SWAP2;
        }
        break;
    case PH_CMP_SWAP2:
    {
        // back to the player's look from the original checkpoint (the step taken in the other look is discarded;
        // the checkpoint's checked bytes are written back if its files went missing)
        LookSnapshot::SetStep("swap2");
        const LookSnapshot::Result r = LookSnapshot::Reload(yw, s_cmpPeek, s_cmpPeek);
        if ( r == LookSnapshot::NOCHANGE ) // cannot even be put back on disk: never resume the advanced moment
            LookSnapshot::Abandon(yw);
        const bool restored = (r == LookSnapshot::TARGET || r == LookSnapshot::RECOVERED) && GfxSettings::LookPeek() == s_cmpPeek;
        const bool both = !s_shotA.empty() && !s_shotB.empty();
        LookSnapshot::Drop();
        s_phase = PH_IDLE;
        printf("look switch: compare screenshot: %s, %u ms with the mission held (2 reloads)\n",
               restored && both ? "both looks taken, player's look restored" : "NOT complete", SDL_GetTicks() - s_cmpT0);
        if ( restored && both )
            StartWrite();
        else
        {
            s_shotA.clear();
            s_shotB.clear();
            if ( r == LookSnapshot::FAILED || r == LookSnapshot::NOCHANGE )
                LostMessage(yw);
            else
                Message(yw, Locale::Text::Advanced(Locale::ADV_LOOK_CMPFAIL));
        }
        break;
    }
    default:
        s_phase = PH_IDLE;
        break;
    }
}

// the hint's 1998 box: two text rows, bw wide, its top-left at (cx, cy) as centre offsets
static void HintSeq(NC_STACK_ypaworld *yw, CmdStream *box, int cx, int cy, int bw, const std::string &l1, const std::string &l2)
{
    box->reserve(1024);
    FontUA::reset_tileset(box, 0);
    FontUA::set_center_xpos(box, cx);
    FontUA::set_center_ypos(box, cy);
    FontUA::set_yheight(box, yw->_fontBorderH);
    FontUA::store_s8(box, 'u');
    FontUA::op17(box, bw - yw->_fontBorderW);
    FontUA::store_s8(box, 'v');
    FontUA::store_s8(box, 'w');
    FontUA::next_line(box);
    Row(yw, box, bw, l1);
    Row(yw, box, bw, l2);
    FontUA::reset_tileset(box, 0);
    FontUA::set_yoff(box, yw->_guiTiles[0]->h - yw->_fontBorderH);
    FontUA::store_s8(box, 'x');
    FontUA::op17(box, bw - yw->_fontBorderW);
    FontUA::store_s8(box, 'y');
    FontUA::store_s8(box, 'z');
    FontUA::set_end(box);
}

static bool DrawHint(NC_STACK_ypaworld *yw);

// the hint's first time on screen this mission: counted (one of its kHintMaxShows), its 12 s start now
static void HintDrawn(bool drawn)
{
    if ( LookLogic::HintOnDraw(&s_hint, drawn, SDL_GetTicks()) != LookLogic::HINT_COUNT )
        return;
    LookLogic::NoteHintShown(&s_prefs);
    SavePrefs();
    printf("look switch: hint shown (%d of %d)\n", s_prefs.hintShown, LookLogic::kHintMaxShows);
}

// UA_2D_STATS=1 (measurements): the hint's own draw time per frame while it shows, one line a second
void Draw(NC_STACK_ypaworld *yw, bool menuOpen)
{
    if ( !s_hintVisible || menuOpen || s_phase != PH_IDLE )
        return;
    static int stats = -1;
    if ( stats < 0 ) { const char *v = getenv("UA_2D_STATS"); stats = (v && v[0] == '1') ? 1 : 0; }
    if ( !stats )
    {
        HintDrawn(DrawHint(yw));
        return;
    }
    const uint64_t t0 = SDL_GetPerformanceCounter();
    HintDrawn(DrawHint(yw));
    const uint64_t t1 = SDL_GetPerformanceCounter();
    static double sum = 0, last = 0;
    static int n = 0;
    sum += (t1 - t0) * 1000.0 / SDL_GetPerformanceFrequency();
    n++;
    const double now = t1 * 1000.0 / SDL_GetPerformanceFrequency();
    if ( now - last >= 1000.0 )
    {
        printf("2d-stats: t=%.0f hint draw %.3f ms/frame over %d frames\n", now, sum / n, n);
        sum = 0;
        n = 0;
        last = now;
    }
}

// a card's place this frame (the hint, a tip card): clear of everything else on the playfield (DisplayFit::PlaceCard).
// want = the card as seen (its box and margin, not the panel texture's transparent border on the right, which may
// run past the screen edge).
// false = no clear spot: not drawn this frame. Not in VR (its panel layout is its own, and the notice is not drawn there).
// pw = the panel texture's width (what 0.8.6 placed). With no clear spot anywhere the card may still be drawn where 0.8.6
// put the F10 card, but only where that crosses none of this frame's texts and not the notice (DisplayFit::LegacyFallback,
// the same rule for both cards); else it waits.
static bool CardPlace(NC_STACK_ypaworld *yw, DisplayFit::CardSpot *st, const DisplayLayout::Box &want, int pw,
                      DisplayLayout::Box *out)
{
    if ( GFX::Engine.VRMode() )
    {
        *out = want;
        return true;
    }
    DisplayLayout::Box avoid[10];
    int nWin = 0;
    const int n = ::yw_CardAvoidBoxes(yw, avoid, 10, &nWin);
    const DisplayLayout::Box notice = ::yw_SaveNoticeBox(yw);
    const DisplayLayout::Box area(0, yw->_upScreenBorder, yw->_screenSize.x,
                                  yw->_screenSize.y - yw->_downScreenBorder - yw->_upScreenBorder);
    const int gap = yw->_fontH / 2;
    DisplayLayout::Box legacy;
    const bool fallback = DisplayFit::LegacyFallback(DisplayLayout::Box(want.x, want.y, pw, want.h), want.w, want.h, area,
                                                     notice, avoid, nWin, avoid + nWin, n - nWin, gap, &legacy);
    return DisplayFit::PlaceCard(st, want, area, notice, avoid, n, gap, SDL_GetTicks(), kCardSettleMs, out,
                                 fallback ? &legacy : nullptr);
}

static bool DrawHint(NC_STACK_ypaworld *yw)
{
    const std::string l1 = Fill(Locale::Text::Advanced(Locale::ADV_LOOK_HINT1), KeyName());
    const std::string l2 = Fill(Locale::Text::Advanced(Locale::ADV_LOOK_HINT2), CompareKeyName());
    // as wide as its text (at least 60 % of the screen), never wider than the screen (a long translation
    // is cut at the box's edge like any 1998 list row)
    const int bw = std::min(yw->_screenSize.x - 4 * yw->_fontBorderW,
                            std::max(yw->_screenSize.x * 6 / 10,
                                     std::max(yw->_guiTiles[0]->GetWidth(l1), yw->_guiTiles[0]->GetWidth(l2)) + 4 * yw->_fontBorderW));
    int bx = (yw->_screenSize.x - bw) / 2;
    int by = yw->_upScreenBorder + yw->_fontH * 3;
    const int m = 4;
    const int pw = (bw + 64 + 2 * m + 1) & ~1, ph = (2 * yw->_guiTiles[0]->h + 2 * yw->_fontBorderH + 2 * m + 9) & ~1;
    {
        // never over an open window, the message lines, the frame rate, the destruction caption, the tooltip or a save
        // notice: its real panel bounds, at its own place or moved clear; no clear spot = not drawn this frame
        DisplayLayout::Box spot;
        if ( !CardPlace(yw, &s_hintSpot, DisplayLayout::Box(bx - m, by - m, bw + 2 * m, ph), pw, &spot) )
            return false;
        bx = spot.x + m;
        by = spot.y + m;
    }

    // Drawn once into its own texture and shown as one quad (GFX PanelShow): the same box, without
    // re-rasterising its text and refilling its tiles every frame. The panel is the box plus a margin
    // (its right corner pieces and a transparent border for the texture filter).
    CmdStream panel;
    HintSeq(yw, &panel, m - pw / 2, m - ph / 2, bw, l1, l2);
    if ( GFX::Engine.PanelShow(panel, pw, ph, bx - m, by - m) )
        return true;

    CmdStream box;
    HintSeq(yw, &box, bx - yw->_screenSize.x / 2, by - yw->_screenSize.y / 2, bw, l1, l2);
    GFX::Engine.ProcessDrawSeq(box);
    return true;
}

void TipCardGone()
{
    s_tipSpot = DisplayFit::CardSpot();
}

bool HintVisible()
{
    return s_hintVisible;
}

// the tip card's box: like HintSeq, the second row only when there is one
static void CardSeq(NC_STACK_ypaworld *yw, CmdStream *box, int cx, int cy, int bw, const std::vector<std::string> &lines)
{
    box->reserve(1024);
    FontUA::reset_tileset(box, 0);
    FontUA::set_center_xpos(box, cx);
    FontUA::set_center_ypos(box, cy);
    FontUA::set_yheight(box, yw->_fontBorderH);
    FontUA::store_s8(box, 'u');
    FontUA::op17(box, bw - yw->_fontBorderW);
    FontUA::store_s8(box, 'v');
    FontUA::store_s8(box, 'w');
    FontUA::next_line(box);
    for (const std::string &l : lines)
        Row(yw, box, bw, l);
    FontUA::reset_tileset(box, 0);
    FontUA::set_yoff(box, yw->_guiTiles[0]->h - yw->_fontBorderH);
    FontUA::store_s8(box, 'x');
    FontUA::op17(box, bw - yw->_fontBorderW);
    FontUA::store_s8(box, 'y');
    FontUA::store_s8(box, 'z');
    FontUA::set_end(box);
}

// The width of a card / caption line: the 1998 tile font's measure, or the menu font's (TTF) when that is wider.
// Russian and Japanese are drawn with their TTF font, whose glyphs the 1998 tiles do not measure, so a long
// translated line ran past its box. Never narrower than before; VR keeps the 1998 measure.
static int yw_TipLineWidth(NC_STACK_ypaworld *yw, const std::string &t)
{
    const int w = yw->_guiTiles[0]->GetWidth(t);
    if ( t.empty() || GFX::Engine.VRMode() )
        return w;
    return std::max(w, GFX::Engine.TextWidth(t));
}

bool DrawTipCard(NC_STACK_ypaworld *yw, const std::string &l1, const std::string &l2)
{
    if ( l2.empty() )
        return DrawTipCardLines(yw, {l1});
    return DrawTipCardLines(yw, {l1, l2});
}

bool DrawTipCardLines(NC_STACK_ypaworld *yw, const std::vector<std::string> &lines)
{
    if ( !yw || lines.empty() || lines[0].empty() )
        return false;
    const int rows = (int)lines.size();
    int widest = 0;
    for (const std::string &l : lines)
        widest = std::max(widest, yw_TipLineWidth(yw, l));
    const int bw = std::min(yw->_screenSize.x - 4 * yw->_fontBorderW,
                            std::max(yw->_screenSize.x * 6 / 10, widest + 4 * yw->_fontBorderW));
    int bx = (yw->_screenSize.x - bw) / 2;
    int by = yw->_upScreenBorder + yw->_fontH * 3;
    const int m = 4;
    const int pw = (bw + 64 + 2 * m + 1) & ~1, ph = (rows * yw->_guiTiles[0]->h + 2 * yw->_fontBorderH + 2 * m + 9) & ~1;
    {
        // the same obstacles as the hint (CardPlace)
        DisplayLayout::Box spot;
        if ( !CardPlace(yw, &s_tipSpot, DisplayLayout::Box(bx - m, by - m, bw + 2 * m, ph), pw, &spot) )
            return false;
        bx = spot.x + m;
        by = spot.y + m;
    }
    CmdStream panel;
    CardSeq(yw, &panel, m - pw / 2, m - ph / 2, bw, lines);
    if ( GFX::Engine.PanelShow(panel, pw, ph, bx - m, by - m) )
        return true;
    CmdStream box;
    CardSeq(yw, &box, bx - yw->_screenSize.x / 2, by - yw->_screenSize.y / 2, bw, lines);
    GFX::Engine.ProcessDrawSeq(box);
    return true;
}

void DrawBench(NC_STACK_ypaworld *yw)
{
    if ( !GfxSettings::BenchCaptionDue() )
        return;
    GfxSettings::BenchCaptionDrawn();
    // one line, or two when a translation is wider than the screen allows (split at the space nearest the middle)
    std::string l1 = Locale::Text::Advanced(Locale::ADV_BENCH_CAPTION), l2;
    const int maxW = yw->_screenSize.x * 94 / 100 - 4 * yw->_fontBorderW;
    if ( yw_TipLineWidth(yw, l1) > maxW )
    {
        size_t best = std::string::npos;
        for (size_t i = 0; i < l1.size(); i++)
            if ( l1[i] == ' ' && (best == std::string::npos ||
                 std::abs((int)i - (int)l1.size() / 2) < std::abs((int)best - (int)l1.size() / 2)) )
                best = i;
        if ( best != std::string::npos )
        {
            l2 = l1.substr(best + 1);
            l1 = l1.substr(0, best);
        }
    }
    const int bw = std::min(yw->_screenSize.x * 94 / 100,
                            std::max(yw->_screenSize.x * 6 / 10, std::max(yw_TipLineWidth(yw, l1), l2.empty() ? 0 : yw_TipLineWidth(yw, l2)) + 4 * yw->_fontBorderW));
    const int bx = (yw->_screenSize.x - bw) / 2;
    const int by = yw->_upScreenBorder + yw->_fontH * 3;
    CmdStream box;
    box.reserve(512);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_center_xpos(&box, bx - yw->_screenSize.x / 2);
    FontUA::set_center_ypos(&box, by - yw->_screenSize.y / 2);
    FontUA::set_yheight(&box, yw->_fontBorderH);
    FontUA::store_s8(&box, 'u');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'v');
    FontUA::store_s8(&box, 'w');
    FontUA::next_line(&box);
    Row(yw, &box, bw, l1);
    if ( !l2.empty() )
        Row(yw, &box, bw, l2);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_yoff(&box, yw->_guiTiles[0]->h - yw->_fontBorderH);
    FontUA::store_s8(&box, 'x');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'y');
    FontUA::store_s8(&box, 'z');
    FontUA::set_end(&box);
    GFX::Engine.ProcessDrawSeq(box);
}

static bool s_benchSkip = false;

void BenchInput(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( !GfxSettings::BenchRunning() || !yw )
        return;
    // dev aid UA_GFX_BENCH_ESC=<frame>: Esc at that benchmark frame (synthetic keys never reach SDL on macOS)
    static int frames = 0;
    const char *dv = getenv("UA_GFX_BENCH_ESC");
    const bool devEsc = dv && atoi(dv) > 0 && ++frames >= atoi(dv);
    if ( devEsc || inpt->KbdLastHit == Input::KC_ESCAPE || inpt->KbdLastDown == Input::KC_ESCAPE )
    {
        inpt->KbdLastHit = Input::KC_NONE;
        inpt->KbdLastDown = Input::KC_NONE;
        inpt->HotKeyID = -1;
        if ( !s_benchSkip )
            printf("gfx: benchmark skipped by the player (Esc)\n");
        s_benchSkip = true; // main.cpp ends the level after the frame (the mission's own state handling runs first)
    }
}

bool TakeBenchSkip()
{
    const bool r = s_benchSkip;
    s_benchSkip = false;
    return r;
}

// ------------------------------------------------------------------ after-win tip

namespace
{
bool s_winTip = false;          // shown on this debriefing
bool s_winTipRecord = false;    // record it for the profile once it was drawn (not a forced preview)
bool s_winTipDrawn = false;
std::string s_winTipProfile;

// a test harness or a scripted run (dev aids that drive the game): the tip is never theirs to use up
bool ScriptedRun()
{
    if ( GfxSettings::HarnessRun() )
        return true;
    const char *keys[] = {"UA_SHOW_BRIEFING", "UA_AUTOSTART_SECONDS", "UA_AUTOSTART_END", "UA_WON_CHOICE", "UA_MENU_AT",
                          "UA_LOOK_AT", "UA_HELP_AT", "UA_HELP_TITLE", "UA_SHOW_OPTIONS", "UA_SHOW_INPUT", "UA_SHOW_CINEMA",
                          "UA_CLICK_AT", "UA_LOOK_STAGE", "UA_REPLAY_WON", "UA_PROFILE_SEQ", "UA_QUIT_AT_TITLE",
                          "UA_KEY_F1_AT", "UA_GAME_INPUT"};
    for (const char *k : keys)
        if ( const char *v = getenv(k) )
            if ( v[0] )
                return true;
    return false;
}

// SAVE/<profile>/wintip.txt as a disk path ("" when the profile folder is not there)
std::string WinTipPath(const std::string &profile)
{
    if ( profile.empty() )
        return "";
    FSMgr::iNode *n = FSMgr::iDir::findNode(correctSeparatorAndExt(Common::Env.ApplyPrefix("save:" + profile)));
    if ( !n || n->getType() != FSMgr::iNode::NTYPE_DIR )
        return "";
    return n->getPath() + "/" + LookLogic::WinTipFileName();
}

bool WinTipSeen(const std::string &path)
{
    FILE *f = path.empty() ? nullptr : fopen(path.c_str(), "rb");
    if ( !f )
        return false;
    std::string text;
    char buf[512];
    size_t n;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 && text.size() < 4096 )
        text.append(buf, n);
    fclose(f);
    return LookLogic::WinTipFileSeen(text);
}
}

void DebriefStarted(NC_STACK_ypaworld *yw, bool won)
{
    s_winTip = s_winTipRecord = s_winTipDrawn = false;
    s_winTipProfile.clear();
#ifndef __ANDROID__
    if ( !yw || !yw->_GameShell )
        return;
    LookLogic::WinTipContext c;
    c.won = won;
    c.desktop = true;
#ifdef UA_VR_ENABLED
    c.desktop = !VR::Active();
#endif
    c.packPresent = GfxSettings::PackPresent();
    c.netGame = yw->_isNetGame || yw->_gameWasNetGame;
    c.harness = ScriptedRun();
    // test aids: UA_WIN_TIP=1 previews it in a scripted run (never recorded); UA_WIN_TIP=record treats the run
    // as a player's (shown and recorded in the profile folder: checks the recording itself)
    const char *force = getenv("UA_WIN_TIP");
    c.forced = force && force[0] == '1';
    if ( force && !strcmp(force, "record") )
        c.harness = false;
    c.keyFree = KeyFree(yw);
    const std::string &profile = yw->_GameShell->UserName;
    const std::string path = WinTipPath(profile);
    if ( !LookLogic::WinTipDue(WinTipSeen(path), c) )
        return;
    s_winTip = true;
    s_winTipRecord = LookLogic::WinTipRecord(c) && !path.empty();
    s_winTipProfile = profile;
    printf("look switch: after-win tip due (profile %s%s)\n", profile.c_str(), s_winTipRecord ? "" : ", preview: not recorded");
#else
    (void)yw;
    (void)won;
#endif
}

void DrawNoticeBox(NC_STACK_ypaworld *yw, const std::string &l1, const std::string &l2, int y)
{
    const int bw = std::min(yw->_screenSize.x - 2 * yw->_fontBorderW,
                            std::max(yw->_guiTiles[0]->GetWidth(l1), yw->_guiTiles[0]->GetWidth(l2)) + 6 * yw->_fontBorderW);
    const int bx = (yw->_screenSize.x - bw) / 2;
    const int by = std::max(0, std::min(y, yw->_screenSize.y - 2 * yw->_fontH - 2 * yw->_fontBorderH));
    CmdStream box;
    HintSeq(yw, &box, bx - yw->_screenSize.x / 2, by - yw->_screenSize.y / 2, bw, l1, l2);
    GFX::Engine.ProcessDrawSeq(box);
}

void DebriefEnded()
{
    s_winTip = false;
}

void DrawWinTip(NC_STACK_ypaworld *yw)
{
    if ( !s_winTip )
        return;
    const std::string l1 = Fill(Locale::Text::Advanced(Locale::ADV_WIN_TIP), KeyName());
    const int bw = std::min(yw->_screenSize.x - 2 * yw->_fontBorderW,
                            yw->_guiTiles[0]->GetWidth(l1) + 6 * yw->_fontBorderW);
    const int bx = (yw->_screenSize.x - bw) / 2;
    const int by = yw->_screenSize.y - 4 * yw->_fontH;
    CmdStream box;
    box.reserve(512);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_center_xpos(&box, bx - yw->_screenSize.x / 2);
    FontUA::set_center_ypos(&box, by - yw->_screenSize.y / 2);
    FontUA::set_yheight(&box, yw->_fontBorderH);
    FontUA::store_s8(&box, 'u');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'v');
    FontUA::store_s8(&box, 'w');
    FontUA::next_line(&box);
    Row(yw, &box, bw, l1);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_yoff(&box, yw->_guiTiles[0]->h - yw->_fontBorderH);
    FontUA::store_s8(&box, 'x');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'y');
    FontUA::store_s8(&box, 'z');
    FontUA::set_end(&box);
    GFX::Engine.ProcessDrawSeq(box);

    // used up only once the player had it on screen (not when the debriefing was left during its zoom)
    if ( !s_winTipDrawn )
    {
        s_winTipDrawn = true;
        bool saved = false;
        if ( s_winTipRecord )
        {
            // through the game's own save path (indexed + atomic, as the saves): a profile deleted later in this
            // session finds it in its folder and takes it along
            saved = !WinTipPath(s_winTipProfile).empty() &&
                    uaReplaceFile("save:" + s_winTipProfile + "/" + LookLogic::WinTipFileName(), LookLogic::WinTipFileText());
        }
        printf("look switch: after-win tip shown (profile %s, %s)\n", s_winTipProfile.c_str(),
               !s_winTipRecord ? "preview, not recorded" : (saved ? "recorded in the profile folder" : "NOT recorded: profile folder not writable"));
    }
}

// Esc menu rows (Title Case like the 1998 rows; the row says what a click does). They name the
// key only while it works (a player who bound F10 to something keeps it).

std::string MenuLookLabel(NC_STACK_ypaworld *yw)
{
    const std::string s = Locale::Text::Advanced(ReforgedNow() ? Locale::ADV_MENU_TO_1998 : Locale::ADV_MENU_TO_REFORGED);
    return KeyFree(yw) ? s + " (" + KeyName() + ")" : s;
}

std::string MenuCompareLabel(NC_STACK_ypaworld *yw)
{
    const std::string s = Locale::Text::Advanced(Locale::ADV_MENU_COMPARE);
    return KeyFree(yw) ? s + " (" + CompareKeyName() + ")" : s;
}

std::string MenuHintLabel()
{
    // desktop: "Show the F10 tip in missions" (the look key as it is bound now); the Quest / VR menus keep their text
    bool desktop = true;
#ifdef __ANDROID__
    desktop = false;
#endif
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        desktop = false;
#endif
    std::string row = Locale::Text::Advanced(desktop ? Locale::ADV_MENU_TIPROW2 : Locale::ADV_MENU_TIPROW);
    const size_t k = row.find("%s");
    if ( k != std::string::npos )
        row.replace(k, 2, KeyName());
    return row + ": " + Locale::Text::Advanced(Prefs().hintOn ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF);
}

bool KeepAvailable(NC_STACK_ypaworld *yw)
{
    return Available(yw) && s_phase == PH_IDLE && GfxSettings::LookPeek() != GfxSettings::PRESET_NONE;
}

bool KeepFromMenu(NC_STACK_ypaworld *yw)
{
    if ( Skirmish::RefuseLook("keep this look") )
    {
        Message(yw, Locale::Text::Advanced(Locale::ADV_LOOK_UNAVAIL));
        return false;
    }
    if ( !KeepAvailable(yw) )
        return false;
    const int kept = GfxSettings::KeepLook();
    if ( kept == GfxSettings::KEEP_NONE )
        return false;
    // cutscenes follow the look (unless the player chose them): from the next one on, whatever the restart answer
    const bool hd = GfxSettings::VideosHd((yw->_preferences & World::PREF_MOVIEHD) != 0);
    System::TMovie::SetHDEnabled(hd);
    printf("look switch: cutscenes now %s\n", hd ? "HD (Reforged)" : "1998");
    if ( kept == GfxSettings::KEEP_NOT_SAVED || GfxSettings::UnsavedChanges() )
        return false;   // the saving-failed notice is up: no restart (a new start would bring the old look back)
    if ( HDTex::UiRestartPending() )
        return true;
    Message(yw, Fill(Locale::Text::Advanced(Locale::ADV_LOOK_KEPT), LookName(ReforgedNow())));
    return false;
}

void RestartForLook(NC_STACK_ypaworld *yw)
{
    if ( Skirmish::RefuseLook("restart now") )
    {
        Message(yw, Locale::Text::Advanced(Locale::ADV_LOOK_UNAVAIL));
        return; // no resume file, no restart
    }
    const std::string user = (yw && yw->_GameShell) ? yw->_GameShell->UserName : std::string();
    if ( !yw || !LookSnapshot::WriteResume(yw, user) )
    {
        // the mission cannot be kept: no restart (it would lose the mission); the look waits for the next start
        if ( yw )
            Message(yw, Locale::Text::Advanced(Locale::ADV_RESTART_NOTE));
        return;
    }
    AppRestart::Request("keep this look: the interface follows the look");
    yw->_levelInfo.State = TLevelInfo::STATE_ABORTED; // back to the menu, which quits and starts again
}

void ToggleHint()
{
    Prefs();
    s_prefs.hintOn = !s_prefs.hintOn;
    if ( s_prefs.hintOn )
        s_prefs.hintShown = 0; // turned back on: show it again the next few times
    else
        HideHint();
    SavePrefs();
    printf("look switch: hint %s\n", s_prefs.hintOn ? "on" : "off");
}

}
