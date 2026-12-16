// Unit tests for src/coop_stats.h (usage stats v4, co-op values), no game data needed.
//   c++ -std=c++14 -Wall -Isrc tests/coop_stats_test.cpp -o t
// Covers: the reach line as a stats value (every NetPunch::Reach with the two options and "no internet"), the join
// routes, and every refusal the status line tells as a join outcome. Only the value functions are used here (the
// page's hook functions call the stats runtime and are covered by tests/usage_stats_v4_test.cpp).
#include "coop_stats.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static bool Is(const char *a, const char *b) { return a && b && !strcmp(a, b); }

static void TestReach()
{
    using namespace NetPunch;
    // still checking: nothing known, nothing recorded
    CHECK(Is(CoopStats::Reach(REACH_CHECKING, true, true, false), ""));
    CHECK(Is(CoopStats::Reach(REACH_CHECKING, false, false, true), ""));
    // the lobby line's own three cases
    CHECK(Is(CoopStats::Reach(REACH_ROUTER, true, true, false), "direct"));
    CHECK(Is(CoopStats::Reach(REACH_ROUTER, true, false, true), "direct"));     // the router wins over a failed STUN
    CHECK(Is(CoopStats::Reach(REACH_CODES, false, true, false), "reply"));
    CHECK(Is(CoopStats::Reach(REACH_CODES, true, true, true), "reply"));       // IPv6 reply with no IPv4 STUN answer
    // both outside options off: off, whatever else
    CHECK(Is(CoopStats::Reach(REACH_NOAUTO, false, false, false), "off"));
    CHECK(Is(CoopStats::Reach(REACH_NOAUTO, false, false, true), "off"));
    // no STUN answer at all and nothing forwarded: home only
    CHECK(Is(CoopStats::Reach(REACH_NOAUTO, true, true, true), "home_only"));
    CHECK(Is(CoopStats::Reach(REACH_NOAUTO, false, true, true), "home_only"));
    // an inner router forwards the port: the internet is there, friends may still not get in
    CHECK(Is(CoopStats::Reach(REACH_INNER, true, true, true), "blocked"));
    // STUN not asked (option off): the internet cannot be judged
    CHECK(Is(CoopStats::Reach(REACH_NOAUTO, true, false, true), "blocked"));
    CHECK(Is(CoopStats::Reach(REACH_NOAUTO, true, false, false), "blocked"));
    CHECK(Is(CoopStats::Reach(REACH_NOAUTO, true, true, false), "blocked"));   // e.g. a router that gives a new port each time
    CHECK(Is(CoopStats::Reach(REACH_INNER, true, false, false), "blocked"));
}

static void TestRoute()
{
    CHECK(Is(CoopStats::Route(true, true, true), "link"));
    CHECK(Is(CoopStats::Route(false, true, true), "paste"));
    CHECK(Is(CoopStats::Route(true, false, true), "typed"));      // a link's code edited afterwards
    CHECK(Is(CoopStats::Route(false, false, true), "typed"));
    CHECK(Is(CoopStats::Route(false, false, false), "address"));
    CHECK(Is(CoopStats::Route(true, false, false), "address"));
}

static void TestOutcome()
{
    using namespace NetJoin;
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_NO_ANSWER, false), "no_answer"));
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_NONE, false), "no_answer"));        // nothing came back at all
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_FULL, false), "full"));
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_STARTED, false), "started"));
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_VERSION, false), "version"));
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_SECRET, false), "stale_invite"));
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_DATA, false), "other"));
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_NAME, false), "other"));
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_SEND_FAILED, false), "other"));
    CHECK(Is(CoopStats::JoinOutcome(200, false), "other"));                    // a number this version does not know
    CHECK(Is(CoopStats::JoinOutcome(REFUSE_FULL, true), "other"));             // not a co-op mission
}

int main()
{
    TestReach();
    TestRoute();
    TestOutcome();
    printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
