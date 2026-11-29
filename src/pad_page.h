#ifndef PAD_PAGE_H_INCLUDED
#define PAD_PAGE_H_INCLUDED

#include <string>

class NC_STACK_ypaworld;
struct TInputState;

// The CONTROLLER BUTTONS page (desktop): one row per action (src/pad_remap.h) with its
// button; choose a row and press a pad button to bind it (a button another action uses
// swaps), "Reset to defaults", "Back". Opened from Options > Input and from the
// in-mission menu's CONTROLLER SETTINGS page; a 1998-style list window (the look of the
// Input page's key list). Works with the mouse, the keyboard (arrows, Enter, Esc,
// Backspace = clear) and the controller itself (D-pad / left stick, A choose, B back).
// Changes apply at once; when the page closes, a changed binding set is patched into
// the profile (yw_PatchInputProfile: only the input lines, atomic, no write without
// a change).
namespace PadPage
{
void Open(NC_STACK_ypaworld *yw, bool inMission);
void Close(NC_STACK_ypaworld *yw);
bool IsOpen();
// Handles the page's input and then clears the input state, so nothing behind the page
// (the Input page, the in-mission menu, the mission) sees it.
void Handle(NC_STACK_ypaworld *yw, TInputState *inpt);
void Draw(NC_STACK_ypaworld *yw);
// The controller choices (src/pad_remap.h), shared with the in-mission controller settings: the
// rows' captions and their next step (applied at once; logged). NextPreset returns true when it
// left a CUSTOM set (kept aside).
std::string PresetLabel();
std::string NoseLabel();
std::string SideLabel();
bool NextPreset(const char *how);
void NextNose(const char *how);
void NextSide(const char *how);
#ifndef __ANDROID__
// an action's caption (src/pad_remap.h): the 1998 key list's (player's language) where it has one
std::string ActionTitle(NC_STACK_ypaworld *yw, int action);
#endif
}

#endif
