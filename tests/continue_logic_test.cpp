// CONTINUE on the title (src/continue_logic.h): is it shown, which mission does the map choose, the map's choice while
// the pointer is still, and the fresh-press rule.
#include "continue_logic.h"

#include <cstdio>
#include <vector>

using namespace ContinueLogic;

static int g_checks = 0, g_fail = 0;
#define CHECK(c) do { g_checks++; if ( !(c) ) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

static const int kTraining[] = {25, 26, 1};   // Training Missions 1, 2, 3 (as src/newcomer_logic.h)

struct Camp
{
    std::vector<int> st = std::vector<int>(256, ST_NONE);
    std::vector<unsigned char> map;   // empty: not known (every level counts)
    Choice Run(bool allowed = true) const
    {
        Facts f;
        f.onMap = map.empty() ? nullptr : map.data();
        f.allowed = allowed;
        f.status = st.data();
        f.count = (int)st.size();
        f.training = kTraining;
        f.trainingCount = 3;
        return Decide(f);
    }
};

// a new profile: the three training missions open, the campaign locked; network levels as the game has them
static Camp NewProfile()
{
    Camp c;
    c.st[25] = c.st[26] = c.st[1] = ST_OPEN;
    for (int i : {2, 3, 4, 5, 10, 11, 12, 75})
        c.st[i] = ST_LOCKED;
    for (int i = 80; i < 150; i++)
        c.st[i] = ST_NETWORK;
    return c;
}

static void TestNoProgressNoContinue()
{
    CHECK(!NewProfile().Run().shown);
    // the first-start benchmark plays level 75 but never wins it (and nothing else counts): still nothing
    Camp b = NewProfile();
    CHECK(!b.Run().shown);
    // network levels "won" in a hand-edited profile are not the campaign: status 4 never counts
    CHECK(!NewProfile().Run().shown);
    // an empty / unread campaign table
    Camp e;
    CHECK(!e.Run().shown);
    Facts f;
    CHECK(!Decide(f).shown);
}

static void TestOneWinChoosesTheNextMission()
{
    // Training Mission 3 (level 1) won: its gate opens 2 and 3; the trainings 25 and 26 are still open
    Camp c = NewProfile();
    c.st[1] = ST_WON;
    c.st[2] = c.st[3] = ST_OPEN;
    const Choice ch = c.Run();
    CHECK(ch.shown && ch.mission == 3);   // the open non-training mission with the highest number
}

static void TestSeveralOpenAreDeterministic()
{
    Camp c = NewProfile();
    c.st[1] = c.st[2] = c.st[3] = ST_WON;
    c.st[4] = c.st[10] = c.st[11] = ST_OPEN;
    CHECK(c.Run().mission == 11);
    c.st[11] = ST_WON;
    c.st[12] = ST_OPEN;
    CHECK(c.Run().mission == 12);
    // the same table always gives the same mission
    for (int k = 0; k < 5; k++)
        CHECK(c.Run().mission == 12);
}

static void TestOnlyTrainingOpen()
{
    // a profile that won something but has only training missions open: the first in training order
    Camp c;
    c.st[2] = ST_WON;
    c.st[26] = c.st[1] = ST_OPEN;
    CHECK(c.Run().shown && c.Run().mission == 26);
    c.st[25] = ST_OPEN;
    CHECK(c.Run().mission == 25);
}

static void TestEverythingWon()
{
    Camp c;
    for (int i : {1, 2, 3, 25, 26})
        c.st[i] = ST_WON;
    const Choice ch = c.Run();
    CHECK(ch.shown && ch.mission == 0);   // the map alone
}

static void TestLockedAndNetworkNeverChosen()
{
    Camp c = NewProfile();
    c.st[1] = ST_WON;
    c.st[2] = ST_OPEN;
    c.st[200] = ST_LOCKED;
    c.st[149] = ST_NETWORK;
    CHECK(c.Run().mission == 2);
}

static void TestOnlyLevelsOnTheMap()
{
    // a well-played profile: the unit showroom (97) is open but not on the campaign map; 43 is the furthest real one
    Camp c;
    c.map.assign(256, 0);
    for (int i : {1, 2, 3, 15, 20, 21, 22, 25, 26, 43})
        c.map[i] = 1;
    c.st[1] = c.st[2] = c.st[3] = ST_WON;
    c.st[15] = c.st[20] = c.st[43] = c.st[97] = ST_OPEN;
    CHECK(c.Run().shown && c.Run().mission == 43);
    // only an off-map level won (the showroom): not campaign progress
    Camp d;
    d.map.assign(256, 0);
    d.map[25] = d.map[1] = 1;
    d.st[97] = ST_WON;
    d.st[25] = d.st[1] = ST_OPEN;
    CHECK(!d.Run().shown);
}

static void TestNotAllowed()
{
    Camp c = NewProfile();
    c.st[1] = ST_WON;
    CHECK(!c.Run(false).shown);   // VR session, the Quest, a network game
}

static void TestMapSelection()
{
    int pending = 12;
    // the pointer has not moved: the chosen mission, even if the pointer happens to rest on another one
    CHECK(MapSelection(&pending, 0, false, false) == 12);
    CHECK(MapSelection(&pending, 4, false, false) == 12 && pending == 12);
    // over a button (Main Menu, Save/Load): nothing selected, the click is the button's; the choice is kept
    CHECK(MapSelection(&pending, 0, true, false) == 0 && pending == 12);
    // moved, over no mission: still the chosen one
    CHECK(MapSelection(&pending, 0, false, true) == 12);
    // moved onto a mission: the player's, and the choice is gone for good
    CHECK(MapSelection(&pending, 4, false, true) == 4 && pending == 0);
    CHECK(MapSelection(&pending, 0, false, true) == 0);
    // the ordinary map (no choice): as before
    int none = 0;
    CHECK(MapSelection(&none, 7, false, false) == 7);
    CHECK(MapSelection(&none, 0, false, true) == 0);
}

struct Frame { bool interactive; bool held; bool fresh; };
static int Presses(const std::vector<Frame> &frames)
{
    Arm a;
    int n = 0;
    for (const Frame &f : frames)
    {
        n += Fires(a, f.interactive, f.fresh) ? 1 : 0;
        ArmFrame(a, f.interactive, f.held);
    }
    return n;
}

static void TestFreshPressOnly()
{
    CHECK(Presses({{true, false, false}, {true, true, true}}) == 1);
    // Enter held from before the title was up: the repeats never press it
    CHECK(Presses({{false, true, true}, {true, true, false}, {true, true, false}}) == 0);
    // a box / page / prompt closed by Enter, Enter held on: nothing; released and pressed again: pressed
    CHECK(Presses({{true, false, false}, {false, true, true}, {true, true, false}, {true, true, false}}) == 0);
    CHECK(Presses({{true, false, false}, {false, true, true}, {true, true, false}, {true, false, false},
                   {true, true, true}}) == 1);
    // the click that closed a box: down on the box, up on the title
    CHECK(Presses({{false, true, false}, {true, false, true}}) == 0);
    // a controller / TV pointer button held across a box
    CHECK(Presses({{false, true, false}, {true, true, false}, {true, false, false}}) == 0);
    // a normal click later
    CHECK(Presses({{false, true, false}, {true, false, false}, {true, true, false}, {true, false, true}}) == 1);
}

int main()
{
    TestNoProgressNoContinue();
    TestOneWinChoosesTheNextMission();
    TestSeveralOpenAreDeterministic();
    TestOnlyTrainingOpen();
    TestEverythingWon();
    TestLockedAndNetworkNeverChosen();
    TestOnlyLevelsOnTheMap();
    TestNotAllowed();
    TestMapSelection();
    TestFreshPressOnly();
    if ( g_fail )
    {
        printf("continue_logic_test: %d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    printf("continue_logic_test: %d checks, all passed\n", g_checks);
    return 0;
}
