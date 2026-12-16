#ifndef REPORT_BOX_H_INCLUDED
#define REPORT_BOX_H_INCLUDED

// The in-game report box ("Send Feedback", desktop; the Quest keeps the browser form).
//
//   F12 (Input Settings: SEND FEEDBACK, rebindable) on any menu screen or in a mission, the Paused menu's
//   "Send Feedback" row, or Options > REPORT A BUG opens it. The player picks Bug / Confusing / Idea, writes
//   up to 2000 characters, keeps or unticks "Include a screenshot" (the game as it was when the box was
//   opened, never the box itself), reads "What is sent" (every field and value) and presses SEND.
//   It goes to the site's open feedback board (private moderation queue), on a background thread: one try,
//   12 s at most (offline fails at once); the box says sent (with the reference) or why not, keeps the text,
//   and offers Try again / Open the web form / Cancel. Nothing is sent unless the player presses SEND, and it
//   works with usage stats on or off (the stats' own reference rides along only while they are on).
//
// Single player: the mission waits while the box is open (yw_MenuHoldsMission). Multiplayer: the battle goes
// on; the player's vehicle gets no keys, clicks or mouse moves while the box is open.
// Closed, it costs nothing: no event filter until it is first opened (then one flag test per input event),
// no drawing, one comparison per frame.
// Wire format, fields and the privacy note: docs/report-box.md. Pure parts: src/report_logic.h.
// Test runs: UA_BOARD_URL=http://127.0.0.1:<port>/api/board/report (local only); UA_REPORT_AT=... (dev aid,
// see report_box.cpp).

#include <string>

class NC_STACK_ypaworld;
struct TInputState;

namespace ReportBox
{
constexpr int kFeedbackButton = 1260; // shared action on the network and mission results bars
// input.hotkey[47]: SEND FEEDBACK, default F12 (free in the 1998 input.def and in the WASD layout; no system shortcut on
// Windows or Linux, none on macOS with fn), given only where the profile being loaded binds neither this action nor F12
// to anything else (src/report_key.h; the player's own binding always wins). Rebindable; the menus name the bound key.
const int kHotkeyId = 47;

bool CanShow(NC_STACK_ypaworld *yw);
bool IsOpen();                 // open, or about to open (taking the screenshot)
bool HoldsMission();           // single player: the mission waits while it is open
// Main loop, every frame right after the input is read (menus, missions; not in VR): the key opens it; while
// open, the frame's input is the box's (cleared for the game).
void Frame(NC_STACK_ypaworld *yw, TInputState *in, bool menuScreen, bool mission);
// The Paused menu row (from = "menu": the menu closes first and the screenshot waits for a clean frame) and
// Options > REPORT A BUG (from = "options").
void Open(NC_STACK_ypaworld *yw, const char *from);
// Every finished frame (menus, missions, replays), last 2D before the frame ends.
void Draw(NC_STACK_ypaworld *yw);
// "Send Feedback (F12)": the row caption, the key named while it is bound
std::string MenuLabel(NC_STACK_ypaworld *yw);
std::string KeyName(NC_STACK_ypaworld *yw); // "" when unbound (or an earlier action has the same key)
// The game is closing or restarting: a send or status check still running is cancelled (waits up to 300 ms each).
void Shutdown();
// Save/Load "Save as" a new profile, after its profile file was saved: the name to credit and the reports list go along
// (owner-only files, read with the bounded reader).
// Returns what happened to each file, for the log ("fbreports.txt copied, fbname.txt none").
std::string CopyProfileFiles(const std::string &from, const std::string &to);
}

#endif // REPORT_BOX_H_INCLUDED
