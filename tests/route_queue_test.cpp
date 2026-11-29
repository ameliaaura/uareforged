// Shift-click routes (src/route_queue.h): with the option off every click is decided as in
// the 1998 game; with it on every Shift-click adds, a full route is refused (kept), an attack
// order is replaced, a click in the frame Shift goes down counts. No game data:
//   c++ -std=c++14 -Wall -Isrc tests/route_queue_test.cpp -o /tmp/rqt && /tmp/rqt
#include "route_queue.h"

#include <cstdio>
#include <initializer_list>

using namespace RouteQueue;

static int checks = 0, failures = 0;

#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static Squad S(bool onRoute, bool loop, int count, bool cell, bool attacking = false)
{
    Squad s;
    s.onRoute = onRoute;
    s.loop = loop;
    s.count = count;
    s.cellTarget = cell;
    s.attacking = attacking;
    return s;
}

// The 1998 decision (src/yw_game_ui.cpp before the option existed)
static Click Original(int clickInHold, bool nearFirst)
{
    if ( clickInHold )
        return nearFirst ? CLICK_CYCLE : CLICK_ADD;
    return CLICK_BEGIN;
}

int main()
{
    // option off: identical to 1998 for every squad state, and the Shift-down frame is 1998 too
    {
        int combos = 0;
        for (int on = 0; on < 2; on++)
            for (int loop = 0; loop < 2; loop++)
                for (int count : {0, 1, 5, 31, 32})
                    for (int cell = 0; cell < 2; cell++)
                        for (int att = 0; att < 2; att++)
                            for (int k : {0, 1, 2, 7})
                                for (int nf = 0; nf < 2; nf++)
                                {
                                    CHECK(Decide(false, k, nf, S(on, loop, count, cell, att)) == Original(k, nf));
                                    combos++;
                                }
        CHECK(combos == 640);
        CHECK(!ClickOnShiftDown(false));
    }

    // finding 4: with the option on a click in the frame Shift goes down is a Shift-click
    CHECK(ClickOnShiftDown(true));

    // option on, first click of a hold
    CHECK(Decide(true, 0, false, S(true, false, 3, true)) == CLICK_APPEND);    // on a route: add at the end
    CHECK(Decide(true, 0, true, S(true, false, 3, true)) == CLICK_APPEND);     // near-first only counts within a hold
    CHECK(Decide(true, 0, false, S(true, false, 31, true)) == CLICK_APPEND);   // one point of room left
    CHECK(Decide(false, 0, false, S(false, false, 0, true)) == CLICK_BEGIN);
    CHECK(Decide(true, 0, false, S(false, false, 0, true)) == CLICK_AFTER);    // plain map target: target, then click
    CHECK(Decide(true, 0, false, S(false, false, 5, true)) == CLICK_AFTER);    // last leg (1998 clears the flag there)
    CHECK(Decide(true, 0, false, S(false, false, 0, false)) == CLICK_BEGIN);   // no order: 1998
    CHECK(Decide(true, 0, false, S(true, false, 0, true)) == CLICK_BEGIN);     // route flag without points: 1998

    // finding 5: a full route is refused and kept (never a new route), also a full loop
    CHECK(Decide(true, 0, false, S(true, false, 32, true)) == CLICK_FULL);
    CHECK(Decide(true, 3, false, S(true, false, 32, true)) == CLICK_FULL);
    CHECK(Decide(true, 0, false, S(true, true, 32, true)) == CLICK_FULL);
    // ... a loop with room gets the stop (it keeps looping)
    CHECK(Decide(true, 0, false, S(true, true, 4, true)) == CLICK_APPEND);
    CHECK(Decide(true, 2, true, S(true, true, 4, true)) == CLICK_CYCLE);
    // ... and a stop is refused when its path does not fit
    CHECK(Fits(31, 0));
    CHECK(Fits(31, 1));
    CHECK(!Fits(31, 2));
    CHECK(!Fits(32, 0));
    CHECK(Fits(20, 12));
    CHECK(!Fits(20, 13));

    // finding 6: an attack (a unit target, or the ground path towards one) is not a route to add to:
    // the Shift-click starts a new route (the move replaces the attack), ground and air alike
    CHECK(Decide(true, 0, false, S(true, false, 6, true, true)) == CLICK_BEGIN);   // ground: path + pending enemy
    CHECK(Decide(true, 0, false, S(false, false, 0, false, true)) == CLICK_BEGIN); // air: unit target
    CHECK(Decide(true, 0, false, S(false, false, 3, true, true)) == CLICK_BEGIN);  // last leg towards the enemy
    CHECK(Decide(true, 1, false, S(true, false, 6, true, true)) == CLICK_BEGIN);   // later click, an attack meanwhile
    // move -> attack -> move: after the attack replaced the route, the next hold starts anew; then adds
    CHECK(Decide(true, 0, false, S(true, false, 1, true)) == CLICK_APPEND);

    // later clicks of a hold (option on): add with the size check; the route gone -> new route
    CHECK(Decide(true, 1, false, S(true, false, 4, true)) == CLICK_APPEND);
    CHECK(Decide(true, 1, true, S(true, false, 4, true)) == CLICK_CYCLE);
    CHECK(Decide(true, 1, false, S(false, false, 0, true)) == CLICK_BEGIN);

    // a 3-point route made of three separate Shift holds (each hold one click), option on
    CHECK(Decide(true, 0, false, S(false, false, 0, false)) == CLICK_BEGIN);
    CHECK(Decide(true, 0, false, S(true, false, 1, true)) == CLICK_APPEND);
    CHECK(Decide(true, 0, false, S(true, false, 2, true)) == CLICK_APPEND);
    // the same three holds with the option off: each one replaces the route (1998)
    CHECK(Decide(false, 0, false, S(true, false, 2, true)) == CLICK_BEGIN);

    std::printf("route_queue_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
