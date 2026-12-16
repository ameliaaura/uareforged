// Games on your home network: the sockets (src/lan_find_net.h says what and why; the format and rules: src/lan_find.h).

#include "lan_find_net.h"
#include "invite_code.h"          // WindowsAdapterEligible: the same adapters as the invite's home-network address
#include "netlib/netsecure.h"     // OsRandom: the question's number
#include "netlib/zndNet.h"        // ForeignTap: the hosted game's socket hands the questions here

#include <SDL2/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>
typedef SOCKET Sock;
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)
#include <net/if_dl.h>
#define LANFIND_BSD_LINKS 1
#endif
typedef int Sock;
#endif

namespace LanFindNet
{
namespace
{
void Say(const std::string &s)
{
    printf("[COOP] home network: %s\n", s.c_str());
    fflush(stdout);
}

bool TestLoopback()
{
#ifdef UA_TEST_HOOKS
    const char *v = getenv("UA_TEST_LANFIND_LOOPBACK");
    return v && v[0] == '1';
#else
    return false;
#endif
}

#ifdef _WIN32
bool NetUp()
{
    static bool ok = false;
    if ( !ok )
    {
        WSADATA d;
        ok = WSAStartup(MAKEWORD(2, 2), &d) == 0;   // (counted: the game's own network library has started it too)
    }
    return ok;
}
void CloseFd(intptr_t s) { closesocket((SOCKET)s); }
bool NonBlocking(intptr_t s) { u_long on = 1; return ioctlsocket((SOCKET)s, FIONBIO, &on) == 0; }
int LastError() { return WSAGetLastError(); }
bool WouldBlock(int e) { return e == WSAEWOULDBLOCK; }
#else
bool NetUp() { return true; }
void CloseFd(intptr_t s) { close((int)s); }
bool NonBlocking(intptr_t s) { const int f = fcntl((int)s, F_GETFL, 0); return f >= 0 && fcntl((int)s, F_SETFL, f | O_NONBLOCK) == 0; }
int LastError() { return errno; }
bool WouldBlock(int e) { return e == EWOULDBLOCK || e == EAGAIN || e == EINTR; }
#endif

// ---- the host's side (main thread writes, the transport's receive thread reads; under hostMutex)
struct Host
{
    bool on = false;
    LanFind::Answer shown;
    std::vector<LanFind::Subnet> mine;
    uint32_t mineAt = 0;
    bool mineRead = false;
    LanFind::RateLimit limit;
    uint32_t asked = 0, answered = 0, refused = 0, limited = 0;
};
std::mutex hostMutex;
Host host;

uint32_t NowMs()
{
    return SDL_GetTicks();
}

#if defined(__linux__)
// the link's facts from /sys/class/net/<name> (the same reading as the invite code's, src/net_helper_net.cpp; the rule
// that decides is src/invite_code.h LinuxLinkEligible)
void LinuxFacts(const char *name, InviteCode::LinuxLinkFacts *f)
{
    const std::string base = std::string("/sys/class/net/") + name;
    if ( FILE *t = fopen((base + "/type").c_str(), "r") )
    {
        int v = -1;
        if ( fscanf(t, "%d", &v) == 1 )
            f->linkType = v;
        fclose(t);
    }
    struct stat st;
    f->hasDevice = stat((base + "/device").c_str(), &st) == 0;
    f->isTun = stat((base + "/tun_flags").c_str(), &st) == 0;
    char target[512];
    const ssize_t n = readlink(base.c_str(), target, sizeof(target) - 1);
    if ( n > 0 )
    {
        target[n] = 0;
        f->isVirtual = strstr(target, "/devices/virtual/") != nullptr;
    }
}
#endif
} // namespace

bool HomeSubnets(std::vector<LanFind::Subnet> *out, std::string *why)
{
    out->clear();
    why->clear();
#ifdef _WIN32
    if ( !NetUp() )
    {
        *why = "no network";
        return false;
    }
    ULONG asz = 16384;
    std::vector<char> ab;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for ( int tries = 0; tries < 3 && rc == ERROR_BUFFER_OVERFLOW; tries++ )
    {
        ab.resize(asz);
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
                                  (IP_ADAPTER_ADDRESSES *)ab.data(), &asz);
    }
    if ( rc != NO_ERROR )
    {
        *why = "no adapter list";
        return false;
    }
    for ( IP_ADAPTER_ADDRESSES *a = (IP_ADAPTER_ADDRESSES *)ab.data(); a; a = a->Next )
    {
        MIB_IF_ROW2 row;
        memset(&row, 0, sizeof(row));
        row.InterfaceLuid = a->Luid;
        const bool hardware = GetIfEntry2(&row) == NO_ERROR && row.InterfaceAndOperStatusFlags.HardwareInterface;
        if ( !InviteCode::WindowsAdapterEligible(a->OperStatus == IfOperStatusUp, a->IfType, hardware) )
            continue;
        for ( IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next )
        {
            if ( !u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET || u->OnLinkPrefixLength == 0 || u->OnLinkPrefixLength > 32 )
                continue;
            LanFind::Subnet s;
            s.addr = ntohl(((sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr);
            s.mask = u->OnLinkPrefixLength == 32 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> u->OnLinkPrefixLength);
            LanFind::AddSubnet(out, s);
        }
    }
#else
    ifaddrs *list = nullptr;
    if ( getifaddrs(&list) != 0 )
    {
        *why = "no interface list";
        return false;
    }
    for ( ifaddrs *i = list; i; i = i->ifa_next )
    {
        if ( !i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_netmask || !i->ifa_name )
            continue;
        const unsigned fl = i->ifa_flags;
        // real network hardware only: no loopback, tunnel, VPN, bridge, TAP or virtual machine's adapter
#if defined(__linux__)
        InviteCode::LinuxLinkFacts f;
        f.up = (fl & IFF_UP) != 0;
        f.loopback = (fl & IFF_LOOPBACK) != 0;
        f.pointToPoint = (fl & IFF_POINTOPOINT) != 0;
        f.broadcast = (fl & IFF_BROADCAST) != 0;
        LinuxFacts(i->ifa_name, &f);
        if ( !InviteCode::LinuxLinkEligible(f) )
            continue;
#elif defined(LANFIND_BSD_LINKS)
        LanFind::BsdLink l;
        l.up = (fl & IFF_UP) != 0;
        l.loopback = (fl & IFF_LOOPBACK) != 0;
        l.pointToPoint = (fl & IFF_POINTOPOINT) != 0;
        l.broadcast = (fl & IFF_BROADCAST) != 0;
        l.name = i->ifa_name;
        for ( ifaddrs *k = list; k; k = k->ifa_next )   // the same interface's link-level entry: its type
            if ( k->ifa_addr && k->ifa_addr->sa_family == AF_LINK && k->ifa_name && !strcmp(k->ifa_name, i->ifa_name) )
                l.linkType = ((const sockaddr_dl *)k->ifa_addr)->sdl_type;
        if ( !LanFind::BsdLinkEligible(l) )
            continue;
#else
        if ( !(fl & IFF_UP) || (fl & IFF_LOOPBACK) || (fl & IFF_POINTOPOINT) || !(fl & IFF_BROADCAST) )
            continue;
#endif
        LanFind::Subnet s;
        s.addr = ntohl(((sockaddr_in *)i->ifa_addr)->sin_addr.s_addr);
        s.mask = ntohl(((sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr);
        LanFind::AddSubnet(out, s);   // (each network once, at most kAskMax)
    }
    freeifaddrs(list);
#endif
    if ( out->empty() )
        *why = "no interface with a home-network address";
    return !out->empty();
}

// ---- the host
void HostSet(bool on, const LanFind::Answer &shown)
{
    const uint32_t now = NowMs();
    std::vector<LanFind::Subnet> fresh;
    bool read = false;
    {
        std::lock_guard<std::mutex> g(hostMutex);
        read = on && (!host.mineRead || now - host.mineAt >= 5000);
    }
    std::string why;
    if ( read )
        HomeSubnets(&fresh, &why);   // (outside the lock: the receive thread never waits for the system's list)
    std::lock_guard<std::mutex> g(hostMutex);
    if ( on && !host.on )
    {
        host.asked = host.answered = host.refused = host.limited = 0;
        Say("this hosted game answers questions from the home network (Show to people on this network: On)");
    }
    else if ( !on && host.on )
    {
        char t[160];
        // (answers made: handed to the game's socket to send; whether each left this computer is the transport's)
        snprintf(t, sizeof(t), "no more answers (questions %u, answers made %u, not from the home network %u, rate limited %u)",
                 (unsigned)host.asked, (unsigned)host.answered, (unsigned)host.refused, (unsigned)host.limited);
        Say(t);
    }
    host.on = on;
    host.shown = shown;
    if ( read )
    {
        if ( fresh.size() != host.mine.size() || !host.mineRead )
        {
            char t[96];
            snprintf(t, sizeof(t), "this computer has %d home-network interface(s)%s%s", (int)fresh.size(), fresh.empty() ? ": " : "",
                     fresh.empty() ? why.c_str() : "");
            Say(t);
        }
        host.mine = fresh;
        host.mineAt = now;
        host.mineRead = true;
    }
}

bool HostVisible()
{
    std::lock_guard<std::mutex> g(hostMutex);
    return host.on && (!host.mine.empty() || TestLoopback());
}

void HostCounts(uint32_t *asked, uint32_t *answered, uint32_t *refused, uint32_t *limited)
{
    std::lock_guard<std::mutex> g(hostMutex);
    *asked = host.asked;
    *answered = host.answered;
    *refused = host.refused;
    *limited = host.limited;
}

bool Tap(uint32_t srcIp, uint16_t srcPort, const uint8_t *data, size_t len, uint8_t *answer, size_t *answerLen)
{
    *answerLen = 0;
    if ( !LanFind::Ours(data, len) )
        return false;
    // from here on the datagram is this format's (or a broken copy of it): never passed on to the transport
    LanFind::Kind kind;
    LanFind::Answer q;
    if ( LanFind::Parse(data, len, &kind, &q) != LanFind::RD_OK || kind != LanFind::K_QUESTION || srcPort == 0 )
        return true;
    std::lock_guard<std::mutex> g(hostMutex);
    if ( !host.on )
        return true;
    host.asked++;
    if ( !LanFind::FromHome(srcIp, host.mine, TestLoopback()) )
    {
        host.refused++;
        return true;
    }
    if ( !host.limit.Allow(srcIp, NowMs()) )
    {
        host.limited++;
        return true;
    }
    LanFind::Answer a = host.shown;
    a.number = q.number;
    if ( !LanFind::MakeAnswer(answer, a) )
        return true;
    host.answered++;
    *answerLen = LanFind::kSize;
    return true;
}

void Install()
{
    ZNDNet::ZNDNet::SetForeignTap(&Tap);
}

// ---- the guest
bool Finder::Start(uint32_t myCompat, uint16_t gamePort)
{
    Stop();
    list.Clear();
    compat = myCompat;
    port = gamePort;
    startedAt = NowMs();
    asked = false;
    noInterface = false;
    refusedRounds = 0;
    lastNoInterface = lastRefused = false;
    rounds = answers = dropped = ignored = 0;
    partlySaid = false;
    said = LanFind::LogCounts();
    number = lastNumber = 0;   // (answers to an earlier visit's questions never count)
    mine.clear();
    linkChanged = false;
    testTargets.clear();
    testMode = false;
#ifdef UA_TEST_HOOKS
    if ( const char *t = getenv("UA_TEST_LANFIND_TARGETS") )
    {
        // "127.0.0.1:61631,127.0.0.1:61632": loopback only (anything else is refused, so a test never asks a real network)
        testMode = true;
        std::string s = t;
        size_t at = 0;
        while ( at <= s.size() )
        {
            size_t end = s.find(',', at);
            if ( end == std::string::npos )
                end = s.size();
            const std::string one = s.substr(at, end - at);
            const size_t colon = one.find(':');
            uint32_t ip = 0;
            if ( colon != std::string::npos && InviteCode::ParseIPv4(one.substr(0, colon), &ip) && LanFind::Loopback(ip) )
            {
                const int p = atoi(one.c_str() + colon + 1);
                if ( p > 0 && p < 65536 )
                    testTargets.push_back(std::make_pair(ip, (uint16_t)p));
            }
            at = end + 1;
        }
        char b[96];
        snprintf(b, sizeof(b), "test: asking %d loopback address(es) only, no interface", (int)testTargets.size());
        Say(b);
    }
#endif
    if ( !NetUp() )
        return false;
    const Sock s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#ifdef _WIN32
    if ( s == INVALID_SOCKET )
        return false;
#else
    if ( s < 0 )
        return false;
#endif
    fd = (intptr_t)s;
    int one = 1, ttl = 1;
    // broadcast allowed and a hop limit of one (never past the first router): without either, no search at all
    if ( setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&one, sizeof(one)) != 0 ||
         setsockopt(s, IPPROTO_IP, IP_TTL, (const char *)&ttl, sizeof(ttl)) != 0 )
    {
        Say("the finding socket's options could not be set (broadcast, hop limit one): not searching");
        CloseFd(fd);
        fd = -1;
        return false;
    }
#ifdef SO_NOSIGPIPE
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, (const char *)&one, sizeof(one));   // (best effort: sends never raise SIGPIPE on UDP)
#endif
    sockaddr_in me;
    memset(&me, 0, sizeof(me));
    me.sin_family = AF_INET;
    me.sin_addr.s_addr = htonl(testMode ? 0x7F000001u : INADDR_ANY);   // (a test's socket: loopback only)
    me.sin_port = 0;
    if ( bind(s, (const sockaddr *)&me, sizeof(me)) != 0 || !NonBlocking(fd) )
    {
        Say("the finding socket could not be opened");
        Stop();
        return false;
    }
    Say("looking for co-op games (Join a friend is shown)");
    return true;
}

void Finder::Stop()
{
    if ( fd >= 0 )
    {
        CloseFd(fd);
        SayCounts(0, true);
        char t[128];
        snprintf(t, sizeof(t), "stopped looking (%u rounds, %u answers, %u ignored with the list full, %u other datagrams dropped)",
                 (unsigned)rounds, (unsigned)answers, (unsigned)ignored, (unsigned)dropped);
        Say(t);
    }
    fd = -1;
    list.Clear();   // (a list from an earlier visit is never shown again)
}

void Finder::Ask(uint32_t nowMs)
{
    askedAt = nowMs;
    asked = true;
    rounds++;
    std::string why;
    std::vector<LanFind::Subnet> now;
    if ( !testMode )
        HomeSubnets(&now, &why);
    if ( rounds > 1 && !LanFind::SameSubnets(now, mine) )
        LinkChanged();
    mine = now;
    std::vector<std::pair<uint32_t, uint16_t>> to = testTargets;
    for ( const LanFind::Subnet &s : mine )
        to.push_back(std::make_pair(s.Broadcast(), port));
    noInterface = to.empty();
    if ( to.empty() )
        return;
    lastNumber = number;
    uint32_t n = 0;
    if ( !ZNDNet::Secure::OsRandom(&n, sizeof(n)) || !n )
        n = nowMs ^ 0x5A5A5A5Au;
    number = n;
    if ( lastNumber == 0 )
        lastNumber = number;   // (no earlier round on this network: only this round's answers count)
    uint8_t q[LanFind::kSize];
    LanFind::MakeQuestion(q, number, compat);
    int sent = 0, failed = 0, err = 0;
    for ( const auto &t : to )
    {
        sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(t.first);
        a.sin_port = htons(t.second);
        const int r = (int)sendto((Sock)fd, (const char *)q, (int)sizeof(q), 0, (const sockaddr *)&a, sizeof(a));
        if ( r == (int)sizeof(q) )
            sent++;
        else
        {
            failed++;
            err = LastError();
        }
    }
    refusedRounds = sent == 0 && failed > 0 ? refusedRounds + 1 : 0;
    // (sent and refused are counted apart: a send that worked on one interface never hides one refused on another,
    // said once per search)
    const bool partly = failed && sent && !partlySaid;
    partlySaid = partlySaid || partly;
    if ( rounds == 1 || (failed && refusedRounds == 2) || partly )
    {
        char t[160];
        snprintf(t, sizeof(t), "question round %u: %d interface(s), %d sent, %d refused by the system", (unsigned)rounds, (int)mine.size(), sent,
                 failed);
        Say(failed ? std::string(t) + " (last error " + std::to_string(err) + ")" : std::string(t));
    }
}

bool Finder::Read(uint32_t nowMs)
{
    bool changed = false;
    uint8_t buf[512];
    for ( int i = 0; i < 64; i++ )
    {
        sockaddr_in from;
        memset(&from, 0, sizeof(from));
#ifdef _WIN32
        int fl = sizeof(from);
        const int r = recvfrom((SOCKET)fd, (char *)buf, (int)sizeof(buf), 0, (sockaddr *)&from, &fl);
#else
        socklen_t fl = sizeof(from);
        const int r = (int)recvfrom((int)fd, buf, sizeof(buf), 0, (sockaddr *)&from, &fl);
#endif
        if ( r < 0 )
        {
            if ( !WouldBlock(LastError()) )
                dropped++;   // (Windows: a port that answered "nobody here" to one of the questions)
            break;
        }
        if ( from.sin_family != AF_INET )
        {
            dropped++;
            continue;
        }
        const uint32_t ip = ntohl(from.sin_addr.s_addr);
        const uint16_t p = ntohs(from.sin_port);
        LanFind::Kind kind;
        LanFind::Answer a;
        // only answers to these questions, from this computer's home subnets at the game's port (test builds: the loopback
        // targets given): src/lan_find.h AnswerCounts
        const bool ok = LanFind::Parse(buf, (size_t)r, &kind, &a) == LanFind::RD_OK && kind == LanFind::K_ANSWER &&
                        LanFind::AnswerCounts(ip, p, a, number, lastNumber, port, mine, testMode ? &testTargets : nullptr);
        if ( !ok )
        {
            dropped++;
            continue;
        }
        const size_t before = list.games.size();
        const LanFind::Seen seen = list.Saw(ip, p, a, nowMs);
        answers++;
        // (never a line per game: counted, and said at most once every LogCounts::kSayEveryMs by SayCounts)
        if ( seen == LanFind::SEEN_IGNORED )
        {
            ignored++;   // (the list is full)
            said.ignored++;
            continue;
        }
        if ( seen == LanFind::SEEN_FOLDED )
        {
            said.folded++;
            continue;
        }
        if ( seen == LanFind::SEEN_NEW )
            (list.games.size() > before ? said.fresh : said.replaced)++;
        changed = changed || seen == LanFind::SEEN_NEW || seen == LanFind::SEEN_CHANGED;
    }
    return changed;
}

// one line with what the list did since the last one: counts only (no callsign, mission or address), at most once
// every LogCounts::kSayEveryMs (force: now, when stopping)
void Finder::SayCounts(uint32_t nowMs, bool force)
{
    if ( !said.Due(nowMs, force) )
        return;
    int other = 0;
    for ( const LanFind::Game &g : list.games )
        other += LanFind::CanJoin(g.a, compat) == LanFind::OTHER_VERSION;
    char t[200];
    snprintf(t, sizeof(t), "co-op games: %d listed (%d another version); since the last line %u new, %u replaced, %u folded, %u ignored, %u gone",
             (int)list.games.size(), other, (unsigned)said.fresh, (unsigned)said.replaced, (unsigned)said.folded, (unsigned)said.ignored,
             (unsigned)said.gone);
    Say(t);
    said.Reset();
}

void Finder::LinkChanged()
{
    // another network (or none): the rows and the questions asked on the old one are dropped
    char t[128];
    snprintf(t, sizeof(t), "the network interfaces changed: %d listed game(s) dropped, earlier questions no longer answered",
             (int)list.games.size());
    Say(t);
    list.Clear();
    number = lastNumber = 0;
    linkChanged = true;
}

bool Finder::StillHome(uint32_t ip, uint16_t p)
{
    if ( fd < 0 )
        return false;
    if ( testMode )
    {
        for ( const auto &t : testTargets )
            if ( t.first == ip && t.second == p )
                return true;
        return false;
    }
    std::vector<LanFind::Subnet> now;
    std::string why;
    HomeSubnets(&now, &why);
    if ( !LanFind::SameSubnets(now, mine) )
    {
        mine = now;
        LinkChanged();
        return false;
    }
    return p == port && LanFind::FromHome(ip, mine, false);
}

bool Finder::Frame(uint32_t nowMs)
{
    if ( fd < 0 )
        return false;
    if ( !asked || nowMs - askedAt >= LanFind::kAskEveryMs )
        Ask(nowMs);
    bool changed = Read(nowMs);
    const size_t before = list.games.size();
    if ( list.Age(nowMs) )
    {
        said.gone += (uint32_t)(before - list.games.size());
        changed = true;
    }
    SayCounts(nowMs, false);
    if ( noInterface != lastNoInterface || Refused() != lastRefused || linkChanged )
        changed = true;
    linkChanged = false;
    lastNoInterface = noInterface;
    lastRefused = Refused();
    return changed;
}

}
