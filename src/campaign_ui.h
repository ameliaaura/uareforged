#ifndef UA_CAMPAIGN_UI_H
#define UA_CAMPAIGN_UI_H

#include <cstdint>

class NC_STACK_ypaworld;
class NC_STACK_button;
struct TInputState;

namespace CampaignUI
{
// Actual picture bounds, excluding the co-op controls. Pointer packets
// remain relative to the picture on clients with different UI settings.
struct View { int x, y, w, h; };
View Picture(NC_STACK_ypaworld *world);
int RegionAt(NC_STACK_ypaworld *world, TInputState *input);
void DrawButtons(NC_STACK_ypaworld *world, NC_STACK_button *buttons, bool title);
// The title's one highlighted button (the Reforged drawing): it moves only when the pointer moves onto a button (the
// buttons' click rectangles) or a button is pressed, stays when the pointer leaves the buttons, and starts on Continue
// (Single-Player when Continue is not shown). Enter acts on it. TitleFocusFrame runs once per frame with the title's
// input; live = the title is up with nothing over it. TitleFocus: its index in the title's buttons (-1: none).
void TitleFocusFrame(NC_STACK_ypaworld *world, NC_STACK_button *title, TInputState *input, bool live);
int TitleFocus(NC_STACK_ypaworld *world, NC_STACK_button *title);
bool TitleFocusShown();   // the title is drawn with its highlight (else the 1998 buttons: Enter stays Continue)
bool DrawMap(NC_STACK_ypaworld *world, const uint8_t (&status)[256], int hover, int selected, bool shared);
// The single-player campaign map's training cue (the Reforged drawing only; the 1998 map is untouched): for a profile
// that has not finished Training Mission 1 (on = Newcomer::Training1Cue), the tip's place shows "Play Training 1
// (Enter / A)" and "Choose a highlighted region for its briefing". The line acts on Enter (a fresh press), on the
// controller's A, and on a click by the shared pointer rule (src/menu_pointer.h). Clicks on the map's regions stay as they are. Returns the level to open (0: none).
int MapCueFrame(NC_STACK_ypaworld *world, TInputState *input, bool on, int level);
// The cue where the painted map is not drawn (the Reforged look at the 1x interface: the 1998 map drawing): its lines in
// the tip's place. Returns false (and draws nothing) when it is not wanted there: the 1998 look's map stays as it was.
bool DrawClassicCue(NC_STACK_ypaworld *world);
}
#endif
