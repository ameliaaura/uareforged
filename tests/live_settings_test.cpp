// The in-mission Settings page (src/live_settings.h): its rows, their captions, what one click asks for and
// where Esc goes. Expected values are written out here, never taken from the code under test. No SDL:
//   c++ -std=c++14 -Wall -Isrc tests/live_settings_test.cpp -o live_settings_test && ./live_settings_test
#include "live_settings.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace LiveSettings;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, std::string(what).c_str(), #cond); failures++; } } while (0)

int main()
{
    // rows: the settings in a fixed order, BACK last; a build without a setting leaves it out
    const std::vector<int> all = Rows(true, true, true);
    CHECK((all == std::vector<int>{ROW_BACKGROUND, ROW_SYNC, ROW_FPSLIMIT, ROW_BACK}), "all three, then BACK");
    CHECK((Rows(false, true, false) == std::vector<int>{ROW_SYNC, ROW_BACK}), "only screen sync");
    CHECK((Rows(false, false, false) == std::vector<int>{ROW_BACK}), "none: BACK only");
#if !defined(__ANDROID__) && !defined(UA_VR_ENABLED)
    CHECK(UA_LIVE_SETTINGS == 1 && BuildRows() == all, "a desktop flat build has all three");
#else
    CHECK(UA_LIVE_SETTINGS == 0, "VR and Quest builds: no Settings page");
#endif

    // captions as Options shows them
    CHECK(Caption("SCREEN SYNC", "ON") == "SCREEN SYNC: ON", "caption");
    CHECK(FpsState(-1, "SCREEN", "UNLIMITED") == "SCREEN" && FpsState(-7, "SCREEN", "UNLIMITED") == "SCREEN", "SCREEN");
    CHECK(FpsState(0, "SCREEN", "UNLIMITED") == "UNLIMITED", "UNLIMITED");
    CHECK(FpsState(30, "S", "U") == "30" && FpsState(144, "S", "U") == "144", "numbers, a hand-set one as itself");
    CHECK(FpsState(5000, "S", "U") == "1000", "at most 1000");

    // FRAME RATE LIMIT clicks: the Options row's cycle (SCREEN 30 60 120 UNLIMITED), a hand-set 75 joins it
    {
        int v = FrameLimit::SCREEN;
        std::vector<int> seen;
        for (int i = 0; i < 5; i++)
        {
            v = FrameLimit::Next(v, 60);
            seen.push_back(v);
        }
        CHECK((seen == std::vector<int>{30, 60, 120, FrameLimit::UNLIMITED, FrameLimit::SCREEN}), "the cycle, back to SCREEN");
        CHECK(FrameLimit::Next(75, 75) == 120 && FrameLimit::Next(60, 75) == 75, "a hand-set 75 keeps its place");
    }

    // IN BACKGROUND clicks: KEEP RUNNING, MUTE, PAUSE AND MUTE, around
    CHECK(BackgroundMode::Next(BackgroundMode::KEEP) == BackgroundMode::MUTE && BackgroundMode::Next(BackgroundMode::MUTE) ==
          BackgroundMode::PAUSE && BackgroundMode::Next(BackgroundMode::PAUSE) == BackgroundMode::KEEP, "background cycle");
    CHECK(!BackgroundMode::Pauses(BackgroundMode::PAUSE, true), "a network game is never paused");

    // SCREEN SYNC clicks: from what is in effect to the other state; an adaptive setting counts as on
    CHECK(SyncClickRequest(1, 1) == 0, "on -> off");
    CHECK(SyncClickRequest(0, 0) == 1, "off -> on");
    CHECK(SyncClickRequest(0, 1) == 1, "the driver refused on (off in effect): the click asks for on again");
    CHECK(SyncClickRequest(2, 2) == 0 || SyncClickRequest(2, 2) == ScreenSync::OFF, "adaptive in effect: the click turns it off");

    // Esc / B: the Settings page goes back to the main page; the others close the menu as before
    CHECK(EscGoesBack(PAGE_LIVE), "Settings page: back");
    CHECK(!EscGoesBack(PAGE_MAIN) && !EscGoesBack(PAGE_CONTROLLER) && !EscGoesBack(PAGE_WON), "other pages: unchanged");

    std::printf("live_settings_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
