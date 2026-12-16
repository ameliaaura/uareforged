#ifndef LOOK_SWITCH_H_INCLUDED
#define LOOK_SWITCH_H_INCLUDED

// The look switch (desktop, single player, Reforge pack installed): see the mission in the
// 1998 look or the Reforged look, and a compare screenshot of the same moment in both.
//
//   F10 (if the player has not bound it to anything), or Esc menu > LOOK: switches the look.
//   Shift+F10, or Esc menu > COMPARE SCREENSHOT: saves both looks of this moment side by side
//   ("1998 | Reforged") as SAVE's sibling ENV/SNAPS/compare_NNNN.png.
//   A short hint names the key at the first few mission starts in the Reforged look
//   (LookLogic::kHintMaxShows, then never); Esc menu > LOOK HINT turns it off for good.
//
// How it switches: the Reforge models and textures are loaded with the level (units, buildings and
// sectors hold pointers into the loaded set), so a look change reloads the mission from a snapshot taken
// a moment before (LookSnapshot below): the game's own save written in a snapshot mode that touches no
// profile file, plus a sidecar with what the 1998 save format drops (missiles in flight, buildings under
// construction, the HUD's energy-reload reading), both read back and checked before the running mission
// is torn down. Snapshots live in ENV/look_<pid>.sgm|.lex (not in the profile), stale ones are removed.
// The preset in force changes for this run only (GfxSettings::SetLookPeek), never saved. Cost: one level
// load per switch, two for a compare screenshot (both from the same snapshot; the mission holds still).
// Compare PNGs: Pictures/UA Reforged (ENV/SNAPS if that fails), written on a joinable worker thread.

// State that survives: SAVE/look.txt (UA_LOOK_FILE=<path> overrides; tests): hint on/off,
// how often it was shown, and the videos the player has watched (Cinema endings).

#include <string>
#include <vector>

class NC_STACK_ypaworld;
struct TInputState;

namespace LookLogic { struct Prefs; struct WorldState; }

namespace LookSwitch
{
enum Action { ACT_NONE = 0, ACT_TOGGLE, ACT_COMPARE, ACT_KEEP }; // ACT_KEEP: dev aid only (UA_LOOK_AT=<frame>:keep)

const LookLogic::Prefs &Prefs();         // loads SAVE/look.txt on first use
void SavePrefs();

bool Available(NC_STACK_ypaworld *yw);   // desktop flat, single player, Reforge pack, not the benchmark

// After-win tip (LookLogic::WinTipDue): decided when the debriefing of a won single-player mission
// starts (marked shown for that profile at once), drawn on the debriefing while it is up.
// UA_WIN_TIP=1 previews it in a scripted run (not recorded); UA_WIN_TIP=record = as a player (tests).
void DebriefStarted(NC_STACK_ypaworld *yw, bool won);
void DrawWinTip(NC_STACK_ypaworld *yw);
// A two-line 1998 box (e.g. "the browser could not be opened" + the address) with its top at logical y.
void DrawNoticeBox(NC_STACK_ypaworld *yw, const std::string &l1, const std::string &l2, int y);
void DebriefEnded();
bool KeyFree(NC_STACK_ypaworld *yw);     // F10 is not on one of the player's own key bindings
int PlayerPeek();                        // the look the player chose (GfxSettings peek), stable during a compare
bool ReforgedNow();                      // the look in force is not Original
std::string KeyName();                   // "F10" (the player's language)
std::string CompareKeyName();            // "SHIFT+F10"

// mission start (first playable frame). reload = the start is a look switch's reload.
void MissionStarted(NC_STACK_ypaworld *yw, bool reload);
// the next mission start is a look reload (no welcome message, no hint): set by LookReloadMission, read once
void NoteReload();
bool TakeReloadStart();
void ReloadFailed();                      // no reload attempt loaded: the mission is lost, the marker cleared
void MissionEntered();                    // LevelCommonLoader: presses of the look key from before no longer count
// in-mission keys (before the world sees them): F10 / Shift+F10, any key hides the hint
void HandleInput(NC_STACK_ypaworld *yw, TInputState *inpt);
void Request(Action a);                  // menu rows
// main loop, after every gameplay frame while the mission plays: runs a requested switch
// or the steps of a compare screenshot
void Frame(NC_STACK_ypaworld *yw);
bool HoldsMission();                     // a compare screenshot is being taken: the mission holds
void MissionEnded();                     // any end of the mission (won, lost, quit, restart, load): compare state cleared
// main loop, before it acts on a mission end: during a compare's temporary look the mission is first put back
// from the checkpoint (true = handled, the mission goes on in the player's look)
bool InterceptMissionExit(NC_STACK_ypaworld *yw);
void Shutdown();                         // app closing: waits for a compare PNG still being written
void Draw(NC_STACK_ypaworld *yw, bool menuOpen); // the hint
bool HintVisible();                      // the F10 hint is on screen (other tips wait for it)
// A tip card (src/newcomer.h): the hint's 1998 box with one or two rows (l2 empty = one), at the hint's place,
// kept clear of the Map / Squadron / Messages windows, the message lines and the frame rate; drawn once into the
// retained panel (GFX PanelShow) and shown as one quad. False = no clear place this frame (not drawn).
bool DrawTipCard(NC_STACK_ypaworld *yw, const std::string &l1, const std::string &l2);
// the same box with any number of lines (the co-op card)
bool DrawTipCardLines(NC_STACK_ypaworld *yw, const std::vector<std::string> &lines);
void TipCardGone();                       // the tip card on screen went (or the mission changed): the next one is placed afresh
// the first-start benchmark: one line on screen ("Tuning graphics for this computer ..."), Esc ends it at once
// (as leaving early: the left-early rules apply, GfxSettings::BenchLevelEnded)
void DrawBench(NC_STACK_ypaworld *yw);
void BenchInput(NC_STACK_ypaworld *yw, TInputState *inpt);
bool TakeBenchSkip();                    // main.cpp: Esc was pressed during the benchmark (once)

// Esc menu rows
std::string MenuLookLabel(NC_STACK_ypaworld *yw);
std::string MenuCompareLabel(NC_STACK_ypaworld *yw);
std::string MenuHintLabel();
void ToggleHint();
// KEEP THIS LOOK (Esc menu row 17, dev aid UA_LOOK_AT=<frame>:keep): the look on screen becomes the player's LOOK
// (GfxSettings::KeepLook, saved). KeepAvailable: the look switch works here and the look on screen is not the
// player's own. KeepFromMenu: true when the interface follows only after a restart (the caller asks RESTART NOW
// TO FINISH?); false when nothing more is needed (a short message says the look is saved).
bool KeepAvailable(NC_STACK_ypaworld *yw);
bool KeepFromMenu(NC_STACK_ypaworld *yw);
// RESTART NOW: keeps the mission (LookSnapshot::WriteResume), ends it and restarts the game (app_restart.h); the
// new start loads the mission again. If the mission cannot be kept, no restart: the change waits for the next start.
void RestartForLook(NC_STACK_ypaworld *yw);

// a video was played (any way): remembered for the Cinema's endings
void NoteMoviePlayed(const std::string &file);
}

namespace LookSnapshot
{
enum Result
{
    TARGET,     // reloaded in the look asked for
    RECOVERED,  // that look did not load; reloaded in the fallback look from the same snapshot
    NOCHANGE,   // no valid snapshot could be put on disk: nothing was torn down, the mission goes on as it was
    FAILED,     // neither look loaded: recovery checkpoint kept (RecoveryName), the mission ends as a failed Load does
};
bool Take(NC_STACK_ypaworld *yw);        // write + read back + check; false = nothing changed
bool Held();
Result Reload(NC_STACK_ypaworld *yw, int peek, int fallbackPeek); // from the held snapshot (kept)
void Drop();                             // delete the snapshot files and the checkpoint
void SetStep(const char *step);          // the step running ("toggle", "swap1", "swap2", "exit"): fault knob UA_LOOK_FAULT
const std::string &RecoveryName();       // after FAILED: where the recovery checkpoint was kept ("" = not written)
void Abandon(NC_STACK_ypaworld *yw);     // the checkpoint cannot be restored: keep a recovery copy, end as a failed Load
bool FaultKnob(const char *step);        // UA_LOOK_FAULT=<step> (regression runs only)
LookLogic::WorldState Collect(NC_STACK_ypaworld *yw); // the round-trip check's view of the world
// A mission kept across a restart (app_restart.h): ENV/look_resume.sgm|.lex|.txt (the snapshot + the profile name
// and level). WriteResume takes a snapshot and writes it there (checked). ResumePending: once per run, when the
// shell has a profile: a valid kept mission of that profile. LoadResume: loads it (the files are removed first,
// so a start that fails never loops) and applies the side file; false = not loaded.
bool WriteResume(NC_STACK_ypaworld *yw, const std::string &user);
bool ResumePending(const std::string &user);
bool LoadResume(NC_STACK_ypaworld *yw);
}

// main.cpp: after a reload, the loading time is not game time (input period, stats frame timer, input)
void LookReloadHousekeeping();

#endif
