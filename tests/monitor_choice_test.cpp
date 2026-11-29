// Monitor choice (src/monitor_choice.h): when the MONITOR row shows, how a stored choice finds its display
// again (renumbered, unplugged), the row's captions and steps, what OK stores and when a restart is due.
// Expected values are written out here. No SDL:
//   c++ -std=c++14 -Wall -Isrc tests/monitor_choice_test.cpp -o monitor_choice_test && ./monitor_choice_test
#include "monitor_choice.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace MonitorChoice;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, std::string(what).c_str(), #cond); failures++; } } while (0)

int main()
{
    const std::vector<std::string> two = {"Screen A", "Screen B"};
    const std::vector<std::string> three = {"Screen A", "Screen C", "Screen B"};
    const std::vector<std::string> one = {"Screen A"};

    CHECK(ParseStored("") == NONE && ParseStored("a") == NONE && ParseStored("-1") == NONE && ParseStored("123") == NONE,
          "nothing stored");
    CHECK(ParseStored("0") == 0 && ParseStored("1") == 1 && ParseStored("12") == 12, "numbers read");

    CHECK(!RowShown(0) && !RowShown(1) && RowShown(2) && RowShown(3), "the row only with two displays or more");

    // resolving the stored choice
    CHECK(Resolve(NONE, "", two) == NONE, "no choice: where the game always opened");
    CHECK(Resolve(1, "Screen B", two) == 1, "the stored display, same name");
    CHECK(Resolve(1, "", two) == 1, "no name stored: the number");
    CHECK(Resolve(1, "Screen B", three) == 2, "renumbered (a display added before it): found by name");
    CHECK(Resolve(1, "Screen B", one) == NONE, "unplugged: the first display");
    CHECK(Resolve(5, "", two) == NONE, "a number that does not exist: the first display");
    CHECK(Resolve(0, "Screen D", two) == NONE, "the name is gone and the number shows another display: the first display");
    CHECK(Resolve(1, "Screen B", two) == 1, "plugged in again: the choice applies again (it was kept)");
    // names stored by earlier versions on a Mac, where SDL gave only the displays' numbers ("0", "1"): the number
    // counts; the system's names now ("Built-in Retina Display", "LED MONITOR") never make such a record miss
    const std::vector<std::string> mac = {"Built-in Retina Display", "LED MONITOR"};
    CHECK(NumberOnlyName(1, "1") && !NumberOnlyName(1, "0") && !NumberOnlyName(0, "LED MONITOR") && !NumberOnlyName(NONE, "0"),
          "a number-only name");
    CHECK(Resolve(1, "1", mac) == 1 && Resolve(0, "0", mac) == 0, "an old number-only name: the stored number");
    CHECK(Resolve(1, "1", one) == NONE, "an old number-only name whose display is gone: the first display");
    CHECK(Resolve(1, "LED MONITOR", mac) == 1 && Resolve(0, "LED MONITOR", mac) == 1, "a real name: found by name");
    CHECK(Resolve(1, "0", mac) == NONE, "another number than its own: still a name that is not connected");

    // the row
    CHECK(Next(0, 2) == 1 && Next(1, 2) == 0 && Next(2, 3) == 0 && Next(NONE, 2) == 0 && Next(0, 0) == 0, "steps, round");
    CHECK(Caption(0, "Screen A") == "1: Screen A", "numbered from 1 with the name");
    CHECK(Caption(1, "") == "2", "no name: the number");

    // OK and the restart
    CHECK(!OkStores(0, 0) && !OkStores(NONE, 1) && OkStores(0, 1), "only a changed row stores");
    CHECK(RestartDue(1, 0) && !RestartDue(0, 0) && !RestartDue(NONE, 0), "a restart only when the window is elsewhere");

    // the same rule for the native record, before SDL starts (numbers only), and a dormant native choice
    CHECK(ResolveNumberOnly(1, 2) == 1 && ResolveNumberOnly(2, 2) == NONE && ResolveNumberOnly(NONE, 2) == NONE, "numbers only");
    CHECK(Resolve(1, "Screen B", three) == 2 && Resolve(1, "", three) == 1,
          "a native record with a name follows its display after a renumbering like MONITOR; an old one without a name: the number");
    CHECK(NativeDormant(0, 1) && !NativeDormant(1, 1) && !NativeDormant(0, NONE) && !NativeDormant(NONE, 1), "dormant only for another connected display");

    // OK stores the display the row showed, found in a fresh list
    const std::vector<std::string> abc = {"Screen A", "Screen B", "Screen C"};
    const std::vector<std::string> ac = {"Screen A", "Screen C"};
    CHECK(OkTarget(1, abc, abc) == 1, "nothing changed: the row's display");
    CHECK(OkTarget(1, abc, ac) == NONE, "B unplugged while the page was open (C took its number): nothing stored, not C");
    CHECK(OkTarget(2, abc, ac) == 1, "C chosen, B unplugged: C at its new number");
    CHECK(OkTarget(5, abc, abc) == NONE && OkTarget(NONE, abc, abc) == NONE, "no row");

    // the row at open: a pending choice is shown so it can be changed back
    CHECK(RowAtOpen(1, 0, 2) == 1, "B chosen, Later: Options shows B");
    CHECK(RowAtOpen(NONE, 0, 2) == 0 && RowAtOpen(NONE, 1, 2) == 1, "no pending choice: the window's display");
    CHECK(RowAtOpen(3, 1, 2) == 1, "a pending number past the list: the window's display");
    {
        // the round trip: on A, B chosen + OK + Later; reopened: B shown; back to A + OK stores A (no restart then)
        const int shown = RowAtOpen(1, 0, 2);
        const int row = Next(shown, 2);
        CHECK(row == 0 && OkStores(shown, row) && !RestartDue(row, 0), "changed back to A: A stored, no restart due");
    }

    std::printf("monitor_choice_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
