// Reforge graphics settings: presets, per-feature levels, saved file, first-launch
// benchmark. See gfxsettings.h for the contract.

#include "gfxsettings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <algorithm>
#include <map>
#include <vector>

#include "gfx_look.h"
#include "save_safety.h"
#include "render_scale.h"

#include <stdarg.h>

#ifndef GFX_SETTINGS_TEST
#include <SDL2/SDL.h>

#include "includes.h"
#include "system/gfx_glow.h"
#include "yw.h"
#include "system/gfx.h"
#else
// Unit tests (tests/gfx_look_test.cpp): the settings logic without the engine.
#include <strings.h>
static uint32_t SDL_GetTicks() { return 0; }
namespace Common { struct Point { int x = 1920, y = 1080; }; }
namespace System { inline Common::Point GetResolution() { return Common::Point(); } }
namespace GFX
{
struct TestEngine
{
    void SetFadeRound(bool) {}
    void SetRenderV2(bool) {}
    void SetGround(bool) {}
    void ShadowsApply() {}
};
static TestEngine Engine;
namespace GlowPass { inline void OnLevelLoad() {} }
}
#endif

namespace GfxSettings
{
namespace
{

enum Src { SRC_GFXENV, SRC_LEGACY, SRC_OVERRIDE, SRC_PRESET, SRC_DFLT };

struct Feature
{
    const char *name;
    const char *label;
    // Original, Low, Medium, High, Ultra, VR standalone
    int lv[PRESET_COUNT];
    const char *lvNames[5];  // 4 levels (0..3); DRAWDIST and RSCALE have a fifth (see MaxLevel)
    bool setReload;          // models/textures depend on it: reload the set on change
};

// The preset table. Built features: HDMODELS, V2, FX, BUILDINGS (hd lego dir),
// DRAWDIST. The rest are placeholders for features in progress; their levels are
// read through gfxLevel() from day one, so a feature only fills in the meaning.
// Original must stay all-zero (= the classic game, byte-identical frame).
// High with every newer row (SKY, ATMOS, SHADOWS, GLOW, MARKS, TRAILS, UI 2, BUILDINGS 3 far LOD) at its
// old value must stay = the published New Look.
const Feature kFeatures[] = {
    //  name        menu label            Orig Low Med High Ultra VR VRCLASSIC
    // (2026-10-18): VR = the VR app (Quest 3; first values, measured on the headset -
    // has the fps table and why each row is where it is). VRCLASSIC = the original VR look's
    // look on the same data (HD units, V2, the 3x HUD pack; no New Look feature): the app's LOOK: ORIGINAL.
    // Quest 3 bench 10-18 (each feature alone over VRCLASSIC, level 1 tank / level 41 war table, eye GPU L+R ms): FX, BUILDINGS,
    // MARKS, TRAILS, ATMOS 2, SKY 3 within +-0.3; SHADOWS 1 +0.6 (frame +0.8); FLOOR +2.3 / +7.2 (level 41 table 48 fps)
    // -> FLOOR 0. DRAWDIST 2 (13 sectors) pays for shadows + skies in the vehicle (fewer draws). GLOW is held
    // at 0 and ATMOS at <= 2 in a headset session whatever the column says (SetStereo: not per-eye passes).
    // Preset levels: SHADOWS, GLOW, TRAILS (Low =
    // flashes+tracers, Med + short smoke, High/Ultra full), MARKS (tracks = level 3 only = High+, 6 min),
    // UI (Med/High 2, Ultra 3 = 4x), SKY (+ own Original/New toggle), ATMOS. VR: every
    // newer row 0 except ATMOS 1 (sun/grade/haze only, no night windows, no weather); the Quest line is a
    // separate engine, nothing measured there yet.
    // SHADOWS, GLOW and SKY
    // rows = the levels proposed with each feature.
    // UI: the 3x HUD/menu pack draws the 2D layer in software at
    // 9x the pixels and uploads 11 MB every frame (+1.4-2 ms per frame at any resolution; Apple M-series, L7575 4K Low
    // +38 % with it, +7 % without) -> off in Low/Medium/VR until a dirty-rect upload lands.
    {"HDMODELS",  "REMASTERED UNITS",  {0, 1, 2, 3, 3, 3, 3}, {"OFF", "ON", "ON", "ON"}, true},
    {"V2",        "MODERN LIGHTING",   {0, 1, 2, 2, 3, 2, 2}, {"OFF", "BASIC", "FULL", "FULL"}, true},
    {"FX",        "NEW EFFECTS",       {0, 1, 2, 3, 3, 3, 0}, {"OFF", "LOW", "MEDIUM", "HIGH"}, true},
    {"BUILDINGS", "NEW BUILDINGS",     {0, 1, 2, 3, 3, 2, 0}, {"OFF", "LOW", "MEDIUM", "HIGH"}, true},
    {"HDTEX",     "SHARP TEXTURES",    {0, 1, 1, 1, 1, 1, 1}, {"OFF", "ON", "ON", "ON"}, true},
    {"FLOOR",     "GROUND DETAIL",     {0, 0, 0, 3, 3, 0, 0}, {"OFF", "ON", "ON", "ON"}, false},
    // DRAWDIST 4 = MAX (33 sectors, the engine's cap): Ultra only (owner decision 0.8.6); FAR stays 25.
    {"DRAWDIST",  "DRAW DISTANCE",     {0, 2, 2, 0, 4, 2, 0}, {"GAME", "SHORT", "MEDIUM", "FAR", "MAX"}, false},
    {"SKY",       "NEW SKY",           {0, 1, 2, 3, 3, 3, 0}, {"OFF", "LOW", "MEDIUM", "HIGH"}, false},
    {"ATMOS",     "ATMOSPHERE",        {0, 1, 2, 3, 3, 2, 0}, {"OFF", "LOW", "MEDIUM", "HIGH"}, false},
    {"SHADOWS",   "SHADOWS",           {0, 0, 1, 2, 3, 1, 0}, {"OFF", "LOW", "MEDIUM", "HIGH"}, false},
    {"GLOW",      "GLOW",              {0, 0, 1, 2, 3, 0, 0}, {"OFF", "LOW", "MEDIUM", "HIGH"}, false},
    {"MARKS",     "BATTLE MARKS",      {0, 1, 2, 3, 3, 3, 0}, {"OFF", "LOW", "MEDIUM", "HIGH"}, false},
    {"TRAILS",    "TRAILS",            {0, 1, 2, 3, 3, 3, 0}, {"OFF", "LOW", "MEDIUM", "HIGH"}, false},
    // UI + UISTYLE are read once per run (the UI scale must never change mid-run): the menu label says so.
    {"UI",        "SHARP (RESTART)",  {0, 0, 2, 2, 3, 1, 1}, {"OFF", "ICONS", "FULL", "4K"}, false},
    // UI graphics: menu look. Modern on
    // High/Ultra, classic elsewhere. Needs UI >= 2 (High 2, Ultra 3).
    {"UISTYLE",   "STYLE (RESTART)",      {0, 0, 0, 1, 1, 0, 0}, {"CLASSIC", "MODERN", "MODERN", "MODERN"}, false},
    // SKY3D: Blender 3D cloud towers baked into the dramatic skies' panoramas (same texture size/format as NEW,
    // measured cost = noise); High/Ultra on, VR off (Quest unmeasured). Only read when SKY > 0.
    // Appended last so every older row keeps its index (menu click scripts, saved files are by name anyway).
    {"SKY3D",     "3D CLOUDS",         {0, 0, 0, 1, 1, 0, 0}, {"OFF", "ON", "ON", "ON"}, false},
    // RSCALE: render scale (src/render_scale.h): the world drawn at 100 / 85 / 75 / 67 / 50 % of the frame and
    // scaled up, the interface at full size. 0 (100 %, the original path) in every column. The player's own
    // level is a device choice: it survives LOOK / QUALITY changes and look-switch peeks. Desktop flat only.
    {"RSCALE",    "RENDER SCALE",      {0, 0, 0, 0, 0, 0, 0}, {"100", "85", "75", "67", "50"}, false},
};
const int kNumFeatures = sizeof(kFeatures) / sizeof(kFeatures[0]);

// DRAWDIST level -> sectors per side (0 = the game's own gfx.view_sectors, 17 by default).
const int kDrawSectors[5] = {0, 9, 13, 25, 33};

const char *kPresetNames[PRESET_COUNT] = {"ORIGINAL", "LOW", "MEDIUM", "HIGH", "ULTRA", "VR", "VR CLASSIC"};
const char *kPresetKeys[PRESET_COUNT] = {"original", "low", "medium", "high", "ultra", "vr", "vrclassic"};

// New Look calibration (releases/newlook/env.sh, batch-1 approved look).
const char *kNlSun = "-0.551,-0.695,-0.462,0.70,0.20";
const char *kNlExposure = "0.85";
const char *kNlFarSpec = "1,1.9";
const char *kNlFarEdge = "0.7,0.75,0.35";

bool gInited = false;
int gApplied = PRESET_NONE;              // preset at the last OnLevelLoad
bool gStereo = false;                    // a VR headset session is active (SetStereo)
int gPreset = PRESET_NONE;
int gPeek = PRESET_NONE;                 // look switch (SetLookPeek): runtime only, never saved
bool gEnvPreset = false;                 // UA_GFX_PRESET: saved overrides ignored
int gOverride[sizeof(kFeatures) / sizeof(kFeatures[0])];
int gSkies = -1;                         // SKIES_FOLLOW / ORIGINAL / NEW (own choice, survives presets)
int gViewShape = VIEWSHAPE_ROUND;        // own choice, the same in every preset (gfxsettings.h)
int gDrawOwn = -1;                       // own Draw distance level picked in 0.8.6+ ("drawdist_own"), -1 = none
// LOOK + QUALITY (gfx_look.h): in look mode gPreset = PresetFor(EffectiveLook(), gQuality) at all times
bool gLookMode = false;
int gLook = GfxLook::LOOK_UNSET;
int gQuality = GfxLook::QUALITY_UNSET;
bool gChoicePending = false;             // a new player: the first-start LOOK choice is still to be shown
bool gNewPlayerStart = false;  // UA_FIRST_SETUP=1 and the look choice is pending: a new player (no saved graphics settings)
bool gUnsaved = false;                   // the last save failed: what is in force is not on disk (no restart then)
int gVideos = -1;                        // VIDEOS_LOOK / VIDEOS_1998 / VIDEOS_HD (own choice, "videos =")
const int kSkiesNewMin = 2;              // "new skies" under a preset whose SKY level is 0 (Original)
const char *SkiesKey(int s) { return s == SKIES_ORIGINAL ? "original" : (s == SKIES_NEW3D ? "new3d" : "new"); }
uint32_t gGen = 1;
uint32_t gSetSig = 0xFFFFFFFF;
std::string gFile;
std::string gBenchLine;                  // "bench = ..." kept across saves

// Bench state
int gBenchLevel = 0;
int gBenchState = 0;                     // 0 none, 1 armed, 2 running, 3 done
std::vector<float> gBenchMs;
uint32_t gBenchT0 = 0;
int gBenchFrames = 0;
int gBenchTry = 0;                       // this run's attempt number (marker file)
bool gBenchLaunched = false;             // BenchTake started the level
bool gBenchSkipped = false;              // the player skipped it (Esc): nothing is saved, whatever was measured

// Benchmark marker, next to gfx.txt (SAVE/gfx.bench): "pending <n>" while attempt n runs, "aborted <n>" when
// the player left it before it measured enough, "skipped" after a run that never finished (crash / hang).
// A pending marker at startup = the last attempt died: no more benchmarks, a safe preset instead. Removed
// when a preset is saved (by the benchmark or Options > Graphics).
std::string MarkerPath()
{
    std::string m = gFile;
    size_t dot = m.rfind('.'), slash = m.find_last_of("/\\");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        m.erase(dot);
    return m + ".bench";
}

bool ReadMarker(std::string *state, int *n)
{
    FILE *fp = fopen(MarkerPath().c_str(), "r");
    if (!fp)
        return false;
    char st[32] = "";
    int k = 0;
    int got = fscanf(fp, "%31s %d", st, &k);
    fclose(fp);
    *state = got >= 1 ? st : "pending"; // unreadable = treat as a run that died
    *n = got >= 2 ? k : 1;
    return true;
}

void WriteMarker(const char *state, int n)
{
    FILE *fp = fopen(MarkerPath().c_str(), "w");
    if (!fp)
        return;
    if (n > 0)
        fprintf(fp, "%s %d\n", state, n);
    else
        fprintf(fp, "%s\n", state);
    fclose(fp);
}

const char *Env(const char *k)
{
    const char *v = getenv(k);
    return (v && v[0]) ? v : NULL;
}

bool IsDir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

int Clamp3(int v)
{
    return v < 0 ? 0 : (v > 3 ? 3 : v);
}

// Highest level of a feature: 3, DRAWDIST 4 (MAX), RSCALE 4 (50 %).
int MaxLevelByName(const char *n)
{
    return (n && (!strcmp(n, "DRAWDIST") || !strcmp(n, "RSCALE"))) ? 4 : 3;
}

// rows whose player level is a device choice, kept through LOOK / QUALITY changes and look-switch peeks
bool OwnRow(const char *n)
{
    return n && !strcmp(n, "RSCALE");
}

// Builds without the render scale (Android, GLES, VR builds, also a VR build played flat; src/render_scale.h): the row is
// inert end to end. It resolves to 0 whatever the file or env say, the menu never sees a level (nothing is "custom",
// Reset and OK leave it alone), and a desktop gfx.txt's "RSCALE = n" is kept and written back unchanged.
bool InertRow(const char *n)
{
#if UA_RSCALE_ROW
    (void)n;
    return false;
#else
    return n && !strcmp(n, "RSCALE");
#endif
}

int ClampLevel(const char *n, int v)
{
    const int m = MaxLevelByName(n);
    return v < 0 ? 0 : (v > m ? m : v);
}

int ParsePreset(const char *v)
{
    if (!v)
        return PRESET_NONE;
    for (int p = 0; p < PRESET_COUNT; ++p)
        if (!strcasecmp(v, kPresetKeys[p]))
            return p;
    if (v[0] >= '0' && v[0] < '0' + PRESET_COUNT && !v[1])
        return v[0] - '0';
    return PRESET_NONE;
}

std::string Trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string FilePath()
{
    if (const char *f = Env("UA_GFX_FILE"))
        return f;
    // The game's save folder (prefix "save:" -> "Save", case-insensitive on
    // the shipped data); the settings are per device, not per profile.
    const char *dirs[] = {"SAVE", "Save", "save"};
    for (const char *d : dirs)
        if (IsDir(d))
            return std::string(d) + "/gfx.txt";
    return "gfx.txt";
}

// Legacy env switches (env.sh keeps working). Returns -1 when not set.
int LegacyLevel(int f)
{
    const char *n = kFeatures[f].name;
    if (!strcmp(n, "V2"))
    {
        const char *v = Env("UA_RENDER_V2");
        if (!v)
            return -1;
        if (!strcmp(v, "0"))
            return 0;
        const char *fv = Env("UA_R2_FARV2");
        return (fv && fv[0] == '0') ? 1 : 2;
    }
    if (!strcmp(n, "HDMODELS") || !strcmp(n, "BUILDINGS"))
    {
        const char *d = Env("UA_HDMODELS_DIR");
        return (d && !IsDir(d)) ? 0 : -1;
    }
    if (!strcmp(n, "FX"))
    {
        const char *v = Env("UA_FX");
        return v ? Clamp3(atoi(v)) : -1;
    }
    if (!strcmp(n, "FLOOR"))
    {
        const char *v = Env("UA_R2_GROUND");
        return v ? Clamp3(atoi(v)) : -1;
    }
    if (!strcmp(n, "DRAWDIST"))
    {
        const char *v = Env("UA_VIEW_SECTORS");
        if (!v)
            return -1;
        int s = atoi(v);
        if (s <= 0)
            return -1;
        return s <= 9 ? 1 : (s <= 13 ? 2 : (s >= 33 ? 4 : (s >= 25 ? 3 : 0)));
    }
    return -1;
}

int GfxEnvLevel(const char *name)
{
    std::string k = std::string("UA_GFX_") + name;
    const char *v = Env(k.c_str());
    return v ? ClampLevel(name, atoi(v)) : -1;
}

int ResolveRaw(const char *name, int f, int dflt, Src *src);
bool PackPresentImpl();

int PresetFromLook()
{
    return GfxLook::PresetFor(EffectiveLook(), gQuality);
}

// per-eye caps in a headset session (see gfxsettings.h SetStereo).
int StereoCap(const char *name)
{
    if (!gStereo)
        return MaxLevelByName(name);
    if (!strcmp(name, "GLOW"))
        return 0;
    if (!strcmp(name, "ATMOS"))
        return 2;
    if (!strcmp(name, "RSCALE"))
        return 0;   // the VR runtime owns the eye targets' sizes
    return std::min(3, MaxLevelByName(name));
}

int Resolve(const char *name, int f, int dflt, Src *src)
{
    if (InertRow(name))
    {
        *src = SRC_DFLT;
        return 0;
    }
    return std::min(ResolveRaw(name, f, dflt, src), StereoCap(name));
}

int ResolveRaw(const char *name, int f, int dflt, Src *src)
{
    int v = GfxEnvLevel(name);
    if (v >= 0)
    {
        *src = SRC_GFXENV;
        return v;
    }
    if (f >= 0)
    {
        v = LegacyLevel(f);
        if (v >= 0)
        {
            *src = SRC_LEGACY;
            return v;
        }
        // a device choice (render scale): the player's level in every look, also while peeking
        if (OwnRow(kFeatures[f].name) && gPreset != PRESET_NONE && !gEnvPreset && gOverride[f] >= 0)
        {
            *src = SRC_OVERRIDE;
            return gOverride[f];
        }
        // look switch: the whole peeked preset (UI / UISTYLE are read once per run: never peeked)
        if (gPeek != PRESET_NONE && strcmp(kFeatures[f].name, "UI") && strcmp(kFeatures[f].name, "UISTYLE"))
        {
            *src = SRC_PRESET;
            if (gLookMode) // the peek shows the look as KEEP THIS LOOK would give it (e.g. the 3D cloud sky)
                return RowLevel(gPeek, gPeek == PRESET_ORIGINAL ? GfxLook::LOOK_1998 : GfxLook::LOOK_REFORGED, f);
            return kFeatures[f].lv[gPeek];
        }
        if (gPreset != PRESET_NONE)
        {
            if (!strcmp(kFeatures[f].name, "SKY") && !gEnvPreset && gSkies != SKIES_FOLLOW)
            {
                *src = SRC_OVERRIDE;
                return SkiesFor(gPreset, gOverride[f], gSkies);
            }
            if (!strcmp(kFeatures[f].name, "SKY3D") && !gEnvPreset && gSkies != SKIES_FOLLOW)
            {
                *src = SRC_OVERRIDE;
                return Sky3dFor(gPreset, gOverride[f], gSkies, gLookMode ? EffectiveLook() : GfxLook::LOOK_UNSET);
            }
            if (!gEnvPreset && gOverride[f] >= 0)
            {
                *src = SRC_OVERRIDE;
                return gOverride[f];
            }
            // look mode: the art rows follow the LOOK (interface pack + style, the 3D cloud sky); the quality only
            // the cost (RowLevel; gfx_look.h)
            *src = SRC_PRESET;
            return gLookMode ? RowLevel(gPreset, EffectiveLook(), f) : kFeatures[f].lv[gPreset];
        }
    }
    *src = SRC_DFLT;
    return Clamp3(dflt);
}

std::string SidePath();

bool Load()
{
    FILE *fp = fopen(gFile.c_str(), "r");
    if (!fp)
        return false;
    char line[512];
    int preset = PRESET_NONE;
    bool hadDrawOwn = false, hadViewShape = false;
    GfxLook::FileState fs;
    while (fgets(line, sizeof(line), fp))
    {
        std::string s = line;
        size_t c = s.find(';');
        if (c != std::string::npos)
            s = s.substr(0, c);
        size_t eq = s.find('=');
        if (eq == std::string::npos)
            continue;
        std::string k = Trim(s.substr(0, eq)), v = Trim(s.substr(eq + 1));
        if (k == "preset")
            preset = ParsePreset(v.c_str());
        else if (k == "look")
        {
            fs.lookLine = true;
            fs.look = GfxLook::ParseLook(v, &fs.lookAsk);
            if (fs.look == GfxLook::LOOK_UNSET && !fs.lookAsk)
                fs.lookLine = false;    // junk: as if the line were not there
        }
        else if (k == "quality")
            fs.quality = GfxLook::ParseQuality(v);
        else if (k == "videos")
            gVideos = v == "1998" ? VIDEOS_1998 : (v == "hd" ? VIDEOS_HD : VIDEOS_LOOK);
        else if (k == "bench")
            gBenchLine = v;
        else if (k == "drawdist_own" && (hadDrawOwn = true))
            gDrawOwn = v.empty() ? -1 : ClampLevel("DRAWDIST", atoi(v.c_str()));
        else if (k == "viewshape" && (hadViewShape = true))
            gViewShape = v == "wide" ? VIEWSHAPE_WIDE : VIEWSHAPE_ROUND;
        else if (k == "skies")
            gSkies = v == "original" ? SKIES_ORIGINAL
                   : (v == "new" ? SKIES_NEW : (v == "new3d" ? SKIES_NEW3D : SKIES_FOLLOW));
        else
        {
            int f = FeatureIndex(k.c_str());
            if (f >= 0 && !v.empty() && v != "preset")
                gOverride[f] = ClampLevel(kFeatures[f].name, atoi(v.c_str()));
        }
    }
    fclose(fp);
    fs.preset = preset;
    fs.bench = gBenchLine;
    // the 0.8.6-only choices kept beside gfx.txt (an older version may have rewritten gfx.txt without them)
    GfxLook::SideState side;
    if (FILE *sf = fopen(SidePath().c_str(), "r"))
    {
        std::string text;
        char b[512];
        while (fgets(b, sizeof(b), sf))
            text += b;
        fclose(sf);
        side = GfxLook::ParseSide(text);
    }
    GfxLook::Settings st = GfxLook::Reconcile(fs, side);
    if (!fs.lookLine && side.present)
    {
        gVideos = side.videos == 1 ? VIDEOS_HD : (side.videos == 0 ? VIDEOS_1998 : VIDEOS_LOOK);
        // dropped by the older writer: the view shape always comes back (an own choice in every preset); the own draw
        // distance only while that version left the preset as it was (a new preset there resets it, as here)
        if (!hadViewShape && side.viewshape >= 0)
            gViewShape = side.viewshape == 1 ? VIEWSHAPE_WIDE : VIEWSHAPE_ROUND;
        if (!hadDrawOwn && side.drawOwn >= -1 && fs.preset == side.preset)
            gDrawOwn = side.drawOwn;
        printf("gfx: %s was rewritten by an older version: look choices from %s (%s)\n", gFile.c_str(), SidePath().c_str(),
               fs.preset == side.preset ? "unchanged there" : "its preset changed: that wins");
    }
#ifdef __ANDROID__
    st = GfxLook::Settings();       // the Quest app keeps its preset rules (its own LOOK row)
    st.preset = preset;
#endif
    if (st.lookMode)
    {
        gLookMode = true;
        gLook = st.look;
        gQuality = st.quality;
        gChoicePending = st.choicePending;
        gPreset = PresetFromLook();
        if (!fs.lookLine)
            printf("gfx: %s migrated: preset %s -> look %s, quality %s\n", gFile.c_str(), kPresetKeys[preset],
                   GfxLook::LookKey(gLook), gQuality == GfxLook::QUALITY_UNSET ? "auto" : GfxLook::QualityKey(gQuality));
        return true;
    }
    if (preset == PRESET_NONE)
        return false;
    gPreset = preset;
    return true;
}

bool Automated()
{
    // Harnesses never get a benchmark (or a fresh SAVE/gfx.txt) behind their back.
    // (the menu / screenshot dev aids and the desktop VR session count too: no first-start question there)
    const char *keys[] = {"UA_AUTOSTART_LEVEL", "UA_VIEWER", "UA_WINDOW_HIDDEN", "UA_FX_STAGE",
                          "UA_PERF_CAMPATH", "UA_SHOT_EVERY", "UA_MP_HOST", "UA_MP_JOIN", "UA_FIXED_PERIOD",
                          "UA_SHOW_OPTIONS", "UA_SHOW_INPUT", "UA_SHOW_BRIEFING", "UA_SHOW_CINEMA", "UA_CLICK_AT",
                          "UA_LOOK_AT", "UA_PAD_SCRIPT", "UA_VR", "UA_GAME_INPUT"};
    for (const char *k : keys)
        if (Env(k))
            return true;
    return false;
}

// Someone played here before (an earlier version, or the 1998 game in this folder): a benchmark marker, or saved
// games (.fin / .sgm / .rst) in a profile folder of SAVE. Such a player without gfx.txt is not a new player: no
// first-start question; the look they had (REFORGED: 0.8.5 started every pack install at High).
bool HasSaveExt(const char *n)
{
    const size_t l = strlen(n);
    if (l < 4 || n[l - 4] != '.')
        return false;
    const char *e = n + l - 3;
    return !strcasecmp(e, "fin") || !strcasecmp(e, "sgm") || !strcasecmp(e, "rst");
}

bool EarlierPlayer(std::string *why)
{
    struct stat st;
    if (stat(MarkerPath().c_str(), &st) == 0)
    {
        *why = "a benchmark marker";
        return true;
    }
    const char *dirs[] = {"SAVE", "Save", "save"};
    for (const char *d : dirs)
    {
        DIR *top = opendir(d);
        if (!top)
            continue;
        bool found = false;
        while (struct dirent *e = readdir(top))
        {
            if (e->d_name[0] == '.')
                continue;
            const std::string sub = std::string(d) + "/" + e->d_name;
            DIR *p = opendir(sub.c_str());
            if (!p)
                continue;
            while (struct dirent *f = readdir(p))
                if (HasSaveExt(f->d_name))
                {
                    *why = "saved games in " + sub;
                    found = true;
                    break;
                }
            closedir(p);
            if (found)
                break;
        }
        closedir(top);
        if (found)
            return true;
    }
    return false;
}

// The Reforge pack's models are there (the launchers set UA_HDMODELS_DIR only when the pack is installed).
bool PackPresentImpl()
{
    const char *d = Env("UA_HDMODELS_DIR");
    return d ? IsDir(d) : IsDir("hd-models");
}

} // namespace

namespace
{
// First-launch benchmark: armed at the default column, unless an earlier attempt died (crash fallback:
// Medium) or was left early twice. Returns whether it is armed.
void ArmBench()
{
    gBenchLevel = Env("UA_GFX_BENCH_LEVEL") ? atoi(Env("UA_GFX_BENCH_LEVEL")) : 75;
    gBenchState = gBenchLevel > 0 ? 1 : 0;
    if (gBenchState != 1)
        return;
    std::string st;
    int n = 0;
    if (ReadMarker(&st, &n))
    {
        if (st == "pending" || st == "skipped")
        {
            // The last benchmark never finished (crash, hang or killed): never again; a safe quality
            // until the player picks one in Options > Graphics (look mode: QUALITY MEDIUM, the look stays).
            gBenchState = 0;
            if (gLookMode)
            {
                gQuality = PRESET_MEDIUM;
                gPreset = PresetFromLook();
            }
            else
                gPreset = PRESET_MEDIUM;
            if (st == "pending")
                WriteMarker("skipped", 0);
            printf("gfx: benchmark skipped, the last one did not finish (%s); using medium\n",
                   MarkerPath().c_str());
        }
        else if (st == "aborted" && n >= 2)
        {
            // Left early twice: stop asking, keep the default.
            gBenchState = 0;
            printf("gfx: benchmark skipped, left early %d times; keeping %s\n", n,
                   kPresetKeys[gPreset == PRESET_NONE ? PRESET_HIGH : gPreset]);
        }
        else
            gBenchTry = n + 1;
    }
    else
        gBenchTry = 1;
    // the "pending" marker is written when the level really starts (BenchTake): a start that ends before (the
    // look choice still open, the app closed) is not a benchmark that died
}
} // namespace

void Init()
{
    if (gInited)
        return;
    gInited = true;
    for (int f = 0; f < kNumFeatures; ++f)
        gOverride[f] = -1;
    gFile = FilePath();

    int envP = ParsePreset(Env("UA_GFX_PRESET"));
    bool askEnvLook = false;
    const int envLook = Env("UA_GFX_LOOK") ? GfxLook::ParseLook(Env("UA_GFX_LOOK"), &askEnvLook) : GfxLook::LOOK_UNSET;
    bool loaded = Load();
    const char *b = Env("UA_GFX_BENCH");
    if (envP != PRESET_NONE)
    {
        // UA_GFX_PRESET (tests, CI): exactly the preset rules of every earlier version (the interface rows
        // from the preset table, saved overrides ignored)
        gPreset = envP;
        gEnvPreset = true;
        gLookMode = false;
        gChoicePending = false;
    }
    else if (envLook != GfxLook::LOOK_UNSET)
    {
        // UA_GFX_LOOK (tests): the look rules with saved overrides ignored, no benchmark, no choice screen
        gLookMode = true;
        gLook = envLook;
        gQuality = Env("UA_GFX_QUALITY") ? GfxLook::ParseQuality(Env("UA_GFX_QUALITY")) : GfxLook::QUALITY_UNSET;
        gPreset = PresetFromLook();
        gEnvPreset = true;
        gChoicePending = false;
    }
    else if (!loaded)
    {
        const char *dflt = Env("UA_GFX_DEFAULT");
        gPreset = ParsePreset(dflt);
        for (int f = 0; f < kNumFeatures; ++f)
            gOverride[f] = -1;
#if !defined(__ANDROID__)
        // Desktop: the Mac and Windows launchers set no UA_GFX_DEFAULT, so a first launch never measured and ran
        // at the engine's built-in levels. With the Reforge pack (nothing to choose without it) and no saved
        // file: a new player. The LOOK is theirs to choose (first-start choice screen, REFORGED until then),
        // the QUALITY is measured (benchmark at High). Harness runs keep the old behaviour unless
        // UA_GFX_BENCH=1; UA_GFX_BENCH=0 turns it off. The Quest app sets its own default and no bench.
        if (!dflt && PackPresentImpl() && (b ? b[0] != '0' : !Automated()))
        {
            gLookMode = true;
            gQuality = GfxLook::QUALITY_UNSET;
            // UA_FIRST_SETUP=1: the launcher started the game straight after its first setup (this run only): a new
            // player, who chooses the look, even when saved games came along from an old game folder. Without it:
            // a benchmark marker or saved games = an earlier player (what they had, Reforged, no question).
            std::string why;
            const char *fs1 = Env("UA_FIRST_SETUP");
            const bool firstSetup = fs1 && fs1[0] == '1';
            if (firstSetup)
                printf("gfx: first start after the setup: the look choice comes first\n");
            if (!firstSetup && EarlierPlayer(&why))
            {
                // an earlier player without gfx.txt (e.g. after a benchmark crash in 0.8.5): what they had, no question
                gLook = GfxLook::LOOK_REFORGED;
                gChoicePending = false;
                printf("gfx: no %s but an earlier player here (%s): look reforged, no first-start question\n", gFile.c_str(), why.c_str());
            }
            else
            {
                gLook = GfxLook::LOOK_UNSET;
                gChoicePending = true;
                gNewPlayerStart = firstSetup; // the start the first-start look choice is for (NewPlayerStart)
            }
            gPreset = PresetFromLook();
        }
#endif
        // First launch (no saved file) with a default preset: measure and suggest.
        bool want = gPreset != PRESET_NONE && !Automated();
        if (b)
            want = b[0] != '0';
        if (want)
            ArmBench();
    }
    else if (gLookMode && gQuality == GfxLook::QUALITY_UNSET && EffectiveLook() == GfxLook::LOOK_REFORGED &&
             PackPresentImpl() && (b ? b[0] != '0' : !Automated()))
    {
        // a saved REFORGED look with QUALITY AUTO (the player chose REFORGED before any measurement): measure now
        ArmBench();
    }

    if (gPreset != PRESET_NONE)
    {
        // the file name only: the log goes into reports, so it never carries the player's folders
        const size_t slash = gFile.find_last_of("/\\");
        printf("gfx: preset %s%s (file %s)", kPresetKeys[gPreset], gEnvPreset ? (gLookMode ? " [UA_GFX_LOOK]" : " [UA_GFX_PRESET]") : "",
               gFile.c_str() + (slash == std::string::npos ? 0 : slash + 1));
        if (gLookMode)
            printf(" look=%s%s quality=%s", GfxLook::LookKey(EffectiveLook()), gLook == GfxLook::LOOK_UNSET ? "(not chosen)" : "",
                   gQuality == GfxLook::QUALITY_UNSET ? "auto" : GfxLook::QualityKey(gQuality));
        for (int f = 0; f < kNumFeatures; ++f)
            printf(" %s=%d", kFeatures[f].name, EffectiveLevel(f));
        if (gSkies != SKIES_FOLLOW)
            printf(" skies=%s", SkiesKey(gSkies));
        printf("\n");
    }
    ApplyViewShape();
    printf("gfx: view shape %s\n", EffectiveViewShape() == VIEWSHAPE_WIDE ? "wide (depth fade)" : "round (1998, true distance)");
}

bool Active()
{
    Init();
    return gPreset != PRESET_NONE;
}

uint32_t Generation()
{
    Init();
    return gGen;
}

int FeatureCount() { return kNumFeatures; }
const char *FeatureName(int f) { return (f >= 0 && f < kNumFeatures) ? kFeatures[f].name : ""; }
int MaxLevel(int f) { return (f >= 0 && f < kNumFeatures) ? MaxLevelByName(kFeatures[f].name) : 3; }
const char *FeatureLabel(int f) { return (f >= 0 && f < kNumFeatures) ? kFeatures[f].label : ""; }

const char *LevelLabel(int f, int lv)
{
    if (f < 0 || f >= kNumFeatures)
        return "";
    return kFeatures[f].lvNames[ClampLevel(kFeatures[f].name, lv)];
}

int FeatureIndex(const char *name)
{
    for (int f = 0; f < kNumFeatures; ++f)
        if (!strcasecmp(name, kFeatures[f].name))
            return f;
    return -1;
}

int PresetLevel(int p, int f)
{
    if (p < 0 || p >= PRESET_COUNT || f < 0 || f >= kNumFeatures)
        return 0;
    return kFeatures[f].lv[p];
}

int RowLevel(int p, int look, int f)
{
    if (look != GfxLook::LOOK_UNSET && f >= 0 && f < kNumFeatures)
    {
        if (!strcmp(kFeatures[f].name, "UI"))
            return GfxLook::UiFor(look, p);
        if (!strcmp(kFeatures[f].name, "UISTYLE"))
            return GfxLook::UiStyleFor(look);
        // the 3D cloud towers are other sky art (the panorama with the clouds baked in, same size and cost as the
        // plain new sky): the look's, not the quality's. SKY itself only picks the panorama's size (1K/2K/4K).
        if (!strcmp(kFeatures[f].name, "SKY3D"))
            return look == GfxLook::LOOK_REFORGED ? 1 : 0;
    }
    return PresetLevel(p, f);
}

const char *PresetName(int p) { return (p >= 0 && p < PRESET_COUNT) ? kPresetNames[p] : "CLASSIC"; }
const char *PresetKey(int p) { return (p >= 0 && p < PRESET_COUNT) ? kPresetKeys[p] : "none"; }

int GetPreset()
{
    Init();
    return gPreset;
}

void SetPreset(int p)
{
    Init();
    if (p < 0 || p >= PRESET_COUNT)
        return;
    if (gLookMode && p <= PRESET_ULTRA)
    {
        // look mode: Original = the 1998 look, Low..Ultra = REFORGED at that quality
        if (p == PRESET_ORIGINAL)
            gLook = GfxLook::LOOK_1998;
        else
        {
            gLook = GfxLook::LOOK_REFORGED;
            gQuality = p;
        }
        gChoicePending = false;
        p = PresetFromLook();
    }
    else
        gLookMode = false;    // a VR preset: the preset rules
    gPreset = p;
    gEnvPreset = false;
    gPeek = PRESET_NONE; // a Graphics choice ends a look-switch peek
    for (int f = 0; f < kNumFeatures; ++f)
        if (!OwnRow(kFeatures[f].name))
            gOverride[f] = -1;
    gGen++;
}

bool DeviceRow(int f)
{
    return f >= 0 && f < kNumFeatures && OwnRow(kFeatures[f].name);
}

int GetOverride(int f)
{
    Init();
    if (f >= 0 && f < kNumFeatures && InertRow(kFeatures[f].name))
        return -1;   // kept for the file, never shown
    return (f >= 0 && f < kNumFeatures) ? gOverride[f] : -1;
}

void SetOverride(int f, int lv)
{
    Init();
    if (f < 0 || f >= kNumFeatures || InertRow(kFeatures[f].name))
        return;
    if (gPreset == PRESET_NONE)
        gPreset = PRESET_ORIGINAL;
    gEnvPreset = false;
    gPeek = PRESET_NONE;
    gOverride[f] = lv < 0 ? -1 : ClampLevel(kFeatures[f].name, lv);
    // An override equal to the preset value is no override (look rules: the interface rows' value is the look's).
    if (gOverride[f] == RowLevel(gPreset, gLookMode ? EffectiveLook() : GfxLook::LOOK_UNSET, f))
        gOverride[f] = -1;
    gGen++;
}

int SkiesFor(int preset, int skyOverride, int skies)
{
    const int f = FeatureIndex("SKY");
    if (f < 0 || preset < 0 || preset >= PRESET_COUNT)
        return 0;
    const int lv = skyOverride >= 0 ? skyOverride : kFeatures[f].lv[preset];
    if (skies == SKIES_ORIGINAL)
        return 0;
    if (skies == SKIES_NEW || skies == SKIES_NEW3D)
        return lv > 0 ? lv : kSkiesNewMin;
    return lv;
}

int Sky3dFor(int preset, int sky3dOverride, int skies, int look)
{
    const int f = FeatureIndex("SKY3D");
    if (f < 0 || preset < 0 || preset >= PRESET_COUNT)
        return 0;
    if (skies == SKIES_ORIGINAL || skies == SKIES_NEW)
        return 0;
    if (skies == SKIES_NEW3D)
        return 1;
    return sky3dOverride >= 0 ? sky3dOverride : RowLevel(preset, look, f);
}

void SetStereo(bool on)
{
    if (on == gStereo)
        return;
    gStereo = on;
    gGen++;
    printf("gfx: stereo caps %s (GLOW 0, ATMOS <= 2)\n", on ? "on" : "off");
}

bool Stereo() { return gStereo; }

int AppliedPreset() { return gApplied; }

// UA_GFX_VIEWSHAPE=round|wide (tests) or the older UA_FADE_DEPTH=1 (= wide) override the choice.
int EffectiveViewShape()
{
    Init();
    if (const char *v = Env("UA_GFX_VIEWSHAPE"))
        return !strcmp(v, "wide") ? VIEWSHAPE_WIDE : VIEWSHAPE_ROUND;
    if (const char *v = Env("UA_FADE_DEPTH"))
        if (v[0] == '1')
            return VIEWSHAPE_WIDE;
    return gViewShape;
}

void ApplyViewShape()
{
    GFX::Engine.SetFadeRound(EffectiveViewShape() == VIEWSHAPE_ROUND);
}

int GetViewShape()
{
    Init();
    return gViewShape;
}

void SetViewShape(int v)
{
    Init();
    v = v == VIEWSHAPE_WIDE ? VIEWSHAPE_WIDE : VIEWSHAPE_ROUND;
    if (v != VIEWSHAPE_ROUND && gPreset == PRESET_NONE)
        gPreset = PRESET_ORIGINAL;   // as Skies: a saved file needs a preset
    gViewShape = v;
    ApplyViewShape();
}

int GetSkies()
{
    Init();
    return gSkies;
}

void SetSkies(int s)
{
    Init();
    s = (s == SKIES_ORIGINAL || s == SKIES_NEW || s == SKIES_NEW3D) ? s : SKIES_FOLLOW;
    if (s != SKIES_FOLLOW && gPreset == PRESET_NONE)
        gPreset = PRESET_ORIGINAL;
    if (s == gSkies)
        return;
    gSkies = s;
    gEnvPreset = false;
    gPeek = PRESET_NONE;
    gGen++;
}

bool PackPresent()
{
    return PackPresentImpl();
}

int ReforgedPreset()
{
    Init();
    if (gLookMode)
        return GfxLook::PresetFor(GfxLook::LOOK_REFORGED, gQuality);
    return (gPreset != PRESET_NONE && gPreset != PRESET_ORIGINAL) ? gPreset : PRESET_HIGH;
}

bool LookMode()
{
    Init();
    return gLookMode;
}

int GetLook()
{
    Init();
    return gLook;
}

int EffectiveLook()
{
    if (gLook != GfxLook::LOOK_UNSET)
        return gLook;
    return PackPresentImpl() ? GfxLook::LOOK_REFORGED : GfxLook::LOOK_1998;
}

int GetQuality()
{
    Init();
    return gQuality;
}

void SetLookQuality(int look, int quality)
{
    Init();
    look = (look == GfxLook::LOOK_1998 || look == GfxLook::LOOK_REFORGED) ? look : EffectiveLook();
    quality = GfxLook::IsQuality(quality) ? quality : GfxLook::QUALITY_UNSET;
    const bool lookChanged = !gLookMode || look != EffectiveLook();
    gLookMode = true;
    gLook = look;
    gQuality = quality;
    gChoicePending = false;
    gEnvPreset = false;
    gPeek = PRESET_NONE;
    for (int f = 0; f < kNumFeatures; ++f)
        if (!OwnRow(kFeatures[f].name))
            gOverride[f] = -1;
    gDrawOwn = -1;
    if (lookChanged)
        gSkies = SKIES_FOLLOW;   // the skies of the look: never 1998 skies over the Reforged world or back
    gPreset = PresetFromLook();
    gGen++;
}

int KeepLook()
{
    Init();
    if (gPeek == PRESET_NONE)
        return KEEP_NONE;
    const int look = gPeek == PRESET_ORIGINAL ? GfxLook::LOOK_1998 : GfxLook::LOOK_REFORGED;
    // the peek showed the whole look (no overrides): keep exactly that; the quality stays the player's
    SetLookQuality(look, gLookMode ? gQuality : (gPeek >= PRESET_LOW && gPeek <= PRESET_ULTRA ? gPeek : GfxLook::QUALITY_UNSET));
    const bool saved = Save();
    printf("gfx: look switch: keep this look: %s (%s)\n", GfxLook::LookKey(look), saved ? "saved" : "NOT saved");
    return saved ? KEEP_SAVED : KEEP_NOT_SAVED;
}

int GetVideos()
{
    Init();
    return gVideos;
}

void SetVideos(int v)
{
    Init();
    gVideos = (v == VIDEOS_1998 || v == VIDEOS_HD) ? v : VIDEOS_LOOK;
}

bool VideosHd(bool profileHd)
{
    Init();
#ifdef __ANDROID__
    return profileHd;
#else
    if (!gLookMode || gEnvPreset)
        return profileHd;                // no look rules (harness, VR presets): the profile's tick box as before
    if (gVideos != VIDEOS_LOOK)
        return gVideos == VIDEOS_HD;
    return EffectiveLook() == GfxLook::LOOK_REFORGED;
#endif
}

bool HarnessRun()
{
    return Automated();
}

bool NewPlayerStart()
{
    Init();
    return gNewPlayerStart;
}

bool LookChoiceDue()
{
    Init();
    if (!gChoicePending || gEnvPreset || !gLookMode || gLook != GfxLook::LOOK_UNSET || BenchRunning() || !PackPresentImpl() || gStereo)
        return false;
    if (const char *v = Env("UA_LOOK_CHOICE"))
        return v[0] != '0';
    return !Automated();
}

bool ChooseLook(int look)
{
    Init();
    if (look != GfxLook::LOOK_1998 && look != GfxLook::LOOK_REFORGED)
        return false;
    gLookMode = true;
    gLook = look;
    gChoicePending = false;
    gPeek = PRESET_NONE;
    gPreset = PresetFromLook();
    gGen++;
    printf("gfx: first-start look choice: %s\n", GfxLook::LookKey(look));
    return Save();
}

int BasePreset()
{
    Init();
    if (gPreset != PRESET_NONE)
        return gPreset;
    return PackPresentImpl() ? PRESET_HIGH : PRESET_ORIGINAL;
}

int LookPreset()
{
    Init();
    return gPeek != PRESET_NONE ? gPeek : BasePreset();
}

static int gStartLook = -1;   // StartLookReforged: -1 = not taken yet

bool StartLookReforged()
{
    if ( gStartLook < 0 )
    {
        const int p = BasePreset();   // (no peek at start; BasePreset never changes with one)
        gStartLook = (p == PRESET_ORIGINAL || p == PRESET_VRCLASSIC) ? 0 : 1;
    }
    return gStartLook == 1;
}

int LookPeek()
{
    return gPeek;
}

void SetLookPeek(int p)
{
    Init();
    if (p < 0 || p >= PRESET_COUNT || p == BasePreset())
        p = PRESET_NONE;
    if (p == gPeek)
        return;
    gPeek = p;
    gGen++;
    printf("gfx: look switch: %s (player preset %s, not saved)\n", p == PRESET_NONE ? "back to the player's look" : kPresetKeys[p],
           kPresetKeys[BasePreset()]);
}

int EffectiveLevel(int f)
{
    if (f < 0 || f >= kNumFeatures)
        return 0;
    return gfxLevel(kFeatures[f].name, 0);
}

bool EnvLocked(int f)
{
    if (f < 0 || f >= kNumFeatures)
        return false;
    Src s;
    Resolve(kFeatures[f].name, f, 0, &s);
    return s == SRC_GFXENV || s == SRC_LEGACY;
}

namespace
{
std::string ReadText(const std::string &path)
{
    std::string r;
    if (FILE *f = fopen(path.c_str(), "rb"))
    {
        char b[1024];
        size_t n;
        while ((n = fread(b, 1, sizeof(b), f)) > 0)
            r.append(b, n);
        fclose(f);
    }
    return r;
}

// "SAVE/gfx-look.txt" next to gfx.txt: the 0.8.6-only choices (look, quality, cutscenes) where an older version's
// writer, which rewrites gfx.txt with only the keys it knows, cannot drop them (Load reconciles the two).
std::string SidePath()
{
    std::string m = gFile;
    size_t dot = m.rfind('.'), slash = m.find_last_of("/\\");
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        m.erase(dot);
    return m + "-look.txt";
}

std::string Fmt(const char *f, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, f);
    vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return buf;
}

// a failed write: the old file stays; the menu / mission show the localized "saving failed" notice
void SaveFailed(const std::string &path, const SaveSafety::WriteResult &r)
{
    printf("gfx: cannot write %s (%s, error %d): the old file is kept\n", path.c_str(), SaveSafety::StageName(r.stage), r.err);
    SaveSafety::SetLastFailStage(r.stage);
    SaveSafety::NoteFailure(path, SDL_GetTicks());
}
} // namespace

bool UnsavedChanges()
{
    return gUnsaved;
}

bool Save()
{
    Init();
    if (gPreset == PRESET_NONE)
        return false;
    std::string t;
    t += "; Urban Assault Reforged graphics settings (Options > Graphics). Levels 0 off .. 3 high.\n";
    if (gLookMode)
    {
        // look + quality; "preset" is the column they make, for older versions (they ignore look/quality)
        t += "; look = 1998 | reforged ; quality = low | medium | high | ultra (none: measured at the next start)\n";
        t += "; preset = the matching column, read by older versions ; a feature line overrides it.\n";
        t += Fmt("look = %s\n", GfxLook::LookKey(gLook));
        if (gQuality != GfxLook::QUALITY_UNSET)
            t += Fmt("quality = %s\n", GfxLook::QualityKey(gQuality));
    }
    else
        t += "; preset = original | low | medium | high | ultra | vr ; a feature line overrides the preset.\n";
    t += Fmt("preset = %s\n", kPresetKeys[gPreset]);
    if (gSkies != SKIES_FOLLOW) // Skies: Original / New (own choice, kept across presets)
        t += Fmt("skies = %s\n", SkiesKey(gSkies));
    // Own Draw distance (applies without Far view; older versions ignore the line and use DRAWDIST)
    if (gDrawOwn >= 0)
        t += Fmt("drawdist_own = %d\n", gDrawOwn);
    // Videos: own choice (absent = follow the look; older versions ignore the line)
    if (gVideos != VIDEOS_LOOK)
        t += Fmt("videos = %s\n", gVideos == VIDEOS_HD ? "hd" : "1998");
    // View shape (own choice, every preset; older versions ignore the line)
    t += Fmt("viewshape = %s\n", gViewShape == VIEWSHAPE_WIDE ? "wide" : "round");
    for (int f = 0; f < kNumFeatures; ++f)
        if (gOverride[f] >= 0)
            t += Fmt("%s = %d\n", kFeatures[f].name, gOverride[f]);
    if (!gBenchLine.empty())
        t += "bench = " + gBenchLine + "\n";
    // the 0.8.6-only choices again, where an older version's writer cannot drop them (it rewrites gfx.txt with only
    // the keys it knows: preset, skies, feature lines, bench)
    std::string side;
    if (gLookMode)
    {
        side = "; UA Reforged 0.8.6+: the look choices kept beside gfx.txt (older versions rewrite gfx.txt).\n";
        side += Fmt("look = %s\n", GfxLook::LookKey(gLook));
        side += Fmt("quality = %s\n", gQuality == GfxLook::QUALITY_UNSET ? "auto" : GfxLook::QualityKey(gQuality));
        side += Fmt("videos = %s\n", gVideos == VIDEOS_HD ? "hd" : (gVideos == VIDEOS_1998 ? "1998" : "look"));
        side += Fmt("viewshape = %s\n", gViewShape == VIEWSHAPE_WIDE ? "wide" : "round");
        side += Fmt("drawdist_own = %d\n", gDrawOwn);
        side += Fmt("preset = %s\n", kPresetKeys[gPreset]);
    }
    // nothing to write: the files already say exactly this (e.g. the player put back what a failed save could not
    // write): no unsaved change
    if (ReadText(gFile) == t && (side.empty() || ReadText(SidePath()) == side))
    {
        gUnsaved = false;
        if (!(gLookMode && gQuality == GfxLook::QUALITY_UNSET && EffectiveLook() == GfxLook::LOOK_REFORGED))
            remove(MarkerPath().c_str());
        return true;
    }
    // in one step each (temp file + rename): a write that cannot be finished never touches the old file. The side
    // file first: if either cannot be written the save failed (the notice), and stays unsaved until one works
    if (!side.empty())
    {
        const SaveSafety::WriteResult rs = SaveSafety::WriteSaveEx(SidePath(), side);
        if (!rs.Ok())
        {
            SaveFailed(SidePath(), rs);
            gUnsaved = true;
            return false;
        }
    }
    const SaveSafety::WriteResult r = SaveSafety::WriteSaveEx(gFile, t);
    if (!r.Ok())
    {
        SaveFailed(gFile, r);
        gUnsaved = true;
        return false;
    }
    gUnsaved = false;
    printf("gfx: saved %s (preset %s%s%s%s%s)\n", gFile.c_str(), kPresetKeys[gPreset], gLookMode ? ", look " : "",
           gLookMode ? GfxLook::LookKey(gLook) : "", gLookMode ? ", quality " : "",
           gLookMode ? (gQuality == GfxLook::QUALITY_UNSET ? "auto" : GfxLook::QualityKey(gQuality)) : "");
    // a saved preset: no benchmark bookkeeping left (a REFORGED look with QUALITY AUTO still waits for its measurement)
    if (!(gLookMode && gQuality == GfxLook::QUALITY_UNSET && EffectiveLook() == GfxLook::LOOK_REFORGED))
        remove(MarkerPath().c_str());
    return true;
}

const char *Param(const char *envName)
{
    if (const char *v = Env(envName))
        return v;
    Init();
    int f = FeatureIndex("V2");
    Src s;
    int lv = Resolve("V2", f, 0, &s);
    if (lv <= 0 || s == SRC_LEGACY || s == SRC_DFLT)
        return NULL;
    if (!strcmp(envName, "UA_R2_SUN"))
        return kNlSun;
    if (!strcmp(envName, "UA_R2_EXPOSURE"))
        return kNlExposure;
    if (lv == 1)
    {
        // BASIC: sun + exposure only; far-v2 and normal maps off (cheapest V2).
        if (!strcmp(envName, "UA_R2_FARV2"))
            return "0";
        if (!strcmp(envName, "UA_R2_NORMALMAP"))
            return "0";
        return NULL;
    }
    if (!strcmp(envName, "UA_R2_FARV2"))
        return "1";
    if (!strcmp(envName, "UA_R2_FARSPEC"))
        return kNlFarSpec;
    if (!strcmp(envName, "UA_R2_FAREDGE"))
        return kNlFarEdge;
    return NULL;
}

int ViewSectors(int iniSectors)
{
    if (const char *v = Env("UA_VIEW_SECTORS"))
        if (atoi(v) > 0)
            return atoi(v);
    int lv = gfxLevel("DRAWDIST", 0);
    return kDrawSectors[lv] > 0 ? kDrawSectors[lv] : iniSectors;
}

int ViewSectorsChosen(int iniSectors)
{
#ifdef __ANDROID__
    (void)iniSectors;
    return 0;                // the Quest keeps the Far view rule
#else
    if (const char *v = Env("UA_VIEW_SECTORS"))
        if (atoi(v) > 0)
            return atoi(v);
    Init();
    if (GfxEnvLevel("DRAWDIST") >= 0)   // UA_GFX_DRAWDIST (tests) counts as an own choice
        return kDrawSectors[GfxEnvLevel("DRAWDIST")] > 0 ? kDrawSectors[GfxEnvLevel("DRAWDIST")] : iniSectors;
    if (gDrawOwn < 0 || gEnvPreset)
        return 0;
    return kDrawSectors[gDrawOwn] > 0 ? kDrawSectors[gDrawOwn] : iniSectors;
#endif
}

int ViewSectorsSim(int iniSectors)
{
    // 0.8.5: UA_VIEW_SECTORS, else the DRAWDIST level's count (GAME = the ini value), levels 0..3;
    // MAX (4, new) simulates as FAR (25), which is what Ultra used in 0.8.5.
    if (const char *v = Env("UA_VIEW_SECTORS"))
        if (atoi(v) > 0)
            return atoi(v);
    int lv = std::min(3, gfxLevel("DRAWDIST", 0));
    return kDrawSectors[lv] > 0 ? kDrawSectors[lv] : iniSectors;
}

int GetDrawOwn()
{
    Init();
    return gDrawOwn;
}

void SetDrawOwn(int lv)
{
    Init();
    gDrawOwn = lv < 0 ? -1 : ClampLevel("DRAWDIST", lv);
}

void OnLevelLoad(NC_STACK_ypaworld *yw)
{
    Init();
    (void)yw;
    gApplied = gPreset;
    GFX::Engine.SetRenderV2(gfxLevel("V2", 0) > 0);
    GFX::Engine.SetGround(gfxLevel("FLOOR", 0) > 0);
    GFX::Engine.ShadowsApply(); // SHADOWS / GLOW: same level = no work; a change rebuilds or frees here
    GFX::GlowPass::OnLevelLoad();
    if (gBenchState == 2)
    {
        gBenchMs.clear();
        gBenchFrames = 0;
        gBenchT0 = 0;
    }
}

bool TakeSetReload()
{
    uint32_t s = 0;
    for (int f = 0; f < kNumFeatures; ++f)
        if (kFeatures[f].setReload)
            s = s * 4 + (uint32_t)gfxLevel(kFeatures[f].name, 3);
    // GLOW off <-> on: its exclusion tags are written at texture prepare (none at level 0), so the set reloads
    s = s * 2 + (gfxLevel("GLOW", 0) > 0 ? 1u : 0u);
    bool r = gSetSig != 0xFFFFFFFF && s != gSetSig;
    gSetSig = s;
    if (r)
        printf("gfx: model/renderer levels changed, reloading the set\n");
    return r;
}

// ---------------------------------------------------------------------------
// First-launch benchmark.
// Runs once, when the engine starts with no SAVE/gfx.txt and no harness env and
// either a launcher default (UA_GFX_DEFAULT=<preset>) or, on the desktop, the
// Reforge pack installed (default High): autostarts level 75 (L7575, the busy
// Mykonian reference scene) at that default preset, flies the fixed
// "tour" camera path with sound muted and the frame cap off, measures frames
// 3..BenchSeconds() s after the first 3D frame, ends the level, then picks the
// highest preset PREDICTED to hold 60 fps (p90 frame <= 16.7 ms and mean <= 15 ms;
// nothing fits -> Low). Look mode (desktop): the pick is the QUALITY only, never the look. Predictions scale the measured preset by the cost-table
// ratios below (measured); a preset above
// the measured one is only suggested when the measurement itself has room.
// The suggestion is saved as the player's preset ("bench = ..." records the
// numbers); the Graphics menu changes it any time. UA_GFX_BENCH=0 disables it,
// =1 forces it (tests), UA_GFX_BENCH_LEVEL picks the level.
// ---------------------------------------------------------------------------
namespace
{
// Mean frame-time ratio vs High per preset (Original, Low, Medium, High, Ultra, VR, VR classic), at two drawable
// sizes; the benchmark interpolates by the player's drawable pixel count (clamped to the two ends). Fill-bound
// features (the floor in High/Ultra) cost far more at 4K than at 1080p, so one table cannot fit both.
// Measured under the look rules (0.8.6: the Reforged interface pack and the 3D cloud sky at every quality, the 4x
// pack + MAX draw distance at Ultra), Apple M-series, L7575 tour uncapped, hidden window pinned to the size
// (UA_WINDOW_SIZE), mean of the last 2/3 of a 55 s run:
//   1920x1080: 1998 2.17 / Low 2.84 / Medium 4.57 / High 5.58 / Ultra 7.76 ms (an idle machine);
//   3840x2160: 7.21 / 7.79 / 17.79 / 22.79 / 23.40 ms (other jobs running; the 4x pack steps down to fit at 4K).
// The VR columns keep their earlier values (never benched on the desktop).
const double kPresetCost1080[PRESET_COUNT] = {0.389, 0.509, 0.819, 1.0, 1.391, 0.305, 0.305};
const double kPresetCost2160[PRESET_COUNT] = {0.316, 0.342, 0.781, 1.0, 1.027, 0.268, 0.268};

double PresetCost(int p)
{
    Common::Point r = System::GetResolution();
    double px = (double)r.x * (double)r.y, lo = 1920.0 * 1080.0, hi = 3840.0 * 2160.0;
    double t = std::max(0.0, std::min(1.0, (px - lo) / (hi - lo)));
    return kPresetCost1080[p] + (kPresetCost2160[p] - kPresetCost1080[p]) * t;
}
}

int BenchLevel()
{
    // the same rule ArmBench uses, whether or not a benchmark is armed in this run
    return Env("UA_GFX_BENCH_LEVEL") ? atoi(Env("UA_GFX_BENCH_LEVEL")) : 75;
}

int BenchLevelId()
{
    Init();
    return gBenchState == 1 ? gBenchLevel : 0;
}

void BenchSkip()
{
    if (BenchRunning() && !gBenchSkipped)
    {
        gBenchSkipped = true;
        printf("gfx: benchmark skipped (Esc or the game closed): nothing will be saved; measured again at the next start\n");
    }
}

// the first-start benchmark is armed and will start from the title (BenchTake would take it): other title boxes wait
bool BenchPending()
{
    Init();
    if (gBenchState != 1 || gBenchLaunched)
        return false;
    return !(gLookMode && !gChoicePending && EffectiveLook() != GfxLook::LOOK_REFORGED);
}

bool BenchStuck()
{
    Init();
    return BenchPending() && gLookMode && gChoicePending && gLook == GfxLook::LOOK_UNSET && !LookChoiceDue();
}

int BenchTake()
{
    Init();
    if (gBenchState != 1 || gBenchLaunched)
        return 0;
    if (gLookMode && (gChoicePending || EffectiveLook() != GfxLook::LOOK_REFORGED))
    {
        // the look comes first (the benchmark measures in its terms); the 1998 look has no quality to measure
        if (!gChoicePending)
        {
            gBenchState = 0;
            printf("gfx: benchmark not run: the 1998 look (the quality is measured when REFORGED is chosen)\n");
        }
        return 0;
    }
    gBenchLaunched = true;
    WriteMarker("pending", gBenchTry);
    printf("gfx: benchmark starts (level %d, attempt %d, %s)\n", gBenchLevel, gBenchTry, kPresetKeys[gPreset == PRESET_NONE ? PRESET_HIGH : gPreset]);
    return gBenchLevel;
}

int BenchSeconds()
{
    const char *v = Env("UA_GFX_BENCH_SECONDS");
    int s = v ? atoi(v) : 16;
    return std::max(6, std::min(20, s));
}

bool BenchRunning()
{
    return gBenchLaunched && (gBenchState == 1 || gBenchState == 2);
}

// The caption ("Tuning graphics ...") is drawn on the 2D layer, which costs frame time (re-rasterised and uploaded
// each frame it is up). It shows during the warm-up only; a sample is never taken from a frame that drew it (nor the
// one after, whose time can include it). UA_GFX_BENCH_CAPTION=always (measurement only): the earlier behaviour, up all the
// time and its frames sampled, to measure what it cost.
static const uint32_t kBenchWarmMs = 4000;   // no samples before this (level start, the caption)
static bool gCaptionNow = false, gCaptionPrev = false;
static int gCaptionSkipped = 0;

bool BenchCaptionDue()
{
    if (!BenchRunning())
        return false;
    if (const char *v = Env("UA_GFX_BENCH_CAPTION"))
        if (!strcmp(v, "always"))
            return true;
    return !gBenchT0 || SDL_GetTicks() - gBenchT0 < kBenchWarmMs - 500;
}

void BenchCaptionDrawn()
{
    gCaptionNow = true;
}

void BenchFrame(double ms)
{
    if (gBenchState == 1)
        gBenchState = 2;
    if (gBenchState != 2)
        return;
    uint32_t now = SDL_GetTicks();
    if (!gBenchT0)
        gBenchT0 = now;
    gBenchFrames++;
    static const bool oldWay = Env("UA_GFX_BENCH_CAPTION") && !strcmp(Env("UA_GFX_BENCH_CAPTION"), "always");
    const bool caption = !oldWay && (gCaptionNow || gCaptionPrev);
    gCaptionPrev = gCaptionNow;
    gCaptionNow = false;
    if (now - gBenchT0 >= kBenchWarmMs && gBenchFrames > 2)
    {
        if (caption)
            gCaptionSkipped++;
        else
            gBenchMs.push_back((float)ms);
    }
}

void BenchLevelEnded()
{
    if (gBenchState != 1 && gBenchState != 2)
        return;
    gBenchState = 3;
    if (gBenchSkipped || gBenchMs.size() < 30)
    {
        // Left early (Esc, quit) before it measured enough: save nothing, play at the default, and let the
        // benchmark run once more on the next start (the marker stops it after that).
        WriteMarker("aborted", gBenchTry);
        printf("gfx: bench left early after %d frames (attempt %d), nothing saved\n", (int)gBenchMs.size(),
               gBenchTry);
        return;
    }
    int measured = gPreset == PRESET_NONE ? PRESET_HIGH : gPreset;
    int pick = PRESET_LOW;
    double mean = 0, p50 = 0, p90 = 0;
    {
        std::vector<float> v = gBenchMs;
        std::sort(v.begin(), v.end());
        for (float x : v)
            mean += x;
        mean /= v.size();
        p50 = v[v.size() / 2];
        p90 = v[(size_t)(v.size() * 0.90)];
        // "Holds 60 fps": 90 % of frames within 16.7 ms AND the mean within 15 ms (10 % headroom), both
        // scaled from the measured preset by the cost ratios. p90, not p95/p99: the original engine's own
        // load/sim hitches (100-370 ms, ~40/min, measured) sit in the top few % on every preset.
        // Nothing fits: QUALITY LOW (the benchmark sets the quality only; the 1998 look is the player's choice).
        double ratio[PRESET_COUNT];
        for (int p = 0; p < PRESET_COUNT; ++p)
            ratio[p] = PresetCost(p) / PresetCost(measured);
        pick = GfxLook::BenchPick(p90, mean, ratio);
    }
    char buf[200];
    Common::Point res = System::GetResolution();
    snprintf(buf, sizeof(buf), "level %d mean %.1f ms p50 %.1f p90 %.1f over %d frames at %s %dx%d -> %s", gBenchLevel,
             mean, p50, p90, (int)gBenchMs.size(), kPresetKeys[measured], res.x, res.y, kPresetKeys[pick]);
    printf("gfx: bench: %d frames with the caption left out of the samples\n", gCaptionSkipped);
    gBenchLine = buf;
    printf("gfx: bench %s\n", gBenchLine.c_str());
    if (gLookMode)
    {
        // the quality only: the look (chosen or still to be chosen) and the player's other choices stay
        gQuality = pick;
        gEnvPreset = false;
        gPreset = PresetFromLook();
        gGen++;
    }
    else
        SetPreset(pick);
    Save();
}

} // namespace GfxSettings

#ifdef GFX_SETTINGS_TEST
namespace GfxSettings
{
void ResetForTest()
{
    gInited = false;
    gApplied = PRESET_NONE;
    gStereo = false;
    gNewPlayerStart = false;
    gPreset = PRESET_NONE;
    gPeek = PRESET_NONE;
    gStartLook = -1;
    gEnvPreset = false;
    gSkies = -1;
    gViewShape = VIEWSHAPE_ROUND;
    gDrawOwn = -1;
    gLookMode = false;
    gLook = GfxLook::LOOK_UNSET;
    gQuality = GfxLook::QUALITY_UNSET;
    gChoicePending = false;
    gGen = 1;
    gSetSig = 0xFFFFFFFF;
    gFile.clear();
    gBenchLine.clear();
    gBenchLevel = 0;
    gBenchState = 0;
    gBenchMs.clear();
    gBenchT0 = 0;
    gBenchFrames = 0;
    gBenchTry = 0;
    gBenchLaunched = false;
    gUnsaved = false;
    gBenchSkipped = false;
    gCaptionNow = gCaptionPrev = false;
    gCaptionSkipped = 0;
    gVideos = VIDEOS_LOOK;
}

// unit tests: feed the benchmark a run of frame times
void TestBench(const std::vector<float> &ms)
{
    Init();
    gBenchLaunched = true;
    gBenchState = 2;
    gBenchMs = ms;
    BenchLevelEnded();
}
}
#endif

int gfxLevel(const char *name, int dflt)
{
    GfxSettings::Init();
    int f = GfxSettings::FeatureIndex(name);
    GfxSettings::Src s;
    return GfxSettings::Resolve(name, f, dflt, &s);
}
