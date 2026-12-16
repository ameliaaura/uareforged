#ifndef NEWCOMER_LOGIC_H_INCLUDED
#define NEWCOMER_LOGIC_H_INCLUDED

// "New to Urban Assault?": the title card that takes a new player straight to Training Mission 1, and the
// beginner tip cards in the training missions and the first real mission. The parts that need no engine,
// no SDL and no game data (unit tested: tests/newcomer_logic_test.cpp). The engine side is src/newcomer.h.
//
//   Store        SAVE/<profile>/tips.txt: tips on/off, the cards this profile has seen, the title card's state.
//                A file of its own (0.8.5 and older rewrite user.txt without lines they do not know), so a
//                deleted profile takes it along and a copied profile keeps it.
//   Newcomer     who gets any of this: a profile with no progress when it is first seen (never a returning
//                player with won missions or saves), never multiplayer, never VR / the Quest.
//   NextCard     which card is due now, from the mission's state (what the player has done, what happened).

#include <stdint.h>
#include <string>

namespace NewcomerLogic
{

// The cards, in the order they are usually met. Each is shown at most once per profile.
enum Card
{
    CARD_NONE = -1,
    CARD_HOST = 0,     // mission start: this is your Host Station; lose it = lose the mission
    CARD_CREATE,       // nothing created for a while: how to create a squad
    CARD_CREATE_LIST,  // the create list opened: pick a vehicle, click in the world
    CARD_JUMP,         // the first squad is there: jump into a vehicle
    CARD_DRIVE,        // first time in a vehicle: fire key, back to the Host Station
    CARD_MAP,          // squads out and the map never opened: open it
    CARD_MAP_ORDER,    // the map opened: drag-select, click a target
    CARD_SQUADS,       // two squads or more: the Squadron Manager
    CARD_ATTACK,       // first time under attack
    CARD_ENERGY,       // energy low, or Training 3: power stations and sectors give energy
    CARD_SECTOR,       // first sector conquered
    CARD_ENEMY_HS,     // the enemy Host Station was found
    CARD_GATE,         // the Transporter Gate opened: beam the Host Station in to win
    CARD_COUNT
};

const char *CardKey(int card);           // "host", "create", ... (tips.txt); "" for a bad id
int CardFromKey(const std::string &key); // CARD_NONE when unknown

// ------------------------------------------------------------------ SAVE/<profile>/tips.txt
struct Store
{
    bool present = false;       // the file was there (read) or has been made for this profile
    bool tipsOn = true;         // "tips = on|off" (Options: Beginner tips)
    bool titleDismissed = false;// "title = dismissed": NO THANKS on the title card (title Help brings it back)
    bool titleDone = false;     // "title = done": Training Mission 1 was won (the card has done its job)
    uint32_t seen = 0;          // bit per Card: "seen = host,create,..."
    bool coopSeen = false;      // the co-op card was shown ("coop" in the seen list)
    bool lookSeen = false;      // the look card was shown, or the player switched the look first ("look")
};

void Parse(const std::string &text, Store *out);   // unknown lines / keys ignored, bad values = defaults
std::string Serialize(const Store &s);
inline bool Seen(const Store &s, int card) { return card >= 0 && card < CARD_COUNT && (s.seen >> card) & 1u; }
bool MarkSeen(Store *s, int card);                  // true = newly marked
void ResetTips(Store *s);                           // Options > Reset tips: all cards again, tips on (the title card as it was)
void AdoptFromOptions(Store *s);                    // Options on a profile without tips.txt: cards yes, title card never
int SeenCount(const Store &s);

// ------------------------------------------------------------------ who gets it
// the levels: Training Mission 1 (25), Training Mission 2 (26), Training Mission 3 "Hyde Park" (1) and the first
// real missions its gate leads to (2 "Virgin Steel", 3 "Skull Alley")
const int kTraining1 = 25;
const int kTraining2 = 26;
const int kTraining3 = 1;
bool TipsLevel(int levelId);

struct Facts
{
    bool desktop = true;        // not the Quest, not in VR
    bool netGame = false;       // multiplayer
    bool hasProgress = false;   // the profile has won missions, statistics, play time or mission saves
    bool otherProfileProgress = false; // another profile in SAVE has mission saves (a returning player's new profile)
    bool newPlayerStart = false; // the launcher's first setup and no saved graphics settings (GfxSettings::NewPlayerStart):
                                 // a new player, even though the game package's own profile comes with progress
    bool training1Won = false;  // Training Mission 1 is completed in this profile
    bool scripted = false;      // a test harness / scripted run (env dev aids): never theirs unless forced
};

// A profile seen without a tips.txt: a newcomer on a new player's first start, or when neither it nor another
// profile has progress (the file is then made, tips on); a returning player's profile gets no file and none of this
// (until Options turns tips on).
bool NewProfileIsNewcomer(const Facts &f);
// The title card: a newcomer profile, not dismissed, Training Mission 1 not won yet, desktop, not scripted.
bool TitleCardDue(const Store &s, const Facts &f);
// Help on the title brings the card back for a newcomer profile that said NO THANKS (until Training 1 is won).
bool HelpBringsBack(const Store &s, const Facts &f);
// Tips in this mission: tips on, a tips level, single player, desktop.
bool TipsActive(const Store &s, const Facts &f, int levelId);
// The co-op card (the first shared mission of this profile): tips on, desktop, not scripted, not seen yet. Any level:
// what it says is about playing together, not about the mission.
bool CoopCardDue(const Store &s, const Facts &f, bool sharedMission);
const uint32_t kCoopDelayMs = 3000;     // the co-op card: this long after the start
const uint32_t kCoopShowMs = 45000;     // ... stays this long unless its key closes it (it has five lines to read)
// The look card (the game's two looks, 1998 and Reforged, and how to switch them): once per profile, a few minutes into a
// single-player mission that is not a Training Mission (their lesson cards have the screen there): tips on, desktop
// (never VR or the Quest), not multiplayer or co-op, not scripted, and only where the look switch works (the Reforge pack,
// not a skirmish: switchAvailable). Not seen yet: a player who switched the look before it came never gets it.
bool TrainingLevel(int levelId);
bool LookCardDue(const Store &s, const Facts &f, int levelId, bool switchAvailable);
const uint32_t kLookDelayMs = 240000;   // four minutes of mission time (a pause does not count)
const uint32_t kLookShowMs = 15000;     // ... on screen this long unless a key or click lets it go (after kGraceMs)
// The co-op card's close key: the first of `candidates` that no binding uses (0 = none free)
int FreeKey(const int *candidates, int count, const int *bound, int boundCount);

// ------------------------------------------------------------------ when a card is due
// What the mission looks like now. Times in milliseconds since the first playable frame.
struct State
{
    int levelId = 0;
    uint32_t now = 0;
    bool createListOpen = false;    // the create (vehicle / building) list of the bottom bar is open
    bool createListEverOpened = false;
    int squads = 0;                 // the player's squads (not counting the Host Station's own guns)
    uint32_t firstSquadAt = 0;      // when the first squad appeared (0 = none yet)
    bool inVehicle = false;         // the player drives / flies a unit (not the Host Station)
    bool everInVehicle = false;
    bool mapOpen = false;
    bool mapEverOpened = false;
    bool attacked = false;          // the game said "enemy near station" / "request support" (this mission)
    bool energyLow = false;         // "host energy critical", or "not enough energy" when creating (this mission)
    bool sectorTaken = false;       // the game said "sector conquered" (this mission)
    bool enemyHsFound = false;      // the game said "found enemy station" (this mission)
    bool gateOpen = false;          // the game said "transporter gate opened" or "beam gate full" (this mission)
    bool blocked = false;           // a menu, a question, a compare screenshot or the F10 look tip is up: wait
};

const uint32_t kHostDelayMs = 4000;     // the host card: this long after the start (the briefing voice ends first)
const uint32_t kIdleCreateMs = 30000;   // nothing created for this long: the create card
const uint32_t kJumpDelayMs = 2500;     // the jump card: this long after the first squad appeared
const uint32_t kMapDelayMs = 45000;     // squads out this long and the map never opened: the map card
const uint32_t kTraining2MapMs = 8000;  // Training Mission 2 is about the map: its card comes early
const uint32_t kTraining3EnergyMs = 20000; // Training Mission 3 is about power stations
const uint32_t kShowMs = 12000;         // a card stays this long unless dismissed or done
const uint32_t kGraceMs = 1500;         // keys / clicks in the first moment do not dismiss it (it was not read)
const uint32_t kGapMs = 3000;           // between two cards

// The card due now (CARD_NONE = none): urgent ones (attack, gate) first, then in the order of the enum. A card
// is never due when it was seen, when its job is already done (e.g. the jump card once the player drove a
// vehicle), or while the state is blocked.
int NextCard(const Store &s, const State &st);
// the same with the first squad's steps running (stepsReplace): the cards the step line does instead are passed over
// before the ranking (never chosen and thrown away, which would hold back every later card)
int NextCard(const Store &s, const State &st, bool stepsReplace);
// The shown card's job is done (it goes at once): e.g. the create card once the create list is open.
bool CardDone(int card, const State &st);

// ------------------------------------------------------------------ the first squad, step by step
// Training Missions 1 and 2, the Reforged look, tips on: instead of the create cards (which go after a while or at any
// key) one line says the step the player is on, and stays until that step is really done: "Create a squad: <key>",
// then (the create list open) "Choose a vehicle in the list" / "Place it on clear ground near your Host Station", then
// "Squad created" for a moment. Closing the list without a squad brings the first step back. Only the line's own key
// hides it (for this mission). It starts once the Host Station card is over; a player who already has a squad by then
// never sees it. The steps read the same state as the cards (the create list, the squads): no new game state.
enum Step { STEP_NONE = 0, STEP_CREATE, STEP_PLACE, STEP_DONE };
const uint32_t kStepDoneMs = 4000;      // "Squad created" stays this long
struct StepState
{
    bool started = false;    // the steps began (the Host Station card is over)
    bool dismissed = false;  // its key hid it (this mission)
    bool finished = false;   // the first squad came (or was there before the steps began)
    uint32_t doneAt = 0;     // when it came (STEP_DONE until kStepDoneMs later)
};
// the step to show now (STEP_NONE: none); hostCardOver: the Host Station card was shown and has gone
int FirstSquadStep(StepState *ss, const State &st, bool hostCardOver);
// while the steps run in a mission, the two create cards are never shown there (nor marked seen)
inline bool StepsReplace(int card) { return card == CARD_CREATE || card == CARD_CREATE_LIST; }
// the step line holds the card place from its start until it is done (its "Squad created" moment included) or hidden
// with its key: no other card takes the place meanwhile but the urgent ones (an attack, a gate), and the line comes back
// after those
inline bool StepHoldsPlace(const StepState &ss, const State &st)
{
    return ss.started && !ss.dismissed && !(ss.finished && st.now - ss.doneAt >= kStepDoneMs);
}
inline bool UrgentCard(int card) { return card == CARD_ATTACK || card == CARD_GATE; }

}

#endif
