#ifndef LIVE_SETTINGS_H_INCLUDED
#define LIVE_SETTINGS_H_INCLUDED

// The in-mission menu's Settings page: settings that apply at once, changed during a mission without going
// back to the title. The main page ("Paused" / "Game Menu") has one Settings row; it opens this page, which
// lists the rows below and BACK. A click (mouse, or the controller's pointer) on a row steps its value and
// applies it at once through the same routines as Options OK, with the same storage (display.txt; NUCLEUS.INI
// is never written). Esc / the controller's B go back to the main page, not to the mission.
//
// Header only, no game or SDL headers (tests/live_settings_test.cpp). The engine side is in yw_game_ui.cpp.
// More live settings: add a Row value, list it in Rows() and give it a caption and a click there.
//
// Desktop flat builds only: the Quest app and the desktop VR build have their own pause panel.

#include <string>
#include <vector>
#include <cstdio>

#include "background_mode.h"
#include "frame_limit.h"
#include "screen_sync.h"

#if UA_BACKGROUND_ROW || UA_SYNC_ROW || UA_FPSLIMIT_ROW
#define UA_LIVE_SETTINGS 1
#else
#define UA_LIVE_SETTINGS 0
#endif

namespace LiveSettings
{
enum Row { ROW_BACKGROUND = 0, ROW_SYNC, ROW_FPSLIMIT, ROW_BACK };

// the page's rows, top to bottom: the settings this build has, then BACK
inline std::vector<int> Rows(bool background, bool sync, bool fpsLimit)
{
    std::vector<int> r;
    if ( background )
        r.push_back(ROW_BACKGROUND);
    if ( sync )
        r.push_back(ROW_SYNC);
    if ( fpsLimit )
        r.push_back(ROW_FPSLIMIT);
    r.push_back(ROW_BACK);
    return r;
}

inline std::vector<int> BuildRows()
{
    return Rows(UA_BACKGROUND_ROW != 0, UA_SYNC_ROW != 0, UA_FPSLIMIT_ROW != 0);
}

// "CAPTION: STATE", as the Options rows show them
inline std::string Caption(const std::string &caption, const std::string &state)
{
    return caption + ": " + state;
}

// the FRAME RATE LIMIT state: the two named values from the catalogue, any other number as itself
inline std::string FpsState(int v, const std::string &screen, const std::string &unlimited)
{
    v = FrameLimit::Normalize(v);
    if ( v == FrameLimit::SCREEN )
        return screen;
    if ( v == FrameLimit::UNLIMITED )
        return unlimited;
    char b[16];
    std::snprintf(b, sizeof(b), "%d", v);
    return b;
}

// SCREEN SYNC: one click asks for the other state (the row shows what is in effect); -1 = nothing to ask
inline int SyncClickRequest(int inEffect, int setting)
{
    const bool shown = ScreenSync::RowOn(inEffect);
    return ScreenSync::OkRequest(shown, !shown, setting);
}

// Esc / B on a page of the in-mission menu: true = back to the main page (this page), false = the menu closes
enum { PAGE_MAIN = 0, PAGE_CONTROLLER = 1, PAGE_WON = 2, PAGE_LIVE = 3 };
inline bool EscGoesBack(int page)
{
    return page == PAGE_LIVE;
}
}

#endif
