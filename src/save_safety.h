#ifndef SAVE_SAFETY_H_INCLUDED
#define SAVE_SAFETY_H_INCLUDED

#include <cstdint>
#include <list>
#include <functional>
#include <string>

// Keeping the player's progress safe. No game headers, so tests/save_safety_test.cpp
// can build it on its own.
//
// - Saves are built in memory and replace the file on disk in one step (WriteSaveEx).
//   A save that cannot be finished never touches the old file.
// - The game notes every failed save so the menu and the mission can say so on
//   screen (Notice*), instead of failing silently.
// - A won mission played again: the finished map plus a choice (ReplayMode); a replay
//   from the start is a practice run that never changes campaign progress (EndRules).
namespace SaveSafety
{
// ---- writing a save ----
enum WriteStage
{
    WS_OK = 0,              // replaced in one step (temp file + rename)
    WS_EMPTY,               // refused: an empty save
    WS_TARGET_READONLY,     // the existing file is read-only: left alone
    WS_TEMP_FAILED,         // the temp file could not be created (folder not writable ...)
    WS_WRITE,               // writing the temp file failed (full disk ...)
    WS_SYNC,                // flushing / syncing the temp file failed
    WS_RENAME,              // putting it in place failed (file in use ...)
    WS_VERIFY,              // the synced temp file did not read back as written: not put in place
};
struct WriteResult
{
    WriteStage stage = WS_OK;
    int err = 0;            // errno (GetLastError for the Windows rename) of the failing step
    bool Ok() const { return stage == WS_OK; }
};
const char *StageName(WriteStage s);

// Replace the file at `path` with `data` in one step: a sibling temp file is written
// (checked), flushed, synced, given the old file's permissions and renamed over it; on
// Mac/Linux the folder is synced after. An empty `data`, a read-only existing file and
// every create / write / sync / rename error remove the temp file and leave the old
// file exactly as it was. There is no other way: a folder that refuses new files cannot
// be saved to (the game says so).
WriteResult WriteSaveEx(const std::string &path, const std::string &data);
// privateFile: the new file is readable and writable by its owner only (0600 on Mac/Linux, set on the temp file before
// any data is written, also when an existing file is replaced). Windows: no change (the folder's inherited ACL).
WriteResult WriteSaveEx(const std::string &path, const std::string &data, bool privateFile);
// verify: called with the synced, closed temp file's path before it is put in place; false keeps the old file as it
// was (the temp file is removed, stage WS_VERIFY)
WriteResult WriteSaveEx(const std::string &path, const std::string &data, bool privateFile,
                        const std::function<bool(const std::string &tmpPath)> &verify);
inline bool WriteSave(const std::string &path, const std::string &data) { return WriteSaveEx(path, data).Ok(); }

// tests only: make the next WriteSaveEx fail at these steps (bits; TF_NONE clears)
enum TestFault { TF_NONE = 0, TF_TEMP_FAIL = 1, TF_SHORT_WRITE = 2, TF_SYNC = 4, TF_RENAME = 8 };
void SetTestFault(int faults);

// What a text-mode ("w") write puts on disk: on Windows every "\n" becomes "\r\n"
// (the saves were always written that way there); elsewhere the text is unchanged.
std::string TextModeBytes(const std::string &text, bool windows);

// Split saved text into lines the way the profile parser reads a file: each line
// keeps its '\n'; a last line without one is kept as it is.
std::list<std::string> SplitLines(const std::string &text);

// Does a file name end with a save extension (.sgm .rst .fin .def, any case)? Leftover
// temp files ("0.sgm.tmpXXXX") do not (Save As copies only real save files).
bool IsSaveFileName(const std::string &name);

// ---- deleting one save the player chose to delete ----
// May the file at diskPath be deleted as the save called `name`? Only a plain file (not a folder, a link or anything
// else) whose own name is `name` (letter case aside, as the game's file layer matches names). Nothing is deleted here:
// the caller deletes exactly that one file, and only on RC_OK.
enum RemoveCheck
{
    RC_OK = 0,
    RC_MISSING,      // nothing there
    RC_NOT_FILE,     // a folder, a link or something else: never deleted
    RC_OTHER_NAME,   // the path does not end in `name`: never deleted
};
RemoveCheck CheckRemovable(const std::string &diskPath, const std::string &name);
const char *RemoveCheckName(RemoveCheck c);
// Deletes one save with `remove` (true = deleted); `afterRemoved` runs only then, after it. What depends on the file
// being gone (such as no longer offering it as the chosen save) stays as it is when the delete fails.
bool RemoveThen(const std::function<bool()> &remove, const std::function<void()> &afterRemoved);

// The delete key on a save of a list: the first press asks, a second separate press on the same save deletes it, any
// other key gives up the question. A held key's auto-repeat is not a press: it neither deletes nor gives up.
// asked = the save asked about (0 = none); level = the selected save (0 = none that can be deleted);
// deleteKey = Delete, Backspace or the controller's X this frame; repeat = that key is an auto-repeat;
// otherKey = any other key or button this frame.
enum DeleteKeyStep { DK_NONE = 0, DK_ASK, DK_DELETE, DK_GIVE_UP };
DeleteKeyStep DeleteKey(int asked, int level, bool deleteKey, bool repeat, bool otherKey);

// ---- on-screen notice after a failed save ----
static const uint32_t kNoticeMs = 10000;   // how long the notice stays up
void NoteFailure(const std::string &what, uint32_t nowMs);
// the step the last failed write stopped at (WriteStage, -1 = not a file write), for the
// notice's wording: disk full / file in use / folder or file not writable
void SetLastFailStage(int stage);
int LastFailStage();
enum NoticeReason { REASON_NOT_WRITABLE, REASON_DISK_FULL, REASON_IN_USE };
NoticeReason ReasonFor(int stage, int err);
bool NoticeActive(uint32_t nowMs);
int FailureCount();                        // since start (tests, logs)
void ResetNotice();                        // tests
// Quit when the profile could not be saved: the menu stays and says so; a second Quit
// within kNoticeMs leaves without saving.
void ArmQuitRetry(uint32_t nowMs);
bool QuitRetryPending(uint32_t nowMs);

// ---- replaying a won mission ----
// A won mission played again (its won end state <lvl>.fin exists):
// REPLAY_ASK (default): the player lands in the finished map, exactly as in 1998, and is
//   asked right away: "Replay from the start" or "Stay on the finished map" (in-mission
//   menu page; the main page keeps a REPLAY FROM START row while staying).
// REPLAY_FRESH: always start it fresh (UA_REPLAY_WON=fresh).
// REPLAY_1998: exactly the 1998 behaviour, no question (UA_REPLAY_WON=1998; also the
//   Quest and desktop VR sessions).
enum ReplayMode { REPLAY_FRESH = 0, REPLAY_1998 = 1, REPLAY_ASK = 2 };
ReplayMode ReplayModeFrom(const char *env);    // "fresh", "1998", anything else = ask
// The mode for these settings: UA_REPLAY_WON wins; an autostart test run (UA_AUTOSTART_LEVEL) without
// UA_WON_CHOICE plays a won mission as 1998 (nobody is there to answer); otherwise ask (players).
ReplayMode TestRunReplayMode(const char *replayWon, const char *autostartLevel, const char *wonChoice);
ReplayMode CurrentReplayMode();                // TestRunReplayMode of the environment, read once
// Should starting this level load its won end state (<lvl>.fin)?
bool LoadWonState(bool levelCompleted, bool finExists, ReplayMode mode);
// Offer the replay choice (question page + menu row) in a mission started from its won state?
bool OfferReplayChoice(bool wonStateLoaded, ReplayMode mode);
// A won mission built fresh (from the question, the menu row or UA_REPLAY_WON=fresh) is a
// practice replay.
bool IsPracticeReplay(bool levelCompleted, bool builtFreshByChoice);

// What happens to campaign progress when a mission ends. A practice replay always goes
// back to the state before it started (tech upgrades, beam energy, score and play time,
// contact flags, buddies), whether it was won, lost or left; it does not write the profile
// on a win, keeps the won end state (.fin) of the real win, and adds no score. Anything
// else is the 1998 rule (restore on abort / loss and for a network game).
struct MissionEnd
{
    bool restorePreMission = false;
    bool saveProfile = false;
    bool writeWonState = false;
    bool countScore = true;
};
MissionEnd EndRules(bool practice, bool won, bool aborted, bool restoreFlag);

// A cell of a saved game's building map. Its number must name a building of the table, with one exception: an
// unowned cell on the map's border, which never gets a building and can never be captured. The 1998 data of
// levels 44 and 54 has 255 there, and their saves carry it: those saves are good. An unowned cell inside the map
// can be captured later, so a bad number there would end up in the next save next to an owner: it stays refused.
bool BuildingCellOk(int building, int owner, bool onBorder, int buildingCount);
}

#endif
