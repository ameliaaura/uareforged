// The network transport's receive side, fed bytes directly (no sockets, no threads: tests/fake_sdlnet stands in for
// SDL): the packet reader, message assembly, the host's join (challenge, echo, session token, join secret, limits per
// address), the packets of a joined player, what the host passes on, the game's event queue, the receive thread's
// filter, and what a guest takes from its host. Build (also with -fsanitize=address,undefined):
//   c++ -std=c++14 -Wall -Itests/fake_sdlnet -Isrc tests/znd_transport_test.cpp src/netlib/netsecure.cpp src/netlib/zndNet.cpp src/netlib/single.cpp src/netlib/udpio.cpp
//       src/netlib/single_threads.cpp src/netlib/client.cpp src/netlib/client_threads.cpp -o znd_transport_test
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "netlib/zndNet.h"
#include "invite_code.h"   // the internet invite code's join key, end to end
#include "join_target.h"
#include "lan_ask.h"     // the co-op host's requests: the real table behind the decider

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

static const char *kServ = "UA:SOURCE TEST NETWORK";
static const std::string kIdent = "UAR|2|0.9.9|abc|C14";

// an IPv4 address and port as SDL_net keeps them (network byte order in memory), as the transport's address
static NetAddr Addr(uint32_t host, uint16_t port)
{
    return NetAddr::V4Net(host, port);
}

// a.b.c.d as SDLNet keeps it (network byte order in memory: the first byte is a)
static NetAddr IP(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint16_t port)
{
    NetAddr x = NetAddr::V4((uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)c << 8 | d, 0);
    x.port = port;
    return x;
}

// the game's join check, reduced: identities must match; then a started or full game refuses
static uint8_t SameIdent(const std::string &mine, const std::string &theirs, bool open, bool hasSlot)
{
    if ( theirs != mine )
        return ERR_CONN_VERSION;
    if ( !open )
        return ERR_CONN_CLOSED;
    if ( !hasSlot )
        return ERR_CONN_FULL;
    return 0;
}

struct Out
{
    NetAddr to;
    std::vector<uint8_t> b;
};

// a transport whose queued sends can be taken as wire bytes and which can be fed datagrams as its update thread would
template <class Base>
class Tap : public Base
{
public:
    using Base::Base;

    bool keepGarant = false;   // as the send thread: a guaranteed message, once sent, waits in the confirm queue

    std::vector<Out> Drain()
    {
        SendingList take;
        SDL_LockMutex(this->sendPktListMutex);
        take.swap(this->sendPktList);
        SDL_UnlockMutex(this->sendPktListMutex);
        std::vector<Out> r;
        std::vector<uint8_t> buf(ZNDNET_BUFF_SIZE);
        UDPpacket pkt;
        memset(&pkt, 0, sizeof(pkt));
        pkt.data = buf.data();
        pkt.maxlen = (int)buf.size();
        for (SendingData *d : take)
        {
            for (;;)
            {
                const uint8_t res = Base::PrepareOutPacket(*d, pkt, this->sysToken);
                if ( res == 0 )
                    break;
                Out o;
                o.to = d->addr.addr;
                o.b.assign(buf.begin(), buf.begin() + pkt.len);
                r.push_back(o);
                if ( res == 1 )
                    break;
            }
            if ( keepGarant && (d->flags & PKT_FLAG_GARANT) && d->tr_cnt )
            {
                d->timeout = TIMEOUT_GARANT + this->ttime.GetTicks();
                this->confirmQueue.push_back(d);
                continue;
            }
            delete d;
        }
        return r;
    }

    void Feed(const NetAddr &from, const std::vector<uint8_t> &bytes)
    {
        UDPpacket u;
        memset(&u, 0, sizeof(u));
        u.data = (Uint8 *)(bytes.empty() ? nullptr : bytes.data());
        u.len = (int)bytes.size();
        Pkt *p = this->Recv_PreparePacket(new InRawPkt(&u, from));
        if ( p )
        {
            if ( p->flags & PKT_FLAG_SYSTEM )
                this->ProcessSystemPkt(p);
            else if ( this->Recv_Accept(p) )   // (as the update thread: acknowledged, a repeat goes no further)
                this->ProcessRegularPkt(p);
            delete p;
        }
    }

    // events of a type waiting for the game (taken out)
    int Take(uint32_t type)
    {
        int n = 0;
        while ( Event *e = this->Events_PeekByType(type) )
        {
            n++;
            delete e;
        }
        return n;
    }
};

class TestHost : public Tap<ZNDSingle>
{
public:
    TestHost() : Tap<ZNDSingle>(kServ) {}
    using ZNDSingle::Setup;
    using ZNDNet::SrvSessionBroadcast;
    using ZNDSingle::InterprocessUpdate;
    using ZNDSingle::RecvFilter;
    using ZNDSingle::RecvTake6;
    using ZNDNet::Recv_PopInRaw;
    using ZNDSingle::PreJoinShape;
    using ZNDNet::Events_Push;
    using ZNDNet::PendingCheck;
    NetUsersPack &Users() { return users; }
    PartedList &Pending() { return pendingPkt; }
    SendingList &ConfirmQ() { return confirmQueue; }
    size_t EventCount() { return eEventList.size(); }
    InRawList &RawQ() { return recvPktList; }
    uint64_t CookieFor(const NetAddr &a, uint32_t step, uint32_t salt) { return cookieKey.Make(a, step, salt); }
    void Begin(uint32_t maxPlayers, const std::string &secret = std::string())
    {
        SetJoinIdent(kIdent);
        SetJoinCheck(SameIdent);
        SetJoinSecret(secret);
        Setup("HOSTER", "S54|HOSTER|x", maxPlayers);
    }
    NetUser *At(const NetAddr &a) { return users.FindByIP(a); }
    uint64_t SesID() { return session.ID; }
    void ForgetUsedCookies() { for (UsedCookie &u : usedCookies) u.until = 1; }
};

class TestClient : public Tap<ZNDClient>
{
public:
    TestClient() : Tap<ZNDClient>(kServ) {}
    using ZNDClient::InterprocessUpdate;
    using ZNDClient::NoteSendResult;
    void Begin(const NetAddr &host, const std::string &name, const std::string &ident = kIdent, const std::string &secret = std::string())
    {
        SetJoinIdent(ident);
        SetJoinSecret(secret);
        cEnd = 0;
        mode = MODE_CLIENT;
        cServAddress = host;
        cME.name = name;
        cME.status = NetUser::STATUS_CONNECTING;
        sysToken = 0;
        cHaveCookie = false;
        cJoinUntil = 0;
        cAsking = false;
        cRxSeen.Reset();
        cSessionsMakeRequest = false;
        eStatus = 0;
        threadsEnd = false;
        cTimeOut = ttime.GetTicks() + TIMEOUT_CONNECT;
        SendConnect();
    }
    uint64_t Tok() { return sysToken; }
    bool Connected() { return cME.status == NetUser::STATUS_CONNECTED; }
    UserInfoVect &UsersList() { return cUsers; }
    std::string MyName() { return cME.name; }
    std::string SesName() { return cJoinedSessionName; }
    void ForceConnected(uint64_t id) { cME.status = NetUser::STATUS_CONNECTED; cME.ID = id; }
    void TryBoth(const NetAddr &six, const NetAddr &four)
    {
        const NetAddr pair[] = {six, four};
        cCand.Begin(pair, 2, ttime.GetTicks() - JoinCandidates::kFallbackMs);
        SendConnect();
    }
    void ResendNow() { cConnectSentAt = 0; }
    SendingList &ConfirmQ() { return confirmQueue; }
    PartedList &Pending() { return pendingPkt; }
};

static const NetAddr kHostAddr = Addr(0x0100007f, 61234);

// the game's decider for a home-network joiner without the key (ZNDNet::SetHomeAsk): says what g_homeSaid holds when
// asked, g_homeSeat when the seat is given (seat calls counted apart)
static int g_homeSaid = 0, g_homeSeat = 0, g_homeAsked = 0, g_homeSeated = 0;
static std::string g_homeName;
static int HomeDecider(const NetAddr &, const std::string &name, bool seat)
{
    (seat ? g_homeSeated : g_homeAsked)++;
    g_homeName = name;
    return seat ? g_homeSeat : g_homeSaid;
}

// ... and the game's own table (src/lan_ask.h, as src/coop_page_lanfind.h LanHomeAsk uses it) on a clock the test moves
static LanAsk::Table g_table;
static uint32_t g_now = 5000;
static int TableDecider(const NetAddr &from, const std::string &name, bool seat)
{
    const std::string ep = LanAsk::Endpoint(from.family, from.ip, from.port, from.scope);
    return seat ? g_table.Admit(ep, name, g_now) : g_table.Ask(ep, LanAsk::Source(from.family, from.ip, from.scope), name, true, g_now);
}

// exchanges packets between one client (at `at`) and the host until nothing more is sent (at most `rounds` times)
static void Pump(TestHost &h, TestClient &c, const NetAddr &at, int rounds = 6, std::vector<Out> *hostSent = nullptr,
                 const NetAddr &hostAt = kHostAddr)
{
    for (int i = 0; i < rounds; i++)
    {
        bool any = false;
        for (const Out &o : c.Drain())
        {
            h.Feed(at, o.b);
            any = true;
        }
        for (const Out &o : h.Drain())
        {
            if ( hostSent )
                hostSent->push_back(o);
            if ( IPCMP(o.to, at) )
                c.Feed(hostAt, o.b);
            any = true;
        }
        if ( !any )
            break;
    }
}

static bool Join(TestHost &h, TestClient &c, const NetAddr &at, const std::string &name, const std::string &secret = std::string())
{
    c.Begin(kHostAddr, name, kIdent, secret);
    Pump(h, c, at);
    return c.Connected();
}

// IPv6 (documentation addresses 2001:db8::/32 and 3fff::/20, unique-local, link-local, loopback)
static NetAddr V6(const char *t, uint16_t port)
{
    NetAddr a;
    a.family = 6;
    if ( !Parse6(t, strlen(t), a.ip) )
        fprintf(stderr, "(test address does not parse: %s)\n", t);
    a.SetPort(port);
    return a;
}
static const NetAddr kHostAddr6 = V6("2001:db8:ffff:1::1", 61234);

static bool Join6(TestHost &h, TestClient &c, const NetAddr &at, const std::string &name, const std::string &secret = std::string())
{
    c.Begin(kHostAddr6, name, kIdent, secret);
    Pump(h, c, at, 6, nullptr, kHostAddr6);
    return c.Connected();
}

// a system packet as a client sends it: the flag byte, the type, the payload
static std::vector<uint8_t> Sys(uint8_t type, const std::vector<uint8_t> &payload = std::vector<uint8_t>())
{
    std::vector<uint8_t> b;
    b.push_back(PKT_FLAG_SYSTEM);
    b.push_back(type);
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}

static void Put(std::vector<uint8_t> &b, const void *p, size_t n) { b.insert(b.end(), (const uint8_t *)p, (const uint8_t *)p + n); }
static void PutU32(std::vector<uint8_t> &b, uint32_t v) { Put(b, &v, 4); }
static void PutU64(std::vector<uint8_t> &b, uint64_t v) { Put(b, &v, 8); }
static void PutStr(std::vector<uint8_t> &b, const std::string &s) { Put(b, s.data(), s.size()); }

static std::vector<uint8_t> HandshakeBody(const std::string &name, const std::string &ident, const std::string &serv = kServ)
{
    std::vector<uint8_t> b;
    b.push_back((uint8_t)serv.size());
    b.push_back((uint8_t)name.size());
    PutStr(b, serv);
    PutStr(b, name);
    if ( !ident.empty() )
    {
        b.push_back((uint8_t)ident.size());
        PutStr(b, ident);
    }
    return b;
}

static std::vector<uint8_t> Echo(uint32_t salt, uint64_t cookie, const std::string &secret, const std::string &name,
                                 const std::string &ident = kIdent)
{
    std::vector<uint8_t> p;
    PutU32(p, salt);
    PutU64(p, cookie);
    p.push_back((uint8_t)secret.size());
    PutStr(p, secret);
    std::vector<uint8_t> hs = HandshakeBody(name, ident);
    p.insert(p.end(), hs.begin(), hs.end());
    return Sys(SYS_MSG_JOIN, p);
}

// a data packet from a joined player (USR_MSG_DATA): header with or without its token, then the message
static std::vector<uint8_t> Data(uint64_t token, uint32_t seq, uint64_t from, uint8_t cast, uint64_t to, const std::vector<uint8_t> &msg,
                                 int sizeDelta = 0, uint8_t flags = 0)
{
    std::vector<uint8_t> b;
    b.push_back((uint8_t)(flags | (token ? PKT_FLAG_TOKEN : 0)));
    PutU32(b, seq);
    b.push_back(CHANNEL_USR);
    if ( token )
        PutU64(b, token);
    b.push_back(USR_MSG_DATA);
    PutU64(b, from);
    b.push_back(cast);
    PutU64(b, to);
    PutU32(b, (uint32_t)((int)msg.size() + sizeDelta));
    b.insert(b.end(), msg.begin(), msg.end());
    return b;
}

static std::vector<uint8_t> Part(uint64_t token, uint32_t seq, uint32_t fsize, uint32_t offset, size_t n, uint8_t flags = 0)
{
    std::vector<uint8_t> b;
    b.push_back((uint8_t)(PKT_FLAG_PART | flags | (token ? PKT_FLAG_TOKEN : 0)));
    PutU32(b, seq);
    b.push_back(CHANNEL_USR);
    if ( token )
        PutU64(b, token);
    PutU32(b, fsize);
    PutU32(b, offset);
    b.insert(b.end(), n, (uint8_t)0x55);
    return b;
}

static std::vector<uint8_t> WithToken(std::vector<uint8_t> b, uint64_t token)
{
    PutU64(b, token);
    return b;
}

// ---------------------------------------------------------------------------------------------------------------------

static void TestPrimitives()
{
    // SipHash-2-4 reference vector: key 00..0f, message 00..0e
    uint8_t key[16], msg[15];
    for (int i = 0; i < 16; i++)
        key[i] = (uint8_t)i;
    for (int i = 0; i < 15; i++)
        msg[i] = (uint8_t)i;
    Check(Secure::SipHash24(key, msg, 15) == 0xa129ca6149be45e5ULL, "SipHash-2-4 gives the reference value");

    Check(Secure::SameSecret("abc", "abc") && !Secure::SameSecret("abc", "abd") && !Secure::SameSecret("abc", "abcd") &&
          !Secure::SameSecret("", "a") && Secure::SameSecret("", ""), "secrets compare whole and by length");
    Check(Secure::SameU64(5, 5) && !Secure::SameU64(5, 6), "tokens compare");
    uint64_t a = Secure::RandomU64(), b = Secure::RandomU64();
    Check(a != 0 && b != 0 && a != b, "tokens come from the system's generator and are never 0");

    std::string n = std::string("AB\x1b[2J") + "CDEFGHIJKLMNOPQRSTUVWXYZ";
    Secure::CleanName(n, 20);
    bool clean = n.size() == 20;
    for (char ch : n)
        clean = clean && (uint8_t)ch >= 0x20 && (uint8_t)ch != 0x7F;
    Check(clean, "a host's name: no control bytes, at most 20 characters");
    std::string u = "\xc3\xa9\xc3\xa9\xc3\xa9";   // three two-byte characters
    Secure::CleanName(u, 2);
    Check(u == "\xc3\xa9\xc3\xa9", "a name in UTF-8 is cut at a character's start");
    std::string sp = "\x01\x02  ";
    Secure::CleanName(sp, 20);
    Check(sp == "PLAYER", "an all-control name becomes PLAYER");

    Secure::IpRate r;
    int took = 0;
    for (int i = 0; i < 100; i++)
        took += r.Allow(7, 1000, 1200, 40) ? 1 : 0;
    Check(took == 40, "a burst of 40 from one address, then nothing at once");
    Check(r.Allow(7, 1100, 1200, 40) && r.Allow(7, 1100, 1200, 40) && !r.Allow(7, 1100, 1200, 40), "20 a second refill (2 in 100 ms)");
    Check(r.Allow(8, 1100, 1200, 40), "another address has its own budget");
    // two addresses on one slot, taking turns well under the rate between them: the slot refills with time, so neither
    // is shut out (before, every change of address skipped the refill and the slot stayed empty)
    const uint32_t ha = 0x0a000001;
    uint32_t hb = ha + 1;
    while ( Secure::IpRate::Index(hb) != Secure::IpRate::Index(ha) )
        hb++;
    Secure::IpRate q;
    for (int i = 0; i < 5; i++)
        q.Allow(ha, 5000, 60, 2);   // the slot drained
    int turns = 0;
    for (int i = 1; i <= 60; i++)
        turns += q.Allow(i % 2 ? hb : ha, 5000 + (uint64_t)i * 2000, 60, 2) ? 1 : 0;
    Check(turns == 60, "two addresses on one slot taking turns at half the rate: every packet let through");
    turns = 0;
    for (int i = 1; i <= 60; i++)
        turns += q.Allow(i % 2 ? hb : ha, 200000 + (uint64_t)i * 100, 60, 2) ? 1 : 0;
    Check(turns <= 2 + 6 + 1, "... and at ten times the rate: they share the one budget (no more than the burst and the refill)");

    Secure::LogLimit l(20, 1000);
    int lines = 0;
    for (int i = 0; i < 10000; i++)
        lines += l.Take() ? 1 : 0;
    Check(lines == 30, "10,000 log events: the first 20 lines and every 1000th");
}

static void TestParser()
{
    // every flags byte at every length 0..15: nothing is read past the packet (ASan build), and the length rules hold
    bool ok = true;
    for (int len = 0; len <= 15; len++)
        for (int f = 0; f < 256; f++)
        {
            uint8_t *buf = len ? new uint8_t[len] : nullptr;
            for (int i = 0; i < len; i++)
                buf[i] = (uint8_t)(i == 0 ? f : 0xA5 ^ i);
            InRawPktHdr h;
            const bool parsed = buf ? h.Parse(buf, len) : false;
            if ( parsed )
            {
                const bool sys = (f & PKT_FLAG_SYSTEM) != 0;
                if ( sys && (f != PKT_FLAG_SYSTEM || len < HDR_OFF_SYS_MINSZ) )
                    ok = false;
                if ( !sys )
                {
                    const int tk = (f & PKT_FLAG_TOKEN) ? 8 : 0;
                    if ( (f & ~PKT_FLAG_MASK_NORMAL) || len < ((f & PKT_FLAG_PART) ? HDR_OFF_PART_MINSZ : HDR_OFF_MINSZ) + tk )
                        ok = false;
                    if ( h.data < buf || h.data + h.datasz > buf + len )
                        ok = false;
                }
            }
            delete[] buf;
        }
    Check(ok, "the reader: every flags byte at lengths 0..15 parses only within its length rules");

    {
        uint8_t *five = new uint8_t[5];
        memset(five, 0, 5);
        InRawPktHdr h;
        Check(!h.Parse(five, 5), "a five-byte data packet is refused before its channel byte is read");
        delete[] five;
    }
    {
        std::vector<uint8_t> p = Part(0, 1, 100, 90, 20);
        InRawPktHdr h;
        Check(!h.Parse(p.data(), p.size()), "a piece past the message's end is refused");
        p = Part(0, 1, 0, 0, 10);
        Check(!h.Parse(p.data(), p.size()), "a message of size 0 is refused");
        p = Part(0, 1, 0xFFFFFFFFu, 0xFFFFFFF8u, 20);
        Check(!h.Parse(p.data(), p.size()), "offset + size cannot wrap around 32 bits");
        p = Part(0x1122334455667788ULL, 1, 100, 0, 10);
        Check(h.Parse(p.data(), p.size()) && h.token == 0x1122334455667788ULL && h.fsize == 100 && h.datasz == 10,
              "the token field is read and the fields after it move on");
        std::vector<uint8_t> d = Data(0, 1, 1, 0, 2, std::vector<uint8_t>(3, 1));
        d[5] = 7;
        Check(h.Parse(d.data(), d.size()) && h.uchnl == PKT_CHNL_NOT_SET, "a channel byte of 2 or more is no channel");
    }
}

static void TestJoin()
{
    // malformed and refused requests: no seat, no answer larger than the request
    {
        TestHost h;
        h.Begin(4);
        const NetAddr x = Addr(0x0a000001, 4000);
        for (int n = 0; n <= 3; n++)
            h.Feed(x, Sys(SYS_MSG_HANDSHAKE, std::vector<uint8_t>(n, 5)));
        std::vector<uint8_t> b = HandshakeBody("A", kIdent);
        b[0] = 0;
        h.Feed(x, Sys(SYS_MSG_HANDSHAKE, b));
        b = HandshakeBody("A", kIdent);
        b[1] = 0;
        h.Feed(x, Sys(SYS_MSG_HANDSHAKE, b));
        b = HandshakeBody("A", kIdent);
        b[1] = 200;   // a name longer than the packet
        h.Feed(x, Sys(SYS_MSG_HANDSHAKE, b));
        b = HandshakeBody("A", kIdent);
        b[2 + strlen(kServ) + 1] = 0;   // identity size 0
        h.Feed(x, Sys(SYS_MSG_HANDSHAKE, b));
        b = HandshakeBody("A", kIdent);
        b[2 + strlen(kServ) + 1] = 250;   // identity past the end
        h.Feed(x, Sys(SYS_MSG_HANDSHAKE, b));
        h.Feed(x, Sys(SYS_MSG_HANDSHAKE, HandshakeBody("A", kIdent, "UA:SOURCE TEST NETWORX")));
        h.Feed(x, Sys(SYS_MSG_JOIN, std::vector<uint8_t>(12, 0)));   // an echo cut short
        Check(h.Drain().empty() && h.Users().size() == 0, "truncated or foreign join requests: no answer, no seat");

        std::vector<uint8_t> wrong = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("A", "UAR|2|0.9.9|other|C14"));
        h.Feed(x, wrong);
        std::vector<Out> o = h.Drain();
        Check(o.size() == 1 && o[0].b.size() <= wrong.size() && o[0].b[1] == SYS_MSG_CONNERR && o[0].b[2] == ERR_CONN_VERSION &&
              h.Users().size() == 0, "another build: refused with the version, the answer no larger than the request");
        std::vector<uint8_t> tiny = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("A", ""));
        h.Feed(x, tiny);
        o = h.Drain();
        Check(o.size() == 1 && o[0].b.size() <= tiny.size() && o[0].b[2] == ERR_CONN_VERSION,
              "a request without identity: the short refusal (never larger than the request)");
    }
    {
        TestHost h;
        h.Begin(4);
        h.ShowSession(false);
        const NetAddr x = Addr(0x0a000001, 4000);
        std::vector<uint8_t> req = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("A", kIdent));
        h.Feed(x, req);
        std::vector<Out> o = h.Drain();
        Check(o.size() == 1 && o[0].b[2] == ERR_CONN_CLOSED && o[0].b.size() <= req.size() && h.Users().size() == 0,
              "a started game: refused, no seat");
    }

    // the challenge: no seat and nothing kept before the echo; the answer is smaller than the request
    {
        TestHost h;
        h.Begin(4);
        const NetAddr x = Addr(0x0a000001, 4000);
        std::vector<uint8_t> req = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("FRIEND", kIdent));
        h.Feed(x, req);
        std::vector<Out> o = h.Drain();
        Check(o.size() == 1 && o[0].b.size() == 14 && o[0].b.size() <= req.size() && o[0].b[1] == SYS_MSG_CHALLENGE &&
              h.Users().size() == 0 && h.EventCount() == 0, "a first join: one challenge of 14 bytes, no seat, no event");
        uint32_t salt;
        uint64_t cookie;
        memcpy(&salt, &o[0].b[2], 4);
        memcpy(&cookie, &o[0].b[6], 8);

        h.Feed(x, Echo(salt, cookie ^ 1, "", "FRIEND"));
        o = h.Drain();
        Check(o.size() == 1 && o[0].b[1] == SYS_MSG_CHALLENGE && h.Users().size() == 0, "a wrong cookie: a new challenge, no seat");
        h.Feed(Addr(0x0a000001, 4001), Echo(salt, cookie, "", "FRIEND"));
        o = h.Drain();
        Check(o.size() == 1 && o[0].b[1] == SYS_MSG_CHALLENGE && h.Users().size() == 0, "the cookie of another port: no seat");
        h.Feed(Addr(0x0a000002, 4000), Echo(salt, cookie, "", "FRIEND"));
        Check(h.Users().size() == 0, "the cookie of another address: no seat");
        h.Drain();
        const uint32_t oldStep = (uint32_t)(Tick64().GetTicks() / Secure::kCookieStepMs) - 2;
        h.Feed(x, Echo(7, h.CookieFor(x, oldStep, 7), "", "FRIEND"));
        Check(h.Users().size() == 0, "an expired cookie: no seat");
        h.Drain();

        h.Feed(x, Echo(salt, cookie, "", "FRIEND"));
        o = h.Drain();
        NetUser *u = h.At(x);
        Check(u && h.Users().size() == 1 && u->token != 0 && h.Take(EVENT_USER_ADD) == 1, "the echo takes a seat with a token");
        bool tokenSent = false;
        for (const Out &p : o)
            if ( p.b[1] == SYS_MSG_CONNECTED && p.b.size() >= 8 && u )
            {
                uint64_t t;
                memcpy(&t, &p.b[p.b.size() - 8], 8);
                tokenSent = t == u->token;
            }
        Check(tokenSent, "the token is sent with CONNECTED");

        h.Feed(x, Echo(salt, cookie, "", "FRIEND"));
        h.Feed(x, Echo(salt, cookie, "", "FRIEND"));
        o = h.Drain();
        int connected = 0;
        for (const Out &p : o)
            connected += p.b[1] == SYS_MSG_CONNECTED;
        Check(h.Users().size() == 1 && connected == 1, "a repeated echo while joined: answered again once a second, no second seat");

        // it leaves (with its token); the same echo replayed takes no seat
        h.Feed(x, WithToken(Sys(SYS_MSG_DISCONNECT), u ? u->token : 0));
        Check(h.Users().size() == 0, "a disconnect with the token frees the seat");
        h.Drain();
        h.Feed(x, Echo(salt, cookie, "", "FRIEND"));
        o = h.Drain();
        Check(h.Users().size() == 0 && o.size() == 1 && o[0].b[1] == SYS_MSG_CHALLENGE, "a replayed echo takes no seat (a new challenge)");
    }

    // the join secret
    {
        TestHost h;
        h.Begin(4, "s3cret");
        TestClient c1, c2, c3;
        Check(!Join(h, c1, Addr(0x0a000001, 4000), "NOCODE") && h.Users().size() == 0, "a host with a secret: a join without one is refused");
        Check(!Join(h, c2, Addr(0x0a000001, 4001), "WRONG", "s3creT") && h.Users().size() == 0, "a wrong secret is refused");
        Check(h.Take(EVENT_USER_ADD) == 0, "no seat for either");
        Check(Join(h, c3, Addr(0x0a000001, 4002), "RIGHT", "s3cret") && h.Users().size() == 1, "the right secret joins");
        TestClient c4;
        TestHost open;
        open.Begin(4);
        Check(Join(open, c4, Addr(0x0a000001, 4003), "ANY", "unused"), "a host without a secret: joins as before");
        // the refusal's own reason reaches the joiner
        Event *e = c2.Events_PeekByType(EVENT_CONNERR);
        Check(e && e->value == ERR_CONN_SECRET, "the joiner is told the secret was wrong");
        delete e;
    }

    // home sources: loopback, 10/8, 172.16/12, 192.168/16, 169.254/16; every other source is outside the home
    {
        using ::ZNDNet::Secure::HomeSource;
        Check(HomeSource(0x7f000001) && HomeSource(0x7fffffff) && HomeSource(0x0a000000) && HomeSource(0x0affffff),
              "home sources: loopback and 10/8");
        Check(HomeSource(0xac100000) && HomeSource(0xac1fffff) && !HomeSource(0xac0fffff) && !HomeSource(0xac200000),
              "home sources: 172.16/12 and not a byte beyond it");
        Check(HomeSource(0xc0a80000) && HomeSource(0xc0a8ffff) && !HomeSource(0xc0a90000) && !HomeSource(0xc0a7ffff),
              "home sources: 192.168/16 and not a byte beyond it");
        Check(HomeSource(0xa9fe0000) && HomeSource(0xa9feffff) && !HomeSource(0xa9ff0000), "home sources: link-local 169.254/16");
        Check(!HomeSource(0x64400000) && !HomeSource(0x647fffff) && !HomeSource(0x6463a5f5),
              "outside: the shared range 100.64/10 (carrier-grade NAT, Tailscale)");
        Check(!HomeSource(0x510245a0) && !HomeSource(0x0b000001) && !HomeSource(0x08080808) && !HomeSource(0) && !HomeSource(0xffffffff),
              "outside: public addresses, 0.0.0.0 and 255.255.255.255");
    }

    // the co-op host's rule "Friends outside need the invite code": the host has its key from the start; On, a joiner
    // from outside the home needs it, one at home does not; Off, nobody needs it. The rule may change while the host
    // runs (the lobby's invite row)
    {
        TestHost h;
        h.Begin(0, "K3YTEXT8");
        h.SetJoinSecretRule(::ZNDNet::ZNDNet::SECRET_OUTSIDE);
        const NetAddr home[] = {IP(192, 168, 1, 20, 4000), IP(10, 1, 2, 3, 4000), IP(172, 16, 5, 5, 4000), IP(172, 31, 0, 1, 4000),
                                  IP(169, 254, 3, 3, 4000), IP(127, 0, 0, 1, 4000)};
        int homeIn = 0;
        for (const NetAddr &a : home)
        {
            TestClient c;
            homeIn += Join(h, c, a, "HOME" + std::to_string(homeIn));
        }
        Check(homeIn == 6 && h.Users().size() == 6, "On: six home sources join without the key (a plain address or the home code)");
        const NetAddr outside[] = {IP(81, 2, 69, 160, 4000), IP(100, 64, 0, 5, 4000), IP(100, 127, 1, 1, 4000), IP(172, 32, 0, 1, 4000),
                                     IP(11, 0, 0, 1, 4000), IP(192, 169, 0, 1, 4000)};
        int refused = 0;
        for (const NetAddr &a : outside)
        {
            TestClient c;
            const bool in = Join(h, c, a, "OUT");
            Event *e = c.Events_PeekByType(EVENT_CONNERR);
            refused += !in && e && e->value == ERR_CONN_SECRET;
            delete e;
        }
        Check(refused == 6 && h.Users().size() == 6, "On: six outside sources (public, 100.64/10, next to the home ranges) without the key are refused");
        TestClient wrong, right, homeOld;
        Check(!Join(h, wrong, IP(81, 2, 69, 161, 4000), "WRONG", "K3YTEXT9"), "On: outside with a wrong key is refused");
        Check(Join(h, right, IP(81, 2, 69, 160, 4001), "KEYED", "K3YTEXT8") && h.Users().size() == 7, "On: outside with the key joins");
        // a home source that supplies a key must supply this game's key: another game's (two homes with the same
        // private numbers, or an earlier game's invite) is refused, never let in because home sources need none
        Check(!Join(h, homeOld, IP(192, 168, 1, 21, 4000), "HOMEOLD", "K3YTEXT9") && h.Users().size() == 7,
              "On: at home a wrong key is refused");
        Event *he = homeOld.Events_PeekByType(EVENT_CONNERR);
        Check(he && he->value == ERR_CONN_SECRET, "... and told it was the key");
        delete he;
        TestClient homeKey;
        Check(Join(h, homeKey, IP(192, 168, 1, 23, 4000), "HOMEKEY", "K3YTEXT8") && h.Users().size() == 8, "On: at home the right key joins");
        h.SetJoinSecretRule(::ZNDNet::ZNDNet::SECRET_NOBODY);
        TestClient off;
        Check(Join(h, off, IP(81, 2, 69, 162, 4000), "OFF") && h.Users().size() == 9, "Off: outside without the key joins (as before the key)");
        h.SetJoinSecretRule(::ZNDNet::ZNDNet::SECRET_OUTSIDE);
        TestClient again;
        Check(!Join(h, again, IP(81, 2, 69, 163, 4000), "AGAIN") && h.Users().size() == 9, "On again in the lobby: outside without the key is refused");
        h.SetLoopbackOutside(true);
        TestClient lo, lokey, lan;
        Check(!Join(h, lo, IP(127, 0, 0, 1, 4100), "LOOP"), "test builds' loopback-outside switch: loopback without the key is refused");
        Check(Join(h, lokey, IP(127, 0, 0, 1, 4101), "LOOPKEY", "K3YTEXT8"), "... and with the key joins");
        Check(Join(h, lan, IP(192, 168, 1, 22, 4000), "LAN"), "... a home-network source still joins without it");
    }

    // A joiner WITHOUT the key from the home network is never seated unless the game's decider lets it in, whatever the
    // outside rule says (SECRET_OUTSIDE and SECRET_NOBODY hand it over; "Friends outside need the invite code" is about
    // outside sources). Private (REFUSE): refused as a missing key is; asked (ASKING): told so, no seat, its next join
    // asks again; LET_IN, then the seat's own call: seated; DENIED: told the player said no. The key's holder, a wrong
    // key and an outside joiner are never asked
    {
        using ::ZNDNet::ZNDNet;
        TestHost h;
        h.Begin(0, "K3YTEXT8");
        h.SetJoinSecretRule(ZNDNet::SECRET_OUTSIDE);
        h.SetHomeAsk(HomeDecider);
        g_homeAsked = g_homeSeated = 0;
        g_homeSeat = ZNDNet::HOME_LET_IN;
        auto refusal = [](TestClient &c) {
            Event *e = c.Events_PeekByType(EVENT_CONNERR);
            const int v = e ? (int)e->value : -1;
            delete e;
            return v;
        };
        g_homeSaid = ZNDNet::HOME_REFUSE;
        TestClient priv, keyed, wrong, out;
        Check(!Join(h, priv, IP(192, 168, 1, 40, 4000), "PRIV") && refusal(priv) == ERR_CONN_SECRET && g_homeAsked == 1 &&
              h.Users().size() == 0, "private: a home joiner without the key is refused as a missing key is");
        Check(Join(h, keyed, IP(192, 168, 1, 41, 4000), "KEYED", "K3YTEXT8") && g_homeAsked == 1 && g_homeSeated == 0,
              "the key's holder at home joins and is never asked about");
        Check(!Join(h, wrong, IP(192, 168, 1, 42, 4000), "WRONG", "K3YTEXT9") && refusal(wrong) == ERR_CONN_SECRET && g_homeAsked == 1,
              "a wrong key at home is refused without asking");
        Check(!Join(h, out, IP(203, 0, 113, 40, 4000), "OUT") && refusal(out) == ERR_CONN_SECRET && g_homeAsked == 1,
              "outside without the key: refused, never asked");

        g_homeSaid = ZNDNet::HOME_ASKING;
        TestClient asker;
        const NetAddr at = IP(192, 168, 1, 43, 4000);
        Check(!Join(h, asker, at, "ASKER") && asker.Asking() && refusal(asker) == -1 && h.Users().size() == 1 && g_homeAsked == 1 + 1 &&
              g_homeName == "ASKER", "asked: the joiner is told the host's player is asked; no seat, no refusal, the name goes to the game");
        asker.ResendNow();
        asker.InterprocessUpdate();
        Pump(h, asker, at);
        Check(!asker.Connected() && asker.Asking() && h.Users().size() == 1 && g_homeAsked == 3, "still asked: its next join asks again, still no seat");
        // the outside rule changes while the question is pending (the host turns Friends outside need the invite code
        // Off): the next join is still a question, never let in by the rule
        h.SetJoinSecretRule(ZNDNet::SECRET_NOBODY);
        asker.ResendNow();
        asker.InterprocessUpdate();
        Pump(h, asker, at);
        Check(!asker.Connected() && asker.Asking() && h.Users().size() == 1 && g_homeAsked == 4,
              "the outside rule turned Off while asked: the next join is asked again, no seat");
        // the decider said yes, but at the seat its grant is gone (the lobby closed, another name, used already): no seat
        g_homeSaid = ZNDNet::HOME_LET_IN;
        g_homeSeat = ZNDNet::HOME_DENIED;
        asker.ResendNow();
        asker.InterprocessUpdate();
        Pump(h, asker, at);
        Check(!asker.Connected() && refusal(asker) == ERR_CONN_DENIED && h.Users().size() == 1 && g_homeSeated == 1,
              "the seat's own call says no: no seat, the joiner is told");
        g_homeSeat = ZNDNet::HOME_LET_IN;
        TestClient letIn;
        const NetAddr letAt = IP(192, 168, 1, 48, 4000);
        Check(Join(h, letIn, letAt, "LETIN") && h.Users().size() == 2 && g_homeSeated == 2, "let in, and the seat's call agrees: seated");

        g_homeSaid = ZNDNet::HOME_DENIED;
        TestClient denied;
        Check(!Join(h, denied, IP(192, 168, 1, 44, 4000), "NO") && refusal(denied) == ERR_CONN_DENIED && h.Users().size() == 2,
              "not let in: the joiner is told the host's player said no");

        // SECRET_NOBODY (Friends outside need the invite code: Off): a home joiner without the key is still the game's
        // decision; an outside one joins by the rule
        g_homeSaid = ZNDNet::HOME_REFUSE;
        const int before = g_homeAsked;
        TestClient nobodyHome, nobodyOut;
        Check(!Join(h, nobodyHome, IP(192, 168, 1, 45, 4000), "NOBODY") && refusal(nobodyHome) == ERR_CONN_SECRET &&
              g_homeAsked == before + 1 && h.Users().size() == 2,
              "outside rule Off: a home joiner without the key is asked about (private: refused)");
        Check(Join(h, nobodyOut, IP(203, 0, 113, 45, 4000), "NOBODYOUT") && g_homeAsked == before + 1 && h.Users().size() == 3,
              "outside rule Off: an outside joiner without the key joins, never asked");
        h.SetJoinSecretRule(ZNDNet::SECRET_OUTSIDE);
        // a name a seated player has: refused before anybody is asked (the seat would have got another name)
        g_homeSaid = ZNDNet::HOME_LET_IN;
        TestClient twin;
        Check(!Join(h, twin, IP(192, 168, 1, 49, 4000), "KEYED") && refusal(twin) == ERR_CONN_NAME && g_homeAsked == before + 1,
              "a home joiner without the key whose name is seated already: refused, never asked, never renamed");
        // a home source over IPv6 (unique-local) without the key reaches the decider too; another version never does
        g_homeSaid = ZNDNet::HOME_REFUSE;
        TestClient six;
        Check(!Join6(h, six, V6("fd12:3456:789a:1::9", 4000), "SIX") && refusal(six) == ERR_CONN_SECRET && g_homeAsked == before + 2,
              "IPv6 home without the key: the decider is asked (private: refused)");
        TestClient other;
        const NetAddr otherAt = IP(192, 168, 1, 47, 4000);
        other.Begin(kHostAddr, "OTHER", "UAR|2|0.0.1|other|C15");
        Pump(h, other, otherAt);
        Check(!other.Connected() && refusal(other) == ERR_CONN_VERSION && g_homeAsked == before + 2,
              "another version without the key: refused for its version, the decider never asked");
        // refused questions never spend the address's admissions: more refusals than its burst, then its correct invite
        const NetAddr burstAt = IP(192, 168, 1, 50, 4000);
        int refusedTimes = 0;
        for ( int i = 0; i < ZNDNET_ADMIT_BURST + 4; i++ )
        {
            TestClient q;
            NetAddr qa = burstAt;
            qa.SetPort((uint16_t)(4000 + i));
            refusedTimes += !Join(h, q, qa, "Q") && refusal(q) == ERR_CONN_SECRET;
        }
        TestClient invited;
        NetAddr invitedAt = burstAt;
        invitedAt.SetPort(4999);
        Check(refusedTimes == ZNDNET_ADMIT_BURST + 4 && Join(h, invited, invitedAt, "INVITED", "K3YTEXT8"),
              "many refused questions from one address: its correct invite still gets in");
        h.SetHomeAsk(nullptr);
        TestClient plain;
        const int asked = g_homeAsked;
        Check(Join(h, plain, IP(192, 168, 1, 46, 4000), "PLAIN") && g_homeAsked == asked, "without a decider a home joiner gets in as before");
    }

    // the same through the game's own table on a test clock (src/lan_ask.h): the request, its answer, the grant used
    // once for that endpoint and name, closing the lobby, the 30 s
    {
        using ::ZNDNet::ZNDNet;
        TestHost h;
        h.Begin(0, "K3YTEXT8");
        h.SetJoinSecretRule(ZNDNet::SECRET_NOBODY);   // (outside rule Off: the table decides all the same)
        h.SetHomeAsk(TableDecider);
        g_table.Clear();
        g_now = 5000;
        const uint32_t session = 77;
        g_table.Open(true, session, g_now);
        auto refusal = [](TestClient &c) {
            Event *e = c.Events_PeekByType(EVENT_CONNERR);
            const int v = e ? (int)e->value : -1;
            delete e;
            return v;
        };
        auto again = [&h](TestClient &c, const NetAddr &at) {
            c.ResendNow();
            c.InterprocessUpdate();
            Pump(h, c, at);
        };
        TestClient p;
        const NetAddr pAt = IP(192, 168, 1, 60, 4000);
        Check(!Join(h, p, pAt, "PIETER") && p.Asking() && g_table.Pending() == 1 && h.Users().size() == 0, "table: the first join is a request");
        LanAsk::Request r;
        Check(g_table.First(&r) && r.name == "PIETER", "table: the request carries the name the player sees");
        Check(!g_table.Decide(r.id, true, g_now), "table: an answer to a request never shown does nothing");
        g_table.Show(r.id, g_now);
        g_now += 1000;
        Check(g_table.Decide(r.id, true, g_now), "table: LET IN on the shown request");
        // another name from that endpoint never gets this answer
        TestClient m;
        m.Begin(kHostAddr, "MALLORY", kIdent);
        Pump(h, m, pAt);
        Check(!m.Connected() && h.Users().size() == 0 && refusal(m) == ERR_CONN_DENIED, "table: another name from the granted endpoint: no seat");
        again(p, pAt);
        Check(p.Connected() && h.Users().size() == 1 && g_table.Granted() == 0 && g_table.Count().admitted == 1,
              "table: the granted name's next join is seated and the grant is used up");
        // a granted request whose lobby closes before the seat: nothing left to redeem
        TestClient q;
        const NetAddr qAt = IP(192, 168, 1, 61, 4000);
        Join(h, q, qAt, "QUINN");
        Check(g_table.First(&r) && r.name == "QUINN", "table: a second request");
        g_table.Show(r.id, g_now);
        Check(g_table.Decide(r.id, true, g_now) && g_table.Granted() == 1, "table: let in");
        g_table.Open(false, session, g_now);   // the option turned Off (or the page left, a mission began)
        again(q, qAt);
        Check(!q.Connected() && refusal(q) == ERR_CONN_SECRET && g_table.Granted() == 0 && h.Users().size() == 1,
              "table: the lobby closed after LET IN: the grant is gone, the join refused as private");
        g_table.Open(true, session, g_now);
        // no answer for 30 s after it was shown: refused, and its source is quiet for a while
        g_now += LanAsk::kQuietMs + LanAsk::kKeepMs;
        TestClient w;
        const NetAddr wAt = IP(192, 168, 1, 62, 4000);
        Join(h, w, wAt, "WAITER");
        Check(g_table.First(&r) && r.name == "WAITER", "table: a third request");
        g_table.Show(r.id, g_now);
        g_now += LanAsk::kWaitMs - 1;
        again(w, wAt);
        Check(w.Asking() && !w.Connected() && refusal(w) == -1, "table: 29.999 s after it was shown: still asked");
        g_now += 1;
        again(w, wAt);
        Check(!w.Connected() && refusal(w) == ERR_CONN_DENIED && g_table.Count().timedOut == 1, "table: 30 s: refused");
        TestClient w2;
        NetAddr w2At = wAt;
        w2At.SetPort(4001);
        Check(!Join(h, w2, w2At, "WAITER") && refusal(w2) == ERR_CONN_DENIED && g_table.Pending() == 0,
              "table: the same computer from another port right after: no new request");
        // a new hosted session: nothing of the last one counts
        g_table.Open(true, session + 1, g_now);
        Check(g_table.Pending() == 0 && g_table.Granted() == 0, "table: a new session starts empty");
        h.SetHomeAsk(nullptr);
    }

    // the internet invite code end to end: the host's key in the code, the guest's join box reads it and sends it
    {
        uint32_t ip = 0;
        InviteCode::ParseIPv4("81.2.69.160", &ip);
        const uint64_t key = 0xA5C3E1F207ull;
        const std::string code = InviteCode::EncodeKeyed(ip, 61234, key);
        const JoinTarget::Result r = JoinTarget::Resolve(true, code, 61234);
        TestHost h;
        h.Begin(4, InviteCode::KeyText(key));
        h.SetJoinSecretRule(::ZNDNet::ZNDNet::SECRET_OUTSIDE);
        TestClient good, home, addr, lan;
        const NetAddr friendAt = IP(203, 0, 113, 7, 4000);   // a friend outside the home
        Check(r.kind == JoinTarget::CODE && JoinTarget::JoinKey(r) == InviteCode::KeyText(key), "the join box reads the code's key");
        Check(Join(h, good, friendAt, "CODE", JoinTarget::JoinKey(r)), "the code's key joins its host from outside");
        const JoinTarget::Result v1 = JoinTarget::Resolve(true, InviteCode::Encode(ip, 61234), 61234);
        Check(!Join(h, home, IP(203, 0, 113, 8, 4000), "HOMECODE", JoinTarget::JoinKey(v1)), "outside: a home code (no key) is refused");
        const JoinTarget::Result plain = JoinTarget::Resolve(false, "81.2.69.160", 61234);
        Check(!Join(h, addr, IP(203, 0, 113, 9, 4000), "ADDRESS", JoinTarget::JoinKey(plain)), "outside: a plain address (no key) is refused");
        Check(Join(h, lan, IP(192, 168, 1, 30, 4000), "LANADDR", JoinTarget::JoinKey(plain)), "at home: a plain address joins");
        Check(h.Users().size() == 2, "the code's guest and the home guest have seats");
        const std::string other = InviteCode::EncodeKeyed(ip, 61234, key ^ 1);
        TestClient stale;
        Check(!Join(h, stale, IP(203, 0, 113, 10, 4000), "OLDCODE", JoinTarget::JoinKey(JoinTarget::Resolve(true, other, 61234))),
              "a code of an earlier hosted game (another key) is refused");
    }

    // guessing the secret: wrong secrets count against the address's admissions (a burst, then a few a minute); past
    // that no answer at all; another address is not held up
    {
        TestHost h;
        h.Begin(0, "K3YTEXT8");
        int told = 0;
        for (int i = 0; i < 20; i++)
        {
            TestClient c;
            Join(h, c, Addr(0x0a000004, (uint16_t)(4000 + i)), "GUESS" + std::to_string(i), "GUESS" + std::to_string(i));
            Event *e = c.Events_PeekByType(EVENT_CONNERR);
            told += e && e->value == ERR_CONN_SECRET;
            delete e;
        }
        Check(told == ZNDNET_ADMIT_BURST && h.Users().size() == 0, "20 guesses from one address: 8 refused, then no answer");
        TestClient right, elsewhere;
        Check(!Join(h, right, Addr(0x0a000004, 4100), "RIGHT", "K3YTEXT8"), "the guessing address gets no seat this minute, even with the right one");
        Check(Join(h, elsewhere, Addr(0x0a000005, 4100), "FRIEND", "K3YTEXT8"), "another address with the right one joins");
    }

    // one IP address: several players (a home router), at most 4; joins per address and minute
    {
        TestHost h;
        h.Begin(0);   // no seat limit: only the transport's own limits
        TestClient c[6];
        int joined = 0;
        for (int i = 0; i < 5; i++)
            joined += Join(h, c[i], Addr(0x0100007f, (uint16_t)(5000 + i)), "P" + std::to_string(i)) ? 1 : 0;
        Check(joined == 4 && h.Users().size() == 4, "one IP address: four players join, the fifth is refused");
        Check(Join(h, c[5], Addr(0x0200007f, 5000), "OTHER"), "another address still joins");
    }
    {
        TestHost h;
        h.Begin(0);
        int admitted = 0;
        for (int i = 0; i < 12; i++)
        {
            TestClient c;
            const NetAddr at = Addr(0x0a000009, (uint16_t)(6000 + i));
            if ( Join(h, c, at, "R" + std::to_string(i)) )
            {
                admitted++;
                h.Feed(at, WithToken(Sys(SYS_MSG_DISCONNECT), c.Tok()));   // leaves at once: the next joins from a new port
                h.Drain();
            }
        }
        Check(admitted == 8, "a flood of joins and leaves from one address: 8 at once, then the limit per minute");
    }

    // a guest whose connection broke comes back from a new port while its old seat still times out
    {
        TestHost h;
        h.Begin(4);
        TestClient a, b;
        const NetAddr first = Addr(0x0a000005, 7000), second = Addr(0x0a000005, 7001);
        Check(Join(h, a, first, "GUEST"), "a guest joins");
        Check(Join(h, b, second, "GUEST") && h.Users().size() == 2, "the same guest from a new port joins again");
        NetUser *old = h.At(first);
        if ( old )
            old->pongTime = 0;   // its pings stopped long ago
        h.InterprocessUpdate();
        Check(h.Users().size() == 1 && h.At(second), "the old seat times out, the new one stays");
        Check(b.MyName() != "GUEST" && b.MyName().size() <= ZNDNET_USER_NAME_MAX, "the second one got a free name of at most 20 characters");
    }

    // names
    {
        TestHost h;
        h.Begin(4);
        TestClient c;
        Check(Join(h, c, Addr(0x0a000006, 7000), std::string("\x01\x02\x03")) && c.MyName() == "PLAYER", "a name of control bytes becomes PLAYER");
    }

    // a flood of first joins from many addresses: no seat, nothing kept, every answer a 14-byte challenge, and no more
    // answers than the shared pre-join budget allows (S2: TestPreJoinReplies)
    {
        TestHost h;
        h.Begin(4);
        size_t answers = 0, larger = 0;
        for (uint32_t i = 0; i < 10000; i++)
        {
            std::vector<uint8_t> req = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("X", kIdent));
            h.Feed(Addr(0x0b000000 + i, (uint16_t)(1000 + (i & 0xfff))), req);
            for (const Out &o : h.Drain())
            {
                answers++;
                larger += o.b.size() > req.size() || o.b.size() != 14;
            }
        }
        Check(h.Users().size() == 0 && h.EventCount() == 0 && answers >= ZNDNET_PREJOIN_REPLY_BURST &&
                  answers < 10000 && larger == 0,
              "10,000 first joins from 10,000 addresses: no seat, no event, small challenges within the shared budget");
    }
}

static void TestJoinedPackets()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000010, 8000);
    if ( !Join(h, c, at, "GUEST") )
    {
        Check(false, "setup: a guest joins");
        return;
    }
    h.Take(EVENT_USER_ADD);
    h.Drain();
    NetUser *u = h.At(at);
    const uint64_t tok = u->token, id = u->ID;
    Check(c.Tok() == tok, "the guest holds its token");

    // a faked disconnect / leave (another sender using the guest's address): ignored
    h.Feed(at, Sys(SYS_MSG_DISCONNECT));
    h.Feed(at, WithToken(Sys(SYS_MSG_DISCONNECT), tok ^ 0x10));
    h.Feed(at, WithToken(Sys(SYS_MSG_SES_LEAVE), tok + 1));
    h.Feed(at, Sys(SYS_MSG_SES_LEAVE, std::vector<uint8_t>(7, 0)));
    Check(h.Users().size() == 1 && h.tokenRefused >= 4 && h.Take(EVENT_USER_LEAVE) == 0, "a disconnect or leave without the right token does nothing");

    // data: without the token, with a wrong one, malformed fields
    std::vector<uint8_t> msg(40, 0x42);
    h.Feed(at, Data(0, 1, id, 0, h.GetMyID(), msg));
    h.Feed(at, Data(tok ^ 1, 2, id, 0, h.GetMyID(), msg));
    Check(h.Take(EVENT_DATA) == 0, "data without the right token never reaches the game");
    h.Feed(at, Data(tok, 3, id, 0, h.GetMyID(), msg, +1));
    h.Feed(at, Data(tok, 4, id, 0, h.GetMyID(), msg, -1));
    h.Feed(at, Data(tok, 5, id + 1, 0, h.GetMyID(), msg));
    for (int cast = 2; cast < 256; cast += 37)
        h.Feed(at, Data(tok, 6, id, (uint8_t)cast, h.GetMyID(), msg));
    h.Feed(at, Data(tok, 7, id, 0, 0xdeadbeefULL, msg));
    Check(h.Take(EVENT_DATA) == 0 && h.Drain().empty(), "a wrong size, sender, cast or receiver: no event, nothing passed on");
    h.Feed(at, Data(tok, 8, id, 0, h.GetMyID(), msg));
    Check(h.Take(EVENT_DATA) == 1, "the guest's own data with its token arrives");

    // the client's real data packets carry the token
    c.SendData(h.GetMyID(), msg.data(), (uint32_t)msg.size(), PKT_FLAG_GARANT);
    std::vector<uint8_t> big(5000, 0x33);
    c.SendData(h.GetMyID(), big.data(), (uint32_t)big.size(), PKT_FLAG_GARANT);
    for (const Out &o : c.Drain())
        h.Feed(at, o.b);
    Check(h.Take(EVENT_DATA) == 2, "the guest's transport sends its token on every piece (one small, one large message)");

    // known-user system packets of the wrong size are ignored
    h.Drain();
    h.Feed(at, WithToken(Sys(SYS_MSG_PING, std::vector<uint8_t>(3, 0)), tok));
    h.Feed(at, WithToken(Sys(SYS_MSG_DELIVERED, std::vector<uint8_t>(5, 0)), tok));
    h.Feed(at, WithToken(Sys(SYS_MSG_RETRY, std::vector<uint8_t>(11, 0)), tok));
    Check(h.Drain().empty() && h.Users().size() == 1, "a ping, receipt or resend request of the wrong size does nothing");

    h.Feed(at, WithToken(Sys(SYS_MSG_SES_LEAVE), tok));
    Check(h.Users().size() == 0 && h.Take(EVENT_USER_LEAVE) == 1, "a leave with the token is taken");
}

// a piece of a message with its own channel and payload
static std::vector<uint8_t> PartOn(uint64_t token, uint32_t seq, uint32_t fsize, uint32_t offset, const std::vector<uint8_t> &payload,
                                   uint8_t channel = CHANNEL_USR, uint8_t flags = 0)
{
    std::vector<uint8_t> b = Part(token, seq, fsize, offset, 0, flags);
    b[5] = channel;
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}

// an unfinished message holds nothing beyond its announced size: pieces that come early are copied to their place in
// it (only offset and size are kept); overlapping early pieces and pieces that disagree with the message are dropped
static void TestPieceStore()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000021, 9000);
    if ( !Join(h, c, at, "STORE") )
    {
        Check(false, "setup: a guest joins");
        return;
    }
    h.Drain();
    const uint64_t tok = h.At(at)->token;
    auto pending = [&](uint32_t seq) -> InPartedPkt * {
        for (InPartedPkt *p : h.Pending())
            if ( IPCMP(p->ipseq.addr, at) && p->ipseq.seq == seq )
                return p;
        return nullptr;
    };

    // 200 early pieces of 2000 bytes, each one byte after the last: they overlap, only the first is kept
    for (uint32_t i = 0; i < 200; i++)
        h.Feed(at, Part(tok, 500, 60000, 1000 + i, 2000));
    InPartedPkt *p = pending(500);
    Check(p && p->parts.size() == 1, "overlapping early pieces: one kept, the rest dropped (no datagrams held on top of the message)");

    // early pieces are copied into the message's own buffer at once
    std::vector<uint8_t> b1(1000, 0xA1), b2(1000, 0xB2), b3(1000, 0xC3), b4(500, 0xD4);
    h.Feed(at, PartOn(tok, 510, 3500, 3000, b4));
    h.Feed(at, PartOn(tok, 510, 3500, 2000, b3));
    h.Feed(at, PartOn(tok, 510, 3500, 1000, b2));
    p = pending(510);
    Check(p && p->nextOff == 0 && p->parts.size() == 3 && p->data && p->data[1000] == 0xB2 && p->data[2999] == 0xC3 && p->data[3499] == 0xD4,
          "early pieces: in the message's buffer at their place");
    h.Feed(at, PartOn(tok, 510, 3500, 0, b1));
    Check(!pending(510), "early pieces: the first piece completes the message");

    // a piece that disagrees with the message's first piece: dropped
    h.Feed(at, PartOn(tok, 520, 5000, 0, b1));
    h.Feed(at, PartOn(tok, 520, 6000, 1000, b2));                          // another full size
    h.Feed(at, PartOn(tok, 520, 5000, 1000, b2, CHANNEL_USR + 1));          // another channel
    h.Feed(at, PartOn(tok, 520, 5000, 1000, b2, CHANNEL_USR, PKT_FLAG_GARANT));   // another delivery
    p = pending(520);
    Check(p && p->nextOff == 1000 && p->parts.empty(), "pieces with another size, channel or delivery than the message's: dropped");
    h.Feed(at, PartOn(tok, 520, 5000, 1000, b2));
    Check(p && p->nextOff == 2000, "the matching piece is taken");

    // a real message from the guest, its pieces in reverse order: assembled whole, one event
    for (InPartedPkt *q : h.Pending())
        q->timeout = 0;
    h.PendingCheck();
    h.Take(EVENT_DATA);
    std::vector<uint8_t> big(9000);
    for (size_t i = 0; i < big.size(); i++)
        big[i] = (uint8_t)(i * 7);
    c.SendData(h.GetMyID(), big.data(), (uint32_t)big.size(), PKT_FLAG_GARANT);
    std::vector<Out> out = c.Drain();
    for (auto it = out.rbegin(); it != out.rend(); ++it)
        h.Feed(at, it->b);
    bool same = false;
    int n = 0;
    while ( Event *e = h.Events_PeekByType(EVENT_DATA) )
    {
        EventData *d = (EventData *)e;
        n++;
        same = d->size == big.size() && d->data && memcmp(d->data, big.data(), big.size()) == 0;
        delete e;
    }
    Check(out.size() > 2 && n == 1 && same, "a message's pieces in reverse order: assembled whole");
}

// message assembly: limits per address and in all, expiry, bounded resend requests
static void TestAssembly()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000020, 9000);
    if ( !Join(h, c, at, "PARTS") )
    {
        Check(false, "setup: a guest joins");
        return;
    }
    h.Drain();
    const uint64_t tok = h.At(at)->token;

    for (uint32_t i = 0; i < 40; i++)
        h.Feed(at, Part(tok, 100 + i, 100000, 0, 1000));
    size_t mine = 0, bytes = 0;
    for (InPartedPkt *p : h.Pending())
        if ( IPCMP(p->ipseq.addr, at) )
        {
            mine++;
            bytes += p->len;
        }
    Check(mine <= ZNDNET_MAX_PENDING_ADDR && bytes <= ZNDNET_MAX_PENDING_ADDR_BYTES, "40 unfinished messages from one guest: at most 8 kept");
    bool newest = false;
    for (InPartedPkt *p : h.Pending())
        newest = newest || p->ipseq.seq == 139;
    Check(newest, "the oldest unfinished message goes first, the newest stays");

    for (uint32_t i = 0; i < 10; i++)
        h.Feed(at, Part(tok, 200 + i, 400000, 0, 1000));
    bytes = 0;
    for (InPartedPkt *p : h.Pending())
        bytes += p->len;
    Check(bytes <= ZNDNET_MAX_PENDING_ADDR_BYTES, "large unfinished messages: at most 1 MB from one guest");

    h.Feed(at, Part(tok, 300, 0x7fffffff, 0, 1000));
    bool huge = false;
    for (InPartedPkt *p : h.Pending())
        huge = huge || p->ipseq.seq == 300;
    Check(!huge, "a message announced larger than any game message is not assembled");

    h.Feed(at, Part(0, 301, 5000, 0, 1000));
    h.Feed(at, Part(tok ^ 4, 302, 5000, 0, 1000));
    bool foreign = false;
    for (InPartedPkt *p : h.Pending())
        foreign = foreign || p->ipseq.seq == 301 || p->ipseq.seq == 302;
    Check(!foreign, "pieces without the right token are not assembled");

    for (InPartedPkt *p : h.Pending())
        p->timeout = 0;
    h.PendingCheck();
    Check(h.Pending().empty(), "unfinished messages expire");

    // a guaranteed message that stops arriving: a few resend requests, then it is dropped
    h.Drain();
    h.Feed(at, Part(tok, 400, 50000, 0, 1000, PKT_FLAG_GARANT));
    h.Drain();
    int asks = 0;
    for (int i = 0; i < 20 && !h.Pending().empty(); i++)
    {
        for (InPartedPkt *p : h.Pending())
            p->timeout = 0;
        h.PendingCheck();
        for (const Out &o : h.Drain())
            asks += o.b[1] == SYS_MSG_RETRY;
    }
    Check(h.Pending().empty() && asks > 0 && asks <= 8, "an unfinished guaranteed message: a few resend requests, then dropped");

    // resend requests from a guest: answered within the budget, never more than 32 pieces each
    std::vector<uint8_t> payload(200000, 0x11);
    h.SendData(h.At(at)->ID, payload.data(), (uint32_t)payload.size(), PKT_FLAG_GARANT);
    const size_t first = h.Drain().size();
    // (the send thread keeps it for receipts: here the test pushes it again)
    size_t answered = 0;
    for (int i = 0; i < 20; i++)
    {
        std::vector<uint8_t> rq;
        PutU32(rq, 1);   // any sequence number: unknown ones are ignored
        PutU32(rq, 0);
        PutU32(rq, 200000);
        h.Feed(at, WithToken(Sys(SYS_MSG_RETRY, rq), tok));
        answered += h.Drain().size();
    }
    Check(first > 0 && answered == 0, "resend requests for unknown messages send nothing");
}

// the game's event queue: a flood of data from one player never pushes out another player's leave
static void TestEvents()
{
    TestHost h;
    h.Begin(4);
    for (int i = 0; i < 2000; i++)
    {
        uint8_t b[16] = {0};
        h.Events_Push(new EventData(EVENT_DATA, 0, 77, false, 1, sizeof(b), b, 0));
    }
    h.Events_Push(new EventNameID(EVENT_USER_LEAVE, 0, "OTHER", 78));
    uint8_t b[16] = {0};
    h.Events_Push(new EventData(EVENT_DATA, 0, 79, false, 1, sizeof(b), b, 0));
    Check(h.EventCount() <= EVENTS_MAX && h.eventsDropped >= 1000, "2000 data events from one sender: the queue stays at its size");
    Check(h.Take(EVENT_USER_LEAVE) == 1, "another player's leave is kept");
    int quiet = 0;
    while ( Event *e = h.Events_PeekByType(EVENT_DATA) )
    {
        quiet += e->type == EVENT_DATA && ((EventData *)e)->from == 79;
        delete e;
    }
    Check(quiet == 1, "a quiet sender's data is kept");
}

// passing messages on to the other players
static void TestRelay()
{
    TestHost h;
    h.Begin(4);
    h.SetSmallRelay(true);
    TestClient a, b;
    const NetAddr aa = Addr(0x0a000030, 9100), ba = Addr(0x0a000031, 9100);
    if ( !Join(h, a, aa, "ALPHA") || !Join(h, b, ba, "BRAVO") )
    {
        Check(false, "setup: two guests join");
        return;
    }
    h.Drain();
    NetUser *ua = h.At(aa), *ub = h.At(ba);
    auto toB = [&](size_t n, uint8_t cast, uint64_t to) {
        h.Feed(aa, Data(ua->token, 1000 + (uint32_t)n, ua->ID, cast, to, std::vector<uint8_t>(n, 9)));
        int sent = 0;
        for (const Out &o : h.Drain())
            sent += IPCMP(o.to, ba) && o.b.size() > 20;
        return sent;
    };
    Check(toB(2000, 0, ub->ID) == 0, "co-op: a 2 KB message to another player is not passed on");
    Check(toB(500, 0, ub->ID) == 0, "co-op: a direct message to another player is not passed on at all");
    Check(toB(500, 1, 0) == 0 && h.Take(EVENT_DATA) == 0, "a message to everyone in another session: neither taken nor passed on");
    Check(toB(500, 1, h.SesID()) == 1, "co-op: a small message to everyone is passed on");
    int passed = 0;
    for (int i = 0; i < 200; i++)
        passed += toB(1000, 1, h.SesID());
    Check(passed > 0 && passed <= 40, "co-op: a flood to everyone is passed on only within the byte budget");
    Check(h.relayDropped > 0, "what was not passed on is counted");

    h.SetSmallRelay(false);
    for (NetUser *u : {ua, ub})
        u->relayAt = 0;
    Check(toB(30000, 0, ub->ID) >= 1, "versus: a 30 KB message to another player is passed on");
    Check(toB(70000, 0, ub->ID) == 0, "versus: a message over 64 KB is not");
}

// the receive thread's filter (before anything is allocated)
static void TestRecvFilter()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000040, 9200);
    Join(h, c, at, "KNOWN");
    h.Drain();
    uint8_t dataPkt[16] = {0}, sysPkt[16] = {PKT_FLAG_SYSTEM, SYS_MSG_HANDSHAKE};
    const uint64_t now = 100000;
    Check(h.RecvFilter(at, dataPkt, sizeof(dataPkt), now), "a joined address passes");
    Check(!h.RecvFilter(Addr(0x0a000041, 9200), dataPkt, sizeof(dataPkt), now), "data from an unknown address is dropped at once");
    int passed = 0;
    for (int i = 0; i < 1000; i++)
        passed += h.RecvFilter(Addr(0x0a000042, (uint16_t)(1000 + i)), sysPkt, sizeof(sysPkt), now) ? 1 : 0;
    Check(passed == ZNDNET_UNKNOWN_BURST, "1000 join packets from one unknown address at once: only its burst passes");
    Check(h.RecvFilter(Addr(0x0a000043, 9200), sysPkt, sizeof(sysPkt), now), "another unknown address still passes");
    Check(h.RecvFilter(at, dataPkt, sizeof(dataPkt), now), "the joined address is not slowed by the flood");
    Check(!h.RecvFilter(Addr(0x0a000044, 1), sysPkt, 0, now), "an empty packet is dropped");

    // the IPv6 socket's packets: a handshake from a sender that can never be a player (unspecified, multicast, an IPv4
    // address inside IPv6, NAT64) is dropped before anything is queued; from a unique-local address it is queued
    {
        TestHost h6;
        h6.Begin(4);
        h6.Drain();
        const std::vector<uint8_t> hs6 = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("SIX", kIdent));
        auto queued = [&](const char *from) {
            UDPpacket u;
            memset(&u, 0, sizeof(u));
            u.data = (Uint8 *)hs6.data();
            u.len = (int)hs6.size();
            h6.RecvTake6(&u, V6(from, 4000), V6("fd00:1::1", 61234));
            int n = 0;
            while ( InRawPkt *r = h6.Recv_PopInRaw() )
            {
                delete r;
                n++;
            }
            return n;
        };
        Check(queued("::") == 0 && queued("ff02::1") == 0 && queued("::ffff:10.0.0.9") == 0 && queued("64:ff9b::a00:9") == 0,
              "IPv6 socket: unspecified, multicast, IPv4-mapped and NAT64 senders are dropped");
        Check(queued("fd12:3456:789a::10") == 1, "IPv6 socket: a unique-local sender's handshake is queued");
    }

    // before a join only what the host answers is queued: a handshake or an echo of a size a join can have, and the
    // receipt of a reasoned disconnect (S2)
    auto shape = [](std::vector<uint8_t> b) { return TestHost::PreJoinShape(b.data(), b.size()); };
    const std::vector<uint8_t> hs = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("FRIEND", kIdent));
    Check(shape(hs) && shape(Sys(SYS_MSG_HANDSHAKE, HandshakeBody("A", ""))), "pre-join: a handshake (with or without identity) is taken");
    Check(shape(Echo(1, 2, "", "FRIEND")) && shape(Echo(1, 2, std::string(64, 'k'), "FRIEND")), "pre-join: an echo is taken");
    Check(shape(Sys(SYS_MSG_DISCONNECT, std::vector<uint8_t>(16, 1))), "pre-join: a reasoned disconnect's receipt is taken");
    Check(!shape(Sys(SYS_MSG_DISCONNECT, std::vector<uint8_t>(15, 1))) && !shape(Sys(SYS_MSG_DISCONNECT)),
          "pre-join: a disconnect of another size is not");
    bool others = true;
    for ( int t = 0; t < 256; t++ )
        if ( t != SYS_MSG_HANDSHAKE && t != SYS_MSG_JOIN && t != SYS_MSG_DISCONNECT )
            others = others && !shape(Sys((uint8_t)t, std::vector<uint8_t>(40, 1)));
    Check(others, "pre-join: every other system type is dropped at once (pings, receipts, lists, sessions...)");
    Check(!shape(Sys(SYS_MSG_HANDSHAKE, std::vector<uint8_t>(3, 1))) && !shape(Sys(SYS_MSG_HANDSHAKE, std::vector<uint8_t>(769, 1))),
          "pre-join: a handshake shorter or longer than a join can be is dropped");
    Check(!shape(Sys(SYS_MSG_JOIN, std::vector<uint8_t>(12, 0))) && !shape(Sys(SYS_MSG_JOIN, std::vector<uint8_t>(900, 1))),
          "pre-join: an echo shorter or longer than a join can be is dropped");
    std::vector<uint8_t> flagged = hs;
    flagged[0] |= PKT_FLAG_GARANT;
    Check(!shape(flagged), "pre-join: a system packet with other flags is dropped");
    Check(!h.RecvFilter(Addr(0x0a000045, 1), dataPkt, 2, now) && h.RecvFilter(Addr(0x0a000046, 1), hs.data(), hs.size(), now),
          "pre-join: the filter applies it");
}

// the answers before a join take one budget shared by every address (S2): a flood from many addresses cannot queue
// challenges without bound; a joiner whose answer was held is answered when it asks again
static void TestPreJoinReplies()
{
    TestHost h;
    h.Begin(4);
    const std::vector<uint8_t> hs = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("FRIEND", kIdent));
    size_t answers = 0;
    for ( uint32_t i = 0; i < 2000; i++ )
    {
        h.Feed(Addr(0x0b000000 + i * 977, (uint16_t)(2000 + i % 50)), hs);
        answers += h.Drain().size();
    }
    Check(answers >= ZNDNET_PREJOIN_REPLY_BURST && answers <= ZNDNET_PREJOIN_REPLY_BURST + ZNDNET_PREJOIN_REPLY_PER_SEC,
          ("2000 handshakes from 2000 addresses at once: about the burst is answered (" + std::to_string(answers) + ")").c_str());
    std::vector<uint8_t> wrong = Sys(SYS_MSG_HANDSHAKE, HandshakeBody("A", "UAR|2|0.9.9|other|C14"));
    size_t refusals = 0;
    for ( int i = 0; i < 50; i++ )
    {
        h.Feed(Addr(0x0c000001 + (uint32_t)i, 3000), wrong);
        refusals += h.Drain().size();
    }
    Check(refusals < 50, ("refusals take the same budget (" + std::to_string(refusals) + " of 50 answered)").c_str());
    SDL_Delay(1100);
    h.Feed(Addr(0x0d000001, 3000), hs);
    std::vector<Out> o = h.Drain();
    Check(o.size() == 1 && o[0].b[1] == SYS_MSG_CHALLENGE, "a second later a joiner is answered again");
}

// a joined guest and a joined host given every system packet type with random, short and long payloads (ASan build)
static void TestGarbage()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000050, 9300);
    if ( !Join(h, c, at, "FUZZ") )
    {
        Check(false, "setup: a guest joins");
        return;
    }
    h.Drain();
    const uint64_t tok = h.At(at)->token;
    uint32_t seed = 12345;
    auto rnd = [&]() { seed = seed * 1103515245u + 12345u; return (uint8_t)(seed >> 16); };
    for (int type = 0; type < 32; type++)
        for (int len = 0; len < 48; len++)
            for (int rep = 0; rep < 4; rep++)
            {
                std::vector<uint8_t> pl(len);
                for (auto &x : pl)
                    x = rnd();
                if ( type == SYS_MSG_DISCONNECT || type == SYS_MSG_SES_LEAVE )
                    continue;   // these end the connection (tested above)
                c.Feed(kHostAddr, Sys((uint8_t)type, pl));
                h.Feed(at, WithToken(Sys((uint8_t)type, pl), tok));
                c.Drain();
                h.Drain();
            }
    Check(h.Users().size() == 1, "random system packets from a joined guest: still one seat, no crash");
    Check(c.UsersList().size() <= 64 && c.MyName().size() <= ZNDNET_USER_NAME_MAX && c.SesName().size() <= 64,
          "random packets to a guest: names and lists stay bounded");
}

// resend requests for a real queued message: four answered, each at most 32 pieces; the fifth not; bad ranges never
static void TestRetryBudget()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000060, 9400);
    if ( !Join(h, c, at, "ASKER") )
    {
        Check(false, "setup: a guest joins");
        return;
    }
    h.Drain();
    NetUser *u = h.At(at);
    const uint64_t tok = u->token;
    h.keepGarant = true;
    std::vector<uint8_t> payload(200000, 0x11);
    h.SendData(u->ID, payload.data(), (uint32_t)payload.size(), PKT_FLAG_GARANT);
    const std::vector<Out> first = h.Drain();
    uint32_t seq = 0;
    if ( !first.empty() )
        memcpy(&seq, &first[0].b[1], 4);
    Check(first.size() > 100 && h.ConfirmQ().size() == 1, "a 200 KB guaranteed message goes out and waits for its receipt");
    auto ask = [&](uint32_t from, uint32_t to) {
        std::vector<uint8_t> rq;
        PutU32(rq, seq);
        PutU32(rq, from);
        PutU32(rq, to);
        h.Feed(at, WithToken(Sys(SYS_MSG_RETRY, rq), tok));
        return h.Drain().size();
    };
    Check(ask(1000, 1000) == 0 && ask(5000, 10) == 0 && ask(0, 300000) == 0 && ask(250000, 250010) == 0,
          "resend requests with an empty, reversed or out-of-range span send nothing");
    std::vector<size_t> sent;
    for (int i = 0; i < 6; i++)
        sent.push_back(ask(0, 200000));
    Check(sent[0] > 0 && sent[0] <= RETRY_REQ_PARTS && sent[3] > 0 && sent[4] == 0 && sent[5] == 0,
          "one message: four resend requests answered (each at most 32 pieces), the fifth and later not");
    h.keepGarant = false;
}

// the guest takes only well-formed user lists from its host
static std::vector<uint8_t> FromHost(uint8_t type, const std::vector<uint8_t> &payload, uint32_t seq)
{
    std::vector<uint8_t> b;
    b.push_back(0);
    PutU32(b, seq);
    b.push_back(CHANNEL_SYS);
    b.push_back(type);
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}

static void TestClientLists()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000070, 9500);
    if ( !Join(h, c, at, "LISTS") )
    {
        Check(false, "setup: a guest joins");
        return;
    }
    const UserInfoVect before = c.UsersList();
    Check(!before.empty(), "setup: the guest holds the host's user list");
    uint32_t seq = 50000;
    auto list = [&](uint32_t count, const std::vector<std::pair<uint64_t, std::string>> &users, int cutName = 0) {
        std::vector<uint8_t> p;
        PutU32(p, count);
        for (const auto &u : users)
        {
            PutU64(p, u.first);
            p.push_back((uint8_t)(u.second.size() + cutName));
            PutStr(p, u.second);
        }
        c.Feed(kHostAddr, FromHost(USR_MSG_SES_USERLIST, p, seq++));
    };
    auto same = [&]() {
        const UserInfoVect &now = c.UsersList();
        if ( now.size() != before.size() )
            return false;
        for (size_t i = 0; i < now.size(); i++)
            if ( now[i].ID != before[i].ID || now[i].name != before[i].name )
                return false;
        return true;
    };
    list(257, {{1, "A"}});
    list(3, {{1, "A"}, {2, "B"}});
    list(2, {{1, "A"}, {2, "BB"}}, 5);
    list(2, {{7, "A"}, {7, "B"}});
    Check(same(), "user lists with too many entries, a short packet, a cut name or a repeated id are not taken");
    std::vector<uint8_t> j(5, 0);
    c.Feed(kHostAddr, FromHost(USR_MSG_SES_USERJOIN, j, seq++));
    if ( !before.empty() )
    {
        std::vector<uint8_t> again;
        PutU64(again, before[0].ID);
        again.push_back(1);
        again.push_back('Z');
        c.Feed(kHostAddr, FromHost(USR_MSG_SES_USERJOIN, again, seq++));
    }
    Check(same(), "a player join of 5 bytes or with a known id adds nothing");
    list(1, {{9, std::string("\x1b[31mEVIL") + std::string(60, 'X')}});
    const UserInfoVect &now = c.UsersList();
    bool clean = now.size() == 1 && now[0].name.size() <= ZNDNET_USER_NAME_MAX;
    for (char ch : now.empty() ? std::string() : now[0].name)
        clean = clean && (uint8_t)ch >= 0x20;
    Check(clean, "a well-formed list is taken; its names cleaned to 20 characters without control bytes");
    // a session join before the connection is ignored
    TestClient d;
    d.Begin(kHostAddr, "EARLY");
    d.Drain();
    std::vector<uint8_t> sj;
    sj.push_back(1);
    PutU64(sj, 99);
    sj.push_back(1);
    sj.push_back('S');
    d.Feed(kHostAddr, Sys(SYS_MSG_SES_JOIN, sj));
    Check(d.Take(EVENT_SESSION_JOIN) == 0, "a session join before the connection is ignored");
}

// two guests with the same name: the second gets a numbered name within 20 characters
static void TestNames()
{
    TestHost h;
    h.Begin(4);
    TestClient a, b;
    Join(h, a, Addr(0x0a000080, 9600), "ABCDEFGHIJKLMNOPQRST");
    Join(h, b, Addr(0x0a000081, 9600), "ABCDEFGHIJKLMNOPQRST");
    Check(a.Connected() && b.Connected() && a.MyName() != b.MyName() && b.MyName().size() <= ZNDNET_USER_NAME_MAX,
          "the same 20-character name twice: the second is renamed, still at most 20 characters");
}

// ---------------------------------------------------------------------------------------------------------------------
// Lost, repeated and reordered delivery (UDP may drop, repeat or reorder any datagram)

// what a datagram from the host is: a system type, 0x100 | a regular message's type, or -1 (a piece of a message)
static int Kind(const Out &o)
{
    if ( o.b.size() >= 2 && o.b[0] == PKT_FLAG_SYSTEM )
        return o.b[1];
    if ( o.b.size() > HDR_OFF_DATA && !(o.b[0] & (PKT_FLAG_PART | PKT_FLAG_SYSTEM)) )
        return 0x100 | o.b[HDR_OFF_DATA];
    return -1;
}

static bool IsWelcome(int k) { return k == SYS_MSG_CONNECTED || k == SYS_MSG_SES_JOIN || k == (0x100 | USR_MSG_SES_USERLIST); }

// a join up to the host's welcome (CONNECTED, SES_JOIN, the member list, in the order the host sends them): those are
// returned instead of delivered
static std::vector<Out> JoinToWelcome(TestHost &h, TestClient &c, const NetAddr &at, const std::string &name)
{
    c.Begin(kHostAddr, name);
    std::vector<Out> welcome;
    for (int i = 0; i < 6 && welcome.empty(); i++)
    {
        for (const Out &o : c.Drain())
            h.Feed(at, o.b);
        for (const Out &o : h.Drain())
        {
            if ( !IPCMP(o.to, at) )
                continue;
            if ( IsWelcome(Kind(o)) )
                welcome.push_back(o);
            else
                c.Feed(kHostAddr, o.b);
        }
    }
    return welcome;
}

// the guest's next second: it asks again if it still lacks something, and the host may answer at once
static void NextSecond(TestHost &h, TestClient &c, const NetAddr &at)
{
    c.ResendNow();
    c.InterprocessUpdate();
    if ( NetUser *u = h.At(at) )
        u->reanswerAt = 0;
    Pump(h, c, at);
}

static bool Usable(TestClient &c)
{
    UserInfoVect u;
    return c.Connected() && !c.SesName().empty() && c.GetUsers(u) && u.size() == 2;
}

// Every part of the welcome lost, every arrival order, repeats: the guest ends with its connection, its session
// and the member list, each announced once
static void TestJoinLossy()
{
    uint32_t ip = 0x0a000100;
    {
        TestHost h;
        h.Begin(4);
        TestClient c;
        const NetAddr at = Addr(ip++, 7000);
        std::vector<Out> w = JoinToWelcome(h, c, at, "WHOLE");
        Check(w.size() == 3 && Kind(w[0]) == SYS_MSG_CONNECTED && Kind(w[1]) == SYS_MSG_SES_JOIN &&
              Kind(w[2]) == (0x100 | USR_MSG_SES_USERLIST), "setup: the host's welcome is CONNECTED, SES_JOIN, the member list");
    }

    const char *names[3] = {"CONNECTED", "SES_JOIN", "the member list"};
    for (int lost = 0; lost < 3; lost++)
    {
        TestHost h;
        h.Begin(4);
        TestClient c;
        const NetAddr at = Addr(ip++, 7000);
        std::vector<Out> w = JoinToWelcome(h, c, at, "LOSSY");
        for (int i = 0; i < (int)w.size(); i++)
            if ( i != lost )
                c.Feed(kHostAddr, w[i].b);
        for (int s = 0; s < 3 && !Usable(c); s++)
            NextSecond(h, c, at);
        std::string what = std::string("join: ") + names[lost] + " lost, the guest asks again and ends joined with its list";
        Check(w.size() == 3 && Usable(c) && h.Users().size() == 1, what.c_str());
        what = std::string("join: ") + names[lost] + " lost: connection and session announced once each";
        Check(c.Take(EVENT_CONNECTED) == 1 && c.Take(EVENT_SESSION_JOIN) == 1, what.c_str());
    }

    int orders[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    for (auto &ord : orders)
    {
        TestHost h;
        h.Begin(4);
        TestClient c;
        const NetAddr at = Addr(ip++, 7000);
        std::vector<Out> w = JoinToWelcome(h, c, at, "ORDER");
        if ( w.size() == 3 )
            for (int i : ord)
                c.Feed(kHostAddr, w[i].b);
        const bool atOnce = Usable(c);
        for (int s = 0; s < 3 && !Usable(c); s++)
            NextSecond(h, c, at);
        char what[160];
        snprintf(what, sizeof(what), "join: welcome in the order %d%d%d ends joined with its list, each announced once", ord[0], ord[1], ord[2]);
        Check(Usable(c) && c.Take(EVENT_CONNECTED) == 1 && c.Take(EVENT_SESSION_JOIN) == 1 && c.Take(EVENT_USER_LIST) >= 1, what);
        if ( ord[0] == 0 )
        {
            snprintf(what, sizeof(what), "join: order %d%d%d (connection first) is usable without asking again", ord[0], ord[1], ord[2]);
            Check(atOnce, what);
        }
    }

    {
        // the whole welcome twice: nothing announced twice; once complete the guest asks for nothing more
        TestHost h;
        h.Begin(4);
        TestClient c;
        const NetAddr at = Addr(ip++, 7000);
        std::vector<Out> w = JoinToWelcome(h, c, at, "TWICE");
        for (int k = 0; k < 2; k++)
            for (const Out &o : w)
                c.Feed(kHostAddr, o.b);
        Check(Usable(c) && c.Take(EVENT_CONNECTED) == 1 && c.Take(EVENT_SESSION_JOIN) == 1 && c.Take(EVENT_USER_LIST) == 1,
              "join: a repeated welcome announces nothing twice");
        c.ResendNow();
        c.InterprocessUpdate();
        Check(c.Drain().empty(), "join: a complete join sends no more echoes");

        // a joined address: a plain handshake or an echo whose cookie does not check out gets no welcome
        h.Drain();
        h.At(at)->reanswerAt = 0;
        h.Feed(at, Sys(SYS_MSG_HANDSHAKE, HandshakeBody("TWICE", kIdent)));
        h.Feed(at, Echo(7, 1, "", "TWICE"));
        Check(h.Drain().empty() && h.Users().size() == 1, "join: a joined address's handshake or foreign echo is not answered");
    }

    // two challenges (the handshake came twice: repeated by the network, or the guest's own retry a second later): the
    // guest echoes the first and is admitted, then the second arrives and it echoes that one; the host's answer to it is
    // lost, and so is one part of the welcome. Later echoes carry the second challenge and are still answered
    for (int retried = 0; retried < 2; retried++)
        for (int lost = 0; lost < 3; lost++)
        {
            TestHost h;
            h.Begin(4);
            TestClient c;
            const NetAddr at = Addr(ip++, 7000);
            c.Begin(kHostAddr, "TWOCHAL");
            std::vector<Out> hs = c.Drain();
            for (const Out &o : hs)
                h.Feed(at, o.b);
            if ( retried )
            {
                c.ResendNow();
                c.InterprocessUpdate();
                hs = c.Drain();
            }
            for (const Out &o : hs)
                h.Feed(at, o.b);
            std::vector<Out> chal;
            for (const Out &o : h.Drain())
                if ( Kind(o) == SYS_MSG_CHALLENGE )
                    chal.push_back(o);
            std::vector<Out> w;
            if ( chal.size() == 2 )
            {
                c.Feed(kHostAddr, chal[0].b);
                for (const Out &o : c.Drain())
                    h.Feed(at, o.b);
                for (const Out &o : h.Drain())
                    if ( IsWelcome(Kind(o)) )
                        w.push_back(o);
                c.Feed(kHostAddr, chal[1].b);   // still joining: it echoes this one now
                for (const Out &o : c.Drain())
                    h.Feed(at, o.b);
                h.Drain();                      // the answer to that echo is lost
            }
            for (int i = 0; i < (int)w.size(); i++)
                if ( i != lost )
                    c.Feed(kHostAddr, w[i].b);
            for (int s = 0; s < 3 && !Usable(c); s++)
                NextSecond(h, c, at);
            char what[200];
            snprintf(what, sizeof(what), "join: two challenges (%s handshake), then %s lost: the guest ends joined with its list",
                     retried ? "retried" : "duplicated", names[lost]);
            Check(chal.size() == 2 && w.size() == 3 && Usable(c) && h.Users().size() == 1, what);
        }

    {
        // SES_JOIN lost and the guest's echoes lost for a while: it keeps asking, within its join time
        TestHost h;
        h.Begin(4);
        TestClient c;
        const NetAddr at = Addr(ip++, 7000);
        std::vector<Out> w = JoinToWelcome(h, c, at, "PATIENT");
        if ( w.size() == 3 )
        {
            c.Feed(kHostAddr, w[0].b);
            c.Feed(kHostAddr, w[2].b);
        }
        int asked = 0;
        for (int s = 0; s < 3; s++)
        {
            c.ResendNow();
            c.InterprocessUpdate();
            asked += (int)c.Drain().size();   // lost on the way
        }
        NextSecond(h, c, at);
        Check(asked == 3 && Usable(c), "join: lost echoes are sent again each second until the welcome is whole");
    }
}

// A guaranteed message sent again after its receipt was lost is acknowledged again but reaches the game (and the
// other players) once
static void TestRepeats()
{
    {
        RecvSeen r;
        Check(r.Take(5) && !r.Take(5) && r.Take(3) && !r.Take(3) && r.Take(100) && !r.Take(5) && !r.Take(100) && r.Take(99),
              "receive record: each number is taken once, in any order");
        Check(r.Take(100 + RecvSeen::kBits) && !r.Take(100) && r.Take(101 + RecvSeen::kBits) && !r.Take(101 + RecvSeen::kBits),
              "receive record: a number older than its window counts as taken");
        RecvSeen w;
        Check(w.Take(0xFFFFFFFEu) && w.Take(1) && !w.Take(0xFFFFFFFEu) && w.Take(0xFFFFFFFFu) && w.Take(0) && !w.Take(1),
              "receive record: numbers wrap around 32 bits");
        w.Reset();
        Check(w.Take(1) && !w.Take(1), "receive record: a reset record starts again");
    }

    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000200, 7100);
    if ( !Join(h, c, at, "REPEAT") )
    {
        Check(false, "setup: a guest joins");
        return;
    }
    h.Take(EVENT_USER_ADD);
    h.Drain();

    // guest -> host, one small and one multipart message, both receipts lost
    c.keepGarant = true;
    std::vector<uint8_t> msg(40, 0x42), big(5000, 0x33);
    c.SendData(h.GetMyID(), msg.data(), (uint32_t)msg.size(), PKT_FLAG_GARANT);
    c.SendData(h.GetMyID(), big.data(), (uint32_t)big.size(), PKT_FLAG_GARANT);
    for (const Out &o : c.Drain())
        h.Feed(at, o.b);
    int receipts = 0;
    for (const Out &o : h.Drain())
        receipts += Kind(o) == SYS_MSG_DELIVERED;
    Check(h.Take(EVENT_DATA) == 2 && receipts == 2 && c.ConfirmQ().size() == 2, "setup: two guaranteed messages arrive, receipts lost");
    for (SendingData *d : c.ConfirmQ())
        d->timeout = 0;
    c.InterprocessUpdate();
    std::vector<Out> again = c.Drain();
    for (const Out &o : again)
        h.Feed(at, o.b);
    std::vector<Out> acks;
    for (const Out &o : h.Drain())
        if ( Kind(o) == SYS_MSG_DELIVERED )
            acks.push_back(o);
    Check(again.size() >= 2 && h.Take(EVENT_DATA) == 0 && h.rxRepeats == 2,
          "host: guaranteed messages sent again after a lost receipt are not handed to the game twice");
    Check(acks.size() == 2, "host: the copies are acknowledged again");
    for (const Out &o : acks)
        c.Feed(kHostAddr, o.b);
    Check(c.ConfirmQ().empty(), "guest: those receipts end its resending");

    // the same numbers once more, out of order, after newer ones: still nothing twice; a new number arrives
    h.Feed(at, Data(c.Tok(), 9000, c.GetMyID(), 0, h.GetMyID(), msg, 0, PKT_FLAG_GARANT));
    h.Feed(at, Data(c.Tok(), 8999, c.GetMyID(), 0, h.GetMyID(), msg, 0, PKT_FLAG_GARANT));
    h.Feed(at, Data(c.Tok(), 9000, c.GetMyID(), 0, h.GetMyID(), msg, 0, PKT_FLAG_GARANT));
    h.Feed(at, Data(c.Tok(), 8999, c.GetMyID(), 0, h.GetMyID(), msg, 0, PKT_FLAG_GARANT));
    Check(h.Take(EVENT_DATA) == 2, "host: two messages, each sent twice and reordered: two events");
    h.Feed(at, Data(c.Tok(), 9001, c.GetMyID(), 0, h.GetMyID(), msg, 0));
    h.Feed(at, Data(c.Tok(), 9001, c.GetMyID(), 0, h.GetMyID(), msg, 0));
    Check(h.Take(EVENT_DATA) == 2, "host: an unguaranteed message is not filtered (the transport never resends it)");
    h.Drain();

    // host -> guest, receipt lost
    h.keepGarant = true;
    h.SendData(c.GetMyID(), msg.data(), (uint32_t)msg.size(), PKT_FLAG_GARANT);
    h.SendData(c.GetMyID(), big.data(), (uint32_t)big.size(), PKT_FLAG_GARANT);
    for (const Out &o : h.Drain())
        c.Feed(kHostAddr, o.b);
    c.Drain();   // receipts lost
    Check(c.Take(EVENT_DATA) == 2 && h.ConfirmQ().size() == 2, "setup: the host's two guaranteed messages arrive");
    for (SendingData *d : h.ConfirmQ())
        d->timeout = 0;
    h.InterprocessUpdate();
    int resent = 0;
    for (const Out &o : h.Drain())
        if ( IPCMP(o.to, at) && Kind(o) != SYS_MSG_PING )
        {
            resent++;
            c.Feed(kHostAddr, o.b);
        }
    int reAck = 0;
    for (const Out &o : c.Drain())
        if ( Kind(o) == SYS_MSG_DELIVERED )
        {
            reAck++;
            h.Feed(at, o.b);
        }
    Check(resent >= 2 && c.Take(EVENT_DATA) == 0 && c.rxRepeats == 2, "guest: the host's resent messages are not handed to the game twice");
    Check(reAck == 2 && h.ConfirmQ().empty(), "guest: the copies are acknowledged again and the host stops");
}

// Relay: a repeated broadcast is passed on to the other players once; a new connection starts a clean record
static void TestRepeatRelay()
{
    TestHost h;
    h.Begin(4);
    TestClient a, b;
    const NetAddr aa = Addr(0x0a000210, 7200), ba = Addr(0x0a000211, 7200);
    if ( !Join(h, a, aa, "ALPHA") || !Join(h, b, ba, "BRAVO") )
    {
        Check(false, "setup: two guests join");
        return;
    }
    h.Drain();
    h.Take(EVENT_DATA);
    NetUser *ua = h.At(aa);
    std::vector<uint8_t> msg(300, 7);
    int toB = 0;
    for (int k = 0; k < 2; k++)
    {
        h.Feed(aa, Data(ua->token, 50, ua->ID, 1, a.GetMySesID(), msg, 0, PKT_FLAG_GARANT));
        for (const Out &o : h.Drain())
            toB += IPCMP(o.to, ba) && Kind(o) == (0x100 | USR_MSG_DATA);
    }
    const int taken = h.Take(EVENT_DATA);
    Check(toB == 1 && taken == 1, "relay: a broadcast sent twice is passed on and taken once");

    // the guest leaves; a new connection from the same address starts its numbers again and is not taken for a repeat
    h.Feed(aa, WithToken(Sys(SYS_MSG_SES_LEAVE), ua->token));
    h.Drain();
    {
        // every free connection slot holds an old record with that number (whichever slot the new connection gets)
        std::vector<NetUser *> all;
        while ( NetUser *u = h.Users().Alloc() )
        {
            u->rxSeen.Take(50);
            all.push_back(u);
        }
        for (NetUser *u : all)
            h.Users().Free(u);
    }
    TestClient a2;
    if ( !Join(h, a2, aa, "ALPHA") )
    {
        Check(false, "setup: the guest joins again");
        return;
    }
    h.Drain();
    ua = h.At(aa);
    h.Feed(aa, Data(ua->token, 50, ua->ID, 0, h.GetMyID(), msg, 0, PKT_FLAG_GARANT));
    Check(h.Take(EVENT_DATA) == 1, "relay: a new connection's first message is taken (its record starts clean)");
}

// A later piece that arrives before the first waits for it through the next updates, at host and guest
static void TestEarlyPiece()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = Addr(0x0a000220, 7300);
    if ( !Join(h, c, at, "PIECES") )
    {
        Check(false, "setup: a guest joins");
        return;
    }
    h.Drain();
    h.Take(EVENT_DATA);
    std::vector<uint8_t> big(3000, 0x5a);

    for (int garant = 0; garant < 2; garant++)
    {
        c.SendData(h.GetMyID(), big.data(), (uint32_t)big.size(), garant ? PKT_FLAG_GARANT : 0);
        std::vector<Out> parts = c.Drain();
        for (size_t i = parts.size(); i-- > 1;)
            h.Feed(at, parts[i].b);
        h.Drain();
        h.InterprocessUpdate();
        int retries = 0;
        for (const Out &o : h.Drain())
            retries += Kind(o) == SYS_MSG_RETRY;
        char what[160];
        snprintf(what, sizeof(what), "host: the later pieces of a%s message that came first wait through the next update",
                 garant ? " guaranteed" : "n unguaranteed");
        Check(parts.size() >= 3 && h.Pending().size() == 1 && retries == 0, what);
        if ( !parts.empty() )
            h.Feed(at, parts[0].b);
        snprintf(what, sizeof(what), "host: then the first piece completes the%s message", garant ? " guaranteed" : "");
        Check(h.Take(EVENT_DATA) == 1 && h.Pending().empty(), what);
        h.Drain();
    }

    // the deadline still holds for one that never completes
    {
        c.SendData(h.GetMyID(), big.data(), (uint32_t)big.size(), 0);
        std::vector<Out> parts = c.Drain();
        if ( parts.size() >= 2 )
            h.Feed(at, parts.back().b);
        Check(h.Pending().size() == 1 && h.Pending().front()->timeout != 0, "host: a lone later piece has a deadline");
        if ( !h.Pending().empty() )
            h.Pending().front()->timeout = 1;
        h.InterprocessUpdate();
        Check(h.Pending().empty(), "host: past it, the unfinished message goes");
        h.Drain();
    }

    // guest side
    h.SendData(c.GetMyID(), big.data(), (uint32_t)big.size(), 0);
    std::vector<Out> parts;
    for (const Out &o : h.Drain())
        if ( IPCMP(o.to, at) && Kind(o) == -1 )
            parts.push_back(o);
    for (size_t i = parts.size(); i-- > 1;)
        c.Feed(kHostAddr, parts[i].b);
    c.InterprocessUpdate();
    Check(parts.size() >= 3 && c.Pending().size() == 1, "guest: later pieces that came first wait through the next update");
    if ( !parts.empty() )
        c.Feed(kHostAddr, parts[0].b);
    Check(c.Take(EVENT_DATA) == 1, "guest: then the first piece completes the message");
}

// The host's welcome is taken only whole; the record of used echoes is never overwritten
// while one could still be replayed
static void TestWelcomeShape()
{
    auto connected = [](uint64_t id, const std::string &name, bool withToken, uint64_t token, int cut) {
        std::vector<uint8_t> p;
        p.push_back(0);
        PutU64(p, id);
        p.push_back((uint8_t)name.size());
        PutStr(p, name);
        if ( withToken )
            PutU64(p, token);
        p.resize(p.size() - cut);
        return Sys(SYS_MSG_CONNECTED, p);
    };
    TestClient c;
    c.Begin(kHostAddr, "SHAPE");
    c.Drain();
    c.Feed(kHostAddr, connected(77, "SHAPE", true, 5, 3));
    c.Feed(kHostAddr, connected(77, "SHAPE", false, 0, 0));
    c.Feed(kHostAddr, connected(77, "SHAPE", true, 0, 0));
    c.Feed(kHostAddr, Sys(SYS_MSG_CONNECTED, std::vector<uint8_t>(9, 1)));
    Check(!c.Connected() && c.Take(EVENT_CONNECTED) == 0, "guest: a cut CONNECTED, or one without a token, is not taken");
    c.Feed(kHostAddr, connected(77, "SHAPE", true, 5, 0));
    Check(c.Connected() && c.Tok() == 5, "guest: a whole CONNECTED is");

    auto sesJoin = [](uint64_t sid, const std::string &name, int extra) {
        std::vector<uint8_t> p;
        p.push_back(0);
        PutU64(p, sid);
        p.push_back((uint8_t)(name.size() + extra));
        PutStr(p, name);
        PutU64(p, 1234);
        return Sys(SYS_MSG_SES_JOIN, p);
    };
    c.Feed(kHostAddr, sesJoin(900, "S54|HOSTER|x", 20));
    c.Feed(kHostAddr, sesJoin(900, "S54|HOSTER|x", 3));
    Check(c.SesName().empty() && c.Take(EVENT_SESSION_JOIN) == 0, "guest: a session join whose name runs past its end is not taken");
    c.Feed(kHostAddr, sesJoin(900, "S54|HOSTER|x", 0));
    Check(c.SesName() == "S54|HOSTER|x" && c.Take(EVENT_SESSION_JOIN) == 1, "guest: a whole session join is");

    std::vector<uint8_t> uj;
    uj.push_back(USR_MSG_SES_USERJOIN);
    PutU64(uj, 4242);
    uj.push_back(30);
    PutStr(uj, "SHORT");
    std::vector<uint8_t> pk;
    pk.push_back(0);
    PutU32(pk, 1);
    pk.push_back(CHANNEL_USR);
    pk.insert(pk.end(), uj.begin(), uj.end());
    c.Feed(kHostAddr, pk);
    Check(c.UsersList().empty() && c.Take(EVENT_USER_ADD) == 0, "guest: a new member whose name length runs past the packet is not added");

    // the record of used echoes: full of echoes that are still good, nobody more is admitted until one ages out
    TestHost h;
    h.Begin(100);
    const uint32_t step = (uint32_t)(Tick64().GetTicks() / Secure::kCookieStepMs);
    // (addresses on separate slots of the per-address admission table, so that table does not limit them)
    std::vector<uint32_t> hosts;
    bool used[Secure::IpRate::kSlots] = {false};
    for (uint32_t x = 0x0b000000; hosts.size() < 65; x++)
        if ( !used[Secure::IpRate::Index(x)] )
        {
            used[Secure::IpRate::Index(x)] = true;
            hosts.push_back(x);
        }
    for (uint32_t i = 0; i < 65; i++)
    {
        const NetAddr a = Addr(hosts[i], 5000);
        h.Feed(a, Echo(i, h.CookieFor(a, step, i), "", "MANY" + std::to_string(i)));
    }
    Check(h.Users().size() == 64, "host: 64 echoes still good fill the record, the 65th is not admitted yet");
    h.ForgetUsedCookies();
    const NetAddr last = Addr(hosts[64], 5000);
    h.Feed(last, Echo(64, h.CookieFor(last, step, 64), "", "MANY64"));
    Check(h.Users().size() == 65, "host: once the record has room it is");
}

// IPv6 (an attacker may hold a whole /64, or a /48 of 65,536 of them): the join over IPv6, a cookie per family and
// per exact address, the limits per /64 and per /48, four connections per /64, home sources
static void TestIPv6()
{
    // a whole join over IPv6, the session token on its packets, and the cookie bound to the exact address
    {
        TestHost h;
        h.Begin(4);
        TestClient c;
        const NetAddr at = V6("2001:db8:1:2::10", 4000);
        Check(Join6(h, c, at, "SIX") && h.Users().size() == 1 && h.At(at), "IPv6: a guest joins (challenge, echo, token)");
        Check(!h.At(V6("2001:db8:1:2::11", 4000)) && !h.At(V6("2001:db8:1:2::10", 4001)), "IPv6: the seat is the exact address and port");
        const uint32_t step = (uint32_t)(Tick64().GetTicks() / Secure::kCookieStepMs);
        const NetAddr v4 = Addr(0x0a000077, 4000), b = V6("2001:db8:1:2::12", 4000);
        Check(h.CookieFor(at, step, 5) != h.CookieFor(b, step, 5) && h.CookieFor(at, step, 5) != h.CookieFor(v4, step, 5),
              "IPv6: the cookie differs per address (also within one /64) and from IPv4's");
        NetAddr v4as6;   // the IPv4 address's bytes in an IPv6 address: another cookie
        v4as6.family = 6;
        memcpy(v4as6.ip, v4.ip, 4);
        v4as6.port = v4.port;
        Check(h.CookieFor(v4as6, step, 5) != h.CookieFor(v4, step, 5), "IPv6: the family is part of the cookie");
        h.Feed(b, Echo(9, h.CookieFor(at, step, 9), "", "BORROW"));
        Check(h.Users().size() == 1, "IPv6: a cookie made for another address of the same /64 takes no seat");
        h.Feed(b, Echo(9, h.CookieFor(b, step, 9), "", "OWN"));
        Check(h.Users().size() == 2, "IPv6: its own cookie does");
        // data with the right token from the address; the same packet from another address of the /64 is not that player's
        h.Drain();
        h.Take(EVENT_DATA);
        h.Feed(V6("2001:db8:1:2::13", 4000), Data(c.Tok(), 2, h.At(at)->ID, 0, h.GetMyID(), std::vector<uint8_t>(40, 7)));
        const int borrowed = h.Take(EVENT_DATA);
        h.Feed(at, Data(c.Tok(), 1, h.At(at)->ID, 0, h.GetMyID(), std::vector<uint8_t>(40, 7)));
        const int own = h.Take(EVENT_DATA);
        Check(borrowed == 0 && own == 1, "IPv6: a joined player's token from another address of its /64 is not that player");
    }

    // four connections per /64 (a home network); another /64 still joins
    {
        TestHost h;
        h.Begin(0);
        TestClient c[6];
        int joined = 0;
        for (int i = 0; i < 5; i++)
        {
            char t[48];
            snprintf(t, sizeof(t), "2001:db8:5:6::%x", 0x100 + i * 17);
            joined += Join6(h, c[i], V6(t, (uint16_t)(5000 + i)), "P" + std::to_string(i)) ? 1 : 0;
        }
        Check(joined == 4 && h.Users().size() == 4, "IPv6: one /64, five addresses: four players join, the fifth is refused");
        Check(Join6(h, c[5], V6("2001:db8:5:7::1", 5000), "OTHER"), "IPv6: another /64 still joins");
    }

    // admissions per /64: joins and leaves from ever new addresses of one /64 count as one IP
    {
        TestHost h;
        h.Begin(0);
        int admitted = 0;
        for (int i = 0; i < 12; i++)
        {
            TestClient c;
            char t[48];
            snprintf(t, sizeof(t), "2001:db8:9:9::%x", 0x1000 + i);
            const NetAddr at = V6(t, 6000);
            if ( Join6(h, c, at, "R" + std::to_string(i)) )
            {
                admitted++;
                h.Feed(at, WithToken(Sys(SYS_MSG_DISCONNECT), c.Tok()));
                h.Drain();
            }
        }
        Check(admitted == ZNDNET_ADMIT_BURST, "IPv6: joins and leaves from 12 addresses of one /64: its burst, then the limit per minute");
    }

    // admissions per /48: joins and leaves from 30 /64s of one /48 hit the /48 bound; another /48 still joins
    {
        TestHost h;
        h.Begin(0);
        int admitted = 0;
        for (int i = 0; i < 30; i++)
        {
            TestClient c;
            char t[48];
            snprintf(t, sizeof(t), "2001:db8:a:%x::1", i);
            const NetAddr at = V6(t, 6000);
            if ( Join6(h, c, at, "S" + std::to_string(i)) )
            {
                admitted++;
                h.Feed(at, WithToken(Sys(SYS_MSG_DISCONNECT), c.Tok()));
                h.Drain();
            }
        }
        Check(admitted == ZNDNET_ADMIT_BURST_48, ("IPv6: 30 /64s of one /48: the /48's burst (" + std::to_string(admitted) + ")").c_str());
        TestClient other;
        Check(Join6(h, other, V6("2001:db8:b:1::1", 6000), "OTHER48"), "IPv6: another /48 still joins");
    }

    // wrong join keys count against the /64 (and the /48) as against an IPv4 address
    {
        TestHost h;
        h.Begin(0, "K3YTEXT8");
        int told = 0;
        for (int i = 0; i < 20; i++)
        {
            TestClient c;
            char t[48];
            snprintf(t, sizeof(t), "2001:db8:c:1::%x", 0x2000 + i);
            Join6(h, c, V6(t, 4000), "GUESS" + std::to_string(i), "GUESS" + std::to_string(i));
            Event *e = c.Events_PeekByType(EVENT_CONNERR);
            told += e && e->value == ERR_CONN_SECRET;
            delete e;
        }
        Check(told == ZNDNET_ADMIT_BURST && h.Users().size() == 0, "IPv6: 20 guesses from one /64: its burst refused, then no answer");
    }

    // the receive filter: unknown senders per /64 and per /48
    {
        TestHost h;
        h.Begin(4);
        uint8_t sysPkt[16] = {PKT_FLAG_SYSTEM, SYS_MSG_HANDSHAKE};
        const uint64_t now = 100000;
        int passed = 0;
        for (int i = 0; i < 1000; i++)
        {
            NetAddr a = V6("2001:db8:d:1::", (uint16_t)(1000 + i));
            a.ip[14] = (uint8_t)(i >> 8);
            a.ip[15] = (uint8_t)i;
            passed += h.RecvFilter(a, sysPkt, sizeof(sysPkt), now) ? 1 : 0;
        }
        Check(passed == ZNDNET_UNKNOWN_BURST, "IPv6: 1000 join packets from 1000 addresses of one /64: only its burst passes");
        passed = 0;
        for (int i = 0; i < 65; i++)
            for (int k = 0; k < 4; k++)
            {
                NetAddr a = V6("2001:db8:e::1", (uint16_t)(2000 + k));
                a.ip[6] = (uint8_t)(i >> 8);
                a.ip[7] = (uint8_t)i;
                passed += h.RecvFilter(a, sysPkt, sizeof(sysPkt), now) ? 1 : 0;
            }
        Check(passed == ZNDNET_UNKNOWN_BURST_48, ("IPv6: 65 /64s of one /48, 4 packets each: the /48's burst passes (" +
                                                  std::to_string(passed) + ")").c_str());
        Check(h.RecvFilter(V6("2001:db8:f::1", 3000), sysPkt, sizeof(sysPkt), now), "IPv6: another /48 still passes");
        Check(h.RecvFilter(Addr(0x0a000099, 3000), sysPkt, sizeof(sysPkt), now), "IPv4 is not held up by the IPv6 flood");
    }

    // home sources: loopback, link-local and unique-local are home; so is the host's own /64; all else is outside
    {
        TestHost h;
        h.Begin(0, "K3YTEXT8");
        h.SetJoinSecretRule(::ZNDNet::ZNDNet::SECRET_OUTSIDE);
        std::vector<uint64_t> own;
        own.push_back(RateKey64(V6("2001:db8:77:1::1", 0)));
        h.SetHomeNets6(own);
        const char *home[] = {"::1", "fe80::5", "fd12:3456:789a:1::5", "2001:db8:77:1::abcd"};
        int in = 0;
        for (const char *t : home)
        {
            TestClient c;
            in += Join6(h, c, V6(t, 4000), "H" + std::to_string(in));
        }
        Check(in == 4, "IPv6 home: loopback, link-local, unique-local and the host's own /64 join without the key");
        const char *outside[] = {"2001:db8:77:2::1", "3fff:1::5", "2001:db8::1"};
        int refused = 0;
        for (const char *t : outside)
        {
            TestClient c;
            const bool ok = Join6(h, c, V6(t, 4000), "OUT");
            Event *e = c.Events_PeekByType(EVENT_CONNERR);
            refused += !ok && e && e->value == ERR_CONN_SECRET;
            delete e;
        }
        Check(refused == 3, "IPv6 outside: another /64 of the same /48, other networks: refused without the key");
        TestClient keyed;
        Check(Join6(h, keyed, V6("3fff:1::6", 4000), "KEYED", "K3YTEXT8"), "IPv6 outside with the key joins");
        h.SetLoopbackOutside(true);
        TestClient lo;
        Check(!Join6(h, lo, V6("::1", 4100), "LOOP"), "test builds' loopback-outside switch: ::1 without the key is refused");
    }
}

// datagram sizes: to an IPv6 peer at most 1232 bytes (1280 - 40 - 8: every IPv6 path carries it; a router never
// splits it), to an IPv4 peer up to 1392 as always. A 90 KB guaranteed message each way arrives whole
static void TestIPv6Size()
{
    TestHost h;
    h.Begin(4);
    TestClient c;
    const NetAddr at = V6("2001:db8:1:5::7", 4000);
    if ( !Join6(h, c, at, "BIG6") )
    {
        Check(false, "setup: an IPv6 guest joins");
        return;
    }
    TestClient c4;
    const NetAddr at4 = Addr(0x0a000123, 4000);
    Check(Join(h, c4, at4, "BIG4"), "setup: an IPv4 guest joins");
    h.Drain();
    c.Drain();
    c4.Drain();
    h.Take(EVENT_USER_ADD);

    std::vector<uint8_t> payload(90000);
    for ( size_t i = 0; i < payload.size(); i++ )
        payload[i] = (uint8_t)(i * 7 + 3);
    h.SendData(h.At(at)->ID, payload.data(), (uint32_t)payload.size(), PKT_FLAG_GARANT);
    h.SendData(h.At(at4)->ID, payload.data(), (uint32_t)payload.size(), PKT_FLAG_GARANT);
    size_t n6 = 0, max6 = 0, n4 = 0, max4 = 0;
    for ( const Out &o : h.Drain() )
    {
        if ( IPCMP(o.to, at) )
        {
            n6++;
            max6 = std::max(max6, o.b.size());
            c.Feed(kHostAddr6, o.b);
        }
        else if ( IPCMP(o.to, at4) )
        {
            n4++;
            max4 = std::max(max4, o.b.size());
            c4.Feed(kHostAddr, o.b);
        }
    }
    Check(n6 > 0 && max6 <= ZNDNET_PKT_MAXSZ6 && max6 == 1232, ("host to an IPv6 guest: every datagram at most 1232 bytes (largest " +
                                                                std::to_string(max6) + ")").c_str());
    Check(n4 > 0 && max4 == ZNDNET_PKT_MAXSZ, ("host to an IPv4 guest: pieces as always, up to 1392 bytes (largest " +
                                               std::to_string(max4) + ")").c_str());
    Check(n6 > n4, "the IPv6 guest gets more, smaller pieces");
    bool whole = false;
    while ( Event *e = c.Events_PeekByType(EVENT_DATA) )
    {
        whole = whole || (e->size == payload.size() && memcmp(((EventData *)e)->data, payload.data(), payload.size()) == 0);
        delete e;
    }
    Check(whole, "the IPv6 guest gets the 90 KB message whole");

    // guest to host over IPv6: the same cap; the host puts the pieces together
    c.SendData(h.GetMyID(), payload.data(), (uint32_t)payload.size(), PKT_FLAG_GARANT);
    size_t maxUp = 0, up = 0;
    for ( const Out &o : c.Drain() )
    {
        up++;
        maxUp = std::max(maxUp, o.b.size());
        h.Feed(at, o.b);
    }
    Check(up > 0 && maxUp <= ZNDNET_PKT_MAXSZ6, "IPv6 guest to host: every datagram at most 1232 bytes (with its token)");
    bool hostWhole = false;
    while ( Event *e = h.Events_PeekByType(EVENT_DATA) )
    {
        hostWhole = hostWhole || e->size == payload.size();
        delete e;
    }
    Check(hostWhole, "the host gets the IPv6 guest's 90 KB message whole");
}

static void SendLifetime()
{
    struct Counted : RefData
    {
        explicit Counted(int &count) : destroyed(count) {}
        ~Counted() override { ++destroyed; }
        void copy(void *, size_t, size_t) override {}
        int &destroyed;
    };
    int destroyed = 0;
    TestHost host;
    NetSession empty;
    host.SrvSessionBroadcast(&empty, new Counted(destroyed), 0);
    Check(destroyed == 1, "a broadcast with no recipients releases its data");

    const NetAddr six = V6("2001:db8::1", 61234);
    TestClient guest;
    guest.Begin(six, "GUEST");
    guest.Drain();
    guest.TryBoth(six, kHostAddr);
    const auto both = guest.Drain();
    Check(both.size() == 2 && SameAddr(both[0].to, six) && SameAddr(both[1].to, kHostAddr) &&
          !both[0].b.empty() && both[0].b == both[1].b, "retry to both addresses keeps both handshakes intact");

    // a join to both addresses that timed out: refused IPv6 sends beside IPv4 ones that left are "no answer"; refused
    // IPv4 sends, or IPv6 alone refused, are the system refusing the game's sends
    {
        TestClient c;
        Check(!c.SendsRefused() && c.SendFailures() == 0, "no send yet: nothing refused");
        c.NoteSendResult(0, six);
        c.NoteSendResult(1, kHostAddr);
        c.NoteSendResult(0, six);
        Check(!c.SendsRefused() && c.SendFailures() == 2, "IPv6 refused, IPv4 sent: no answer, not refused");
        c.NoteSendResult(0, kHostAddr);
        Check(c.SendsRefused() && c.SendFailures() == 3, "an IPv4 send refused as well: refused");
        TestClient only6;
        only6.NoteSendResult(0, six);
        Check(only6.SendsRefused() && !only6.SendRefusalText().empty(), "IPv6 alone, refused: refused, with the system's text");
    }

    TestClient offline;
    Check(!offline.Start("GUEST", kHostAddr), "the test socket cannot open");
    Check(!host.Start("HOSTER", 61234, "session", 4) && !host.SocketOpen(), "a failed bind cannot host");
    Check(offline.Drain().empty(), "no handshake on a failed socket");
}

int main()
{
    SendLifetime();
    // the lines the transport prints are not shown (the checks print to stderr)
    if ( !freopen("/dev/null", "w", stdout) )
        fprintf(stderr, "stdout stays open\n");

    TestPrimitives();
    TestParser();
    TestJoin();
    TestJoinedPackets();
    TestAssembly();
    TestPieceStore();
    TestEvents();
    TestRelay();
    TestRecvFilter();
    TestPreJoinReplies();
    TestGarbage();
    TestRetryBudget();
    TestClientLists();
    TestNames();
    TestJoinLossy();
    TestRepeats();
    TestRepeatRelay();
    TestEarlyPiece();
    TestWelcomeShape();
    TestIPv6();
    TestIPv6Size();

    fprintf(stderr, "znd_transport_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
