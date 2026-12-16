#ifndef UA_LOCAL6_H
#define UA_LOCAL6_H

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "invite_code.h"      // UsableAddress6
#include "netlib/netaddr.h"   // the IPv6 address classes

// This computer's IPv6 addresses: which one the co-op host's invite code carries, and which /64 networks count as the
// host's own home (src/netlib/zndNet.h SetHomeNets6). The platform code (src/local6.cpp) only gathers the facts; these
// rules decide (tests/local6_test.cpp).
//
// The invite code's address (IPV6-DESIGN.md 6.1):
//   - a global address (2000::/3) that a guest can use (InviteCode::UsableAddress6), assigned and not deprecated, on an
//     interface the home-network code may use too (network hardware: no VPN, tunnel or virtual adapter; the same rules
//     as for IPv4, src/invite_code.h);
//   - on the interface the system itself would send from to the internet (its own source-address choice, read without
//     sending anything) when that interface has one; else on any;
//   - a temporary (privacy) address first: the system's choice when it is one, else the first; else the system's choice;
//     else a stable address; an address built from the hardware address (EUI-64) only when no other one is there.
// None: no IPv6 in the code (the host shows today's IPv4 code).
namespace Local6
{

struct Addr
{
    uint8_t ip[16] = {0};
    uint32_t ifindex = 0;
    bool temporary = false;    // a temporary (privacy) address
    bool deprecated = false;   // its preferred lifetime is over (still works for what uses it, not for new things)
    bool ready = true;         // assigned: not tentative, duplicated or detached
    bool eligibleLink = false; // on network hardware (the home-network code's interface rules)
};

inline bool Candidate(const Addr &a)
{
    return a.ready && !a.deprecated && a.eligibleLink && ZNDNet::Addr6::Global(a.ip) && InviteCode::UsableAddress6(a.ip, 1);
}

// the address for the invite code; false: none. `system`: the system's own source-address choice (may be null: none)
inline bool Pick(const Addr *system, const std::vector<Addr> &list, Addr *out)
{
    // the system's choice as one of the list (its flags and interface come from there)
    const Addr *sys = nullptr;
    if ( system )
        for ( const Addr &a : list )
            if ( memcmp(a.ip, system->ip, 16) == 0 )
                sys = &a;
    std::vector<const Addr *> c;
    for ( const Addr &a : list )
        if ( Candidate(a) && (!sys || a.ifindex == sys->ifindex) )
            c.push_back(&a);
    if ( c.empty() )
        for ( const Addr &a : list )
            if ( Candidate(a) )
                c.push_back(&a);
    if ( c.empty() )
        return false;
    const bool sysCand = sys && Candidate(*sys);
    const Addr *pick = nullptr;
    if ( sysCand && sys->temporary )
        pick = sys;
    for ( size_t i = 0; !pick && i < c.size(); i++ )
        if ( c[i]->temporary )
            pick = c[i];
    if ( !pick && sysCand && !ZNDNet::Addr6::Eui64(sys->ip) )
        pick = sys;
    for ( size_t i = 0; !pick && i < c.size(); i++ )
        if ( !ZNDNet::Addr6::Eui64(c[i]->ip) )
            pick = c[i];
    if ( !pick )
        pick = c[0];   // only addresses built from the hardware address
    *out = *pick;
    return true;
}

// the /64 networks of this computer's global and unique-local addresses on network hardware (also deprecated ones: a
// guest on the same network may still use them); at most 16, no repeats. A source in one of them is a home source.
inline std::vector<uint64_t> HomeNets(const std::vector<Addr> &list)
{
    std::vector<uint64_t> nets;
    for ( const Addr &a : list )
    {
        if ( !a.eligibleLink || !(ZNDNet::Addr6::Global(a.ip) || ZNDNet::Addr6::UniqueLocal(a.ip)) )
            continue;
        uint64_t n = 0;
        for ( int i = 0; i < 8; i++ )
            n = n << 8 | a.ip[i];
        bool seen = false;
        for ( uint64_t m : nets )
            seen = seen || m == n;
        if ( !seen && nets.size() < 16 )
            nets.push_back(n);
    }
    return nets;
}

// The platform's facts (src/local6.cpp): every IPv6 address of this computer with its flags, and the system's own
// source-address choice for the internet (a UDP socket connected to 2001:db8::1 port 9: nothing is sent). False: no
// IPv6 here at all. Android: the system's choice only (no interface flags): used when it is a global address not built
// from the hardware address.
bool Gather(std::vector<Addr> *list, Addr *system, bool *haveSystem, std::string *why);

// The source address the system would use to reach `to` (nothing is sent); false: no IPv6 route there.
bool RouteTo(const ZNDNet::NetAddr &to, ZNDNet::NetAddr *src);
// Resolve a validated computer name once. Each family gets at most one candidate.
bool ResolveName(const std::string &name, uint16_t port, ZNDNet::NetAddr *four, ZNDNet::NetAddr *six);

}

#endif
