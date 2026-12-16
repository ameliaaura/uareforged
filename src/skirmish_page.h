#ifndef SKIRMISH_PAGE_H_INCLUDED
#define SKIRMISH_PAGE_H_INCLUDED

class NC_STACK_ypaworld;
struct TInputState;

namespace Skirmish { struct Result; }

// The SKIRMISH page (title screen, src/skirmish.h): a 1998-style list panel like CINEMA's, over the title menu.
//   MAP            a multiplayer map with at least two stations: its name and size in sectors
//   YOUR FACTION   one of the map's station owners
//   <faction>      every other station on the map: ENEMY, COMPUTER ALLY (one for now) or NOT PLAYING
//   START          checks the choice (src/skirmish_setup.h: the test switch's own checks plus at least one enemy)
//                  and starts the map as a skirmish; a choice that cannot start says why and stays
//   BACK
// After a skirmish the page opens again by itself: with the result (VICTORY / DEFEAT, mission time, units destroyed
// and sectors taken per station) after a win or a loss, OK then shows the setup again; straight to the setup after
// leaving through the pause menu. The page keeps the last choice for the rest of the run.
// Mouse (click a row: change it forward / press it), keyboard (Up / Down choose a row, Left / Right change it, Enter
// changes forward or presses, Esc back) and controller (D-pad or stick, A, B).
// Test builds: UA_SKIRMISH_PAGE_MAP=<level id> picks that map when the page opens (scripted runs; the rest through
// UA_CLICK_ID's clicks and keys), UA_SKIRMISH_AIDS adds the switch's test options to the page's start (skirmish.h).
namespace SkirmishPage
{
void Open(NC_STACK_ypaworld *yw);
void OpenResult(NC_STACK_ypaworld *yw, const Skirmish::Result &r);  // the result first, then the setup
void OpenAfterMission(NC_STACK_ypaworld *yw);  // back on the title after a skirmish: its result, or the setup
void OpenFailed(NC_STACK_ypaworld *yw, bool stations); // the start failed (the stations could not be created, or
                                                        // the map could not be loaded): the setup, saying so
void Close(NC_STACK_ypaworld *yw);
bool IsOpen();
void Handle(NC_STACK_ypaworld *yw, TInputState *inpt); // takes all input while open
void Draw(NC_STACK_ypaworld *yw);
#ifdef UA_TEST_HOOKS
// test aid UA_SKIRMISH_SHOT=<frame>[:<name>][,...]: a screenshot (UA_SHOT_DIR) of that title frame (counted from the first
// title frame drawn, page or not; Input Settings frames count too), named <name> or sk-<frame>
void ShotAid(NC_STACK_ypaworld *yw);
#endif
}

#endif
