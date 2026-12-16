#ifndef NEWCOMER_H_INCLUDED
#define NEWCOMER_H_INCLUDED

// "New to Urban Assault?" (desktop, single player; never multiplayer, VR or the Quest). Rules and the profile
// file: src/newcomer_logic.h.
//
//   Title card   a new player's profile (no progress when first seen) gets one box over the title menu:
//                "New to Urban Assault? Start here: ..." START HERE opens the campaign map and Training Mission 1's
//                briefing at once; NO THANKS hides it for good (title Help brings it back).
//                It comes again on each title visit until Training Mission 1 is won. A returning player (won
//                missions, statistics, play time or mission saves) never sees it; nothing is added for them.
//   Tip cards    one or two lines in the 1998 box, at the top of the screen clear of the Map / Squadron / Messages
//                windows, the message lines and the frame rate. Only in Training Missions 1-3 and the first real
//                missions, each card once per profile, when its moment comes (the create list opened, the first
//                squad, the first time in a vehicle, under attack, energy critical, the gate open, ...). It never
//                pauses the game and takes no input: it goes after a while, when its job is done, or at the next
//                key / click. Keys are the player's own bindings (and the controller's buttons when one is
//                connected and bound). Options > Beginner tips turns them off (nothing then runs in a mission);
//                Reset tips shows them all again.
//   Co-op card   the first shared co-op mission of a profile with tips on (desktop only; VR has no tip cards): one box
//                a few seconds in, on how playing together works, with the player's own keys. It never pauses the
//                game; it goes after kCoopShowMs or with its own close key (a letter no binding uses, the only input
//                it takes), once per profile; Reset tips brings it back.
// The cards read the game; they never change it (no game state is written, no input is taken from the game).
//
// Dev / test aids (inert unless set): UA_TIPS=record treats a scripted run as a player's (the title card and the
// cards run and are recorded in the profile), UA_TIPS=off turns all of it off; UA_NEWCOMER_ANSWER=start|no[:frames]
// answers the title card; UA_NEWCOMER_PLAY=<frames> starts the briefing's level after that many briefing frames;
// UA_TIPS_INPUT="m=<s>:key:<name>,m=<s>:click:<x>:<y>,..." pushes real SDL key presses / left clicks (window
// units) at mission seconds ("m=<s>:shot:<name>": a screenshot); UA_TIPS_SHOT=1 takes a screenshot of each moment; UA_TIPS_EVENT="m=<s>:<message id>,..." hands the cards a game message (only the
// cards see it: the game does not).

#include <string>

#include "newcomer_logic.h"

class NC_STACK_ypaworld;
class NC_STACK_ypabact;
struct TInputState;

namespace Newcomer
{
// ---- title (UserData::GameShellUiHandleInput)
bool TitleCardDue(NC_STACK_ypaworld *yw);            // the current profile gets the card now
void TitleCardShown(NC_STACK_ypaworld *yw);
void TitleCardAnswered(NC_STACK_ypaworld *yw, bool start); // NO THANKS = dismissed for good (until Help)
void HelpPressed(NC_STACK_ypaworld *yw);             // title Help: brings the card back for a newcomer profile
void NewPlayerLookChosen(NC_STACK_ypaworld *yw);    // the first-start look choice answered (records the new player)
// the keys question (src/keys_ask.h): the current profile's facts (progress, desktop, multiplayer, scripted run,
// Training 1 won), read without making or changing tips.txt; false: no profile, or not on this platform
bool ProfileFacts(NC_STACK_ypaworld *yw, NewcomerLogic::Facts *facts);
bool StartPending();                                 // START HERE: the campaign map is opening, the briefing follows
void ShellFrame(NC_STACK_ypaworld *yw);              // every shell frame: opens Training 1's briefing when due
int Training1();                                     // the level START HERE opens

// ---- Options (per profile, SAVE/<profile>/tips.txt)
bool TipsOn(NC_STACK_ypaworld *yw);
void SetTipsOn(NC_STACK_ypaworld *yw, bool on);
void ResetTips(NC_STACK_ypaworld *yw);

// ---- mission
void MissionStarted(NC_STACK_ypaworld *yw, bool reload); // first playable frame (reload = a look switch's reload)
void MissionEnded(NC_STACK_ypaworld *yw);
void LevelWon(NC_STACK_ypaworld *yw, int levelId);   // a won mission (Training 1: the title card is done)
void NoteEvent(NC_STACK_ypaworld *yw, int msgId, NC_STACK_ypabact *unit); // ypaworld_func159: the game's messages
void NoteNoEnergy(NC_STACK_ypaworld *yw);           // the create mode says "not enough energy" (the energy card)
void HandleInput(NC_STACK_ypaworld *yw, TInputState *inpt); // a fresh key / click dismisses the card (input kept)
void Frame(NC_STACK_ypaworld *yw, bool blocked);     // HUD draw: decide and draw (blocked = a menu / question is up)
bool Active();                                       // cards run in this mission

// ---- the end of Training 1 / 2 (Reforged look only; the 1998 look keeps the lesson's own end: a quiet wait, then
// "Exit tutorial mission?")
bool Assisted();                                     // the Reforged look on a desktop (not VR, not the Quest)
// res/lesson1.lua / lesson2.lua: the lesson's goal is met (no enemy Host Station left): at once the menu's question
// page "Training n complete." with what comes next, TRAINING n+1 / CAMPAIGN MAP / STAY AND PRACTISE (once per mission)
void LessonGoalMet(NC_STACK_ypaworld *yw);
bool LessonEndAsked();                               // that question was put in this mission: no "Exit tutorial mission?"
// a save of this lesson says the question was put before it was made (a comment line in the save: yw.cpp SaveGame):
// the mission it loads does not ask again (MissionStarted); only for that start
void LessonAskedInSave(NC_STACK_ypaworld *yw);
// the level whose briefing opens once the campaign map is back (TRAINING n+1 above; START HERE uses it for Training 1)
void QueueBriefing(int level);
// the campaign map's training cue (src/campaign_ui.h MapCueFrame): this desktop profile has not finished Training
// Mission 1 yet and has no saved progress (a returning player is not told)
bool Training1Cue(NC_STACK_ypaworld *yw);
int Training1Level();                                // the level that cue opens (Training Mission 1)

// test aid UA_TIPS_SHOT=1 (UA_SHOT_DIR): a screenshot a few frames after the title card / a card first shows / the
// briefing opens ("tips_<what>"); the frame loop asks once per finished frame (empty = none)
std::string PendingShot();
#ifdef UA_TEST_HOOKS
void RequestShotFor(const std::string &what);   // test builds: the same aid for another title box ("tips_<what>")
#endif
}

#endif
