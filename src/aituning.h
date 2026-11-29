#ifndef AITUNING_H
#define AITUNING_H

// Data-driven commander tuning ("ai-tuning.txt") + the classic/influence
// commander toggle.
//
// The 1998 AI's magic numbers — desire weights, the desire-delay formula, the
// build reserve and price surcharge, aggression-threshold semantics, morale
// hysteresis and the unit-brain cadences — were welded into ypabact.cpp and
// yparobo.cpp. This module lifts them into one struct of tunables that can be
// overridden by a plain text file read from the engine CWD at mission start (the CWD
// is the game-data directory, same as every other data file the engine reads).
//
// Contract:
//  - Which commander a mission gets is decided at every mission start (new
//    mission, saved game, multiplayer) by Decide() below:
//      multiplayer           -> built-in values, CLASSIC (every machine the same,
//                               whatever a player's switch or file says)
//      tuning file present   -> the file wins: values overridden per key, the
//                               commander INFLUENCE unless it says
//                               "commander = classic"
//      no file, switch 1998  -> built-in values, CLASSIC: bit-identical to a
//                               build without this module (the default)
//      no file, Smarter      -> built-in values, INFLUENCE (what a file with
//                               only "commander = influence" gives)
//    Float-context constants are stored as double with the exact original
//    literals so the arithmetic stays identical.
//  - The file is read again at every mission start, so an edit applies at the
//    next mission without a restart.
//  - The switch (Options: Enemy commanders) is saved in the player's profile
//    (user.txt, "enemy_commander = 1998|smarter"); older versions skip the line.
//  - UA_AI_TUNING=<path> overrides the file location (testing aid, so smokes
//    never have to write into the player's game-data directory).
//  - UA_AI_DEBUG=1 -> dump every effective value at load and log commander
//    decisions to stderr, "[UA_AI] ..." (same pattern as UA_JOY_DEBUG).
//
// Nothing of the commander itself is ever persisted: saved games are
// untouched, so a game saved under one commander loads under the other (the
// enemy simply plans with the commander in force from then on).

#include <istream>
#include <string>
#include <vector>

namespace AITune
{

enum ECommanderMode
{
    COMMANDER_CLASSIC   = 0, // verbatim 1998 target selection
    COMMANDER_INFLUENCE = 1, // influence-map-modulated target selection
};

struct Values
{
    // ---- Commander mode (see ECommanderMode). Absent file => CLASSIC. ----
    int CommanderMode = COMMANDER_CLASSIC;

    // ---- Commander economy (yparobo.cpp AllocForce) ----
    double ReserveFraction = 0.2;  // :2382 — untouchable fraction of robo energy_max
    double PriceSurcharge  = 0.05; // :2375 — +5% of total fielded energy per unit price
    double DelayScale      = 1.0;  // multiplies timeline*(100-budget)/100 (all 8 desires)

    // ---- Force sizing (yparobo.cpp buildConquer/buildDefense/buildRobo/buildReconnoitre) ----
    int ForceConquerFloor = 15000;  // :2598
    int ForceConquerMin   = 20000;  // :2667
    int ForceDefenseFloor = 15000;  // :2709
    int ForceDefenseCap   = 40000;  // :2758
    int ForceRoboFloor    = 120000; // :2624 :2725 :2842
    int ForceReconEnergy  = 10;     // :2907

    // ---- Aggression handed to commander-built squads ----
    int AggrConquer     = 60; // buildConquer :2677
    int AggrConquerPowerStation = 49; // buildConquer :2675 — capture quietly, just under engage threshold
    int AggrDefense     = 60; // buildDefense :2765, buildRobo :2849
    int AggrRecon       = 25; // buildReconnoitre :2908/:2921
    int AggrNewUnit     = 60; // AllocForce :2506 — freshly beamed vehicle default

    // ---- Aggression threshold semantics (ypabact.cpp; UI steps of 25 untouched) ----
    int AggrKeepPrimary        = 25;  // TargetAssess :6253/:6364 — keep fighting the ordered target
    int AggrEngageSecondary    = 50;  // AI_layer2 :1166, TargetAssess :6247 — pick up threats on its own
    int AggrOpportunistCapture = 75;  // AI_layer2 :1185 (==), TargetAssess :6356 — grab sectors passed over
    int AggrBerserk            = 100; // TargetAssess :6263/:6381 (>=), GetFightMotivation :5810 (==)

    // ---- Morale hysteresis (ypabact.cpp GetFightMotivation) ----
    double MoraleFightRatio = 0.2; // :5841 — own/enemy energy ratio to fight
    double MoraleRallyRatio = 0.5; // :5837 — ratio to rally once fleeing

    // ---- Unit-brain cadences, ms (ypabact.cpp) ----
    int CadenceLayer1Ms     = 250; // :965  — lifecycle/order relay tick
    int CadenceLayer2Ms     = 250; // :1091 — target-acquisition tick
    int CadenceThreatScanMs = 500; // :1131 — sector threat scan

    // ---- Desire scorer weights (yparobo.cpp yparobo_func70__sub6__sub*) ----
    // Conquer (sub4 :3780)
    double DesireConquerBase        = 1000.0; // score = base/distance
    int    DesireConquerSelf        = 1500;   // own-cell distance<=0 case
    int    DesireConquerPurposeFlat = 20;     // special-purpose sector flat score
    int    DesireConquerGateBonus   = 40;     // beam gate
    int    DesireConquerPowerBonus  = 50;     // power station
    int    DesireConquerAdjFriendly = 3;      // per adjacent own sector
    int    DesireConquerEnemyRobo   = 100;    // per enemy host station sighted
    int    DesireConquerEnemyUnit   = 5;      // per enemy unit sighted
    // Defense (sub5 :3986 + sub_4F4C6C :3968)
    int    DesireDefenseStationThreat  = 500;   // enemy within 2 sectors of the station
    double DesireDefenseBase           = 100.0; // squad score = base/distance (2*base at 0)
    double DesireDefenseTerritoryBonus = 100.0; // squad inside our territory
    // Radar (sub0 :3616, gate :4417)
    double DesireRadarUnseenNeighbor = 10.0; // per fogged neighbor sector
    int    DesireRadarCoverageDiv    = 64;   // build while unseen/div > own radars
    // Recon (sub1 :3661)
    double DesireReconUnseenNeighbor = 5.0;  // per fogged neighbor sector
    // Power (sub3 :3726)
    double DesirePowerAdjacentFactor = 0.7;  // penalty if a power station is adjacent
    double DesirePowerUnitPenalty    = 5.0;  // per unit loitering in the build sector
    // Safety/flak (sub2 :3684)
    double DesireSafetyAdjBuilding   = 5.0;  // per adjacent own special-purpose sector

    // ---- Influence map (only active with CommanderMode == INFLUENCE) ----
    int    InfluenceTickMs        = 500;   // rebuild cadence, the strategic tick
    double InfluenceSpread        = 0.4;   // neighbor bleed in the blur pass
    double InfluenceThreatDecay   = 0.95;  // threat memory per tick (~14 s half-life)
    double InfluenceThreatNorm    = 10000.0; // energy scale: threat/(threat+K) -> [0,1)
    double InfluenceConquerWeight = 40.0;  // conquer-score shift per unit of net advantage [-1..1]
    double InfluenceDefenseWeight = 100.0; // defense-score bonus per unit of normalized threat [0..1)
};

// The one live instance every consumer reads.
extern Values g;

// UA_AI_DEBUG=1 in the environment (cached after first call).
bool Debug();

// "[UA_AI] " printf to stderr; no-op unless Debug().
void Log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

// ---- The player's switch (Options: Enemy commanders) ----
enum EChoice
{
    CHOICE_1998    = 0, // the 1998 commander (default)
    CHOICE_SMARTER = 1, // the influence commander with the built-in values
};
void SetChoice(int choice);
int  Choice();
// profile value <-> text ("1998" / "smarter"); anything else reads as 1998
const char *ChoiceKey(int choice);
int  ChoiceFromKey(const std::string &key);

// ---- Where the values of a mission come from ----
enum ESource
{
    SOURCE_1998    = 0, // built-in values, classic commander
    SOURCE_SMARTER = 1, // built-in values, influence commander
    SOURCE_FILE    = 2, // the tuning file
    SOURCE_NET     = 3, // multiplayer: built-in values, classic commander
};
// The precedence rule (see the contract above). Pure, for the unit test.
ESource Decide(bool fileExists, bool netGame, int choice);

// The tuning file's path: UA_AI_TUNING, else ./ai-tuning.txt (the engine's
// working directory is the game-data folder).
std::string FilePath();
// Where "Use the switch instead" moves it: ai-tuning.off.txt next to it
// (ai-tuning.off-2.txt, -3, ... when that name is taken; never overwrites).
std::string OffPath(const std::string &path);
bool FileExists(const std::string &path);

// Parse tuning text into v (unknown keys, bad values and lines without '='
// warn on stderr and are skipped; values that would break the game are put
// back in range, see Sanitize). Sets v.CommanderMode to INFLUENCE first,
// as the file's presence opts in. Returns the number of warnings.
int ParseText(std::istream &in, Values &v, const std::string &name);
// Every value (and the commander) the same.
bool Equal(const Values &a, const Values &b);
// Put values the game cannot work with back in range (division by zero,
// not-a-number, endless growth). Returns how many were changed.
int Sanitize(Values &v, const std::string &name);

// Read the tuning file (if any) at start-up; logs when Debug().
void Load();

// Every mission start (LevelCommonLoader): decide and set g; one log line
// "commander: ..." says which. Returns the source.
ESource Apply(bool netGame);

// ---- "Edit tuning file" (Options) ----
// The text of a fresh tuning file when the shipped example is missing: every
// key with its built-in value and a comment.
std::string DefaultsText();
// Places the shipped ai-tuning.example.txt may be, relative to the engine
// program's folder (macOS app, Windows install folder, Linux AppImage, a
// build folder).
std::vector<std::string> ExampleCandidates(const std::string &baseDir);
enum EEnsure
{
    ENSURE_EXISTED       = 0, // the file was there already
    ENSURE_RESTORED      = 1, // ai-tuning.off.txt renamed back (the player's own edits)
    ENSURE_FROM_EXAMPLE  = 2, // copied from the shipped example
    ENSURE_FROM_DEFAULTS = 3, // the example was missing: written from DefaultsText()
    ENSURE_FAILED        = 4, // could not be written
};
EEnsure EnsureFile(const std::string &path, const std::vector<std::string> &exampleCandidates);
// "Use the switch instead": rename the file to OffPath(). Returns the new
// path, "" when it could not be renamed (the file stays as it was).
std::string TurnOff(const std::string &path);
// file:// address of an absolute path (macOS opens files by address).
std::string FileUrl(const std::string &absPath);

// The desire-delay formula, one home instead of eight copy-pastes:
// classic delay = timeScale * (100 - budget) / 100, then scaled.
inline int DesireDelay(int timeScale, int budget)
{
    return (int)( g.DelayScale * ( timeScale * (100 - budget) / 100 ) );
}

}

#endif
