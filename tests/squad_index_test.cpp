// Squad list indexes (src/squad_index.h): a held index into the squad list may be -1 or point past the end of
// the rebuilt list; reads must then give no squad, never an element past the end. No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/squad_index_test.cpp -o squad_index_test
#include "squad_index.h"

#include <cstdio>

struct Unit
{
    uint32_t _commandID;
    uint32_t _gid;
    bool alive;
    std::vector<Unit *> _kidList;
};

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

int main()
{
    int a = 1, b = 2, c = 3;
    std::vector<int *> list = {&a, &b, &c};
    std::vector<int *> none;

    Check(SquadIndex::At(list, 0) == &a, "first");
    Check(SquadIndex::At(list, 2) == &c, "last");
    Check(SquadIndex::At(list, 3) == NULL, "one past the end");
    Check(SquadIndex::At(list, 127) == NULL, "far past the end (inside the reserved capacity)");
    Check(SquadIndex::At(list, -1) == NULL, "no squad");
    Check(SquadIndex::At(list, -5) == NULL, "negative");
    Check(SquadIndex::At(none, 0) == NULL, "empty list, index 0 (the starting value)");

    // the drag case: the list shrank after the drag began
    list.pop_back();
    Check(SquadIndex::At(list, 2) == NULL, "list shrank under a held index");

    Check(SquadIndex::Normalize(1, 2) == 1, "valid index kept");
    Check(SquadIndex::Normalize(2, 2) == -1, "stale index cleared");
    Check(SquadIndex::Normalize(-1, 2) == -1, "no squad stays no squad");
    Check(SquadIndex::Normalize(0, 0) == -1, "empty list clears");
    Check(SquadIndex::Valid(0, 1) && !SquadIndex::Valid(1, 1) && !SquadIndex::Valid(-1, 1), "Valid");

    // a drag found again by ids when rows shift (the squad above it was lost) and dropped when its unit is gone
    {
        Unit m1{0, 11, true, {}}, m2{0, 12, true, {}};
        Unit sqA{100, 1, true, {}}, sqB{200, 2, true, {&m1, &m2}};
        auto alive = [](const Unit *u) { return u->alive; };
        std::vector<Unit *> rows = {&sqA, &sqB};
        Check(SquadIndex::ResolveDrag(rows, 200, 12, alive) == &m2, "a member of the second squad");
        Check(SquadIndex::ResolveDrag(rows, 200, 2, alive) == &sqB, "the second squad's leader");
        rows = {&sqB}; // squad A lost: B moves up a row
        Check(SquadIndex::ResolveDrag(rows, 200, 12, alive) == &m2, "rows shifted: still the same member");
        Check(SquadIndex::ResolveDrag(rows, 200, 2, alive) == &sqB, "rows shifted: still the same leader");
        m2.alive = false;
        Check(SquadIndex::ResolveDrag(rows, 200, 12, alive) == NULL, "the member died: drag dropped");
        sqB._kidList = {&m1};
        Check(SquadIndex::ResolveDrag(rows, 200, 12, alive) == NULL, "the member left the squad: drag dropped");
        Check(SquadIndex::ResolveDrag(rows, 100, 1, alive) == NULL, "the squad is gone: drag dropped");
        Check(SquadIndex::ResolveDrag(std::vector<Unit *>(), 200, 2, alive) == NULL, "the list dropped at level end");
    }

    printf("squad_index: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
