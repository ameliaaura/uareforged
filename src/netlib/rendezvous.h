#ifndef ZNDNET_RENDEZVOUS_H_INCLUDED
#define ZNDNET_RENDEZVOUS_H_INCLUDED

// Joining without router setup, on the transport's own socket (src/netlib/stun.h, src/netlib/punch.h): every STUN
// request and every punch datagram leaves from the socket the game session uses, so the outside port the STUN servers
// see is the one a friend's game must send to.
//
// Threads: the game's main thread starts a probe or a punch and reads their state; the receive thread hands every
// datagram to Tap() first (before the transport's own checks), which takes out only the probe's STUN answers (from the
// servers asked, matching a waiting request) and punch datagrams; the update thread calls Due() for what to send now.
// One mutex guards it all; nothing here blocks or sends by itself.
//
// Bounds: a probe sends at most 3 requests to each of at most 8 servers; a punch at most Punch::kMaxSends datagrams to
// the address its reply code named, within Punch::kWindowMs, for at most Punch::Set::kMaxPending friends at once and
// never more than Punch::Set::kMaxTotal datagrams in any Punch::kWindowMs; nothing is ever sent in answer to a datagram.

#include <SDL2/SDL_mutex.h>
#include <atomic>
#include <cstdint>
#include <vector>

#include "stun.h"
#include "punch.h"

namespace ZNDNet
{

class Rendezvous
{
public:
    struct Out
    {
        NetAddr six, local;
        uint32_t ip;      // host order
        uint16_t port;
        uint8_t bytes[Stun::kHeader];
        uint8_t len;
    };

    struct StunView
    {
        bool started = false;
        Stun::Probe::Verdict verdict = Stun::Probe::RUNNING;
        uint32_t ip = 0;
        uint16_t port = 0, otherPort = 0;
        int answers = 0;
        uint32_t requests = 0, refused = 0;
    };

    struct PunchView
    {
        Punch::Schedule::State state = Punch::Schedule::IDLE;
        uint32_t sends = 0;
        NetAddr peer6;
        uint32_t peerIp = 0;
        uint16_t peerPort = 0;
    };
    // every friend's punch (a slot per pending code), the one started last, and how many are opening now
    struct PunchesView
    {
        PunchView slot[Punch::Set::kMaxPending];
        int latest = -1;
        uint32_t opening = 0;
    };

    Rendezvous() { mutex = SDL_CreateMutex(); }
    ~Rendezvous() { SDL_DestroyMutex(mutex); }
    Rendezvous(const Rendezvous &) = delete;
    Rendezvous &operator=(const Rendezvous &) = delete;

    // ---- the main thread
    void StunStart(uint64_t now, const std::vector<Stun::Probe::Server> &servers, const std::vector<Stun::Tid> &tids)
    {
        Lock l(mutex);
        probe.Start(now, servers, tids);
    }
    StunView StunNow() const
    {
        Lock l(mutex);
        StunView v;
        v.started = probe.Started();
        v.verdict = probe.Result();
        v.ip = probe.Ip();
        v.port = probe.Port();
        v.otherPort = probe.OtherPort();
        v.answers = probe.Answers();
        v.requests = probe.Requests();
        v.refused = probe.Refused();
        return v;
    }
    // the host: open the way to a friend's outside address (from its reply code); `limit`: the free seats
    Punch::Set::StartResult PunchStart(uint64_t now, uint32_t ip, uint16_t port, uint32_t limit = Punch::Set::kMaxPending,
                                      const NetAddr &six = {}, const NetAddr &local = {})
    {
        Lock l(mutex);
        return punch.Start(now, ip, port, limit, Punch::kFastMs, Punch::kSlowMs, six, local);
    }
    void PunchStop()
    {
        Lock l(mutex);
        punch.Stop();
    }
    PunchesView PunchNow() const
    {
        Lock l(mutex);
        PunchesView v;
        for ( uint32_t i = 0; i < Punch::Set::kMaxPending; i++ )
        {
            const Punch::Schedule &sc = punch.At(i);
            v.slot[i].state = sc.Now();
            v.slot[i].sends = sc.Sends();
            v.slot[i].peer6 = sc.Six();
            v.slot[i].peerIp = sc.PeerIp();
            v.slot[i].peerPort = sc.PeerPort();
        }
        v.latest = punch.Latest();
        v.opening = punch.Opening();
        return v;
    }
    uint64_t PunchTotalSent() const
    {
        Lock l(mutex);
        return punch.TotalSent();
    }
    // the guest: the host's address its punch datagrams come from (counted in PunchesSeen)
    void WatchHost(uint32_t ip, uint16_t port, const NetAddr &six = {})
    {
        Lock l(mutex);
        host6 = six;
        hostIp = ip;
        hostPort = port;
    }
    uint32_t PunchesSeen() const { return punchesSeen; }

    // test builds (UA_TEST_CLOSED_ROUTER): stand in for a router that lets in only datagrams from addresses this socket
    // sent to through here (the STUN servers asked, the punch peer); see single_threads.cpp
    void TestClosedRouter(bool on)
    {
        Lock l(mutex);
        if ( closedRouter != on )
            opened.clear();
        closedRouter = on;
    }
    bool TestRouterDrops(const NetAddr &peer) const
    {
        Lock l(mutex);
        if ( !closedRouter )
            return false;
        for ( const NetAddr &o : opened )
            if ( SameAddr(o, peer) )
                return false;
        return true;
    }

    // ---- the receive thread: true when the datagram was taken here (the transport drops it); false: the transport
    // handles it as before
    bool Tap6(const NetAddr &peer, const uint8_t *d, size_t len)
    {
        Lock l(mutex);
        punch.Heard6(peer);
        if ( !Punch::IsPacket(d, len) )
            return false;
        if ( SameAddr(host6, peer) )
            punchesSeen++;
        return true;
    }

    bool Tap(uint32_t ip, uint16_t port, const uint8_t *d, size_t len)
    {
        Lock l(mutex);
        if ( probe.Started() && probe.Asked(ip, port) && Stun::LooksLikeStun(d, len) && probe.OnPacket(ip, port, d, len) )
            return true;
        punch.Heard(ip, port);   // a friend's join got in: the way is open (the datagram goes on to the join)
        if ( Punch::IsPacket(d, len) )
        {
            if ( hostIp && ip == hostIp && port == hostPort )
                punchesSeen++;
            return true;   // never answered, never passed on
        }
        return false;
    }

    // ---- the update thread: what to send now
    void Due(uint64_t now, std::vector<Out> *out)
    {
        Lock l(mutex);
        std::vector<Stun::Probe::Out> sOut;
        probe.Tick(now, &sOut);
        for ( const Stun::Probe::Out &s : sOut )
        {
            Out o = {};
            o.ip = s.ip;
            o.port = s.port;
            memcpy(o.bytes, s.bytes, Stun::kHeader);
            o.len = Stun::kHeader;
            out->push_back(o);
            Open(NetAddr::V4(o.ip, o.port));
        }
        punch.DuePeer(now, [this, out](const Punch::Schedule &sc) {
            Out o = {};
            if ( sc.Send6() )
            {
                o.six = sc.Six();
                o.local = sc.Source();
                Open(o.six);
            }
            else
            {
                o.ip = sc.PeerIp();
                o.port = sc.PeerPort();
                Open(NetAddr::V4(o.ip, o.port));
            }
            Punch::EncodePacket(o.bytes);
            o.len = Punch::kPacketLen;
            out->push_back(o);
        });
    }

private:
    struct Lock
    {
        explicit Lock(SDL_mutex *m) : m(m) { SDL_LockMutex(m); }
        ~Lock() { SDL_UnlockMutex(m); }
        SDL_mutex *m;
    };

    void Open(const NetAddr &peer)
    {
        if ( !closedRouter )
            return;
        for ( const NetAddr &o : opened )
            if ( SameAddr(o, peer) )
                return;
        if ( opened.size() < 32 )
            opened.push_back(peer);
    }

    SDL_mutex *mutex;
    Stun::Probe probe;
    Punch::Set punch;
    NetAddr host6;
    uint32_t hostIp = 0;
    uint16_t hostPort = 0;
    std::atomic<uint32_t> punchesSeen{0};
    bool closedRouter = false;
    std::vector<NetAddr> opened;
};

}

#endif
