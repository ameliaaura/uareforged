// The host answers each peer from the local address that peer's packets came to (src/netlib/udppin.h, udpio.h).
// Part 1: the table (pure). Part 2 (macOS and Linux): real sockets on this machine. A "guest" socket bound to the
// loopback address sends to another local address of this machine; the host must read that address with the packet and
// answer from it (the guest, like the game's, only takes answers from the address it sent to). Without a second local
// address the socket part runs on the loopback address alone and says so. Build (also with -fsanitize=address,undefined):
//   c++ -std=c++14 -Wall -Itests/fake_sdlnet -Isrc tests/udpio_test.cpp src/netlib/udpio.cpp -o udpio_test
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "netlib/udppin.h"
#include "netlib/udpio.h"

#if !defined(_WIN32)
#include <unistd.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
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

static uint32_t Ip(const char *s)   // network order, as SDL_net keeps it
{
    unsigned a, b, c, d;
    if ( sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) != 4 )
        return 0;
    uint32_t v = 0;
    uint8_t *p = (uint8_t *)&v;
    p[0] = (uint8_t)a; p[1] = (uint8_t)b; p[2] = (uint8_t)c; p[3] = (uint8_t)d;
    return v;
}

// the table with IPv4 addresses as SDL_net keeps them (network order in a uint32_t; 0: no local address known)
struct Table4
{
    LocalPins p;
    static NetAddr Peer(uint32_t host, uint16_t port) { return NetAddr::V4Net(host, port); }
    static NetAddr Local(uint32_t l) { return NetAddr::V4Net(l, 0); }
    void Clear() { p.Clear(); }
    void Note(uint32_t host, uint16_t port, uint32_t local, uint64_t now, bool joined) { p.Note(Peer(host, port), Local(local), now, joined); }
    uint32_t Find(uint32_t host, uint16_t port) const { return p.Find(Peer(host, port)).V4NetHost(); }
    void Release(uint32_t host, uint16_t port) { p.Release(Peer(host, port)); }
    size_t Count() const { return p.Count(); }
    static bool Pinnable(uint32_t l) { return LocalPins::Pinnable(Local(l)); }
};

static void TestTable()
{
    Table4 t;
    t.Clear();
    const uint32_t g = Ip("198.51.100.7"), a = Ip("192.0.2.1"), b = Ip("192.0.2.2");

    Check(t.Find(g, 1000) == 0, "empty: the system chooses");
    t.Note(g, 1000, a, 1, false);
    Check(t.Find(g, 1000) == a, "a peer's answers leave from the address its packet came to");
    Check(t.Find(g, 1001) == 0 && t.Find(Ip("198.51.100.8"), 1000) == 0, "another port or address: no pin");
    t.Note(g, 1000, b, 2, false);
    Check(t.Find(g, 1000) == b && t.Count() == 1, "a later packet to another local address moves the pin");

    t.Note(g, 1000, 0, 3, false);
    Check(t.Find(g, 1000) == 0 && t.Count() == 0, "an unknown local address forgets the pin");
    t.Note(g, 1000, Ip("255.255.255.255"), 3, false);
    Check(t.Find(g, 1000) == 0, "the broadcast address is never a source");
    t.Note(g, 1000, Ip("224.0.0.1"), 3, false);
    Check(t.Find(g, 1000) == 0, "a multicast address is never a source");
    t.Note(g, 1000, Ip("239.255.255.250"), 3, false);
    Check(t.Find(g, 1000) == 0, "nor the top of the multicast range");
    Check(Table4::Pinnable(Ip("127.0.0.1")) && Table4::Pinnable(Ip("223.255.255.254")), "loopback and unicast are pinnable");

    // bounded: a flood of joiners never grows the table, and connections' entries are kept over joiners'
    t.Clear();
    for ( uint16_t i = 0; i < 3; i++ )
        t.Note(Ip("198.51.100.1"), 2000 + i, a, 10 + i, true);
    for ( uint32_t i = 0; i < 5000; i++ )
        t.Note(Ip("203.0.113.5"), (uint16_t)(3000 + i), b, 100 + i, false);
    Check(t.Count() == LocalPins::CAP, "5000 joiners: the table stays at its size");
    bool kept = true;
    for ( uint16_t i = 0; i < 3; i++ )
        kept = kept && t.Find(Ip("198.51.100.1"), 2000 + i) == a;
    Check(kept, "the three connections' entries survive the joiners");
    Check(t.Find(Ip("203.0.113.5"), 3000 + 4999) == b, "the newest joiner has its entry");
    Check(t.Find(Ip("203.0.113.5"), 3000) == 0, "the oldest joiner gave way");

    // a joiner's later packet does not demote a connection; a released connection gives way again
    t.Note(Ip("198.51.100.1"), 2000, b, 9000, false);
    Check(t.Find(Ip("198.51.100.1"), 2000) == b, "a connection's entry follows its packets");
    t.Release(Ip("198.51.100.1"), 2001);
    for ( uint32_t i = 0; i < 200; i++ )
        t.Note(Ip("203.0.113.6"), (uint16_t)(5000 + i), b, 10000 + i, false);
    Check(t.Find(Ip("198.51.100.1"), 2001) == 0, "a connection that left gives way to joiners");
    Check(t.Find(Ip("198.51.100.1"), 2000) == b && t.Find(Ip("198.51.100.1"), 2002) == a, "the others stay");

    // every entry joined: the oldest gives way (still bounded)
    t.Clear();
    for ( uint32_t i = 0; i < LocalPins::CAP + 10; i++ )
        t.Note(Ip("198.51.100.2"), (uint16_t)(100 + i), a, i, true);
    Check(t.Count() == LocalPins::CAP && t.Find(Ip("198.51.100.2"), 100) == 0 && t.Find(Ip("198.51.100.2"), 100 + LocalPins::CAP + 9) == a,
          "all joined: the oldest gives way, the size holds");
}

static NetAddr A6(const char *t, uint16_t port = 0, uint32_t scope = 0)
{
    NetAddr a;
    a.family = 6;
    Parse6(t, strlen(t), a.ip);
    a.SetPort(port);
    a.scope = scope;
    return a;
}

// IPv6 in the same table: the local address with its interface; a temporary and a stable address of one host
static void TestTable6()
{
    LocalPins t;
    t.Clear();
    const NetAddr g = A6("2001:db8:aa::7", 5000), tmp = A6("2001:db8:1:2:a1b2:c3d4:e5f6:1", 0, 4), stable = A6("2001:db8:1:2::1", 0, 4);
    Check(!t.Find(g).Valid(), "IPv6: empty: the system chooses");
    t.Note(g, tmp, 1, false);
    const NetAddr f = t.Find(g);
    Check(f.Is6() && memcmp(f.ip, tmp.ip, 16) == 0 && f.scope == 4, "IPv6: the answer leaves from the address the packet came to, on its interface");
    t.Note(g, stable, 2, false);
    Check(memcmp(t.Find(g).ip, stable.ip, 16) == 0 && t.Count() == 1, "IPv6: a later packet to the other address moves the pin");
    Check(!t.Find(A6("2001:db8:aa::7", 5001)).Valid() && !t.Find(A6("2001:db8:aa::8", 5000)).Valid(), "IPv6: another port or address: no pin");
    t.Note(g, A6("ff02::1", 0, 4), 3, false);
    Check(!t.Find(g).Valid(), "IPv6: a multicast address is never a source");
    t.Note(g, A6("::", 0, 4), 3, false);
    Check(!t.Find(g).Valid(), "IPv6: nor the unspecified address");
    t.Note(g, NetAddr::V4(0xc0000201u, 0), 3, false);
    Check(!t.Find(g).Valid(), "an IPv4 local address never pins an IPv6 peer");
    t.Note(NetAddr::V4(0xc6336407u, 5000), tmp, 3, false);
    Check(!t.Find(NetAddr::V4(0xc6336407u, 5000)).Valid(), "nor an IPv6 one an IPv4 peer");
    // bounded as for IPv4
    t.Clear();
    for ( uint32_t i = 0; i < 5000; i++ )
    {
        NetAddr p = A6("2001:db8:bb::", (uint16_t)(1000 + (i & 0xfff)));
        p.ip[14] = (uint8_t)(i >> 8);
        p.ip[15] = (uint8_t)i;
        t.Note(p, tmp, i, false);
    }
    Check(t.Count() == LocalPins::CAP, "IPv6: 5000 joiners from one /64: the table stays at its size");
}

#if !defined(_WIN32)

static int Udp(uint32_t bindIp, uint16_t *portNet)
{
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if ( s < 0 )
        return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    memcpy(&a.sin_addr, &bindIp, 4);
    if ( bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 )
    {
        close(s);
        return -1;
    }
    socklen_t l = sizeof(a);
    getsockname(s, (struct sockaddr *)&a, &l);
    if ( portNet )
        *portNet = a.sin_port;
    struct timeval tv = {2, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return s;
}

static bool SendTo(int s, uint32_t ip, uint16_t portNet, const char *msg)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    memcpy(&a.sin_addr, &ip, 4);
    a.sin_port = portNet;
    return sendto(s, msg, strlen(msg), 0, (struct sockaddr *)&a, sizeof(a)) == (ssize_t)strlen(msg);
}

// the answer the guest gets, and the address it came from
static std::string RecvFrom(int s, uint32_t *fromIp)
{
    char buf[256];
    struct sockaddr_in a;
    socklen_t l = sizeof(a);
    const ssize_t n = recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr *)&a, &l);
    if ( n < 0 )
        return std::string();
    memcpy(fromIp, &a.sin_addr, 4);
    return std::string(buf, (size_t)n);
}

static std::string Str(uint32_t ip)
{
    char b[32];
    const uint8_t *p = (const uint8_t *)&ip;
    snprintf(b, sizeof(b), "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
    return b;
}

// the host waits a moment for what was sent to it (RecvV never blocks)
static int Wait(UdpIo &io, UDPpacket **slots, uint32_t *local)
{
    for ( int i = 0; i < 200; i++ )
    {
        const int n = io.RecvV(slots, local);
        if ( n != 0 )
            return n;
        usleep(5000);
    }
    return 0;
}

static uint32_t SecondAddress()
{
    struct ifaddrs *all = nullptr;
    uint32_t found = 0;
    if ( getifaddrs(&all) != 0 )
        return 0;
    for ( struct ifaddrs *i = all; i && !found; i = i->ifa_next )
    {
        if ( !i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK) )
            continue;
        uint32_t v;
        memcpy(&v, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, 4);
        if ( ((const uint8_t *)&v)[0] != 127 )
            found = v;
    }
    freeifaddrs(all);
    return found;
}

static void TestSockets()
{
    uint16_t hp = 0;
    const int h = Udp(0, &hp);
    Check(h >= 0, "host socket opens");
    if ( h < 0 )
        return;

    UdpIo io;
    Check(!io.AttachHandle(h, (uint16_t)(hp ^ 0x0101)), "a handle bound to another port is not taken");
    int tcp = socket(AF_INET, SOCK_STREAM, 0);
    if ( tcp >= 0 )
    {
        struct sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        bind(tcp, (struct sockaddr *)&a, sizeof(a));
        socklen_t l = sizeof(a);
        getsockname(tcp, (struct sockaddr *)&a, &l);
        Check(!io.AttachHandle(tcp, a.sin_port), "a stream socket is not taken");
        close(tcp);
    }
    Check(io.AttachHandle(h, hp) && io.Attached(), "the host's datagram socket is taken");

    std::vector<uint8_t> b0(512), b1(512);
    UDPpacket p0, p1;
    memset(&p0, 0, sizeof(p0));
    memset(&p1, 0, sizeof(p1));
    p0.data = b0.data(); p0.maxlen = 512;
    p1.data = b1.data(); p1.maxlen = 512;
    UDPpacket *slots[3] = {&p0, &p1, nullptr};
    uint32_t local[2] = {0, 0};
    Check(io.RecvV(slots, local) == 0, "nothing waiting: RecvV returns at once with none");

    const uint32_t lo = Ip("127.0.0.1");
    uint16_t gp = 0;
    const int g = Udp(lo, &gp);
    Check(g >= 0, "guest socket on the loopback address opens");
    if ( g < 0 )
        return;

    // loopback to loopback (every machine): the address is read, the answer comes from it
    Check(SendTo(g, lo, hp, "hello"), "guest sends to the loopback address");
    Check(Wait(io, slots, local) == 1 && p0.len == 5 && memcmp(p0.data, "hello", 5) == 0, "host reads the datagram");
    Check(p0.address.host == lo && p0.address.port == gp && p0.channel == -1, "with its sender's address and port");
    Check(local[0] == lo, "and the local address it came to (loopback)");
    p0.len = 2;
    memcpy(p0.data, "ok", 2);
    Check(io.Send(&p0, local[0]) == 1, "host answers from that address");
    uint32_t from = 0;
    Check(RecvFrom(g, &from) == "ok" && from == lo, "guest gets the answer from the loopback address");

    // several waiting: as many as there are slots, the rest at the next call
    for ( const char *m : {"a1", "a2", "a3"} )
        SendTo(g, lo, hp, m);
    usleep(50000);
    const int first = io.RecvV(slots, local);
    const int second = Wait(io, slots, local);
    Check(first == 2 && second == 1, "three waiting, two slots: two, then one (" + std::to_string(first) + ", " + std::to_string(second) + ")");

    // a source the system refuses (not an address of this machine): sent once more without it, still delivered
    p0.address.host = lo;
    p0.address.port = gp;
    p0.len = 3;
    memcpy(p0.data, "bad", 3);
    Check(io.Send(&p0, Ip("203.0.113.9")) == 1, "a refused source address: sent anyway, the system choosing");
    Check(RecvFrom(g, &from) == "bad", "and it arrives");

    const uint32_t x = SecondAddress();
    if ( !x )
    {
        printf("udpio_test: this machine has no address besides loopback; the two-address part is skipped\n");
    }
    else
    {
        // the case this is for: the guest sends to another of this machine's addresses
        Check(SendTo(g, x, hp, "join"), "guest (loopback) sends to " + Str(x));
        Check(Wait(io, slots, local) == 1 && local[0] == x, "host reads the address it came to: " + Str(local[0]));
        p0.len = 4;
        memcpy(p0.data, "plain", 4);
        io.Send(&p0, 0);
        uint32_t plainFrom = 0;
        const std::string plain = RecvFrom(g, &plainFrom);
        printf("udpio_test: an answer left to the system comes from %s (the guest sent to %s)\n", Str(plainFrom).c_str(), Str(x).c_str());
        p0.len = 4;
        memcpy(p0.data, "pin!", 4);
        Check(io.Send(&p0, local[0]) == 1, "host answers from " + Str(x));
        Check(RecvFrom(g, &from) == "pin!" && from == x, "guest gets the answer from the address it sent to: " + Str(from));
        if ( plainFrom != x )
            printf("udpio_test: shown here: without the pin the guest would have dropped the answer\n");
    }
    close(g);
    io.Detach();
    close(h);
}
#endif

#if !defined(_WIN32)
// the IPv6 socket on this machine's loopback address ::1 (and on another IPv6 address of it, when it has one): each
// packet's local address and interface are read, the answer leaves from it; a source the system refuses is sent
// without it. A machine without IPv6 skips this part and says so
static int Udp6(const NetAddr &bindTo, uint16_t *port)
{
    const int s = socket(AF_INET6, SOCK_DGRAM, 0);
    if ( s < 0 )
        return -1;
    int on = 1;
    setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on));
    struct sockaddr_in6 a;
    memset(&a, 0, sizeof(a));
    a.sin6_family = AF_INET6;
    memcpy(&a.sin6_addr, bindTo.ip, 16);
    a.sin6_scope_id = bindTo.scope;
    if ( bind(s, (struct sockaddr *)&a, sizeof(a)) != 0 )
    {
        close(s);
        return -1;
    }
    socklen_t l = sizeof(a);
    getsockname(s, (struct sockaddr *)&a, &l);
    *port = ntohs(a.sin6_port);
    struct timeval tv = {2, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    return s;
}

static bool SendTo6(int s, const NetAddr &to, const char *msg)
{
    struct sockaddr_in6 a;
    memset(&a, 0, sizeof(a));
    a.sin6_family = AF_INET6;
    memcpy(&a.sin6_addr, to.ip, 16);
    a.sin6_port = to.port;
    a.sin6_scope_id = to.scope;
    return sendto(s, msg, strlen(msg), 0, (struct sockaddr *)&a, sizeof(a)) == (ssize_t)strlen(msg);
}

static std::string RecvFrom6(int s, NetAddr *from)
{
    char buf[256];
    struct sockaddr_in6 a;
    socklen_t l = sizeof(a);
    const ssize_t n = recvfrom(s, buf, sizeof(buf), 0, (struct sockaddr *)&a, &l);
    if ( n < 0 )
        return std::string();
    *from = NetAddr::V6((const uint8_t *)&a.sin6_addr, 0, a.sin6_scope_id);
    from->port = a.sin6_port;
    return std::string(buf, (size_t)n);
}

static int Wait6(UdpIo6 &io, UDPpacket **slots, NetAddr *from, NetAddr *local)
{
    for ( int i = 0; i < 200; i++ )
    {
        const int n = io.RecvV(slots, from, local);
        if ( n != 0 )
            return n;
        usleep(5000);
    }
    return 0;
}

// this machine's other IPv6 addresses to send to from ::1, best first: UA_TEST_IPV6_SECOND (an address the test
// set-up added, e.g. a unique-local alias on the loopback interface of a Linux runner), every global or unique-local
// address, then the link-local address of the loopback interface (macOS always has fe80::1%lo0)
static std::vector<NetAddr> OtherAddresses6()
{
    std::vector<NetAddr> out;
    if ( const char *v = getenv("UA_TEST_IPV6_SECOND") )
    {
        struct in6_addr a;
        if ( inet_pton(AF_INET6, v, &a) == 1 )
            out.push_back(NetAddr::V6((const uint8_t *)&a, 0, 0));
    }
    std::vector<NetAddr> linkLocal;
    struct ifaddrs *all = nullptr;
    if ( getifaddrs(&all) != 0 )
        return out;
    for ( struct ifaddrs *i = all; i; i = i->ifa_next )
    {
        if ( !i->ifa_addr || i->ifa_addr->sa_family != AF_INET6 || !(i->ifa_flags & IFF_UP) )
            continue;
        const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)i->ifa_addr;
        const uint8_t *b = (const uint8_t *)&a->sin6_addr;
        if ( Addr6::Loopback(b) )
            continue;
        if ( Addr6::LinkLocal(b) )
        {
            if ( i->ifa_flags & IFF_LOOPBACK )
                linkLocal.push_back(NetAddr::V6(b, 0, a->sin6_scope_id ? a->sin6_scope_id : if_nametoindex(i->ifa_name)));
            continue;
        }
        if ( Addr6::Global(b) || Addr6::UniqueLocal(b) )
            out.push_back(NetAddr::V6(b, 0, 0));
    }
    freeifaddrs(all);
    out.insert(out.end(), linkLocal.begin(), linkLocal.end());
    return out;
}

static void TestSockets6()
{
    const NetAddr lo = A6("::1");
    UdpIo6 io;
    if ( !io.Open(0) )
    {
        printf("udpio_test: no IPv6 socket on this machine: the IPv6 part is skipped\n");
        return;
    }
    Check(io.Opened() && io.Port() != 0, "IPv6: the host's socket opens on a free port");
    uint16_t gp = 0;
    const int g = Udp6(lo, &gp);
    if ( g < 0 )
    {
        printf("udpio_test: ::1 cannot be bound here: the IPv6 socket part is skipped\n");
        return;
    }
    std::vector<uint8_t> b0(512), b1(512);
    UDPpacket p0, p1;
    memset(&p0, 0, sizeof(p0));
    memset(&p1, 0, sizeof(p1));
    p0.data = b0.data(); p0.maxlen = 512;
    p1.data = b1.data(); p1.maxlen = 512;
    UDPpacket *slots[3] = {&p0, &p1, nullptr};
    NetAddr from[2], local[2];
    Check(io.RecvV(slots, from, local) == 0, "IPv6: nothing waiting: none, at once");

    NetAddr hostAt = lo;
    hostAt.SetPort(io.Port());
    Check(SendTo6(g, hostAt, "hello6"), "IPv6: the guest sends to [::1]");
    Check(Wait6(io, slots, from, local) == 1 && p0.len == 6 && memcmp(p0.data, "hello6", 6) == 0, "IPv6: the host reads it");
    Check(from[0].Is6() && Addr6::Loopback(from[0].ip) && from[0].Port() == gp, "IPv6: with its sender's address and port");
    Check(local[0].Is6() && Addr6::Loopback(local[0].ip) && local[0].scope != 0, "IPv6: and the local address and interface it came to");
    p0.len = 3;
    memcpy(p0.data, "ok6", 3);
    Check(io.Send(&p0, from[0], local[0]) == 1, "IPv6: the host answers from that address");
    NetAddr got;
    Check(RecvFrom6(g, &got) == "ok6" && Addr6::Loopback(got.ip) && got.Port() == io.Port(), "IPv6: the guest gets it from [::1] and the host's port");

    // a source the system refuses (not this machine's): sent once more without it, still delivered
    NetAddr bad = A6("2001:db8::9", 0, local[0].scope);
    p0.len = 4;
    memcpy(p0.data, "bad6", 4);
    Check(io.Send(&p0, from[0], bad) == 1 && RecvFrom6(g, &got) == "bad6", "IPv6: a refused source address: sent anyway, the system choosing");
    Check(io.Send(&p0, NetAddr::V4(0x7f000001u, gp), NetAddr()) == 0, "IPv6 socket: an IPv4 destination is never sent");

    // the pinned answer: the guest sends from ::1 to another address of this machine; the system's own choice of a
    // source towards ::1 is ::1, so only a pinned answer leaves from the address the guest sent to. Each candidate is
    // tried until one carries a packet; UA_TEST_IPV6_REQUIRED=1 makes "none" a failure instead of a skip
    bool pinned = false;
    std::string tried;
    for ( const NetAddr &x : OtherAddresses6() )
    {
        if ( pinned )
            break;
        NetAddr to = x;
        to.SetPort(io.Port());
        tried += " " + LogHost(x);
        if ( !SendTo6(g, to, "join6") || Wait6(io, slots, from, local) != 1 )
            continue;   // (a tunnel's address, or one the system will not reach from ::1)
        pinned = true;
        printf("udpio_test: the two-address IPv6 part uses %s\n", LogHost(x).c_str());
        Check(local[0].Is6() && memcmp(local[0].ip, x.ip, 16) == 0, "IPv6: the host reads the other address it came to: " + LogHost(local[0]));
        p0.len = 4;
        memcpy(p0.data, "pin6", 4);
        Check(io.Send(&p0, from[0], local[0]) == 1 && RecvFrom6(g, &got) == "pin6" && memcmp(got.ip, x.ip, 16) == 0,
              "IPv6: the guest gets the answer from the address it sent to (pinned): " + LogHost(got));
        // the same answer without the pin leaves from the system's choice (::1): the check above is the pin's
        p0.len = 5;
        memcpy(p0.data, "free6", 5);
        Check(io.Send(&p0, from[0], NetAddr()) == 1 && RecvFrom6(g, &got) == "free6" && memcmp(got.ip, x.ip, 16) != 0,
              "IPv6: unpinned, the answer would come from another address (" + LogHost(got) + "): the test sees the pin");
    }
    if ( !pinned )
    {
        const bool required = getenv("UA_TEST_IPV6_REQUIRED") && getenv("UA_TEST_IPV6_REQUIRED")[0] == '1';
        printf("udpio_test: no other IPv6 address of this machine carried a packet from ::1 (tried:%s): the two-address "
               "IPv6 part is %s\n", tried.empty() ? " none" : tried.c_str(), required ? "REQUIRED and fails" : "skipped");
        Check(!required, "IPv6: the pinned answer was tested (UA_TEST_IPV6_REQUIRED)");
    }
    close(g);
    io.Close();
    Check(!io.Opened() && io.Port() == 0, "IPv6: closed");
}
#endif

int main()
{
    TestTable();
    TestTable6();
#if !defined(_WIN32)
    TestSockets();
    TestSockets6();
#endif
    printf("udpio_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
