#ifndef ZNDNET_NETSECURE_H_INCLUDED
#define ZNDNET_NETSECURE_H_INCLUDED

// What a host reachable from the internet needs on top of the LAN transport (src/netlib/single.cpp):
// - randomness from the operating system (session tokens, the join check's key);
// - a keyed hash (SipHash-2-4) for the join check's cookie: the host proves a joiner can receive at its address
//   without keeping anything per joiner before the joiner answers;
// - comparisons that take the same time whatever the bytes (tokens, join secrets);
// - small fixed-size limiters for log lines and for packets from addresses that have not joined.
// No SDL here: tests/znd_transport_test.cpp checks it on its own.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "netaddr.h"


namespace ZNDNet
{
namespace Secure
{

// n random bytes from the operating system's generator (netsecure.cpp: kept out of this header so no system header
// reaches the files that include the transport). False only when the system refused (never seen in practice): callers
// then refuse to make a token or key rather than use a weak one.
bool OsRandom(void *dst, size_t n);

inline uint64_t RandomU64()
{
    uint64_t v = 0;
    while ( v == 0 )   // 0 means "no token": never handed out
        if ( !OsRandom(&v, sizeof(v)) )
            return 0;
    return v;
}

// Equal bytes, in a time that depends only on n
inline bool SameBytes(const void *a, const void *b, size_t n)
{
    const volatile uint8_t *x = (const volatile uint8_t *)a;
    const volatile uint8_t *y = (const volatile uint8_t *)b;
    uint8_t d = 0;
    for ( size_t i = 0; i < n; i++ )
        d |= x[i] ^ y[i];
    return d == 0;
}

inline bool SameU64(uint64_t a, uint64_t b)
{
    return SameBytes(&a, &b, sizeof(a));
}

// A join's source address (host byte order: a.b.c.d = a << 24 | ...) inside a home: loopback (127/8), the private
// ranges 10/8, 172.16/12, 192.168/16 and link-local 169.254/16. Every other source counts as outside the home,
// including the shared range 100.64/10 (carrier-grade NAT, Tailscale) and VPN tools that use public-looking ranges.
inline bool HomeSource(uint32_t ip)
{
    const uint32_t a = ip >> 24, b = ip >> 16 & 255;
    return a == 127 || a == 10 || (a == 172 && (b & 0xF0) == 16) || (a == 192 && b == 168) || (a == 169 && b == 254);
}

// Equal secrets, in a time that depends only on the longer one's length (nothing is learnt about where they differ)
inline bool SameSecret(const std::string &a, const std::string &b)
{
    const size_t n = a.size() > b.size() ? a.size() : b.size();
    volatile uint8_t d = (uint8_t)(a.size() != b.size());
    for ( size_t i = 0; i < n; i++ )
    {
        const uint8_t x = i < a.size() ? (uint8_t)a[i] : 0;
        const uint8_t y = i < b.size() ? (uint8_t)b[i] : 0;
        d = d | (uint8_t)(x ^ y);
    }
    return d == 0;
}

// SipHash-2-4: a keyed hash made for short inputs; 64-bit result (checked against the reference test vector in
// tests/znd_transport_test.cpp)
inline uint64_t SipHash24(const uint8_t key[16], const uint8_t *in, size_t len)
{
    auto rd = [](const uint8_t *p) {
        uint64_t v = 0;
        for ( int i = 7; i >= 0; i-- )
            v = (v << 8) | p[i];
        return v;
    };
    auto rotl = [](uint64_t x, int b) { return (x << b) | (x >> (64 - b)); };
    const uint64_t k0 = rd(key), k1 = rd(key + 8);
    uint64_t v0 = 0x736f6d6570736575ULL ^ k0, v1 = 0x646f72616e646f6dULL ^ k1;
    uint64_t v2 = 0x6c7967656e657261ULL ^ k0, v3 = 0x7465646279746573ULL ^ k1;
    auto round = [&]() {
        v0 += v1; v1 = rotl(v1, 13); v1 ^= v0; v0 = rotl(v0, 32);
        v2 += v3; v3 = rotl(v3, 16); v3 ^= v2;
        v0 += v3; v3 = rotl(v3, 21); v3 ^= v0;
        v2 += v1; v1 = rotl(v1, 17); v1 ^= v2; v2 = rotl(v2, 32);
    };
    const size_t whole = len - (len % 8);
    for ( size_t i = 0; i < whole; i += 8 )
    {
        const uint64_t m = rd(in + i);
        v3 ^= m; round(); round(); v0 ^= m;
    }
    uint64_t b = ((uint64_t)len) << 56;
    for ( size_t i = 0; i < len % 8; i++ )
        b |= ((uint64_t)in[whole + i]) << (8 * i);
    v3 ^= b; round(); round(); v0 ^= b;
    v2 ^= 0xff;
    round(); round(); round(); round();
    return v0 ^ v1 ^ v2 ^ v3;
}

// The join check's cookie: a keyed hash of the joiner's address and port, a time step and a salt the host picks at
// random for each challenge. The host keeps only its key; a cookie is good for the step it was made in and the next
// one (kCookieStepMs .. 2 * kCookieStepMs).
constexpr uint32_t kCookieStepMs = 10000;

struct CookieKey
{
    uint8_t key[16] = {0};
    bool ready = false;

    bool NewKey()
    {
        ready = OsRandom(key, sizeof(key));
        return ready;
    }

    uint64_t Make(uint32_t host, uint16_t port, uint32_t step, uint32_t salt) const
    {
        uint8_t in[14];
        memcpy(in, &host, 4);
        memcpy(in + 4, &port, 2);
        memcpy(in + 6, &step, 4);
        memcpy(in + 10, &salt, 4);
        return SipHash24(key, in, sizeof(in));
    }

    // made for this address in this time step or the one before
    bool Check(uint32_t host, uint16_t port, uint32_t salt, uint64_t mac, uint64_t nowMs) const
    {
        if ( !ready )
            return false;
        const uint32_t step = (uint32_t)(nowMs / kCookieStepMs);
        const bool cur = SameU64(Make(host, port, step, salt), mac);
        const bool prev = SameU64(Make(host, port, step - 1, salt), mac);
        return cur || prev;
    }

    // the transport's address: IPv4 exactly as above (the same 14 bytes); IPv6 over the family, all 16 bytes of the
    // address, the port, the step and the salt (27 bytes). Per exact address and port, never per network: the cookie
    // proves the sender receives at that address
    uint64_t Make(const NetAddr &a, uint32_t step, uint32_t salt) const
    {
        if ( !a.Is6() )
            return Make(a.V4NetHost(), a.port, step, salt);
        uint8_t in[27];
        in[0] = 6;
        memcpy(in + 1, a.ip, 16);
        memcpy(in + 17, &a.port, 2);
        memcpy(in + 19, &step, 4);
        memcpy(in + 23, &salt, 4);
        return SipHash24(key, in, sizeof(in));
    }
    bool Check(const NetAddr &a, uint32_t salt, uint64_t mac, uint64_t nowMs) const
    {
        if ( !ready )
            return false;
        const uint32_t step = (uint32_t)(nowMs / kCookieStepMs);
        const bool cur = SameU64(Make(a, step, salt), mac);
        const bool prev = SameU64(Make(a, step - 1, salt), mac);
        return cur || prev;
    }
};

// A log line network input can cause: the first `first` times, then every `every`-th (with the count)
struct LogLimit
{
    uint32_t first, every;
    uint32_t count = 0;
    LogLimit(uint32_t f = 20, uint32_t e = 1000) : first(f), every(e) {}
    bool Take()
    {
        count++;
        return count <= first || (every && count % every == 0);
    }
};

// Packets (or joins) per minute per IPv4 address (or per IPv6 key: AllowKey), after a burst. A fixed table (kSlots): an address shares its slot
// with others that hash to it, which can only make the limit stricter for them, never let more through. A slot refills
// with the time that passed, whichever address used it last: addresses that take turns on one slot share its budget
// (they cannot refill it for each other), and none of them is shut out for longer than the budget's own refill.
struct IpRate
{
    enum { kSlots = 256 };
    static constexpr uint64_t kUnit = 60000;   // one packet, in the bucket's units (a minute's worth of milliseconds)
    struct Slot
    {
        uint32_t host = 0;
        uint64_t tokens = 0;
        uint64_t last = 0;
    };
    Slot slots[kSlots];

    static uint32_t Index(uint32_t host)
    {
        uint32_t h = host * 2654435761u;
        return (h >> 24) & (kSlots - 1);
    }

    bool Allow(uint32_t host, uint64_t nowMs, uint32_t perMinute, uint32_t burst)
    {
        return Take(slots[Index(host)], host, nowMs, perMinute, burst);
    }

    // an IPv6 network's key (src/netlib/netaddr.h RateKey64 / RateKey48): the same table, the same rules
    static uint32_t Index64(uint64_t key) { return Index((uint32_t)key ^ (uint32_t)(key >> 32)); }
    bool AllowKey(uint64_t key, uint64_t nowMs, uint32_t perMinute, uint32_t burst)
    {
        return Take(slots[Index64(key)], (uint32_t)key, nowMs, perMinute, burst);
    }

    static bool Take(Slot &s, uint32_t host, uint64_t nowMs, uint32_t perMinute, uint32_t burst)
    {
        const uint64_t cap = (uint64_t)burst * kUnit;
        if ( s.last == 0 )
            s.tokens = cap;   // a slot never used: a full bucket
        else if ( nowMs > s.last )
        {
            const uint64_t add = (nowMs - s.last) * (uint64_t)perMinute;
            s.tokens = s.tokens + add > cap ? cap : s.tokens + add;
        }
        s.host = host;
        s.last = nowMs;
        if ( s.tokens < kUnit )
            return false;
        s.tokens -= kUnit;
        return true;
    }
};

// One budget for everyone: `perSecond` after a burst of `burst`
struct Budget
{
    uint64_t tokens = 0, last = 0;
    bool started = false;
    bool Allow(uint64_t nowMs, uint32_t perSecond, uint32_t burst)
    {
        const uint64_t cap = (uint64_t)burst * 1000;
        if ( !started )
        {
            tokens = cap;
            started = true;
        }
        else if ( nowMs > last )
        {
            const uint64_t add = (nowMs - last) * (uint64_t)perSecond;
            tokens = tokens + add > cap ? cap : tokens + add;
        }
        last = nowMs > last ? nowMs : last;
        if ( tokens < 1000 )
            return false;
        tokens -= 1000;
        return true;
    }
};

// A player name sent by a host: control bytes become spaces and it keeps at most `max` characters (a name in UTF-8
// is cut at a character's start, never in half a character); an empty or all-space name becomes "PLAYER"
inline void CleanName(std::string &name, size_t max)
{
    size_t chars = 0;
    for ( size_t i = 0; i < name.size(); i++ )
    {
        if ( ((uint8_t)name[i] & 0xC0) != 0x80 && ++chars > max )
        {
            name.resize(i);
            break;
        }
    }
    for ( size_t i = 0; i < name.size(); i++ )
    {
        const uint8_t c = (uint8_t)name[i];
        if ( c < 0x20 || c == 0x7F )
            name[i] = ' ';
    }
    if ( name.find_first_not_of(' ') == std::string::npos )
        name = "PLAYER";
}

}
}

#endif
