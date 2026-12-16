// The transport's own address (src/netlib/netaddr.h): IPv4 kept byte for byte as SDL_net keeps it, IPv6 compared,
// keyed per /64 and /48, written (RFC 5952) and read back, and written to logs only as its /64. Every address here is
// from the documentation ranges (192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24, 2001:db8::/32) or a private, loopback
// or link-local one. Build (also with -fsanitize=address,undefined):
//   c++ -std=c++14 -Wall -Isrc tests/netaddr_test.cpp -o netaddr_test
#include <cstdio>
#include <cstring>
#include <string>

#include "netlib/netaddr.h"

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

static NetAddr A6(const char *t, uint16_t port = 0)
{
    NetAddr a;
    a.family = 6;
    if ( !Parse6(t, strlen(t), a.ip) )
        fprintf(stderr, "(test address does not parse: %s)\n", t);
    a.SetPort(port);
    return a;
}

int main()
{
    // IPv4: the bytes SDL_net keeps (network order in memory), converted both ways, are the same
    {
        const uint8_t net[4] = {192, 0, 2, 5};
        uint32_t host;
        memcpy(&host, net, 4);
        const uint8_t pb[2] = {0xef, 0x32};   // 61234
        uint16_t port;
        memcpy(&port, pb, 2);
        const NetAddr a = NetAddr::V4Net(host, port);
        Check(a.Is4() && a.V4NetHost() == host && a.port == port, "IPv4: the IPaddress bytes kept as they are");
        Check(a.V4Number() == (192u << 24 | 2u << 8 | 5u) && a.Port() == 61234, "IPv4: as numbers");
        const NetAddr b = NetAddr::V4(192u << 24 | 2u << 8 | 5u, 61234);
        Check(SameAddr(a, b) && a == b, "IPv4: built from numbers = built from IPaddress bytes");
        Check(Text(a) == "192.0.2.5:61234" && HostText(a) == "192.0.2.5", "IPv4 text");
        Check(LogHost(a).find("an outside address #") == 0 && LogHost(a).find("192.0.2") == std::string::npos,
              "IPv4 log text: the kind only (src/log_mask.h), never the address");
        NetAddr c = b;
        c.SetPort(61235);
        Check(!SameAddr(b, c) && SameRateKey(b, c), "IPv4: another port is another peer, the same IP for the limits");
        Check(RateKey64(b) == (0xFFFF000000000000ull | b.V4Number()) && RateKey48(b) == RateKey64(b), "IPv4 rate keys");
        Check(AddrPortKey(a) == (((uint64_t)a.V4NetHost() << 16) | a.port), "IPv4: the confirm queue's key as before");
    }

    // IPv6 text, RFC 5952
    {
        struct { const char *in, *out; } t[] = {
            {"2001:db8::1", "2001:db8::1"},
            {"2001:0DB8:0000:0000:0000:0000:0000:0001", "2001:db8::1"},
            {"2001:db8:0:0:1:0:0:1", "2001:db8::1:0:0:1"},   // the first of two equal runs
            {"2001:db8:0:1:1:1:1:1", "2001:db8:0:1:1:1:1:1"},   // a single zero group stays 0
            {"::1", "::1"},
            {"::", "::"},
            {"fe80::1:2", "fe80::1:2"},
            {"2001:db8:1:2:3:4:5:6", "2001:db8:1:2:3:4:5:6"},
            {"2001:db8::", "2001:db8::"},
            {"::ffff:192.0.2.1", "::ffff:c000:201"},
            {"2001:db8:0:0:0:0:2:1", "2001:db8::2:1"},
            {"fd12:3456:789a::7", "fd12:3456:789a::7"},
        };
        for ( auto &x : t )
        {
            uint8_t b[16];
            const bool ok = Parse6(x.in, strlen(x.in), b);
            Check(ok && Text6(b) == x.out, x.in);
            uint8_t b2[16];
            Check(ok && Parse6(Text6(b).c_str(), Text6(b).size(), b2) && memcmp(b, b2, 16) == 0, "IPv6 text read back");
        }
        const char *bad[] = {"", ":", ":1", "1:", "1::2::3", "1:2:3:4:5:6:7:8:9", "1:2:3:4:5:6:7", "12345::", "g::1",
                             "1:2:3:4:5:6:7:8::", "::1.2.3", "1.2.3.4::", "2001:db8::1%en0", "[::1]", "1:::2", " ::1"};
        for ( const char *x : bad )
        {
            uint8_t b[16];
            Check(!Parse6(x, strlen(x), b), x);
        }
    }

    // compare, keys
    {
        const NetAddr a = A6("2001:db8:1:2::5", 61234), b = A6("2001:db8:1:2::6", 61234), c = A6("2001:db8:1:3::5", 61234);
        Check(!SameAddr(a, b) && SameRateKey(a, b) && RateKey64(a) == RateKey64(b), "IPv6: one /64, two peers, one key");
        Check(RateKey64(a) != RateKey64(c) && RateKey48(a) == RateKey48(c), "IPv6: two /64s of one /48: two keys, one /48 key");
        Check(RateKey48(A6("2001:db8:1::1")) != RateKey48(A6("2001:db8:2::1")), "IPv6: two /48s");
        Check(!SameRateKey(a, NetAddr::V4(0x20010db8u, 61234)), "the families never share a key");
        Check(RateKey64(A6("::ffff:192.0.2.5")) != RateKey64(NetAddr::V4(192u << 24 | 2u << 8 | 5u, 0)), "a mapped address is not its IPv4 one");
        NetAddr l1 = A6("fe80::1", 5000), l2 = l1;
        l1.scope = 4;
        l2.scope = 5;
        Check(!SameAddr(l1, l2), "link-local: another interface is another peer");
        NetAddr g1 = a, g2 = a;
        g1.scope = 4;
        Check(SameAddr(g1, g2), "global: the interface does not matter");
        Check(AddrPortKey(a) != AddrPortKey(b) && (AddrPortKey(a) >> 63) == 1, "IPv6 per-peer key apart from IPv4's");
        // 65 /64s of one /48 all have one /48 key and 65 /64 keys
        NetAddr x = A6("2001:db8:7::1");
        int distinct = 0;
        uint64_t prev = 0;
        for ( int i = 0; i < 65; i++ )
        {
            x.ip[6] = (uint8_t)(i >> 8);
            x.ip[7] = (uint8_t)i;
            distinct += RateKey64(x) != prev;
            prev = RateKey64(x);
            Check(RateKey48(x) == RateKey48(A6("2001:db8:7::1")), "a /48's /64s share its /48 key");
        }
        Check(distinct == 65, "65 /64 keys");
    }

    // classes
    {
        uint8_t b[16];
        auto is = [&](const char *t) { Parse6(t, strlen(t), b); return b; };
        Check(Addr6::Loopback(is("::1")) && Addr6::Unspecified(is("::")), "loopback, unspecified");
        Check(Addr6::LinkLocal(is("fe80::1")) && Addr6::LinkLocal(is("febf::1")) && !Addr6::LinkLocal(is("fec0::1")), "link-local fe80::/10");
        Check(Addr6::UniqueLocal(is("fc00::1")) && Addr6::UniqueLocal(is("fdff::1")) && !Addr6::UniqueLocal(is("fe00::1")), "unique-local fc00::/7");
        Check(Addr6::Multicast(is("ff02::1")) && Addr6::V4Mapped(is("::ffff:192.0.2.1")) && Addr6::Nat64(is("64:ff9b::c000:201")), "multicast, mapped, NAT64");
        Check(Addr6::Documentation(is("2001:db8::1")) && !Addr6::Documentation(is("2001:db9::1")), "documentation 2001:db8::/32");
        Check(Addr6::Global(is("2001:db8::1")) && Addr6::Global(is("3fff::1")) && !Addr6::Global(is("4000::1")) && !Addr6::Global(is("fd00::1")), "global 2000::/3");
        Check(Addr6::Eui64(is("2001:db8::211:22ff:fe33:4455")) && !Addr6::Eui64(is("2001:db8::1")), "EUI-64 interface part");
        Check(Addr6::HomeSource(is("::1")) && Addr6::HomeSource(is("fe80::1")) && Addr6::HomeSource(is("fd00::5")) &&
              !Addr6::HomeSource(is("2001:db8::5")), "home sources");
        Check(Addr6::PeerOk(is("2001:db8::5")) && !Addr6::PeerOk(is("::")) && !Addr6::PeerOk(is("ff02::1")) &&
              !Addr6::PeerOk(is("::ffff:192.0.2.1")) && !Addr6::PeerOk(is("64:ff9b::1")), "peers refused outright");
    }

    // log text: the kind only (src/log_mask.h), neither the network nor the computer's own part
    {
        const NetAddr a = A6("2001:db8:aaaa:bbbb:1111:2222:3333:4444", 61234);
        const std::string l = LogHost(a);
        Check(l.find("an IPv6 address #") == 0, "log text = the kind and this run's mark");
        Check(l.find("2001") == std::string::npos && l.find("aaaa") == std::string::npos && l.find("1111") == std::string::npos &&
              l.find("4444") == std::string::npos, "log text holds no part of the address");
        Check(LogHost(A6("::1")) == "loopback", "loopback logs as loopback");
        Check(Text(a) == "[2001:db8:aaaa:bbbb:1111:2222:3333:4444]:61234", "full text with brackets and port");
    }

    // typed host addresses
    {
        NetAddr a;
        Check(ParseHostPort("192.0.2.5", &a) && a.Is4() && a.Port() == 0 && HostText(a) == "192.0.2.5", "IPv4 alone");
        Check(ParseHostPort("192.0.2.5:61234", &a) && a.Is4() && a.Port() == 61234, "IPv4 with port");
        Check(ParseHostPort("2001:db8::5", &a) && a.Is6() && a.Port() == 0 && HostText(a) == "2001:db8::5", "IPv6 alone (no port)");
        Check(ParseHostPort("[2001:db8::5]", &a) && a.Is6() && a.Port() == 0, "IPv6 in brackets");
        Check(ParseHostPort("[2001:db8::5]:61234", &a) && a.Is6() && a.Port() == 61234, "IPv6 in brackets with port");
        Check(ParseHostPort("::1", &a) && a.Is6() && Addr6::Loopback(a.ip), "::1");
        const char *bad[] = {"", "host.example", "192.0.2.5:", "192.0.2.5:0", "192.0.2.5:65536", "192.0.2.256", "[2001:db8::5",
                             "[2001:db8::5]61234", "[2001:db8::5]:", "2001:db8::5:61234:x", "1.2.3", "01234.1.1.1", "[192.0.2.5]:80"};
        for ( const char *x : bad )
            Check(!ParseHostPort(x, &a), x);
    }

    printf("netaddr_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
