// Test builds only: the soak aid (soak_aid.h). Inert unless UA_SOAK is set; compiled out without UA_TEST_HOOKS.
#include "soak_aid.h"

#ifdef UA_TEST_HOOKS

#include <SDL2/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#if defined(__APPLE__) || defined(__linux__)
#include <dirent.h>
#endif

#include "yw.h"
#include "system/perf.h"
#if !defined(UA_GLES) && !defined(__ANDROID__)
#include "system/glapi.h"
#define SOAK_GL 1
#endif

bool yw_MenuHoldsMission(NC_STACK_ypaworld *yw);           // yw_game_ui.cpp
bool yw_DevMissionMenu(NC_STACK_ypaworld *yw, int what);   // yw_game_ui.cpp, test builds
std::string yw_DevSaveDigest(NC_STACK_ypaworld *yw);       // yw_game.cpp, test builds
std::string yw_DevMenuState(NC_STACK_ypaworld *yw);        // yw_game_ui.cpp, test builds

namespace SoakAid
{
namespace
{
int s_on = -1;
bool s_stress = false;
uint32_t s_rng = 1;
uint32_t s_seed = 1;   // every mission draws from (seed, level): one mission alone repeats its actions
const char *s_beat = nullptr;

// planted problems
int s_plantKind = 0;   // 1 crash, 2 hang
int s_plantMission = 0, s_plantSecs = 0, s_leakMB = 0;
std::vector<void *> s_leaked;

// the mission
int s_mission = 0;
bool s_active = false;
int s_level = -1;
uint32_t s_startTicks = 0;
uint32_t s_gameStart = 0;
uint32_t s_lastGt = 0;      // the mission's last game time seen (the level after it starts its own clock)
NC_STACK_ypaworld *s_yw = nullptr;
int s_frames = 0;           // mission frames (all)
int s_timed = 0;            // frames with a time (playing, not held, previous frame also timed)
uint64_t s_lastCounter = 0;
static const int kBins = 5000;   // 0.1 ms bins up to 500 ms; longer frames go into the last bin, the maximum is kept
int s_hist[kBins];
double s_maxMs = 0, s_sumMs = 0;
int s_glErrors = 0;
unsigned s_glFirst = 0;
uint32_t s_nextProgress = 0;

// stress: one action at a time
enum Act { ACT_NONE, ACT_MAP, ACT_SQUAD, ACT_MENU, ACT_LOOK, ACT_SAVELOAD };
const char *kActName[] = {"none", "map", "squad", "menu", "look", "saveload"};
Act s_act = ACT_NONE;
int s_actFrame = 0;         // mission frames since the action began
int s_actLen = 0;
uint32_t s_nextActAt = 0;   // game ms of the next action
bool s_savedOnce = false;
int s_counts[6];
// save / load round trip
int s_slPhase = 0;          // 1 save asked, 2 load asked, 3 waiting for the loaded world
int s_pendingState = -1;
std::string s_slSaved;
uint32_t s_slSavedGt = 0, s_slBeforeGt = 0;
int s_slWait = 0;
int s_slOk = 0, s_slDiff = 0, s_slFail = 0;
int s_closing = 0;          // frames since the menu was closed (0 = not closing)
int s_escTaps = 0;
int s_stillHeld = 0;
uint32_t s_gtSeen = 0;      // game time stands still: frames since it last moved
int s_gtSame = 0;

uint32_t Rand()
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}
int RandIn(int lo, int hi) { return lo + (int)(Rand() % (uint32_t)(hi - lo + 1)); }

void Init()
{
    const char *on = getenv("UA_SOAK");
    s_on = (on && on[0] && on[0] != '0') ? 1 : 0;
    if ( !s_on )
        return;
    s_beat = getenv("UA_SOAK_BEAT");
    s_stress = getenv("UA_SOAK_STRESS") && atoi(getenv("UA_SOAK_STRESS")) == 1;
    if ( const char *sd = getenv("UA_SOAK_SEED") )
        s_rng = (uint32_t)strtoul(sd, nullptr, 10) * 2654435761u + 1u;
    if ( !s_rng )
        s_rng = 1;
    s_seed = s_rng;
    if ( const char *p = getenv("UA_SOAK_PLANT") )
    {
        if ( sscanf(p, "crash@%d:%d", &s_plantMission, &s_plantSecs) == 2 )
            s_plantKind = 1;
        else if ( sscanf(p, "hang@%d:%d", &s_plantMission, &s_plantSecs) == 2 )
            s_plantKind = 2;
        else if ( sscanf(p, "leak:%d", &s_leakMB) != 1 )
            s_leakMB = 0;
        printf("soak: PLANTED PROBLEM %s (test aid)\n", p);
    }
    printf("soak: aid on (stress %d, seed %s)\n", (int)s_stress, getenv("UA_SOAK_SEED") ? getenv("UA_SOAK_SEED") : "1");
    fflush(stdout);
}

int OpenFiles()
{
#if defined(__APPLE__) || defined(__linux__)
#ifdef __APPLE__
    DIR *d = opendir("/dev/fd");
#else
    DIR *d = opendir("/proc/self/fd");
#endif
    if ( !d )
        return -1;
    int n = 0;
    while ( struct dirent *e = readdir(d) )
        if ( e->d_name[0] != '.' )
            n++;
    closedir(d);
    return n - 1;   // the directory's own handle
#else
    return -1;
#endif
}

std::string MemLine()
{
    double rss = 0, fp = 0;
    Perf::MemoryMB(&rss, &fp);
    char b[200];
    snprintf(b, sizeof(b), "rss_mb=%.0f footprint_mb=%.0f tex_orig_mb=%.1f tex_hd_mb=%.1f files=%d", rss, fp,
             Perf::TexBytes(false) / 1048576.0, Perf::TexBytes(true) / 1048576.0, OpenFiles());
    return b;
}

double Pct(double q)
{
    if ( s_timed <= 0 )
        return 0;
    const int want = (int)(q * s_timed);
    int acc = 0;
    for ( int i = 0; i < kBins; i++ )
    {
        acc += s_hist[i];
        if ( acc > want )
            return (i + 0.5) / 10.0;
    }
    return kBins / 10.0;
}

void EndMission(NC_STACK_ypaworld *yw, const char *how)
{
    if ( !s_active )
        return;
    s_active = false;
    const double gameS = (s_lastGt - s_gameStart) / 1000.0;
    printf("soak: mission %d level %d end (%s) frames=%d timed=%d game_s=%.0f real_s=%.0f mean_ms=%.2f p50_ms=%.1f "
           "p95_ms=%.1f p99_ms=%.1f max_ms=%.1f glerr=%d glfirst=0x%x acts=map:%d,squad:%d,menu:%d,look:%d,saveload:%d "
           "saveload_ok=%d saveload_diff=%d saveload_fail=%d still_held=%d %s\n",
           s_mission, s_level, how, s_frames, s_timed, gameS, (SDL_GetTicks() - s_startTicks) / 1000.0,
           s_timed ? s_sumMs / s_timed : 0.0, Pct(0.50), Pct(0.95), Pct(0.99), s_maxMs, s_glErrors, s_glFirst,
           s_counts[ACT_MAP], s_counts[ACT_SQUAD], s_counts[ACT_MENU], s_counts[ACT_LOOK], s_counts[ACT_SAVELOAD],
           s_slOk, s_slDiff, s_slFail, s_stillHeld, MemLine().c_str());
    fflush(stdout);
}

void StartMission(NC_STACK_ypaworld *yw)
{
    s_active = true;
    s_mission++;
    s_level = yw->GetLevelInfo().LevelID;
    s_rng = (s_seed ^ ((uint32_t)s_level * 40503u)) | 1u;
    s_startTicks = SDL_GetTicks();
    s_gameStart = s_lastGt = yw->_timeStamp;
    s_frames = s_timed = 0;
    s_lastCounter = 0;
    memset(s_hist, 0, sizeof(s_hist));
    s_maxMs = s_sumMs = 0;
    s_glErrors = 0;
    s_glFirst = 0;
    s_nextProgress = s_gameStart + 60000;
    s_act = ACT_NONE;
    s_nextActAt = s_gameStart + 1000u * RandIn(15, 30);
    s_savedOnce = false;
    memset(s_counts, 0, sizeof(s_counts));
    s_slPhase = 0;
    s_pendingState = -1;
    s_slOk = s_slDiff = s_slFail = 0;
    s_closing = s_escTaps = s_stillHeld = 0;
    if ( s_leakMB > 0 )
    {   // planted: memory that is never given back, touched so it is resident
        void *p = malloc((size_t)s_leakMB << 20);
        if ( p )
        {
            memset(p, 0x5a, (size_t)s_leakMB << 20);
            s_leaked.push_back(p);
        }
        printf("soak: PLANTED leak of %d MB (total %d MB)\n", s_leakMB, (int)s_leaked.size() * s_leakMB);
    }
    printf("soak: mission %d level %d start %s\n", s_mission, s_level, MemLine().c_str());
    fflush(stdout);
}

void Key(const char *name, bool down)
{
    const SDL_Scancode sc = SDL_GetScancodeFromName(name);
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    e.key.windowID = w ? SDL_GetWindowID(w) : 0;
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = sc;
    e.key.keysym.sym = SDL_GetKeyFromScancode(sc);
    SDL_PushEvent(&e);
}

void Tap(const char *name)
{
    Key(name, true);
    Key(name, false);
}

// "key=value" fields of a save digest (yw_game.cpp SaveLoadDigest)
std::vector<std::pair<std::string, std::string>> Fields(const std::string &d)
{
    std::vector<std::pair<std::string, std::string>> out;
    size_t at = 0;
    while ( at < d.size() )
    {
        size_t sp = d.find(' ', at);
        const std::string tok = d.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
        const size_t eq = tok.find('=');
        if ( eq != std::string::npos )
            out.push_back({tok.substr(0, eq), tok.substr(eq + 1)});
        if ( sp == std::string::npos )
            break;
        at = sp + 1;
    }
    return out;
}

bool Near(double a, double b) { return a == b || (a - b <= 0.001 * (a > b ? a : b) && b - a <= 0.001 * (a > b ? a : b)); }

// what a load must give back: the level, the units per owner exactly, host and unit energy within 0.1 % (the loaded
// world is first seen after one update; positions and game time are judged elsewhere or not at all)
bool SameWorld(const std::string &saved, const std::string &got)
{
    const auto a = Fields(saved), b = Fields(got);
    if ( a.size() != b.size() )
        return false;
    for ( size_t i = 0; i < a.size(); i++ )
    {
        const std::string &k = a[i].first;
        if ( k != b[i].first )
            return false;
        if ( k == "pos" || k == "dir" || k == "gt" )
            continue;
        if ( k == "level" && a[i].second != b[i].second )
            return false;
        if ( k == "host" && !Near(atof(a[i].second.c_str()), atof(b[i].second.c_str())) )
            return false;
        if ( k.size() == 2 && k[0] == 'o' )
        {
            int n1 = 0, n2 = 0;
            double e1 = 0, e2 = 0;
            sscanf(a[i].second.c_str(), "%d/%lf", &n1, &e1);
            sscanf(b[i].second.c_str(), "%d/%lf", &n2, &e2);
            if ( n1 != n2 || !Near(e1, e2) )
                return false;
        }
    }
    return true;
}

void StressFrame(NC_STACK_ypaworld *yw)
{
    TLevelInfo &li = yw->GetLevelInfo();
    if ( s_act == ACT_NONE )
    {
        if ( li.State != TLevelInfo::STATE_PLAYING || yw->_timeStamp < s_nextActAt )
            return;
        int pick = RandIn(0, 9);
        Act a = pick < 2 ? ACT_MAP : pick < 4 ? ACT_SQUAD : pick < 6 ? ACT_MENU : pick < 8 ? ACT_LOOK : ACT_SAVELOAD;
        if ( a == ACT_SAVELOAD && (s_savedOnce || yw->_timeStamp - s_gameStart < 40000) )
            a = ACT_MENU;
        s_act = a;
        s_actFrame = 0;
        s_counts[a]++;
        switch ( a )
        {
        case ACT_MAP: Tap("M"); s_actLen = RandIn(90, 400); break;
        case ACT_SQUAD: Tap("S"); s_actLen = RandIn(90, 400); break;
        case ACT_MENU: yw_DevMissionMenu(yw, 1); s_actLen = RandIn(120, 300); break;
        case ACT_LOOK: Tap("F10"); s_actLen = RandIn(300, 900); break;
        case ACT_SAVELOAD:
            s_savedOnce = true;
            s_slSaved = yw_DevSaveDigest(yw);
            s_slSavedGt = yw->_timeStamp;
            s_pendingState = TLevelInfo::STATE_SAVE;
            s_slPhase = 1;
            s_actLen = 1 << 30;
            break;
        default: break;
        }
        printf("soak: mission %d act %s at game_s=%.1f for %d frames\n", s_mission, kActName[a],
               (yw->_timeStamp - s_gameStart) / 1000.0, a == ACT_SAVELOAD ? 0 : s_actLen);
        if ( a == ACT_SAVELOAD )
            printf("soak: mission %d saved %s\n", s_mission, s_slSaved.c_str());
        fflush(stdout);
        return;
    }

    s_actFrame++;
    if ( s_act == ACT_MENU && s_actFrame == s_actLen / 2 )
        yw_DevMissionMenu(yw, 2);   // its Settings page
    if ( s_act == ACT_SAVELOAD )
    {
        if ( s_slPhase == 1 && yw->_timeStamp >= s_slSavedGt + 2000 && li.State == TLevelInfo::STATE_PLAYING )
        {
            s_slBeforeGt = yw->_timeStamp;
            s_pendingState = TLevelInfo::STATE_LOAD;
            s_slPhase = 2;
            s_slWait = 0;
        }
        else if ( s_slPhase == 2 && li.State == TLevelInfo::STATE_PLAYING )
        {
            // the loaded world: its game time is back near the save (not where the load was asked)
            s_slWait++;
            const bool back = yw->_timeStamp + 1000 < s_slBeforeGt;
            if ( back || s_slWait > 600 )
            {
                const std::string got = yw_DevSaveDigest(yw);
                // the loaded world is looked at on its first frame: one update of game time may have passed
                const bool same = SameWorld(s_slSaved, got) && yw->_timeStamp >= s_slSavedGt &&
                                  yw->_timeStamp <= s_slSavedGt + 250;
                if ( !back )
                    s_slFail++;
                else if ( same )
                    s_slOk++;
                else
                    s_slDiff++;
                printf("soak: mission %d loaded %s (%s)\n", s_mission, got.c_str(),
                       !back ? "LOAD DID NOT GO BACK TO THE SAVE" : same ? "same as saved" : "DIFFERS from saved");
                fflush(stdout);
                s_slPhase = 0;
                s_act = ACT_NONE;
                s_nextActAt = yw->_timeStamp + 1000u * RandIn(20, 45);
            }
        }
        return;
    }
    if ( s_actFrame < s_actLen )
        return;
    if ( s_act == ACT_MENU && s_closing > 0 )
    {
        // closed as a player does: Esc (on the Settings page it goes back to the main page), Esc again, and only
        // then as Continue does; a mission still held after that gets three more Esc presses, then it is logged
        s_closing++;
        if ( s_closing == 60 && yw_DevMissionMenu(yw, 3) )
            Tap("Escape");
        if ( s_closing == 100 && yw_DevMissionMenu(yw, 3) )
        {
            printf("soak: mission %d the menu stayed open after Esc twice (%s): closed as Continue does\n", s_mission,
                   yw_DevMenuState(yw).c_str());
            yw_DevMissionMenu(yw, 0);
        }
        if ( s_closing % 120 != 0 )
            return;
        if ( !yw_MenuHoldsMission(yw) )
        {
            s_act = ACT_NONE;
            s_nextActAt = yw->_timeStamp + 1000u * RandIn(20, 45);
            return;
        }
        if ( s_escTaps < 3 )
        {
            printf("soak: mission %d menu close left the mission held (%s): Esc\n", s_mission, yw_DevMenuState(yw).c_str());
            Tap("Escape");
            s_escTaps++;
        }
        else
        {
            printf("soak: mission %d STILL HELD after the close and 3 x Esc (%s)\n", s_mission, yw_DevMenuState(yw).c_str());
            s_stillHeld++;
            s_act = ACT_NONE;
            s_nextActAt = yw->_timeStamp;   // game time stands still while held: tries again at once
        }
        fflush(stdout);
        return;
    }
    switch ( s_act )
    {
    case ACT_MAP: Tap("M"); break;
    case ACT_SQUAD: Tap("S"); break;
    case ACT_MENU: Tap("Escape"); s_closing = 1; s_escTaps = 0; return;
    case ACT_LOOK: Tap("F10"); break;
    default: break;
    }
    s_act = ACT_NONE;
    s_nextActAt = yw->_timeStamp + 1000u * RandIn(20, 45);
}
}

void LoopBeat(int screenMode)
{
    if ( s_on < 0 )
        Init();
    if ( !s_on )
        return;
    if ( s_active && screenMode != 2 && s_yw )   // 2 = a mission on screen (main.cpp GAME_SCREEN_MODE_GAME)
        EndMission(s_yw, "back to the title");
    if ( !s_beat )
        return;
    static uint32_t last = 0;
    static uint64_t frames = 0;
    frames++;
    const uint32_t now = SDL_GetTicks();
    if ( last && now - last < 1000 )
        return;
    last = now;
    if ( FILE *f = fopen(s_beat, "w") )
    {
        fprintf(f, "%u %llu %d %d\n", now, (unsigned long long)frames, screenMode, s_mission);
        fclose(f);
    }
}

void GameplayFrame(NC_STACK_ypaworld *yw)
{
    if ( s_on < 0 )
        Init();
    if ( !s_on )
        return;
    s_yw = yw;
    TLevelInfo &li = yw->GetLevelInfo();
    const int st = li.State;
    if ( s_active && (li.LevelID != s_level || st == TLevelInfo::STATE_COMPLETED || st == TLevelInfo::STATE_ABORTED ||
                      st == TLevelInfo::STATE_RESTART) )
        EndMission(yw, li.LevelID != s_level ? "next level" : st == TLevelInfo::STATE_COMPLETED ? "completed"
                                                             : st == TLevelInfo::STATE_RESTART ? "restart" : "aborted");
    if ( !s_active )
    {
        if ( st != TLevelInfo::STATE_PLAYING )
            return;
        StartMission(yw);
    }
    s_frames++;
    if ( st == TLevelInfo::STATE_PLAYING )
        s_lastGt = yw->_timeStamp;

    // frame time of mission frames that play (not held by the menu, not the frame after a hold or a load)
    const uint64_t c = SDL_GetPerformanceCounter();
    const bool timed = st == TLevelInfo::STATE_PLAYING && !yw_MenuHoldsMission(yw) && s_slPhase < 2;
    if ( timed && s_lastCounter )
    {
        const double ms = (c - s_lastCounter) * 1000.0 / (double)SDL_GetPerformanceFrequency();
        int bin = (int)(ms * 10.0);
        if ( bin >= kBins )
            bin = kBins - 1;
        if ( bin < 0 )
            bin = 0;
        s_hist[bin]++;
        s_timed++;
        s_sumMs += ms;
        if ( ms > s_maxMs )
            s_maxMs = ms;
    }
    s_lastCounter = timed ? c : 0;

#ifdef SOAK_GL
    for ( int i = 0; i < 8; i++ )
    {
        const GLenum e = glGetError();
        if ( e == GL_NO_ERROR )
            break;
        if ( !s_glErrors )
        {
            s_glFirst = e;
            printf("soak: mission %d GL error 0x%x at game_s=%.1f\n", s_mission, (unsigned)e,
                   (yw->_timeStamp - s_gameStart) / 1000.0);
        }
        s_glErrors++;
    }
#endif

    // game time that stands still while frames go on: say in what state, once per 600 frames
    if ( yw->_timeStamp == s_gtSeen )
    {
        ++s_gtSame;
        if ( s_gtSame == 600 || s_gtSame == 6000 || s_gtSame % 36000 == 0 )
        {
            printf("soak: mission %d game time stands still for %d frames at game_s=%.1f (level state %d, %s, act %s, "
                   "act frame %d of %d)\n", s_mission, s_gtSame, (yw->_timeStamp - s_gameStart) / 1000.0, st,
                   yw_DevMenuState(yw).c_str(), kActName[s_act], s_actFrame, s_actLen);
            fflush(stdout);
        }
    }
    else
    {
        s_gtSeen = yw->_timeStamp;
        s_gtSame = 0;
    }

    if ( yw->_timeStamp >= s_nextProgress )
    {
        s_nextProgress = yw->_timeStamp + 60000;
        printf("soak: mission %d level %d progress game_s=%.0f frames=%d %s\n", s_mission, s_level,
               (yw->_timeStamp - s_gameStart) / 1000.0, s_frames, MemLine().c_str());
        fflush(stdout);
    }

    if ( s_plantKind && s_mission == s_plantMission && yw->_timeStamp - s_gameStart >= (uint32_t)s_plantSecs * 1000u )
    {
        printf("soak: PLANTED %s now (mission %d, game_s=%.1f)\n", s_plantKind == 1 ? "crash" : "hang", s_mission,
               (yw->_timeStamp - s_gameStart) / 1000.0);
        fflush(stdout);
        if ( s_plantKind == 1 )
        {
            volatile int *p = nullptr;
            *p = 1;
        }
        for ( ;; )
            SDL_Delay(1000);
    }

    if ( s_stress )
        StressFrame(yw);
}

void AfterProcess(NC_STACK_ypaworld *yw)
{
    if ( s_on <= 0 || s_pendingState < 0 )
        return;
    if ( yw->GetLevelInfo().State == TLevelInfo::STATE_PLAYING )
    {
        yw->GetLevelInfo().State = s_pendingState;
        s_pendingState = -1;
    }
}
}

#else

namespace SoakAid
{
void LoopBeat(int) {}
void GameplayFrame(NC_STACK_ypaworld *) {}
void AfterProcess(NC_STACK_ypaworld *) {}
}

#endif
