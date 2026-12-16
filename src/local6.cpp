// This computer's IPv6 addresses and their flags, and the system's own source-address choice (src/local6.h: the rules).
// Only ResolveName asks DNS. The system's source choice comes from a UDP socket connected to an address (connect() on UDP
// only looks the route up), then getsockname().
//   macOS:   getifaddrs, the address flags from SIOCGIFAFLAG_IN6 (temporary, deprecated, tentative, duplicated, detached)
//   Linux:   /proc/net/if_inet6 (address, interface index, flags), the link facts from getifaddrs and /sys/class/net
//   Windows: GetAdaptersAddresses(AF_INET6): DadState (preferred, deprecated); Windows does not tell a temporary address
//            from a stable random one here, so its own source choice (which prefers temporary ones) decides
//   Android: the system's choice only

#include "local6.h"

#include <cstdio>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>
#else
#include <arpa/inet.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#if !defined(__ANDROID__)
#include <ifaddrs.h>
#endif
#if defined(__APPLE__)
#include <netinet6/in6_var.h>
#endif
#endif

namespace Local6
{

namespace
{
#ifdef _WIN32
struct WsaHold
{
    bool ok;
    WsaHold() { WSADATA d; ok = WSAStartup(MAKEWORD(2, 2), &d) == 0; }
    ~WsaHold() { if ( ok ) WSACleanup(); }
};
typedef SOCKET Sock;
const Sock kBad = INVALID_SOCKET;
void CloseS(Sock s) { closesocket(s); }
#else
typedef int Sock;
const Sock kBad = -1;
void CloseS(Sock s) { close(s); }
#endif

// the source address the system picks for `to` (nothing is sent)
bool SourceFor(const sockaddr_in6 &to, sockaddr_in6 *src)
{
#ifdef _WIN32
    WsaHold w;
    if ( !w.ok )
        return false;
#endif
    const Sock s = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if ( s == kBad )
        return false;
    bool ok = connect(s, (const sockaddr *)&to, sizeof(to)) == 0;
    if ( ok )
    {
        socklen_t n = sizeof(*src);
        memset(src, 0, sizeof(*src));
        ok = getsockname(s, (sockaddr *)src, &n) == 0 && src->sin6_family == AF_INET6;
    }
    CloseS(s);
    return ok;
}

#if defined(__linux__) && !defined(__ANDROID__)
// the link's facts from /sys/class/net/<name> (src/invite_code.h LinuxLinkFacts)
void SysFacts(const char *name, InviteCode::LinuxLinkFacts *f)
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

int Hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}
#endif
}

bool ResolveName(const std::string &name, uint16_t port, ZNDNet::NetAddr *four, ZNDNet::NetAddr *six)
{
    *four = *six = ZNDNet::NetAddr();
    if ( name.empty() || !port )
        return false;
#ifdef _WIN32
    WsaHold wsa;
    if ( !wsa.ok )
        return false;
#endif
    addrinfo hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo *list = nullptr;
    if ( getaddrinfo(name.c_str(), nullptr, &hints, &list) != 0 )
        return false;
    for ( const addrinfo *p = list; p && !(four->Is4() && six->Is6()); p = p->ai_next )
    {
        if ( !p->ai_addr )
            continue;
        if ( !four->Is4() && p->ai_family == AF_INET && p->ai_addrlen >= sizeof(sockaddr_in) )
        {
            const sockaddr_in *a = (const sockaddr_in *)p->ai_addr;
            const uint32_t ip = ntohl(a->sin_addr.s_addr);
            if ( InviteCode::UsableAddress(ip, port) )
                *four = ZNDNet::NetAddr::V4(ip, port);
        }
        if ( !six->Is6() && p->ai_family == AF_INET6 && p->ai_addrlen >= sizeof(sockaddr_in6) )
        {
            const sockaddr_in6 *a = (const sockaddr_in6 *)p->ai_addr;
            const ZNDNet::NetAddr to = ZNDNet::NetAddr::V6((const uint8_t *)&a->sin6_addr, port, a->sin6_scope_id);
            ZNDNet::NetAddr source;
            if ( ZNDNet::PeerAllowed(to) && (!ZNDNet::Addr6::LinkLocal(to.ip) || to.scope) && RouteTo(to, &source) )
                *six = to;
        }
    }
    freeaddrinfo(list);
    return four->Is4() || six->Is6();
}

bool RouteTo(const ZNDNet::NetAddr &to, ZNDNet::NetAddr *src)
{
    if ( !to.Is6() )
        return false;
    sockaddr_in6 t;
    memset(&t, 0, sizeof(t));
    t.sin6_family = AF_INET6;
    memcpy(&t.sin6_addr, to.ip, 16);
    t.sin6_port = to.port;   // (network order, as NetAddr keeps it)
    t.sin6_scope_id = to.scope;
    sockaddr_in6 s;
    if ( !SourceFor(t, &s) )
        return false;
    *src = ZNDNet::NetAddr::V6((const uint8_t *)&s.sin6_addr, 0, s.sin6_scope_id);
    return true;
}

bool Gather(std::vector<Addr> *list, Addr *system, bool *haveSystem, std::string *why)
{
    list->clear();
    why->clear();
    *haveSystem = false;
    // the system's choice for the internet: 2001:db8::1 port 9 (a documentation address: only the route is looked up)
    {
        static const uint8_t doc[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
        ZNDNet::NetAddr src;
        if ( RouteTo(ZNDNet::NetAddr::V6(doc, 9), &src) && !ZNDNet::Addr6::Unspecified(src.ip) )
        {
            memcpy(system->ip, src.ip, 16);
            *haveSystem = true;
        }
    }
#if defined(__ANDROID__)
    if ( *haveSystem && ZNDNet::Addr6::Global(system->ip) && !ZNDNet::Addr6::Eui64(system->ip) )
    {
        Addr a = *system;
        a.eligibleLink = true;
        list->push_back(a);
    }
#elif defined(_WIN32)
    WsaHold w;
    ULONG asz = 16384;
    std::vector<char> ab;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for ( int tries = 0; tries < 3 && rc == ERROR_BUFFER_OVERFLOW; tries++ )
    {
        ab.resize(asz);
        rc = GetAdaptersAddresses(AF_INET6, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr,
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
        const bool eligible = InviteCode::WindowsAdapterEligible(a->OperStatus == IfOperStatusUp, a->IfType, hardware);
        for ( IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next )
        {
            if ( !u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET6 )
                continue;
            Addr x;
            memcpy(x.ip, &((sockaddr_in6 *)u->Address.lpSockaddr)->sin6_addr, 16);
            x.ifindex = a->Ipv6IfIndex;
            x.deprecated = u->DadState == IpDadStateDeprecated;
            x.ready = u->DadState == IpDadStatePreferred || u->DadState == IpDadStateDeprecated;
            x.temporary = false;   // (not told apart here: the system's own choice decides)
            x.eligibleLink = eligible;
            list->push_back(x);
        }
    }
#else
    ifaddrs *ifs = nullptr;
    if ( getifaddrs(&ifs) != 0 )
    {
        *why = "no interface list";
        return false;
    }
#if defined(__APPLE__)
    const int s6 = socket(AF_INET6, SOCK_DGRAM, 0);
    for ( ifaddrs *i = ifs; i; i = i->ifa_next )
    {
        if ( !i->ifa_addr || i->ifa_addr->sa_family != AF_INET6 || !i->ifa_name )
            continue;
        const unsigned fl = i->ifa_flags;
        Addr x;
        const sockaddr_in6 *sa = (const sockaddr_in6 *)i->ifa_addr;
        memcpy(x.ip, &sa->sin6_addr, 16);
        x.ifindex = if_nametoindex(i->ifa_name);
        x.eligibleLink = (fl & IFF_UP) && !(fl & IFF_LOOPBACK) && !(fl & IFF_POINTOPOINT) && (fl & IFF_BROADCAST);
        x.ready = false;   // flags unknown: not used for the code
        if ( s6 >= 0 )
        {
            in6_ifreq r;
            memset(&r, 0, sizeof(r));
            strncpy(r.ifr_name, i->ifa_name, sizeof(r.ifr_name) - 1);
            r.ifr_ifru.ifru_addr = *sa;
            if ( ioctl(s6, SIOCGIFAFLAG_IN6, &r) == 0 )
            {
                const int f = r.ifr_ifru.ifru_flags6;
                x.temporary = (f & IN6_IFF_TEMPORARY) != 0;
                x.deprecated = (f & IN6_IFF_DEPRECATED) != 0;
                x.ready = !(f & (IN6_IFF_TENTATIVE | IN6_IFF_DUPLICATED | IN6_IFF_DETACHED));
            }
        }
        list->push_back(x);
    }
    if ( s6 >= 0 )
        close(s6);
#else
    // Linux: /proc/net/if_inet6, one address a line: "<32 hex> <ifindex> <prefix len> <scope> <flags> <name>" (hex)
    if ( FILE *f = fopen("/proc/net/if_inet6", "r") )
    {
        char hex[40], name[64];
        unsigned idx = 0, plen = 0, scope = 0, flags = 0;
        while ( fscanf(f, "%32s %x %x %x %x %63s", hex, &idx, &plen, &scope, &flags, name) == 6 )
        {
            Addr x;
            bool ok = strlen(hex) == 32;
            for ( int b = 0; ok && b < 16; b++ )
            {
                const int h = Hex(hex[2 * b]), l = Hex(hex[2 * b + 1]);
                ok = h >= 0 && l >= 0;
                x.ip[b] = (uint8_t)(h << 4 | l);
            }
            if ( !ok )
                continue;
            x.ifindex = idx;
            x.temporary = (flags & 0x01) != 0;                 // IFA_F_TEMPORARY
            x.deprecated = (flags & 0x20) != 0;                // IFA_F_DEPRECATED
            x.ready = (flags & (0x40 | 0x08)) == 0;            // IFA_F_TENTATIVE, IFA_F_DADFAILED
            InviteCode::LinuxLinkFacts lf;
            for ( ifaddrs *i = ifs; i; i = i->ifa_next )
                if ( i->ifa_name && strcmp(i->ifa_name, name) == 0 )
                {
                    lf.up = (i->ifa_flags & IFF_UP) != 0;
                    lf.loopback = (i->ifa_flags & IFF_LOOPBACK) != 0;
                    lf.pointToPoint = (i->ifa_flags & IFF_POINTOPOINT) != 0;
                    lf.broadcast = (i->ifa_flags & IFF_BROADCAST) != 0;
                    break;
                }
            SysFacts(name, &lf);
            x.eligibleLink = InviteCode::LinuxLinkEligible(lf);
            list->push_back(x);
        }
        fclose(f);
    }
#endif
    freeifaddrs(ifs);
#endif
    // the system's choice with its flags, when it is in the list
    if ( *haveSystem )
        for ( const Addr &a : *list )
            if ( memcmp(a.ip, system->ip, 16) == 0 )
                *system = a;
    if ( list->empty() )
        *why = "no IPv6 address on this computer";
    return !list->empty();
}

}
