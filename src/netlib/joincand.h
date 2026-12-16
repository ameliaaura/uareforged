#ifndef ZNDNET_JOINCAND_H_INCLUDED
#define ZNDNET_JOINCAND_H_INCLUDED

#include <atomic>
#include <cstdint>

#include "netaddr.h"

// A guest's join to a host it may reach two ways (an invite code with an IPv6 and an IPv4 address): IPv6 first, IPv4
// as well from kFallbackMs on when no challenge has come yet, and the first challenge decides. Both ways keep the
// join's usual cadence (a handshake a second); the host's challenge is stateless (src/netlib/single.cpp HandleJoin),
// so the way that loses never held a seat, and from then on nothing from it is taken. Pure logic: the transport passes
// the time (tests/joincand_test.cpp).
//
// A third address may come with them, held back at first: the host's home-network address from an internet invite
// (src/invite_code.h sub-kinds 3 and 4). It takes no handshakes and no packets until the page releases it (it learnt
// that this computer is in the host's home: src/coop_page.cpp Join), then it races the others the same way.
//
// Threads: Begin() before the transport's threads start; afterwards the update thread calls Choose() and the receive
// thread Takes(): `chosen` and `released` are the only fields that change, and they are atomic (Release() may come from
// the game's own thread).
namespace ZNDNet
{

// A join that timed out: did this computer's own system refuse its sends (REFUSE_SEND_FAILED) rather than nothing
// answering (REFUSE_NO_ANSWER)? A guest given an IPv4 and an IPv6 address of its host sends to both, and a system
// without IPv6 refuses the IPv6 sends while the IPv4 ones leave: only a refused IPv4 send, or refused IPv6 sends with
// no IPv4 send at all, mean the system blocked the game
inline bool JoinSendsRefused(uint32_t failed4, uint32_t sent4, uint32_t failed6)
{
    return failed4 > 0 || (failed6 > 0 && sent4 == 0);
}

struct JoinCandidates
{
    enum { kMax = 3 };
    static constexpr uint64_t kFallbackMs = 250;

    NetAddr cand[kMax];
    int n = 0;
    uint64_t start = 0;
    std::atomic<int> chosen{-1};
    bool secondStarted = false;   // (update thread)
    int held = -1;                // the held address's index (-1: none)
    std::atomic<bool> released{false};
    bool releaseSent = false;     // (update thread)

    // at most one address of each family, IPv6 first; anything else (no family, a second of one family) is left out.
    // `hold`: an IPv4 address held back until Release (left out when it is one of the others)
    void Begin(const NetAddr *list, int count, uint64_t now, const NetAddr *hold = nullptr)
    {
        n = 0;
        chosen = -1;
        secondStarted = false;
        held = -1;
        released = false;
        releaseSent = false;
        start = now;
        for ( int fam : {6, 4} )
            for ( int i = 0; i < count; i++ )
                if ( list[i].family == fam && n < kMax )
                {
                    cand[n++] = list[i];
                    break;
                }
        if ( hold && hold->Is4() && n < kMax )
        {
            for ( int i = 0; i < n; i++ )
                if ( SameAddr(cand[i], *hold) )
                    return;
            held = n;
            cand[n++] = *hold;
        }
    }

    int Count() const { return n; }
    bool Decided() const { return chosen >= 0; }
    bool Held(int i) const { return i == held && !released; }

    // the held address takes part from now on (no-op without one, or once a way was chosen)
    void Release() { released = true; }

    // true once, at the first look after Release with no decision yet: the held address's first handshake is due now
    bool ReleaseDue()
    {
        if ( held < 0 || !released || releaseSent || chosen >= 0 )
            return false;
        releaseSent = true;
        return true;
    }

    // the address the join goes to now: the chosen one, else the first (IPv6 when there is one)
    const NetAddr &Current() const
    {
        const int c = chosen;
        return cand[c >= 0 ? c : 0];
    }

    // does candidate i take handshakes now? Before a decision: the first from the start, the held one once released, the
    // second from kFallbackMs
    // on; after it: only the chosen one
    bool Live(int i, uint64_t now) const
    {
        if ( i < 0 || i >= n )
            return false;
        const int c = chosen;
        if ( c >= 0 )
            return i == c;
        if ( Held(i) )
            return false;
        return i == 0 || i == held || now >= start + kFallbackMs;
    }

    // true once, at the first look at or after kFallbackMs with no decision: the second address's first handshake is
    // due now (not only at the next second's resend)
    bool FallbackDue(uint64_t now)
    {
        if ( chosen >= 0 || n - (held >= 0 ? 1 : 0) < 2 || secondStarted || now < start + kFallbackMs )
            return false;
        secondStarted = true;
        return true;
    }

    // a packet from `from`: is it from the host? Before a decision: from either candidate; after: only the chosen one
    bool Takes(const NetAddr &from) const
    {
        const int c = chosen;
        if ( c >= 0 )
            return SameAddr(from, cand[c]);
        for ( int i = 0; i < n; i++ )
            if ( !Held(i) && SameAddr(from, cand[i]) )
                return true;
        return false;
    }

    // the host's challenge came from `from`: the first one decides. True when `from` is (now) the chosen address
    bool Choose(const NetAddr &from)
    {
        const int c = chosen;
        if ( c >= 0 )
            return SameAddr(from, cand[c]);
        for ( int i = 0; i < n; i++ )
            if ( !Held(i) && SameAddr(from, cand[i]) )
            {
                chosen = i;
                return true;
            }
        return false;
    }
};

}

#endif
