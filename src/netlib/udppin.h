#ifndef ZNDNET_UDPPIN_H_INCLUDED
#define ZNDNET_UDPPIN_H_INCLUDED

#include <cstdint>
#include <cstddef>

#include "netaddr.h"

// A host with several local addresses (two on one network, a home network and a VPN, a loopback join) answers each peer
// from the local address that peer's packets came to. Left to the system, the answer leaves from whichever address the
// route to the peer prefers, and a peer (or its router) that expects the answer from the address it sent to drops it.
//
// LocalPins is the table behind that: for each peer address and port, the local address its last accepted packet came
// to. Pure logic (no sockets, no clock): the transport passes the time and decides which packets may set an entry (see
// src/netlib/single.cpp). Addresses are the transport's own (src/netlib/netaddr.h), IPv4 and IPv6 alike.
namespace ZNDNet
{

struct LocalPins
{
    enum { CAP = 64 };   // a host holds at most a few connections; the rest are joiners and the rendezvous's servers

    struct Entry
    {
        NetAddr peer;         // the peer (address and port)
        NetAddr local;        // the local address its packets came to (IPv6: with its interface in scope)
        uint64_t at = 0;      // when that was last seen
        bool joined = false;  // a connection's address: kept over a joiner's when the table is full
        bool used = false;
    };

    Entry e[CAP];

    void Clear()
    {
        for ( Entry &x : e )
            x = Entry();
    }

    // a local address worth pinning a reply to: a single host. IPv4: not 0, not the broadcast address, not multicast.
    // A packet that came to a network's own broadcast address (192.0.2.255) cannot be told apart here. What a reply
    // from it does depends on the system: Linux refuses that source, and the transport sends once more without a pin
    // (UdpIo::Send); macOS may send it with the broadcast address as its source. Either way only that peer's own
    // replies are affected (a peer on the home network that sent to the broadcast address), and a joined player's
    // entry is only learned again from packets carrying its token. IPv6: not unspecified, not multicast.
    static bool Pinnable(const NetAddr &local)
    {
        if ( local.Is4() )
        {
            const uint32_t localNet = local.V4NetHost();
            if ( localNet == 0 || localNet == 0xFFFFFFFFu )
                return false;
            return local.ip[0] < 224;
        }
        if ( local.Is6() )
            return !Addr6::Unspecified(local.ip) && !Addr6::Multicast(local.ip);
        return false;
    }

    // a packet from peer came to local: remember it (an unpinnable local forgets the entry: the system chooses)
    void Note(const NetAddr &peer, const NetAddr &local, uint64_t now, bool joined)
    {
        Entry *same = nullptr, *freeSlot = nullptr, *oldJoiner = nullptr, *oldAny = nullptr;
        for ( Entry &x : e )
        {
            if ( x.used && SameAddr(x.peer, peer) )
            {
                same = &x;
                break;
            }
            if ( !x.used )
            {
                if ( !freeSlot )
                    freeSlot = &x;
                continue;
            }
            if ( !x.joined && (!oldJoiner || x.at < oldJoiner->at) )
                oldJoiner = &x;
            if ( !oldAny || x.at < oldAny->at )
                oldAny = &x;
        }
        if ( !Pinnable(local) || local.family != peer.family )
        {
            if ( same )
                *same = Entry();
            return;
        }
        Entry *to = same ? same : freeSlot ? freeSlot : oldJoiner ? oldJoiner : oldAny;
        if ( !to )
            return;
        const bool wasJoined = same && same->joined;
        to->peer = peer;
        to->local = local;
        to->at = now;
        to->joined = joined || wasJoined;
        to->used = true;
    }

    // the local address to answer peer from, or none (no family: the system chooses, as without this table)
    NetAddr Find(const NetAddr &peer) const
    {
        for ( const Entry &x : e )
            if ( x.used && SameAddr(x.peer, peer) )
                return x.local;
        return NetAddr();
    }

    // a connection's address is no longer one (it left): its entry may give way to joiners again
    void Release(const NetAddr &peer)
    {
        for ( Entry &x : e )
            if ( x.used && SameAddr(x.peer, peer) )
                x.joined = false;
    }

    size_t Count() const
    {
        size_t n = 0;
        for ( const Entry &x : e )
            n += x.used ? 1 : 0;
        return n;
    }
};

}

#endif
