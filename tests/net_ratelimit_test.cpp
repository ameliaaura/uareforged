// One full-update request/answer per player per gap (src/net_ratelimit.h), and the summary comparison in 64 bits
// (src/net_digest.h). No SDL.   c++ -std=c++14 -Wall -Isrc tests/net_ratelimit_test.cpp -o net_ratelimit_test
#include "net_ratelimit.h"
#include "net_digest.h"

#include <climits>
#include <cstdio>
#include <string>

static int g_checks = 0, g_failed = 0;
static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok ) { g_failed++; printf("FAIL: %s\n", what); }
}

int main()
{
    NetRateLimit::Gap g;
    int answered = 0;
    for (uint32_t t = 0; t < 10000; t += 10)          // a flood: one request every 10 ms for 10 s
        if ( g.Allow("BRAVO", 1000 + t, 2000) )
            answered++;
    Check(answered == 5, "request flood: one answer per 2 s (5 in 10 s)");
    Check(g.Allow("ALPHA", 1000, 2000), "another player is not held back by the first");
    Check(!g.Allow("ALPHA", 2999, 2000) && g.Allow("ALPHA", 3000, 2000), "exactly at the gap");
    NetRateLimit::Gap w;
    Check(w.Allow("X", 0xFFFFFF00u, 2000) && !w.Allow("X", 0x00000100u, 2000), "clock wrap: still within the gap");
    Check(w.Within("X", 0x00000100u, 15000) && !w.Within("Y", 5, 15000), "asked within the window");
    w.Forget("X");
    Check(!w.Within("X", 0x00000100u, 15000), "forgotten after use");
    NetRateLimit::Gap m;
    for (int i = 0; i < 1000; i++)
        m.Allow("P" + std::to_string(i), 0, 2000);
    Check(m.last.size() <= NetRateLimit::kMaxKeys, "remembered keys are bounded");

    // summary values anywhere in the int range: no overflow in the comparison
    NetDigest::State a, b;
    a.energy[6] = INT_MAX; b.energy[6] = INT_MIN;
    Check(NetDigest::Compare(a, b, 6).diff & NetDigest::DIFF_ENERGY, "INT_MAX vs INT_MIN is out of step, no overflow");
    b.energy[6] = INT_MAX - 5;
    Check(NetDigest::Compare(a, b, 6).InStep(), "near INT_MAX: in step");

    // log lines a sender can trigger: the first 20, then every 1000th
    NetRateLimit::LogLine line;
    int printed = 0;
    for (int i = 0; i < 100000; i++)
        printed += line.Take() ? 1 : 0;
    Check(printed == 20 + 100, "100,000 refused messages print 120 lines");

    printf("net_ratelimit_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
