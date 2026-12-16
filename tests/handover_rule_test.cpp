// Sector hand-over after a host station is destroyed (src/handover_rule.h): another station of the same owner
// keeps the sectors only while it is alive or still forming, never as a wreck; a late sector hit from another
// machine that still names the dead owner stands for the owner the sectors went to. No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/handover_rule_test.cpp -o handover_rule_test
#include "handover_rule.h"

#include <cstdio>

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
    using Handover::Station;
    using Handover::KeepsSectors;
    const int owner = 3;

    // alive, or still forming (status CREATE: neither dead nor dying)
    Check(KeepsSectors(Station{true, false, owner, false, false}, owner), "a living or forming station of the owner keeps them");
    Check(!KeepsSectors(Station{true, false, owner, true, false}, owner), "a dead wreck does not");
    Check(!KeepsSectors(Station{true, false, owner, false, true}, owner), "a station in its death sequence does not");
    Check(!KeepsSectors(Station{true, false, owner, true, true}, owner), "dead and dying does not");
    Check(!KeepsSectors(Station{true, true, owner, false, false}, owner), "the destroyed station itself does not");
    Check(!KeepsSectors(Station{true, false, owner + 1, false, false}, owner), "another owner's station does not");
    Check(!KeepsSectors(Station{false, false, owner, false, false}, owner), "a unit that is not a station does not");

    // a sector hit sent before the sender learnt of the death (the guest's station died, owner 6 -> killer 1)
    using Handover::LateHitOwner;
    int handedTo[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    Check(LateHitOwner(6, handedTo) == 6, "no hand-over: the hit's owner stands");
    handedTo[6] = 1;
    Check(LateHitOwner(6, handedTo) == 1, "after the hand-over a hit naming the dead owner names the killer");
    Check(LateHitOwner(1, handedTo) == 1, "a hit naming the killer stands");
    Check(LateHitOwner(4, handedTo) == 4, "a hit naming another owner stands");
    Check(LateHitOwner(0, handedTo) == 0, "a hit naming no owner stands");
    handedTo[1] = 3;
    Check(LateHitOwner(6, handedTo) == 3, "the killer's own station died later: its sectors went on to owner 3");
    handedTo[3] = 6;
    const int loop = LateHitOwner(6, handedTo);
    Check(loop >= 0 && loop < 8, "a hand-over loop (not possible in play) still ends with an owner");
    Check(LateHitOwner(9, handedTo) == 9 && LateHitOwner(-1, handedTo) == -1, "an owner out of range is left alone");

    printf("handover_rule: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
