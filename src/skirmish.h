#ifndef SKIRMISH_H_INCLUDED
#define SKIRMISH_H_INCLUDED

// SKIRMISH: a multiplayer map played offline as a solo game, the player's station and an optional computer-run
// allied station against computer-run enemy stations.
//
// A player starts one from the title's SKIRMISH page (src/skirmish_page.h), which hands a checked Config to Set and
// issues the normal start of the map; the same start as a campaign mission's, so everything after it is the game's
// own path. Only that start is a skirmish (Arm, then OnLevelLoad): a later load, replay or mission with the same level
// id is an ordinary one. Only the chosen stations are created, the player's first, each the faction's own host
// station with a quarter of the map's energy (as a network game gives); the computer stations get a default
// commander budget (the plan defines no difficulty presets yet). The player and the allies are allied
// (src/relations.h).
// The end (owner's rule): lost when the player's station is destroyed, won when every enemy station is gone. Both end
// the mission as "left" (no campaign progress, no debriefing, the profile's state from before the mission comes
// back); the title then shows the SKIRMISH page with the result (TakeResult). Leaving through the pause menu goes back
// to the page too. Saving, restart, the restart file and the look switch (F10, Shift+F10, keep this look, restart now)
// are off in a skirmish (the pause menu leaves those rows out); nothing of it is written to the profile's mission,
// restart or look files. If a chosen station cannot be created, the start is refused before the mission is set up
// and the title comes back.
//
// Test builds (UA_TEST_HOOKS) also have the switch the page's choices are checked by (skirmish_config.h), for
// unattended runs:
//   UA_SKIRMISH=<map>,me=<owner>,ally=<owner>[,<owner>],enemy=<owner>[,<owner>...][,<option>...]
//     e.g. UA_SKIRMISH=81,me=1,ally=6,enemy=3,4   (map 81 = levels:multi/L8181.ldf)
//     owners: 1 Resistance, 3 Mykonian, 4 Taerkast, 6 Ghorkov (the multiplayer maps' stations)
//   The value is checked before anything starts: a whole number in range for every field, known options given once,
//   every seat different, a multiplayer map with a station for every seat. A bad value is logged
//   ("[SKIRMISH] refused: ...") and the normal title menu stays. A good one starts the map at once (as
//   UA_AUTOSTART_LEVEL does).
//   options (test runs, game seconds 0..86400):
//     bot=1            the computer commander also plays the player's station (unattended runs)
//     status=<s>       a "[SKIRMISH] status" line every <s> game seconds (1..3600, default 60)
//     killenemies=<s>  every enemy station destroyed (as if by the ally): the win path
//     killme=<s>       the player's station destroyed (by an enemy): the loss path
//     berserk=<s>      from then on every squad of the player's side fights at full aggression
//     allymove=<s>     the player's squads ordered onto the ally station's sector (a move order on an ally sector)
//     allyorder=<s>    the player's first squad ordered against the ally station through the player's order path
//     killally=<s>     the ally station destroyed by the player's station (friendly fire: no sectors, no bonus)
//     failstation=<o>  that seat's station cannot be created: the start is refused (back to the title menu)
//   UA_SKIRMISH_THEN=<level> (test runs): an ordinary mission started after the skirmish in the same process.
//   UA_SKIRMISH_BEFORE=<level> (test runs): an ordinary mission started before the skirmish in the same process.
//   UA_TEST_DEFS_FAIL=1 (test runs): the start script cannot be read when a skirmish is taken down (the fatal path).
//   The same options work for a start from the page with UA_SKIRMISH_AIDS=<option>[,...] (skirmish_page.cpp).
// Lines (every build): "[SKIRMISH] start", "result won|lost|left"; test builds add "status" (stations, sectors,
// squads; targets, hits, kills, sector changes between the sides; the forbidden-event counters, all of which must
// stay 0) and "forbidden" (one line per such event, first 20).

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "skirmish_config.h"
#include "skirmish_setup.h"

class NC_STACK_ypaworld;
class NC_STACK_ypabact;
struct MapRobo;

namespace Skirmish
{
// ---- every build ----
void Set(const SkirmishConfig::Config &c);         // the next armed start is this skirmish (a checked Config)
bool HasSetup();                                   // a skirmish was set (this run)
const SkirmishConfig::Config &Setup();             // the last one set
void Arm();                                        // the start of Setup().map is being issued: its load is the skirmish
bool Active();                                     // this mission is the armed skirmish start
void OnLevelLoad(NC_STACK_ypaworld *yw, int levelId); // after Relations::Reset(), before the level file is read:
                                                   // activates only the armed start, and keeps the prototypes
bool KeepsCallsignFile();                          // a skirmish is being started or played: the callsign file is
                                                   // not written (yw_save.cpp)
bool DefinitionsPending();                         // a skirmish's level is (or was) loaded and not yet taken down
void ReloadDefinitions(NC_STACK_ypaworld *yw);     // DeleteLevel, the level's objects gone: every vehicle, weapon and
                                                   // building definition emptied and the game-start script read again
bool TakeDefinitionsFailed();                      // the last ReloadDefinitions could not read the start script: the
                                                   // tables are partial, the game must end without saving
void AfterMission(NC_STACK_ypaworld *yw);          // after the pre-mission copy is back (profile values on top of the
                                                   // definitions): the map and squad windows and the callsign as before
std::vector<MapRobo> Robos(const std::vector<MapRobo> &fromMap); // the stations to create, the player first
bool RefuseSave(const char *what);                 // true (with a log line) in a skirmish: no save / restart file
bool RefuseLook(const char *what);                 // true (with a log line) in a skirmish: the look switch is off
void StartFailed(const char *why);                 // the stations could not all be created: the start is refused
enum StartFailure { FAIL_NONE = 0, FAIL_STATIONS, FAIL_LOAD };
int TakeStartFailure();                            // the level start that just failed was a skirmish's: why (FAIL_LOAD:
                                                   // any other loader error; cleared by asking, the start disarmed)
void Frame(NC_STACK_ypaworld *yw);                 // every unpaused world update: the start line and the end rule
void MissionEnded(NC_STACK_ypaworld *yw);          // the mission is over, before its level is taken down: the result

// texts: the game's own faction name; the map window's title (a skirmish with an ally names it: "MAP  ALLY: GHORKOV")
std::string FactionName(int owner);
std::string FillName(const std::string &format, const std::string &name);   // the first %s of a text
std::string MapTitle(const std::string &base);

// the stations of each multiplayer map as the map scan read them (yw_funcs.cpp), for the page's defaults
void NoteMapStations(int levelId, const std::vector<MapRobo> &robos);
const std::vector<SkirmishSetup::Station> &MapStations(int levelId);

// the outcome of the last skirmish, for the page (taken once)
enum Outcome { OUT_NONE = 0, OUT_WON, OUT_LOST, OUT_LEFT };
struct Result
{
    int outcome = OUT_NONE;
    SkirmishConfig::Config cfg;
    uint32_t gameMs = 0;                 // mission time
    std::array<int, 8> destroyed{};      // units each owner destroyed
    std::array<int, 8> sectors{};        // sectors each owner took
    std::array<bool, 8> stationAlive{};  // at the end
};
bool TakeResult(Result *out);

#ifdef UA_TEST_HOOKS
// ---- test builds ----
// forbidden events: none may ever happen between allies
enum Forbidden
{
    F_MG_HIT,          // a computer-fired machine gun hit an allied unit
    F_FIGHT_DECISION,  // a unit decided to fight an allied unit or sector (any aggression)
    F_UNIT_TARGET,     // a unit took an allied unit as its target (AddAttacker)
    F_GUN_FIRE,        // a gun turret fired at an allied unit
    F_MISSILE_STEER,   // a homing missile steered at an allied unit
    F_ORDER_TARGET,    // a player order reached a squad with an allied unit as target
    F_STATION_REWARD,  // an allied station's death gave the killer sectors or a bonus
    F_ENEMY_REPORT,    // an allied station was reported as an enemy station
    F_COUNT
};
void NoteForbidden(Forbidden kind, const NC_STACK_ypabact *who, int otherOwner);

int MapToStart(NC_STACK_ypaworld *yw);             // the checked UA_SKIRMISH map to autostart (0 = none / refused, logged)
bool PlayerBot();                                  // bot=1 and a skirmish is running
void Update(NC_STACK_ypaworld *yw);                // once per world update: test aids and status lines
// a start from the page takes these test options (UA_SKIRMISH_AIDS), each checked as the switch checks it
void AddTestAids(SkirmishConfig::Config *c);

// counters (only while a skirmish runs): a unit picked another as its target; damage dealt; a sector changed hands;
// informational: an order or a weapon dropped an allied target
void NoteTarget(const NC_STACK_ypabact *attacker, const NC_STACK_ypabact *target);
void NoteDamage(const NC_STACK_ypabact *shooter, const NC_STACK_ypabact *victim, int energy, bool killed);
void NoteSector(int oldOwner, int newOwner);
// test builds: a digest of every field of the three definition tables (the co-op page's checks use it too)
std::string DefinitionsDigest(NC_STACK_ypaworld *yw);
void NoteDropped(const char *what);
#else
inline bool PlayerBot() { return false; }
#endif
}

#endif
