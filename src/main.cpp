#define GLOBAL
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif
#include "import_page.h"
#include "system/fsmgr.h"
#include "reforge.h"
#include "system/system.h"
#include "dev_input.h"
#include "soak_aid.h"
#include "skirmish.h"
#include "env.h"
#include "system/perf.h"

#include "includes.h"
#include "system/gfx.h"
#include "system/inpt.h"
#include "winp.h"
#include "pad_page.h"
#ifndef __ANDROID__
#include "stick_page.h"
#endif
#include "wintimer.h"

#include "ade.h"
#include "area.h"
#include "amesh.h"
#include "bitmap.h"
#include "bmpAnm.h"
#include "base.h"
#include "ilbm.h"
#include "particle.h"
#include "embed.h"
#include "network.h"
#include "windp.h"
#include "ypabact.h"
#include "ypatank.h"
#include "ypacar.h"
#include "ypaflyer.h"
#include "yparobo.h"
#include "ypaufo.h"
#include "3ds.h"
#include "image.h"


#include "font.h"
#include "yw.h"
#include "yw_net.h"

#include "button.h"



#include "gui/widget.h"
#include "gui/uawidgets.h"
#include "gui/uamsgbox.h"
#include "gui/uaempty.h"
#include "system/movie.h"
#include "look_switch.h"
#include "newcomer.h"
#include "cinema_page.h"
#include "skirmish_page.h"
#include "coop_chat.h"
#include "coop_ping.h"
#include "coop_diag.h"
#include "coop_page.h"
#include "coop_save_net.h"
#include "net_helper_game.h"
#include "system/inivals.h"
#include "obj3d.h"
#include "aituning.h"
#include "gfxsettings.h"
#include "app_restart.h"
#include "join_link.h"
#include "game_clock.h"
#ifdef UA_TEST_HOOKS
extern uint32_t bact_id;   // yw.cpp: the next unit id of a mission
extern int ypabact_id;     // ypabact.cpp: the next object id
#endif
#include "save_safety.h"
#include "start_profile.h"
#include "test_probes.h"
#include "usage_stats.h"
#include <atomic>
#include "version.h"
#include "help_link.h"
#include "url_opener.h"
#include "report_box.h"
#include "teammate_link.h"
#include "background_mode.h"
#include "frame_limit.h"
#include "frame_pacer.h"
#include <ctime>

void yw_JoinLinkNoteRestart();   // yw_func2.cpp: a join link answered before RESTART NOW (src/join_link.h)
void yw_UrlOpenFailed(NC_STACK_ypaworld *yw, const std::string &url); // yw_func2.cpp (yw_internal.h)


#ifdef _WIN32
// Laptops with two GPUs: ask the NVIDIA (Optimus) and AMD (PowerXpress) drivers for the fast one. The drivers
// look these two exports up in the game's own .exe; without them the game runs on the integrated GPU.
extern "C"
{
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

int dword_513638 = 0;
static bool g_quitSaved = false; // Quit already saved the profile (or the player chose to leave without)
int dword_51362C = 0;
int dword_513630 = 0;
std::string buildDate;

int tform_inited = 0;
int audio_inited = 0;
int input_inited = 0;

enum GAME_SCREEN_MODE {
    GAME_SCREEN_MODE_UNKNOWN = 0,
    GAME_SCREEN_MODE_MENU = 1,
    GAME_SCREEN_MODE_GAME = 2,
    GAME_SCREEN_MODE_REPLAY = 3
};

GAME_SCREEN_MODE GameScreenMode;
UserData userdata;

// Dev aid: UA_FF_SELFTEST=1 walks the legacy force-feedback effects in order
// once a level is running. The engine only fires these while the player is
// driving a vehicle (the host station robo has no engine effect at all), so
// without this the pad mapping could not be exercised — or felt — without a
// full hands-on session. Inert unless the variable is set.
static void FFSelfTest()
{
    static int enabled = -1;

    if ( enabled < 0 )
    {
        const char *v = getenv("UA_FF_SELFTEST");
        enabled = ( v && v[0] && strcmp(v, "0") != 0 ) ? 1 : 0;
    }

    if ( enabled <= 0 )
        return;

    struct Step { uint8_t state; uint8_t eff; float p1, p2; uint32_t holdMs; };

    static const Step script[] = {
        { Input::FF_STATE_START,  Input::FF_TYPE_TANKENGINE, 0.40, 0.00, 1200 }, // idle tank
        { Input::FF_STATE_UPDATE, Input::FF_TYPE_TANKENGINE, 0.40, 1.00, 1200 }, // tank at speed
        { Input::FF_STATE_STOP,   Input::FF_TYPE_TANKENGINE, 0.00, 0.00,  600 },
        { Input::FF_STATE_START,  Input::FF_TYPE_JETENGINE,  0.75, 1.00, 1200 },
        { Input::FF_STATE_STOP,   Input::FF_TYPE_JETENGINE,  0.00, 0.00,  600 },
        { Input::FF_STATE_START,  Input::FF_TYPE_HELIENGINE, 0.50, 0.50, 1200 },
        { Input::FF_STATE_STOP,   Input::FF_TYPE_HELIENGINE, 0.00, 0.00,  600 },
        { Input::FF_STATE_START,  Input::FF_TYPE_MINIGUN,    0.00, 0.00,  900 },
        { Input::FF_STATE_STOP,   Input::FF_TYPE_MINIGUN,    0.00, 0.00,  600 },
        { Input::FF_STATE_START,  Input::FF_TYPE_MISSILEFIRE,0.00, 0.00,  700 },
        { Input::FF_STATE_START,  Input::FF_TYPE_GRENADEFIRE,0.00, 0.00,  700 },
        { Input::FF_STATE_START,  Input::FF_TYPE_BOMBFIRE,   0.00, 0.00,  700 },
        { Input::FF_STATE_START,  Input::FF_TYPE_COLLISION,  0.80, 0.00,  700 },
        { Input::FF_STATE_START,  Input::FF_TYPE_SHAKE,      0.90, 400.0, 900 },
        { Input::FF_STATE_STOP,   Input::FF_TYPE_ALL,        0.00, 0.00,    0 },
    };

    static size_t step = 0;
    static uint32_t nextAt = 0;

    if ( step >= sizeof(script)/sizeof(script[0]) )
        return;

    uint32_t now = SDL_GetTicks();

    if ( nextAt && now < nextAt )
        return;

    const Step &s = script[step];

    // FF_TYPE_SHAKE takes (power, duration, dirX, dirY); everything else
    // takes at most (magnitude, period) — p2 carries whichever it needs.
    Input::Engine.ForceFeedback(s.state, s.eff, s.p1, s.p2);

    nextAt = now + s.holdMs;
    step++;
}

// ---------------------------------------------------------------------------
// Dev aid (inert unless the env vars are set): drive a real, in-process level
// SEQUENCE so a render bug that only shows on the SECOND map can be reproduced
// unattended.
//
//   UA_AUTOSTART_LEVEL=1,2      play level 1, then level 2, in ONE process
//   UA_AUTOSTART_SECONDS=25     end the running level after 25 s of gameplay
//   UA_AUTOSTART_END=won|lost|quit|restart   how it ends (usage-stats tests; unset = as below):
//                               won = COMPLETED, lost = host station marked destroyed + ABORTED,
//                               quit = ABORTED, restart = RESTART (then the timer runs again)
//
// The timeout takes the engine's OWN level-end path (STATE_COMPLETED when the
// level has a gate, else STATE_ABORTED), so the between-mission movie, the
// debrief and the shell all run exactly as they do for a human player. With
// only one id in the list this behaves as it always has.
// ---------------------------------------------------------------------------
namespace {

std::vector<int> AutostartLevels()
{
    static std::vector<int> ids;
    static bool parsed = false;

    if ( parsed )
        return ids;

    parsed = true;

    const char *lvl = getenv("UA_AUTOSTART_LEVEL");
#ifdef UA_TEST_HOOKS
    // a skirmish test game (skirmish.h) starts its map the same way
    if ( !lvl && Skirmish::MapToStart(ypaworld) > 0 )
    {
        // UA_SKIRMISH_BEFORE=<level>: an ordinary mission before it in the same process (campaign state, then a skirmish)
        if ( const char *before = getenv("UA_SKIRMISH_BEFORE") )
        {
            const int id = atoi(before);
            if ( id > 0 && id < 256 )
                ids.push_back(id);
        }
        ids.push_back(Skirmish::MapToStart(ypaworld));
        // UA_SKIRMISH_THEN=<level>: an ordinary mission after it in the same process (isolation checks)
        if ( const char *then = getenv("UA_SKIRMISH_THEN") )
        {
            const int id = atoi(then);
            if ( id > 0 && id < 256 )
                ids.push_back(id);
        }
        return ids;
    }
#endif
    if ( !lvl )
        return ids;   // the first-launch benchmark is started from the title menu (BenchFromTitle)

    std::string v(lvl);
    size_t at = 0;
    while ( at <= v.size() )
    {
        size_t comma = v.find(',', at);
        std::string tok = v.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        int id = atoi(tok.c_str());
        if ( id > 0 && id < 256 )
            ids.push_back(id);
        if ( comma == std::string::npos )
            break;
        at = comma + 1;
    }

    return ids;
}

size_t autostartNext = 0;
int autostartWait = 90;

void AutostartLevelTimeout()
{
    static int limitMs = -1;
    if ( limitMs < 0 )
    {
        const char *v = getenv("UA_AUTOSTART_SECONDS");
        limitMs = (v && v[0]) ? atoi(v) * 1000 : 0;
    }

    // Esc during the graphics benchmark: the level ends now (left early: the benchmark's own rules decide)
    if ( GfxSettings::BenchRunning() && LookSwitch::TakeBenchSkip() &&
         ypaworld->GetLevelInfo().State == TLevelInfo::STATE_PLAYING )
    {
        GfxSettings::BenchSkip();   // nothing saved, whatever was measured (left-early rules)
        ypaworld->GetLevelInfo().State = TLevelInfo::STATE_ABORTED;
        printf("[SEQ] level %d: benchmark skipped (Esc)\n", ypaworld->GetLevelInfo().LevelID);
        return;
    }

    // The graphics benchmark level ends itself; never any later level.
    int limit = limitMs;
    if ( limit <= 0 && GfxSettings::BenchRunning() )
        limit = GfxSettings::BenchSeconds() * 1000;

    if ( limit <= 0 )
        return;

    TLevelInfo &li = ypaworld->GetLevelInfo();

    if ( li.State != TLevelInfo::STATE_PLAYING )
        return;

    static uint32_t startedAt = 0;
    static int lastLevel = -1;

    if ( lastLevel != li.LevelID )
    {
        lastLevel = li.LevelID;
        startedAt = SDL_GetTicks();
        return;
    }

    if ( (int)(SDL_GetTicks() - startedAt) < limit )
        return;

    static std::string endAs = getenv("UA_AUTOSTART_END") ? getenv("UA_AUTOSTART_END") : "";
    if ( !endAs.empty() && !GfxSettings::BenchRunning() )
    {
        if ( endAs == "won" ) { li.GateCompleteID = 0; li.State = TLevelInfo::STATE_COMPLETED; }
        else if ( endAs == "lost" ) { ypaworld->_playerHSDestroyed = true; li.State = TLevelInfo::STATE_ABORTED; }
        else if ( endAs == "restart" ) li.State = TLevelInfo::STATE_RESTART;
        else li.State = TLevelInfo::STATE_ABORTED;
        printf("[SEQ] level %d: forced end '%s' after %d ms\n", li.LevelID, endAs.c_str(), limit);
        if ( endAs == "restart" ) endAs = "quit"; // the restarted level then ends as quit
    }
    // The benchmark never completes a level (no campaign progress from it).
    else if ( !li.Gates.empty() && !GfxSettings::BenchRunning() )
    {
        li.GateCompleteID = 0;
        li.State = TLevelInfo::STATE_COMPLETED;
        printf("[SEQ] level %d: forced COMPLETED after %d ms\n", li.LevelID, limit);
    }
    else
    {
        li.State = TLevelInfo::STATE_ABORTED;
        printf("[SEQ] level %d: forced ABORTED after %d ms (no gates)\n", li.LevelID, limit);
    }
    fflush(stdout);

    lastLevel = -1;
}

}

// ------------------------------------------------------------------ anonymous usage stats (opt-in)
// docs/usage-stats.md. Every call is a cheap no-op while the player hasn't said yes.
#ifndef UA_BUILD_ID
#define UA_BUILD_ID "dev"
#endif
std::string yw_UsageStatsCaption(); // yw_func2.cpp
void yw_UsageStatsToggle();
std::atomic<int> g_statsMaterialMapsMissing{0}; // obj3d.cpp: "material map ... not loaded"
std::atomic<int> g_statsShaderFailures{0};      // gfx.cpp: a shader that did not compile
std::atomic<int> g_statsAudioFailed{0};         // wrapal.cpp: no audio device

namespace
{
uint64_t s_statsFrameLast = 0;
int s_statsMaterialReported = 0, s_statsShaderReported = 0;
int s_statsPresetSeen = -1000; // the GfxSettings preset last told to NotePreset

// the Graphics preset as one of the five values the server takes (VR: New Look = high, Original = original;
// desktop with no preset chosen yet: high with the Reforge pack, else original)
const char *StatsPreset()
{
    GfxSettings::Init();
    // the look in force: the player's preset, or the look switch's peek (F10)
    switch ( LookSwitch::PlayerPeek() != GfxSettings::PRESET_NONE ? LookSwitch::PlayerPeek() : GfxSettings::GetPreset() )
    {
    case GfxSettings::PRESET_ORIGINAL: return "original";
    case GfxSettings::PRESET_LOW: return "low";
    case GfxSettings::PRESET_MEDIUM: return "medium";
    case GfxSettings::PRESET_HIGH: return "high";
    case GfxSettings::PRESET_ULTRA: return "ultra";
    case GfxSettings::PRESET_VR: return "high";
    case GfxSettings::PRESET_VRCLASSIC: return "original";
    default:
    {
        const char *hd = getenv("UA_HDMODELS_DIR");
        return (hd && hd[0]) ? "high" : "original";
    }
    }
}

// counted problems: reported once (with how many) when they first show up
void StatsReportCounts(int level)
{
    const int mm = g_statsMaterialMapsMissing.load();
    if ( mm > 0 && !s_statsMaterialReported )
    {
        s_statsMaterialReported = mm;
        UsageStats::Error("material_map_missing", mm, StatsPreset(), level);
    }
    const int sh = g_statsShaderFailures.load();
    if ( sh > 0 && !s_statsShaderReported )
    {
        s_statsShaderReported = sh;
        UsageStats::Error("shader_load_failed", sh, StatsPreset(), level);
    }
}

#if !defined(__ANDROID__)
static bool s_openOk = true;         // the last StatsOpenUrl result
static std::string s_openUrl;        // ... and its address
bool StatsOpenUrl(const std::string &url)
{
    s_openUrl = url;
    s_openOk = false;
    // test aid: UA_OPEN_URL_FAIL=1 = the system opener reports a failure (the message the player then sees)
    if ( const char *f = getenv("UA_OPEN_URL_FAIL") )
        if ( f[0] == '1' )
        {
            printf("open url: dev aid UA_OPEN_URL_FAIL: %s not opened\n", url.c_str());
            return false;
        }
    // test runs: UA_OPEN_URL_LOG=<file> notes the address instead of opening a browser window
    if ( const char *log = getenv("UA_OPEN_URL_LOG") )
        if ( log[0] )
        {
            FILE *f = fopen(log, "a");
            if ( !f )
                return false;
            fprintf(f, "%s\n", url.c_str());
            fclose(f);
            s_openOk = true;
            return true;
        }
#if defined(__linux__)
    // SDL_OpenURL runs xdg-open and may report success when it is missing: then show the address instead
    if ( !UrlOpener::UnixOpenerAvailable(getenv("PATH")) )
    {
        printf("open url: no %s on PATH (xdg-utils not installed), %s not opened\n", UrlOpener::kUnixOpener,
               url.c_str());
        return false;
    }
#endif
    s_openOk = SDL_OpenURL(url.c_str()) == 0;
    if ( !s_openOk )
        printf("open url: the system could not open %s (%s)\n", url.c_str(), SDL_GetError());
    return s_openOk;
}
#endif

void StatsStart()
{
#if defined(__ANDROID__)
    const char *app = "vr", *platform = "quest";
#elif defined(__APPLE__)
    const char *app = "desktop", *platform = "mac";
#elif defined(_WIN32)
    const char *app = "desktop", *platform = "windows";
#elif defined(__linux__)
    const char *app = "desktop", *platform = "linux";
#else
    return; // other platforms never send
#endif
#if !defined(__ANDROID__)
    UsageStats::SetUrlOpener(StatsOpenUrl); // the Quest app registers its own (an Android VIEW intent)
#endif
    UsageStats::Init(std::string(), app, platform, Common::PortVersion, UA_BUILD_ID);
    UsageStats::SetCrashContext(StatsPreset(), -1);
    const char *gpu = (const char *)glGetString(GL_RENDERER);
    // coarse hardware: memory and cores bucketed, refresh rate, display size bucket (desktop)
    UsageStats::Hardware hw;
    hw.ramGb = UsageStats::BucketRamGb(SDL_GetSystemRAM());
    hw.cores = UsageStats::BucketCores(SDL_GetCPUCount());
    SDL_DisplayMode dm;
    if ( SDL_GetDesktopDisplayMode(0, &dm) == 0 )
    {
        hw.refreshHz = dm.refresh_rate;
#if !defined(__ANDROID__)
        hw.display = UsageStats::DisplayBucket(dm.w, dm.h);
#endif
    }
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
    {
        int ew = 0, eh = 0, hz = 0;
        VR::StatsDisplay(&ew, &eh, &hz);
        hw.refreshHz = hz; // the headset's rate, not a desktop display's
        hw.display = "";
    }
#endif
    UsageStats::Launch(StatsPreset(), gpu ? gpu : "", hw);
    s_statsPresetSeen = GfxSettings::GetPreset(); // no peek before the first mission
    if ( g_statsAudioFailed.load() )
        UsageStats::Error("audio_device_failed");
    StatsReportCounts(-1);
}

// a mission is asked for (Play, Load, Restart, network): the loading time runs from here
void StatsLevelRequested()
{
    UsageStats::MissionRequested();
}

// a mission's level is loaded (new, restarted, loaded or network): a fresh mission record; level_start goes at
// its first playable frame (with the loading time)
void StatsLevelBegin(int level)
{
    UsageStats::MissionBegin(level, StatsPreset());
    if ( GfxSettings::BenchRunning() )
        UsageStats::MissionNotForSetup(); // the first start's benchmark is not the player's first mission
    s_statsFrameLast = 0;
    StatsReportCounts(level);
}

// Training Mission 1 / 2: no enemy Host Station left (the rule of Newcomer::MissionEnded); only while the world is up
static bool StatsNoEnemyStation()
{
    if ( !ypaworld || !ypaworld->_userRobo )
        return false;
    for (NC_STACK_ypabact *u : ypaworld->_unitsList)
        if ( u && u != ypaworld->_userRobo && u->_bact_type == BACT_TYPES_ROBO && u->_status != BACT_STATUS_DEAD )
            return false;
    return true;
}

// a training lesson left after it ended: "done" instead of "quit" (only looked at with stats on, for levels 25 / 26).
// worldLive: the level is not deleted yet (every mission end, Exit Mission included: it sets STATE_ABORTED with the
// world still up); false only when the app is closing during the mission, where only the lesson's own exit counts.
static const char *StatsLesson(const char *result, bool worldLive)
{
    if ( !ypaworld || !UsageStats::Enabled() || !UsageStats::LessonLevel(ypaworld->_levelInfo.LevelID) )
        return result;
    const bool noEnemy = worldLive && StatsNoEnemyStation();
    return UsageStats::LessonResult(result, ypaworld->_levelInfo.LevelID, ypaworld->_isNetGame, UsageStats::LessonExitShown(),
                                    worldLive, noEnemy);
}

// how the mission ended (won / lost / quit / restart / done); nullptr for the graphics benchmark (not a player's mission).
// worldLive: false only at app close (the mission's world is not looked at then).
const char *StatsResult(int state, bool worldLive = true)
{
    if ( GfxSettings::BenchRunning() )
        return nullptr;
    if ( ypaworld && ypaworld->_playerHSDestroyed )
        return "lost";
    switch ( state )
    {
    case TLevelInfo::STATE_COMPLETED: return "won";
    case TLevelInfo::STATE_RESTART:
    case TLevelInfo::STATE_LOAD: return "restart";
    default: return StatsLesson("quit", worldLive);
    }
}

#ifdef UA_TEST_HOOKS
// TEST ONLY (deterministic runs, UA_SIM_FPS): a mission started after another one in the same process begins with the
// process-wide counters the first mission began with: the place in UA_SIM_FPS's repeating frame-time pattern, the game
// clock's tick carry, and the unit / object id counters. Then a level played after another mission (a skirmish, then a
// campaign level) can be compared byte for byte with the same level in a fresh process. The first mission is never
// changed. Logged.
static void TestLineUpMission()
{
    static double fps = -1.0;
    if ( fps < 0.0 )
    {
        const char *v = getenv("UA_SIM_FPS");
        fps = (v && v[0]) ? atof(v) : 0.0;
    }
    const int f = (int)fps;
    if ( f <= 0 || (double)f != fps )
        return;
    int g = f, b = 1024;
    while ( b ) { const int t = g % b; g = b; b = t; }
    const uint64_t period = (uint64_t)(f / g);   // floor(k * 1024 / f) steps repeat every f / gcd(f, 1024) frames
    static bool first = true;
    static uint64_t phase = 0;
    static GameClock::State clock;
    static uint32_t unitId = 0;
    static int objectId = 0;
    uint64_t &frame = Input::SimFrameCounter();
    if ( first )
    {
        first = false;
        phase = frame % period;
        clock = GameClock::Current();
        unitId = bact_id;
        objectId = ypabact_id;
        return;
    }
    const uint64_t add = (phase + period - frame % period) % period;
    printf("[TEST] mission lined up with the first one of this run: %llu simulated frames on, clock carry %lld -> %lld, "
           "unit id %u -> %u, object id %d -> %d\n", (unsigned long long)add, (long long)GameClock::Current().carry,
           (long long)clock.carry, bact_id, unitId, ypabact_id, objectId);
    fflush(stdout);
    frame += add;
    GameClock::Set(clock);
    bact_id = unitId;
    ypabact_id = objectId;
}
#endif

// a mission ends (quitting = the app is closing during it): perf + level_end
void StatsLevelEnd(const char *result, bool quitting)
{
    if ( !UsageStats::MissionRunning() )
        return;
    int w = GFX::Engine.GetScreenW(), h = GFX::Engine.GetScreenH(), hz = 0;
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        VR::StatsDisplay(&w, &h, &hz);
#endif
    UsageStats::MissionEnd(result, StatsPreset(), w, h, hz, quitting);
}

// every frame (menus too): the session clock and Graphics preset changes. O(1), no allocation, no lock.
void StatsTick()
{
    UsageStats::SessionTick();
    // the setup stage "title" (once per run; sent once per install that follows its setup)
    static bool titleSeen = false;
    if ( !titleSeen && userdata.EnvMode == ENVMODE_TITLE )
    {
        titleSeen = true;
        UsageStats::SetupReached(UsageStats::SETUP_TITLE);
    }
    // the player's look: a compare screenshot's two internal switches are not look changes
    const int p = LookSwitch::PlayerPeek() != GfxSettings::PRESET_NONE ? LookSwitch::PlayerPeek() : GfxSettings::GetPreset();
    if ( p != s_statsPresetSeen )
    {
        s_statsPresetSeen = p;
        UsageStats::NotePreset(StatsPreset());
    }
}

void StatsGameplayFrame()
{
    const uint64_t now = SDL_GetPerformanceCounter();
    const double ms = s_statsFrameLast ? (now - s_statsFrameLast) * 1000.0 / SDL_GetPerformanceFrequency() : -1.0;
    s_statsFrameLast = now;
    int view = UsageStats::VIEW_NONE;
    uintptr_t unit = 0;
#ifdef UA_VR_ENABLED
    // Quest: at the war table / inside a unit / at the host station otherwise; unit = the viewer's id (jumps)
    if ( VR::Active() && ypaworld )
    {
        NC_STACK_ypabact *u = ypaworld->_userUnit;
        unit = u ? u->_gid : 0;
        view = VR::StatsTableShown() ? UsageStats::VIEW_TABLE
             : (u && u != ypaworld->_userRobo) ? UsageStats::VIEW_UNIT : UsageStats::VIEW_STATION;
    }
#endif
    UsageStats::MissionFrame(ms, view, unit);
#ifdef UA_TEST_HOOKS
    // test builds only: UA_TEST_CRASH=segv|abort crashes 120 frames into the first mission
    static int crashIn = -1;
    if ( crashIn < 0 )
    {
        const char *c = getenv("UA_TEST_CRASH");
        crashIn = (c && c[0]) ? 120 : 0;
    }
    if ( crashIn > 0 && --crashIn == 0 )
        UsageStats::TestCrashNow(getenv("UA_TEST_CRASH"));
#endif
}
}

const char *yw_StatsPreset()
{
    return StatsPreset();
}

// "Report a bug" (desktop Options, VR pause menu): the site's form in the browser with a new reference; with
// stats on also a bug_report event with it. Returns the reference ("" when none could be made).
std::string StatsReportBug()
{
    const int level = UsageStats::MissionRunning() && ypaworld ? ypaworld->GetLevelInfo().LevelID : -1;
#if !defined(__ANDROID__)
    s_openOk = true;
    s_openUrl.clear();
#endif
    const std::string ref = UsageStats::ReportBug(StatsPreset(), level);
#if !defined(__ANDROID__)
    if ( !s_openOk )
    {
        // the address without its page anchor, for typing
        std::string shown = s_openUrl;
        const size_t hash = shown.find('#');
        if ( hash != std::string::npos )
            shown.erase(hash);
        yw_UrlOpenFailed(ypaworld, shown);
        return ref;
    }
#endif
    printf("report a bug: browser opened%s%s\n", ref.empty() ? "" : ", reference ", ref.c_str());
    return ref;
}

// Help (title, Options, F1, the in-mission "?" after its question): the site's How to play page.
bool yw_OpenHowToPlay()
{
#if defined(__ANDROID__)
    printf("help: no browser page on this platform (as in 1998)\n");
    return false;
#else
    const bool ok = StatsOpenUrl(HelpLink::kHowToPlayUrl);
    printf("help: how to play page %s\n", ok ? "handed to the browser" : "could not be opened");
    if ( !ok )
        yw_UrlOpenFailed(ypaworld, HelpLink::kHowToPlayUrl);
    return ok;
#endif
}

#if !defined(__ANDROID__)
// Options > Edit tuning file (yw_func2.cpp): a file or folder handed to the system opener, as Help's address is
bool yw_OpenSystem(const std::string &target)
{
    return StatsOpenUrl(target);
}
#endif

// Graphics benchmark bracket: sound and frame cap off while it runs.
void BenchBracket(bool on)
{
    static bool active = false;
    if ( on == active )
        return;
    active = on;
    GFX::Engine.BenchUncap(on);
    SFXEngine::SFXe.setMasterVolume(on ? 0 : userdata.soundVolume);
    SFXEngine::SFXe.SetMusicVolume(on ? 0 : userdata.musicVolume);
}

// Look switch (src/look_switch.h, LookSnapshot): after the mission was reloaded from its snapshot, the
// loading time is not game time and the keys pressed meanwhile do not count.
void LookReloadHousekeeping()
{
    userdata.ResetInputPeriod = true;
    s_statsFrameLast = 0; // nor a slow frame in the performance summary
    Input::Engine.QueryInput(&input_states);
    input_states.KbdLastHit = Input::KC_NONE;
    input_states.KbdLastDown = Input::KC_NONE;
    input_states.HotKeyID = -1;
}

void yw_NoteLoadFailed();
void yw_NoteLoadRefused(int textId);

// in-mission message (the message line, as the look switch's)
static void MissionMessage(const std::string &txt)
{
    yw_arg159 m;
    m.txt = txt;
    m.unit = NULL;
    m.Priority = 100;
    m.MsgID = 0;
    ypaworld->ypaworld_func159(&m);
}

// A saved mission could not be loaded after the running one was taken down (LoadGame cleaned up its half-built
// level): back to the campaign map with the state from before the mission, as after an aborted mission, and a
// notice. Returns 0 only when the menu cannot be opened (as before).
// After a skirmish's level was taken down: its definitions could not be read again from the start script, so the tables
// are partial. The game ends through the fatal path (a log line, the shell closed, a clean exit) and saves nothing: no
// profile is written from partial tables. The window closes; the reason is in the log.
static bool SkirmishDefinitionsFatal()
{
    if ( !Skirmish::TakeDefinitionsFailed() )
        return false;
    ypa_log_out("Error: the game's start definitions could not be read again after a skirmish; the game ends without saving\n");
    printf("UA: the start definitions could not be read again after a skirmish: the game ends without saving\n");
    fflush(stdout);
    g_quitSaved = true;                        // nothing is saved on the way out
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;  // the shutdown neither tears the level down again nor saves
    ypaworld->DeinitGameShell();
    return true;
}

static int BackToMenuAfterFailedLoad(const char *what, const char *why = "the saved mission could not be loaded",
                                     bool savedMissionNotice = true, bool coop = false)
{
    ypa_log_out("%s: %s; back to the menu\n", what, why);
    printf("UA: %s: %s; back to the menu\n", what, why);
    fflush(stdout);
    ypaworld->_levelInfo.State = TLevelInfo::STATE_ABORTED;
    ypaworld->DeleteLevel();
    if ( SkirmishDefinitionsFatal() )
        return 0;
    if ( coop )
        CoopPage::LoadFailed(ypaworld);   // its own campaign state back, the session ended (no settings.tmp was written)
    else if ( !ypaworld->LoadSettings("settings.tmp", userdata.UserName, (World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER), false) )
        ypa_log_out("Warning: pre-mission state not restored\n");
    Skirmish::AfterMission(ypaworld); // a skirmish that could not start: its windows and callsign as before (skirmish.h)
    dword_513638 = 0;
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;
    world_update_arg.TimeStamp = 0;
    userdata.lastInputEvent = 0;
    if ( savedMissionNotice )
        yw_NoteLoadFailed();   // "a saved mission file is damaged" (not for a skirmish: its page says what failed)
    if ( !ypaworld->OpenGameShell() )
    {
        ypa_log_out("GameShell-Error!!!\n");
        ypaworld->DeinitGameShell();
        return 0;
    }
    GameScreenMode = GAME_SCREEN_MODE_MENU;
    ypaworld->_levelInfo.State = TLevelInfo::STATE_MENU;
    Input::Engine.QueryInput(&input_states);
    return 1;
}

bool yw_BackgroundPaused();   // yw_game.cpp: the mission is paused because the window is away (IN BACKGROUND)

int ProcessGameplayFrame()
{
    FFSelfTest();
    StatsGameplayFrame();

    if ( GfxSettings::BenchRunning() )
    {
        static uint64_t last = 0;
        uint64_t now = SDL_GetPerformanceCounter();
        BenchBracket(true);
        // a mission paused because the window is away (IN BACKGROUND) draws the pause screen: not sampled, and the
        // first frame after it (its time spans the pause) neither
        static bool skipLogged = false;
        if ( yw_BackgroundPaused() )
        {
            if ( !skipLogged )
                printf("gfx: benchmark: the mission is paused (window in the background): those frames are not sampled\n");
            skipLogged = true;
            now = 0;
        }
        else if ( last )
            GfxSettings::BenchFrame( (now - last) * 1000.0 / SDL_GetPerformanceFrequency() );
        last = now;
    }

    DevInput::GameplayFrame(ypaworld); // dev aid UA_GAME_INPUT (inert unless set)
#ifdef UA_TEST_HOOKS
    SoakAid::GameplayFrame(ypaworld); // test aid UA_SOAK (inert unless set)
#endif

    {
        Perf::Scope perfProc(Perf::PROC);
        ypaworld->Process(&world_update_arg);
    }

#ifdef UA_VR_ENABLED
    VR::GameplayFrameHook(ypaworld); // dev aid, inert unless UA_VR_TAKE_TANK is set
#endif

    // After Process(): a gameplay frame resets the level state, so a forced
    // end set before it would be swallowed.
    AutostartLevelTimeout();
    CoopPage::AfterProcess(ypaworld); // a co-op host's destroyed station ends the mission (also with the menu open)
    DevInput::AfterProcess(ypaworld); // dev aid UA_GAME_INPUT save / load (inert unless set)
#ifdef UA_TEST_HOOKS
    SoakAid::AfterProcess(ypaworld); // test aid UA_SOAK: its save / load
#endif

    // look switch (F10 / Esc menu): a requested switch or the steps of a compare screenshot, between frames
    if ( ypaworld->GetLevelInfo().State == TLevelInfo::STATE_PLAYING )
        LookSwitch::Frame(ypaworld);
    if ( LookSwitch::InterceptMissionExit(ypaworld) )
        return 1; // a compare's temporary look ended the mission: the checkpoint was put back, the mission goes on

    // a skirmish never completes a campaign level and never turns into a loaded saved game (developer aids can ask for
    // either: a forced win, a scripted load): a completion ends it as left, a load is refused as saving is (skirmish.h)
    if ( Skirmish::Active() )
    {
        TLevelInfo &li = ypaworld->_levelInfo;
        if ( li.State == TLevelInfo::STATE_COMPLETED )
        {
            printf("[SKIRMISH] a campaign completion is off in a skirmish: the mission ends as left\n");
            fflush(stdout);
            li.State = TLevelInfo::STATE_ABORTED;
        }
        else if ( li.State == TLevelInfo::STATE_LOAD && Skirmish::RefuseSave("loading a saved game") )
            li.State = TLevelInfo::STATE_PLAYING;
    }
    // a co-op campaign guest never completes a campaign mission of its own (only the host's campaign counts; a
    // developer aid can ask for a completion): it ends as left (src/coop_page.h)
    if ( CoopPage::IsGuest() && ypaworld->_levelInfo.State == TLevelInfo::STATE_COMPLETED )
    {
        printf("[COOP] a completion on the guest: the mission ends as left (only the host's campaign counts)\n");
        fflush(stdout);
        ypaworld->_levelInfo.State = TLevelInfo::STATE_ABORTED;
    }

    const TLevelInfo &levelInfo = ypaworld->GetLevelInfo();

    switch( levelInfo.State )
    {
    case TLevelInfo::STATE_COMPLETED:
    case TLevelInfo::STATE_ABORTED:
    {
        printf("UA: level %d ended (%s) after %u s of mission time\n", levelInfo.LevelID,
               levelInfo.State == TLevelInfo::STATE_COMPLETED ? "won" : "left",
               GameClock::DisplaySeconds((uint32_t)ypaworld->_timeStamp, 1024));
        fflush(stdout);
        Skirmish::MissionEnded(ypaworld); // a skirmish's result, for the SKIRMISH page (skirmish.h)
        CoopPage::MissionEnded(ypaworld); // a co-op campaign mission's outcome (src/coop_page.h)
        LookSwitch::MissionEnded();
        Newcomer::MissionEnded(ypaworld);
        if ( levelInfo.State == TLevelInfo::STATE_COMPLETED )
            Newcomer::LevelWon(ypaworld, levelInfo.LevelID); // Training Mission 1 won: the title card is done
        StatsLevelEnd(StatsResult(levelInfo.State), false);
        if ( GfxSettings::BenchRunning() )
        {
            GfxSettings::BenchLevelEnded();
            BenchBracket(false);
        }

        ypaworld->DeleteLevel();
        if ( SkirmishDefinitionsFatal() )
            return 0;

        // 1998: an aborted / lost mission (and a network game) goes back to the state taken
        // before it; a practice replay of a won mission always does (save_safety.h)
        if ( SaveSafety::EndRules(ypaworld->_practiceReplay, levelInfo.State == TLevelInfo::STATE_COMPLETED,
                                  levelInfo.State == TLevelInfo::STATE_ABORTED, dword_513638 != 0).restorePreMission &&
             !CoopPage::OwnsRestore() )
        {
            if ( ypaworld->_practiceReplay )
                printf("UA: practice replay of level %d ended: campaign progress back to before it\n", levelInfo.LevelID);
            if ( !ypaworld->LoadSettings("settings.tmp", 
                                         userdata.UserName,
                                         (World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER),
                                         false))
                return 0;

            dword_513638 = 0;
        }
        Skirmish::AfterMission(ypaworld); // after a skirmish: windows and callsign as before it (skirmish.h)
        CoopPage::AfterTeardown(ypaworld); // a co-op mission: the host's win saved once, else the campaign state back

        int v0 = 1;

        if ( userdata.remoteMode )
            v0 = 0;

        if ( userdata.EnvMode == ENVMODE_NETPLAY )
        {
            userdata.returnToTitle = true;
            userdata.EnvMode = ENVMODE_SINGLEPLAY;
        }
        else
        {
            userdata.returnToTitle = false;
        }

        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;
        world_update_arg.TimeStamp = 0;

        // Dev aid: re-arm UA_AUTOSTART_LEVEL for the next id in the list.
        autostartWait = 90;

        userdata.lastInputEvent = 0;
        userdata.GameIsOver = true;

        if ( ypaworld->OpenGameShell() )
        {
            GameScreenMode = GAME_SCREEN_MODE_MENU;
            Input::Engine.QueryInput(&input_states);
            CoopPage::AfterMission(ypaworld); // after a co-op campaign mission: the host's mark, the next session

            // menu fix: a level started
            // straight from the title screen (UA_AUTOSTART_LEVEL, which the Quest
            // build always uses) comes back here with EnvMode still TITLE and
            // the level state still COMPLETED / ABORTED. The title buttons are
            // only enabled in STATE_MENU (GameShellUiHandleInput), so the main
            // menu showed no options at all. The normal path (Single-Player ->
            // map) never returns to the title with a level state.
            // It is also the flat "captions gone after a level" bug (same cause), which
            // the desktop first-start graphics benchmark hits on every new install (level
            // 75 runs straight from the title), so it applies to every build.
            if ( userdata.EnvMode == ENVMODE_TITLE )
            {
                ypaworld->_levelInfo.State = TLevelInfo::STATE_MENU;
                printf("UA: back to the title after a level: state -> MENU (title buttons enabled)\n");
                SkirmishPage::OpenAfterMission(ypaworld); // after a skirmish: its page, with the result
            }

            if (!v0)
                return 0;
        }
        else
        {
            ypa_log_out("GameShell-Error!!!\n");
            ypaworld->DeinitGameShell();
            return 0;
        }
    }
    break;

    case TLevelInfo::STATE_RESTART:
    {
        if ( Skirmish::RefuseSave("restart") )
        {
            ypaworld->_levelInfo.State = TLevelInfo::STATE_PLAYING;
            break;
        }
        const int restartLevel = levelInfo.LevelID;
        // a restart file the game cannot load is refused before the mission is taken down: the mission goes on
        if ( !ypaworld->_replayFreshRequested &&
             !UserData::IsLoadableSave( fmt::sprintf("save:%s/%d.rst", userdata.UserName, restartLevel) ) )
        {
            ypa_log_out("Restart refused: the restart file cannot be loaded; the mission goes on\n");
            ypaworld->_levelInfo.State = TLevelInfo::STATE_PLAYING;
            MissionMessage(Locale::Text::Advanced(Locale::ADV_SAVE_DAMAGED));
            break;
        }
        LookSwitch::MissionEnded();
        Newcomer::MissionEnded(ypaworld);
        StatsLevelEnd(StatsResult(levelInfo.State), false);
        StatsLevelRequested();
        const bool fresh = ypaworld->_replayFreshRequested;
        ypaworld->DeleteLevel();

        if ( fresh )
        {
            // "Replay from the start" in a won mission (save_safety.h): back to the state
            // the mission started from, then the level built fresh, as the first time
            ypaworld->_replayFreshRequested = false;
            if ( !ypaworld->LoadSettings("settings.tmp", userdata.UserName,
                                         (World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER), false) )
                ypa_log_out("Warning: pre-mission state not restored\n");
            ypaworld->_forceFreshStart = true;
            yw_arg161 fr;
            fr.lvlID = restartLevel;
            fr.field_4 = 0;
            printf("UA: level %d: replay from the start\n", restartLevel);
            fflush(stdout);
            if ( !ypaworld->ypaworld_func183(&fr) )
            {
                ypa_log_out("Sorry, unable to init this level!\n");
                ypaworld->DeinitGameShell();
                return 0;
            }
        }
        else if ( !ypaworld->LoadGame( fmt::sprintf("save:%s/%d.rst", userdata.UserName, levelInfo.LevelID) ) )
            return BackToMenuAfterFailedLoad("Restart");
        StatsLevelBegin(restartLevel);

        Input::Engine.QueryInput(&input_states);
    }
    break;

    case TLevelInfo::STATE_SAVE:
    {
        if ( Skirmish::RefuseSave("saving") )
        {
            ypaworld->_levelInfo.State = TLevelInfo::STATE_PLAYING;
            break;
        }
        if ( !ypaworld->SaveGame( fmt::sprintf("save:%s/%d.sgm", userdata.UserName, 0) ) )
        {
            ypa_log_out("Warning, Save error\n");
            // no "game saved" message for a save that failed (the failed-save notice shows)
            ypaworld->_levelInfo.State = TLevelInfo::STATE_PLAYING;
        }

        Input::Engine.QueryInput(&input_states);
    }
    break;

    case TLevelInfo::STATE_LOAD:
    {
        // a mission save the game cannot load (damaged, a 4-byte file) is refused before the running
        // mission is taken down: the mission goes on (loading it crashed the game)
        if ( !UserData::IsLoadableSave( fmt::sprintf("save:%s/%d.sgm", userdata.UserName, 0) ) )
        {
            ypa_log_out("Load refused: the mission save cannot be loaded; the mission goes on\n");
            ypaworld->_levelInfo.State = TLevelInfo::STATE_PLAYING;
            MissionMessage(Locale::Text::Advanced(Locale::ADV_SAVE_DAMAGED));
            break;
        }
        // a saved co-op game is never loaded in single player (src/coop_save.h): refused before the mission is taken
        // down, with its reason
        if ( !CoopSaveNet::SingleMayLoad( fmt::sprintf("save:%s/%d.sgm", userdata.UserName, 0) ) )
        {
            ypa_log_out("Load refused: the mission save is a saved co-op game; the mission goes on\n");
            ypaworld->_levelInfo.State = TLevelInfo::STATE_PLAYING;
            MissionMessage(CoopSaveNet::RefusedSingleText());
            break;
        }
        LookSwitch::MissionEnded();
        Newcomer::MissionEnded(ypaworld);
        StatsLevelEnd(StatsResult(levelInfo.State), false);
        StatsLevelRequested();
        ypaworld->DeleteLevel();
        ypaworld->ClearWonReplay();

        if ( !ypaworld->LoadGame( fmt::sprintf("save:%s/%d.sgm", userdata.UserName, 0) ) )
            return BackToMenuAfterFailedLoad("Load");
        StatsLevelBegin(ypaworld->GetLevelInfo().LevelID);

        Input::Engine.QueryInput(&input_states);
    }
    break;

    default:
        break;
    }

    return 1;
}

std::string sub_4107A0(uint32_t a1)
{
    if ( userdata.snaps.empty() )
        return std::string();

    int v2 = a1 % userdata.snaps.size();

    if ( dword_51362C == v2 )
    {
        if ( v2 )
        {
            v2 = v2 - 1;
        }
        else if ( (userdata.snaps.size() - 1) > 0 )
        {
            v2 = 1;
        }
    }

    dword_51362C = v2;
    return userdata.snaps[v2];
}

int sb_0x411324__sub2__sub0(base_64arg *arg)
{
    if ( (userdata.p_YW->_replayPlayer->field_74 - 3) <= userdata.p_YW->_replayPlayer->frame_id  &&  dword_513630 )
    {
        ypaworld->ypaworld_func164();

        if ( !ypaworld->ypaworld_func162( sub_4107A0(arg->TimeStamp) ) )
        {
            GameScreenMode = GAME_SCREEN_MODE_MENU;

            Input::Engine.QueryInput(&input_states);

            return 0;
        }

        dword_513630 = 1;
        GameScreenMode = GAME_SCREEN_MODE_REPLAY;
    }

    ypaworld->ypaworld_func163(arg);

    yw_arg165 arg165;
    arg165.field_0 = 0;
    arg165.frame = 0;

    int cont_play = 1;

    if ( arg->field_8->KbdLastHit == Input::KC_N )
    {
        arg165.field_0 = 4;
    }
    else if ( arg->field_8->KbdLastHit == Input::KC_P )
    {
        arg165.field_0 = 2;
    }
    else if ( arg->field_8->KbdLastHit == Input::KC_R )
    {
        arg165.field_0 = 3;
    }
    else if ( arg->field_8->KbdLastHit == Input::KC_S )
    {
        arg165.field_0 = 1;
    }
    else if ( arg->field_8->KbdLastHit == Input::KC_V )
    {
        arg165.frame = -10;
        arg165.field_0 = 7;
    }
    else if ( arg->field_8->KbdLastHit == Input::KC_B )
    {
        arg165.field_0 = 5;
    }
    else if ( arg->field_8->KbdLastHit == Input::KC_M )
    {
        arg165.frame = 10;
        arg165.field_0 = 7;
    }
    else if ( arg->field_8->KbdLastHit == Input::KC_SPACE || arg->field_8->KbdLastHit == Input::KC_ESCAPE )
    {
        cont_play = 0;
    }

    if ( arg165.field_0 )
        ypaworld->ypaworld_func165(&arg165);

    return cont_play;
}

int ProcessReplayFrame()
{
    if ( !sb_0x411324__sub2__sub0(&world_update_arg) )
    {
        ypaworld->ypaworld_func164();

        if ( dword_513638 )
        {
            if ( !ypaworld->LoadSettings("settings.tmp",
                                         userdata.UserName,
                                         (World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER),
                                         false) )
                return 0;

            dword_513638 = 0;
        }

        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;
        world_update_arg.TimeStamp = 0;
        userdata.lastInputEvent = 0;

        if ( !ypaworld->OpenGameShell() )
        {
            ypa_log_out("GameShell-Error!!!\n");
            ypaworld->DeinitGameShell();

            return 0;
        }

        userdata.p_YW->_levelInfo.State = TLevelInfo::STATE_MENU;

        GameScreenMode = GAME_SCREEN_MODE_MENU;

        input_states = TInputState();

        Input::Engine.QueryInput(&input_states);
    }
    return 1;
}

// test builds: the Options page buttons (SOUND, GAME, their Back) in UA_SHOW_OPTIONS code lists
static bool yw_TestPageCode(int code)
{
#ifdef UA_TEST_HOOKS
    return code >= 1310 && code <= 1313;
#else
    (void)code;
    return false;
#endif
}

int ProcessMenuFrame()
{
    // Reforge tool modes (UA_EXPORT_VISPROTO / UA_VIEWER): run once the shell
    // has settled, then quit. Inert unless one of those env vars is set.
    if ( Reforge::MenuFrameHook() )
        return 0;

    userdata.GlobalTime = world_update_arg.TimeStamp;
    userdata.DTime = world_update_arg.DTime;
    userdata.Input = &input_states;

    ypaworld->ProcessGameShell();
    CinemaPage::DevAid(ypaworld); // dev aid UA_SHOW_CINEMA (inert unless set)

    // Dev aid: UA_AUTOSTART_LEVEL=<id> starts that level from the menu with no
    // input, after a short settle delay. Synthetic input never reaches the SDL
    // loop on macOS, so this is the only automated way into a level (used for
    // headless render verification).
    // Dev aid: UA_SHOW_INPUT=1 opens Options -> Input with no input, so a
    // hidden run plus UA_SHOT_EVERY can screenshot the page. Synthetic clicks
    // never reach the SDL loop on macOS, so this is the only way to check a
    // menu layout unattended. Inert unless the variable is set.
    static int showInputWait = 200;
    if ( showInputWait > 0 )
    {
        const char *si = getenv("UA_SHOW_INPUT");
        if ( si && si[0] && si[0] != '0' )
        {
            showInputWait--;
            if ( showInputWait == 0 )
            {
                userdata.ShowInputSettings();
                // UA_SHOW_INPUT=buttons: and the CONTROLLER BUTTONS page on top
                if ( strstr(si, "buttons") )
                    PadPage::Open(ypaworld, false);
#ifndef __ANDROID__
                // UA_SHOW_INPUT=stick: and the STICK AND THROTTLE page on top
                else if ( strstr(si, "stick") )
                    StickPage::Open(ypaworld);
#endif
            }
        }
        else
            showInputWait = 0;
    }

#ifdef UA_TEST_HOOKS
    // test aid (test builds only): UA_TEST_CALLSIGN=<frames>:<name> sets the multiplayer callsign after that many menu
    // frames, as the network page's name entry does (netPlayerName; written with the profile)
    {
        static int csWait = -1;
        static std::string csName;
        if ( csWait < 0 )
        {
            csWait = 0;
            if ( const char *v = getenv("UA_TEST_CALLSIGN") )
                if ( const char *c = strchr(v, ':') )
                {
                    csWait = atoi(v);
                    csName = c + 1;
                }
        }
        if ( csWait > 0 && --csWait == 0 )
        {
            userdata.netPlayerName = csName;
            printf("[SEQ] test aid: callsign set to %s\n", csName.c_str());
        }
    }

    // test aid (test builds only): UA_TEST_LANG_SWITCH=<frames>:<language> switches the language after that many
    // menu frames the way the Language page does (ReloadLanguage), e.g. to a catalogue that is missing
    {
        static int langWait = -1;
        static std::string langName;
        if ( langWait < 0 )
        {
            langWait = 0;
            if ( const char *v = getenv("UA_TEST_LANG_SWITCH") )
                if ( const char *c = strchr(v, ':') )
                {
                    langWait = atoi(v);
                    langName = c + 1;
                }
        }
        if ( langWait > 0 && --langWait == 0 )
        {
            printf("[SEQ] test aid: language switch to %s\n", langName.c_str());
            userdata.default_lang_dll = &langName;
            ypaworld->ReloadLanguage();
        }
    }
#endif

    // Dev aid (UI graphics): UA_SHOW_BRIEFING=<level id> opens the single-player
    // campaign map after 200 menu frames and the briefing of that level 150
    // frames later, so a hidden run plus UA_SHOT_EVERY can screenshot the
    // mission map and the briefing. Inert unless the variable is set.
    {
        static int briefWait = -1;
        static int briefLvl = 0;
        if ( briefWait < 0 )
        {
            briefWait = 0;
            const char *sb = getenv("UA_SHOW_BRIEFING");
            if ( sb && atoi(sb) > 0 )
            {
                briefLvl = atoi(sb);
                briefWait = 350;
            }
        }
        if ( briefWait > 0 )
        {
            briefWait--;
            if ( briefWait == 150 && userdata.EnvMode == ENVMODE_TITLE )
            {
                printf("[SEQ] show campaign map\n");
                fflush(stdout);
                userdata.sub_bar_button->ShowScreen();
                userdata.titel_button->HideScreen();
                userdata.EnvMode = ENVMODE_SINGLEPLAY;
                // Load the region pictures like the menu does. EnvModeChanged alone is not
                // enough: ProcessGameShell clears it at the start of the next frame, before
                // GameShellBkgProcess reads it, so the campaign map never loaded (black frames).
                userdata.DevEnvModePending = true;
            }
            else if ( briefWait == 0 && userdata.EnvMode == ENVMODE_SINGLEPLAY )
            {
                printf("[SEQ] show briefing %d\n", briefLvl);
                fflush(stdout);
                ypaworld->InitBriefing(briefLvl);
            }
        }
        // UA_SHOW_BRIEFING=<id>,play: 200 frames into the briefing, start the level as Enter does (a mission
        // started from the campaign map: its end shows the debriefing, unlike UA_AUTOSTART_LEVEL's title start)
        static int playWait = -1;
        if ( playWait < 0 )
        {
            const char *sb = getenv("UA_SHOW_BRIEFING");
            playWait = (sb && strstr(sb, "play")) ? 200 : 0;
        }
        if ( playWait > 0 && briefWait == 0 && briefLvl > 0 && ypaworld->_levelInfo.State == TLevelInfo::STATE_BRIEFING &&
             --playWait == 0 )
        {
            printf("[SEQ] briefing %d: play (as Enter)\n", briefLvl);
            fflush(stdout);
            ypaworld->_briefScreen.Stage = TBriefengScreen::STAGE_PLAYLEVEL;
        }
    }

#ifndef __ANDROID__
    // TV mode's pad pointer in the menus (the Cinema page has its own controller keys)
    NC_STACK_winp::SetPadPointer(!CinemaPage::IsOpen() && !SkirmishPage::IsOpen() && !CoopPage::IsOpen());

    // Dev aid (screen fit): UA_CLICK_AT=<frame>:<x>:<y>[,...] pushes a real SDL left click
    // (button down, then up the next frame) at window-unit position x,y on that menu frame,
    // through the normal event path (high-DPI conversion, frame box, hit-testing). Logs
    // where it lands. Inert unless set.
    {
        static int clickInit = 0;
        static std::vector<std::array<int, 3>> clicks;
        static int clickFrame = 0;
        if ( !clickInit )
        {
            clickInit = 1;
            if ( const char *ca = getenv("UA_CLICK_AT") )
                for (const char *c = ca; c && *c; )
                {
                    int f = 0, x = 0, y = 0;
                    if ( sscanf(c, "%d:%d:%d", &f, &x, &y) == 3 )
                        clicks.push_back({f, x, y});
                    c = strchr(c, ',');
                    if ( c ) c++;
                }
        }
        // UA_REBUILD_MODES_AT=<frame>: rebuild the resolution list as a display change does
        // (a second display cannot be attached to a hidden run); Options then logs the selection.
        static int rebuildAt = getenv("UA_REBUILD_MODES_AT") ? atoi(getenv("UA_REBUILD_MODES_AT")) : -1;
        if ( rebuildAt > 0 && clicks.empty() )
            clickFrame++;
        if ( rebuildAt > 0 && clickFrame == rebuildAt )
        {
            GFX::GFXEngine::Instance.RebuildModeList();
            printf("[MODES] rebuilt at frame %d\n", clickFrame);
        }
        if ( !clicks.empty() )
        {
            clickFrame++;
            // 20 frames after each click: which screen is open (did the click do something?)
            for (const auto &k : clicks)
                if ( clickFrame == k[0] + 20 )
                {
                    printf("[CLICK] frame %d (click at %d,%d +20): screen %d, confirm box %d, options page %d, advanced %d\n",
                           clickFrame, k[1], k[2], (int)userdata.EnvMode, userdata.confirmMode, userdata.optionsPage,
                           userdata.confGfxAdvanced ? 1 : 0);
                    fflush(stdout);
                }
            for (const auto &k : clicks)
                if ( clickFrame == k[0] || clickFrame == k[0] + 1 )
                {
                    SDL_Event e;
                    memset(&e, 0, sizeof(e));
                    e.type = clickFrame == k[0] ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
                    SDL_Window *w = SDL_GL_GetCurrentWindow();
                    e.button.windowID = w ? SDL_GetWindowID(w) : 0;
                    e.button.button = SDL_BUTTON_LEFT;
                    e.button.state = clickFrame == k[0] ? SDL_PRESSED : SDL_RELEASED;
                    e.button.clicks = 1;
                    e.button.x = k[1];
                    e.button.y = k[2];
                    SDL_PushEvent(&e);
                    if ( clickFrame == k[0] )
                    {
                        const Common::Point d = System::WindowToDrawable(Common::Point(k[1], k[2]));
                        const Common::Point l = GFX::GFXEngine::Instance.ConvertPosTo2DStuff(d);
                        const Common::Point ws = System::GetWindowSize(), ds = System::GetResolution();
                        printf("[CLICK] frame %d window %d,%d (window %dx%d) -> drawable %d,%d (drawable %dx%d) -> logical %d,%d\n",
                               clickFrame, k[1], k[2], ws.x, ws.y, d.x, d.y, ds.x, ds.y, l.x, l.y);
                        fflush(stdout);
                    }
                }
        }
    }
#endif

#ifndef __ANDROID__
    // Dev aid (Import saves): UA_DROP_AT=<frame>:<folder> pushes a real SDL_DROPFILE of that folder at that menu
    // frame; UA_TYPE_AT=<frame>:<text> types the text through SDL_TEXTINPUT (one character a frame from that frame)
    // and presses Enter after it. Both through SDL's own event queue. Inert unless set.
    {
        static int init = 0, frame = 0, dropAt = -1, typeAt = -1;
        static std::string dropPath, typeText;
        if ( !init )
        {
            init = 1;
            if ( const char *d = getenv("UA_DROP_AT") )
                if ( const char *c = strchr(d, ':') )
                {
                    dropAt = atoi(d);
                    dropPath = c + 1;
                }
            if ( const char *t = getenv("UA_TYPE_AT") )
                if ( const char *c = strchr(t, ':') )
                {
                    typeAt = atoi(t);
                    typeText = c + 1;
                }
        }
        if ( dropAt > 0 || typeAt > 0 )
        {
            frame++;
            if ( frame == dropAt )
            {
                SDL_Event e;
                SDL_zero(e);
                e.type = SDL_DROPFILE;
                e.drop.file = SDL_strdup(dropPath.c_str());
                SDL_PushEvent(&e);
                printf("[DROP] folder dropped at menu frame %d\n", frame);
            }
            const int k = frame - typeAt;
            if ( typeAt > 0 && k >= 0 && k < (int)typeText.size() )
            {
                SDL_Event e;
                SDL_zero(e);
                e.type = SDL_TEXTINPUT;
                e.text.text[0] = typeText[k];
                SDL_PushEvent(&e);
            }
            else if ( typeAt > 0 && (k == (int)typeText.size() + 2 || k == (int)typeText.size() + 3) )
            {
                SDL_Event e;
                SDL_zero(e);
                e.type = k == (int)typeText.size() + 2 ? SDL_KEYDOWN : SDL_KEYUP;
                e.key.state = e.type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED;
                e.key.keysym.scancode = SDL_SCANCODE_RETURN;
                e.key.keysym.sym = SDLK_RETURN;
                SDL_PushEvent(&e);
                if ( e.type == SDL_KEYDOWN )
                    printf("[TYPE] typed %d characters and Enter by menu frame %d\n", (int)typeText.size(), frame);
            }
        }
    }
#endif

#ifndef __ANDROID__
    // Dev aid (menu tests): UA_CLICK_ID=<frame>:<button id>[,...] pushes a real SDL left click (down, then up
    // the next frame) on the centre of that button of the open menu page (Options, its ADVANCED and Display
    // pages, Input, the confirm box), through the normal event path, wherever the page puts it. Ids 1 / 2 / 3
    // press Esc / Enter / Down arrow instead (key down, then up); test builds have more (below). Frames count from
    // the first menu frame. Logs where it clicked. Inert unless set.
    {
        static int idInit = 0;
        static std::vector<std::array<int, 2>> idClicks;
        static int idFrame = 0;
        static Common::Point idWin;
        if ( !idInit )
        {
            idInit = 1;
            if ( const char *ca = getenv("UA_CLICK_ID") )
                for (const char *c = ca; c && *c; )
                {
                    int f = 0, id = 0;
                    if ( sscanf(c, "%d:%d", &f, &id) == 2 )
                        idClicks.push_back({f, id});
                    c = strchr(c, ',');
                    if ( c ) c++;
                }
        }
        if ( !idClicks.empty() )
        {
            idFrame++;
            for (const auto &k : idClicks)
                if ( idFrame == k[0] + 20 )
                {
                    printf("[CLICKID] frame %d (id %d +20): screen %d, confirm box %d, options page %d, advanced %d\n",
                           idFrame, k[1], (int)userdata.EnvMode, userdata.confirmMode, userdata.optionsPage,
                           userdata.confGfxAdvanced ? 1 : 0);
                    fflush(stdout);
                }
            for (const auto &k : idClicks)
            {
#ifdef UA_TEST_HOOKS
                // test builds: 4 / 5 / 6 the Up / Left / Right arrows, 7 / 8 Enter / Right held for 40 frames (the
                // system's key repeats every 2 frames, then up), 9 / 10 the window losing / getting the focus
                if ( k[1] >= 4 && k[1] <= 6 )
                {
                    if ( idFrame == k[0] || idFrame == k[0] + 1 )
                    {
                        static const SDL_Keycode keys[3] = {SDLK_UP, SDLK_LEFT, SDLK_RIGHT};
                        static const SDL_Scancode scans[3] = {SDL_SCANCODE_UP, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT};
                        SDL_Event e;
                        memset(&e, 0, sizeof(e));
                        e.type = idFrame == k[0] ? SDL_KEYDOWN : SDL_KEYUP;
                        e.key.state = idFrame == k[0] ? SDL_PRESSED : SDL_RELEASED;
                        e.key.keysym.sym = keys[k[1] - 4];
                        e.key.keysym.scancode = scans[k[1] - 4];
                        SDL_PushEvent(&e);
                        if ( idFrame == k[0] )
                            printf("[CLICKID] frame %d test aid arrow %s\n", idFrame, k[1] == 4 ? "Up" : k[1] == 5 ? "Left" : "Right");
                    }
                    continue;
                }
                if ( k[1] == 7 || k[1] == 8 )
                {
                    const int d = idFrame - k[0];
                    if ( d >= 0 && d <= 42 && (d % 2 == 0 || d == 42) )
                    {
                        SDL_Event e;
                        memset(&e, 0, sizeof(e));
                        e.type = d == 42 ? SDL_KEYUP : SDL_KEYDOWN;
                        e.key.state = d == 42 ? SDL_RELEASED : SDL_PRESSED;
                        e.key.repeat = (d > 0 && d < 42) ? 1 : 0;
                        e.key.keysym.sym = k[1] == 7 ? SDLK_RETURN : SDLK_RIGHT;
                        e.key.keysym.scancode = k[1] == 7 ? SDL_SCANCODE_RETURN : SDL_SCANCODE_RIGHT;
                        SDL_PushEvent(&e);
                        if ( d == 0 || d == 42 )
                            printf("[CLICKID] frame %d test aid hold %s %s\n", idFrame, k[1] == 7 ? "Enter" : "Right", d ? "let go" : "down");
                    }
                    continue;
                }
                if ( k[1] == 9 || k[1] == 10 )
                {
                    if ( idFrame == k[0] )
                        if ( SDL_Window *fw = SDL_GL_GetCurrentWindow() )
                        {
                            SDL_Event e;
                            memset(&e, 0, sizeof(e));
                            e.type = SDL_WINDOWEVENT;
                            e.window.windowID = SDL_GetWindowID(fw);
                            e.window.event = k[1] == 9 ? SDL_WINDOWEVENT_FOCUS_LOST : SDL_WINDOWEVENT_FOCUS_GAINED;
                            SDL_PushEvent(&e);
                            printf("[CLICKID] frame %d test aid window focus %s\n", idFrame, k[1] == 9 ? "lost" : "back");
                        }
                    continue;
                }
#endif
                if ( k[1] >= 1 && k[1] <= 3 )
                {
                    if ( idFrame == k[0] || idFrame == k[0] + 1 )
                    {
                        static const SDL_Keycode keys[3] = {SDLK_ESCAPE, SDLK_RETURN, SDLK_DOWN};
                        static const SDL_Scancode scans[3] = {SDL_SCANCODE_ESCAPE, SDL_SCANCODE_RETURN, SDL_SCANCODE_DOWN};
                        SDL_Event e;
                        memset(&e, 0, sizeof(e));
                        e.type = idFrame == k[0] ? SDL_KEYDOWN : SDL_KEYUP;
                        e.key.state = idFrame == k[0] ? SDL_PRESSED : SDL_RELEASED;
                        e.key.keysym.sym = keys[k[1] - 1];
                        e.key.keysym.scancode = scans[k[1] - 1];
                        SDL_PushEvent(&e);
                        if ( idFrame == k[0] )
                            printf("[CLICKID] frame %d key %s\n", idFrame, k[1] == 1 ? "Esc" : k[1] == 2 ? "Enter" : "Down");
                    }
                    continue;
                }
                if ( idFrame == k[0] )
                {
                    idWin = Common::Point(-1, -1);
                    NC_STACK_button *sets[] = {userdata.confirm_button, userdata.gfxadv_button, userdata.video_button,
                                               userdata.button_input_button, userdata.titel_button};
                    for (NC_STACK_button *b : sets)
                    {
                        if ( !b || !b->visible || idWin.x >= 0 )
                            continue;
                        const int i = b->GetIndexByID(k[1]);
                        if ( i < 0 || (b->field_d8[i].flags & NC_STACK_button::FLAG_DISABLED) )
                            continue;
                        const NC_STACK_button::button_str2 &w = b->field_d8[i];
                        const TileMap *t = GFX::Engine.GetTileset(w.tileset_down);
                        const int lx = b->getBTN_x() + w.xpos + w.width / 2;
                        const int ly = b->getBTN_y() + w.ypos + (t ? t->h : 16) / 2;
                        int bx, by, bw, bh;
                        GFX::Engine.FrameBox(&bx, &by, &bw, &bh);
                        const Common::Point lg = GFX::Engine.GetScreenSize(), ds = System::GetResolution(), ws = System::GetWindowSize();
                        const int dx = bx + (int)((long long)lx * bw / std::max(1, lg.x));
                        const int dy = by + (int)((long long)ly * bh / std::max(1, lg.y));
                        idWin = Common::Point((int)((long long)dx * ws.x / std::max(1, ds.x)), (int)((long long)dy * ws.y / std::max(1, ds.y)));
                        printf("[CLICKID] frame %d button %d at logical %d,%d -> window %d,%d\n", idFrame, k[1], lx, ly, idWin.x, idWin.y);
                    }
                    if ( idWin.x < 0 )
                        printf("[CLICKID] frame %d button %d not on the open page\n", idFrame, k[1]);
                    fflush(stdout);
                }
#ifdef UA_TEST_HOOKS
                if ( idFrame == k[0] && idWin.x >= 0 )
                {
                    // test builds: the pointer moves onto the button first, as before a real click, so the
                    // page's hover (its tooltip line) follows it and stays there after the click
                    SDL_Event m;
                    memset(&m, 0, sizeof(m));
                    m.type = SDL_MOUSEMOTION;
                    SDL_Window *mw = SDL_GL_GetCurrentWindow();
                    m.motion.windowID = mw ? SDL_GetWindowID(mw) : 0;
                    m.motion.x = idWin.x;
                    m.motion.y = idWin.y;
                    SDL_PushEvent(&m);
                }
#endif
                if ( (idFrame == k[0] || idFrame == k[0] + 1) && idWin.x >= 0 )
                {
                    SDL_Event e;
                    memset(&e, 0, sizeof(e));
                    e.type = idFrame == k[0] ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
                    SDL_Window *win = SDL_GL_GetCurrentWindow();
                    e.button.windowID = win ? SDL_GetWindowID(win) : 0;
                    e.button.button = SDL_BUTTON_LEFT;
                    e.button.state = idFrame == k[0] ? SDL_PRESSED : SDL_RELEASED;
                    e.button.clicks = 1;
                    e.button.x = idWin.x;
                    e.button.y = idWin.y;
                    SDL_PushEvent(&e);
                }
            }
        }
    }
#endif

#ifdef UA_TEST_HOOKS
    // Test aid (CONTINUE, a fresh press only): UA_TITLE_KEYS=<frame>:<d|r|u>[,...] pushes the Enter key as real SDL
    // events on that menu frame: d = pressed, r = an auto-repeat of it (held), u = let go. Logs each. Inert unless set.
    {
        static int tkInit = 0, tkFrame = 0;
        static std::vector<std::pair<int, char>> tk;
        if ( !tkInit )
        {
            tkInit = 1;
            if ( const char *v = getenv("UA_TITLE_KEYS") )
                for (const char *c = v; c && *c; )
                {
                    int f = 0;
                    char op = 0;
                    if ( sscanf(c, "%d:%c", &f, &op) == 2 )
                        tk.push_back({f, op});
                    c = strchr(c, ',');
                    if ( c ) c++;
                }
        }
        if ( !tk.empty() )
        {
            tkFrame++;
            for (const auto &k : tk)
                if ( k.first == tkFrame )
                {
                    SDL_Event e;
                    SDL_zero(e);
                    e.type = k.second == 'u' ? SDL_KEYUP : SDL_KEYDOWN;
                    e.key.state = k.second == 'u' ? SDL_RELEASED : SDL_PRESSED;
                    e.key.repeat = k.second == 'r' ? 1 : 0;
                    e.key.keysym.scancode = SDL_SCANCODE_RETURN;
                    e.key.keysym.sym = SDLK_RETURN;
                    SDL_PushEvent(&e);
                    printf("[TITLEKEYS] menu frame %d: Enter %s (env mode %d, box %d)\n", tkFrame,
                           k.second == 'd' ? "down" : k.second == 'r' ? "repeat" : "up", (int)userdata.EnvMode, userdata.confirmMode);
                }
        }
    }
#endif

    // Dev aid (Help): UA_HELP_TITLE=<frames> presses the title screen's Help after that many shell
    // frames (as the button's click does: the next shell frame opens the page). Inert unless set.
    {
        static int helpWait = -2;
        if ( helpWait == -2 )
        {
            const char *h = getenv("UA_HELP_TITLE");
            helpWait = (h && h[0]) ? atoi(h) : -1;
        }
        if ( helpWait > 0 && ypaworld && userdata.EnvMode == ENVMODE_TITLE && --helpWait == 0 )
        {
            ypaworld->_helpURL = Locale::Text::Help(Locale::HELP_MAIN);
            printf("help: dev aid UA_HELP_TITLE pressed the title Help\n");
        }
    }

    // Dev aid (profiles): UA_PROFILE_SEQ=<op>,<op>... runs the Save/Load page's own functions one by one, each once
    // the shell is idle (a menu up, no level, no box) for 60 frames: new:<name> (NEW GAME as <name>), load:<name>,
    // delete:<name> (the DELETE row; logs whether the folder went and the list changed), save:<name> (SAVE under
    // that name: a new name copies the profile), import:<folder> (Import saves from that folder: every importable
    // profile), savepage (opens the Save/Load page; must be the last op), importpage:<folder> (the page with Import
    // saves open on that folder; last op), resume (LOAD MISSION on the campaign map, confirmed; LoadGame logs the level
    // and the game time it loaded at), play:<level> (its briefing,
    // started as Enter after 200 frames). A debriefing is left after 400 frames (as its Esc). A first item
    // @<frames> waits that many shell frames before the first op (after other dev aids). Inert unless set.
    {
        static std::vector<std::string> ops;
        static size_t next = 0;
        static int idle = 0, playWait = 0, debrief = 0, init = 0, startWait = 0;
        if ( !init )
        {
            init = 1;
            if ( const char *v = getenv("UA_PROFILE_SEQ") )
            {
                std::string all = v;
                for (size_t p = 0; p <= all.size(); )
                {
                    const size_t c = all.find(',', p);
                    const std::string op = all.substr(p, c == std::string::npos ? std::string::npos : c - p);
                    if ( !op.empty() && op[0] == '@' )
                        startWait = atoi(op.c_str() + 1);
                    else if ( !op.empty() )
                        ops.push_back(op);
                    if ( c == std::string::npos )
                        break;
                    p = c + 1;
                }
            }
        }
        TLevelInfo &li = ypaworld->GetLevelInfo();
        if ( !ops.empty() && li.State == TLevelInfo::STATE_DEBRIEFING && ++debrief == 400 )
        {
            printf("[SEQ] profile seq: leave the debriefing\n");
            ypaworld->_briefScreen.Stage = TBriefengScreen::STAGE_CANCEL;
        }
        if ( li.State != TLevelInfo::STATE_DEBRIEFING )
            debrief = 0;
        if ( playWait > 0 && li.State == TLevelInfo::STATE_BRIEFING && --playWait == 0 )
        {
            printf("[SEQ] profile seq: briefing: play (as Enter)\n");
            ypaworld->_briefScreen.Stage = TBriefengScreen::STAGE_PLAYLEVEL;
        }
        const bool shellIdle = li.State == TLevelInfo::STATE_MENU && !userdata.confirmMode && !playWait &&
                               userdata.envAction.action == EnvAction::ACTION_NONE &&
                               (userdata.EnvMode == ENVMODE_TITLE || userdata.EnvMode == ENVMODE_SINGLEPLAY);
        idle = shellIdle ? idle + 1 : 0;
        if ( startWait > 0 )
        {
            startWait--;
            idle = 0;
        }
        if ( next < ops.size() && idle >= 60 )
        {
            idle = 0;
            const std::string op = ops[next++];
            const size_t colon = op.find(':');
            const std::string what = op.substr(0, colon), arg = colon == std::string::npos ? "" : op.substr(colon + 1);
            int index = 0, i = 1;
            for (const auto &pr : userdata.profiles)
            {
                if ( !StriCmp(pr.name, arg) )
                    index = i;
                i++;
            }
            printf("[SEQ] profile seq: %s (profile now %s)\n", op.c_str(), userdata.UserName.c_str());
            if ( what == "new" )
            {
                userdata.userNameDir = arg;
                userdata.diskListActiveElement = 0;
                userdata.sb_0x46cdf8();
            }
            else if ( what == "load" && index )
            {
                userdata.diskListActiveElement = index;
                userdata.sub_46C914();
                // what the campaign map shows for it: missions won, missions open, play time, a mission save
                int won = 0, open = 0;
                for (const TMapRegionInfo &m : ypaworld->_globalMapRegions.MapRegions)
                {
                    won += m.Status == TMapRegionInfo::STATUS_COMPLETED;
                    open += m.Status == TMapRegionInfo::STATUS_ENABLED;
                }
                printf("[SEQ] profile %s loaded: %d missions won, %d open, play time %d, mission save %s\n", arg.c_str(), won, open,
                       ypaworld->_playersStats[1].ElapsedTime, UserData::IsHasSGM(arg, 0) ? "yes" : "no");
            }
            else if ( what == "resume" && userdata.EnvMode == ENVMODE_SINGLEPLAY )
            {
                // LOAD MISSION on the campaign map, confirmed (the confirm box's own steps)
                if ( UserData::IsHasSGM(userdata.UserName, 0) )
                {
                    userdata.sgmSaveExist = 0;
                    ypaworld->_isNetGame = false;
                    userdata.sub_bar_button->HideScreen();
                    userdata.envAction.action = EnvAction::ACTION_LOAD;
                    userdata.envAction.params[0] = 0;
                }
                else
                    printf("[SEQ] profile seq: no mission save to resume for %s\n", userdata.UserName.c_str());
            }
            else if ( what == "save" )
            {
                // SAVE under <name> (the Save page's own function; a new name makes a copy of the profile)
                userdata.userNameDir = arg;
                userdata.diskListActiveElement = index;
                userdata.sb_0x46ca74();
            }
            else if ( what == "delete" && index )
            {
                userdata.diskListActiveElement = index;
                userdata.userNameDir = arg;
                userdata.sub_46C748();
                bool listed = false;
                for (const auto &pr : userdata.profiles)
                    listed = listed || !StriCmp(pr.name, arg);
                FSMgr::iNode *n = FSMgr::iDir::findNode(correctSeparatorAndExt(Common::Env.ApplyPrefix("save:" + arg)));
                printf("[SEQ] profile seq: after delete %s: folder %s, %s\n", arg.c_str(), n ? "STILL THERE" : "gone",
                       listed ? "still listed" : "not listed");
            }
            else if ( what == "import" )
            {
                // Import saves (import_page.h) from the folder <arg>: every importable profile, as IMPORT does
                ImportPage::DevImport(&userdata, arg);
            }
            else if ( what == "savepage" && userdata.EnvMode == ENVMODE_TITLE )
            {
                // the Save/Load page, as its title button opens it (clicks / screenshots follow with UA_CLICK_AT)
                userdata.ShowSaveLoadMenu();
            }
            else if ( what == "importpage" && userdata.EnvMode == ENVMODE_TITLE )
            {
                // the Save/Load page with Import saves open, looking in the folder <arg> (as typed + Enter)
                userdata.ShowSaveLoadMenu();
                ImportPage::DevShow(&userdata, arg);
            }
#ifdef UA_TEST_HOOKS
            else if ( what == "loadfuzz" )
            {
                // TEST ONLY: every file in SAVE/<arg>, in name order: the Load Mission check, then the loader itself
                // (also for the files the check refuses), the level taken down after each. One line before each
                // load (a crash names its file) and one after; the game ends after the last.
                userdata.SaveSettings();
                ypaworld->CloseGameShell();
                std::vector<std::string> names;
                FSMgr::DirIter dir = uaOpenDir("save:" + arg);
                FSMgr::iNode *nd;
                while ( dir && dir.getNext(&nd) )
                    if ( nd->getType() == FSMgr::iNode::NTYPE_FILE )
                        names.push_back(nd->getName());
                std::sort(names.begin(), names.end());
                int checkOk = 0, loaded = 0;
                for (const std::string &n : names)
                {
                    const std::string path = "save:" + arg + "/" + n;
                    printf("[FUZZ] try %s\n", n.c_str());
                    fflush(stdout);
                    const bool ck = UserData::IsLoadableSave(path);
                    const bool ld = ypaworld->LoadGame(path) != 0;
                    if ( ld )
                        ypaworld->DeleteLevel();
                    checkOk += ck;
                    loaded += ld;
                    printf("[FUZZ] %s check=%s loader=%s\n", n.c_str(), ck ? "ok" : "refused", ld ? "loaded" : "refused");
                    fflush(stdout);
                }
                printf("[FUZZ] done: %d files, check ok %d, loaded %d\n", (int)names.size(), checkOk, loaded);
                fflush(stdout);
                exit(0);
            }
#endif
            else if ( what == "play" && userdata.EnvMode == ENVMODE_SINGLEPLAY )
            {
                ypaworld->InitBriefing(atoi(arg.c_str()));
                playWait = 200;
            }
            else
                printf("[SEQ] profile seq: %s not possible here\n", op.c_str());
            printf("[SEQ] profile seq: done %s (profile now %s)\n", op.c_str(), userdata.UserName.c_str());
        }
    }

    // Dev aid (Help key): UA_KEY_F1_AT=<menu frame>[,<frame>...] pushes a real F1 keydown through SDL's event
    // path at those shell frames, followed by an auto-repeat keydown (must be ignored) and the keyup.
    {
        static std::vector<int> at;
        static int frame = 0, init = 0;
        if ( !init )
        {
            init = 1;
            if ( const char *v = getenv("UA_KEY_F1_AT") )
                for (const char *c = v; c && *c; )
                {
                    if ( atoi(c) > 0 )
                        at.push_back(atoi(c));
                    c = strchr(c, ',');
                    if ( c ) c++;
                }
        }
        if ( !at.empty() )
        {
            frame++;
            for (int f : at)
            {
                SDL_Event e;
                SDL_zero(e);
                e.key.keysym.scancode = SDL_SCANCODE_F1;
                e.key.keysym.sym = SDLK_F1;
                if ( frame == f || frame == f + 1 )
                {
                    e.type = SDL_KEYDOWN;
                    e.key.state = SDL_PRESSED;
                    e.key.repeat = frame == f + 1; // the second one is an auto-repeat
                    SDL_PushEvent(&e);
                    printf("[KEY] F1 %s pushed at shell frame %d\n", e.key.repeat ? "repeat" : "keydown", frame);
                }
                else if ( frame == f + 2 )
                {
                    e.type = SDL_KEYUP;
                    e.key.state = SDL_RELEASED;
                    SDL_PushEvent(&e);
                }
            }
        }
    }

    // Dev aid (graphics settings): UA_SHOW_OPTIONS=1 opens Options after 200
    // menu frames (menu screenshots); =<code>,<code>,... then plays Graphics-row
    // clicks (1142 LOOK, 1245 QUALITY, 1143 ADVANCED, 1401.. ADVANCED rows, 1453 reset, 1454 BACK, 1455 its Display
    // and compatibility page, 1246 that page's Advanced graphics, 1247 its Back, 1147 Aspect,
    // 1148 Interface size, 1290 TV mode, 1295 SCREEN SYNC, 1296 FRAME RATE LIMIT, 1297 IN BACKGROUND, 1298 MONITOR) one per 30
    // frames, 1124 = OK, 1125 = Cancel, 1240 = SEND ANONYMOUS USAGE STATS, 1294 = Enemy commanders, 1456 = Edit tuning file (Display and compatibility). UA_SHOW_OPTIONS_AFTER=N waits until N
    // autostart levels were played (runtime-switch tests); autostart waits for
    // the clicks. Inert unless set. Test builds: UA_SHOW_OPTIONS_EVERY=1 plays the same clicks again on the title
    // after every autostart level (an Options change before each mission: the interface-switch cycle runs).
    static bool optPending = false;
    static size_t optAfter = 0;
    {
        static int optWait = -1;
        static std::vector<int> optCodes;
        static size_t optNext = 0;
        static bool opened = false;
#ifdef UA_TEST_HOOKS
        {
            static const bool every = getenv("UA_SHOW_OPTIONS_EVERY") && atoi(getenv("UA_SHOW_OPTIONS_EVERY")) > 0;
            static size_t armedAt = 0;
            if ( every && optWait == 0 && !optPending && !optCodes.empty() && autostartNext > armedAt &&
                 userdata.EnvMode == ENVMODE_TITLE && !userdata.confirmMode && userdata.envAction.action == EnvAction::ACTION_NONE )
            {
                armedAt = autostartNext;
                optNext = 0;
                opened = false;
                optPending = true;
                optWait = 60;
                printf("[SEQ] options clicks again before level %d of the list\n", (int)autostartNext + 1);
                fflush(stdout);
            }
        }
#endif
        if ( optWait < 0 )
        {
            optWait = 0;
            const char *so = getenv("UA_SHOW_OPTIONS");
            if ( so && so[0] && so[0] != '0' )
            {
                optWait = 200;
                optPending = true;
                if ( const char *oa = getenv("UA_SHOW_OPTIONS_AFTER") )
                    optAfter = atoi(oa);
                for (const char *c = so; *c; )
                {
                    int v = atoi(c);
                    if ( v >= 1100 )
                        optCodes.push_back(v);
                    const char *n = strchr(c, ',');
                    if ( !n )
                        break;
                    c = n + 1;
                }
            }
        }
        if ( optPending && autostartNext >= optAfter && optWait > 0 && --optWait == 0 )
        {
            // UA_SHOW_OPTIONS=input opens the Input page instead (its invert rows; no codes)
            static const bool inputPage = getenv("UA_SHOW_OPTIONS") && !strcmp(getenv("UA_SHOW_OPTIONS"), "input");
            if ( !opened && inputPage )
                userdata.ShowInputSettings();
            else if ( !opened && userdata.EnvMode != ENVMODE_SETTINGS )
                userdata.ShowOptionsMenu();
            opened = true;
            if ( optNext < optCodes.size() )
            {
                int code = optCodes[optNext++];
                printf("[SEQ] options code %d\n", code);
                fflush(stdout);
                if ( (code >= 1142 && code <= 1149) || code == 1245 || code == 1246 || code == 1247 || code == 1290 || code == 1295 || code == 1296 || code == 1297 || code == 1298 || yw_TestPageCode(code) || (code >= 1401 && code <= 1455) )
                    userdata.GfxMenuCode(code);
                else if ( code == 1124 )
                    userdata.sb_0x46aa8c();
                else if ( code == 1125 )
                    userdata.sub_46A3C0();
                else if ( code == 1240 ) // SEND ANONYMOUS USAGE STATS
                {
                    yw_UsageStatsToggle();
                    userdata.video_button->SetText(1240, yw_UsageStatsCaption());
                }
                else if ( code == 1241 ) // REPORT A BUG: the report box (the browser form where it cannot open)
                {
                    ReportBox::Open(ypaworld, "options");
                    if ( !ReportBox::IsOpen() )
                        StatsReportBug();
                }
                else if ( code == 1294 || code == 1456 ) // Enemy commanders (src/options_layout.h ID_CMDR) / Edit tuning file
                    userdata.CommanderCode(code);
                optWait = 30;
            }
            else
                optPending = false;
        }
    }

    if ( autostartWait > 0 && userdata.envAction.action == EnvAction::ACTION_NONE && !(optPending && autostartNext >= optAfter) )
    {
        autostartWait--;
        if ( autostartWait == 0 )
        {
            const std::vector<int> ids = AutostartLevels();

            if ( autostartNext < ids.size() )
            {
                int id = ids[autostartNext++];
                printf("[SEQ] autostart level %d (%d of %d)\n", id, (int)autostartNext, (int)ids.size());
#ifdef UA_TEST_HOOKS
                const size_t skirmishAt = getenv("UA_SKIRMISH_BEFORE") ? 2 : 1;   // its place in the list (1-based)
                if ( !getenv("UA_AUTOSTART_LEVEL") && autostartNext == skirmishAt && id == Skirmish::MapToStart(ypaworld) )
                    Skirmish::Arm(); // this start, and only this one, is the skirmish (skirmish.h)
#endif
                fflush(stdout);
                userdata.envAction.action = EnvAction::ACTION_PLAY;
                userdata.envAction.params[0] = id;
                userdata.envAction.params[1] = id;
            }
        }
    }

    // Dev aid: UA_MP_HOST / UA_MP_JOIN drive the multiplayer menu with no
    // input (auto-host a session / auto-connect to one). Inert unless the
    // env vars are set; state machine lives in UserData::MpAutoDrive().
    if ( userdata.envAction.action == EnvAction::ACTION_NONE )
        userdata.MpAutoDrive();

    // First-launch graphics benchmark (gfxsettings.cpp): one silent level run, started from the title menu once the
    // look is chosen (the first-start look choice comes first; the benchmark measures that look's quality)
    {
        static int titleFrames = 0;
        titleFrames = (userdata.EnvMode == ENVMODE_TITLE && !userdata.confirmMode) ? titleFrames + 1 : 0;
        if ( titleFrames >= 60 && userdata.envAction.action == EnvAction::ACTION_NONE && !AppRestart::Requested() &&
             getenv("UA_AUTOSTART_LEVEL") == nullptr )
        {
            const int id = GfxSettings::BenchTake();
            if ( id > 0 )
            {
                printf("[SEQ] graphics benchmark: level %d\n", id);
                fflush(stdout);
                userdata.envAction.action = EnvAction::ACTION_PLAY;
                userdata.envAction.params[0] = id;
                userdata.envAction.params[1] = id;
            }
        }
    }

    // Dev aid: UA_QUIT_AT_TITLE=<frames>: after every UA_AUTOSTART_LEVEL level was played, quit through the normal
    // Exit path once back on the title for that many frames (clean-quit checks). Inert unless set.
    {
        static int quitWait = -2;
        if ( quitWait == -2 )
        {
            const char *q = getenv("UA_QUIT_AT_TITLE");
            quitWait = (q && q[0]) ? atoi(q) : -1;
        }
        if ( quitWait > 0 && !AutostartLevels().empty() && autostartNext >= AutostartLevels().size() &&
             userdata.EnvMode == ENVMODE_TITLE && userdata.envAction.action == EnvAction::ACTION_NONE && --quitWait == 0 )
        {
            printf("[SEQ] dev aid UA_QUIT_AT_TITLE: quit\n");
            userdata.envAction.action = EnvAction::ACTION_QUIT;
        }
    }

    // RESTART NOW (app_restart.h): leave through the normal quit (the profile is saved) once back in the menu
    if ( AppRestart::Requested() && userdata.envAction.action == EnvAction::ACTION_NONE )
        userdata.envAction.action = EnvAction::ACTION_QUIT;

    // a mission kept for a restart (LookSnapshot::WriteResume): it comes back once the player's profile is up, on a
    // normal desktop start only (a harness run or a VR session in the same folder neither loads nor consumes it)
    static bool resumeLoad = false;
    static const bool resumeStart = []() {
        for (const char *k : {"UA_AUTOSTART_LEVEL", "UA_SHOW_OPTIONS", "UA_SHOW_INPUT", "UA_SHOW_BRIEFING", "UA_SHOW_CINEMA", "UA_VR"})
            if ( getenv(k) && getenv(k)[0] )
            {
                printf("restart: %s set: a kept mission is left for a normal start\n", k);
                return false;
            }
        return true;
    }();
    if ( userdata.envAction.action == EnvAction::ACTION_NONE && !AppRestart::Requested() && resumeStart &&
#ifdef UA_VR_ENABLED
         !VR::Active() &&
#endif
         LookSnapshot::ResumePending(userdata.UserName) )
    {
        resumeLoad = true;
        // loaded as the campaign map's Load does (from the single-player screen), so the mission's end shows the
        // debriefing and the map again, as it would have without the restart (from the title it skipped both)
        if ( userdata.EnvMode == ENVMODE_TITLE )
        {
            userdata.titel_button->HideScreen();
            userdata.sub_bar_button->ShowScreen();
            userdata.EnvMode = ENVMODE_SINGLEPLAY;
        }
        userdata.envAction.action = EnvAction::ACTION_LOAD;
    }

    if ( userdata.envAction.action == EnvAction::ACTION_QUIT )
    {
        CoopSaveNet::Shutdown();      // a co-op save being written is finished first (src/coop_save_net.h)
        CoopPage::Shutdown(ypaworld); // a co-op session is left first: its campaign state back before the profile is saved
#ifndef __ANDROID__
        // save while the menu is still up: if it fails the player sees why and can fix it
        // and Quit again (saving again) or Quit again within the notice to leave without it
        // (a guest quitting from a co-op session saves nothing: src/coop_page.h SkipsQuitSave)
        const bool saved = CoopPage::SkipsQuitSave() || userdata.SaveSettings();
        if ( saved && AppRestart::Requested() )
            yw_JoinLinkNoteRestart();   // a join link answered in this run is not asked again (src/join_link.h)
        if ( !saved && AppRestart::Requested() )
        {
            // RESTART NOW, but the profile could not be saved: no restart (it would start from the old profile); the
            // player stays in the game with the saving-failed notice, and a later Quit asks as usual
            AppRestart::Cancel();
            ypa_log_out("Restart: the profile could not be saved; restart cancelled, staying in the menu\n");
            userdata.envAction.action = EnvAction::ACTION_NONE;
            return 1;
        }
        if ( !saved && !SaveSafety::QuitRetryPending(SDL_GetTicks()) )
        {
            SaveSafety::ArmQuitRetry(SDL_GetTicks());
            ypa_log_out("Quit: the profile could not be saved; staying in the menu (Quit again to leave anyway)\n");
            userdata.envAction.action = EnvAction::ACTION_NONE;
            return 1;
        }
        g_quitSaved = true;   // nothing more to save on the way out
#endif
        return 0;
    }
    else if ( userdata.envAction.action == EnvAction::ACTION_PLAY )
    {
        SkirmishPage::Close(ypaworld); // a level starting from the title (any start): the SKIRMISH page is not left open
        CoopPage::Close(ypaworld);     // nor the CO-OP CAMPAIGN page (a session it had is left)
        StatsLevelRequested();
        userdata.SaveSettings();
        ypaworld->CloseGameShell();

        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

        if ( !userdata.SaveBuildProtoState() )
            return 0;
        dword_513638 = 0; // single player: the snapshot is restored only when this mission is aborted

        yw_arg161 v22;
        v22.lvlID = userdata.envAction.params[0];
        v22.field_4 = 0;

#ifdef UA_TEST_HOOKS
        TestLineUpMission();
#endif
        if ( !ypaworld->ypaworld_func183(&v22) )
        {
            // a skirmish that could not start (its stations, or any loader error: a missing or damaged map, script, set or
            // picture) (skirmish.h): the title and the SKIRMISH page come back, saying so
            if ( const int failure = Skirmish::TakeStartFailure() )
            {
                userdata.envAction.action = EnvAction::ACTION_NONE;
                const bool stations = failure == Skirmish::FAIL_STATIONS;
                const int back = BackToMenuAfterFailedLoad("Skirmish", stations ? "its stations could not be created"
                                                                                : "its map could not be loaded", false);
                if ( back && userdata.EnvMode == ENVMODE_TITLE )
                    SkirmishPage::OpenFailed(ypaworld, stations);   // the page again, saying so
                return back;
            }
            ypa_log_out("Sorry, unable to init this level!\n");
            UsageStats::Error("level_load_failed", -1, StatsPreset(), v22.lvlID);

            ypaworld->DeinitGameShell();
            return 0;
        }
        StatsLevelBegin(v22.lvlID);
        GameScreenMode = GAME_SCREEN_MODE_GAME;
        Input::Engine.QueryInput(&input_states);
    }
    else if ( userdata.envAction.action == EnvAction::ACTION_LOAD && !resumeLoad &&
              !CoopSaveNet::SingleMayLoad( fmt::sprintf("save:%s/%d.sgm", userdata.UserName, 0) ) )
    {
        // a saved co-op game is never loaded in single player (src/coop_save.h): the menu stays and says why
        userdata.envAction.action = EnvAction::ACTION_NONE;
        yw_NoteLoadRefused(Locale::ADV_SAVE_V_COOP);
        printf("UA: Load Mission: the mission save is a saved co-op game: refused in single player\n");
        fflush(stdout);
    }
    else if ( userdata.envAction.action == EnvAction::ACTION_LOAD )
    {
        StatsLevelRequested();
        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

        const TLevelInfo &a4 = ypaworld->GetLevelInfo();

        userdata.SaveSettings();
        ypaworld->CloseGameShell();

        if ( !userdata.SaveBuildProtoState() )
            return 0;
        dword_513638 = 0; // as above: only an abort of this mission restores the snapshot

        ypaworld->ClearWonReplay();
        const bool resume = resumeLoad;
        resumeLoad = false;
        if ( resume ? !LookSnapshot::LoadResume(ypaworld) : !ypaworld->LoadGame( fmt::sprintf("save:%s/%d.sgm", userdata.UserName, 0) ) )
        {
            ypa_log_out("Error while loading level (level %d, User %s\n", a4.LevelID, userdata.UserName.c_str());

            if ( !resume )
            {
                // a damaged mission save (LoadGame took its half-built level down): the menu comes back
                userdata.envAction.action = EnvAction::ACTION_NONE;
                return BackToMenuAfterFailedLoad("Load Mission");
            }
            ypaworld->DeinitGameShell();
            return 0;
        }
        StatsLevelBegin(ypaworld->GetLevelInfo().LevelID);
        GameScreenMode = GAME_SCREEN_MODE_GAME;
        Input::Engine.QueryInput(&input_states);
    }
    else if ( userdata.envAction.action == EnvAction::ACTION_NETPLAY )
    {
        StatsLevelRequested();
        // a co-op campaign mission writes nothing at its start: its page keeps the campaign state in memory and puts it
        // back after the mission (src/coop_page.h)
        if ( CoopPage::OwnsRestore() )
            dword_513638 = 0;
        else
        {
        userdata.SaveSettings();

        if ( !userdata.SaveBuildProtoState() )
            return 0;

        dword_513638 = 1;
        }

        ypaworld->CloseGameShell();

        yw_arg161 v22;
        v22.lvlID = userdata.envAction.params[0];
        v22.field_4 = 0;

        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

        bool built = false;
        // which kind of start this is, taken before the loader runs (a failing shared load can end the session itself)
        const bool coopStart = CoopPage::OwnsRestore();
        const bool sharedStart = g_netShared.Active();
#ifdef UA_TEST_HOOKS
        // test aid UA_COOP_FAIL_LOAD=1: a co-op mission's build fails on this computer (the failure path below)
        if ( CoopPage::OwnsRestore() && getenv("UA_COOP_FAIL_LOAD") )
            printf("[COOP-TEST] the mission's build fails here (test aid)\n");
        else
#endif
        built = ypaworld->ypaworld_func179(&v22) != 0;
        if ( !built )
        {
            if ( coopStart || sharedStart )
            {
                // a shared station's mission that could not be built here: back to the menu, the session left (a co-op
                // campaign's: back to its page, which says so)
                userdata.envAction.action = EnvAction::ACTION_NONE;
                return BackToMenuAfterFailedLoad("Shared station", "its mission could not be built", false, coopStart);
            }
            ypa_log_out("Sorry, unable to init this level for network!\n");
            UsageStats::Error("level_load_failed", -1, StatsPreset(), v22.lvlID);
            ypaworld->DeinitGameShell();

            return 0;
        }
        StatsLevelBegin(v22.lvlID);

        GameScreenMode = GAME_SCREEN_MODE_GAME;
        Input::Engine.QueryInput(&input_states);
    }
    else if ( userdata.envAction.action == EnvAction::ACTION_REPLAY )
    {
        std::string repname = sub_4107A0(world_update_arg.TimeStamp);
        if ( repname.empty() )
        {
            userdata.lastInputEvent = world_update_arg.TimeStamp;
            return 1;
        }

        if ( !userdata.SaveBuildProtoState() )
            return 0;

        dword_513638 = 1;

        ypaworld->CloseGameShell();

        GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;

        if ( ypaworld->ypaworld_func162(repname) )
        {
            dword_513630 = 1;
            GameScreenMode = GAME_SCREEN_MODE_REPLAY;
        }
        else
        {
            ypa_log_out("Sorry, unable to init player!\n");
            // the demo never ran: put back the state taken for it and drop its restore flag,
            // so a later mission's win is not rolled back to it
            if ( dword_513638 )
            {
                ypaworld->LoadSettings("settings.tmp", userdata.UserName,
                                       (World::SDF_BUDDY | World::SDF_PROTO | World::SDF_USER), false);
                dword_513638 = 0;
            }
            world_update_arg.TimeStamp = 0;
            userdata.lastInputEvent = 0;

            if ( !ypaworld->OpenGameShell() )
            {
                ypa_log_out("GameShell-Error!!!\n");
                ypaworld->DeinitGameShell();
                return 0;
            }

            GameScreenMode = GAME_SCREEN_MODE_MENU;
        }

        Input::Engine.QueryInput(&input_states);
    }

    return 1;
}


#ifdef UA_TEST_HOOKS
uint32_t g_testFrameMeasured = 0; // TEST ONLY: the speed probe's real-time base
#endif

int ProcessNextFrame()
{
#ifdef UA_VR_ENABLED
    VR::FrameStart(); // backend pacing + timing; no-op when VR is off
#endif
    StatsTick(); // usage stats: session clock + preset changes (O(1))
#ifdef UA_TEST_HOOKS
    SoakAid::LoopBeat((int)GameScreenMode); // test aid UA_SOAK_BEAT: the heartbeat of the main loop
#endif

    // the Options pages take or give back the controller's D-pad / A / B before this frame's input is polled
    userdata.OptionsPadFrame(GameScreenMode == GAME_SCREEN_MODE_MENU);
    input_states = TInputState();
    Input::Engine.QueryInput(&input_states);

#ifdef UA_VR_ENABLED
    const bool resetPeriod = userdata.ResetInputPeriod;
#endif
    if ( userdata.ResetInputPeriod )
    {
        input_states.Period = 2; // (= 1 + the old per-frame tick)
        userdata.ResetInputPeriod = false;
        GameClock::Reset();
    }
    else
    {
#ifdef __ANDROID__
        // Quest: unchanged (VR::TickMs below sets the tick from the display clock).
        input_states.Period++;
#else
        // Desktop: the same game speed at every frame rate (game_clock.h).
#ifdef UA_TEST_HOOKS
        g_testFrameMeasured = input_states.Period;
        TestProbe::Frame(input_states.Period);
#endif
        input_states.Period = GameClock::FrameTicks(input_states.Period);
#endif
    }

#ifdef UA_VR_ENABLED
    {
        // OpenXR: game tick from the runtime's display clock (VR::TickMs); returns the
        // measured value unchanged when VR is off.
        uint32_t vrTick = VR::TickMs(input_states.Period);
        if ( !resetPeriod )
            input_states.Period = vrTick;
    }
#endif
    
    world_update_arg.DTime = input_states.Period;
    world_update_arg.field_8 = &input_states;

    world_update_arg.TimeStamp += input_states.Period;
    

#if !defined(__ANDROID__)
    // Send Feedback (src/report_box.h): its key opens it; while it is open the frame's input is the box's
    ReportBox::Frame(ypaworld, &input_states, GameScreenMode == GAME_SCREEN_MODE_MENU, GameScreenMode == GAME_SCREEN_MODE_GAME);
#endif
    // the ally's chat line and request keys (src/teammate_link.h): nothing outside a mission with an allied station
    Teammate::InputFrame(ypaworld, &input_states, GameScreenMode == GAME_SCREEN_MODE_GAME);
    // the co-op chat line inside a shared mission (src/coop_chat.h): nothing outside a shared co-op session
    CoopChat::MissionInput(ypaworld, &input_states, GameScreenMode == GAME_SCREEN_MODE_GAME);
    // the ping key inside a shared mission (src/coop_ping.h): nothing outside a shared co-op session
    CoopPing::MissionInput(ypaworld, &input_states, GameScreenMode == GAME_SCREEN_MODE_GAME);

    // If mouse captured, enable releative mouse control (not while the report box is open: the pointer is needed)
    if (ypaworld->_mouseGrabbed && !ReportBox::IsOpen())
        System::SetReleativeMouse(true);
    else
        System::SetReleativeMouse(false);
    
    Gui::Root::Instance.TimersUpdate( input_states.Period );

    if ( GameScreenMode == GAME_SCREEN_MODE_MENU )
    {
        return ProcessMenuFrame();
    }
    else if ( GameScreenMode == GAME_SCREEN_MODE_GAME )
    {
        return ProcessGameplayFrame();
    }
    else if ( GameScreenMode == GAME_SCREEN_MODE_REPLAY )
    {
        return ProcessReplayFrame();
    }
    return 1;
}

int init_classesLists_and_variables()
{
    ypa_log__ypa_general_log();
    init_d3dlog();
    init_dinputlog();

    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_nucleus>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_rsrc>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_bitmap>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_skeleton>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ilbm>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_sklt>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ade>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_area>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_base>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_bmpanim>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_amesh>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_particle>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_embed>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_idev>() );
    //Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_input>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_itimer>() );
    //Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_iwimp>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_sample>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_wav>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_button>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_network>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_winp>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_wintimer>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_windp>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypaworld>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypabact>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypatank>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_yparobo>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypamissile>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypaflyer>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypacar>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypaufo>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_ypagun>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_3ds>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_image>() );
    Nucleus::ClassList.push_back( Nucleus::MakeClassDescr<NC_STACK_Obj3D>() );

    return 1;
}

void deinit_globl_engines()
{
    if ( tform_inited )
        TF::Engine.Deinit();
    if ( input_inited )
        Input::Engine.Deinit();
    if ( audio_inited )
        SFXEngine::SFXe.deinit();

    ypa_log_out("Nucleus shutdown:\n");
}

int WinMain__sub0__sub0()
{
    ypaworld = 0;
    GameScreenMode = GAME_SCREEN_MODE_UNKNOWN;
    userdata.clear();
    input_states = TInputState();
    world_update_arg = base_64arg();

    if ( !init_classesLists_and_variables() )
    {
        sub_412038("Couldn't open Nucleus!");
        deinit_globl_engines();
        return 0;
    }

    Common::Env.AddGlobalIniKey("gfx.display  = win3d.class");
    Common::Env.AddGlobalIniKey("gfx.display2 = windd.class");
    Common::Env.AddGlobalIniKey("gfx.engine     = gfx.engine");
    Common::Env.AddGlobalIniKey("tform.engine   = tform_ng.engine");
    Common::Env.AddGlobalIniKey("input.engine   = input.engine");
    Common::Env.AddGlobalIniKey("input.wimp     = winp");
    Common::Env.AddGlobalIniKey("input.keyboard = winp");
    Common::Env.AddGlobalIniKey("input.slider[10] = winp:mousex");
    Common::Env.AddGlobalIniKey("input.slider[11] = winp:mousey");
    Common::Env.AddGlobalIniKey("input.slider[12] = winp:joyx winp:joyrudder");
    Common::Env.AddGlobalIniKey("input.slider[13] = winp:joyy");
    Common::Env.AddGlobalIniKey("input.slider[14] = winp:joythrottle");
    Common::Env.AddGlobalIniKey("input.slider[15] = winp:joyhatx");
    Common::Env.AddGlobalIniKey("input.slider[16] = winp:joyhaty");
    Common::Env.AddGlobalIniKey("input.button[16] = winp:joyb0");
    Common::Env.AddGlobalIniKey("input.button[17] = winp:joyb1");
    Common::Env.AddGlobalIniKey("input.button[18] = winp:joyb2");
    Common::Env.AddGlobalIniKey("input.button[19] = winp:joyb3");
    Common::Env.AddGlobalIniKey("input.button[20] = winp:joyb4");
    Common::Env.AddGlobalIniKey("input.button[21] = winp:joyb5");
    Common::Env.AddGlobalIniKey("input.button[22] = winp:joyb6");
    Common::Env.AddGlobalIniKey("input.button[23] = winp:joyb7");

    audio_inited = SFXEngine::SFXe.init();
#if UA_BACKGROUND_ROW
    {
        // IN BACKGROUND (src/background_mode.h): the window's changes mute (yw_game.cpp)
        void yw_BackgroundChanged(bool background);
        System::SetBackgroundHook(yw_BackgroundChanged);
        System::BackgroundSetting();   // read and logged once
    }
#endif
    input_inited = Input::Engine.Init();
    tform_inited = TF::Engine.Init();

    if ( !audio_inited )
    {
        sub_412038("Couldn't open audio engine!");
        deinit_globl_engines();
        return 0;
    }

    if ( !tform_inited )
    {
        sub_412038("Couldn't open tform engine!");
        deinit_globl_engines();
        return 0;
    }
    if ( !input_inited )
    {
        sub_412038("Couldn't open input engine!");
        deinit_globl_engines();
        return 0;
    }

    return 1;
}

// One profile at start-up: true when it loaded.
static bool LoadStartProfile(const std::string &name, const std::string &settingsFileName)
{
    userdata.UserName = name;
    userdata.IgnoreScoreSaving = true; // (as at start-up: a retry never writes a half-read profile over another one)
    userdata.diskListActiveElement = -1;

    int v8 = 1;
    for ( ProfileList::iterator it = userdata.profiles.begin(); it != userdata.profiles.end(); it++ )
    {
        if ( !StriCmp(it->name, userdata.UserName) )
        {
            userdata.diskListActiveElement = v8;
            break;
        }

        v8++;
    }

    return ypaworld->LoadSettings(settingsFileName,
                                  userdata.UserName,
                                  World::SDF_ALL,
                                  true, true) != 0;
}

static bool ProfileFolderExists(const std::string &name)
{
    FSMgr::DirIter dir = uaOpenDir(fmt::sprintf("save:%s", name));
    return (bool)dir;
}

// Nothing readable: a recovery profile in a new folder (start_profile.h). Always returns with the game able to reach
// the title: if the folder or the settings cannot be written (a read-only folder, a full disk, a co-op session's
// guard) it goes on with the clean settings in memory, and the save-failure notice says so.
static void RecoverProfile(const std::string &cleanState, bool defaultNamed, bool defaultFolderExists)
{
    const std::string name = StartProfile::RecoveryName(ProfileFolderExists);
    const std::string file = fmt::sprintf("%s/user.txt", name);
    ypa_log_out("Warning: no profile could be read, making a new profile %s\n", name.c_str());

    bool created = false, saved = false, loaded = false;
    if ( !name.empty() && CoopPage::ProfileWriteAllowed(file) )
        created = uaCreateDir(fmt::sprintf("save:%s", name)) && ProfileFolderExists(name);
    if ( !created )
    {
        ypa_log_out("Unable to create the profile folder %s\n", name.c_str());
        SaveSafety::NoteFailure(file, SDL_GetTicks());
    }

    userdata.UserName = name;
    if ( created )
        saved = ypaworld->SaveSettings(&userdata, file, World::SDF_ALL); // (a failure is noted for the notice)
    if ( saved )
    {
        bool listed = false;
        for (const ProfilesNode &p : userdata.profiles)
            listed = listed || !StriCmp(p.name, name);
        if ( !listed )
        {
            userdata.profiles.emplace_back();
            userdata.profiles.back().name = name;
        }
        loaded = LoadStartProfile(name, file);
    }
    if ( !loaded )
    {
        ypa_log_out("The new profile %s could not be %s: going on with the starting settings\n", name.c_str(),
                    saved ? "loaded" : "saved");
        ypaworld->RestoreSettingsText(cleanState);
        userdata.UserName = name;
        userdata.diskListActiveElement = -1;
    }

    const StartProfile::Outcome o = StartProfile::AfterRecovery(defaultNamed, defaultFolderExists, created, saved, loaded);
    userdata.KeepStartDefault = o.pinDefault;
    if ( o.publishDefault && !uaReplaceFile("env:user.def", name) )
        SaveSafety::NoteFailure("env:user.def", SDL_GetTicks());
}

int yw_initGameWithSettings()
{
    // the settings before any profile is read: put back before every further attempt (a profile that failed half
    // way leaves nothing behind), and what a recovery profile starts with
    std::string cleanState;
    ypaworld->SettingsText(&userdata, World::SDF_ALL, &cleanState, "start-up settings");

    std::string defName;
    if ( FSMgr::FileHandle *user_def = uaOpenFileAlloc("env:user.def", "r") )
    {
        user_def->ReadLine(&defName);
        delete user_def;
    }
    else
        ypa_log_out("Warning: No default user set\n");

    const bool defNamed = !defName.empty();
    const bool defFolder = defNamed && ProfileFolderExists(defName);

    // the default profile, when its settings file can be opened (as before)
    if ( defNamed )
    {
        if ( FSMgr::FileHandle *user_txt = uaOpenFileAlloc(fmt::sprintf("save:%s/user.txt", defName), "r") )
        {
            delete user_txt;
            if ( LoadStartProfile(defName, fmt::sprintf("%s/user.txt", defName)) )
                return 1;
            ypa_log_out("Warning: profile %s could not be read; it is kept as it is\n", defName.c_str());
            ypaworld->RestoreSettingsText(cleanState);
        }
        else
            ypa_log_out("Warning: default user file doesn't exist or cannot be read (save:%s/user.txt)\n", defName.c_str());
    }

    // then SDU7, then any other profile that can be read (none of them becomes the default because of this)
    std::vector<std::string> others;
    others.push_back("SDU7");
    for (const ProfilesNode &p : userdata.profiles)
        others.push_back(p.name);
    for (size_t i = 0; i < others.size(); i++)
    {
        const std::string &name = others[i];
        bool seen = (defNamed && !StriCmp(name, defName));
        for (size_t k = 0; k < i && !seen; k++)
            seen = !StriCmp(name, others[k]);
        if ( seen )
            continue;
        FSMgr::FileHandle *f = uaOpenFileAlloc(fmt::sprintf("save:%s/user.txt", name), "r");
        if ( !f )
            continue;
        delete f;
        if ( LoadStartProfile(name, (name == "SDU7") ? std::string("sdu7/user.txt") : fmt::sprintf("%s/user.txt", name)) )
        {
            const StartProfile::Outcome o = StartProfile::AfterFallback(defNamed, defFolder);
            userdata.KeepStartDefault = o.pinDefault;
            if ( defNamed && StriCmp(name, defName) )
                ypa_log_out("Started with profile %s; the default stays %s\n", name.c_str(), defFolder ? defName.c_str() : "(none)");
            return 1;
        }
        ypa_log_out("Warning: profile %s could not be read; it is kept as it is\n", name.c_str());
        ypaworld->RestoreSettingsText(cleanState);
    }

    RecoverProfile(cleanState, defNamed, defFolder);
    return 1;
}

void ReadSnapsDir()
{
    FSMgr::DirIter dir = uaOpenDir("env:snaps/");

    if ( dir )
    {
        FSMgr::iNode *entr;
        while ( dir.getNext(&entr) )
        {
            if ( entr->getType() == FSMgr::iNode::NTYPE_FILE && !StriCmp(entr->getName().substr(0, 4), "demo") )
                userdata.snaps.push_back( fmt::sprintf("env:snaps/%s", entr->getName()) );
        }
    }
}

void sub_4113E8()
{
    if ( ypaworld )
    {
        CoopSaveNet::Shutdown();          // a co-op save being written is finished first, in a mission too (src/coop_save_net.h)
        if ( GameScreenMode == GAME_SCREEN_MODE_GAME )
        {
            ypaworld->DeleteLevel();
            ypaworld->DeinitGameShell();
        }
        else if ( GameScreenMode == GAME_SCREEN_MODE_MENU )
        {
            CoopPage::Shutdown(ypaworld); // the window closed or the system quits: a co-op session left first (coop_page.h)
            if ( !g_quitSaved && !CoopPage::SkipsQuitSave() )
                userdata.SaveSettings();
            ypaworld->CloseGameShell();
            ypaworld->DeinitGameShell();
        }

        ypaworld->Delete();
    }

    NetHelpGame::AtQuit();   // a co-op host's router forwarding removed, a bounded wait (src/net_helper_game.h)
    deinit_globl_engines();
}

int WinMain__sub0__sub1()
{
    buildDate = "Jul 09 1998  23:52:47";
//    strcpy(buildDate, __DATE__);
//    strcat(buildDate, " ");
//    strcat(buildDate, __TIME__);

    ypaworld = Nucleus::CInit<NC_STACK_ypaworld>( { {NC_STACK_ypaworld::YW_ATT_BUILD_DATE, std::string(buildDate)} } );
    
    Gui::UA::yw = ypaworld;
#ifndef __ANDROID__
    // "Enable Joystick" off silences the sticks too (src/winp.cpp CheckSticks)
    NC_STACK_winp::SetJoystickOffQuery([]() { return ypaworld && (ypaworld->_preferences & World::PREF_JOYDISABLE) != 0; });
#endif
    
    if ( !ypaworld )
    {
        ypa_log_out("Unable to init ypaworld.class\n");
        return 0;
    }

    if ( !ypaworld->InitGameShell(&userdata) )
    {
        ypa_log_out("Unable to init shell structure\n");
        return 0;
    }

    if ( !yw_initGameWithSettings() )
    {
        ypa_log_out("Unable to init game with default settings\n");
        return 0;
    }

    if ( !userdata.HasInited && !ypaworld->OpenGameShell())
    {
        ypa_log_out("Error: Unable to open Gameshell\n");
        return 0;
    }

    GameScreenMode = GAME_SCREEN_MODE_MENU;
    ReadSnapsDir();

    return 1;
}

void HandleMods()
{
    std::string modname;
    
    std::vector<std::string> &cmdl = System::GetCmdLineArray();
    int32_t i = System::FindCmdLineArg("-mod");
    if (i >= 0 && i + 1 < (int32_t)cmdl.size())
        modname = cmdl[i + 1];
    
    if (modname.empty())
        return;
    
    FSMgr::iNode *node = FSMgr::iDir::findNode("mods");
    
    if (!node || node->getType() != FSMgr::iNode::NTYPE_DIR)
        return;
    
    node->Detach();
    
    FSMgr::iNode *imod = ((FSMgr::iDir *)node)->getNode(modname);
    
    if (!imod || imod->getType() != FSMgr::iNode::NTYPE_DIR)
    {
        delete node;
        return;
    }
    
    imod->Detach();
    delete node;
    
    FSMgr::iDir *mod = dynamic_cast<FSMgr::iDir *>(imod);
    if (!mod)
    {
        delete imod;
        return;
    }

    // Detach original basepath "save" and "env" dirs
    FSMgr::iDir::GetRoot()->Detach("save");
    FSMgr::iDir::GetRoot()->Detach("env");
    
    // Make sure save and env created in mod dir and complete replace it
    FSMgr::iDir::GetRoot()->addNode( mod->MakeDir("save") );
    FSMgr::iDir::GetRoot()->addNode( mod->MakeDir("env") );
    
    FSMgr::iDir::GetRoot()->Override( mod );
    
    delete mod;
    
    World::AllowMods(true);
}

int WinMain__sub0()
{
    if ( WinMain__sub0__sub0() )
    {
        std::vector<std::string> &cmdl = System::GetCmdLineArray();
        int32_t i = System::FindCmdLineArg("-env");
        if (i >= 0 && i + 1 < (int32_t)cmdl.size())
            Common::Env.SetPrefix("env", cmdl[i + 1]);

        if ( WinMain__sub0__sub1() )
            return 1;
        deinit_globl_engines();
    }

    return 0;
}

#ifndef __ANDROID__
// The frame cap's clock (src/frame_pacer.h): the performance counter in ms; sleeps of any length where the
// system has them (nanosleep), whole milliseconds on Windows (SDL_Delay).
struct PaceClock
{
    double k = 1000.0 / SDL_GetPerformanceFrequency();   // ms per counter tick
#ifdef UA_TEST_HOOKS
    double asked = 0, longest = 0;                        // test builds' [FPS] line
#endif
    double Now() { return SDL_GetPerformanceCounter() * k; }
    void SleepMs(double ms)
    {
#ifdef UA_TEST_HOOKS
        const double t0 = Now();
        asked += ms;
#endif
#ifdef _WIN32
        SDL_Delay((uint32_t)ms);
#else
        struct timespec ts;
        ts.tv_sec = (time_t)(ms / 1000.0);
        ts.tv_nsec = (long)((ms - ts.tv_sec * 1000.0) * 1000000.0);
        nanosleep(&ts, NULL);
#endif
#ifdef UA_TEST_HOOKS
        longest = std::max(longest, Now() - t0);
#endif
    }
    void GiveWay() { SDL_Delay(0); }
};

// UA_PACE_LOG: seconds between pacing summary lines (unset = none; empty, 0 or not a number = 5; at least 1)
static double PaceLogSeconds()
{
    const char *e = getenv("UA_PACE_LOG");
    if ( !e )
        return 0;
    const double s = atof(e);
    return s > 0 ? std::max(1.0, s) : 5.0;
}
#endif

uint32_t maxTicks = 1000/60; // init on 60FPS

#ifdef __ANDROID__
// Quest: called by the NativeActivity shell (platform/quest/.../ua_main_android.cpp)
// on the android_main thread, after EGL + OpenXR are up and the CWD is the data dir.
extern "C" int UA_main(int argc, char *argv[])
#else
int main(int argc, char *argv[])
#endif
{
#ifdef _WIN32
    // Windows: the launcher pipes the console output into engine.log; unbuffered, so nothing is lost on a crash.
    // (No _IOLBF here: the Windows C runtime treats it as full buffering, which held back the last lines.)
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
#else
    // Line-buffer stdout/stderr so logs are visible when redirected to a file
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IOLBF, 0);
#endif

    // a join link (src/join_link.h) is hostile input: nothing from its marker on is read as an option or restarted with
    const int optArgs = JoinLink::Capture(argc, argv);
    for(int i = 0; i < optArgs; ++i)
        System::AddCmdLine( std::string(argv[i]) );
    AppRestart::SaveArgs(optArgs, argv);
    if ( JoinLink::Last() != JoinLink::NONE )
        printf("[JOINLINK] started with a join link: %s\n", JoinLink::LogText(JoinLink::Last()));

    System::IniConf::Init();

    // Commander tuning from ./ai-tuning.txt (the CWD is the game-data
    // dir). Absent file = compiled-in 1998 values, classic commander.
    AITune::Load();
    FSMgr::iDir::setBaseDir("");
    
    HandleMods();
    
    System::IniConf::ReadFromNucleusIni();
    bool gfxVbo = System::IniConf::GfxVBO.Get<bool>();
    
    if (System::IniConf::DevMode.Get<bool>() || System::FindCmdLineArg("-devmode") >= 0)
        World::AllowMods(true);        
    
    System::Init(!gfxVbo);
    
    GFX::Engine.Init();
#ifdef UA_VR_ENABLED
    VR::Init(); // UA_VR=sim selects the desktop simulator; unset = flat game
#endif
    System::Movie.Init();
    
    Gui::UA::Init();

    if ( !WinMain__sub0() )
        return 0;

    System::IniConf::ReadFromNucleusIni();

    // anonymous usage stats (opt-in): the answer, the crash handler, "launch"
    StatsStart();

#ifdef __ANDROID__
    uint32_t ticks = 0;
#endif
    
    Gui::Root::Instance.SetHwCompose(true);
    ypaworld->LoadGuiFonts();
    ypaworld->CreateNewGuiElements();
    
    
    //Gui::Root::Instance.AddPortal( Common::Point(640, 480), Common::Rect(0, 0, 300, 300));
    
    // New gui test windows
    /*Gui::UAWindow *smpl = new Gui::UAWindow("Test1", Common::PointRect(100, 100, 200, 300), 
        Gui::UAWindow::FLAG_WND_RESIZEABLE | 
        Gui::UAWindow::FLAG_WND_VSCROLL | 
        Gui::UAWindow::FLAG_WND_CLOSE );
    smpl->SetEnable(true);
    smpl->SetAlpha(190);

    Gui::Root::Instance.AddWidget(smpl);   
    
    Gui::UAWindow *smpl2 = new Gui::UAWindow("Test2", Common::PointRect(0, 0, 50, 60), 
        Gui::UAWindow::FLAG_WND_RESIZEABLE | 
        Gui::UAWindow::FLAG_WND_VSCROLL | 
        Gui::UAWindow::FLAG_WND_CLOSE |
        Gui::UAWindow::FLAG_WND_HELP | 
        Gui::UAWindow::FLAG_WND_MAXM |
        Gui::UAWindow::FLAG_WND_HSCROLL);
    smpl2->SetEnable(true);*/
    //smpl2->SetAlpha(190);
    
    //scl->MoveTo(100, 100);
    //scl->ResizeWH(300, 360);
    
    //Gui::Root::Instance.AddWidgetPortal(0, smpl2);  
    //Gui::Root::Instance.AddWidget(smpl2);  
    //smpl->AddChild(smpl2);
    
   
    

//    int fps = 0;
//    uint32_t fpstick = SDL_GetTicks() + 1000;

    while ( true )
    {
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_FPS_LOG=1 prints the frames really run every two seconds (a hidden window is never
        // synced, so this is the frame cap at work wherever a frame costs less than the cap allows), with the time per
        // frame spent working (frame + events, the swap included), in the swap, asked of the sleep and really slept,
        // and the frames that started late (more than a period behind: the pacing starts afresh)
        static const bool fpsLog = getenv("UA_TEST_FPS_LOG") != NULL;
        static uint64_t tWork = 0, tSleepAsk = 0, tSleepGot = 0, tSwap = 0, tYield = 0, tMaxSleep = 0;
        static uint32_t nLate = 0, nSleeps = 0, nYields = 0;
        {
            static uint32_t fpsT0 = 0, fpsN = 0;
            if ( fpsLog )
            {
                const uint32_t t = SDL_GetTicks();
                tSwap += System::TestTakeSwapTicks();
                if ( !fpsT0 )
                    fpsT0 = t;
                else if ( ++fpsN, t - fpsT0 >= 2000 )
                {
                    const double ms = 1000.0 / SDL_GetPerformanceFrequency() / fpsN;
                    printf("[FPS] %u frames in %u ms = %.1f fps (cap %u); per frame: work %.2f ms (swap %.2f), sleep asked %.2f ms, "
                           "slept %.2f ms (of it yields %.2f ms); %u sleeps, %u yields, longest sleep %.1f ms; %u late\n", fpsN, t - fpsT0,
                           fpsN * 1000.0 / (t - fpsT0), GFX::Engine.FpsMaxHz, tWork * ms, tSwap * ms, tSleepAsk * ms, tSleepGot * ms,
                           tYield * ms, nSleeps, nYields, tMaxSleep * 1000.0 / SDL_GetPerformanceFrequency(), nLate);
                    fpsT0 = t;
                    fpsN = 0;
                    tWork = tSleepAsk = tSleepGot = tSwap = tYield = tMaxSleep = 0;
                    nLate = nSleeps = nYields = 0;
                }
            }
        }
#endif

        if (GFX::Engine.FpsMaxTicks == 0)
        {
#ifndef __ANDROID__
            const uint64_t frameStart = SDL_GetPerformanceCounter();
#endif
            if ( !ProcessNextFrame() )
                break;

            if ( System::ProcessEvents() )
                break;
#ifndef __ANDROID__
            // Uncapped still means at most kMaxFps (1000): every frame must be worth at least one
            // game tick or the game clock would run fast (game_clock.h).
            const uint64_t minFrame = SDL_GetPerformanceFrequency() / GameClock::kMaxFps;
            while ( SDL_GetPerformanceCounter() - frameStart < minFrame )
                SDL_Delay(0);
#endif
        }
#ifndef __ANDROID__
        else
        {
            // Desktop frame cap on the performance counter (sub-millisecond): exactly FpsMaxHz
            // frames per second (the whole-ms FpsMaxTicks gave 166 fps for 144 Hz, 125 for 120).
            // The wait: src/frame_pacer.h (short sleeps, a learnt yield tail, sleeps stretched by the
            // system allowed for). With screen sync on the swap waits for the refresh as well.
#ifdef UA_TEST_HOOKS
            const uint64_t workStart = SDL_GetPerformanceCounter();
#endif
            if ( !ProcessNextFrame() )
                break;

            if ( System::ProcessEvents() )
                break;

            static PaceClock clock;
            static FramePacer::Pacer pacer;
            // UA_PACE_LOG=<seconds> (any build; empty or not a number = every 5 s, at least 1 s): a pacing summary line,
            // for checking the cap on a player's machine (frame-to-frame p50 / p95, time spent sleeping and yielding).
            // Unset, the wait keeps no statistics.
            static const double paceLog = PaceLogSeconds();
#ifdef UA_TEST_HOOKS
            pacer.collect = paceLog > 0 || fpsLog;
#else
            pacer.collect = paceLog > 0;
#endif
            const uint32_t hz = GFX::Engine.FpsMaxHz ? GFX::Engine.FpsMaxHz : 60;   // read every frame
            const double period = 1000.0 / hz;
#ifdef _WIN32
            pacer.sleep.gran = 1.0;   // SDL_Delay: whole milliseconds
#else
            pacer.sleep.gran = 0;     // nanosleep: any length
#endif
#ifdef UA_TEST_HOOKS
            const double sleptBefore = pacer.stats.sleepMs, yieldBefore = pacer.stats.yieldMs;
            const unsigned sleepsBefore = pacer.stats.sleeps, yieldsBefore = pacer.stats.yields, lateBefore = pacer.stats.late;
            tWork += SDL_GetPerformanceCounter() - workStart;
#endif
            pacer.Wait(clock, period);
#ifdef UA_TEST_HOOKS
            if ( fpsLog )
            {
                const double tick = SDL_GetPerformanceFrequency() / 1000.0;
                tSleepAsk += (uint64_t)(clock.asked * tick);
                tSleepGot += (uint64_t)((pacer.stats.sleepMs - sleptBefore + pacer.stats.yieldMs - yieldBefore) * tick);
                tYield += (uint64_t)((pacer.stats.yieldMs - yieldBefore) * tick);
                if ( clock.longest * tick > tMaxSleep )
                    tMaxSleep = (uint64_t)(clock.longest * tick);
                nSleeps += pacer.stats.sleeps - sleepsBefore;
                nYields += pacer.stats.yields - yieldsBefore;
                nLate += pacer.stats.late - lateBefore;
                clock.asked = clock.longest = 0;
            }
#endif
            if ( paceLog > 0 )
            {
                static double paceT0 = -1;
                const double now = pacer.stats.lastStart;
                if ( paceT0 < 0 )
                {
                    paceT0 = now;
                    pacer.stats.Reset();
                }
                else if ( now - paceT0 >= paceLog * 1000.0 )
                {
                    printf("[PACE] %s\n", pacer.Summary((int)hz, period).c_str());
                    fflush(stdout);
                    paceT0 = now;
                    pacer.stats.Reset();
                }
            }
#ifdef UA_TEST_HOOKS
            else if ( pacer.stats.frames >= 100000 )
                pacer.stats.Reset();   // the frame log only: totals kept bounded
#endif
        }
#else
        else
        {
            uint32_t curTick = SDL_GetTicks();

            if (curTick >= ticks)
            {
                if ( !ProcessNextFrame() )
                    break;

                if ( System::ProcessEvents() )
                    break;

                ticks = curTick;

                uint32_t diffTick = SDL_GetTicks() - curTick;

                if (diffTick < GFX::Engine.FpsMaxTicks)
                {
                    uint16_t delay = GFX::Engine.FpsMaxTicks - diffTick;
                    ticks += delay;
                    SDL_Delay(delay);
                }
            }
            else
                SDL_Delay(1);
        }
#endif

//        fps++;
//        if (SDL_GetTicks() > fpstick)
//        {
//            printf("fps %d\n", fps);
//            fpstick = SDL_GetTicks() + 1000;
//            fps = 0;
//        }

    }
    
    // quitting: a mission in progress keeps its perf summary for the next start; unsent events too
    StatsLevelEnd(StatsResult(TLevelInfo::STATE_ABORTED, false), true);
    if ( GfxSettings::BenchRunning() )
    {
        GfxSettings::BenchSkip();       // closed during the benchmark: left early, whatever it measured
        GfxSettings::BenchLevelEnded();
    }
    LookSwitch::Shutdown(); // a compare PNG still being written is finished before SDL goes
    ReportBox::Shutdown();  // a report still being sent is cancelled (300 ms at most)
    CoopDiag::Shutdown();   // a co-op diagnostics file being written is finished first (src/coop_diag.h)
    Teammate::Shutdown();   // a teammate helper is stopped and reaped (before SDL goes and before a restart's exec)
    GFX::Engine.PanelRelease(); // the hint panel's GL objects, while the context is still current
    UsageStats::Shutdown();

    ypaworld->DeleteNewGuiElements();
    
    sub_4113E8();
    Gui::UA::Deinit();
    
#ifdef UA_VR_ENABLED
    VR::Shutdown();
#endif
    System::Deinit();

    if ( AppRestart::Requested() )
        return AppRestart::Finish();
    printf("UA: quit complete\n");
    fflush(stdout);
    return 0;
}
