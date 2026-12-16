#ifndef ZNDNET_UDPIO_H_INCLUDED
#define ZNDNET_UDPIO_H_INCLUDED

#include <cstdint>
#include <string>
#include <SDL2/SDL_net.h>

#include "netaddr.h"

// The host's socket, read and written with the local address of each packet (src/netlib/udppin.h says why).
//
// SDL_net opens and binds the socket exactly as before; Attach() then takes its system handle, checks that it is that
// socket (a datagram socket bound to the same port), and asks the system for each packet's local address. When any of
// that fails (an SDL_net whose socket record differs, a system without the option) nothing changes: Attached() is
// false and the transport keeps calling SDL_net. The datagrams are the same either way; only the source address of an
// answer can differ, and only on a machine with several addresses.
namespace ZNDNet
{

class UdpIo
{
public:
    // takes over reading and writing for this SDL_net socket; false: not possible here (use SDL_net as before)
    bool Attach(UDPsocket s);
    // the part after the handle is found: a system UDP socket (tests open their own)
    bool AttachHandle(intptr_t handle, uint16_t boundPortNet);
    void Detach() { attached = false; fd = -1; }
    bool Attached() const { return attached; }

    // as SDLNet_UDP_RecvV: fills the packets that are waiting (address, length, channel -1), at most up to the first
    // NULL, and returns how many; local[i] is the local address packet i came to (network order, 0 unknown)
    int RecvV(UDPpacket **packets, uint32_t *local);

    // as SDLNet_UDP_Send(sock, -1, pkt): 1 sent, 0 not. A nonzero local sends from that address; when the system
    // refuses that address, the datagram goes once more without it
    int Send(const UDPpacket *pkt, uint32_t local);

    static bool PinSupported();   // this build can read and set the local address at all

    // test builds (macOS / Linux): this SDL_net socket is moved onto the loopback address (a new port), so it sends from
    // 127.0.0.1 to whatever address it is given: a guest on the host's own computer that reaches the host's network
    // address from another local address, as a guest on a machine with several addresses can
    static bool TestBindLoopback(UDPsocket s);

private:
    bool attached = false;
    intptr_t fd = -1;
};

// The transport's IPv6 socket (SDL_net has none): a second socket beside the IPv4 one, never instead of it. IPv6 only
// (IPV6_V6ONLY: no IPv4 traffic reaches it as ::ffff:a.b.c.d), non-blocking, read and written with each packet's
// local address and interface (IPV6_PKTINFO), so a host with several IPv6 addresses (a temporary and a stable one,
// as most have) answers each peer from the address it sent to. When it cannot be opened (no IPv6 on this machine or
// in this build) Opened() is false and nothing else changes: the IPv4 socket works as before.
class UdpIo6
{
public:
    ~UdpIo6() { Close(); }

    // a socket on port (0: any free one), bound to `bindTo`'s address when it is IPv6 (a guest sends from the address
    // the host's firewall should see), else to every IPv6 address of this machine (the host)
    bool Open(uint16_t port, const NetAddr *bindTo = nullptr);
    void Close();
    bool Opened() const { return fd != -1; }
    uint16_t Port() const { return boundPort; }   // as a number (0: not open)

    // the packets waiting (at most up to the first NULL in packets): data and length, from[i] the sender (address,
    // port, interface), local[i] the local address it came to (with its interface in scope; no family: unknown)
    int RecvV(UDPpacket **packets, NetAddr *from, NetAddr *local);

    // 1 sent, 0 not. With an IPv6 `local`, it leaves from that address (and its interface); when the system refuses
    // that, once more without it
    int Send(const UDPpacket *pkt, const NetAddr &to, const NetAddr &local);

    static bool Supported();   // this build has IPv6 sockets at all

private:
    intptr_t fd = -1;
    uint16_t boundPort = 0;
};

// the error of the socket call that just failed (Windows: WSAGetLastError, where errno says nothing; else errno) and
// its text from the system
int SockErrorNow();
std::string SockErrorText(int err);

}

#endif
