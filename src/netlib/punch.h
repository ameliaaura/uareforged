#ifndef ZNDNET_PUNCH_H_INCLUDED
#define ZNDNET_PUNCH_H_INCLUDED

// Opening the way between two games behind home routers, without router setup (src/netlib/rendezvous.h).
//
// The friend's game (the guest) knows the host's outside address from the invite code and sends its join handshake
// there once a second (src/netlib/client.cpp), which opens the guest's router for the host's answers. The host's router
// drops those until the host's game has sent something to the guest's outside address: the guest's reply code gives it,
// and the host's game then sends small "punch" datagrams there (Schedule below). Once a datagram from the guest gets in,
// the normal join runs over that path unchanged: challenge and echo, session token, and the join key (a punched path is
// a source outside the home: src/netlib/netsecure.h HomeSource, so the key is needed).
//
// A punch datagram is 8 bytes: 0x40 'U' 'A' 'P' 0x01 0 0 0. The first byte is no flag combination the transport takes
// (src/netlib/inpacket.h refuses it), so a game that gets one outside a punch drops it. A game never answers a punch:
// the host sends at most kMaxSends of them, only to the address a reply code named (pasted by its player, and made with
// this game's join key: src/reply_code.h), within kWindowMs, and the guest sends nothing in answer to anything but its
// own join. No SDL here (tests/punch_test.cpp).

#include "netaddr.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ZNDNet
{
namespace Punch
{

enum : uint32_t
{
    kPacketLen = 8,
    kFastMs = 200,        // one datagram every 200 ms for the first 2 s (both sides often start within a second) ...
    kFastFor = 2000,
    kSlowMs = 1000,       // ... then one a second
    kWindowMs = 20000,    // and none after 20 s: the way did not open
    kMaxSends = 30,       // 10 fast + 18 slow fit; a hard bound whatever the clock does
};

inline void EncodePacket(uint8_t out[kPacketLen])
{
    static const uint8_t p[kPacketLen] = {0x40, 'U', 'A', 'P', 0x01, 0, 0, 0};
    memcpy(out, p, kPacketLen);
}

inline bool IsPacket(const uint8_t *d, size_t len)
{
    uint8_t p[kPacketLen];
    EncodePacket(p);
    return d && len == kPacketLen && memcmp(d, p, kPacketLen) == 0;
}

// The host's side of one friend's punch: when to send, and how it ended.
class Schedule
{
public:
    enum State { IDLE, OPENING, OPEN, FAILED };

    // (fastMs / slowMs: the spacing; tests shorten it to show the hard bound kMaxSends holds on its own)
    void Start(uint64_t now, uint32_t ip, uint16_t port, uint32_t fastMs = kFastMs, uint32_t slowMs = kSlowMs,
               const NetAddr &six = {}, const NetAddr &local = {})
    {
        state = OPENING;
        fastGap = fastMs;
        slowGap = slowMs;
        peer6 = six;
        source6 = local;
        peerIp = ip;
        peerPort = port;
        startAt = now;
        sends = 0;
        nextAt = now;
    }
    void Stop() { state = IDLE; }

    // true: send one punch datagram to Peer() now
    bool Due(uint64_t now)
    {
        if ( state != OPENING )
            return false;
        if ( now - startAt >= kWindowMs || sends >= kMaxSends )
        {
            state = FAILED;
            return false;
        }
        if ( now < nextAt )
            return false;
        sends++;
        nextAt = now + (now - startAt < kFastFor ? fastGap : slowGap);
        return true;
    }

    // no send now (the overall bound has no room): only end the schedule once its window or its count is used up
    void Expire(uint64_t now)
    {
        if ( state == OPENING && (now - startAt >= kWindowMs || sends >= kMaxSends) )
            state = FAILED;
    }

    // a datagram came from the peer's address and port: the way is open (no more punches)
    void Heard()
    {
        if ( state == OPENING || state == FAILED )
            state = OPEN;
    }

    State Now() const { return state; }
    uint32_t PeerIp() const { return peerIp; }
    uint16_t PeerPort() const { return peerPort; }
    uint32_t Sends() const { return sends; }
    bool Is(uint32_t ip, uint16_t port) const { return ip && state != IDLE && ip == peerIp && port == peerPort; }
    bool Is6(const NetAddr &a) const { return state != IDLE && a.Is6() && SameAddr(a, peer6); }
    const NetAddr &Six() const { return peer6; }
    const NetAddr &Source() const { return source6; }
    // A dual reply has one seat and one budget. Alternate families until one succeeds.
    bool Send6() const { return peer6.Is6() && (!peerIp || (sends & 1)); }

private:
    State state = IDLE;
    NetAddr peer6, source6;
    uint32_t peerIp = 0;
    uint16_t peerPort = 0;
    uint64_t startAt = 0, nextAt = 0;
    uint32_t sends = 0;
    uint32_t fastGap = kFastMs, slowGap = kSlowMs;
};

// The host's punches to every friend whose reply code is pending: one Schedule per free seat (at most kMaxPending), each
// with its own bounds above, and a hard bound over all of them together: never more than kMaxTotal datagrams in any
// kWindowMs, however many codes are pasted again and again.
class Set
{
public:
    enum : uint32_t
    {
        kMaxPending = 3,                        // a host and 3 friends: one pending code per free seat
        kMaxTotal = kMaxPending * kMaxSends,    // all of them together, in any kWindowMs
    };
    enum StartResult { STARTED, RESTARTED, FULL };

    // a friend's code: its own Schedule (the same friend again: started again). `limit`: how many may be opening at
    // once (the free seats; at most kMaxPending). FULL: as many are opening already (nothing changes)
    StartResult Start(uint64_t now, uint32_t ip, uint16_t port, uint32_t limit, uint32_t fastMs = kFastMs, uint32_t slowMs = kSlowMs,
               const NetAddr &six = {}, const NetAddr &local = {})
    {
        if ( limit > kMaxPending )
            limit = kMaxPending;
        for ( uint32_t i = 0; i < kMaxPending; i++ )
            if ( s[i].Is(ip, port) || s[i].Is6(six) )
            {
                if ( s[i].Now() != Schedule::OPENING && Opening() >= limit )
                    return FULL;
                s[i].Start(now, ip, port, fastMs, slowMs, six, local);
                order[i] = ++serial;
                return RESTARTED;
            }
        if ( Opening() >= limit )
            return FULL;
        // a free slot, else the oldest that is no longer opening (its way opened or failed)
        int pick = -1;
        for ( uint32_t i = 0; i < kMaxPending && pick < 0; i++ )
            if ( s[i].Now() == Schedule::IDLE )
                pick = (int)i;
        if ( pick < 0 )
            for ( uint32_t i = 0; i < kMaxPending; i++ )
                if ( s[i].Now() != Schedule::OPENING && (pick < 0 || order[i] < order[pick]) )
                    pick = (int)i;
        if ( pick < 0 )
            return FULL;
        s[pick].Start(now, ip, port, fastMs, slowMs, six, local);
        order[pick] = ++serial;
        return STARTED;
    }
    void Stop()
    {
        for ( uint32_t i = 0; i < kMaxPending; i++ )
            s[i].Stop();
    }
    uint32_t Opening() const
    {
        uint32_t n = 0;
        for ( uint32_t i = 0; i < kMaxPending; i++ )
            n += s[i].Now() == Schedule::OPENING;
        return n;
    }

    // the punches due now: send(ip, port) for each; the overall bound holds whatever the schedules say
    template <class F> void Due(uint64_t now, F &&send)
    {
        DuePeer(now, [&](const Schedule &sc) { send(sc.PeerIp(), sc.PeerPort()); });
    }

    template <class F> void DuePeer(uint64_t now, F &&send)
    {
        for ( uint32_t i = 0; i < kMaxPending; i++ )
        {
            if ( s[i].Now() != Schedule::OPENING )
                continue;
            if ( !Room(now) )
            {
                s[i].Expire(now);
                continue;
            }
            if ( s[i].Due(now) )
            {
                sentAt[head] = now;
                head = (head + 1) % kMaxTotal;
                if ( used < kMaxTotal )
                    used++;
                total++;
                send(s[i]);
            }
        }
    }

    // a datagram from ip:port: a schedule for that address has its way open
    void Heard6(const NetAddr &a)
    {
        for ( Schedule &sc : s )
            if ( sc.Is6(a) )
                sc.Heard();
    }

    void Heard(uint32_t ip, uint16_t port)
    {
        for ( uint32_t i = 0; i < kMaxPending; i++ )
            if ( s[i].Is(ip, port) )
                s[i].Heard();
    }

    const Schedule &At(uint32_t i) const { return s[i]; }
    // the slot started last (-1: none)
    int Latest() const
    {
        int best = -1;
        for ( uint32_t i = 0; i < kMaxPending; i++ )
            if ( s[i].Now() != Schedule::IDLE && (best < 0 || order[i] > order[best]) )
                best = (int)i;
        return best;
    }
    bool Has(uint32_t ip, uint16_t port) const
    {
        for ( uint32_t i = 0; i < kMaxPending; i++ )
            if ( s[i].Is(ip, port) )
                return true;
        return false;
    }
    uint64_t TotalSent() const { return total; }

private:
    // room for one more datagram: fewer than kMaxTotal were sent in the last kWindowMs
    bool Room(uint64_t now) const
    {
        if ( used < kMaxTotal )
            return true;
        return now - sentAt[head] >= kWindowMs;   // (head: the oldest of the last kMaxTotal)
    }

    Schedule s[kMaxPending];
    uint64_t order[kMaxPending] = {0, 0, 0};
    uint64_t serial = 0;
    uint64_t sentAt[kMaxTotal] = {};
    uint32_t head = 0, used = 0;
    uint64_t total = 0;
};

}
}

#endif
