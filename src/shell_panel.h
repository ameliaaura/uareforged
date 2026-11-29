#ifndef SHELL_PANEL_H_INCLUDED
#define SHELL_PANEL_H_INCLUDED

#include <string>

class NC_STACK_ypaworld;
class GuiList;

// A list page drawn over a shell page (STICK AND THROTTLE and CONTROLLER BUTTONS over Input; the
// same layout as CINEMA over the title menu): no window title bar (on shell screens the title-bar
// font is a placeholder picture the 1998 game never draws there, a solid red strip), the page's name
// in a box of its own right above the list, and a message box right under it padded with blank rows,
// so that the three boxes are one closed panel from kTop to kBottom of the screen height. The page
// under it is neither drawn nor given input while the panel is open.
namespace ShellPanel
{
static const float kTop = 0.18f;
static const float kBottom = 0.905f;

// list rows that fit between the name box and a message box of `msgRows` rows inside the band
int ShownRows(NC_STACK_ypaworld *yw, int msgRows, int maxRows, int minRows = 4);
// put the list under the name box at kTop; returns the blank rows the message box needs to reach kBottom
int Place(NC_STACK_ypaworld *yw, GuiList &list, int msgRows);
// the name box above the list
void DrawTitle(NC_STACK_ypaworld *yw, GuiList &list, const std::string &title);
// the message box under the list: two rows (colour: 0 normal, 1 caption, 2 error) then `pad` blank rows
void DrawMessages(NC_STACK_ypaworld *yw, GuiList &list, const std::string &l1, int c1, const std::string &l2, int c2, int pad);
}

#endif
