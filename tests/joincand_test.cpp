// A guest's join over two ways (src/netlib/joincand.h): IPv6 first, IPv4 as well from 250 ms on, the first challenge
// decides, the losing way is never taken again. Pure logic with a clock passed in. Addresses from the documentation
// ranges. Build (also with -fsanitize=address,undefined):
//   c++ -std=c++14 -Wall -Isrc tests/joincand_test.cpp -o joincand_test
#include <cstdio>
#include <cstring>

#include "netlib/joincand.h"
#include "home_join.h"

using namespace ZNDNet;

static int g_checks = 0, g_failed = 0;
static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        fprintf(stderr, "FAIL %s\n", what);
    }
}

static NetAddr A6(const char *t, uint16_t port)
{
    NetAddr a;
    a.family = 6;
    Parse6(t, strlen(t), a.ip);
    a.SetPort(port);
    return a;
}

int main()
{
    const NetAddr v6 = A6("2001:db8:1:2::5", 61234), v4 = NetAddr::V4(198u << 24 | 51u << 16 | 100u << 8 | 7u, 61234);
    const NetAddr other4 = NetAddr::V4(198u << 24 | 51u << 16 | 100u << 8 | 8u, 61234);

    // a join that timed out: the system refused the game's sends only when an IPv4 send was refused, or the IPv6 sends
    // were and nothing went by IPv4 (a system without IPv6 refuses those while IPv4 leaves: "no answer", not "refused")
    {
        Check(!JoinSendsRefused(0, 0, 0), "no refused send: no answer");
        Check(!JoinSendsRefused(0, 5, 5), "IPv6 refused, IPv4 sent: no answer");
        Check(JoinSendsRefused(5, 0, 0), "IPv4 refused: the system refused the sends");
        Check(JoinSendsRefused(3, 2, 0) && JoinSendsRefused(3, 2, 4), "some IPv4 sends refused: refused");
        Check(JoinSendsRefused(0, 0, 4), "IPv6 alone, refused: refused");
    }

    // order: IPv6 first whatever the list's order; at most one of each family
    {
        JoinCandidates c;
        const NetAddr list[] = {v4, other4, v6, A6("2001:db8::9", 1)};
        c.Begin(list, 4, 1000);
        Check(c.Count() == 2 && SameAddr(c.cand[0], v6) && SameAddr(c.cand[1], v4), "IPv6 first, then the first IPv4; one of each");
        Check(SameAddr(c.Current(), v6) && !c.Decided(), "before a decision the join goes to IPv6");
    }

    // timing: IPv6 from 0, IPv4 from 250 ms; the IPv4 way's first handshake is due once, at 250 ms
    {
        JoinCandidates c;
        const NetAddr list[] = {v4, v6};
        c.Begin(list, 2, 1000);
        Check(c.Live(0, 1000) && !c.Live(1, 1000), "t=0: IPv6 only");
        Check(!c.FallbackDue(1000) && !c.FallbackDue(1249), "t<250 ms: no IPv4 handshake yet");
        Check(!c.Live(1, 1249) && c.Live(1, 1250), "IPv4 joins in at 250 ms");
        Check(c.FallbackDue(1250) && !c.FallbackDue(1260) && !c.FallbackDue(5000), "the IPv4 way's first handshake: due once");
        Check(c.Live(0, 3000) && c.Live(1, 3000), "both ways keep the usual resend cadence until a decision");
    }

    // before a decision packets from both ways are taken, from nothing else; the first challenge wins
    {
        JoinCandidates c;
        const NetAddr list[] = {v6, v4};
        c.Begin(list, 2, 0);
        Check(c.Takes(v6) && c.Takes(v4) && !c.Takes(other4) && !c.Takes(A6("2001:db8:1:2::6", 61234)),
              "before a decision: from either way, from no one else");
        NetAddr wrongPort = v4;
        wrongPort.SetPort(61235);
        Check(!c.Takes(wrongPort) && !c.Choose(wrongPort) && !c.Decided(), "another port is not the host");
        Check(c.Choose(v4) && c.Decided() && SameAddr(c.Current(), v4), "IPv6 gave nothing in time: the IPv4 challenge decides");
        Check(!c.Choose(v6) && SameAddr(c.Current(), v4), "a later IPv6 challenge does not change it");
        Check(c.Takes(v4) && !c.Takes(v6), "after the decision the losing way is never taken again");
        Check(c.Live(1, 10) && !c.Live(0, 99999), "after the decision handshakes go to the winner only");
        Check(!c.FallbackDue(99999), "no fallback after a decision");
    }
    {
        JoinCandidates c;
        const NetAddr list[] = {v6, v4};
        c.Begin(list, 2, 0);
        Check(c.Choose(v6) && SameAddr(c.Current(), v6) && !c.Takes(v4), "IPv6 answers first: IPv6, IPv4 dropped");
        Check(!c.FallbackDue(250) && !c.Live(1, 250), "IPv6 answered within 250 ms: IPv4 is never tried");
    }

    // one address (every IPv4-only code): exactly the single way, from the start, no fallback
    {
        JoinCandidates c;
        c.Begin(&v4, 1, 0);
        Check(c.Count() == 1 && c.Live(0, 0) && !c.Live(1, 0) && !c.FallbackDue(1000), "one address: no second way");
        Check(c.Takes(v4) && !c.Takes(other4) && c.Choose(v4) && c.Takes(v4), "one address: only its packets, before and after");
    }

    // nothing usable: no candidate, nothing taken
    {
        JoinCandidates c;
        NetAddr none;
        c.Begin(&none, 1, 0);
        Check(c.Count() == 0 && !c.Takes(none) && !c.Live(0, 0) && !c.Choose(v4), "no usable address: nothing tried or taken");
    }

    // the home-network address of an internet invite: held back (no handshake, no packet taken, never chosen) until
    // released, then tried at once beside the others; the first challenge still decides
    {
        const NetAddr home = NetAddr::V4(192u << 24 | 168u << 16 | 1u << 8 | 20u, 61234);
        JoinCandidates c;
        c.Begin(&v4, 1, 1000, &home);
        Check(c.Count() == 2 && c.held == 1 && SameAddr(c.cand[1], home), "outside IPv4, the home address held last");
        Check(c.Live(0, 1000) && !c.Live(1, 1000) && !c.Live(1, 99999), "held: no handshake to the home address");
        Check(!c.FallbackDue(1250) && !c.FallbackDue(5000), "a held address is no fallback way");
        Check(!c.Takes(home) && !c.Choose(home) && !c.Decided(), "held: its packets are not taken, its challenge chooses nothing");
        Check(!c.ReleaseDue(), "nothing due before the release");
        c.Release();
        Check(c.Live(1, 1001) && c.Takes(home) && c.Takes(v4), "released: the home address takes part at once");
        Check(c.ReleaseDue() && !c.ReleaseDue(), "its first handshake is due once");
        Check(c.Choose(home) && c.Decided() && c.chosen == c.held && SameAddr(c.Current(), home), "the home network answered first: chosen");
        Check(!c.Takes(v4) && !c.Live(0, 2000) && !c.ReleaseDue(), "the outside way is dropped");
    }
    {
        // with IPv6: IPv6 first, IPv4 from 250 ms, the home address held; the outside address answering first wins
        const NetAddr home = NetAddr::V4(10u << 24 | 5, 61234);
        JoinCandidates c;
        const NetAddr list[] = {v4, v6};
        c.Begin(list, 2, 0, &home);
        Check(c.Count() == 3 && SameAddr(c.cand[0], v6) && SameAddr(c.cand[1], v4) && c.held == 2, "IPv6, IPv4, then the held home address");
        Check(c.FallbackDue(250), "the IPv4 way still starts at 250 ms");
        c.Release();
        Check(c.Choose(v4) && !c.Takes(home) && !c.ReleaseDue(), "IPv4 answered first: the home address is dropped, nothing more sent to it");
    }
    {
        // a held address that is one of the others is left out; without one nothing changes
        JoinCandidates c;
        c.Begin(&v4, 1, 0, &v4);
        Check(c.Count() == 1 && c.held == -1, "the same address is not held twice");
        c.Release();
        Check(!c.ReleaseDue(), "release without a held address: nothing due");
        JoinCandidates d;
        const NetAddr none;
        d.Begin(&v4, 1, 0, &none);
        Check(d.Count() == 1 && d.held == -1, "no family: not held");
    }

    // the real sequence of a guest in ANOTHER home whose private network uses the same numbers as the host's (both
    // 192.168.1.x): the join starts with the home address held, the outside-address answer comes late (6 s) and says
    // another home; a second, even later answer that matches is ignored (the decision is made once). From the start to
    // the end of the guest's wait (120 s): not one handshake to the home address, not one packet from it taken, and the
    // home game's challenge chooses nothing. Then the same with a matching first answer (one home) and with no answer at
    // all (no internet): the home address is tried
    {
        const uint32_t outside = 198u << 24 | 51u << 16 | 100u << 8 | 7u, mine = outside + 1;
        const uint32_t homeIp = 192u << 24 | 168u << 16 | 1u << 8 | 20u;
        const NetAddr home = NetAddr::V4(homeIp, 61234);   // (this guest is 192.168.1.33)
        auto run = [&](int verdictAt, bool answered, uint32_t ip, int lateAt, uint32_t lateIp, int *homeSends, int *homeTaken) {
            JoinCandidates c;
            c.Begin(&v4, 1, 0, &home);
            HomeJoin::Decision d;
            d.Begin(homeIp, outside);
            *homeSends = *homeTaken = 0;
            for ( uint64_t t = 0; t <= 120000; t += 100 )
            {
                if ( (int)t == verdictAt && d.Verdict(answered, ip) )
                    c.Release();
                if ( (int)t == lateAt && d.Verdict(true, lateIp) )
                    c.Release();
                for ( int i = 0; i < c.Count(); i++ )
                    if ( c.Live(i, t) && SameAddr(c.cand[i], home) && t % 1000 == 0 )
                        (*homeSends)++;
                if ( c.ReleaseDue() )
                    (*homeSends)++;
                // the other home's game answers every 100 ms (a challenge from the home address)
                if ( c.Takes(home) )
                {
                    (*homeTaken)++;
                    c.Choose(home);
                }
            }
            return c.Decided();
        };
        int sends = 0, taken = 0;
        const bool chosen = run(6000, true, mine, 12000, outside, &sends, &taken);
        Check(sends == 0 && taken == 0 && !chosen, "another home, same private numbers, late answer: no home sends, no home packets, to the end");
        run(-1, true, 0, -1, 0, &sends, &taken);
        Check(sends == 0 && taken == 0, "no answer ever comes: the home address stays held to the end");
        run(6000, true, 0, -1, 0, &sends, &taken);
        Check(sends == 0 && taken == 0, "an answer without a usable address: held");
        run(6000, true, outside, -1, 0, &sends, &taken);
        Check(sends > 0 && taken > 0, "one home (the answer is the invite's address): the home address is tried");
        run(6000, false, 0, -1, 0, &sends, &taken);
        Check(sends > 0 && taken > 0, "no internet (no server answered): the home address is tried");
    }

    printf("joincand_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
