#ifndef UA_PAUSE_MENU_H
#define UA_PAUSE_MENU_H

// The desktop in-mission menu ("Paused") main page: which rows show, top to bottom
// (no engine, unit tested: tests/pause_menu_test.cpp).
//
// Row ids are the menu's button ids (yw_game_ui.cpp): 8 Exit Mission, 9 Save, 10 Load,
// 11 Restart, 12 Continue, 13 Controller Settings, 14 switch look, 15 side-by-side
// screenshot, 16 look tip, 17 keep this look, 18 Send Feedback (src/report_box.h), 19 Settings (the live settings
// page, src/live_settings.h), replayId = Play Again from
// the Start.
// Ids never change (clicks and hotkeys stay as they were); only the order and which rows
// show do. A row that is off (offBits bit id - 8) is left out instead of drawn blank, so
// the list has no gaps.

#include <stdint.h>
#include <vector>

namespace PauseMenu
{

enum
{
    ID_EXIT = 8, ID_SAVE = 9, ID_LOAD = 10, ID_RESTART = 11, ID_CONTINUE = 12,
    ID_CONTROLLER = 13, ID_LOOK = 14, ID_COMPARE = 15, ID_TIP = 16, ID_KEEP = 17, ID_FEEDBACK = 18,
    ID_SETTINGS = 19
};

// mainRows: the rows this build has (ids 8 .. 8 + mainRows - 1); replay: the Play Again row
// (replayId) is offered. classicOrder: the 1998 order with every row kept (blank when off),
// as the Quest's flat menu has it.
std::vector<int> Order(uint32_t offBits, int mainRows, bool replay, int replayId, bool classicOrder);

}

#endif
