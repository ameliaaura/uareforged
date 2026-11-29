#ifndef CINEMA_PAGE_H_INCLUDED
#define CINEMA_PAGE_H_INCLUDED

class NC_STACK_ypaworld;
struct TInputState;

// The CINEMA page (desktop title screen): watch the game's videos again. A 1998-style list
// window (the look of the CONTROLLER BUTTONS page). The list comes from the game's own data:
// world.ini's intro and first-contact videos and the level files' movie keywords (the
// training briefings, the victory and defeat endings); src/look_logic.h BuildCinema has the
// rules. 1998 had no such menu: everything the game shows unasked is there from the start,
// an ending once the player has reached it. Videos play through the game's own player (the
// Reforge pack's HD videos when installed and "Modernised Videos" is on, else the originals).
// Mouse, keyboard (arrows, Enter, Esc) and controller (D-pad, A, B).
namespace CinemaPage
{
void Open(NC_STACK_ypaworld *yw);
void Close(NC_STACK_ypaworld *yw);
bool IsOpen();
void Handle(NC_STACK_ypaworld *yw, TInputState *inpt); // takes all input while open
void Draw(NC_STACK_ypaworld *yw);
// dev aid UA_SHOW_CINEMA=1[,play=<row>]: opens the page at the title, plays a row (test runs)
void DevAid(NC_STACK_ypaworld *yw);
}

#endif
