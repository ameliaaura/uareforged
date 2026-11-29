// The desktop in-mission menu's rows and their order (src/pause_menu.cpp). No SDL, no game data:
//   c++ -std=c++14 -Wall -Isrc tests/pause_menu_test.cpp src/pause_menu.cpp -o /tmp/pmt && /tmp/pmt
#include "pause_menu.h"

#include <algorithm>
#include <cstdio>
#include <vector>

using namespace PauseMenu;

static int checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static bool Has(const std::vector<int> &v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); }
static uint32_t Off(int id) { return 1u << (id - 8); }

int main()
{
    const int kRows = 10, kReplay = 18;

    // nothing off: Continue first, Exit Mission last, every row once
    std::vector<int> all = Order(0, kRows, false, kReplay, false);
    CHECK(all.size() == 10);
    CHECK(all.front() == ID_CONTINUE);
    CHECK(all.back() == ID_EXIT);
    for (int id = 8; id < 18; id++)
        CHECK(std::count(all.begin(), all.end(), id) == 1);
    // the look rows sit together right under Continue; keep follows the switch
    CHECK(all[1] == ID_LOOK && all[2] == ID_KEEP && all[3] == ID_COMPARE && all[4] == ID_TIP);
    // the mission's own actions keep the 1998 order between them
    const size_t s = std::find(all.begin(), all.end(), ID_SAVE) - all.begin();
    CHECK(all[s + 1] == ID_LOAD && all[s + 2] == ID_RESTART);

    // a row that is off is left out (the 1998 menu drew it blank: a gap)
    std::vector<int> noLoad = Order(Off(ID_LOAD), kRows, false, kReplay, false);
    CHECK(noLoad.size() == 9 && !Has(noLoad, ID_LOAD));
    std::vector<int> fresh = Order(Off(ID_LOAD) | Off(ID_RESTART) | Off(ID_KEEP), kRows, false, kReplay, false);
    CHECK(fresh.size() == 7 && !Has(fresh, ID_RESTART) && !Has(fresh, ID_KEEP) && Has(fresh, ID_SAVE));
    // no look switch here (no pack, multiplayer): its two rows go
    std::vector<int> noLook = Order(Off(ID_LOOK) | Off(ID_COMPARE), kRows, false, kReplay, false);
    CHECK(!Has(noLook, ID_LOOK) && !Has(noLook, ID_COMPARE) && Has(noLook, ID_TIP));
    // Continue and Exit Mission always show, whatever the bits say
    std::vector<int> allOff = Order(0xFFFFFFFFu, kRows, false, kReplay, false);
    CHECK(allOff.size() == 2 && allOff[0] == ID_CONTINUE && allOff[1] == ID_EXIT);

    // Play Again from the Start: on a won map, just above Exit Mission
    std::vector<int> won = Order(0, kRows, true, kReplay, false);
    CHECK(won.size() == 11 && won[won.size() - 2] == kReplay && won.back() == ID_EXIT);

    // a build with fewer rows (no look rows): ids past it never appear
    std::vector<int> six = Order(0, 6, false, 14, false);
    CHECK(six.size() == 6 && !Has(six, ID_LOOK) && six.front() == ID_CONTINUE);
    std::vector<int> sixWon = Order(0, 6, true, 14, false);
    CHECK(sixWon.size() == 7 && sixWon[5] == 14 && sixWon.back() == ID_EXIT);

    // the desktop build with Send Feedback (id 18): right under Controller Settings, above the mission's own
    // actions; Play Again moves to id 19
    std::vector<int> eleven = Order(0, 11, false, 19, false);
    CHECK(eleven.size() == 11 && Has(eleven, ID_FEEDBACK));
    const size_t c = std::find(eleven.begin(), eleven.end(), ID_CONTROLLER) - eleven.begin();
    CHECK(c + 2 < eleven.size() && eleven[c + 1] == ID_FEEDBACK && eleven[c + 2] == ID_SAVE);
    CHECK(eleven.front() == ID_CONTINUE && eleven.back() == ID_EXIT);
    std::vector<int> elevenWon = Order(0, 11, true, 19, false);
    CHECK(elevenWon.size() == 12 && elevenWon[elevenWon.size() - 2] == 19);
    // a build without it (the Quest's 6 rows, the old 10) never shows it
    CHECK(!Has(all, ID_FEEDBACK) && !Has(six, ID_FEEDBACK));

    // the desktop flat build with Settings (id 19, the live settings page): right under Controller Settings, one
    // row whatever that page holds; Play Again moves to id 20. The 11-row build (desktop VR) has no Settings row.
    std::vector<int> twelve = Order(0, 12, false, 20, false);
    CHECK(twelve.size() == 12 && Has(twelve, ID_SETTINGS));
    const size_t c12 = std::find(twelve.begin(), twelve.end(), ID_CONTROLLER) - twelve.begin();
    CHECK(c12 + 3 < twelve.size() && twelve[c12 + 1] == ID_SETTINGS && twelve[c12 + 2] == ID_FEEDBACK && twelve[c12 + 3] == ID_SAVE);
    CHECK(twelve.front() == ID_CONTINUE && twelve.back() == ID_EXIT);
    std::vector<int> twelveWon = Order(0, 12, true, 20, false);
    CHECK(twelveWon.size() == 13 && twelveWon[twelveWon.size() - 2] == 20 && twelveWon.back() == ID_EXIT);
    CHECK(!Has(eleven, ID_SETTINGS) && !Has(six, ID_SETTINGS));
    CHECK(Has(Order(0xFFFFFFFFu & ~(1u << (ID_SETTINGS - 8)), 12, false, 20, false), ID_SETTINGS));

    // the classic order (the Quest's flat menu): 1998 order, nothing left out
    std::vector<int> classic = Order(Off(ID_LOAD), 6, true, 14, true);
    CHECK((classic == std::vector<int>{8, 9, 10, 11, 12, 13, 14}));

    std::printf("pause_menu_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
