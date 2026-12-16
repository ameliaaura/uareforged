// macOS: the RFC 3542 names (IPV6_RECVPKTINFO, struct in6_pktinfo); without this the headers give the older ones
#if defined(__APPLE__) && !defined(__APPLE_USE_RFC_3542)
#define __APPLE_USE_RFC_3542 1
#endif
// Linux: struct in6_pktinfo (glibc shows it with _GNU_SOURCE, which g++ sets; set here for other compilers)
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif

#include "udpio.h"

#include <cerrno>
#include <cstddef>
#include <cstring>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#define UA_UDPIO_WIN 1
#elif defined(__APPLE__) || defined(__linux__)
#include <cerrno>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#define UA_UDPIO_POSIX 1
#endif

namespace ZNDNet
{

#if defined(UA_UDPIO_WIN) || defined(UA_UDPIO_POSIX)

#if defined(UA_UDPIO_WIN)
typedef SOCKET SysSock;
#else
typedef int SysSock;
#endif

// The start of SDL_net's socket record (SDLnetUDP.c, the same from 2.0.0 to 2.4.0): a ready flag, the system socket,
// the bound address. Attach() takes the handle only when SDL_net's own answer for the bound address sits exactly where
// this layout says, and the handle is a datagram socket bound to that port; otherwise it leaves the socket to SDL_net.
struct SdlNetUdpHead
{
    int ready;
    SysSock channel;
    IPaddress address;
};

#if defined(UA_UDPIO_WIN)
static LPFN_WSARECVMSG g_recvMsg = nullptr;
typedef int (WSAAPI *SendMsgFn)(SOCKET, LPWSAMSG, DWORD, LPDWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
static SendMsgFn g_sendMsg = nullptr;
#endif

#if defined(UA_UDPIO_WIN)
// WSARecvMsg (asked of a socket) and WSASendMsg (exported by ws2_32 from Windows Vista on): looked up once
static bool MsgFns(SOCKET h)
{
    if ( !g_recvMsg )
    {
        GUID id = WSAID_WSARECVMSG;
        DWORD got = 0;
        LPFN_WSARECVMSG fn = nullptr;
        if ( WSAIoctl(h, SIO_GET_EXTENSION_FUNCTION_POINTER, &id, sizeof(id), &fn, sizeof(fn), &got, NULL, NULL) != 0 || !fn )
            return false;
        g_recvMsg = fn;
    }
    if ( !g_sendMsg )
    {
        HMODULE ws = GetModuleHandleA("ws2_32.dll");
        g_sendMsg = ws ? (SendMsgFn)(void *)GetProcAddress(ws, "WSASendMsg") : nullptr;
        if ( !g_sendMsg )
            return false;
    }
    return true;
}
#endif

bool UdpIo::PinSupported()
{
    return true;
}

bool UdpIo::Attach(UDPsocket s)
{
    Detach();
    if ( !s )
        return false;

    const SdlNetUdpHead *head = (const SdlNetUdpHead *)s;
    const IPaddress *bound = SDLNet_UDP_GetPeerAddress(s, -1);
    if ( !bound || bound != &head->address )
        return false;   // another SDL_net layout: leave the socket to SDL_net
    return AttachHandle((intptr_t)head->channel, bound->port);
}

bool UdpIo::AttachHandle(intptr_t handle, uint16_t boundPortNet)
{
    Detach();
    const SysSock h = (SysSock)handle;

    // the handle must be this very socket: a datagram socket bound to the same port
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    socklen_t sl = sizeof(sa);
    if ( getsockname(h, (struct sockaddr *)&sa, &sl) != 0 || sa.sin_family != AF_INET || sa.sin_port != boundPortNet )
        return false;
    int type = 0;
    socklen_t tl = sizeof(type);
    if ( getsockopt(h, SOL_SOCKET, SO_TYPE, (char *)&type, &tl) != 0 || type != SOCK_DGRAM )
        return false;

#if defined(UA_UDPIO_WIN)
    if ( !MsgFns(h) )
        return false;
    DWORD on = 1;
    if ( setsockopt(h, IPPROTO_IP, IP_PKTINFO, (const char *)&on, sizeof(on)) != 0 )
        return false;
#elif defined(__APPLE__)
    int on = 1;
    if ( setsockopt(h, IPPROTO_IP, IP_RECVPKTINFO, &on, sizeof(on)) != 0 )
        return false;
#else
    int on = 1;
    if ( setsockopt(h, IPPROTO_IP, IP_PKTINFO, &on, sizeof(on)) != 0 )
        return false;
#endif

    fd = (intptr_t)h;
    attached = true;
    return true;
}

#if defined(UA_UDPIO_WIN)
static bool Ready(SOCKET h)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(h, &set);
    struct timeval tv = {0, 0};
    return select(0, &set, NULL, NULL, &tv) > 0;
}
#endif

int UdpIo::RecvV(UDPpacket **packets, uint32_t *local)
{
    if ( !attached )
        return -1;
    const SysSock h = (SysSock)fd;
    int n = 0;
    for ( int tries = 0; packets[n] && tries < 1024; tries++ )
    {
        UDPpacket *p = packets[n];
        struct sockaddr_in from;
        memset(&from, 0, sizeof(from));
        uint32_t to = 0;
        long got = -1;
#if defined(UA_UDPIO_WIN)
        if ( !Ready(h) )
            break;
        union
        {
            char buf[WSA_CMSG_SPACE(sizeof(IN_PKTINFO))];
            WSACMSGHDR align;   // (the header read / written in it is aligned, as on the other systems)
        } cbuf;
        WSABUF wb;
        wb.buf = (char *)p->data;
        wb.len = (ULONG)p->maxlen;
        WSAMSG m;
        memset(&m, 0, sizeof(m));
        m.name = (struct sockaddr *)&from;
        m.namelen = sizeof(from);
        m.lpBuffers = &wb;
        m.dwBufferCount = 1;
        m.Control.buf = cbuf.buf;
        m.Control.len = sizeof(cbuf.buf);
        DWORD bytes = 0;
        if ( g_recvMsg(h, &m, &bytes, NULL, NULL) != 0 )
            break;   // nothing more now, or an error report (a port-unreachable answer): the next loop reads on
        got = (long)bytes;
        for ( WSACMSGHDR *c = WSA_CMSG_FIRSTHDR(&m); c; c = WSA_CMSG_NXTHDR(&m, c) )
            if ( c->cmsg_level == IPPROTO_IP && c->cmsg_type == IP_PKTINFO )
            {
                IN_PKTINFO pi;
                memcpy(&pi, WSA_CMSG_DATA(c), sizeof(pi));
                memcpy(&to, &pi.ipi_addr, 4);
            }
#else
        union
        {
            char buf[CMSG_SPACE(sizeof(struct in_pktinfo))];
            struct cmsghdr align;
        } cbuf;
        struct iovec iv;
        iv.iov_base = p->data;
        iv.iov_len = (size_t)p->maxlen;
        struct msghdr m;
        memset(&m, 0, sizeof(m));
        m.msg_name = &from;
        m.msg_namelen = sizeof(from);
        m.msg_iov = &iv;
        m.msg_iovlen = 1;
        m.msg_control = cbuf.buf;
        m.msg_controllen = sizeof(cbuf.buf);
        const ssize_t r = recvmsg(h, &m, MSG_DONTWAIT);
        if ( r < 0 )
            break;   // nothing more now (EAGAIN), or an error report: the next loop reads on
        got = (long)r;
        for ( struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c) )
            if ( c->cmsg_level == IPPROTO_IP && c->cmsg_type == IP_PKTINFO )
            {
                struct in_pktinfo pi;
                memcpy(&pi, CMSG_DATA(c), sizeof(pi));
                memcpy(&to, &pi.ipi_addr, 4);
            }
#endif
        if ( from.sin_family != AF_INET )
            continue;   // not an IPv4 datagram (this socket has none): its slot takes the next one
        p->len = (int)got;
        p->status = (int)got;
        p->channel = -1;
        memcpy(&p->address.host, &from.sin_addr, 4);
        p->address.port = from.sin_port;
        if ( local )
            local[n] = to;
        n++;
    }
    return n;
}

int UdpIo::Send(const UDPpacket *pkt, uint32_t local)
{
    if ( !attached || !pkt )
        return 0;
    const SysSock h = (SysSock)fd;
    struct sockaddr_in to;
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    memcpy(&to.sin_addr, &pkt->address.host, 4);
    to.sin_port = pkt->address.port;

    if ( local )
    {
#if defined(UA_UDPIO_WIN)
        union
        {
            char buf[WSA_CMSG_SPACE(sizeof(IN_PKTINFO))];
            WSACMSGHDR align;   // (the header read / written in it is aligned, as on the other systems)
        } cbuf;
        memset(cbuf.buf, 0, sizeof(cbuf.buf));
        WSABUF wb;
        wb.buf = (char *)pkt->data;
        wb.len = (ULONG)pkt->len;
        WSAMSG m;
        memset(&m, 0, sizeof(m));
        m.name = (struct sockaddr *)&to;
        m.namelen = sizeof(to);
        m.lpBuffers = &wb;
        m.dwBufferCount = 1;
        m.Control.buf = cbuf.buf;
        m.Control.len = sizeof(cbuf.buf);
        WSACMSGHDR *c = WSA_CMSG_FIRSTHDR(&m);
        c->cmsg_level = IPPROTO_IP;
        c->cmsg_type = IP_PKTINFO;
        c->cmsg_len = WSA_CMSG_LEN(sizeof(IN_PKTINFO));
        IN_PKTINFO pi;
        memset(&pi, 0, sizeof(pi));
        memcpy(&pi.ipi_addr, &local, 4);
        memcpy(WSA_CMSG_DATA(c), &pi, sizeof(pi));
        DWORD sent = 0;
        if ( g_sendMsg(h, &m, 0, &sent, NULL, NULL) == 0 && (int)sent == pkt->len )
            return 1;
#else
        union
        {
            char buf[CMSG_SPACE(sizeof(struct in_pktinfo))];
            struct cmsghdr align;
        } cbuf;
        memset(cbuf.buf, 0, sizeof(cbuf.buf));
        struct iovec iv;
        iv.iov_base = pkt->data;
        iv.iov_len = (size_t)pkt->len;
        struct msghdr m;
        memset(&m, 0, sizeof(m));
        m.msg_name = &to;
        m.msg_namelen = sizeof(to);
        m.msg_iov = &iv;
        m.msg_iovlen = 1;
        m.msg_control = cbuf.buf;
        m.msg_controllen = sizeof(cbuf.buf);
        struct cmsghdr *c = CMSG_FIRSTHDR(&m);
        c->cmsg_level = IPPROTO_IP;
        c->cmsg_type = IP_PKTINFO;
        c->cmsg_len = CMSG_LEN(sizeof(struct in_pktinfo));
        struct in_pktinfo pi;
        memset(&pi, 0, sizeof(pi));
        memcpy(&pi.ipi_spec_dst, &local, 4);
        memcpy(CMSG_DATA(c), &pi, sizeof(pi));
        if ( sendmsg(h, &m, 0) == (ssize_t)pkt->len )
            return 1;
#endif
        // the system would not send from that address (it has gone; on Linux also a network's broadcast address, which
        // macOS may send from instead: src/netlib/udppin.h Pinnable): as before
    }
    const long r = (long)sendto(h, (const char *)pkt->data, pkt->len, 0, (const struct sockaddr *)&to, sizeof(to));
    return r == (long)pkt->len ? 1 : 0;
}

// ---- the IPv6 socket ----

bool UdpIo6::Supported()
{
    return true;
}

void UdpIo6::Close()
{
    if ( fd == -1 )
        return;
#if defined(UA_UDPIO_WIN)
    closesocket((SOCKET)fd);
#else
    close((int)fd);
#endif
    fd = -1;
    boundPort = 0;
}

bool UdpIo6::Open(uint16_t port, const NetAddr *bindTo)
{
    Close();
#if defined(UA_UDPIO_WIN)
    const SOCKET h = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if ( h == INVALID_SOCKET )
        return false;
    DWORD on = 1;
    u_long nonBlocking = 1;
    bool ok = MsgFns(h) && setsockopt(h, IPPROTO_IPV6, IPV6_V6ONLY, (const char *)&on, sizeof(on)) == 0 &&
              setsockopt(h, IPPROTO_IPV6, IPV6_PKTINFO, (const char *)&on, sizeof(on)) == 0 &&
              ioctlsocket(h, FIONBIO, &nonBlocking) == 0;
#else
    const int h = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if ( h < 0 )
        return false;
    int on = 1;
    bool ok = setsockopt(h, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on)) == 0 &&
              setsockopt(h, IPPROTO_IPV6, IPV6_RECVPKTINFO, &on, sizeof(on)) == 0;
#endif
    struct sockaddr_in6 a;
    memset(&a, 0, sizeof(a));
    a.sin6_family = AF_INET6;
    a.sin6_port = htons(port);
    if ( bindTo && bindTo->Is6() )
    {
        memcpy(&a.sin6_addr, bindTo->ip, 16);
        a.sin6_scope_id = bindTo->scope;
    }
    ok = ok && bind(h, (const struct sockaddr *)&a, sizeof(a)) == 0;
    socklen_t l = sizeof(a);
    ok = ok && getsockname(h, (struct sockaddr *)&a, &l) == 0 && a.sin6_family == AF_INET6;
    if ( !ok )
    {
#if defined(UA_UDPIO_WIN)
        closesocket(h);
#else
        close(h);
#endif
        return false;
    }
    fd = (intptr_t)h;
    boundPort = ntohs(a.sin6_port);
    return true;
}

int UdpIo6::RecvV(UDPpacket **packets, NetAddr *from, NetAddr *local)
{
    if ( fd == -1 )
        return -1;
#if defined(UA_UDPIO_WIN)
    const SOCKET h = (SOCKET)fd;
#else
    const int h = (int)fd;
#endif
    int n = 0;
    for ( int tries = 0; packets[n] && tries < 1024; tries++ )
    {
        UDPpacket *p = packets[n];
        struct sockaddr_in6 sa;
        memset(&sa, 0, sizeof(sa));
        NetAddr to;
        long got = -1;
#if defined(UA_UDPIO_WIN)
        if ( !Ready(h) )
            break;
        union
        {
            char buf[WSA_CMSG_SPACE(sizeof(IN6_PKTINFO))];
            WSACMSGHDR align;
        } cbuf;
        WSABUF wb;
        wb.buf = (char *)p->data;
        wb.len = (ULONG)p->maxlen;
        WSAMSG m;
        memset(&m, 0, sizeof(m));
        m.name = (struct sockaddr *)&sa;
        m.namelen = sizeof(sa);
        m.lpBuffers = &wb;
        m.dwBufferCount = 1;
        m.Control.buf = cbuf.buf;
        m.Control.len = sizeof(cbuf.buf);
        DWORD bytes = 0;
        if ( g_recvMsg(h, &m, &bytes, NULL, NULL) != 0 )
            break;   // nothing more now, or an error report: the next loop reads on
        got = (long)bytes;
        for ( WSACMSGHDR *c = WSA_CMSG_FIRSTHDR(&m); c; c = WSA_CMSG_NXTHDR(&m, c) )
            if ( c->cmsg_level == IPPROTO_IPV6 && c->cmsg_type == IPV6_PKTINFO )
            {
                IN6_PKTINFO pi;
                memcpy(&pi, WSA_CMSG_DATA(c), sizeof(pi));
                to = NetAddr::V6((const uint8_t *)&pi.ipi6_addr, 0, (uint32_t)pi.ipi6_ifindex);
            }
#else
        union
        {
            char buf[CMSG_SPACE(sizeof(struct in6_pktinfo))];
            struct cmsghdr align;
        } cbuf;
        struct iovec iv;
        iv.iov_base = p->data;
        iv.iov_len = (size_t)p->maxlen;
        struct msghdr m;
        memset(&m, 0, sizeof(m));
        m.msg_name = &sa;
        m.msg_namelen = sizeof(sa);
        m.msg_iov = &iv;
        m.msg_iovlen = 1;
        m.msg_control = cbuf.buf;
        m.msg_controllen = sizeof(cbuf.buf);
        const ssize_t r = recvmsg(h, &m, MSG_DONTWAIT);
        if ( r < 0 )
            break;   // nothing more now (EAGAIN), or an error report: the next loop reads on
        got = (long)r;
        for ( struct cmsghdr *c = CMSG_FIRSTHDR(&m); c; c = CMSG_NXTHDR(&m, c) )
            if ( c->cmsg_level == IPPROTO_IPV6 && c->cmsg_type == IPV6_PKTINFO )
            {
                struct in6_pktinfo pi;
                memcpy(&pi, CMSG_DATA(c), sizeof(pi));
                to = NetAddr::V6((const uint8_t *)&pi.ipi6_addr, 0, (uint32_t)pi.ipi6_ifindex);
            }
#endif
        if ( sa.sin6_family != AF_INET6 || Addr6::V4Mapped((const uint8_t *)&sa.sin6_addr) )
            continue;   // (never on an IPv6-only socket): its slot takes the next one
        p->len = (int)got;
        p->status = (int)got;
        p->channel = -1;
        p->address.host = 0;
        p->address.port = 0;
        from[n] = NetAddr::V6((const uint8_t *)&sa.sin6_addr, 0, (uint32_t)sa.sin6_scope_id);
        from[n].port = sa.sin6_port;   // (network order, as NetAddr keeps it)
        local[n] = to;
        n++;
    }
    return n;
}

int UdpIo6::Send(const UDPpacket *pkt, const NetAddr &to, const NetAddr &local)
{
    if ( fd == -1 || !pkt || !to.Is6() )
        return 0;
#if defined(UA_UDPIO_WIN)
    const SOCKET h = (SOCKET)fd;
#else
    const int h = (int)fd;
#endif
    struct sockaddr_in6 dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin6_family = AF_INET6;
    memcpy(&dst.sin6_addr, to.ip, 16);
    dst.sin6_port = to.port;
    dst.sin6_scope_id = to.scope;

    if ( local.Is6() )
    {
#if defined(UA_UDPIO_WIN)
        union
        {
            char buf[WSA_CMSG_SPACE(sizeof(IN6_PKTINFO))];
            WSACMSGHDR align;
        } cbuf;
        memset(cbuf.buf, 0, sizeof(cbuf.buf));
        WSABUF wb;
        wb.buf = (char *)pkt->data;
        wb.len = (ULONG)pkt->len;
        WSAMSG m;
        memset(&m, 0, sizeof(m));
        m.name = (struct sockaddr *)&dst;
        m.namelen = sizeof(dst);
        m.lpBuffers = &wb;
        m.dwBufferCount = 1;
        m.Control.buf = cbuf.buf;
        m.Control.len = sizeof(cbuf.buf);
        WSACMSGHDR *c = WSA_CMSG_FIRSTHDR(&m);
        c->cmsg_level = IPPROTO_IPV6;
        c->cmsg_type = IPV6_PKTINFO;
        c->cmsg_len = WSA_CMSG_LEN(sizeof(IN6_PKTINFO));
        IN6_PKTINFO pi;
        memset(&pi, 0, sizeof(pi));
        memcpy(&pi.ipi6_addr, local.ip, 16);
        pi.ipi6_ifindex = (ULONG)local.scope;
        memcpy(WSA_CMSG_DATA(c), &pi, sizeof(pi));
        DWORD sent = 0;
        if ( g_sendMsg(h, &m, 0, &sent, NULL, NULL) == 0 && (int)sent == pkt->len )
            return 1;
#else
        union
        {
            char buf[CMSG_SPACE(sizeof(struct in6_pktinfo))];
            struct cmsghdr align;
        } cbuf;
        memset(cbuf.buf, 0, sizeof(cbuf.buf));
        struct iovec iv;
        iv.iov_base = pkt->data;
        iv.iov_len = (size_t)pkt->len;
        struct msghdr m;
        memset(&m, 0, sizeof(m));
        m.msg_name = &dst;
        m.msg_namelen = sizeof(dst);
        m.msg_iov = &iv;
        m.msg_iovlen = 1;
        m.msg_control = cbuf.buf;
        m.msg_controllen = sizeof(cbuf.buf);
        struct cmsghdr *c = CMSG_FIRSTHDR(&m);
        c->cmsg_level = IPPROTO_IPV6;
        c->cmsg_type = IPV6_PKTINFO;
        c->cmsg_len = CMSG_LEN(sizeof(struct in6_pktinfo));
        struct in6_pktinfo pi;
        memset(&pi, 0, sizeof(pi));
        memcpy(&pi.ipi6_addr, local.ip, 16);
        pi.ipi6_ifindex = (unsigned)local.scope;
        memcpy(CMSG_DATA(c), &pi, sizeof(pi));
        if ( sendmsg(h, &m, 0) == (ssize_t)pkt->len )
            return 1;
#endif
        // the system would not send from that address (it has gone: a temporary address expired): as without a pin
    }
    const long r = (long)sendto(h, (const char *)pkt->data, pkt->len, 0, (const struct sockaddr *)&dst, sizeof(dst));
    return r == (long)pkt->len ? 1 : 0;
}

bool UdpIo::TestBindLoopback(UDPsocket s)
{
#if defined(UA_TEST_HOOKS) && defined(UA_UDPIO_POSIX)
    const SdlNetUdpHead *head = (const SdlNetUdpHead *)s;
    if ( !s || SDLNet_UDP_GetPeerAddress(s, -1) != &head->address )
        return false;
    const int n = socket(AF_INET, SOCK_DGRAM, 0);
    if ( n < 0 )
        return false;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool ok = bind(n, (struct sockaddr *)&a, sizeof(a)) == 0 && dup2(n, head->channel) == head->channel;
    close(n);
    return ok;
#else
    (void)s;
    return false;
#endif
}

#else   // no system support here: SDL_net does everything, as before

bool UdpIo::PinSupported() { return false; }
bool UdpIo::Attach(UDPsocket) { Detach(); return false; }
bool UdpIo::AttachHandle(intptr_t, uint16_t) { Detach(); return false; }
bool UdpIo::TestBindLoopback(UDPsocket) { return false; }
int UdpIo::RecvV(UDPpacket **, uint32_t *) { return -1; }
int UdpIo::Send(const UDPpacket *, uint32_t) { return 0; }
bool UdpIo6::Supported() { return false; }
void UdpIo6::Close() { fd = -1; boundPort = 0; }
bool UdpIo6::Open(uint16_t, const NetAddr *) { return false; }
int UdpIo6::RecvV(UDPpacket **, NetAddr *, NetAddr *) { return -1; }
int UdpIo6::Send(const UDPpacket *, const NetAddr &, const NetAddr &) { return 0; }

#endif

int SockErrorNow()
{
#if defined(_WIN32)
    return WSAGetLastError();
#else
    return errno;
#endif
}

std::string SockErrorText(int err)
{
#if defined(_WIN32)
    char buf[256] = {0};
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, (DWORD)err, 0, buf,
                             sizeof(buf), nullptr);
    while ( n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == ' ' || buf[n - 1] == '.') )
        buf[--n] = 0;
    if ( n == 0 )
        return "error " + std::to_string(err);
    return std::string(buf, n);
#else
    return strerror(err);
#endif
}

}
