#ifndef TEAMMATE_LINK_H_INCLUDED
#define TEAMMATE_LINK_H_INCLUDED

#include "relations.h"

// The allied computer station as a teammate. Everything here is inert unless an allied computer-run station exists
// (a solo game with an alliance, src/relations.h; today only the test-build skirmish). In every other mode no line is
// shown, no key is taken and nothing is spawned.
//
// 1. Narrated ally: at the commander's real decision points (which desire fired, its target, the force it sent, its
//    station's danger and energy) a short line goes into the message log and ticker, prefixed with the ally's
//    callsign ("Computer ally", or "Co-Commander" while the teammate link runs). Built only from those inputs;
//    at most one line per 6 s, the most important first.
// 2. Requests: ALLY: HELP ME "help me at my station", ALLY: ATTACK WITH ME "attack where I attack", ALLY: HOLD
//    "hold" (or the same words in the chat line); keys of Input Settings' key list, 6, 7, 8 by default
//    (src/ally_keys.h). The ally answers with a line; its own station under attack comes first.
// 3. In-mission chat line (only with the ally; never in a network game): ALLY: TALK (T by default) opens a one-line
//    box (Enter sends, Esc cancels; no game input fires while it is open and the mission holds). It goes to the
//    teammate link if one is connected, otherwise the ally answers the few requests above or says what it
//    understands. A key that a game action also has stays the game action's. The ally's lines name the keys bound
//    now.
// 4. Teammate link (test builds, POSIX; UA_MATE=1, helper command UA_MATE_CMD, its folder UA_MATE_DIR): the game starts
//    the helper as a child process and talks to it over its stdin/stdout, one JSON line each way, never waiting:
//    hello, a snapshot every 2 s of game time with only what the allied side can see, the player's chat lines;
//    back come decisions (checked again here, then run through the order queue for the allied station only) and
//    lines to show. If the helper is missing, slow, gone or talks nonsense, the commander plays on and the narrated
//    lines continue. On Windows the link reports "not available" (a stub).

class NC_STACK_ypaworld;
class NC_STACK_ypabact;
class NC_STACK_yparobo;
struct robo_loct1;
struct TInputState;

namespace Teammate
{
// the commander's decision points (yparobo.cpp); read only, nothing in the simulation changes
void NoteDutyImpl(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int duty, int cellId);
void NoteForceImpl(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const robo_loct1 *what, NC_STACK_ypabact *squad);
void NoteDangerImpl(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, bool underAttack);
void NoteDockImpl(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, NC_STACK_ypabact *unit);
inline void NoteDuty(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int duty, int cellId)
{
    if ( Relations::Any() )
        NoteDutyImpl(yw, robo, duty, cellId);
}
inline void NoteForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const robo_loct1 *what, NC_STACK_ypabact *squad)
{
    if ( Relations::Any() )
        NoteForceImpl(yw, robo, what, squad);
}
inline void NoteDanger(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, bool underAttack)
{
    if ( Relations::Any() )
        NoteDangerImpl(yw, robo, underAttack);
}

// a unit leaves the commander's dock with the target it was made for (yparobo.cpp)
inline void NoteDock(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, NC_STACK_ypabact *unit)
{
    if ( Relations::Any() )
        NoteDockImpl(yw, robo, unit);
}

// the frame's input, after the keyboard remapper (main.cpp, next to the Send Feedback box): T and the request keys
// when no game action has them; while the chat line is open the whole frame input is the line's
void InputFrame(NC_STACK_ypaworld *yw, TInputState *in, bool mission);
// the mission is being torn down (NC_STACK_ypaworld::DeleteLevel): chat closed, orders dropped, the link closed
void MissionEnd(NC_STACK_ypaworld *yw);
// once per world update, before the order queue runs (yw.cpp): the player's requests, a hold first of all
void BeforeOrders(NC_STACK_ypaworld *yw, bool hold);
// once per world update, before the units move (yw.cpp); hold = the mission is paused
void Frame(NC_STACK_ypaworld *yw, bool hold);
// the chat line, drawn with the in-mission message lines (yw_game_ui.cpp); nothing unless open
void DrawChat(NC_STACK_ypaworld *yw);
bool ChatOpen();
// the key ALLY: TALK really has now (0: unbound, or a game action has it); the co-op chat inside a mission opens with it
// too (src/coop_chat.h)
int16_t TalkKey(NC_STACK_ypaworld *yw);
// closes the link (the helper reads the end of its input and exits); idempotent
void Shutdown();
}

#endif
