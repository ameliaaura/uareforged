#ifndef GFXSETTINGS_H_INCLUDED
#define GFXSETTINGS_H_INCLUDED

// Reforge graphics settings : ONE place that says how
// much of each new visual feature to draw.
//
// Every feature reads one integer level 0..3 (0 = off = the original draw path,
// 1 low, 2 medium, 3 high):
//
//     int lv = gfxLevel("SHADOWS", 0);     // dflt = what the engine did before
//
// Resolution order (first hit wins):
//   1. env UA_GFX_<NAME>=0..3                       (tests, launchers, one-off A/B)
//   2. the feature's legacy env switch, if it had one (env.sh keeps working):
//        V2       UA_RENDER_V2=0 -> 0, else 2 (far-v2 on unless UA_R2_FARV2=0 -> 1)
//        HDMODELS UA_HDMODELS_DIR=<missing dir> -> 0 (an existing dir is a location, not a switch)
//        FX       UA_FX=n   FLOOR UA_R2_GROUND=n   DRAWDIST UA_VIEW_SECTORS=n (sector count)
//   3. the player's saved per-feature override        (Graphics menu, SAVE/gfx.txt)
//   4. the active preset's table entry                (Original/Low/Medium/High/Ultra/VR)
//   5. dflt
// Steps 3-4 only apply while a preset is in force: a saved SAVE/gfx.txt, or
// UA_GFX_PRESET / UA_GFX_DEFAULT in the environment, or (desktop, Reforge pack
// installed, not a harness) the first launch's benchmark at High. With none of
// them (every test harness and old launcher) gfxLevel() returns the legacy/env
// value or dflt, i.e. the engine behaves exactly as before this module existed.
//
// When to read it: the levels only change in the options screen (shell), and
// the engine reloads the set when a model/renderer level changed, so reading
// at level load (or caching by GfxSettings::Generation()) is enough. gfxLevel()
// is a small map lookup: fine per level/per object, cache it for per-draw use.
//
// Desktop players choose a LOOK (1998 / REFORGED) and a QUALITY (LOW..ULTRA) instead of a preset
// (src/gfx_look.h): the preset in force is PresetFor(look, quality), and the interface rows (UI, UISTYLE)
// follow the LOOK (the quality only picks the pack's sharpness: 3x, 4x at Ultra). Older files ("preset = ..." only) are migrated on load; the VR presets, the Quest
// app (UA_GFX_DEFAULT), UA_GFX_PRESET and every UA_GFX_<NAME> keep the preset rules exactly as before.
// UA_GFX_LOOK=1998|reforged (+ UA_GFX_QUALITY=low..ultra) is the test knob for the look rules.
//
// Files: SAVE/gfx.txt (UA_GFX_FILE=<path> overrides; tests must point it at a
// temporary file). Format: "look = reforged", "quality = high", "preset = high" (the column, kept for
// older versions, which ignore the look/quality lines), "SHADOWS = 1" (overrides), "bench = ...".
// SAVE/gfx.bench (same name, .bench): first-launch benchmark attempts (see gfxsettings.cpp);
// removed by Save().

#include <stdint.h>
#include <string>

int gfxLevel(const char *name, int dflt);

class NC_STACK_ypaworld;

namespace GfxSettings
{
enum
{
    PRESET_NONE = -1,   // no preset in force: legacy behaviour
    PRESET_ORIGINAL = 0,
    PRESET_LOW,
    PRESET_MEDIUM,
    PRESET_HIGH,
    PRESET_ULTRA,
    PRESET_VR,          // VR standalone (Quest line): the VR app's default
    PRESET_VRCLASSIC,   // the original VR look (HD units + V2, no New Look feature); the New Look app's LOOK: ORIGINAL
    PRESET_COUNT
};

void Init();                         // idempotent; first gfxLevel() call does it
bool Active();                       // a preset is in force
uint32_t Generation();               // bumps on every change of levels

// Feature table (menu rows).
int FeatureCount();
const char *FeatureName(int f);      // "SHADOWS"
int MaxLevel(int f);                 // highest level (3; DRAWDIST 4 = MAX, 33 sectors)
const char *FeatureLabel(int f);     // "SHADOWS" as shown in the menu
const char *LevelLabel(int f, int lv);
int FeatureIndex(const char *name);  // -1 = not in the table
int PresetLevel(int preset, int f);
// A row's level without an override: the preset column, except the interface rows (UI, UISTYLE), which follow
// the look under the look rules (look = GfxLook::LOOK_*; LOOK_UNSET = the plain column).
int RowLevel(int preset, int look, int f);
const char *PresetName(int p);       // "ORIGINAL", "LOW", ...
const char *PresetKey(int p);        // "original", "low", ...

// Player state (Graphics menu). Changes apply at the next level load.
int GetPreset();
void SetPreset(int p);               // also clears every per-feature override
int GetOverride(int f);              // -1 = follows the preset
void SetOverride(int f, int lv);     // lv -1 clears
int EffectiveLevel(int f);           // what gfxLevel() returns for that row now
// A device row (RSCALE, render scale): the player's level is kept through LOOK / QUALITY / preset changes and
// look-switch peeks (only "reset to the quality's" on the ADVANCED page clears it).
bool DeviceRow(int f);

// Skies: Original / New (players choose the original skies or the new ones).
// A player choice of its own, independent of the preset: it survives preset changes (only "Back to
// Original" clears it). SKIES_FOLLOW = the preset's SKY level; SKIES_ORIGINAL = SKY 0 (the 1998 skies,
// byte-identical path); SKIES_NEW = the SKY override/preset level, at least kSkiesNewMin when the
// preset itself has SKY 0 (Original preset + new skies). Saved as "skies = original|new".
// UA_GFX_SKY / env still wins (tests).
// Three choices (Original, New, New + 3D clouds): SKIES_NEW3D = new skies with the
// Blender 3D cloud towers baked in (row SKY3D 1; skies without a 3D bake fall back to the New panorama).
// SKIES_NEW = SKY3D 0; SKIES_ORIGINAL = SKY 0 and SKY3D 0; FOLLOW = both rows from the preset. Saved as
// "skies = original|new|new3d".
enum { SKIES_FOLLOW = -1, SKIES_ORIGINAL = 0, SKIES_NEW = 1, SKIES_NEW3D = 2 };

// View shape (desktop): how the distance fade is measured. ROUND (1998) = true distance from the
// viewer, as the original engine's per-vertex fade (the default in every preset, also for
// profiles saved before it existed); WIDE = view depth (the GL port's fade, earlier versions):
// the visible edge is a straight line across the view, farther at the sides. Own choice, saved as
// "viewshape = round|wide", applied at once (a shader uniform). The Quest is unchanged.
enum { VIEWSHAPE_ROUND = 0, VIEWSHAPE_WIDE = 1 };
int GetViewShape();
void SetViewShape(int v);           // applies at once; Save() writes it
int EffectiveViewShape();           // with the test overrides
void ApplyViewShape();              // pushes the effective shape to the renderer
int GetSkies();
void SetSkies(int s);
int SkiesFor(int preset, int skyOverride, int skies); // effective SKY level for a menu conf copy
int Sky3dFor(int preset, int sky3dOverride, int skies, int look = -1); // effective SKY3D level for a menu conf copy (look: GfxLook::LOOK_*)
// VR (stereo) caps: called by the VR layer when a headset session is active. Features whose pass is not
// per eye are held at the cap whatever the preset/override/env says (GLOW: one screen-space post pass on the
// default framebuffer, never on the eye targets -> 0; ATMOS 3 = weather particles drawn once after the raster ->
// at most 2). No effect when never called (flat game).
void SetStereo(bool on);
bool Stereo();
bool EnvLocked(int f);               // env/legacy forces it (menu shows it, can't change)

// Look switch (desktop: F10 in a mission, the in-mission menu's LOOK row; src/look_switch.h): see the
// mission in the 1998 look or the Reforged look without touching the player's saved settings. The peek is
// a whole preset (no per-feature overrides, skies follow it) for every row except UI / UISTYLE (read once
// per run); env UA_GFX_* still wins. Kept until the app closes or the player changes a Graphics setting;
// never saved. Applies at the next level load (the look switch reloads the mission for it).
int BasePreset();                    // the player's preset; none set: High with the Reforge pack, else Original
int ReforgedPreset();                // the column of the REFORGED look at the player's quality (look switch target)
int LookPreset();                    // the look in force: the peek, else BasePreset()
int LookPeek();                      // PRESET_NONE = no peek
void SetLookPeek(int preset);        // PRESET_NONE (or the base preset) clears it
bool PackPresent();                  // the Reforge pack's models are installed
bool HarnessRun();                   // a test harness / automated run (no first-start extras)
bool Save();
// the last Save() failed and nothing has been saved since (the settings in force are not on disk): no restart is offered
// or started then (a new start would bring the old settings back). Cleared by a save that works, or one that finds the
// files already saying the same (the player put it back).
bool UnsavedChanges();

// LOOK + QUALITY (desktop; src/gfx_look.h). LookMode() = these drive the preset (a player's file or the first
// launch; not UA_GFX_PRESET, the VR presets or the Quest's UA_GFX_DEFAULT).
bool LookMode();
// The desktop look this run started with: true = Reforged (every column but ORIGINAL and VRCLASSIC), false = 1998.
// Taken once, at the first call, which the interface's own start-up reading makes (HDTex::UiLevel), so it comes from
// the same settings as the interface; a look peek (F10) or a look changed in Options for the next start never moves
// it. The interface sharpness rows (UI, UISTYLE) do not change it. The menus' Aspect AUTO and its hint follow it.
bool StartLookReforged();
int GetLook();                       // GfxLook::LOOK_* as saved (LOOK_UNSET before the first-start choice)
int EffectiveLook();                 // unset -> REFORGED with the pack, else 1998
int GetQuality();                    // P_LOW..P_ULTRA, or GfxLook::QUALITY_UNSET (AUTO: the next start measures)
// Sets both (look mode on): clears per-feature overrides and the own draw distance; a LOOK change also puts
// the skies back to the look's own (never half 1998, half Reforged). Applies at the next level load.
void SetLookQuality(int look, int quality);
// Look switch "Keep this look": the peeked look becomes the player's LOOK and is saved. KEEP_NOT_SAVED: the file
// could not be written (old file kept, the saving-failed notice is up): the look holds for this run only.
enum { KEEP_NONE = 0, KEEP_SAVED, KEEP_NOT_SAVED };
int KeepLook();
// First-start LOOK choice (desktop, Reforge pack, new player, not a harness; UA_LOOK_CHOICE=1 shows it to a
// harness run, =0 never): due once the shell is up and no benchmark runs.
bool LookChoiceDue();
// The start right after the launcher's first setup (UA_FIRST_SETUP=1) with no saved graphics settings: the same
// condition that shows the first-start look choice, i.e. a new player (an existing player keeps gfx.txt in the
// settings folder through a reinstall, a repair or a reconnected game folder, and gets no look choice).
bool NewPlayerStart();
bool ChooseLook(int look);           // the answer, saved; false = not saved (holds for this run; asked again next start)

// Cutscenes ("Modernised Videos"): follow the look by default (REFORGED = the HD videos, 1998 = the 1998 ones);
// an own choice under ADVANCED ("videos = 1998|hd" in gfx.txt). VideosHd(profile's tick box) = what plays: under
// the look rules the look / own choice, else (harness, VR presets, the Quest) the profile's box as before.
enum { VIDEOS_LOOK = -1, VIDEOS_1998 = 0, VIDEOS_HD = 1 };
int GetVideos();
void SetVideos(int v);
bool VideosHd(bool profileHd);
#ifdef GFX_SETTINGS_TEST
void ResetForTest();                 // unit tests: forget every state, Init() runs again
#endif

// Values implied by the levels for the legacy tuning env vars (V2 calibration,
// far-v2 knobs). Returns getenv(name) if set; else, when the V2 level comes from
// a preset/override, the New Look value for that level; else NULL.
const char *Param(const char *envName);

// Draw distance: sectors per side for the far view (iniSectors = gfx.view_sectors).
int ViewSectors(int iniSectors);
// Own Draw distance picked in 0.8.6+ (Graphics > Draw distance, any level, also the preset's own):
// saved as "drawdist_own = N" (older versions ignore it), applies whether or not the old Far view
// switch is on. Returns its sector count, 0 = none (presets and older profiles: the Far view rule
// decides exactly as in 0.8.5). Always 0 on the Quest.
int ViewSectorsChosen(int iniSectors);
int GetDrawOwn();                    // -1 = none (follow the preset), else the level
void SetDrawOwn(int lv);             // -1 = back to the preset; Save() writes it
// The SIMULATION's sector window for the same settings, exactly as 0.8.5 computed it (draw
// distance is rendering only): DRAWDIST levels 0..3 (MAX simulates as FAR), Far view rule.
int ViewSectorsSim(int iniSectors);

// Level load hook (LevelCommonLoader): applies V2 + draw distance; returns true
// once when model/renderer levels changed since the set was loaded (the caller
// then reloads the set so hd models / textures follow the new levels).
void OnLevelLoad(NC_STACK_ypaworld *yw);
bool TakeSetReload();
int AppliedPreset();                 // the preset in force at the last level load (PRESET_NONE before the first)

// First-launch benchmark (see gfxsettings.cpp).
int BenchLevelId();                  // >0: a benchmark is armed (level id)
int BenchLevel();                    // the level the first-start benchmark plays (75 unless UA_GFX_BENCH_LEVEL), armed or not
// The shell starts the armed benchmark: returns its level (and marks it started) once the look is chosen and is
// REFORGED (look rules) or at once (preset rules); 0 = nothing to start now. A 1998 look disarms it.
int BenchTake();
bool BenchPending();                 // armed, not taken yet (the title's other boxes wait for it)
bool BenchStuck();                   // armed but it can never start: the look choice is pending and switched off (UA_LOOK_CHOICE=0)
void BenchSkip();
bool BenchCaptionDue();              // show the benchmark's caption now (warm-up only: never in a measured frame)
void BenchCaptionDrawn();            // it was drawn this frame (that frame and the next are not sampled)                    // Esc: the running benchmark ends as left early, nothing saved (any sample count)
int BenchSeconds();
bool BenchRunning();                 // a bench level is up (camera path, uncapped)
void BenchFrame(double ms);          // per gameplay frame while running
void BenchLevelEnded();              // level done (or app closing): decide + save, or record a left-early attempt
}

#endif
