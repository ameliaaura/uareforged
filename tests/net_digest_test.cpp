// State summary of a network game (src/net_digest.h): comparing two views, when to ask for an update. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/net_digest_test.cpp -o net_digest_test
#include "net_digest.h"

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
    using namespace NetDigest;
    State a;
    a.units[1] = 60; a.units[6] = 74;
    a.energy[1] = 250000; a.energy[6] = 180000;
    a.sectors[0] = 168; a.sectors[1] = 324; a.sectors[6] = 425;
    State b = a;

    Check(Compare(a, b, 6).InStep(), "equal views are in step");
    b.units[6] = 76;
    Check(Compare(a, b, 6).InStep(), "a squad in flight (2 units) is within the tolerance");
    b.units[6] = 90;
    Check(Compare(a, b, 6).diff == DIFF_UNITS, "16 units apart is out of step");
    Check(Compare(a, b, 1).InStep(), "units of a third owner are not judged by this sender");
    b = a;
    b.energy[6] = 150000;
    Check(Compare(a, b, 6).diff == DIFF_ENERGY, "station energy 17% apart");
    b.energy[6] = 175000;
    Check(Compare(a, b, 6).InStep(), "station energy 3% apart is fine");
    b = a;
    b.sectors[1] = 320; b.sectors[6] = 429;
    Result r = Compare(a, b, 6);
    Check((r.diff & DIFF_SECTORS) && r.sectorOwner == 1, "sector views split (owner 1 first)");
    b.sectors[1] = 322; b.sectors[6] = 427;
    Check(Compare(a, b, 6).InStep(), "two sectors changing hands in the same second are fine");
    Check(Compare(a, a, 0).InStep() && Compare(a, a, 9).InStep(), "owner 0 or out of range: only sectors judged");

    Tracker t;
    b = a;
    b.units[6] = 90;
    const Result off = Compare(a, b, 6), on = Compare(a, a, 6);
    Check(!t.Feed(6, off), "one summary out of step: no update yet");
    Check(t.Feed(6, off), "two in a row: request an update");
    Check(!t.Feed(6, off), "the strike count starts again after a request");
    Check(!t.Feed(6, on) && !t.Feed(6, off), "a summary in step resets the strikes");
    Check(t.resyncs == 1 && t.inStep == 1 && t.outOfStep == 4, "counters");
    b = a;
    b.sectors[1] = 300;
    const Result sec = Compare(a, b, 6);
    Check(!t.Feed(6, sec) && !t.Feed(6, sec) && t.sectorSplits == 2, "sector splits are counted, never resynced");
    Check(!t.Feed(0, off) && !t.Feed(12, off), "no request for owner 0 or out of range");

    printf("net_digest_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
