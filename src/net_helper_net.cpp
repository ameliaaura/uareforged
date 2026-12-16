// 2026-12-06: the co-op host's router helper, its socket transport (src/net_helper_net.h). Non-blocking sockets, every
// wait at most 50 ms between checks of the absolute deadline and of the cancel request, so a router that sends a byte
// every few seconds still meets the deadline. No SIGPIPE: SO_NOSIGPIPE on macOS, MSG_NOSIGNAL on Linux (Windows has
// none). Only numeric addresses; the HTTP exchange refuses any address that is not the home link's gateway.

#ifdef UA_UPNP   // (built with the router helper only: src/CMakeLists.txt)

#include "net_helper_net.h"
#include "invite_code.h"

#include <chrono>
#include <cstring>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>
typedef SOCKET Sock;
#define UA_BAD_SOCK INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <net/route.h>
#include <sys/sysctl.h>
#endif
typedef int Sock;
#define UA_BAD_SOCK (-1)
#endif

namespace NetHelp
{
const char *NetResultName(NetResult r)
{
    switch ( r )
    {
    case NR_OK: return "ok";
    case NR_TIMEOUT: return "deadline passed";
    case NR_TOO_BIG: return "reply too big";
    case NR_CUT: return "reply cut off or not HTTP";
    case NR_CONNECT: return "no connection";
    case NR_CANCELLED: return "given up";
    case NR_REFUSED_ADDR: return "address not the gateway's: nothing sent";
    case NR_BIND: return "not pinned to the home interface: nothing sent";
    }
    return "?";
}

namespace
{
#ifdef _WIN32
bool NetInit()
{
    static bool ok = false;
    if ( !ok )
    {
        WSADATA d;
        ok = WSAStartup(MAKEWORD(2, 2), &d) == 0;   // (counted: the game's own network library has started it too)
    }
    return ok;
}
void CloseSock(Sock s) { closesocket(s); }
bool WouldBlock() { const int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY; }
bool SetNonBlocking(Sock s) { u_long on = 1; return ioctlsocket(s, FIONBIO, &on) == 0; }
const int kSendFlags = 0;
#else
bool NetInit() { return true; }
void CloseSock(Sock s) { close(s); }
bool WouldBlock() { return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS || errno == EINTR; }
bool SetNonBlocking(Sock s) { const int f = fcntl(s, F_GETFL, 0); return f >= 0 && fcntl(s, F_SETFL, f | O_NONBLOCK) == 0; }
#ifdef MSG_NOSIGNAL
const int kSendFlags = MSG_NOSIGNAL;
#else
const int kSendFlags = 0;
#endif
#endif

// a socket of this transport: non-blocking, never a SIGPIPE
Sock NewSocket(int type)
{
    if ( !NetInit() )
        return UA_BAD_SOCK;
    Sock s = socket(AF_INET, type, 0);
    if ( s == UA_BAD_SOCK )
        return s;
#ifdef SO_NOSIGPIPE
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, (const char *)&one, sizeof(one));
#endif
    if ( !SetNonBlocking(s) )
    {
        CloseSock(s);
        return UA_BAD_SOCK;
    }
    return s;
}

struct Closer
{
    Sock s;
    ~Closer() { if ( s != UA_BAD_SOCK ) CloseSock(s); }
};

uint32_t Now()
{
    return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// wait until the socket can be read / written, at most 50 ms; NR_OK: ready or the slice passed (check again)
// 1 = ready, 0 = not yet, -1 = error
int WaitSlice(Sock s, bool write, uint32_t deadlineMs)
{
    const int32_t left = (int32_t)(deadlineMs - Now());
    const int ms = left < 0 ? 0 : left > 50 ? 50 : left;
#ifdef _WIN32
    fd_set set, err;
    FD_ZERO(&set);
    FD_ZERO(&err);
    FD_SET(s, &set);
    FD_SET(s, &err);
    timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = ms * 1000;
    const int r = select(0, write ? nullptr : &set, write ? &set : nullptr, &err, &tv);
    if ( r < 0 )
        return -1;
    if ( FD_ISSET(s, &err) )
        return -1;
    return FD_ISSET(s, &set) ? 1 : 0;
#else
    pollfd p;
    p.fd = s;
    p.events = write ? POLLOUT : POLLIN;
    p.revents = 0;
    const int r = poll(&p, 1, ms);
    if ( r < 0 )
        return errno == EINTR ? 0 : -1;
    if ( r == 0 )
        return 0;
    return (p.revents & (POLLERR | POLLNVAL)) && !(p.revents & (POLLIN | POLLOUT)) ? -1 : 1;
#endif
}

sockaddr_in Addr(uint32_t ip, uint16_t port)
{
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(ip);
    return a;
}

// Every socket of this transport is pinned to the home link before it sends anything; any step that fails ends the
// exchange with NR_BIND (nothing sent):
//   1. the route to the gateway goes out of this link: a UDP socket connected to the gateway (a connect sends nothing)
//      picks this link's own address; on Windows the best route to the gateway is also direct, on this interface;
//   2. bound to this link's own address;
//   3. pinned to the interface: macOS IP_BOUND_IF; Linux SO_BINDTODEVICE (allowed without privileges since Linux 5.7;
//      an older kernel refuses it: then the address binding and SO_DONTROUTE below are what holds it); Windows
//      IP_UNICAST_IF;
//   4. SO_DONTROUTE where the system has it: never through any gateway, the router must be directly on the link.
NetResult Confine(Sock s, const Link &link)
{
    if ( !link.ifindex || !link.local || !link.gateway )
        return NR_BIND;
    {
        Sock probe = socket(AF_INET, SOCK_DGRAM, 0);
        if ( probe == UA_BAD_SOCK )
            return NR_BIND;
        const sockaddr_in to = Addr(link.gateway, 1900);
        sockaddr_in me;
        socklen_t ml = sizeof(me);
        const bool ok = connect(probe, (const sockaddr *)&to, sizeof(to)) == 0 && getsockname(probe, (sockaddr *)&me, &ml) == 0 &&
                        ntohl(me.sin_addr.s_addr) == link.local;
        CloseSock(probe);
        if ( !ok )
            return NR_BIND;
    }
#ifdef _WIN32
    MIB_IPFORWARDROW route;
    if ( GetBestRoute(htonl(link.gateway), htonl(link.local), &route) != NO_ERROR || route.dwForwardIfIndex != link.ifindex ||
         !(route.dwForwardType == 3 /* MIB_IPROUTE_TYPE_DIRECT */ || route.dwForwardNextHop == htonl(link.gateway)) )
        return NR_BIND;
#endif
    const sockaddr_in me = Addr(link.local, 0);
    if ( bind(s, (const sockaddr *)&me, sizeof(me)) != 0 )
        return NR_BIND;
#if defined(__APPLE__)
    const unsigned int idx = link.ifindex;
    if ( setsockopt(s, IPPROTO_IP, IP_BOUND_IF, &idx, sizeof(idx)) != 0 )
        return NR_BIND;
#elif defined(__linux__)
    if ( setsockopt(s, SOL_SOCKET, SO_BINDTODEVICE, link.iface.c_str(), (socklen_t)link.iface.size() + 1) != 0 )
    {
        if ( errno != EPERM )
            return NR_BIND;
        static bool said = false;   // (an older kernel without the privilege: the address binding and SO_DONTROUTE hold it)
        if ( !said )
        {
            said = true;
            printf("[UPNP] this system does not let a game pin a socket to an interface: bound to the address, never routed\n");
            fflush(stdout);
        }
    }
#elif defined(_WIN32)
    const DWORD idx = htonl(link.ifindex);   // (IPv4: the index in network order)
    if ( setsockopt(s, IPPROTO_IP, IP_UNICAST_IF, (const char *)&idx, sizeof(idx)) != 0 )
        return NR_BIND;
#endif
#if defined(SO_DONTROUTE) && !defined(_WIN32)
    int one = 1;
    if ( setsockopt(s, SOL_SOCKET, SO_DONTROUTE, (const char *)&one, sizeof(one)) != 0 )
        return NR_BIND;
#endif
    return NR_OK;
}

#if defined(__linux__)
bool FindLink(Link *out, std::string *why)
{
    FILE *f = fopen("/proc/net/route", "r");
    if ( !f )
    {
        *why = "no routing table";
        return false;
    }
    char line[512];
    std::string bestIface;
    uint32_t bestGw = 0;
    unsigned long bestMetric = ~0ul;
    bool first = true;
    while ( fgets(line, sizeof(line), f) )
    {
        if ( first )
        {
            first = false;   // the heading
            continue;
        }
        char iface[64];
        unsigned long dst, gw, flags, refcnt, use, metric, mask;
        if ( sscanf(line, "%63s %lx %lx %lx %lu %lu %lu %lx", iface, &dst, &gw, &flags, &refcnt, &use, &metric, &mask) != 8 )
            continue;
        // the default route: destination and mask 0, up, through a gateway
        if ( dst != 0 || mask != 0 || !(flags & 0x1) || !(flags & 0x2) || gw == 0 )
            continue;
        if ( metric < bestMetric )
        {
            bestMetric = metric;
            bestIface = iface;
            bestGw = ntohl((uint32_t)gw);   // (the table holds it in network order)
        }
    }
    fclose(f);
    if ( bestIface.empty() )
    {
        *why = "no default route through a gateway";
        return false;
    }
    out->gateway = bestGw;
    out->iface = bestIface;
    out->ifindex = if_nametoindex(bestIface.c_str());
    return true;
}
#elif defined(__APPLE__)
#define UA_RT_ROUNDUP(a) ((a) > 0 ? (1 + (((a) - 1) | (sizeof(uint32_t) - 1))) : sizeof(uint32_t))
bool FindLink(Link *out, std::string *why)
{
    int mib[6] = {CTL_NET, PF_ROUTE, 0, AF_INET, NET_RT_FLAGS, RTF_GATEWAY};
    size_t len = 0;
    if ( sysctl(mib, 6, nullptr, &len, nullptr, 0) != 0 || len == 0 || len > (8u << 20) )
    {
        *why = "no routing table";
        return false;
    }
    std::vector<char> buf(len + 4096);
    len = buf.size();
    if ( sysctl(mib, 6, buf.data(), &len, nullptr, 0) != 0 )
    {
        *why = "no routing table";
        return false;
    }
    for ( size_t at = 0; at + sizeof(rt_msghdr) <= len; )
    {
        const rt_msghdr *rtm = (const rt_msghdr *)(buf.data() + at);
        if ( rtm->rtm_msglen == 0 || at + rtm->rtm_msglen > len )
            break;
        at += rtm->rtm_msglen;
        // the primary default route (not one scoped to an interface), up, through a gateway
        if ( rtm->rtm_version != RTM_VERSION || !(rtm->rtm_flags & RTF_UP) || !(rtm->rtm_flags & RTF_GATEWAY) || (rtm->rtm_flags & RTF_IFSCOPE) )
            continue;
        const char *p = (const char *)(rtm + 1), *end = (const char *)rtm + rtm->rtm_msglen;
        const sockaddr *sa[RTAX_MAX] = {nullptr};
        for ( int i = 0; i < RTAX_MAX && p < end; i++ )
        {
            if ( !(rtm->rtm_addrs & (1 << i)) )
                continue;
            const sockaddr *s = (const sockaddr *)p;
            sa[i] = s;
            p += UA_RT_ROUNDUP(s->sa_len);
        }
        if ( !sa[RTAX_DST] || sa[RTAX_DST]->sa_family != AF_INET || !sa[RTAX_GATEWAY] || sa[RTAX_GATEWAY]->sa_family != AF_INET )
            continue;
        if ( ((const sockaddr_in *)sa[RTAX_DST])->sin_addr.s_addr != 0 )
            continue;
        if ( sa[RTAX_NETMASK] && sa[RTAX_NETMASK]->sa_len >= 8 && ((const sockaddr_in *)sa[RTAX_NETMASK])->sin_addr.s_addr != 0 )
            continue;
        char name[IF_NAMESIZE + 1] = "";
        if ( !if_indextoname(rtm->rtm_index, name) )
            continue;
        out->gateway = ntohl(((const sockaddr_in *)sa[RTAX_GATEWAY])->sin_addr.s_addr);
        out->iface = name;
        out->ifindex = rtm->rtm_index;
        return true;
    }
    *why = "no default route through a gateway";
    return false;
}
#endif

#ifndef _WIN32
// the interface's own address and mask; only a plain broadcast network (not a tunnel, not loopback)
bool FindAddress(Link *l, std::string *why)
{
    ifaddrs *list = nullptr;
    if ( getifaddrs(&list) != 0 )
    {
        *why = "no interface list";
        return false;
    }
    bool found = false;
    for ( ifaddrs *i = list; i; i = i->ifa_next )
    {
        if ( !i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_netmask || l->iface != i->ifa_name )
            continue;
        if ( !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK) || (i->ifa_flags & IFF_POINTOPOINT) || !(i->ifa_flags & IFF_BROADCAST) )
        {
            *why = "the default route goes out of a tunnel or point-to-point interface (a VPN?)";
            continue;
        }
        const uint32_t a = ntohl(((sockaddr_in *)i->ifa_addr)->sin_addr.s_addr);
        const uint32_t m = ntohl(((sockaddr_in *)i->ifa_netmask)->sin_addr.s_addr);
        if ( (a & m) != (l->gateway & m) )
            continue;
        l->local = a;
        l->mask = m;
        found = true;
        break;
    }
    freeifaddrs(list);
    if ( !found && why->empty() )
        *why = "no address of the default route's interface on the gateway's network";
    return found;
}
#endif
} // namespace

bool SocketTransport::InterfaceOf(uint32_t local, Link *l)
{
#ifdef _WIN32
    if ( !NetInit() )
        return false;
    DWORD idx = 0;
    if ( GetBestInterface(htonl(local), &idx) != NO_ERROR )
        return false;
    l->ifindex = idx;
    char name[32];
    snprintf(name, sizeof(name), "if%lu", (unsigned long)idx);
    l->iface = name;
    return true;
#else
    ifaddrs *list = nullptr;
    if ( getifaddrs(&list) != 0 )
        return false;
    bool found = false;
    for ( ifaddrs *i = list; i && !found; i = i->ifa_next )
        if ( i->ifa_addr && i->ifa_addr->sa_family == AF_INET && ntohl(((sockaddr_in *)i->ifa_addr)->sin_addr.s_addr) == local )
        {
            l->iface = i->ifa_name;
            l->ifindex = if_nametoindex(i->ifa_name);
            found = l->ifindex != 0;
        }
    freeifaddrs(list);
    return found;
#endif
}

#if defined(__linux__)
namespace
{
// the link's facts from /sys/class/net/<name> (src/invite_code.h LinuxLinkFacts)
void LinuxLinkSysFacts(const char *name, InviteCode::LinuxLinkFacts *f)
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
}
#endif

bool SocketTransport::HomeAddresses(std::vector<uint32_t> *out, std::string *why)
{
    out->clear();
    why->clear();
#ifdef _WIN32
    if ( !NetInit() )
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
            if ( u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family == AF_INET )
                out->push_back(ntohl(((sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr));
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
        if ( !i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_name )
            continue;
        const unsigned fl = i->ifa_flags;
#if defined(__linux__)
        InviteCode::LinuxLinkFacts f;
        f.up = (fl & IFF_UP) != 0;
        f.loopback = (fl & IFF_LOOPBACK) != 0;
        f.pointToPoint = (fl & IFF_POINTOPOINT) != 0;
        f.broadcast = (fl & IFF_BROADCAST) != 0;
        LinuxLinkSysFacts(i->ifa_name, &f);
        if ( !InviteCode::LinuxLinkEligible(f) )
            continue;
#else
        if ( !(fl & IFF_UP) || (fl & IFF_LOOPBACK) || (fl & IFF_POINTOPOINT) || !(fl & IFF_BROADCAST) )
            continue;
#endif
        out->push_back(ntohl(((sockaddr_in *)i->ifa_addr)->sin_addr.s_addr));
    }
    freeifaddrs(list);
#endif
    if ( out->empty() )
        *why = "no address on a network hardware interface";
    return !out->empty();
}

uint32_t SocketTransport::NowMs()
{
    return Now();
}

bool SocketTransport::HomeLink(Link *out, std::string *why)
{
    Link l;
    why->clear();
#ifdef _WIN32
    // the default route with the lowest metric, then its adapter: Ethernet or Wi-Fi only (no tunnel, no PPP)
    ULONG size = 0;
    if ( GetIpForwardTable(nullptr, &size, TRUE) != ERROR_INSUFFICIENT_BUFFER || size == 0 || size > (8u << 20) )
    {
        *why = "no routing table";
        return false;
    }
    std::vector<char> tb(size);
    MIB_IPFORWARDTABLE *t = (MIB_IPFORWARDTABLE *)tb.data();
    if ( GetIpForwardTable(t, &size, TRUE) != NO_ERROR )
    {
        *why = "no routing table";
        return false;
    }
    DWORD best = ~0u, ifIndex = 0;
    for ( DWORD i = 0; i < t->dwNumEntries; i++ )
    {
        const MIB_IPFORWARDROW &r = t->table[i];
        if ( r.dwForwardDest != 0 || r.dwForwardMask != 0 || r.dwForwardNextHop == 0 )
            continue;
        if ( r.dwForwardMetric1 < best )
        {
            best = r.dwForwardMetric1;
            l.gateway = ntohl(r.dwForwardNextHop);
            ifIndex = r.dwForwardIfIndex;
        }
    }
    if ( !l.gateway )
    {
        *why = "no default route through a gateway";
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
        if ( a->IfIndex != ifIndex )
            continue;
        if ( a->OperStatus != IfOperStatusUp || (a->IfType != IF_TYPE_ETHERNET_CSMACD && a->IfType != IF_TYPE_IEEE80211) )
        {
            *why = "the default route goes out of a tunnel or point-to-point adapter (a VPN?)";
            return false;
        }
        for ( IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next )
        {
            if ( !u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET || u->OnLinkPrefixLength == 0 || u->OnLinkPrefixLength > 32 )
                continue;
            const uint32_t addr = ntohl(((sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr);
            const uint32_t m = u->OnLinkPrefixLength == 32 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> u->OnLinkPrefixLength);
            if ( (addr & m) == (l.gateway & m) )
            {
                l.local = addr;
                l.mask = m;
                break;
            }
        }
        char name[64];
        snprintf(name, sizeof(name), "if%lu", (unsigned long)ifIndex);
        l.iface = name;
        l.ifindex = ifIndex;
    }
#elif defined(__linux__) || defined(__APPLE__)
    if ( !FindLink(&l, why) || !FindAddress(&l, why) )
        return false;
#else
    *why = "no routing data on this system";
    return false;
#endif
    if ( !LinkUsable(l) )
    {
        if ( why->empty() )
            *why = "the gateway is not on the interface's own network";
        return false;
    }
    *out = l;
    return true;
}

NetResult SocketTransport::Search(const Link &link, uint32_t deadlineMs, const Cancel &c, std::vector<std::string> *locations)
{
    locations->clear();
    if ( !LinkUsable(link) )
        return NR_REFUSED_ADDR;
    if ( c() )
        return NR_CANCELLED;
    if ( (int32_t)(deadlineMs - Now()) <= 0 )
        return NR_TIMEOUT;
    Closer s{NewSocket(SOCK_DGRAM)};
    if ( s.s == UA_BAD_SOCK )
        return NR_CONNECT;
    // pinned to the home interface (Confine), multicast out of it only, never routed (TTL 1); any of it failing: nothing
    // is sent
    if ( Confine(s.s, link) != NR_OK )
        return NR_BIND;
    in_addr ifa;
    ifa.s_addr = htonl(link.local);
    if ( setsockopt(s.s, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&ifa, sizeof(ifa)) != 0 )
        return NR_BIND;
#ifdef _WIN32
    DWORD ttl = 1;
#else
    unsigned char ttl = 1;
#endif
    if ( setsockopt(s.s, IPPROTO_IP, IP_MULTICAST_TTL, (const char *)&ttl, sizeof(ttl)) != 0 )
        return NR_BIND;
    if ( c() )
        return NR_CANCELLED;
    const std::string m = SsdpSearch();
    const sockaddr_in group = Addr(0xEFFFFFFAu, 1900), gw = Addr(link.gateway, 1900);
    sendto(s.s, m.data(), (int)m.size(), 0, (const sockaddr *)&group, sizeof(group));
    sendto(s.s, m.data(), (int)m.size(), 0, (const sockaddr *)&gw, sizeof(gw));
    size_t datagrams = 0;
    char buf[kMaxDatagram + 1];
    while ( (int32_t)(deadlineMs - Now()) > 0 && locations->size() < kMaxAnswers && datagrams < 4 * kMaxAnswers )
    {
        if ( c() )
            return NR_CANCELLED;
        const int w = WaitSlice(s.s, false, deadlineMs);
        if ( w < 0 )
            break;
        if ( w == 0 )
            continue;
        sockaddr_in from;
        socklen_t fl = sizeof(from);
        const int n = (int)recvfrom(s.s, buf, (int)sizeof(buf), 0, (sockaddr *)&from, &fl);
        if ( n <= 0 )
            continue;
        datagrams++;
        // only an answer from the gateway itself, of a size a search answer has, naming the gateway's own address
        if ( from.sin_family != AF_INET || ntohl(from.sin_addr.s_addr) != link.gateway || (size_t)n > kMaxDatagram )
            continue;
        const std::string loc = SsdpLocation(std::string(buf, (size_t)n));
        if ( OnGateway(loc, link.gateway) )
        {
            bool seen = false;
            for ( const std::string &l : *locations )
                seen = seen || l == loc;
            if ( !seen )
                locations->push_back(loc);
        }
    }
    return NR_OK;
}

NetResult SocketTransport::Http(const Link &link, const HttpUrl &u, const std::string &request, size_t bodyCap, uint32_t deadlineMs,
                                const Cancel &c, HttpMsg *reply)
{
    if ( !link.gateway || u.ip != link.gateway )
        return NR_REFUSED_ADDR;
    // nothing starts after the deadline or a cancel
    if ( c() )
        return NR_CANCELLED;
    if ( (int32_t)(deadlineMs - Now()) <= 0 )
        return NR_TIMEOUT;
    Closer s{NewSocket(SOCK_STREAM)};
    if ( s.s == UA_BAD_SOCK )
        return NR_CONNECT;
    if ( Confine(s.s, link) != NR_OK )
        return NR_BIND;   // (before the connect: nothing sent)
    if ( c() )
        return NR_CANCELLED;
    const sockaddr_in to = Addr(u.ip, u.port);
    if ( connect(s.s, (const sockaddr *)&to, sizeof(to)) != 0 && !WouldBlock() )
        return NR_CONNECT;
    // connected (or refused) by the deadline
    for ( ;; )
    {
        if ( c() )
            return NR_CANCELLED;
        if ( (int32_t)(deadlineMs - Now()) <= 0 )
            return NR_TIMEOUT;
        const int w = WaitSlice(s.s, true, deadlineMs);
        if ( w < 0 )
            return NR_CONNECT;
        if ( w > 0 )
            break;
    }
    int err = 0;
    socklen_t el = sizeof(err);
    if ( getsockopt(s.s, SOL_SOCKET, SO_ERROR, (char *)&err, &el) != 0 || err != 0 )
        return NR_CONNECT;
    // the request, all of it by the deadline
    size_t sent = 0;
    while ( sent < request.size() )
    {
        if ( c() )
            return NR_CANCELLED;
        if ( (int32_t)(deadlineMs - Now()) <= 0 )
            return NR_TIMEOUT;
        const int n = (int)send(s.s, request.data() + sent, (int)(request.size() - sent), kSendFlags);
        if ( n > 0 )
            sent += (size_t)n;
        else if ( n < 0 && !WouldBlock() )
            return NR_CUT;   // (a closed connection: EPIPE, never a signal)
        else if ( WaitSlice(s.s, true, deadlineMs) < 0 )
            return NR_CUT;
    }
    // the reply, judged as it arrives; at most the header cap plus the body cap plus a chunk's framing is ever kept
    std::string buf;
    const size_t keep = kHeaderCap + 2 * bodyCap + 1024;   // (room for a chunked body's framing and its trailer)
    char chunk[4096];
    for ( ;; )
    {
        if ( c() )
            return NR_CANCELLED;
        if ( (int32_t)(deadlineMs - Now()) <= 0 )
            return NR_TIMEOUT;   // (a router that sends a byte every few seconds ends here)
        const int w = WaitSlice(s.s, false, deadlineMs);
        if ( w < 0 )
            return NR_CUT;
        if ( w == 0 )
            continue;
        const size_t room = keep + 1 - buf.size();
        const int n = (int)recv(s.s, chunk, (int)(room < sizeof(chunk) ? room : sizeof(chunk)), 0);
        if ( n < 0 && WouldBlock() )
            continue;
        if ( n < 0 )
            return NR_CUT;   // a receive error is not the end of the reply
        const bool closed = n == 0;   // the router closed the connection: the end of the stream
        if ( n > 0 )
            buf.append(chunk, (size_t)n);
        const HttpProgress p = HttpCheck(buf, bodyCap, closed, reply);
        if ( p == HP_DONE )
            return NR_OK;
        if ( p == HP_TOO_BIG || buf.size() > keep )
            return NR_TOO_BIG;
        if ( p == HP_BAD || closed )
            return NR_CUT;
    }
}
} // namespace NetHelp

#endif // UA_UPNP
