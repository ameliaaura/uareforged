#ifndef UA_COOP_DIFFICULTY_GAME_H
#define UA_COOP_DIFFICULTY_GAME_H

// The engine side of a co-op campaign's difficulty and player scaling and of the enemy's memory and line of fire
// (rules: src/coop_difficulty.h). Only in a shared-station session (src/net_shared.h), and only on its host, which
// simulates every enemy: a guest never computes enemy strength or behaviour; its difficulty is the one shown. Solo,
// Skirmish and versus never reach any of it (every hook returns at once without a shared session).
//
// The host's choice lives in the session (each new session starts from the host's last lobby choices, kept in its
// profile: src/coop_prefs.h) and travels in the campaign manifest (src/coop_manifest.h) that every guest holds before
// READY and that a friend joining a running mission gets in its join. It is taken for a mission at its start and fixed
// until its end: neither the host's lobby rows (only in the lobby) nor any later or repeated manifest changes a running
// mission. A mission's own choice is written to no file.

#include <cstdint>
#include <string>

#include "coop_difficulty.h"
#include "vectors.h"

class NC_STACK_ypaworld;
class NC_STACK_ypabact;
class NC_STACK_yparobo;

namespace CoopDifficultyGame
{

// ---- the session -------------------------------------------------------------------------------------------------
void SessionReset();                               // a new shared session (or none): the host's last lobby choices
CoopDifficulty::Options HostOptions();             // the host's choice (what its manifest carries)
// the host's choice on the lobby's row: false (nothing changes) during a mission, for an unknown level or when it
// stays the same
bool HostSet(int level, const char *why);
// the host's enemy scaling by players (a saved co-op game's own, src/coop_save_net.h): false outside the lobby or unchanged
bool HostSetScaling(bool on, const char *why);
// what this computer shows: the mission's while one runs, else the host's choice (host) or the held manifest's (guest)
CoopDifficulty::Options Shown();
bool ShownKnown();                                 // false: a guest that holds no manifest of the host's yet (nothing shown)
// "Hard" etc. in this computer's language; the map panel's line, which says both choices in words ("Difficulty:
// Normal. With 3 players the enemy sends forces a quarter larger.")
std::string LevelText(int level);
std::string PanelLine();
// the same line for any choice and player count (the debriefing's: the mission's choice, the players of its report);
// seatsSteady false (the players changed during the mission, src/coop_report.h SameSeatsThroughout) with scaling on:
// the setting alone ("More players, stronger enemy: On"), no figure that may never have applied
std::string Summary(const CoopDifficulty::Options &o, int seats, bool seatsSteady = true);
// the lobby's description of the shown choice for the seats there now: what the level does, then the enemy forces
std::string Description();
std::string ScalingText(bool on);   // On / Off
int LobbySeats();

// ---- a mission -----------------------------------------------------------------------------------------------------
// its start (src/shared_play.cpp MissionStart): the host takes its choice, a guest the held manifest's (display only)
void MissionStart(NC_STACK_ypaworld *yw);
void MissionStop(NC_STACK_ypaworld *yw);
bool InMission();
CoopDifficulty::Options Mission();

// ---- the host's enemy (each false / unchanged unless this is a shared session's host in a mission) -----------------
// a hostile AI station of this mission (not the players' station, not a friend's)
bool HostileAI(NC_STACK_ypaworld *yw, int owner);
// the player scale (thousandths) from the seats that play now
int Scale(NC_STACK_ypaworld *yw);
int SeatsPlaying();
// an enemy station's recharge on its own sector
float StationGain(NC_STACK_ypaworld *yw, int owner, float recharge);
// how much of a conquer / defence wait runs down this frame (which: 0 conquer, 1 defence)
int WaitStep(NC_STACK_ypaworld *yw, int owner, int frameMs, int *carry);
// force sizes at a new decision; `old` is what the commander computed. A defence sums its target squad's energy wide.
int DefenceForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, NC_STACK_ypabact *squad, int old, bool gunTarget);
int RoboForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int old);
int ConquerForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int old);

// a hit that took `damage` energy from `victim`, by `attacker` (the host's own energy change, after it was applied):
// a hostile unit remembers it and may turn to the attacker; a unit of the players' side that the players do not drive
// may too, at the players' engage threshold
void NoteHit(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim, NC_STACK_ypabact *attacker, int damage);

// A hostile station's defence against the group that hurts it most. Each attacker it remembers is resolved to the live
// unit and its squad as it is now (a regrouped attacker counts for its new squad, a dead one is dropped); a group that
// one of the station's own squads already fights is passed over. The answer is kept at most kGroupScanMs per station
// (`fresh`: scan now). Returns the score (300..499) and the group's command id, sector and whether it is next to the
// station (within two sectors); -1 for none.
struct Pick
{
    int score = -1;
    uint32_t cmd = 0;
    int cellX = 0, cellY = 0;
    bool adjacent = false;
};
Pick GroupDefence(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, bool (*defended)(NC_STACK_yparobo *, uint32_t), bool fresh);
// why `cmd` is no longer the station's group (test lines)
const char *WhyNot(NC_STACK_yparobo *robo, bool (*defended)(NC_STACK_yparobo *, uint32_t), uint32_t cmd);
// a station whose defence wait still runs looks again at most every 10 s (a look that finds nothing counts too)
bool ReopenDue(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int64_t last);
// the defence about to be sent against `cmd`, which came from the group choice: the group to send against now (the
// same when it still hurts the station and is still undefended, the best other one, or 0: none)
uint32_t GroupAtDispatch(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, bool (*defended)(NC_STACK_yparobo *, uint32_t), uint32_t cmd);

// A hostile unit's or gun's shot at a unit target, asked by LaunchMissile once the weapon is ready (rules:
// src/coop_difficulty.h "line of fire"): is this weapon judged at all (a straight-flying one, the computer's own aim),
// is one barrel blocked right ahead of its muzzle, and is the whole shot held now (*held: the barrels to skip; set to
// none when the shot fires anyway after the hold's limit)
bool ShotChecked(NC_STACK_ypaworld *yw, NC_STACK_ypabact *shooter, int weaponFlags);
bool BarrelBlocked(NC_STACK_ypaworld *yw, NC_STACK_ypabact *shooter, NC_STACK_ypabact *target, const vec3d &muzzle, const vec3d &dir);
bool HoldShot(NC_STACK_ypaworld *yw, NC_STACK_ypabact *shooter, uint32_t *held, int barrels);
// a projectile the computer's fight code launched (test lines: launches by weapon)
void NoteLaunch(NC_STACK_ypaworld *yw, NC_STACK_ypabact *shooter, int weapon);

// the host's network frame: test aids
void Frame(NC_STACK_ypaworld *yw);

// Test lines (test builds only; nothing in a release build): what the enemy sent, its dock produced, its group choices
void NoteForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int job, int energy, uint32_t targetSquad, bool sent);
void NoteDocked(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int energy);
void NoteGroup(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const char *what, uint32_t cmd, int score, uint32_t other = 0);
#ifdef UA_TEST_HOOKS
// test aid UA_DIFF_TEST "keep": the shared station takes no damage (true: this hit on it is not applied)
bool TestKeepStation(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim, int energy);
#endif

} // namespace CoopDifficultyGame

#endif
