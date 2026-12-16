#ifndef ZNDNET_STUN_H_INCLUDED
#define ZNDNET_STUN_H_INCLUDED

// Asking public STUN servers for this computer's address as seen from the internet (RFC 8489, the Binding method only),
// for joining without router setup (src/netlib/rendezvous.h, src/coop_page.cpp). Nothing else is ever sent to a STUN
// server: a Binding request is a 20-byte header with no attributes, and nothing is sent in answer to anything a server
// sends.
//
// Everything a server sends is untrusted. A reply counts only when:
//   - it came from the address and port the request went to (the caller checks the source; Probe below does),
//   - it is a Binding success response (0x0101) with the magic cookie, a length that is a multiple of 4 and exactly the
//     rest of the datagram, at most kMaxMessage bytes,
//   - its transaction id is the one of a request still waiting for its answer (one answer per request),
//   - every attribute fits inside the message, and it holds an IPv4 XOR-MAPPED-ADDRESS (or, from an older server, a
//     MAPPED-ADDRESS) of the right length with a usable address and port.
// Other attributes are skipped (only their lengths are read). An IPv6 answer alone is not used (IPv6 is later work).
//
// Probe asks a list of servers from one socket: two at a time, each request sent at most three times (0, 0.5 s and
// 1.5 s; a server that has not answered 2 s after its third request is given up), until two servers answered or the
// list is used up, so at most 3 requests per server. Two answers are compared:
//   same address and port: OK (most home routers: the same outside port whatever the destination);
//   different port or address: CHANGES (the router gives a new outside port per destination, "symmetric NAT": a
//     friend's game cannot be reached at the port the servers saw, so joining without router setup will not work);
// one answer only: ONE (the address is used, but it could not be compared); no answer: NONE.
// No SDL and no system calls here (tests/punch_test.cpp): the caller sends the datagrams and hands in what came.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ZNDNet
{
namespace Stun
{

enum : uint32_t
{
    kCookie = 0x2112A442,
    kHeader = 20,
    kMaxMessage = 548,            // the largest reply taken (RFC 8489: a STUN message fits 576 bytes over IPv4)
    kBindingRequest = 0x0001,
    kBindingSuccess = 0x0101,
    kBindingError = 0x0111,
    kAttrMapped = 0x0001,
    kAttrXorMapped = 0x0020,
};

struct Tid
{
    uint8_t b[12] = {0};
    bool operator==(const Tid &o) const { return memcmp(b, o.b, 12) == 0; }
};

inline void PutU16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
inline void PutU32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
inline uint32_t GetU16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
inline uint32_t GetU32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

// the Binding request: 20 bytes, no attributes
inline void EncodeRequest(const Tid &tid, uint8_t out[kHeader])
{
    PutU16(out, kBindingRequest);
    PutU16(out + 2, 0);
    PutU32(out + 4, kCookie);
    memcpy(out + 8, tid.b, 12);
}

// A datagram that has a STUN header's shape (the first two bits 0, the magic cookie, the length field matching the
// datagram). Game packets never have it from a STUN server's address; the transport hands only datagrams from the
// servers it asked to Probe.
inline bool LooksLikeStun(const uint8_t *d, size_t len)
{
    if ( !d || len < kHeader || len > kHeader + kMaxMessage )
        return false;
    if ( (d[0] & 0xC0) != 0 || GetU32(d + 4) != kCookie )
        return false;
    const uint32_t n = GetU16(d + 2);
    return (n & 3) == 0 && kHeader + n == len;
}

enum Parse
{
    P_NOT_STUN,     // not a STUN message (or longer than taken)
    P_OTHER_TID,    // a STUN message for another request
    P_BAD,          // the right request, but not a usable answer (an error reply, a cut attribute, no IPv4 address)
    P_OK,
};

// a reply to the request `want`: its mapped IPv4 address (a.b.c.d = a << 24 | ...) and port
inline Parse DecodeResponse(const uint8_t *d, size_t len, const Tid &want, uint32_t *ip, uint16_t *port)
{
    if ( !LooksLikeStun(d, len) )
        return P_NOT_STUN;
    Tid got;
    memcpy(got.b, d + 8, 12);
    if ( !(got == want) )
        return P_OTHER_TID;
    if ( GetU16(d) != kBindingSuccess )
        return P_BAD;   // an error reply (or a request or indication sent to us): nothing to use
    bool haveXor = false, haveMapped = false;
    uint32_t xIp = 0, mIp = 0;
    uint16_t xPort = 0, mPort = 0;
    size_t at = kHeader;
    while ( at < len )
    {
        if ( len - at < 4 )
            return P_BAD;
        const uint32_t type = GetU16(d + at), alen = GetU16(d + at + 2);
        const size_t padded = (alen + 3) & ~(size_t)3;
        if ( padded > len - at - 4 )
            return P_BAD;   // the attribute runs past the message
        const uint8_t *v = d + at + 4;
        if ( (type == kAttrXorMapped || type == kAttrMapped) && alen >= 4 && v[1] == 0x01 )   // family 1: IPv4
        {
            if ( alen != 8 )
                return P_BAD;
            uint32_t a = GetU32(v + 4);
            uint16_t p = (uint16_t)GetU16(v + 2);
            if ( type == kAttrXorMapped )
            {
                a ^= kCookie;
                p ^= (uint16_t)(kCookie >> 16);
                if ( !haveXor )
                {
                    haveXor = true;
                    xIp = a;
                    xPort = p;
                }
            }
            else if ( !haveMapped )
            {
                haveMapped = true;
                mIp = a;
                mPort = p;
            }
        }
        at += 4 + padded;
    }
    const uint32_t a = haveXor ? xIp : mIp;
    const uint16_t p = haveXor ? xPort : mPort;
    if ( !haveXor && !haveMapped )
        return P_BAD;
    if ( (a >> 24) == 0 || (a >> 24) >= 224 || p == 0 )
        return P_BAD;   // not an address anyone can send to
    *ip = a;
    *port = p;
    return P_OK;
}

// ---- asking several servers from one socket ----
class Probe
{
public:
    enum Verdict { RUNNING, OK, CHANGES, ONE, NONE };
    enum : uint32_t { kTries = 3, kGiveUpMs = 3500, kAtOnce = 2, kMaxServers = 8 };

    struct Server
    {
        uint32_t ip = 0;    // host order; 0: its name could not be looked up (skipped)
        uint16_t port = 0;
    };
    struct Out
    {
        uint32_t ip;
        uint16_t port;
        uint8_t bytes[kHeader];
    };

    // `tids`: one fresh random transaction id per server (from the system's generator; the caller makes them)
    void Start(uint64_t now, const std::vector<Server> &servers, const std::vector<Tid> &tids)
    {
        *this = Probe();
        for ( size_t i = 0; i < servers.size() && i < kMaxServers && i < tids.size(); i++ )
        {
            Ask a;
            a.server = servers[i];
            a.tid = tids[i];
            a.skip = servers[i].ip == 0 || servers[i].port == 0;
            asks.push_back(a);
        }
        started = true;
        (void)now;
    }

    // the datagrams due now (each to its server); the verdict once every needed answer came or nothing is left to ask
    void Tick(uint64_t now, std::vector<Out> *out)
    {
        if ( !started || verdict != RUNNING )
            return;
        int active = 0;
        for ( Ask &a : asks )
        {
            if ( a.skip || a.answered || a.gaveUp )
                continue;
            if ( a.sent == 0 )
            {
                if ( active >= (int)kAtOnce || Answers() + active >= 2 )
                    continue;
                a.firstAt = now;
            }
            active++;
            static const uint32_t due[kTries] = {0, 500, 1500};
            if ( a.sent < kTries && now - a.firstAt >= due[a.sent] )
            {
                Out o;
                o.ip = a.server.ip;
                o.port = a.server.port;
                EncodeRequest(a.tid, o.bytes);
                out->push_back(o);
                a.sent++;
                requests++;
            }
            else if ( a.sent >= kTries && now - a.firstAt >= kGiveUpMs )
            {
                a.gaveUp = true;
                active--;
            }
        }
        Decide();
    }

    // a datagram from ip:port (host order). True when it was a STUN answer to one of this probe's requests (taken or
    // refused); false: not for the probe (the caller treats it as it would otherwise)
    bool OnPacket(uint32_t ip, uint16_t port, const uint8_t *d, size_t len)
    {
        if ( !started )
            return false;
        for ( Ask &a : asks )
        {
            if ( a.skip || a.sent == 0 || a.server.ip != ip || a.server.port != port )
                continue;   // only from the address and port a request went to
            uint32_t mip = 0;
            uint16_t mport = 0;
            const Parse r = DecodeResponse(d, len, a.tid, &mip, &mport);
            if ( r == P_NOT_STUN || r == P_OTHER_TID )
                continue;
            if ( r == P_OK && !a.answered && !a.gaveUp && verdict == RUNNING )
            {
                a.answered = true;
                a.ip = mip;
                a.port = mport;
                Decide();
            }
            else
                refused++;
            return true;
        }
        return false;
    }

    Verdict Result() const { return verdict; }
    bool Started() const { return started; }
    // the outside address (OK and ONE: the first answer; CHANGES: the first answer, for the log only)
    uint32_t Ip() const { return firstIp; }
    uint16_t Port() const { return firstPort; }
    uint16_t OtherPort() const { return secondPort; }   // CHANGES: the second server's port
    uint32_t Requests() const { return requests; }
    uint32_t Refused() const { return refused; }
    int Answers() const
    {
        int n = 0;
        for ( const Ask &a : asks )
            n += a.answered ? 1 : 0;
        return n;
    }
    // a server this probe asks (its replies are the probe's): the transport takes such datagrams out first
    bool Asked(uint32_t ip, uint16_t port) const
    {
        for ( const Ask &a : asks )
            if ( !a.skip && a.sent && a.server.ip == ip && a.server.port == port )
                return true;
        return false;
    }

private:
    struct Ask
    {
        Server server;
        Tid tid;
        bool skip = false, answered = false, gaveUp = false;
        uint32_t sent = 0;
        uint64_t firstAt = 0;
        uint32_t ip = 0;
        uint16_t port = 0;
    };

    void Decide()
    {
        if ( verdict != RUNNING )
            return;
        const Ask *first = nullptr, *second = nullptr;
        bool open = false;
        for ( const Ask &a : asks )
        {
            if ( a.answered )
            {
                if ( !first )
                    first = &a;
                else if ( !second )
                    second = &a;
            }
            else if ( !a.skip && !a.gaveUp )
                open = true;
        }
        if ( first )
        {
            firstIp = first->ip;
            firstPort = first->port;
        }
        if ( second )
        {
            secondPort = second->port;
            verdict = (second->ip == first->ip && second->port == first->port) ? OK : CHANGES;
        }
        else if ( !open )
            verdict = first ? ONE : NONE;
    }

    std::vector<Ask> asks;
    bool started = false;
    Verdict verdict = RUNNING;
    uint32_t firstIp = 0, requests = 0, refused = 0;
    uint16_t firstPort = 0, secondPort = 0;
};

}
}

#endif
