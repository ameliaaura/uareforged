// Joining without router setup (src/netlib/stun.h, src/netlib/punch.h, src/netlib/rendezvous.h, src/reply_code.h,
// src/net_punch.h): the STUN message code (encode, decode, malformed input, wrong transaction id, wrong source), the probe
// over several servers (cross-check, a port per destination, servers that never answer), the reply code's format, the
// punch schedule and its bounds, the transport's tap, and the whole exchange through a simulated pair of home routers
// (both keep one outside port: the way opens; one gives a port per destination: detected beforehand; one side never
// sends: it ends cleanly). The last part asks two stand-in STUN servers on this computer's loopback over real sockets.
// Nothing here contacts the internet.
//   c++ -std=c++14 -Wall -Itests/fake_sdlnet -Isrc tests/punch_test.cpp src/net_punch.cpp -pthread -o punch_test
#include "netlib/stun.h"
#include "netlib/punch.h"
#include "netlib/rendezvous.h"
#include "reply_code.h"
#include "join_target.h"
#include "net_punch.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace ZNDNet;

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

static uint32_t Ip(const char *s)
{
    uint32_t v = 0;
    if ( !InviteCode::ParseIPv4(s, &v) )
        printf("FAIL: test address %s\n", s);
    return v;
}

static Stun::Tid MakeTid(uint32_t seed)
{
    Stun::Tid t;
    for ( int i = 0; i < 12; i++ )
        t.b[i] = (uint8_t)(seed * 2654435761u >> (i % 4 * 8)) ^ (uint8_t)i;
    return t;
}

// ---- a STUN response built by hand
struct Attr
{
    uint16_t type;
    std::vector<uint8_t> value;
};

static std::vector<uint8_t> XorAddr(uint32_t ip, uint16_t port, uint8_t family = 1)
{
    std::vector<uint8_t> v(8);
    v[0] = 0;
    v[1] = family;
    Stun::PutU16(&v[2], port ^ (Stun::kCookie >> 16));
    Stun::PutU32(&v[4], ip ^ Stun::kCookie);
    return v;
}

static std::vector<uint8_t> PlainAddr(uint32_t ip, uint16_t port)
{
    std::vector<uint8_t> v(8);
    v[1] = 1;
    Stun::PutU16(&v[2], port);
    Stun::PutU32(&v[4], ip);
    return v;
}

static std::vector<uint8_t> Response(const Stun::Tid &tid, const std::vector<Attr> &attrs, uint16_t type = Stun::kBindingSuccess)
{
    std::vector<uint8_t> out(20);
    Stun::PutU16(&out[0], type);
    Stun::PutU32(&out[4], Stun::kCookie);
    memcpy(&out[8], tid.b, 12);
    for ( const Attr &a : attrs )
    {
        const size_t at = out.size();
        out.resize(at + 4);
        Stun::PutU16(&out[at], a.type);
        Stun::PutU16(&out[at + 2], (uint32_t)a.value.size());
        out.insert(out.end(), a.value.begin(), a.value.end());
        while ( out.size() % 4 )
            out.push_back(0);
    }
    Stun::PutU16(&out[2], (uint32_t)(out.size() - 20));
    return out;
}

static Stun::Parse Dec(const std::vector<uint8_t> &m, const Stun::Tid &t, uint32_t *ip, uint16_t *port)
{
    return Stun::DecodeResponse(m.data(), m.size(), t, ip, port);
}

static void Codec()
{
    const Stun::Tid t = MakeTid(1);
    uint8_t req[20];
    Stun::EncodeRequest(t, req);
    Check(req[0] == 0 && req[1] == 1 && req[2] == 0 && req[3] == 0 && Stun::GetU32(req + 4) == Stun::kCookie &&
          memcmp(req + 8, t.b, 12) == 0, "request: Binding, no attributes, cookie, transaction id");
    Check(Stun::LooksLikeStun(req, 20), "request has a STUN header's shape");

    uint32_t ip = 0;
    uint16_t port = 0;
    const uint32_t a = Ip("203.0.113.7");
    std::vector<uint8_t> m = Response(t, {{0x8022, {'t', 'e', 's', 't', 'x'}}, {Stun::kAttrXorMapped, XorAddr(a, 40001)}});
    Check(Dec(m, t, &ip, &port) == Stun::P_OK && ip == a && port == 40001, "XOR-MAPPED-ADDRESS after a padded attribute");
    m = Response(t, {{Stun::kAttrMapped, PlainAddr(a, 5000)}});
    Check(Dec(m, t, &ip, &port) == Stun::P_OK && ip == a && port == 5000, "MAPPED-ADDRESS alone (an older server)");
    m = Response(t, {{Stun::kAttrMapped, PlainAddr(Ip("198.51.100.1"), 1)}, {Stun::kAttrXorMapped, XorAddr(a, 6000)}});
    Check(Dec(m, t, &ip, &port) == Stun::P_OK && ip == a && port == 6000, "XOR-MAPPED preferred over MAPPED");
    m = Response(t, {{Stun::kAttrXorMapped, XorAddr(a, 6000)}, {Stun::kAttrXorMapped, XorAddr(Ip("198.51.100.1"), 7)}});
    Check(Dec(m, t, &ip, &port) == Stun::P_OK && ip == a && port == 6000, "the first XOR-MAPPED counts");

    // wrong transaction id, error reply, other types
    Check(Dec(Response(MakeTid(2), {{Stun::kAttrXorMapped, XorAddr(a, 1)}}), t, &ip, &port) == Stun::P_OTHER_TID, "another request's id");
    Check(Dec(Response(t, {{0x0009, {0, 0, 4, 0, 'b', 'a', 'd', ' '}}}, Stun::kBindingError), t, &ip, &port) == Stun::P_BAD, "error reply");
    Check(Dec(Response(t, {{Stun::kAttrXorMapped, XorAddr(a, 1)}}, Stun::kBindingRequest), t, &ip, &port) == Stun::P_BAD, "a request is no answer");
    Check(Dec(Response(t, {}), t, &ip, &port) == Stun::P_BAD, "success without an address");
    Check(Dec(Response(t, {{Stun::kAttrXorMapped, XorAddr(a, 1, 2)}}), t, &ip, &port) == Stun::P_BAD, "IPv6 family with an IPv4 length");
    std::vector<uint8_t> v6(20);
    v6[1] = 2;
    Check(Dec(Response(t, {{Stun::kAttrXorMapped, v6}}), t, &ip, &port) == Stun::P_BAD, "IPv6 only: not used");
    std::vector<uint8_t> long4 = XorAddr(a, 1);
    long4.resize(12);
    Check(Dec(Response(t, {{Stun::kAttrXorMapped, long4}}), t, &ip, &port) == Stun::P_BAD, "IPv4 address of the wrong length");
    Check(Dec(Response(t, {{Stun::kAttrXorMapped, XorAddr(0, 1)}}), t, &ip, &port) == Stun::P_BAD, "0.0.0.0 refused");
    Check(Dec(Response(t, {{Stun::kAttrXorMapped, XorAddr(Ip("224.0.0.1"), 1)}}), t, &ip, &port) == Stun::P_BAD, "multicast refused");
    Check(Dec(Response(t, {{Stun::kAttrXorMapped, XorAddr(a, 0)}}), t, &ip, &port) == Stun::P_BAD, "port 0 refused");

    // header shape
    m = Response(t, {{Stun::kAttrXorMapped, XorAddr(a, 1)}});
    std::vector<uint8_t> x = m;
    x[4] ^= 1;
    Check(Dec(x, t, &ip, &port) == Stun::P_NOT_STUN, "wrong cookie");
    x = m;
    x[0] |= 0x40;
    Check(Dec(x, t, &ip, &port) == Stun::P_NOT_STUN, "first bits set (a game packet's flags)");
    x = m;
    x.pop_back();
    Check(Dec(x, t, &ip, &port) == Stun::P_NOT_STUN, "cut short: the length field no longer matches");
    x = m;
    x.push_back(0);
    Check(Dec(x, t, &ip, &port) == Stun::P_NOT_STUN, "a byte too many");
    x = m;
    Stun::PutU16(&x[2], (uint32_t)(x.size() - 20 + 2));
    x.resize(x.size() + 2);
    Check(Dec(x, t, &ip, &port) == Stun::P_NOT_STUN, "length not a multiple of four");
    Check(Dec(std::vector<uint8_t>(m.begin(), m.begin() + 19), t, &ip, &port) == Stun::P_NOT_STUN, "shorter than a header");
    x = Response(t, {{0x8022, std::vector<uint8_t>(600, 'x')}, {Stun::kAttrXorMapped, XorAddr(a, 1)}});
    Check(Dec(x, t, &ip, &port) == Stun::P_NOT_STUN, "longer than any reply taken");
    // an attribute that claims more than the message holds
    x = m;
    Stun::PutU16(&x[22], 200);
    Check(Dec(x, t, &ip, &port) == Stun::P_BAD, "attribute length past the message");
    x = m;
    x.resize(x.size() + 4);
    Stun::PutU16(&x[2], (uint32_t)(x.size() - 20));
    Stun::PutU16(&x[x.size() - 4], 0x8022);
    Stun::PutU16(&x[x.size() - 2], 1);   // a 1-byte attribute whose padding is missing
    Check(Dec(x, t, &ip, &port) == Stun::P_BAD, "attribute padding past the message");
    Check(Stun::DecodeResponse(nullptr, 0, t, &ip, &port) == Stun::P_NOT_STUN, "nothing");

    // every truncation and every single-byte change of a valid reply: never a crash, never another address accepted
    int okOther = 0;
    for ( size_t cut = 0; cut <= m.size(); cut++ )
    {
        uint32_t i2 = 0;
        uint16_t p2 = 0;
        if ( Stun::DecodeResponse(m.data(), cut, t, &i2, &p2) == Stun::P_OK && cut != m.size() )
            okOther++;
    }
    Check(okOther == 0, "no truncation decodes");
    std::mt19937 rng(7);
    int altered = 0, alteredElsewhere = 0;
    for ( size_t i = 0; i < m.size(); i++ )
        for ( int b = 0; b < 8; b++ )
        {
            x = m;
            x[i] ^= (uint8_t)(1 << b);
            uint32_t i2 = 0;
            uint16_t p2 = 0;
            if ( Stun::DecodeResponse(x.data(), x.size(), t, &i2, &p2) == Stun::P_OK && (i2 != a || p2 != 1) )
                (i >= 26 && i < 32 ? altered : alteredElsewhere)++;
        }
    // a bit flip in the port or address itself still decodes (STUN has no checksum here; the source and transaction id
    // are what is checked), except where it makes port 0 or an address of 224 and up; no other flip changes the answer
    Check(altered == 46 && alteredElsewhere == 0, "only flips inside the address or port change it (" + std::to_string(altered) + ", " +
          std::to_string(alteredElsewhere) + ")");
    int oks = 0;
    for ( int n = 0; n < 200000; n++ )
    {
        std::vector<uint8_t> r(20 + (rng() % 80));
        for ( uint8_t &c : r )
            c = (uint8_t)rng();
        if ( n % 2 )
        {
            // mostly a valid header, random attributes
            Stun::PutU16(&r[0], Stun::kBindingSuccess);
            Stun::PutU16(&r[2], (uint32_t)((r.size() - 20) & ~3u));
            r.resize(20 + ((r.size() - 20) & ~3u));
            Stun::PutU32(&r[4], Stun::kCookie);
            memcpy(&r[8], t.b, 12);
        }
        uint32_t i2 = 0;
        uint16_t p2 = 0;
        if ( Stun::DecodeResponse(r.data(), r.size(), t, &i2, &p2) == Stun::P_OK )
            oks++;
    }
    Check(oks < 200000, "random input: decodes without a fault (" + std::to_string(oks) + " happened to hold an address)");
}

// ---- the probe against in-memory servers
struct FakeServer
{
    uint32_t ip;
    uint16_t port;
    bool answers;
    uint32_t sawIp;      // what it reports
    uint16_t sawPort;
    int got = 0;
};

static void RunProbe(Stun::Probe &p, std::vector<FakeServer> &sv, uint64_t &now, uint64_t until, bool spoof = false)
{
    for ( ; now < until && p.Result() == Stun::Probe::RUNNING; now += 10 )
    {
        std::vector<Stun::Probe::Out> out;
        p.Tick(now, &out);
        for ( const Stun::Probe::Out &o : out )
            for ( FakeServer &s : sv )
                if ( s.ip == o.ip && s.port == o.port )
                {
                    s.got++;
                    if ( !s.answers )
                        continue;
                    Stun::Tid t;
                    memcpy(t.b, o.bytes + 8, 12);
                    const std::vector<uint8_t> r = Response(t, {{Stun::kAttrXorMapped, XorAddr(s.sawIp, s.sawPort)}});
                    if ( spoof )
                    {
                        // the same answer from another address or another port first: not taken
                        Check(!p.OnPacket(s.ip + 1, s.port, r.data(), r.size()), "probe: an answer from another address is not the probe's");
                        Check(!p.OnPacket(s.ip, (uint16_t)(s.port + 1), r.data(), r.size()), "probe: an answer from another port is not the probe's");
                    }
                    Check(p.OnPacket(s.ip, s.port, r.data(), r.size()), "probe: the server's answer is taken");
                }
    }
}

static std::vector<Stun::Tid> Tids(size_t n, uint32_t seed)
{
    std::vector<Stun::Tid> t;
    for ( size_t i = 0; i < n; i++ )
        t.push_back(MakeTid(seed + (uint32_t)i));
    return t;
}

static std::vector<Stun::Probe::Server> Servers(const std::vector<FakeServer> &sv)
{
    std::vector<Stun::Probe::Server> s;
    for ( const FakeServer &f : sv )
    {
        Stun::Probe::Server x;
        x.ip = f.ip;
        x.port = f.port;
        s.push_back(x);
    }
    return s;
}

static void ProbeCases()
{
    const uint32_t me = Ip("203.0.113.50");
    {
        std::vector<FakeServer> sv = {{Ip("192.0.2.1"), 3478, true, me, 40000}, {Ip("192.0.2.2"), 19302, true, me, 40000},
                                      {Ip("192.0.2.3"), 3478, true, me, 40000}};
        Stun::Probe p;
        p.Start(0, Servers(sv), Tids(3, 10));
        uint64_t now = 0;
        RunProbe(p, sv, now, 10000, true);
        Check(p.Result() == Stun::Probe::OK && p.Ip() == me && p.Port() == 40000, "probe: two servers agree: OK");
        Check(sv[2].got == 0, "probe: the third server is not asked once two answered");
        Check(p.Requests() == 2, "probe: one request each");
    }
    {
        // a router that gives a new outside port per destination
        std::vector<FakeServer> sv = {{Ip("192.0.2.1"), 3478, true, me, 40000}, {Ip("192.0.2.2"), 3478, true, me, 40007}};
        Stun::Probe p;
        p.Start(0, Servers(sv), Tids(2, 20));
        uint64_t now = 0;
        RunProbe(p, sv, now, 10000);
        Check(p.Result() == Stun::Probe::CHANGES && p.Port() == 40000 && p.OtherPort() == 40007, "probe: different ports: CHANGES");
    }
    {
        // a different outside address per destination counts the same way
        std::vector<FakeServer> sv = {{Ip("192.0.2.1"), 3478, true, me, 40000}, {Ip("192.0.2.2"), 3478, true, me + 1, 40000}};
        Stun::Probe p;
        p.Start(0, Servers(sv), Tids(2, 25));
        uint64_t now = 0;
        RunProbe(p, sv, now, 10000);
        Check(p.Result() == Stun::Probe::CHANGES, "probe: different addresses: CHANGES");
    }
    {
        // the first server never answers: asked three times, given up, the third is asked instead
        std::vector<FakeServer> sv = {{Ip("192.0.2.1"), 3478, false, me, 1}, {Ip("192.0.2.2"), 3478, true, me, 40000},
                                      {Ip("192.0.2.3"), 3478, true, me, 40000}};
        Stun::Probe p;
        p.Start(0, Servers(sv), Tids(3, 30));
        uint64_t now = 0;
        RunProbe(p, sv, now, 20000);
        Check(p.Result() == Stun::Probe::OK, "probe: a silent server is replaced by the next");
        Check(sv[0].got == 3, "probe: a silent server gets three requests (" + std::to_string(sv[0].got) + ")");
        Check(now >= 3500 && now < 5000, "probe: the replacement within the give-up time (" + std::to_string(now) + " ms)");
    }
    {
        // only one answers
        std::vector<FakeServer> sv = {{Ip("192.0.2.1"), 3478, false, me, 1}, {Ip("192.0.2.2"), 3478, true, me, 40000}};
        Stun::Probe p;
        p.Start(0, Servers(sv), Tids(2, 40));
        uint64_t now = 0;
        RunProbe(p, sv, now, 20000);
        Check(p.Result() == Stun::Probe::ONE && p.Ip() == me && p.Port() == 40000, "probe: one answer: ONE");
    }
    {
        // none answers, one name could not be looked up: NONE, every server at most three requests
        std::vector<FakeServer> sv = {{Ip("192.0.2.1"), 3478, false, me, 1}, {0, 3478, false, me, 1}, {Ip("192.0.2.3"), 3478, false, me, 1}};
        Stun::Probe p;
        p.Start(0, Servers(sv), Tids(3, 50));
        uint64_t now = 0;
        RunProbe(p, sv, now, 60000);
        Check(p.Result() == Stun::Probe::NONE, "probe: no answer: NONE");
        Check(sv[0].got == 3 && sv[2].got == 3 && p.Requests() == 6, "probe: three requests per server at most, none to an unknown name");
        Check(now < 10000, "probe: gives up in time (" + std::to_string(now) + " ms)");
    }
    {
        // wrong transaction id, a repeat answer, an answer after the verdict
        std::vector<FakeServer> sv = {{Ip("192.0.2.1"), 3478, true, me, 40000}, {Ip("192.0.2.2"), 3478, true, me, 40000}};
        Stun::Probe p;
        const std::vector<Stun::Tid> tids = Tids(2, 60);
        p.Start(0, Servers(sv), tids);
        std::vector<Stun::Probe::Out> out;
        p.Tick(0, &out);
        Check(out.size() == 2, "probe: two at once");
        const std::vector<uint8_t> wrong = Response(MakeTid(999), {{Stun::kAttrXorMapped, XorAddr(Ip("198.51.100.9"), 9)}});
        Check(!p.OnPacket(sv[0].ip, sv[0].port, wrong.data(), wrong.size()) && p.Answers() == 0, "probe: another transaction id is not taken");
        const std::vector<uint8_t> swapped = Response(tids[1], {{Stun::kAttrXorMapped, XorAddr(Ip("198.51.100.9"), 9)}});
        Check(!p.OnPacket(sv[0].ip, sv[0].port, swapped.data(), swapped.size()) && p.Answers() == 0,
              "probe: server 2's transaction id from server 1 is not taken");
        const std::vector<uint8_t> good = Response(tids[0], {{Stun::kAttrXorMapped, XorAddr(me, 40000)}});
        Check(p.OnPacket(sv[0].ip, sv[0].port, good.data(), good.size()) && p.Answers() == 1, "probe: the answer");
        const std::vector<uint8_t> again = Response(tids[0], {{Stun::kAttrXorMapped, XorAddr(Ip("198.51.100.9"), 9)}});
        Check(p.OnPacket(sv[0].ip, sv[0].port, again.data(), again.size()) && p.Refused() == 1 && p.Ip() == me,
              "probe: a second answer to the same request is refused (the first stands)");
        const std::vector<uint8_t> good2 = Response(tids[1], {{Stun::kAttrXorMapped, XorAddr(me, 40000)}});
        Check(p.OnPacket(sv[1].ip, sv[1].port, good2.data(), good2.size()) && p.Result() == Stun::Probe::OK, "probe: the second answer: OK");
        const std::vector<uint8_t> late = Response(tids[1], {{Stun::kAttrXorMapped, XorAddr(me, 1)}});
        Check(p.OnPacket(sv[1].ip, sv[1].port, late.data(), late.size()) && p.Result() == Stun::Probe::OK && p.Port() == 40000,
              "probe: nothing changes after the verdict");
        uint8_t game[8] = {0x80, 1, 2, 3, 4, 5, 6, 7};
        Check(!p.OnPacket(sv[0].ip, sv[0].port, game, sizeof(game)), "probe: a game packet from a server's address is not the probe's");
    }
    {
        // no more than kMaxServers servers are used, whatever the list holds
        std::vector<FakeServer> sv;
        for ( int i = 0; i < 12; i++ )
            sv.push_back({Ip("192.0.2.1") + (uint32_t)i, 3478, false, me, 1});
        Stun::Probe p;
        p.Start(0, Servers(sv), Tids(12, 70));
        uint64_t now = 0;
        RunProbe(p, sv, now, 100000);
        Check(p.Requests() == 3 * Stun::Probe::kMaxServers && sv[8].got == 0, "probe: at most eight servers, three requests each");
    }
}

// ---- reply codes
static void ReplyCodes()
{
    namespace RC = ReplyCode;
    const uint64_t key = 0x9A3C5E7F11ull;
    std::mt19937_64 rng(11);
    int roundtrips = 0;
    for ( int n = 0; n < 20000; n++ )
    {
        uint32_t ip = (uint32_t)rng();
        const uint16_t port = (uint16_t)(1 + rng() % 65535);
        const uint64_t k = rng() & InviteCode::kKeyMask;
        if ( !RC::OutsideAddress(ip, port) )
            continue;
        const std::string c = RC::Encode(ip, port, k);
        RC::Code out;
        if ( c.size() == 19 && RC::Read(c, k, &out) == RC::OK && out.ip == ip && out.port == port )
            roundtrips++;
        else
            Check(false, "reply code round trip " + c);
    }
    Check(roundtrips > 15000, "reply codes: round trips (" + std::to_string(roundtrips) + ")");

    const uint32_t ip = Ip("198.51.100.23");
    const std::string c = RC::Encode(ip, 40123, key);
    Check(c.size() == 19 && c[4] == '-' && c[9] == '-' && c[14] == '-', "reply code: XXXX-XXXX-XXXX-XXXX");
    // fixed vectors (one per version, here and below): a change to what the tag or the code holds shows here first
    Check(c == "1RRS-P85W-WQDA-G25P", "reply code version 1: the fixed vector (" + c + ")");
    RC::Code out;
    std::string bare;
    for ( char ch : c )
        if ( ch != '-' )
            bare += (char)tolower(ch);
    Check(RC::Read(bare, key, &out) == RC::OK && out.ip == ip && out.port == 40123, "reply code: bare and lower case");
    Check(RC::Read(" " + c + "\n", key, &out) == RC::OK, "reply code: surrounding blanks");
    Check(RC::LogText(out).find("a reply code for an outside address #") == 0 && RC::LogText(out).find("198.51.100") == std::string::npos &&
              RC::LogText(out).find("40123") == std::string::npos, "reply code: logged by its address's kind only");
    // made for another invite code (another key)
    Check(RC::Read(c, key ^ 1, &out) == RC::OTHER_GAME, "reply code: another game's key: refused");
    int otherKeysPass = 0;
    for ( int n = 0; n < 20000; n++ )
        if ( RC::Read(c, rng() & InviteCode::kKeyMask, &out) == RC::OK )
            otherKeysPass++;
    Check(otherKeysPass <= 3, "reply code: random keys almost never pass the tag (" + std::to_string(otherKeysPass) + " of 20000)");
    // every single-symbol typo and every swap of neighbours
    const std::string a = InviteCode::Alphabet();
    int typosOk = 0, typos = 0;
    for ( size_t i = 0; i < c.size(); i++ )
    {
        if ( c[i] == '-' )
            continue;
        for ( char s : a )
        {
            if ( s == c[i] )
                continue;
            std::string t = c;
            t[i] = s;
            typos++;
            if ( RC::Read(t, key, &out) == RC::OK )
                typosOk++;
        }
    }
    Check(typos > 400 && typosOk == 0, "reply code: every single-symbol typo refused (" + std::to_string(typos) + ")");
    int swaps = 0;
    for ( size_t i = 0; i + 1 < bare.size(); i++ )
    {
        std::string t = bare;
        std::swap(t[i], t[i + 1]);
        if ( t != bare && RC::Read(t, key, &out) == RC::OK )
            swaps++;
    }
    Check(swaps == 0, "reply code: every swap of neighbours refused");
    Check(RC::Read(bare.substr(1), key, &out) == RC::BAD && RC::Read(bare + "0", key, &out) == RC::BAD, "reply code: a symbol missing or extra");
    Check(RC::Read("", key, &out) == RC::BAD && RC::Read("hello", key, &out) == RC::BAD && RC::Read(c + "!", key, &out) == RC::BAD,
          "reply code: no code");
    // the host's own invite code pasted into the reply row
    Check(RC::Read(InviteCode::EncodeKeyed(Ip("203.0.113.9"), 61234, key), key, &out) == RC::INVITE, "reply code: an invite code is told apart");
    Check(RC::Read(InviteCode::Encode(Ip("192.168.1.5"), 61234), key, &out) == RC::INVITE, "reply code: a home code is told apart");
    // a reply code of another version: frame 0, version 4, valid checksum
    {
        std::string v2 = c;
        // build: same bits but version 4 in the first symbol, checksum recomputed
        uint32_t crc = 0x3FF;
        std::string sym;
        for ( char ch : c )
            if ( ch != '-' )
                sym += ch;
        sym[0] = a[(InviteCode::SymbolValue(sym[0]) & 0x18) | 4];
        for ( size_t i = 0; i + 2 < sym.size(); i++ )
            crc = InviteCode::Crc10((uint64_t)InviteCode::SymbolValue(sym[i]), 5, crc);
        sym[sym.size() - 2] = a[crc >> 5];
        sym[sym.size() - 1] = a[crc & 31];
        Check(RC::Read(sym, key, &out) == RC::NEWER, "reply code: another version says so");
    }
    for ( int dual : {0, 1} )
    {
        RC::Code v;
        ZNDNet::ParseHostPort("[2001:abcd::88aa]:61234", &v.six);
        if ( dual )
        {
            v.ip = Ip("203.0.113.5");
            v.port = 50653;
        }
        const std::string t = RC::Encode(v, key);
        Check(t.size() == (dual ? 56u : 44u), "IPv6 reply length");
        Check(t == (dual ? "3SC0-721E-5VMG-03AY-D000-0000-0000-0000-0H2N-EYCP-GZY8-J"
                         : "2400-TQK8-0000-0000-0000-0004-8NBQ-K4PX-VG5P"),
              "reply code version " + std::to_string(dual ? 3 : 2) + ": the fixed vector (" + t + ")");
        RC::Code got;
        Check(RC::Read(t, key, &got) == RC::OK && ZNDNet::SameAddr(got.six, v.six) &&
              v.ip == got.ip && v.port == got.port, "IPv6 reply round trip");
        Check(RC::LogText(got).find("88aa") == std::string::npos, "reply logs hide interface");
        Check(RC::Read(t, key ^ 1, &got) == RC::OTHER_GAME, "reply for another host");
        // the tag binds every field: a code whose IPv6 port, IPv6 address, IPv4 address or IPv4 port alone was changed,
        // with the original tag and a correct CRC, is another game's
        auto forged = [&](RC::Code changed) {
            InviteCode::BitOut b;
            b.Put(changed.ip ? RC::kVersionBoth : RC::kVersion6, 5);
            if ( changed.ip )
            {
                b.Put(changed.ip, 32);
                b.Put(changed.port, 16);
            }
            for ( uint8_t byte : changed.six.ip )
                b.Put(byte, 8);
            b.Put(changed.six.Port(), 16);
            b.Put(RC::Tag6(key, v), RC::kTagBits);
            return InviteCode::FinishV2(b, changed.ip ? RC::kSymbolsBoth : RC::kSymbols6);
        };
        Check(forged(v) == t, "the forging helper makes the real code from the real fields");
        RC::Code w = v;
        w.six.SetPort(v.six.Port() + 1);
        Check(RC::Read(forged(w), key, &got) == RC::OTHER_GAME, "IPv6 reply: only the IPv6 port changed: another game's");
        w = v;
        w.six.ip[15] ^= 1;
        Check(RC::Read(forged(w), key, &got) == RC::OTHER_GAME, "IPv6 reply: only the IPv6 address changed: another game's");
        if ( dual )
        {
            w = v;
            w.port = v.port + 1;
            Check(RC::Read(forged(w), key, &got) == RC::OTHER_GAME, "dual reply: only the IPv4 port changed: another game's");
            w = v;
            w.ip = v.ip + 1;
            Check(RC::Read(forged(w), key, &got) == RC::OTHER_GAME, "dual reply: only the IPv4 address changed: another game's");
        }
        for ( size_t i = 0; i < t.size(); ++i )
            if ( t[i] != '-' )
            {
                std::string slip = t;
                slip[i] = t[i] == '1' ? '0' : '1';
                Check(RC::Read(slip, key, &got) == RC::BAD, "IPv6 reply with a typo");
            }
        Check(RC::Read(c, key, &got) == RC::OK && !got.six.Is6(), "IPv4 after IPv6 clears stale peer");
        for ( const char *bad : {"[::1]:1", "[::]:1", "[ff02::1]:1", "[fd01::1]:1", "[::ffff:1.2.3.4]:1", "[fe80::1]:1"} )
        {
            ZNDNet::ParseHostPort(bad, &v.six);
            Check(RC::Encode(v, key).empty(), "no home or invalid IPv6 destination in reply");
        }
    }
    // addresses a friend's outside address cannot be
    Check(RC::Encode(Ip("192.168.1.9"), 40000, key).empty() && RC::Encode(Ip("10.1.1.1"), 40000, key).empty() &&
          RC::Encode(Ip("127.0.0.1"), 40000, key).empty() && RC::Encode(ip, 0, key).empty() && RC::Encode(Ip("224.0.0.9"), 1, key).empty(),
          "reply code: home, loopback, port 0 and multicast make none");
    const std::string lo = RC::Encode(Ip("127.0.0.1"), 40000, key, true);
    Check(!lo.empty() && RC::Read(lo, key, &out, true) == RC::OK && RC::Read(lo, key, &out, false) == RC::NO_ADDRESS,
          "reply code: loopback only where a test stands two computers in on one");
    // what the invite box makes of a reply code: a valid code of an unknown kind (never an address, never a name)
    InviteCode::Code ic;
    Check(InviteCode::Read(c, &ic) == InviteCode::NEWER, "the invite box reads a reply code as a newer kind of code");
    Check(JoinTarget::CodeLike(c) && JoinTarget::Resolve(false, c, 61234).kind == JoinTarget::CODE_NEWER,
          "the address box never looks a reply code up as a name");
}

// ---- the punch schedule
static void Schedule()
{
    Punch::Schedule s;
    Check(!s.Due(0), "punch: idle sends nothing");
    s.Start(1000, Ip("203.0.113.70"), 50000);
    std::vector<uint64_t> at;
    for ( uint64_t t = 1000; t < 40000; t += 5 )
        if ( s.Due(t) )
            at.push_back(t - 1000);
    Check(s.Now() == Punch::Schedule::FAILED, "punch: no answer within 20 s: failed");
    Check(at.size() == 28 && at.size() <= Punch::kMaxSends, "punch: 10 fast + 18 slow datagrams (" + std::to_string(at.size()) + ")");
    Check(!at.empty() && at.back() < Punch::kWindowMs, "punch: none after the window");
    bool spacing = true;
    for ( size_t i = 1; i < at.size(); i++ )
        if ( at[i] - at[i - 1] < (at[i - 1] < Punch::kFastFor ? Punch::kFastMs : Punch::kSlowMs) )
            spacing = false;
    Check(spacing, "punch: never faster than the schedule");
    s.Start(0, Ip("203.0.113.70"), 50000);
    int n = 0;
    for ( uint64_t t = 0; t < 1000; t += 10 )
        n += s.Due(t);
    s.Heard();
    for ( uint64_t t = 1000; t < 30000; t += 10 )
        n += s.Due(t);
    Check(s.Now() == Punch::Schedule::OPEN && n == 5, "punch: heard from the friend: open, no more datagrams");
    Check(s.Is(Ip("203.0.113.70"), 50000) && !s.Is(Ip("203.0.113.70"), 50001), "punch: its peer exactly");
    // a clock that jumps far ahead does not release a burst
    s.Start(0, Ip("203.0.113.70"), 50000);
    n = s.Due(0) + s.Due(100000) + s.Due(100001);
    Check(n == 1 && s.Now() == Punch::Schedule::FAILED, "punch: a jump past the window ends it");
    // the hard bound on its own: with a spacing of 1 ms the 20 s window would allow thousands
    s.Start(0, Ip("203.0.113.70"), 50000, 1, 1);
    n = 0;
    for ( uint64_t t = 0; t < Punch::kWindowMs; t++ )
        n += s.Due(t);
    Check(n == (int)Punch::kMaxSends && s.Now() == Punch::Schedule::FAILED,
          "punch: never more than " + std::to_string(Punch::kMaxSends) + " datagrams, whatever the spacing (" + std::to_string(n) + ")");

    uint8_t p[Punch::kPacketLen];
    Punch::EncodePacket(p);
    Check(Punch::IsPacket(p, sizeof(p)) && !Punch::IsPacket(p, 7) && (p[0] & 0x80) == 0 && (p[0] & ~0x0F) != 0,
          "punch datagram: 8 bytes, no flag combination the transport takes");
}

// ---- the host's punches to several friends at once (one pending reply code per free seat) and their overall bound
static void Pending()
{
    const uint32_t f1 = Ip("198.51.100.41"), f2 = Ip("198.51.100.42"), f3 = Ip("198.51.100.43"), f4 = Ip("198.51.100.44");
    {
        Punch::Set set;
        Check(set.Start(0, f1, 50001, 3) == Punch::Set::STARTED && set.Start(100, f2, 50002, 3) == Punch::Set::STARTED &&
                  set.Start(200, f3, 50003, 3) == Punch::Set::STARTED,
              "pending: three friends' codes at once");
        Check(set.Opening() == 3 && set.Start(300, f4, 50004, 3) == Punch::Set::FULL && !set.Has(f4, 50004),
              "pending: a fourth while three are opening is refused (the host has 3 free seats at most)");
        Check(set.Start(300, f2, 50002, 3) == Punch::Set::RESTARTED && set.Opening() == 3, "pending: the same friend's code again restarts its own");
        std::map<uint64_t, int> per;   // datagrams per friend
        int total = 0;
        bool spacing = true;
        std::map<uint64_t, uint64_t> last;
        for ( uint64_t t = 300; t < 40000; t += 5 )
            set.Due(t, [&](uint32_t ip, uint16_t port) {
                const uint64_t k = ((uint64_t)ip << 16) | port;
                if ( last.count(k) && t - last[k] < Punch::kFastMs )
                    spacing = false;
                last[k] = t;
                per[k]++;
                total++;
            });
        Check(per.size() == 3, "pending: each friend gets its own punches (" + std::to_string(per.size()) + ")");
        bool each = true;
        for ( auto &kv : per )
            each = each && kv.second <= (int)Punch::kMaxSends && kv.second >= 20;
        Check(each && spacing, "pending: each friend within its own bounds (" + std::to_string(total) + " in all)");
        Check(set.Opening() == 0 && set.At(0).Now() == Punch::Schedule::FAILED, "pending: none heard within 20 s: all failed");
    }
    {
        // one friend's join gets in: only that one is open, the others go on
        Punch::Set set;
        set.Start(0, f1, 50001, 3);
        set.Start(0, f2, 50002, 3);
        int n1 = 0, n2 = 0;
        for ( uint64_t t = 0; t < 30000; t += 10 )
        {
            if ( t == 1000 )
                set.Heard(f1, 50001);
            set.Due(t, [&](uint32_t ip, uint16_t) { (ip == f1 ? n1 : n2)++; });
        }
        Check(n1 == 5 && n2 == 28, "pending: the friend heard from gets no more punches, the other its whole schedule (" + std::to_string(n1) +
                                       ", " + std::to_string(n2) + ")");
        Check(set.At(0).Now() == Punch::Schedule::OPEN && set.At(1).Now() == Punch::Schedule::FAILED, "pending: each ends on its own");
        // the next friend takes the oldest slot no longer opening; the open friend's slot is kept while a free one remains
        Check(set.Start(31000, f3, 50003, 3) == Punch::Set::STARTED && set.At(2).Is(f3, 50003) && set.At(0).Now() == Punch::Schedule::OPEN,
              "pending: a new friend takes a free slot first");
        Check(set.Start(31000, f4, 50004, 3) == Punch::Set::STARTED && set.At(0).Is(f4, 50004), "pending: then the oldest that ended");
        Check(set.Latest() == 0, "pending: the latest started is known (the row shows how it ended)");
    }
    {
        // the free seats limit how many may be opening
        Punch::Set set;
        Check(set.Start(0, f1, 50001, 1) == Punch::Set::STARTED && set.Start(0, f2, 50002, 1) == Punch::Set::FULL,
              "pending: one free seat: one code at a time");
        Check(set.Start(0, f1, 50001, 0) == Punch::Set::RESTARTED, "pending: the same friend's code again is no new seat");
        Check(Punch::Set().Start(0, f1, 50001, 0) == Punch::Set::FULL, "pending: no free seat: nothing opens");
        Check(Punch::Set().Start(0, f1, 50001, 9) == Punch::Set::STARTED, "pending: more seats than the bound counts as the bound");
        set.Due(0, [](uint32_t, uint16_t) {});
        for ( uint64_t t = 0; t <= Punch::kWindowMs; t += 1000 )
            set.Due(t, [](uint32_t, uint16_t) {});
        Check(set.Start(Punch::kWindowMs + 1, f2, 50002, 1) == Punch::Set::STARTED, "pending: a seat's code that failed frees it for the next");
        Check(set.Start(Punch::kWindowMs + 2, f1, 50001, 1) == Punch::Set::FULL, "pending: ... and a failed friend's code again waits like a new one");
    }
    {
        // the hard overall bound: codes pasted again and again (each restart is a fresh schedule of up to 30) never send
        // more than kMaxTotal datagrams in any 20 s; with a spacing of 1 ms each schedule alone would allow 30 a restart
        Punch::Set set;
        std::deque<uint64_t> sent;
        size_t worst = 0;
        uint64_t all = 0;
        const uint32_t ips[3] = {f1, f2, f3};
        for ( uint64_t t = 0; t < 120000; t++ )
        {
            if ( t % 250 == 0 )
                set.Start(t, ips[(t / 250) % 3], 50001, 3, 1, 1);
            set.Due(t, [&](uint32_t, uint16_t) {
                sent.push_back(t);
                all++;
            });
            while ( !sent.empty() && t - sent.front() >= Punch::kWindowMs )
                sent.pop_front();
            worst = std::max(worst, sent.size());
        }
        Check(worst == Punch::Set::kMaxTotal && all == set.TotalSent(),
              "pending: never more than " + std::to_string(Punch::Set::kMaxTotal) + " datagrams in any 20 s, however often codes are pasted (" +
                  std::to_string(worst) + " at most, " + std::to_string(all) + " in 120 s)");
        Check(all <= 6 * Punch::Set::kMaxTotal, "pending: over 120 s at most 6 windows' worth");
        // a clock jump does not release a burst either
        Punch::Set j;
        j.Start(0, f1, 50001, 3, 1, 1);
        j.Start(0, f2, 50002, 3, 1, 1);
        j.Start(0, f3, 50003, 3, 1, 1);
        int n = 0;
        j.Due(0, [&](uint32_t, uint16_t) { n++; });
        j.Due(1000000, [&](uint32_t, uint16_t) { n++; });
        Check(n == 3 && j.Opening() == 0, "pending: a jump past the window ends every friend's punch without a burst");
    }
}

// ---- the host lobby's "Can friends reach me?" (src/net_punch.h ReachOf): every combination of the facts it reads
static void Reach()
{
    int n = 0, bad = 0;
    for ( int m = 0; m < 128; m++ )
    {
        NetPunch::ReachFacts f;
        f.routerForwarded = m & 1;
        f.routerPublic = m & 2;
        f.routerAsking = m & 4;
        f.punchOn = m & 8;
        f.stunOk = m & 16;
        f.stunAsking = m & 32;
        f.ipv6 = m & 64;
        NetPunch::Reach want;
        if ( f.routerForwarded && f.routerPublic )
            want = NetPunch::REACH_ROUTER;     // the invite code holds the router's address: friends join directly
        else if ( f.punchOn && (f.stunOk || f.ipv6) )
            want = NetPunch::REACH_CODES;      // the code has a usable outside address
        else if ( f.routerAsking || (f.punchOn && f.stunAsking) )
            want = NetPunch::REACH_CHECKING;
        else if ( f.routerForwarded )
            want = NetPunch::REACH_INNER;      // forwarded by a router whose own address is private
        else
            want = NetPunch::REACH_NOAUTO;     // no automatic way in (a hand-forwarded port cannot be seen)
        n++;
        if ( NetPunch::ReachOf(f) != want )
        {
            bad++;
            printf("FAIL: reach: facts %d\n", m);
        }
    }
    Check(bad == 0 && n == 128, "reach: every combination of the facts");
    NetPunch::ReachFacts f;
    Check(NetPunch::ReachOf(f) == NetPunch::REACH_NOAUTO, "reach: nothing forwarded, the option Off: no automatic port (not \"home only\")");
    f.routerForwarded = true;
    Check(NetPunch::ReachOf(f) == NetPunch::REACH_INNER, "reach: forwarded by a router with a private address: an inner router");
    f.punchOn = true;
    f.stunAsking = true;
    Check(NetPunch::ReachOf(f) == NetPunch::REACH_CHECKING, "reach: ... while the STUN servers are asked: checking");
    f.stunAsking = false;
    f.ipv6 = true;
    Check(NetPunch::ReachOf(f) == NetPunch::REACH_CODES, "reach: the IPv6 code works without an IPv4 answer");
    f.ipv6 = false;
    Check(NetPunch::ReachOf(f) == NetPunch::REACH_INNER, "reach: the shorter code loses the IPv6 option");
    f.stunOk = true;
    Check(NetPunch::ReachOf(f) == NetPunch::REACH_CODES, "reach: ... then the two codes");
    f.punchOn = false;
    Check(NetPunch::ReachOf(f) == NetPunch::REACH_INNER, "reach: an old STUN answer does not count with the option Off");
}

// ---- the transport's tap (with the test SDL mutex)
static void Tap()
{
    Rendezvous rv;
    {
        Rendezvous dual;
        NetAddr peer, self;
        ParseHostPort("[2001:db8:1::55]:50000", &peer);
        ParseHostPort("[2001:db8:2::66]:61234", &self);
        std::vector<Rendezvous::Out> sent;
        const uint32_t ip = Ip("203.0.113.5");
        const NetAddr four = NetAddr::V4(ip, 51000);
        dual.TestClosedRouter(true);
        Check(dual.TestRouterDrops(four) && dual.TestRouterDrops(peer), "stand-in starts closed for both families");
        dual.PunchStart(0, ip, 51000, 1, peer, self);
        dual.Due(0, &sent);
        Check(!dual.TestRouterDrops(peer) && dual.TestRouterDrops(four) && dual.TestRouterDrops(self),
              "only the IPv6 peer just contacted can answer");
        dual.Due(Punch::kFastMs, &sent);
        Check(sent.size() == 2 && SameAddr(sent[0].six, peer) && SameAddr(sent[0].local, self) &&
              sent[1].ip == ip && sent[1].port == 51000 && dual.PunchNow().opening == 1, "one guest, both families, pinned source");
        Check(!dual.TestRouterDrops(four) && dual.TestRouterDrops(NetAddr::V4(ip, 51001)), "IPv4 opening is port-specific");
        dual.TestClosedRouter(false);
        dual.TestClosedRouter(true);
        Check(dual.TestRouterDrops(four) && dual.TestRouterDrops(peer), "reset forgets both openings");
        dual.WatchHost(0, 0, self);
        uint8_t msg[Punch::kPacketLen];
        Punch::EncodePacket(msg);
        Check(dual.Tap6(self, msg, sizeof(msg)) && dual.PunchesSeen() == 1 && dual.PunchNow().opening == 1,
              "a known host packet is counted but never answered");
        Check(!dual.Tap6(peer, msg, 1) && !dual.PunchNow().opening, "IPv6 join ends both attempts");
        dual.Due(1500, &sent);
        Check(sent.size() == 2, "nothing sent after either family connects");
        dual.PunchStart(2000, ip, 51000, 1, peer, self);
        sent.clear();
        for ( uint32_t t = 2000; t < 25000; t += 10 )
            dual.Due(t, &sent);
        Check(sent.size() <= Punch::kMaxSends && !dual.PunchNow().opening, "both families share the send budget");
    }
    const uint32_t s1 = Ip("192.0.2.1"), s2 = Ip("192.0.2.2"), me = Ip("203.0.113.5");
    std::vector<Stun::Probe::Server> sv(2);
    sv[0].ip = s1; sv[0].port = 3478;
    sv[1].ip = s2; sv[1].port = 3478;
    const std::vector<Stun::Tid> tids = Tids(2, 80);
    rv.StunStart(0, sv, tids);
    std::vector<Rendezvous::Out> out;
    rv.Due(0, &out);
    Check(out.size() == 2 && out[0].len == 20 && out[0].ip == s1, "tap: two requests due");
    const std::vector<uint8_t> r1 = Response(tids[0], {{Stun::kAttrXorMapped, XorAddr(me, 61234)}});
    Check(!rv.Tap(Ip("192.0.2.9"), 3478, r1.data(), r1.size()), "tap: an answer from an address not asked goes on (and is dropped there)");
    Check(rv.Tap(s1, 3478, r1.data(), r1.size()) && rv.StunNow().answers == 1, "tap: the server's answer is taken");
    uint8_t join[4] = {0x80, 0x0C, 0, 0};
    Check(!rv.Tap(s1, 3478, join, sizeof(join)), "tap: a game packet from a server's address goes on");
    const std::vector<uint8_t> r2 = Response(tids[1], {{Stun::kAttrXorMapped, XorAddr(me, 61234)}});
    Check(rv.Tap(s2, 3478, r2.data(), r2.size()) && rv.StunNow().verdict == Stun::Probe::OK && rv.StunNow().port == 61234, "tap: OK");

    // the host's punch
    const uint32_t friendIp = Ip("198.51.100.40");
    rv.PunchStart(0, friendIp, 50001);
    out.clear();
    rv.Due(0, &out);
    Check(out.size() == 1 && out[0].len == Punch::kPacketLen && out[0].ip == friendIp && out[0].port == 50001, "tap: a punch due to the friend");
    Check(!rv.Tap(friendIp, 50001, join, sizeof(join)) && rv.PunchNow().slot[rv.PunchNow().latest].state == Punch::Schedule::OPEN,
          "tap: the friend's join opens the way and goes on to the transport");
    uint8_t p[Punch::kPacketLen];
    Punch::EncodePacket(p);
    Check(rv.Tap(Ip("198.51.100.99"), 1, p, sizeof(p)) && rv.PunchesSeen() == 0, "tap: a punch from anyone is taken, never passed on, not counted");
    rv.WatchHost(Ip("203.0.113.80"), 61234);
    Check(rv.Tap(Ip("203.0.113.80"), 61234, p, sizeof(p)) && rv.PunchesSeen() == 1, "tap: the guest counts its host's punches");
}

// ---- a simulated pair of home routers
struct Nat
{
    uint32_t pub;
    bool perDestination;             // a new outside port for every destination ("symmetric")
    uint16_t nextPort = 40000;
    std::map<std::tuple<uint32_t, uint16_t, uint32_t, uint16_t>, uint16_t> map;   // (inside, dest or 0) -> outside port
    std::map<uint16_t, std::pair<uint32_t, uint16_t>> back;                       // outside port -> inside
    std::set<std::tuple<uint16_t, uint32_t, uint16_t>> allowed;                   // (outside port, remote): it may answer

    uint16_t Out(uint32_t inIp, uint16_t inPort, uint32_t dIp, uint16_t dPort)
    {
        const auto k = perDestination ? std::make_tuple(inIp, inPort, dIp, dPort) : std::make_tuple(inIp, inPort, 0u, (uint16_t)0);
        auto it = map.find(k);
        uint16_t p;
        if ( it == map.end() )
        {
            p = nextPort++;
            map[k] = p;
            back[p] = std::make_pair(inIp, inPort);
        }
        else
            p = it->second;
        allowed.insert(std::make_tuple(p, dIp, dPort));   // port-restricted: only that address and port may answer
        return p;
    }
    bool In(uint16_t outPort, uint32_t sIp, uint16_t sPort, uint32_t *inIp, uint16_t *inPort)
    {
        if ( !allowed.count(std::make_tuple(outPort, sIp, sPort)) )
            return false;
        *inIp = back[outPort].first;
        *inPort = back[outPort].second;
        return true;
    }
};

struct Dgram
{
    uint32_t sIp; uint16_t sPort; uint32_t dIp; uint16_t dPort;
    std::vector<uint8_t> d;
    uint64_t at;
};

struct World
{
    Nat hostNat{Ip("203.0.113.10"), false}, guestNat{Ip("198.51.100.20"), false};
    uint32_t hostIn = Ip("192.168.1.10"), guestIn = Ip("192.168.0.20");
    uint16_t hostPort = 61234, guestPort = 52000;
    std::vector<FakeServer> stun = {{Ip("192.0.2.1"), 3478, true, 0, 0}, {Ip("192.0.2.2"), 19302, true, 0, 0}};
    Rendezvous host, guest;
    std::deque<Dgram> wire;
    int guestJoinsAtHost = 0, hostPunchesAtGuest = 0, droppedAtHostRouter = 0;

    // a datagram leaves `fromIn` (inside address) through its router; 20 ms later it arrives at its destination
    void Send(bool fromHost, uint32_t dIp, uint16_t dPort, const uint8_t *d, size_t len, uint64_t now)
    {
        Nat &n = fromHost ? hostNat : guestNat;
        const uint16_t op = n.Out(fromHost ? hostIn : guestIn, fromHost ? hostPort : guestPort, dIp, dPort);
        wire.push_back(Dgram{n.pub, op, dIp, dPort, std::vector<uint8_t>(d, d + len), now + 20});
    }

    void Deliver(uint64_t now)
    {
        while ( !wire.empty() && wire.front().at <= now )
        {
            Dgram g = wire.front();
            wire.pop_front();
            for ( FakeServer &s : stun )
                if ( g.dIp == s.ip && g.dPort == s.port )
                {
                    Stun::Tid t;
                    memcpy(t.b, &g.d[8], 12);
                    const std::vector<uint8_t> r = Response(t, {{Stun::kAttrXorMapped, XorAddr(g.sIp, g.sPort)}});
                    wire.push_back(Dgram{s.ip, s.port, g.sIp, g.sPort, r, now + 20});
                }
            for ( int side = 0; side < 2; side++ )
            {
                Nat &n = side == 0 ? hostNat : guestNat;
                if ( g.dIp != n.pub )
                    continue;
                uint32_t ii;
                uint16_t ip2;
                if ( !n.In(g.dPort, g.sIp, g.sPort, &ii, &ip2) )
                {
                    if ( side == 0 )
                        droppedAtHostRouter++;
                    continue;   // the router drops what no inside computer asked for
                }
                Rendezvous &rv = side == 0 ? host : guest;
                if ( rv.Tap(g.sIp, g.sPort, g.d.data(), g.d.size()) )
                {
                    if ( side == 1 && Punch::IsPacket(g.d.data(), g.d.size()) )
                        hostPunchesAtGuest++;
                    continue;
                }
                if ( side == 0 && g.d[0] == 0x80 )
                    guestJoinsAtHost++;   // the guest's join reached the host's transport
            }
        }
    }
};

static std::vector<Stun::Probe::Server> WorldServers(const World &w)
{
    return Servers(w.stun);
}

// one exchange: both ask STUN, the codes are swapped, the host punches, the guest sends its join once a second.
// `hostPastes`: whether the host's player pastes the reply code; `guestStaysMs`: how long the guest's game keeps trying
static void Exchange(World &w, bool hostPastes, uint64_t guestStaysMs, Stun::Probe::Verdict *hv, Stun::Probe::Verdict *gv,
                     Punch::Schedule::State *ps, uint32_t *punches, uint64_t *openedAt)
{
    uint64_t now = 0;
    w.host.StunStart(now, WorldServers(w), Tids(2, 100));
    w.guest.StunStart(now, WorldServers(w), Tids(2, 200));
    bool pasted = false;
    uint64_t nextJoin = 0;
    *openedAt = 0;
    *punches = 0;
    for ( ; now < 60000; now += 10 )
    {
        std::vector<Rendezvous::Out> out;
        w.host.Due(now, &out);
        for ( const Rendezvous::Out &o : out )
        {
            if ( o.len == Punch::kPacketLen )
                (*punches)++;
            w.Send(true, o.ip, o.port, o.bytes, o.len, now);
        }
        out.clear();
        w.guest.Due(now, &out);
        for ( const Rendezvous::Out &o : out )
            w.Send(false, o.ip, o.port, o.bytes, o.len, now);
        const Rendezvous::StunView hs = w.host.StunNow(), gs = w.guest.StunNow();
        // the guest's game starts its join at once (to the host's code address) and keeps sending it once a second
        if ( hs.verdict != Stun::Probe::RUNNING && now >= nextJoin && now < guestStaysMs )
        {
            const uint8_t join[6] = {0x80, 0x01, 'j', 'o', 'i', 'n'};
            w.Send(false, hs.ip, hs.port, join, sizeof(join), now);
            nextJoin = now + 1000;
        }
        // the reply code reaches the host's player by chat 3 s after the guest's game showed it
        if ( hostPastes && !pasted && gs.verdict == Stun::Probe::OK && now > 3000 )
        {
            pasted = true;
            w.host.PunchStart(now, gs.ip, gs.port);
        }
        w.Deliver(now);
        if ( !*openedAt && w.guestJoinsAtHost > 0 )
            *openedAt = now;
    }
    *hv = w.host.StunNow().verdict;
    *gv = w.guest.StunNow().verdict;
    const Rendezvous::PunchesView pv = w.host.PunchNow();
    *ps = pv.latest >= 0 ? pv.slot[pv.latest].state : Punch::Schedule::IDLE;
}

static void Routers()
{
    {
        // both routers keep one outside port: the way opens
        World w;
        Stun::Probe::Verdict hv, gv;
        Punch::Schedule::State ps;
        uint32_t punches;
        uint64_t opened;
        Exchange(w, true, 300000, &hv, &gv, &ps, &punches, &opened);
        Check(hv == Stun::Probe::OK && gv == Stun::Probe::OK, "routers (cone): both probes OK");
        Check(w.host.StunNow().ip == w.hostNat.pub && w.guest.StunNow().ip == w.guestNat.pub, "routers (cone): each learns its router's address");
        Check(w.droppedAtHostRouter > 0, "routers (cone): the guest's joins are dropped by the host's router before the punch");
        Check(opened > 3000 && opened < 6000, "routers (cone): the guest's join gets in soon after the paste (" + std::to_string(opened) + " ms)");
        Check(ps == Punch::Schedule::OPEN && punches >= 1 && punches <= 10, "routers (cone): open, few punches (" + std::to_string(punches) + ")");
        Check(w.hostPunchesAtGuest >= 1, "routers (cone): the host's punches reach the guest's game");
    }
    {
        // the guest's router gives a port per destination: the guest's probe says so before anything is swapped
        World w;
        w.guestNat.perDestination = true;
        Stun::Probe::Verdict hv, gv;
        Punch::Schedule::State ps;
        uint32_t punches;
        uint64_t opened;
        Exchange(w, true, 300000, &hv, &gv, &ps, &punches, &opened);
        Check(hv == Stun::Probe::OK && gv == Stun::Probe::CHANGES, "routers (guest per destination): detected beforehand");
        // the page does not show a reply code then; even if a code were made, the way would not open:
        Check(opened == 0, "routers (guest per destination): nothing would get in");
    }
    {
        // the host's router gives a port per destination: detected on the host
        World w;
        w.hostNat.perDestination = true;
        Stun::Probe::Verdict hv, gv;
        Punch::Schedule::State ps;
        uint32_t punches;
        uint64_t opened;
        Exchange(w, false, 300000, &hv, &gv, &ps, &punches, &opened);
        Check(hv == Stun::Probe::CHANGES, "routers (host per destination): detected on the host");
    }
    {
        // the host's player never pastes the reply code: the host sends nothing to the guest; the guest's join stays
        // outside and the guest's game gives up when its wait ends
        World w;
        Stun::Probe::Verdict hv, gv;
        Punch::Schedule::State ps;
        uint32_t punches;
        uint64_t opened;
        Exchange(w, false, 30000, &hv, &gv, &ps, &punches, &opened);
        Check(opened == 0 && punches == 0 && ps == Punch::Schedule::IDLE, "routers (no paste): nothing opens, the host sends nothing");
        Check(w.wire.empty(), "routers (no paste): nothing left in flight after the guest stopped");
    }
    {
        // the guest's game left before the host pasted: the host's punch ends after its window, within its bound
        World w;
        Stun::Probe::Verdict hv, gv;
        Punch::Schedule::State ps;
        uint32_t punches;
        uint64_t opened;
        Exchange(w, true, 1500, &hv, &gv, &ps, &punches, &opened);
        Check(opened == 0 && ps == Punch::Schedule::FAILED && punches == 28, "routers (guest gone): failed cleanly after 28 punches (" +
              std::to_string(punches) + ")");
    }
}

// ---- the settings file's server list
static void ServerList()
{
    int bad = 0;
    bool fromFile = false;
    std::vector<NetPunch::ServerName> s = NetPunch::ServersFromText("", &bad, &fromFile);
    Check(!fromFile && bad == 0 && s.size() == 3 && s[0].host == "stun.l.google.com" && s[0].port == 19302 &&
          s[1].host == "stun.cloudflare.com" && s[2].port == 3478, "servers: the defaults without a file");
    s = NetPunch::ServersFromText("; my own\nserver stun.example.net:3478\r\n  server 192.0.2.44:19302 ; second\n\nserver bad name:1\n"
                                  "server x.example:0\nserver x.example:70000\nhost y.example:3478\nserver z.example\n",
                                  &bad, &fromFile);
    Check(fromFile && s.size() == 2 && s[0].host == "stun.example.net" && s[1].host == "192.0.2.44" && s[1].port == 19302 && bad == 5,
          "servers: the file's list, bad lines counted and skipped (" + std::to_string(bad) + ")");
    std::string many;
    for ( int i = 0; i < 12; i++ )
        many += "server s" + std::to_string(i) + ".example:3478\n";
    s = NetPunch::ServersFromText(many, &bad, &fromFile);
    Check(s.size() == 8 && bad == 4, "servers: at most eight");
    s = NetPunch::ServersFromText("server :3478\nserver -x.example:1\n", &bad, &fromFile);
    Check(!fromFile && s.size() == 3 && bad == 2, "servers: only bad lines: the defaults");
}

#ifndef _WIN32
// ---- two stand-in STUN servers on loopback, asked over a real socket
struct StandIn
{
    int fd = -1;
    uint16_t port = 0;
    int portShift = 0;     // reports the asker's port plus this (a router with a port per destination)
    bool wrongTid = false; // answers with another transaction id first
    std::thread th;
    std::atomic<bool> stop{false};

    bool Open()
    {
        fd = socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = 0;
        if ( fd < 0 || bind(fd, (sockaddr *)&a, sizeof(a)) != 0 )
            return false;
        socklen_t l = sizeof(a);
        getsockname(fd, (sockaddr *)&a, &l);
        port = ntohs(a.sin_port);
        th = std::thread([this]() {
            while ( !stop )
            {
                pollfd p = {fd, POLLIN, 0};
                if ( poll(&p, 1, 50) <= 0 )
                    continue;
                uint8_t buf[600];
                sockaddr_in from;
                socklen_t fl = sizeof(from);
                const ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, (sockaddr *)&from, &fl);
                if ( n != 20 || Stun::GetU16(buf) != Stun::kBindingRequest || Stun::GetU32(buf + 4) != Stun::kCookie )
                    continue;
                Stun::Tid t;
                memcpy(t.b, buf + 8, 12);
                const uint32_t ip = ntohl(from.sin_addr.s_addr);
                const uint16_t pt = (uint16_t)(ntohs(from.sin_port) + portShift);
                if ( wrongTid )
                {
                    const std::vector<uint8_t> w = Response(MakeTid(4242), {{Stun::kAttrXorMapped, XorAddr(ip, 1)}});
                    sendto(fd, w.data(), w.size(), 0, (sockaddr *)&from, fl);
                }
                const std::vector<uint8_t> r = Response(t, {{0x8022, {'s', 't', 'a', 'n', 'd', '-', 'i', 'n'}},
                                                            {Stun::kAttrXorMapped, XorAddr(ip, pt)}});
                sendto(fd, r.data(), r.size(), 0, (sockaddr *)&from, fl);
            }
        });
        return true;
    }
    ~StandIn()
    {
        stop = true;
        if ( th.joinable() )
            th.join();
        if ( fd >= 0 )
            close(fd);
    }
};

// the game's side: one socket, the probe through the Rendezvous exactly as the transport's threads drive it
static Stun::Probe::Verdict AskOverLoopback(const std::vector<NetPunch::ServerName> &names, uint16_t *mine, Rendezvous::StunView *view,
                                            int *spoofsTaken)
{
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(fd, (sockaddr *)&a, sizeof(a));
    socklen_t l = sizeof(a);
    getsockname(fd, (sockaddr *)&a, &l);
    *mine = ntohs(a.sin_port);

    NetPunch::Lookup look;
    look.Start(names);
    for ( int i = 0; i < 500 && !look.Done(); i++ )
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    Rendezvous rv;
    std::vector<Stun::Tid> tids;
    for ( size_t i = 0; i < names.size(); i++ )
        tids.push_back(MakeTid(300 + (uint32_t)i));
    rv.StunStart(0, look.Result(), tids);
    const auto t0 = std::chrono::steady_clock::now();
    *spoofsTaken = 0;
    for ( ;; )
    {
        const uint64_t now = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        std::vector<Rendezvous::Out> out;
        rv.Due(now, &out);
        for ( const Rendezvous::Out &o : out )
        {
            sockaddr_in d;
            memset(&d, 0, sizeof(d));
            d.sin_family = AF_INET;
            d.sin_addr.s_addr = htonl(o.ip);
            d.sin_port = htons(o.port);
            sendto(fd, o.bytes, o.len, 0, (sockaddr *)&d, sizeof(d));
        }
        pollfd p = {fd, POLLIN, 0};
        if ( poll(&p, 1, 10) > 0 )
        {
            uint8_t buf[700];
            sockaddr_in from;
            socklen_t fl = sizeof(from);
            const ssize_t n = recvfrom(fd, buf, sizeof(buf), 0, (sockaddr *)&from, &fl);
            if ( n > 0 )
                rv.Tap(ntohl(from.sin_addr.s_addr), ntohs(from.sin_port), buf, (size_t)n);
        }
        *view = rv.StunNow();
        if ( view->verdict != Stun::Probe::RUNNING || now > 15000 )
            break;
    }
    close(fd);
    return view->verdict;
}

static void Loopback()
{
    uint32_t lo = 0;
    Check(NetPunch::ResolveIPv4("127.0.0.1", &lo) && lo == Ip("127.0.0.1"), "lookup: a dotted address needs no name server");
    Check(!NetPunch::ResolveIPv4("bad name", &lo) && !NetPunch::ResolveIPv4("", &lo), "lookup: a bad name is not looked up");
    {
        StandIn a, b;
        b.wrongTid = true;
        Check(a.Open() && b.Open(), "stand-ins open");
        uint16_t mine = 0;
        Rendezvous::StunView v;
        int spoofs = 0;
        const Stun::Probe::Verdict r = AskOverLoopback({{"127.0.0.1", a.port}, {"127.0.0.1", b.port}}, &mine, &v, &spoofs);
        Check(r == Stun::Probe::OK && v.ip == Ip("127.0.0.1") && v.port == mine,
              "loopback: two stand-ins see this socket's own port: OK (" + std::to_string(v.port) + " / " + std::to_string(mine) + ")");
        // (one request each when the stand-ins answer at once; a loaded machine may resend: at most three each)
        Check(v.requests >= 2 && v.requests <= 6, "loopback: at most three requests each (" + std::to_string(v.requests) + ")");
    }
    {
        StandIn a, b;
        b.portShift = 7;
        Check(a.Open() && b.Open(), "stand-ins open (port per destination)");
        uint16_t mine = 0;
        Rendezvous::StunView v;
        int spoofs = 0;
        const Stun::Probe::Verdict r = AskOverLoopback({{"127.0.0.1", a.port}, {"127.0.0.1", b.port}}, &mine, &v, &spoofs);
        Check(r == Stun::Probe::CHANGES && v.otherPort == (uint16_t)(mine + 7), "loopback: a different port seen: CHANGES");
    }
    {
        // the first server is silent (a closed port), the second and third answer
        StandIn b, c;
        Check(b.Open() && c.Open(), "stand-ins open (one silent)");
        uint16_t mine = 0;
        Rendezvous::StunView v;
        int spoofs = 0;
        const Stun::Probe::Verdict r = AskOverLoopback({{"127.0.0.1", 9}, {"127.0.0.1", b.port}, {"127.0.0.1", c.port}}, &mine, &v, &spoofs);
        // (the silent one gets its three; the others one each, or up to three on a loaded machine)
        Check(r == Stun::Probe::OK && v.requests >= 5 && v.requests <= 9,
              "loopback: a silent server is given up and replaced (" + std::to_string(v.requests) + " requests)");
    }
}
#endif

// the host keeps its outside port (NetPunch::KeepAsk): one server every 10 s while an internet invite is out or a
// friend's way is open, the full check every 25 s, nothing while datagrams to a friend go out or once the invite is old;
// over a simulated 60 s with an invite out: 7 asks (2 full, 5 one-server: at 10, 20, 25 full, 35, 45, 50 full, 60 s),
// never 2 within 5 s
static void KeepAlive()
{
    using namespace NetPunch;
    Check(KeepAsk(false, false, false, 0, 99999, 99999) == KEEP_NONE, "keep-alive: no invite out, no way open: nothing");
    Check(KeepAsk(true, false, true, 0, 99999, 99999) == KEEP_NONE, "keep-alive: datagrams to a friend going out: nothing");
    Check(KeepAsk(true, false, false, kStunKeepForMs, 99999, 99999) == KEEP_NONE, "keep-alive: the invite is 30 min old: nothing");
    Check(KeepAsk(true, true, false, kStunKeepForMs, kStunFullMs, 0) == KEEP_FULL, "keep-alive: an old invite but a friend's way open: asked");
    Check(KeepAsk(true, false, false, 0, kStunFullMs - 1, kStunAliveMs - 1) == KEEP_NONE, "keep-alive: asked 9.999 s ago: nothing yet");
    Check(KeepAsk(true, false, false, 0, kStunFullMs - 1, kStunAliveMs) == KEEP_ONE, "keep-alive: 10 s since any ask: one server");
    Check(KeepAsk(true, false, false, 0, kStunFullMs, kStunAliveMs) == KEEP_FULL, "keep-alive: 25 s since the full check: the full check");
    Check(KeepAsk(true, false, false, 0, kStunFullMs, 0) == KEEP_FULL, "keep-alive: the full check is never put off by a keep-alive");
    // a minute in 100 ms steps, the session's first full check at 0
    uint32_t full = 0, any = 0;
    int fulls = 0, ones = 0, closest = 1 << 30;
    for ( uint32_t t = 100; t <= 60000; t += 100 )
    {
        const Keep k = KeepAsk(true, false, false, t, t - full, t - any);
        if ( k == KEEP_NONE )
            continue;
        closest = std::min(closest, (int)(t - any));
        any = t;
        if ( k == KEEP_FULL )
        {
            full = t;
            fulls++;
        }
        else
            ones++;
    }
    Check(fulls == 2 && ones == 5, "keep-alive: a minute: 2 full checks and 5 one-server asks (" + std::to_string(fulls) + ", " + std::to_string(ones) + ")");
    Check(closest == 5000, "keep-alive: two asks at least 5 s apart (" + std::to_string(closest) + " ms)");
}

// what the host's lobby feeds the keep-alive (NetPunch::Keeper): it runs only from a successful internet copy or a recent
// exchange, ends when they expire, backs off starts that send nothing, checks a changed answer at once and retries
// failed full checks, and a copy after a long quiet asks a fresh answer first
static void Keeper()
{
    using namespace NetPunch;
    // asks over `ms` milliseconds in 100 ms frames from `from`, the probe answering at once with the held address
    auto run = [](NetPunch::Keeper &k, uint32_t from, uint32_t ms, bool freeSeat, bool opening, bool startOk, int *fulls, int *ones) {
        *fulls = *ones = 0;
        for ( uint32_t t = from; t < from + ms; t += 100 )
        {
            const Keep a = k.Ask(t, freeSeat, opening);
            if ( a == KEEP_NONE )
                continue;
            if ( !startOk )
            {
                k.StartFailed(t);
                (*ones)++;   // (counted as tries)
                continue;
            }
            k.Started(t, a == KEEP_FULL);
            k.Answer(t, a == KEEP_FULL, true, true);
            (a == KEEP_FULL ? *fulls : *ones)++;
        }
    };
    int f = 0, o = 0;
    {
        NetPunch::Keeper k;
        k.Started(0, true);
        k.Answer(0, true, true, true);
        run(k, 100, 120000, true, false, true, &f, &o);
        Check(f == 0 && o == 0, "keeper: hosting without a copy keeps nothing alive (" + std::to_string(f + o) + " asks)");
        k.Copied(120000);
        run(k, 120000, 60000, true, false, true, &f, &o);
        Check(f == 3 && o == 4, "keeper: after a copy, a minute: a full check at once, 2 more and 4 keep-alives (" + std::to_string(f) + ", " + std::to_string(o) + ")");
        run(k, 120000 + 60000, kStunKeepForMs, true, false, true, &f, &o);
        run(k, 120000 + kStunKeepForMs, 120000, true, false, true, &f, &o);
        Check(f == 0 && o == 0, "keeper: 30 min after the copy: nothing more");
        run(k, 120000 + kStunKeepForMs + 120000, 60000, false, false, true, &f, &o);
        Check(f == 0 && o == 0, "keeper: every seat taken: nothing");
        // a recopy starts it again; a copy after the long quiet asks a fresh answer first
        const uint32_t t = 120000 + kStunKeepForMs + 200000;
        Check(k.CopyNeedsCheck(t), "keeper: a copy after a long quiet asks a fresh answer first");
        k.WantFull();
        Check(k.Ask(t, true, false) == KEEP_FULL, "keeper: ... the full check at once");
        k.Started(t, true);
        k.Answer(t + 300, true, true, true);
        Check(!k.CopyNeedsCheck(t + 400), "keeper: ... then the copy goes");
        k.Copied(t + 400);
        Check(k.Ask(t + 400 + kStunAliveMs, true, false) == KEEP_ONE, "keeper: a recopy keeps it alive again");
    }
    {
        // an exchange: alive while it opens (nothing asked while datagrams go out) and for 2 min after its last change
        NetPunch::Keeper k;
        k.Started(0, true);
        k.Answer(0, true, true, true);
        k.Exchange(1000);
        Check(k.Ask(1000 + kStunFullMs, true, true) == KEEP_NONE, "keeper: datagrams going out: nothing asked");
        k.Exchange(21000);   // failed (or opened) at 21 s
        run(k, 21000, kExchangeKeepMs, false, false, true, &f, &o);
        Check(f + o > 0, "keeper: a recent exchange keeps it alive");
        run(k, 21000 + kExchangeKeepMs, 300000, false, false, true, &f, &o);
        Check(f == 0 && o == 0, "keeper: an exchange that ended (failed, or the friend left) stops counting after 2 min");
    }
    {
        // starts that send nothing back off: 10 s, 20 s, 40 s, then 60 s
        NetPunch::Keeper k;
        k.Started(0, true);
        k.Answer(0, true, true, true);
        k.Copied(0);
        run(k, 100, 300000, true, false, false, &f, &o);
        Check(o <= 8 && o >= 5, "keeper: failed starts back off (" + std::to_string(o) + " tries in 5 min, not one a frame)");
        k.failures = 0;
        Check(k.Ask(300000, true, false) != KEEP_NONE, "keeper: a start that works ends the back-off");
    }
    {
        // a keep-alive names another address: the full check at once, unconfirmed until it answers
        NetPunch::Keeper k;
        k.Started(0, true);
        k.Answer(0, true, true, true);
        k.Copied(0);
        k.Started(10000, false);
        Check(k.Answer(10000, false, true, false), "keeper: a keep-alive's new address is taken");
        Check(k.unconfirmed && k.CopyNeedsCheck(10100), "keeper: ... unconfirmed, a copy waits");
        Check(k.Ask(10100, true, false) == KEEP_FULL, "keeper: ... the full check at once (not 25 s later)");
        Check(k.Ask(10100, true, true) == KEEP_FULL, "keeper: ... even while datagrams go out");
        k.Started(10100, true);
        Check(!k.Answer(10400, true, false, false), "keeper: a full check with no answer keeps the held address");
        Check(k.unconfirmed, "keeper: ... and it stays unconfirmed");
        Check(k.Ask(10400 + kStunFullMs, true, false) == KEEP_FULL, "keeper: ... the full check is asked again at its pace");
        k.Started(10400 + kStunFullMs, true);
        k.Answer(10400 + kStunFullMs + 300, true, true, false);
        Check(!k.unconfirmed && !k.CopyNeedsCheck(10400 + kStunFullMs + 400), "keeper: a full check that answers confirms it");
    }
    {
        // servers that disagree (no address): retried at the full check's pace while the invite is out, not given up
        NetPunch::Keeper k;
        k.Started(0, true);
        k.Answer(0, true, false, false);
        k.Copied(0);
        Check(k.Ask(kStunFullMs, true, false) == KEEP_FULL, "keeper: a failed full check is tried again while the invite is out");
    }
}

int main()
{
    Codec();
    ProbeCases();
    ReplyCodes();
    Schedule();
    Pending();
    Reach();
    Tap();
    Routers();
    ServerList();
    KeepAlive();
    Keeper();
#ifndef _WIN32
    Loopback();
#endif
    printf("punch_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
