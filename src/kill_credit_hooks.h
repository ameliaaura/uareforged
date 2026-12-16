#ifndef UA_KILL_CREDIT_HOOKS_H
#define UA_KILL_CREDIT_HOOKS_H

// 2026-12-03: adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (see src/kill_credit.h).
//
// The engine's side of the kill tally (src/kill_credit.h) and of the shared debriefing (src/coop_report.h); defined in
// src/kill_credit_engine.cpp. Every hook does nothing unless this machine is the HOST of a shared-station session
// (yw->NetIsShared() and not a guest); in single player, Skirmish and versus the tally stays empty and the debriefing
// draws exactly as before.
//
// Where the credit comes from (the host's own damage and death path, nothing a guest reports):
//   - a projectile: its origin is fixed when the launcher fires it (src/ypabact.cpp LaunchMissile -> ShotOrigin, kept
//     on the missile), and handed to the damage call of its hit (src/ypamissile.cpp: ShotScope);
//   - the machine gun's per-victim damage and the rock sled's blast: the shooter at the hit (ShotScope with the
//     origin of that moment);
//   - any other damage call (ModifyEnergy with a unit): that unit at the hit;
//   - the death (ModifyEnergy's lethal branch: LethalScope) carries that origin to the history's kill record
//     (src/yw_game.cpp HistoryAktKill -> OnDeath); a unit dying in its own station's death (src/yparobo.cpp Die:
//     CascadeScope) is nobody's; a death reaching the history any other way is never credited.

#include <array>
#include <cstdint>
#include <vector>

#include "kill_credit.h"
#include "types.h"

namespace Common { class BlocksStream; }
class NC_STACK_ypaworld;
class NC_STACK_ypabact;
typedef std::vector<uint8_t> CmdStream;   // (as src/system/gfx.h)
struct TBriefengScreen;

namespace CoopReport { class ReplayCursor; }

namespace KillCredit
{
// a mission is being loaded (src/yw_game.cpp LevelCommonLoader, where the history is cleared): the reports and the
// tally of the mission before are released, a new tally starts
void LevelReset();
// each simulated frame (src/yw_game.cpp BuildingConstructUpdate): a shared session's host takes its end time and
// the roster (who is in the session); nothing elsewhere
void Frame(NC_STACK_ypaworld *yw);
// the origin of a shot leaving / hitting from `shooter` now (W_NONE when no shared session is hosted here)
Origin ShotOrigin(const NC_STACK_ypabact *shooter, uint8_t kind);

// around the one damage call of a shot on `target`: that call's lethal branch uses this origin
class ShotScope
{
public:
    ShotScope(const Origin &o, const NC_STACK_ypabact *target);
    ~ShotScope();
    Origin origin;
    const NC_STACK_ypabact *target;
    ShotScope *prev;
};

// around a lethal damage call's death (src/ypabact.cpp ModifyEnergy): the credit of victim's death
class LethalScope
{
public:
    LethalScope(NC_STACK_ypabact *victim, const NC_STACK_ypabact *by);
    ~LethalScope();
    Origin origin;
    const NC_STACK_ypabact *victim;
    LethalScope *prev;
    bool on;
};

// a station's death taking its units with it (src/yparobo.cpp Die), between these two: those deaths are nobody's
void CascadeBegin();
void CascadeEnd();

// a unit of a side died (src/yw_game.cpp HistoryAktKill, before its kill record is written)
void OnDeath(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim);

#ifdef UA_TEST_HOOKS
// the staged kills of UA_KILL_STAGE (called by Frame)
void TestFrame(NC_STACK_ypaworld *yw);
#endif
}

// the debriefing's side (src/yw_brif.cpp, debriefing functions only; src/yw_funcs.cpp FreeDebrief)
namespace CoopDebrief
{
static const int kShowRows = 4;          // players drawn one per line; everyone past them on one "other players" line
static const int kMaxUpgradeRows = 12;   // upgrade lines of a shared report's replay drawn at most
// every debriefing frame, before it draws (starts, applies or waits for the shared report)
void Update(NC_STACK_ypaworld *yw, TBriefengScreen *brf);
// the replay starts over / replayed one more history kill record
void ReplayReset();
void ReplayKill();
// a shared report is shown in this debriefing
bool Shown();
// the shown report's history and its cursor (the replay reads it, once, a bounded amount per frame), nullptr = the
// engine's own replay of this machine's history. The engine's history itself is never replaced: the profile's score
// is counted from it after the debriefing.
CoopReport::ReplayCursor *Cursor();
const uint8_t *CursorHistory();
// the upgrade lines a shared replay may add (-1: no limit, this machine's own replay)
int UpgradeLimit();
// the owner's switch (kHideLegacyKillsColumn in src/kill_credit_engine.cpp): hide the 1998 "Kills/Player" column
bool HideLegacyColumn();
// the playing time to show at the replay's end: the host's end time (true), else the engine's own
bool PlayTime(TBriefengScreen *brf, uint32_t *ms);
// the co-op block under the score table: its own heading, a line per player (kills, losses), the team's line and the
// replay's state; nothing without a shared report or a wait for one. rows: the text rows left in the panel under its
// leading blank line; the awards take only what is left after the table and are shown in turns when they do not all fit
// (src/coop_awards.h PageAt). The rc-093 lines (table, diagnostics, difficulty) are always drawn.
static const float kPanelTextBottom = 0.92f;   // the debriefing panel's text area ends here (a share of the screen height)
void DrawBlock(NC_STACK_ypaworld *yw, TBriefengScreen *brf, CmdStream *in, int width, int rows);
// the final stats to show at the replay's end: true = the report's (the host's), else leave them as they are
bool FinalStats(std::array<World::TPlayerStatus, 8> *stats);
// the player leaves the debriefing: true = not yet, a guest that took the END still waits for the host's totals (up to
// CoopReport::Wait::kWaitMs of real time); the debriefing closes by itself once they show or the wait is over
bool HoldClose(NC_STACK_ypaworld *yw);
// the deferred leave is due now (taken once; the shell runs it as the player's Esc)
bool TakeCloseDue();
// the debriefing was freed (src/yw_funcs.cpp FreeDebrief): its report and key are released
void Closed();
}

#endif
