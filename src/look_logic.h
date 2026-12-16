#ifndef LOOK_LOGIC_H_INCLUDED
#define LOOK_LOGIC_H_INCLUDED

// The parts of the look switch, the compare screenshot and the Cinema page that need no
// engine, no SDL and no game data (unit tested: tests/look_logic_test.cpp).
//
//   Prefs           SAVE/look.txt: the look hint (on/off, how often shown) and the videos the
//                   player has watched (for the endings in the Cinema).
//   HintDue         when the "F10: 1998 / Reforged" hint shows at a mission start.
//   ComposeSideBySide  two frames of the same moment, 1998 left, Reforged right, one PNG.
//   ParseLevelMovies   the movie keywords of a level file (.ldf).
//   BuildCinema     the Cinema list: what is there and what is unlocked.

#include <stdint.h>
#include <string>
#include <vector>

namespace LookLogic
{

// ------------------------------------------------------------------ SAVE/look.txt
struct Prefs
{
    bool hintOn = true;             // "hint = on|off" (in-mission menu: LOOK HINT)
    int hintShown = 0;              // "hint_shown = N": mission starts that showed it
    std::vector<std::string> seen;  // "seen = win,lose": videos played (keys, see MovieKey)
};

const int kHintMaxShows = 3;        // then never again (the menu row still names the key)

void ParsePrefs(const std::string &text, Prefs *out);   // unknown lines ignored, bad values = defaults
std::string SerializePrefs(const Prefs &p);
bool LoadPrefs(const std::string &path, Prefs *out);    // false = no file (out = defaults)
bool SavePrefs(const std::string &path, const Prefs &p); // atomic replace (ProfilePatch::WriteFileAtomic)

// The hint shows at a mission start when it is on, has been shown fewer than kHintMaxShows
// times, the look can be switched here (desktop, single player, Reforge pack) and the
// mission runs in the Reforged look (in the 1998 look there is nothing to discover).
bool HintDue(const Prefs &p, bool switchAvailable, bool reforgedNow);
void NoteHintShown(Prefs *p);

// The look switch key's latch (src/winp.cpp): a press keeps the moment it happened (SDL ticks), and a newly
// entered mission makes every press from before its entry stale, for example one on the frame that ended the
// mission before, which is only read once the next mission runs. A press after the entry counts, also on the
// new mission's first frame. A look switch's own reload is not a new mission: its entry keeps the presses.
// A fresh press waiting before the mission's start work has run (the entry message, the look hint, the tips and
// their cleanup: LookSwitch::MissionStarted) is not handed out yet: it stays latched and is acted on in the first
// frame after that work, so a switch never turns the start into a reload and the start never cancels a compare.
struct LookKeyLatch
{
    int press = 0;          // 0 none, 1 F10, 2 Shift+F10
    uint32_t at = 0;        // when it happened
    uint32_t from = 0;      // the current mission's entry
    bool fromSet = false;
    bool started = true;    // the current mission's start work has run

    void Key(int p, uint32_t t);
    void MissionEntered(uint32_t t, bool lookReload);
    void MissionStarted() { started = true; }
    int Take(bool *stale = nullptr);   // the press (0 none, stale, or kept for after the start), cleared unless kept
};

// The look reload marker: armed before each reload attempt of a look switch, taken by the reloaded mission's
// start, cleared when no attempt loaded or the mission ended, so it never stands for an unrelated mission.
struct ReloadMark
{
    bool armed = false;

    void Arm() { armed = true; }
    void Clear() { armed = false; }
    bool Take();
};

// One mission's hint: due from the mission start, counted (NoteHintShown) the first time it is really on screen, then
// shown for kHintMs; a hint that found no room on the playfield for kHintWaitMs is dropped for this mission without
// being counted, so it does not use up one of its kHintMaxShows.
const uint32_t kHintMs = 12000;      // on screen for up to 12 s
const uint32_t kHintWaitMs = 30000;  // waiting for room at most this long after the mission start
struct HintRun
{
    bool due = false;      // this mission (drawn or waiting)
    bool drawn = false;    // on screen at least once
    uint32_t t0 = 0;       // the mission start, then its first frame on screen
};
enum HintStep { HINT_KEEP = 0, HINT_COUNT, HINT_HIDE, HINT_GIVEUP };
void HintStart(HintRun *r, uint32_t now);
HintStep HintOnDraw(HintRun *r, bool drawn, uint32_t now);   // HINT_COUNT on its first frame on screen
HintStep HintOnFrame(HintRun *r, uint32_t now);              // HINT_HIDE after its time, HINT_GIVEUP never on screen

// The after-win tip ("Press F10 in any mission to see the battle in the other look"): one line on the
// debriefing of a won single-player mission, once per profile, in either look, when the look can be
// switched at all (desktop, Reforge pack, F10 free), never in a harness / scripted run. Whether a profile
// has seen it lives in that profile's own folder (SAVE/<profile>/wintip.txt): a deleted profile takes it
// along, and a new profile with the same name sees the tip again.
struct WinTipContext
{
    bool won = false;          // a single-player mission was won (the debriefing follows it)
    bool desktop = false;      // not the Quest, not in VR
    bool packPresent = false;  // the Reforge pack is installed
    bool netGame = false;      // multiplayer
    bool harness = false;      // a test harness or scripted run (env dev aids)
    bool keyFree = false;      // F10 is the look key (not bound to something else)
    bool forced = false;       // UA_WIN_TIP=1: a test may preview it (shown, never recorded)
};
bool WinTipDue(bool seenByProfile, const WinTipContext &c);
bool WinTipRecord(const WinTipContext &c);              // record it for the profile once it was drawn
const char *WinTipFileName();                           // "wintip.txt" (in the profile folder)
std::string WinTipFileText();                           // what the file holds
bool WinTipFileSeen(const std::string &text);           // the file says the tip was shown

// "mov:win.mpg", "DATA/MOV/Win.MPG" -> "win" (lower case, no folder, no extension).
std::string MovieKey(const std::string &path);
bool Seen(const Prefs &p, const std::string &key);
bool MarkSeen(Prefs *p, const std::string &key);         // true = newly added

// ------------------------------------------------------------------ compare screenshot
// left / right: top-down RGB (3 bytes per pixel, rows w * 3 bytes), both w x h.
// out: (2w + gap) x h RGB, left frame | dark gap | right frame, each frame labelled in its
// lower left corner (small block letters on a dark box). Returns false for bad sizes.
bool ComposeSideBySide(const uint8_t *left, const uint8_t *right, int w, int h,
                       const std::string &leftLabel, const std::string &rightLabel,
                       std::vector<uint8_t> *out, int *ow, int *oh);
int CompareGap(int h);              // the dark gap between the frames (px)
int LabelScale(int h);              // the label's pixel size for a frame h high
// draws txt in the built-in 5x7 block font (A-Z, 0-9, space and . : - / | + ( ) ; other
// characters are skipped) on a dark box at x, y (top left of the box), clipped to the image.
void DrawLabel(uint8_t *img, int w, int h, int x, int y, const std::string &txt, int scale);
int LabelWidth(const std::string &txt, int scale);       // the box's width
int LabelHeight(int scale);                              // the box's height

// ------------------------------------------------------------------ frame read-back
// A GL read-back is bottom-up, rows srcStride bytes apart (>= w * 3; GL pads rows to its
// pack alignment). dst gets w * h * 3 top-down tightly packed RGB. False for bad sizes.
bool FlipRows(const uint8_t *src, int w, int h, size_t srcStride, std::vector<uint8_t> *dst);

// ------------------------------------------------------------------ the look snapshot
// The look switch reloads the mission from a snapshot: the game's own save text (written by
// SaveLookSnapshot, ending "; look-snapshot-end <level>") plus a sidecar with what the 1998 save
// format does not keep (missiles in flight, buildings under construction, the host station's
// energy-reload reading). Normal save files never contain any of this.
bool SnapshotTextValid(const std::string &saveText, int level); // complete, and of that level

struct ExtBuild
{
    int x = 0, y = 0, time = 0, endTime = 0, owner = 0, buildId = 0;
};
// Units are named by keys that survive the reload: "u<ident>" for a unit the save keeps (its ident comes
// back), "g<station ident>.<slot>" for a host station's own gun (the save regenerates those with new ids).
struct ExtMissile
{
    int weapon = 0;              // weapon proto id
    std::string launcher;        // key of the unit carrying it (= its emitter)
    int launcherOwner = 0, launcherType = 0; // checked after the reload: a mismatch is never bound
    int owner = 0;
    float pos[3] = {0, 0, 0};
    float dir[3] = {0, 0, 1};    // _fly_dir
    float speed = 0;             // _fly_dir_length
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    int energy = 0;
    int life = 0, drive = 0, delay = 0, flags = 0; // timers left, FLAG_MISL_COUNTDELAY / IGNOREBUILDS
    float startHeight = 0;
    int type = 0;                // live missile type (burnt out = MISL_BOMB, impacted = MISL_INTERNAL)
    float drag = 0, dragStatic = 0; // _airconst, _airconst_static (10 after burn-out)
    int tgtType = 0;             // BACT_TGT_TYPE_*
    std::string tgt = "-";       // unit target's key, "-" none
    int tgtOwner = 0, tgtBactType = 0;
    float tgtPos[3] = {0, 0, 0};
    float tgtDir[3] = {0, 0, 0}; // _target_dir (heading; used while unguided)
};
const int kNeverFired = -1000000;
// a unit's weapon timing, relative to its own clock (which restarts at 0 on a load)
struct ExtUnit
{
    std::string key;
    int owner = 0, type = 0;
    int weaponAge = -1000000;    // clock - _weapon_time; kNeverFired = never fired (_weapon_time 0)
    int mgunAge = 0;             // clock - _mgun_time
    int salve = 0;               // _salve_counter
    int gunFire = 0;             // guns: _gunFireCount (fire time left)
    int gunDownAge = 0;          // guns: clock - _gunDownTime
};
struct ExtRobo
{
    int ident = 0;
    int reloadPS = 0;            // _roboEnergyReloadPS (HUD energy line; recomputed every 250 ms of play)
};
struct Ext
{
    int level = 0;
    std::vector<ExtBuild> builds;
    std::vector<ExtMissile> missiles;
    std::vector<ExtRobo> robos;
    std::vector<ExtUnit> units;
};
std::string SerializeExt(const Ext &e);                 // ends with "end <level>"
bool ParseExt(const std::string &text, Ext *out);       // false unless complete (end line matches)

// World state for the round-trip check (before the snapshot vs after the reload).
struct StateUnit
{
    std::string key;
    int owner = 0, status = 0, energy = 0;
    float pos[3] = {0, 0, 0};
    ExtUnit timing;              // weapon / machine gun / salvo / gun timers
};
struct WorldState
{
    std::vector<StateUnit> units;       // any order
    std::vector<ExtMissile> missiles;   // any order; every field above is compared
    std::vector<ExtBuild> builds;       // any order
    std::vector<int> cellOwners;        // map order
};
// "" = the same within tol (positions; the save keeps 2 decimals), else the first difference.
// Wrecks (status 2) compare energy as "<= 0" (the 1998 loader resets a wreck's energy to -10000).
std::string CompareStates(const WorldState &before, const WorldState &after, float tol);
std::string DescribeMissile(const ExtMissile &m);       // one line, every compared field
std::string DescribeTiming(const ExtUnit &u);

// ------------------------------------------------------------------ compare screenshot folder
// Linux: XDG_PICTURES_DIR from user-dirs.dirs text ("$HOME/Pictures" form), "" when absent.
std::string PicturesFromUserDirs(const std::string &userDirsText, const std::string &home);

// A folder + file name for one message line of at most max bytes: whole when it fits, else the folder
// shortened in its middle ("..."), the file name always whole (UTF-8 never cut inside a character).
std::string ShortPath(const std::string &dir, const std::string &sep, const std::string &file, size_t max);

// ------------------------------------------------------------------ Cinema
struct LevelMovies
{
    std::string movie, win, lose;   // "movie", "win_movie", "lose_movie" (empty = none)
};
LevelMovies ParseLevelMovies(const std::string &ldfText);

enum Kind
{
    KIND_INTRO = 0,     // world.ini game_intro (every start of the game)
    KIND_INTRO2,        // world.ini user_intro (if a game has one)
    KIND_BRIEFING,      // a level's "movie" (the training missions' videos)
    KIND_CONTACT,       // world.ini <faction>_intro: first contact with a faction
    KIND_WIN,           // a level's win_movie / world.ini win_extro: the victory ending
    KIND_LOSE,          // a level's lose_movie / world.ini lose_extro: the defeat ending
};

struct Sources
{
    std::string intro, intro2, winExtro, loseExtro;
    std::string contact[8];          // by owner (2 Sulgogar, 3 Mykonian, 4 Taerkasten, 5 Black Sect, 6 Ghorkov)
    struct Level
    {
        int id = 0;
        LevelMovies m;
        bool completed = false;      // the current profile has won it
    };
    std::vector<Level> levels;
};

struct Entry
{
    int kind = KIND_INTRO;
    int owner = 0;                  // KIND_CONTACT: the faction (owner id)
    int level = 0;                  // KIND_BRIEFING / WIN / LOSE: the level it belongs to (0 = world.ini)
    std::string file;               // as the game names it ("mov:intro.mpg")
    std::string key;                // MovieKey(file)
    bool unlocked = true;
};

// 1998 had no cinema: every video the game shows unasked (intro, briefings, first contacts)
// is there from the start; an ending only once the player has reached it (watched it, or
// won the level that plays it). Order: intro(s), briefings (by file name), first contacts
// (Sulgogar, Mykonian, Taerkasten, Black Sect, Ghorkov), victory, defeat. A file listed twice
// shows once (the first place wins).
std::vector<Entry> BuildCinema(const Sources &src, const Prefs &prefs);

// A mission kept across a restart (ENV/look_resume.txt beside the snapshot): whose it is, which level, and how the
// mission was started, so the new start ends it by the same rules: a practice replay of a won mission never changes
// campaign progress; a mission started from its won end state keeps its replay question row.
struct ResumeInfo
{
    std::string user;
    int level = 0;
    bool practice = false;      // NC_STACK_ypaworld::_practiceReplay
    bool wonState = false;      // _wonStateLoaded
    bool offerReplay = false;   // _offerReplayChoice
};
std::string SerializeResume(const ResumeInfo &r);
bool ParseResume(const std::string &text, ResumeInfo *r);   // false: not a usable record (no user / level)

}

#endif
