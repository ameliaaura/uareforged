#ifndef GFX_LOOK_H_INCLUDED
#define GFX_LOOK_H_INCLUDED

// Graphics LOOK and QUALITY (desktop): the two top choices of Options > Graphics.
//
//   LOOK    1998 | REFORGED   the art: units, world, sky, effects style, icons and menus, all together
//   QUALITY LOW | MEDIUM | HIGH | ULTRA   the cost: shadows, draw distance, 3D clouds, effect density ...
//
// The engine still draws from one preset column per frame (gfxsettings.cpp kFeatures): the column is
// PresetFor(look, quality). 1998 = the Original column whatever the quality (the 1998 game has nothing to
// scale; the quality is kept for when the player picks REFORGED again). REFORGED = the quality's column,
// except the interface rows: under REFORGED every quality has the Reforged interface (the HD pack and its
// art, modern style), under 1998 the 1998 sheets. The quality only picks the pack's sharpness: the 3x pack
// at LOW / MEDIUM / HIGH (UI 2), the 4x pack at ULTRA (UI 3: ui4 when installed, else the 3x pack; the UI
// surface steps down by itself when it does not fit the screen's texture limit or memory budget). Measured
// (Apple M-series, 1080p, L7575 tour, REFORGED + LOW): UI 0 2.75 ms, 3x pack 3.16 ms, 4x pack 5.98 ms a frame,
// so the 4x pack is not put on the qualities weaker machines use.
//
// Pure logic (no engine headers): the mapping, the SAVE/gfx.txt migration from the older "preset =" files
// and the first-launch benchmark's pick. Unit tests: tests/gfx_look_test.cpp.

#include <string>

namespace GfxLook
{
// Preset columns: the same numbers as GfxSettings::PRESET_* (gfxsettings.h).
enum
{
    P_NONE = -1,
    P_ORIGINAL = 0,
    P_LOW,
    P_MEDIUM,
    P_HIGH,
    P_ULTRA,
    P_VR,
    P_VRCLASSIC,
    P_COUNT
};

enum
{
    LOOK_UNSET = -1,   // not chosen yet (a new player before the first-start choice): REFORGED with the pack
    LOOK_1998 = 0,
    LOOK_REFORGED = 1
};

// QUALITY values are the preset columns P_LOW..P_ULTRA; QUALITY_UNSET = not measured yet (AUTO: the next
// start's benchmark sets it; until then High).
const int QUALITY_UNSET = -1;
const int kQualityDefault = P_HIGH;

bool IsQuality(int q);                       // P_LOW..P_ULTRA
int PresetFor(int look, int quality);        // the column the engine draws: 1998 -> ORIGINAL, REFORGED -> quality (unset: HIGH)
int UiFor(int look, int quality);            // UI row: 1998 0, REFORGED 2 (3x pack), ULTRA 3 (4x pack)
int UiStyleFor(int look);                    // UISTYLE row: 1998 0 (classic), REFORGED 1 (modern)
int NextQuality(int q);                      // LOW -> MEDIUM -> HIGH -> ULTRA -> LOW (unset -> LOW)

const char *LookKey(int look);               // "1998", "reforged", "ask" (unset)
int ParseLook(const std::string &v, bool *ask); // LOOK_*; "ask" -> LOOK_UNSET with *ask = true; junk -> LOOK_UNSET, *ask false
const char *QualityKey(int q);               // "low" .. "ultra", "" when unset
int ParseQuality(const std::string &v);      // QUALITY_UNSET for anything else

// What SAVE/gfx.txt said (Load), before any decision.
struct FileState
{
    int preset = P_NONE;       // "preset = " (P_NONE: missing or unknown)
    bool lookLine = false;     // a "look = " line was there (0.8.6+ file)
    int look = LOOK_UNSET;     // its value
    bool lookAsk = false;      // "look = ask": a new player who has not chosen yet
    int quality = QUALITY_UNSET; // "quality = "
    std::string bench;         // "bench = " (the benchmark's record)
};

struct Settings
{
    bool lookMode = false;     // LOOK + QUALITY drive the column and the interface rows (else the legacy preset rules)
    int preset = P_NONE;       // the column (lookMode: PresetFor(look, quality))
    int look = LOOK_UNSET;
    int quality = QUALITY_UNSET;
    bool choicePending = false; // show the first-start LOOK choice
};

// The migration (desktop):
//   0.8.6 file ("look =" line)  -> as saved ("ask" = the choice is still to be shown)
//   preset = original           -> LOOK 1998; QUALITY from the bench record if it has one, else unset; no choice screen
//   preset = low|medium|high|ultra -> LOOK REFORGED + that QUALITY; no choice screen
//   preset = vr|vrclassic       -> unchanged (legacy preset rules, the VR apps)
//   no preset                   -> not a saved file (the caller treats it as a first launch)
// Per-feature overrides, skies, draw distance and view shape are read as before (not part of this).
Settings Migrate(const FileState &f);

// SAVE/gfx-look.txt, written beside gfx.txt by 0.8.6+: the choices an older version's writer drops when it
// rewrites gfx.txt with only the keys it knows ("preset", skies, feature lines, bench).
struct SideState
{
    bool present = false;
    int look = LOOK_UNSET;
    bool lookAsk = false;
    int quality = QUALITY_UNSET;
    int videos = -1;           // -1 follow the look, 0 the 1998 videos, 1 HD
    int viewshape = -1;        // -1 not in the file, 0 round, 1 wide
    int drawOwn = -2;          // -2 not in the file, -1 none, else the own draw distance level
    int preset = P_NONE;       // the column gfx.txt had when both were written
};
SideState ParseSide(const std::string &text);

// gfx.txt without a "look =" line but with a side file: an older version rewrote gfx.txt. Its "preset" still the
// column the side file was written with = nothing changed there (the side file's look, quality hold); another
// column = the player changed it in the older version (that wins, migrated as a 0.8.5 file; a 1998 look keeps the
// side file's quality for a later REFORGED). The cutscene choice always comes from the side file.
Settings Reconcile(const FileState &f, const SideState &side);

// The benchmark record's own pick ("... -> high"): its QUALITY (an old "-> original" = the machine missed
// 60 fps even at Low: QUALITY LOW, the look is the player's choice now). QUALITY_UNSET when there is none.
int QualityFromBench(const std::string &benchLine);

// The first-launch benchmark's pick: the highest QUALITY predicted to hold 60 fps (p90 <= 16.7 ms and mean
// <= 15 ms after scaling by ratio[p] = cost(p) / cost(measured)); nothing fits -> LOW. Never the 1998 look.
int BenchPick(double p90, double mean, const double ratio[P_COUNT]);
}

#endif
