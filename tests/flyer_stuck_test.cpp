// Stuck test for computer-flown aircraft (src/flyer_stuck.h): when a unit is classed as stuck, when that ends,
// and that a unit flying normally, closing in after a detour, keeping up with its formation, circling inside its
// objective or busy with something else never is. Expected values are written out here, never taken from the
// code under test. No engine:
// The recovery's choice, when a running recovery is cancelled, and the switch (src/flyer_recovery.h) too.
//   c++ -std=c++14 -Wall -Isrc tests/flyer_stuck_test.cpp src/flyer_recovery.cpp -o flyer_stuck_test && ./flyer_stuck_test
#include "flyer_stuck.h"
#include "flyer_recovery.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

using namespace FlyerStuck;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, std::string(what).c_str(), #cond); failures++; } } while (0)

static const Params P = ParamsFor(false, 300.0f, 20000, 150.0f); // the rules with round numbers: 20 s, 150 units, 450 units arrival, 1 s samples

struct Count
{
    int started = 0, freed = 0;
    uint32_t firstStart = 0;
};

// one observation per 100 ms from t0 to t1 (ms): distance d(t), position (x(t), 0)
static Count Feed(Track &t, const Params &p, uint32_t t0, uint32_t t1, bool watch, float gx, float gz,
                  std::function<float(uint32_t)> d, std::function<float(uint32_t)> x = nullptr)
{
    Count c;
    for ( uint32_t now = t0; now <= t1; now += 100 )
    {
        const float ux = x ? x(now) : 0.0f;
        Event e = Update(t, p, now, watch, gx, gz, d(now), ux, 0.0f);
        if ( e == Event::Started ) { if ( !c.started ) c.firstStart = now; c.started++; }
        if ( e == Event::Freed ) c.freed++;
    }
    return c;
}

static float Const3000(uint32_t) { return 3000.0f; }

static void NormalFlightIsNeverStuck()
{
    Track t; // a slow airship: 40 units/s towards an objective 6000 away, arrives after 140 s
    Count c = Feed(t, P, 0, 150000, true, 0, 0, [](uint32_t now) { return std::max(0.0f, 6000.0f - 0.04f * now); });
    CHECK(c.started == 0, "steady flight, even slow");
    CHECK(!t.Stuck && !t.Active, "arrived: nothing watched");
}

static void HoveringAgainstAWallIsStuck()
{
    Track t;
    Count c = Feed(t, P, 0, 19900, true, 0, 0, Const3000);
    CHECK(c.started == 0, "less than a full window: no verdict");
    CHECK(Update(t, P, 20000, true, 0, 0, 3000.0f, 0, 0) == Event::Started, "a full window without progress: stuck");
    CHECK(t.Stuck && t.StuckSince == 20000, "episode start time");
    c = Feed(t, P, 20100, 60000, true, 0, 0, Const3000);
    CHECK(c.started == 0 && c.freed == 0, "one episode, reported once");
}

static void ClosingInAfterADetourIsNotStuck()
{
    // an airship far off course for a while (its closest point long ago was 11 698), then
    // closing in by 431 units within the window while still farther than that old closest point
    Track t;
    auto d = [](uint32_t now) -> float {
        if ( now < 10000 ) return 11698.0f + 0.01f * now;   // drifting away
        if ( now < 40000 ) return 11798.0f + 0.03f * (now - 10000); // a long detour, up to 12 698
        return 12698.0f - 0.0431f * (now - 40000);          // closing at 43 units/s
    };
    Count c = Feed(t, P, 0, 39900, true, 0, 0, d);
    CHECK(c.started == 1, "the detour itself is no progress: stuck once");
    c = Feed(t, P, 40000, 70000, true, 0, 0, d);
    CHECK(c.freed == 1 && c.started == 0, "431 units closer in the window: not stuck, however far the old best");
    CHECK(!t.Stuck, "still closing at the end");
}

static void CirclingOutsideTheObjectiveIsStuck()
{
    Track t; // circling 1000 units from the objective: distance 700..1300, never closer than at the window start
    Count c = Feed(t, P, 0, 60000, true, 0, 0, [](uint32_t now) { return 1000.0f + 300.0f * std::sin(now / 9549.0f); });
    CHECK(c.started >= 1, "circling an objective it never reaches");
}

static void CirclingInsideTheObjectiveIsArrived()
{
    Track t;
    Count c = Feed(t, P, 0, 60000, true, 0, 0, [](uint32_t now) { return 300.0f + 100.0f * std::sin(now / 3000.0f); });
    CHECK(c.started == 0 && !t.Active, "inside the arrival radius nothing is watched");
}

static void CreepingCountsOnlyRealProgress()
{
    Track t; // 5 units/s: 100 units per window, less than 150
    Count c = Feed(t, P, 0, 25000, true, 0, 0, [](uint32_t now) { return 5000.0f - 0.005f * now; });
    CHECK(c.started == 1, "creeping 5 units/s is stuck");
    Track u; // 10 units/s: 200 units per window
    c = Feed(u, P, 0, 120000, true, 0, 0, [](uint32_t now) { return 5000.0f - 0.010f * now; });
    CHECK(c.started == 0, "10 units/s keeps making progress");
}

static void ProgressInTheWindowFreesAStuckUnit()
{
    Track t;
    Feed(t, P, 0, 20000, true, 0, 0, Const3000);
    CHECK(t.Stuck, "stuck first");
    Count c = Feed(t, P, 20100, 22000, true, 0, 0, [](uint32_t now) { return 3000.0f - 0.05f * (now - 20000); }); // 100 closer
    CHECK(c.freed == 0, "100 units closer: still stuck");
    c = Feed(t, P, 22100, 24000, true, 0, 0, [](uint32_t now) { return 3000.0f - 0.05f * (now - 20000); });     // 200 closer
    CHECK(c.freed == 1 && !t.Stuck, "150+ units closer than at the window start: freed");
}

static void BusyUnitsAreNotWatched()
{
    Track t;
    Feed(t, P, 0, 20000, true, 0, 0, Const3000);
    CHECK(t.Stuck, "stuck first");
    CHECK(Update(t, P, 20100, false, 0, 0, 3000.0f, 0, 0) == Event::Freed, "a fight or landing ends the episode");
    Count c = Feed(t, P, 20200, 90000, false, 0, 0, Const3000);
    CHECK(c.started == 0 && !t.Active, "fighting / landing / building: never stuck");
    c = Feed(t, P, 90100, 110000, true, 0, 0, Const3000);
    CHECK(c.started == 0, "less than a window after the fight: no verdict");
    CHECK(Update(t, P, 110100, true, 0, 0, 3000.0f, 0, 0) == Event::Started, "a full window after the fight: stuck");
}

static void ANewObjectiveStartsAgain()
{
    Track t;
    Feed(t, P, 0, 20000, true, 0, 0, Const3000);
    CHECK(t.Stuck, "stuck first");
    CHECK(Update(t, P, 20100, true, 100.0f, 0, 3000.0f, 0, 0) == Event::None, "objective moved 100: same objective");
    CHECK(Update(t, P, 20200, true, 1200.0f, 0, 3000.0f, 0, 0) == Event::Freed, "a new sector: episode over");
    CHECK(t.Active && t.GoalX == 1200.0f && t.N == 1, "watching the new objective from scratch");
}

static void FormationFollowers()
{
    const Params f = ParamsFor(true, 300.0f, 20000, 150.0f);
    CHECK(f.Follower && f.ArriveRadius == 900.0f, "follower: slot objective, 900 units");
    // the leader flies away at the follower's own speed: the slot stays 1500 ahead, the follower keeps moving
    Track t;
    Count c = Feed(t, f, 0, 60000, true, 0, 0, Const3000, [](uint32_t now) { return 0.1f * now; });
    CHECK(c.started == 0, "keeping up with a leader who flies away: not stuck");
    // the slot moves every frame: no new-objective reset for a follower
    Track u;
    for ( uint32_t now = 0; now <= 25000; now += 100 )
        Update(u, f, now, true, 0.1f * now, 0, 3000.0f, 0, 0);
    CHECK(u.Stuck, "held in place while its slot is 3000 away: stuck");
    // a follower that becomes a leader (own order) is a new objective
    CHECK(Update(u, P, 25100, true, 0, 0, 3000.0f, 0, 0) == Event::Freed, "slot -> own order: episode over");
}

static void SlowByDesignIsNotStuck()
{
    const Params slow = ParamsFor(false, 12.0f, 20000, 150.0f); // 12 units/s at full thrust: a quarter of a window = 60 units
    CHECK(std::fabs(slow.Progress - 60.0f) < 0.01f, "slow airship: 60 units of progress");
    Track t;
    Count c = Feed(t, slow, 0, 120000, true, 0, 0, [](uint32_t now) { return 5000.0f - 0.006f * now; }); // 6 units/s
    CHECK(c.started == 0, "6 units/s at a top speed of 12 is progress");
    CHECK(ParamsFor(false, 300.0f).Progress == 200.0f && ParamsFor(false, 300.0f).WindowMs == 30000, "the game's rules: 30 s, 200 units");
    CHECK(std::fabs(ParamsFor(false, 12.0f).Progress - 90.0f) < 0.01f, "slow airship under the game's rules: a quarter of 30 s at 12 units/s");
    CHECK(ProgressFor(P, 0.0f) == 1.0f, "no thrust at all: still needs to move");
    CHECK(ParamsFor(false, 300.0f, 30000, 250.0f).Progress == 250.0f && ParamsFor(false, 300.0f, 30000).WindowMs == 30000,
          "window and progress can be chosen");
}

static void SamplesAreThinnedAndBounded()
{
    Track t; // fed every 10 ms for 5 minutes: at most one sample per second, one window plus one kept
    for ( uint32_t now = 0; now <= 300000; now += 10 )
        Update(t, P, now, true, 0, 0, 3000.0f, 0, 0);
    CHECK(t.N >= 20 && t.N <= 22, "about one window of 1 s samples");
    CHECK((uint32_t)(300000 - t.S[0].t) >= P.WindowMs && (uint32_t)(300000 - t.S[1].t) < P.WindowMs, "S[0] is the last sample at or before the window start");
    Params five = P;
    five.SampleMs = 5000; // the game's own cadence: a check every 5 s
    Track g;
    int started = 0;
    for ( uint32_t now = 0; now <= 30000; now += 5000 )
        if ( Update(g, five, now, true, 0, 0, 3000.0f, 0, 0) == Event::Started )
            started = now;
    CHECK(started == 20000, "checked every 5 s: stuck at the first check a full window after the start");
}

static void ClockWrap()
{
    Track t;
    const uint32_t start = 0xFFFFFFFFu - 5000u;
    int started = 0;
    for ( uint32_t off = 0; off <= 19900u; off += 100 ) // (offsets: a loop over the times themselves would wrap)
        if ( Update(t, P, start + off, true, 0, 0, 3000.0f, 0, 0) == Event::Started )
            started++;
    CHECK(started == 0, "less than a window across the wrap");
    CHECK(Update(t, P, start + 20000u, true, 0, 0, 3000.0f, 0, 0) == Event::Started, "a full window across the wrap");
}

static void RearmStartsAFreshWindow()
{
    Track t;
    Feed(t, P, 0, 20000, true, 0, 0, Const3000);
    CHECK(t.Stuck, "stuck first");
    Rearm(t);
    CHECK(!t.Stuck && !t.Active && t.N == 0, "after a recovery: nothing remembered");
    Count c = Feed(t, P, 30000, 49900, true, 0, 0, Const3000);
    CHECK(c.started == 0, "a fresh window before the next verdict");
    CHECK(Update(t, P, 50100, true, 0, 0, 3000.0f, 0, 0) == Event::Started, "still stuck a full window later: the next recovery");
}

static void Choice()
{
    CHECK(Choose(true, false, false, 0.0f) == Action::Climb, "inside a host station's sphere: climb (never a move to another place)");
    CHECK(Choose(true, false, true, 3.0f) == Action::Climb, "UFO inside a station's sphere: climb too");
    CHECK(Choose(false, true, true, 3.0f) == Action::Climb, "way blocked: climb");
    CHECK(Choose(false, false, true, 1.0f) == Action::TurnToGoal, "UFO, clear way, facing 1 rad away: turn");
    CHECK(Choose(false, false, true, 0.15f) == Action::None, "UFO within the game's 0.2 rad dead band: nothing");
    CHECK(Choose(false, false, false, 2.0f) == Action::None, "helicopter or plane with a clear way: nothing");
}

static void ANewLeaderIsANewObjective()
{
    const Params f = ParamsFor(true, 300.0f, 20000, 150.0f);
    Track t;
    for ( uint32_t now = 0; now <= 19000; now += 100 )
        Update(t, f, now, true, 0.1f * now, 0, 3000.0f, 0, 0, 7);  // leader 7, held in place
    CHECK(!t.Stuck && t.Assignment == 7, "19 s under leader 7: no verdict yet");
    CHECK(Update(t, f, 19100, true, 1910.0f, 0, 3000.0f, 0, 0, 8) == Event::None && t.N == 1 && t.Assignment == 8,
          "another leader: the history starts again");
    int started = 0;
    for ( uint32_t now = 19200; now <= 39000; now += 100 )
        if ( Update(t, f, now, true, 0.1f * now, 0, 3000.0f, 0, 0, 8) == Event::Started )
            started = now;
    CHECK(started == 0, "less than a window under the new leader: still no verdict");
    // a sector order keeps its history while the order's objective stays within the progress distance
    Track g;
    for ( uint32_t now = 0; now <= 10000; now += 100 )
        Update(g, P, now, true, 0, 0, 3000.0f, 0, 0);
    CHECK(g.N > 1, "history gathered");
    Rearm(g); // what the game does on every real new order (SetTarget) and on a player's take-over or hand-back
    CHECK(!g.Active && g.N == 0, "a new order or a take-over: nothing remembered");
}

static void TheGamesOwnTrack()
{
    // the game checks about every 5 s and keeps 10 samples: a 30 s window fits, and the verdict comes
    const Params p = ParamsFor(false, 300.0f); // 30 s, 200 units
    GameTrack g;
    uint32_t started = 0;
    for ( uint32_t now = 0; now <= 60000; now += 5017 ) // (the game's timer fires just after 5 s)
        if ( Update(g, p, now, true, 0, 0, 3000.0f, 0, 0) == Event::Started )
            started = now;
    CHECK(started >= 30000 && started <= 35200, "stuck at the first check a full 30 s window after the start");
    CHECK(g.N <= GameTrack::Cap, "within its 10 samples");
    CHECK(sizeof(GameTrack) <= 256, "the game's track is small (every unit carries one; the test aids' 64-sample track is over 1 KB)");
}

static void UfoTurnSteps()
{
    float left = 1.0f, step = 0.0f;
    int frames = 0;
    while ( !TurnStep(left, 0.3f, &step) && frames < 10 )
        frames++;
    CHECK(frames == 3 && std::fabs(step - 0.1f) < 1e-5f, "1 rad at 0.3 rad per frame: 3 full steps, then the last 0.1");
    left = -0.5f;
    CHECK(!TurnStep(left, 0.3f, &step) && std::fabs(step + 0.3f) < 1e-6f, "turns the other way too");
    CHECK(TurnStep(left, 0.3f, &step) && std::fabs(step + 0.2f) < 1e-6f && left == 0.0f, "and ends exactly");
}

static void CancelConditions()
{
    Claim c;
    c.GoalX = 1000.0f; c.GoalZ = -2000.0f; c.Follower = false; c.Leader = 7; c.Owner = 1;
    const float pr = 150.0f;
    CHECK(StillValid(c, true, true, false, 1000.0f, -2000.0f, 7, 1, pr), "same objective, free to fly: carries on");
    CHECK(StillValid(c, true, true, false, 1100.0f, -2000.0f, 9, 1, pr), "objective moved 100, leader irrelevant for a sector: carries on");
    CHECK(!StillValid(c, false, true, false, 1000.0f, -2000.0f, 7, 1, pr), "switch off / network game: cancelled");
    CHECK(!StillValid(c, true, false, false, 1000.0f, -2000.0f, 7, 1, pr), "player takes over, fight, landing, docking, retreat, death, beam (not watched): cancelled");
    CHECK(!StillValid(c, true, true, false, 2400.0f, -2000.0f, 7, 1, pr), "new objective: cancelled");
    CHECK(!StillValid(c, true, true, false, 1000.0f, -2000.0f, 7, 2, pr), "captured (other owner): cancelled");
    CHECK(!StillValid(c, true, true, true, 1000.0f, -2000.0f, 7, 1, pr), "own order -> formation slot: cancelled");
    Claim f = c;
    f.Follower = true;
    CHECK(StillValid(f, true, true, true, 5000.0f, 0.0f, 7, 1, pr), "slot moved with the same leader: carries on");
    CHECK(!StillValid(f, true, true, true, 5000.0f, 0.0f, 8, 1, pr), "another leader: cancelled");
    CHECK(!StillValid(f, true, true, false, 1000.0f, -2000.0f, 7, 1, pr), "formation slot -> own order: cancelled");
}

static void TheSwitch()
{
    CHECK(!FlyerRecovery::Choice(), "default off: classic flight unless the player switches it on");
    CHECK(std::string(FlyerRecovery::Key(true)) == "on" && std::string(FlyerRecovery::Key(false)) == "off", "profile values");
    CHECK(FlyerRecovery::FromKey("on") && FlyerRecovery::FromKey(" ON ") && FlyerRecovery::FromKey("yes") && FlyerRecovery::FromKey("1"), "on spellings");
    CHECK(!FlyerRecovery::FromKey("off") && !FlyerRecovery::FromKey("") && !FlyerRecovery::FromKey("anything"), "anything else is off");
    CHECK(FlyerRecovery::Allowed(true, false, false), "on, single player, desktop: active");
    CHECK(!FlyerRecovery::Allowed(false, false, false), "off: never");
    CHECK(!FlyerRecovery::Allowed(true, true, false), "network game: never");
    CHECK(!FlyerRecovery::Allowed(true, false, true), "VR build (Quest, desktop VR): never");
    CHECK(!FlyerRecovery::Active(false), "by default: not active");
    FlyerRecovery::SetChoice(true);
    CHECK(FlyerRecovery::Active(false) == !FlyerRecovery::VRBuild, "switched on: active unless a VR build");
    CHECK(!FlyerRecovery::Active(true), "switched on, network game: not active");
    FlyerRecovery::SetChoice(false);
}

int main()
{
    NormalFlightIsNeverStuck();
    HoveringAgainstAWallIsStuck();
    ClosingInAfterADetourIsNotStuck();
    CirclingOutsideTheObjectiveIsStuck();
    CirclingInsideTheObjectiveIsArrived();
    CreepingCountsOnlyRealProgress();
    ProgressInTheWindowFreesAStuckUnit();
    BusyUnitsAreNotWatched();
    ANewObjectiveStartsAgain();
    FormationFollowers();
    SlowByDesignIsNotStuck();
    SamplesAreThinnedAndBounded();
    ClockWrap();
    RearmStartsAFreshWindow();
    Choice();
    ANewLeaderIsANewObjective();
    TheGamesOwnTrack();
    UfoTurnSteps();
    CancelConditions();
    TheSwitch();
    std::printf("flyer_stuck_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
