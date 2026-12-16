#ifndef ZNDNET_NETADDR_H_INCLUDED
#define ZNDNET_NETADDR_H_INCLUDED

#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>

#include "../log_mask.h"   // (header only: an address as an ordinary log line may name it)

// The transport's own address: an IPv4 or an IPv6 address and a port. SDL_net's IPaddress holds IPv4 only, so the
// transport keeps this one everywhere and converts only at the IPv4 socket's edge (src/netlib/utils.h). Pure logic: no
// system headers, no sockets (tests/netaddr_test.cpp).
//
// Byte order: ip[] holds the address as it is sent (IPv4 in ip[0..3], the first byte is a of a.b.c.d); port is kept in
// network order in memory, exactly as SDL_net keeps IPaddress::port, so an IPv4 address converted both ways is the same
// bytes.
namespace ZNDNet
{

struct NetAddr
{
    uint8_t  family = 0;    // 4 or 6 (0: none)
    uint8_t  ip[16] = {0};  // IPv4 in ip[0..3]; IPv6 all 16
    uint16_t port = 0;      // network order, as IPaddress keeps it
    uint32_t scope = 0;     // an IPv6 link-local address's interface index; 0 otherwise

    bool Is4() const { return family == 4; }
    bool Is6() const { return family == 6; }
    bool Valid() const { return family == 4 || family == 6; }

    // IPv4 as SDL_net keeps it: the address's bytes in a uint32_t (network order in memory), the port likewise
    static NetAddr V4Net(uint32_t hostNet, uint16_t portNet)
    {
        NetAddr a;
        a.family = 4;
        memcpy(a.ip, &hostNet, 4);
        a.port = portNet;
        return a;
    }
    // IPv4 as numbers: a.b.c.d = a << 24 | b << 16 | c << 8 | d, the port as a number
    static NetAddr V4(uint32_t ip, uint16_t port)
    {
        NetAddr a;
        a.family = 4;
        a.ip[0] = (uint8_t)(ip >> 24);
        a.ip[1] = (uint8_t)(ip >> 16);
        a.ip[2] = (uint8_t)(ip >> 8);
        a.ip[3] = (uint8_t)ip;
        a.SetPort(port);
        return a;
    }
    static NetAddr V6(const uint8_t b[16], uint16_t port, uint32_t scope = 0)
    {
        NetAddr a;
        a.family = 6;
        memcpy(a.ip, b, 16);
        a.SetPort(port);
        a.scope = scope;
        return a;
    }

    uint32_t V4NetHost() const   // as IPaddress::host (0 for IPv6)
    {
        uint32_t h = 0;
        if ( family == 4 )
            memcpy(&h, ip, 4);
        return h;
    }
    uint32_t V4Number() const    // a.b.c.d as a << 24 | ... (0 for IPv6)
    {
        return family == 4 ? ((uint32_t)ip[0] << 24 | (uint32_t)ip[1] << 16 | (uint32_t)ip[2] << 8 | ip[3]) : 0;
    }
    uint16_t Port() const        // as a number
    {
        const uint8_t *b = (const uint8_t *)&port;
        return (uint16_t)(b[0] << 8 | b[1]);
    }
    void SetPort(uint16_t p)
    {
        uint8_t *b = (uint8_t *)&port;
        b[0] = (uint8_t)(p >> 8);
        b[1] = (uint8_t)p;
    }
};

// IPv6 address classes (the whole 128 bits as sent)
namespace Addr6
{
inline bool Unspecified(const uint8_t *a) { static const uint8_t z[16] = {0}; return memcmp(a, z, 16) == 0; }
inline bool Loopback(const uint8_t *a) { static const uint8_t l[16] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1}; return memcmp(a, l, 16) == 0; }
inline bool LinkLocal(const uint8_t *a) { return a[0] == 0xfe && (a[1] & 0xc0) == 0x80; }       // fe80::/10
inline bool UniqueLocal(const uint8_t *a) { return (a[0] & 0xfe) == 0xfc; }                    // fc00::/7
inline bool Multicast(const uint8_t *a) { return a[0] == 0xff; }                               // ff00::/8
inline bool V4Mapped(const uint8_t *a)                                                         // ::ffff:0:0/96
{
    static const uint8_t m[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
    return memcmp(a, m, 12) == 0;
}
inline bool Nat64(const uint8_t *a)                                                            // 64:ff9b::/96
{
    static const uint8_t m[12] = {0,0x64,0xff,0x9b,0,0,0,0,0,0,0,0};
    return memcmp(a, m, 12) == 0;
}
inline bool Documentation(const uint8_t *a) { return a[0] == 0x20 && a[1] == 0x01 && a[2] == 0x0d && a[3] == 0xb8; }   // 2001:db8::/32
inline bool Global(const uint8_t *a) { return (a[0] & 0xe0) == 0x20; }                         // 2000::/3
// built from a hardware address (modified EUI-64: ff:fe in the middle of the interface part)
inline bool Eui64(const uint8_t *a) { return a[11] == 0xff && a[12] == 0xfe; }

// A source inside the home, as Secure::HomeSource is for IPv4: loopback, link-local and unique-local addresses
inline bool HomeSource(const uint8_t *a) { return Loopback(a) || LinkLocal(a) || UniqueLocal(a); }

// a peer address that can be a player at all (never unspecified, multicast, an IPv4 address inside IPv6 or NAT64)
inline bool PeerOk(const uint8_t *a) { return !Unspecified(a) && !Multicast(a) && !V4Mapped(a) && !Nat64(a); }
}

// A sender that can be a player at all: IPv4 as always; IPv6 not unspecified, multicast, an IPv4 address inside IPv6 or
// NAT64, and in release builds not the documentation prefix 2001:db8::/32 either (test builds and tests use it)
inline bool PeerAllowed(const NetAddr &a)
{
    if ( !a.Is6() )
        return a.Is4();
    if ( !Addr6::PeerOk(a.ip) )
        return false;
#ifndef UA_TEST_HOOKS
    if ( Addr6::Documentation(a.ip) )
        return false;
#endif
    return true;
}

// the same peer: family, address, port (and the interface of a link-local IPv6 address)
inline bool SameAddr(const NetAddr &a, const NetAddr &b)
{
    if ( a.family != b.family || a.port != b.port )
        return false;
    if ( a.family == 4 )
        return memcmp(a.ip, b.ip, 4) == 0;
    if ( a.family == 6 )
        return memcmp(a.ip, b.ip, 16) == 0 && (!Addr6::LinkLocal(a.ip) || a.scope == b.scope);
    return true;
}
inline bool operator==(const NetAddr &a, const NetAddr &b) { return SameAddr(a, b); }
inline bool operator!=(const NetAddr &a, const NetAddr &b) { return !SameAddr(a, b); }

// What counts as "one IP" for the per-address limits: an IPv4 address; for IPv6 its /64 (one home network is one /64:
// an attacker who holds a /64 holds every address in it). The two families never share a key.
inline uint64_t RateKey64(const NetAddr &a)
{
    if ( a.family == 4 )
        return 0xFFFF000000000000ull | a.V4Number();
    uint64_t k = 0;
    for ( int i = 0; i < 8; i++ )
        k = k << 8 | a.ip[i];
    return k;
}
// ... and for IPv6 also its /48 (65,536 /64s: a second, wider limit); IPv4 as RateKey64
inline uint64_t RateKey48(const NetAddr &a)
{
    if ( a.family == 4 )
        return RateKey64(a);
    uint64_t k = 0;
    for ( int i = 0; i < 6; i++ )
        k = k << 8 | a.ip[i];
    return k << 16;
}
// the same "one IP" (an IPv4 address, an IPv6 /64)
inline bool SameRateKey(const NetAddr &a, const NetAddr &b) { return a.family == b.family && RateKey64(a) == RateKey64(b); }

// A key for a table per address and port (a 64-bit hash for IPv6; two addresses that meet in it only share a bound)
inline uint64_t AddrPortKey(const NetAddr &a)
{
    if ( a.family != 6 )
        return ((uint64_t)a.V4NetHost() << 16) | a.port;   // (exactly the IPv4 key the confirm queue always used)
    uint64_t h = 0xcbf29ce484222325ull;
    for ( int i = 0; i < 16; i++ )
        h = (h ^ a.ip[i]) * 0x100000001b3ull;
    h = (h ^ (a.port & 0xff)) * 0x100000001b3ull;
    h = (h ^ (a.port >> 8)) * 0x100000001b3ull;
    return h | 0x8000000000000000ull;   // (an IPv4 key never has the top bit: host << 16 | port fits in 48 bits)
}

// Text: RFC 5952 for IPv6 (lower case, the longest run of two or more zero groups as ::, the first of equal runs)
inline std::string Text6(const uint8_t *a)
{
    uint16_t g[8];
    for ( int i = 0; i < 8; i++ )
        g[i] = (uint16_t)(a[2 * i] << 8 | a[2 * i + 1]);
    int best = -1, bestLen = 0;
    for ( int i = 0; i < 8; )
    {
        if ( g[i] != 0 )
        {
            i++;
            continue;
        }
        int j = i;
        while ( j < 8 && g[j] == 0 )
            j++;
        if ( j - i > bestLen )
        {
            best = i;
            bestLen = j - i;
        }
        i = j;
    }
    if ( bestLen < 2 )
        best = -1;
    std::string s;
    char b[8];
    for ( int i = 0; i < 8; i++ )
    {
        if ( i == best )
        {
            s += "::";
            i += bestLen - 1;
            continue;
        }
        if ( !s.empty() && s[s.size() - 1] != ':' )
            s += ':';
        snprintf(b, sizeof(b), "%x", (unsigned)g[i]);
        s += b;
    }
    return s;
}

inline std::string Text4(const uint8_t *a)
{
    char b[20];
    snprintf(b, sizeof(b), "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
    return b;
}

// the address alone (no port)
inline std::string HostText(const NetAddr &a)
{
    if ( a.family == 4 )
        return Text4(a.ip);
    if ( a.family == 6 )
        return Text6(a.ip);
    return "(none)";
}

// address and port: 192.0.2.5:61234, [2001:db8::5]:61234
inline std::string Text(const NetAddr &a)
{
    char p[8];
    snprintf(p, sizeof(p), "%u", (unsigned)a.Port());
    if ( a.family == 6 )
        return "[" + Text6(a.ip) + "]:" + p;
    return HostText(a) + ":" + p;
}

// For logs: an address by its kind and a mark for this run only, never the address itself (src/log_mask.h: logs are
// shared when players ask for help). Loopback stays loopback (it names no one).
inline std::string LogText6(const uint8_t *a)
{
    return LogMask::V6(a);
}
inline std::string LogHost(const NetAddr &a)
{
    if ( a.family == 6 )
        return LogText6(a.ip);
    return LogMask::V4((uint32_t)a.ip[0] << 24 | (uint32_t)a.ip[1] << 16 | (uint32_t)a.ip[2] << 8 | a.ip[3]);
}

// Reading: a.b.c.d (four decimal numbers 0..255, no leading +/-, at most 3 digits each)
inline bool Parse4(const char *s, size_t n, uint8_t out[4])
{
    int part = 0;
    size_t i = 0;
    while ( part < 4 )
    {
        if ( i >= n || s[i] < '0' || s[i] > '9' )
            return false;
        unsigned v = 0, digits = 0;
        while ( i < n && s[i] >= '0' && s[i] <= '9' && digits < 4 )
        {
            v = v * 10 + (unsigned)(s[i] - '0');
            digits++;
            i++;
        }
        if ( digits > 3 || v > 255 )
            return false;
        out[part++] = (uint8_t)v;
        if ( part < 4 )
        {
            if ( i >= n || s[i] != '.' )
                return false;
            i++;
        }
    }
    return i == n;
}

// ... and an IPv6 address in any of its text forms (:: anywhere once, an IPv4 tail): no brackets, no zone, no port
inline bool Parse6(const char *s, size_t n, uint8_t out[16])
{
    if ( n < 2 || n > 45 )
        return false;
    uint16_t head[8], tail[8];
    int nh = 0, nt = 0;
    bool gap = false;
    size_t i = 0;
    if ( s[0] == ':' )
    {
        if ( s[1] != ':' )
            return false;
        gap = true;
        i = 2;
    }
    uint8_t v4[4];
    bool hadV4 = false;
    while ( i < n )
    {
        // an IPv4 tail: the rest holds a dot
        size_t j = i;
        while ( j < n && s[j] != ':' && s[j] != '.' )
            j++;
        if ( j < n && s[j] == '.' )
        {
            if ( !Parse4(s + i, n - i, v4) )
                return false;
            hadV4 = true;
            i = n;
            break;
        }
        unsigned v = 0, digits = 0;
        while ( i < n && s[i] != ':' )
        {
            const char c = s[i];
            int d;
            if ( c >= '0' && c <= '9' ) d = c - '0';
            else if ( c >= 'a' && c <= 'f' ) d = c - 'a' + 10;
            else if ( c >= 'A' && c <= 'F' ) d = c - 'A' + 10;
            else return false;
            v = v * 16 + (unsigned)d;
            if ( ++digits > 4 )
                return false;
            i++;
        }
        if ( digits == 0 )
            return false;
        if ( gap ) { if ( nt >= 8 ) return false; tail[nt++] = (uint16_t)v; }
        else { if ( nh >= 8 ) return false; head[nh++] = (uint16_t)v; }
        if ( i == n )
            break;
        i++;   // the ':'
        if ( i < n && s[i] == ':' )
        {
            if ( gap )
                return false;   // a second ::
            gap = true;
            i++;
            if ( i == n )
                break;
        }
        else if ( i == n )
            return false;       // a single ':' at the end
    }
    const int groups = nh + nt + (hadV4 ? 2 : 0);
    if ( gap ? groups > 7 : groups != 8 )
        return false;
    uint16_t g[8] = {0};
    for ( int k = 0; k < nh; k++ )
        g[k] = head[k];
    const int tailAt = 8 - nt - (hadV4 ? 2 : 0);
    for ( int k = 0; k < nt; k++ )
        g[tailAt + k] = tail[k];
    if ( hadV4 )
    {
        g[6] = (uint16_t)(v4[0] << 8 | v4[1]);
        g[7] = (uint16_t)(v4[2] << 8 | v4[3]);
    }
    for ( int k = 0; k < 8; k++ )
    {
        out[2 * k] = (uint8_t)(g[k] >> 8);
        out[2 * k + 1] = (uint8_t)g[k];
    }
    return true;
}

// A typed host address: "192.0.2.5", "192.0.2.5:61234", "2001:db8::5", "[2001:db8::5]", "[2001:db8::5]:61234". A bare
// IPv6 address never carries a port (its colons are its own). False: not an address of either family (a name, a typo).
// The port is 0 when none was typed.
inline bool ParseHostPort(const std::string &t, NetAddr *out)
{
    NetAddr a;
    const size_t n = t.size();
    if ( n == 0 || n > 60 )
        return false;
    uint32_t port = 0;
    auto readPort = [&](size_t from) {
        if ( from >= n || n - from > 5 )
            return false;
        for ( size_t k = from; k < n; k++ )
        {
            if ( t[k] < '0' || t[k] > '9' )
                return false;
            port = port * 10 + (uint32_t)(t[k] - '0');
        }
        return port >= 1 && port <= 65535;
    };
    if ( t[0] == '[' )
    {
        const size_t close = t.find(']');
        if ( close == std::string::npos || !Parse6(t.c_str() + 1, close - 1, a.ip) )
            return false;
        if ( close + 1 < n && (t[close + 1] != ':' || !readPort(close + 2)) )
            return false;
        a.family = 6;
    }
    else if ( t.find(':') != t.rfind(':') )
    {
        if ( !Parse6(t.c_str(), n, a.ip) )
            return false;
        a.family = 6;
    }
    else
    {
        const size_t colon = t.find(':');
        if ( !Parse4(t.c_str(), colon == std::string::npos ? n : colon, a.ip) )
            return false;
        if ( colon != std::string::npos && !readPort(colon + 1) )
            return false;
        a.family = 4;
    }
    a.SetPort((uint16_t)port);
    *out = a;
    return true;
}

}

#endif
