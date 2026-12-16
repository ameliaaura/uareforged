#ifndef UA_NET_HELPER_H
#define UA_NET_HELPER_H

// The co-op host's router helper: an option the host turns on by choice (Off by default, remembered in the host's
// profile). While the host holds a co-op session open, the home router is asked over UPnP to forward the game's UDP
// port to this computer. Only the home network's router is asked: the default gateway of this computer's own home
// network link, found in its routing data; nothing goes to any other address, no name is ever looked up, no outside
// service is asked. The lobby shows the port and the addresses a friend types: the home network's always, the internet
// one only as the router itself reports it.
//
// 2026-12-06: adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the order of the router
// exchange (find the router, read its addresses, add the mapping, delete it when the session ends) and the private
// address ranges. What is done differently, and why:
//   - opt-in, per host (theirs asked every router on every host start);
//   - no outside lookup of the internet address (theirs asked a web service): only what the router reports is shown,
//     as a report (not tested from outside), with a plain warning when that address is private or carrier-grade;
//   - only the default gateway of the home link is talked to (the search stays on that link, every address the router
//     names must be that gateway's numeric address);
//   - every exchange has absolute deadlines and size limits (src/net_helper_net.cpp), a question ends by its own
//     deadline on the worker;
//   - "forwarded" only after the router's entry was read back: UDP, the port asked, this computer, enabled, a finite
//     lease, and our own marker in its description; a finite lease (renewed halfway while hosting), never a permanent
//     mapping;
//   - an existing rule for the port (another device's, or this computer's but not ours) is reported and left alone;
//     only a rule read back with our marker is renewed or deleted; anything unsure is left to the lease (2026-12-10: a
//     rule an earlier run of this game left for this computer and port, after a crash, is taken over: Leftover).
//
// This header holds the decisions without any network (tests/net_helper_test.cpp): the address classes, the strict
// address parser, the router's answer turned into a state, the read-back verdict, the lifecycle with its generations,
// and which texts the lobby shows. The exchange is src/net_helper_upnp.cpp over a transport (src/net_helper_net.cpp:
// sockets; a stand-in for tests); the worker is src/net_helper_worker.h, the lobby's side src/net_helper_game.cpp.

#include <cstdint>
#include <cstdio>
#include <string>

#include "locale/strid.h"

namespace NetHelp
{
// ---- what the player sees ----
enum State : uint8_t
{
    ST_OFF = 0,        // the option is off (or no session is hosted)
    ST_ASKING,         // the router is being asked
    ST_FORWARDED,      // the router's entry was read back: ours, as asked
    ST_REFUSED,        // a router answered but refused
    ST_NO_ROUTER,      // no router with UPnP on the home link
    ST_TIMED_OUT,      // no answer within the time limit
    ST_TAKEN,          // the router forwards this port to another device already
    ST_UNAVAILABLE,    // this build has no router helper (the Quest app)
    ST_UNVERIFIED,     // the router said yes, but the entry could not be read back as asked
    ST_EXISTING,       // the router has a rule for this port to this computer that is not ours: left alone
    ST_NOT_CONFINED    // the exchange could not be pinned to the home interface (or the gateway is not directly on
                       // it): nothing was sent
};

// ---- addresses ----
enum AddrKind : uint8_t
{
    ADDR_NONE = 0,     // empty or not a dotted IPv4 address
    ADDR_PUBLIC,       // reachable from the internet as far as the address itself says
    ADDR_PRIVATE,      // 10/8, 172.16/12, 192.168/16
    ADDR_SHARED,       // 100.64/10 (carrier-grade NAT)
    ADDR_OTHER         // 0/8, loopback, link-local, multicast, the reserved and documentation ranges: never given out
};

inline bool ParseIPv4(const std::string &s, uint8_t out[4])
{
    if ( s.empty() || s.size() > 15 )
        return false;
    int part = 0, digits = 0;
    unsigned v = 0;
    for ( size_t i = 0; i <= s.size(); i++ )
    {
        const char c = i < s.size() ? s[i] : '.';
        if ( c >= '0' && c <= '9' )
        {
            if ( digits == 1 && v == 0 )
                return false;   // no leading zeros (an octal reading would differ)
            v = v * 10 + (unsigned)(c - '0');
            if ( ++digits > 3 || v > 255 )
                return false;
        }
        else if ( c == '.' )
        {
            if ( digits == 0 || part > 3 )
                return false;
            out[part++] = (uint8_t)v;
            v = 0;
            digits = 0;
        }
        else
            return false;
    }
    return part == 4;
}

// an address as a number (host order: a.b.c.d = a << 24 | ...); 0 when it is not a dotted IPv4 address
inline uint32_t IPv4Value(const std::string &s)
{
    uint8_t b[4];
    if ( !ParseIPv4(s, b) )
        return 0;
    return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
}

inline std::string IPv4Text(uint32_t v)
{
    char t[16];
    snprintf(t, sizeof(t), "%u.%u.%u.%u", (unsigned)(v >> 24), (unsigned)(v >> 16 & 255), (unsigned)(v >> 8 & 255), (unsigned)(v & 255));
    return t;
}

// Test builds and tests only: the stand-in router (src/net_helper_standin.h) reports an address from the documentation
// range 203.0.113.0/24 as its internet address (no real address in the code). While a stand-in answers, that one range
// counts as public so the game treats the stand-in's answer as a real router's; never switched on otherwise.
inline bool &StandInExternalPublic()
{
    static bool on = false;
    return on;
}

inline AddrKind Classify(const std::string &ip)
{
    uint8_t b[4];
    if ( !ParseIPv4(ip, b) )
        return ADDR_NONE;
    if ( b[0] == 10 || (b[0] == 172 && b[1] >= 16 && b[1] < 32) || (b[0] == 192 && b[1] == 168) )
        return ADDR_PRIVATE;
    if ( b[0] == 100 && b[1] >= 64 && b[1] < 128 )
        return ADDR_SHARED;
    if ( b[0] == 0 || b[0] == 127 || (b[0] == 169 && b[1] == 254) || b[0] >= 224 || (b[0] == 192 && b[1] == 0 && b[2] == 0)
         || (b[0] == 198 && (b[1] & 0xFE) == 18)
         // the documentation ranges (192.0.2/24, 198.51.100/24, 203.0.113/24): never a real router's address
         || (b[0] == 192 && b[1] == 0 && b[2] == 2) || (b[0] == 198 && b[1] == 51 && b[2] == 100) || (b[0] == 203 && b[1] == 0 && b[2] == 113) )
        return (StandInExternalPublic() && b[0] == 203 && b[1] == 0 && b[2] == 113) ? ADDR_PUBLIC : ADDR_OTHER;
    return ADDR_PUBLIC;
}

// ---- the one parser for the router's addresses ----
// "http://" a dotted IPv4 address [":" port] then a path starting with "/" (or nothing: "/"). Nothing else: no user
// part, no name, no IPv6, no percent signs or spaces in the address, no query or fragment characters before the path,
// at most 255 characters, printable ASCII only. Used for every address the router names, before anything goes to it.
struct HttpUrl
{
    uint32_t ip = 0;
    uint16_t port = 80;
    std::string path = "/";
};

inline bool ParseHttpUrl(const std::string &url, HttpUrl *out)
{
    const std::string scheme = "http://";
    if ( url.size() > 255 || url.compare(0, scheme.size(), scheme) != 0 )
        return false;
    for ( char c : url )
        if ( (unsigned char)c <= 32 || (unsigned char)c >= 127 || c == '#' )
            return false;   // (no fragment either: nothing after the path)
    size_t at = scheme.size();
    size_t end = at;
    while ( end < url.size() && ((url[end] >= '0' && url[end] <= '9') || url[end] == '.') )
        end++;
    HttpUrl u;
    u.ip = IPv4Value(url.substr(at, end - at));
    if ( !u.ip )
        return false;
    if ( end < url.size() && url[end] == ':' )
    {
        size_t p = end + 1;
        unsigned port = 0;
        if ( p < url.size() && url[p] == '0' )
            return false;   // a port in its one plain form (no leading zero)
        while ( p < url.size() && url[p] >= '0' && url[p] <= '9' && p - end <= 5 )
            port = port * 10 + (unsigned)(url[p++] - '0');
        if ( p == end + 1 || p - end > 6 || port == 0 || port > 65535 )
            return false;
        u.port = (uint16_t)port;
        end = p;
    }
    if ( end == url.size() )
        u.path = "/";
    else if ( url[end] == '/' )
        u.path = url.substr(end);
    else
        return false;
    *out = u;
    return true;
}

// an address of the router's description or control: true only for that very gateway
inline bool OnGateway(const std::string &url, uint32_t gateway, HttpUrl *out = nullptr)
{
    HttpUrl u;
    if ( !gateway || !ParseHttpUrl(url, &u) || u.ip != gateway )
        return false;
    if ( out )
        *out = u;
    return true;
}

// the only WAN connection services the helper talks to (their type goes into a request's header and XML)
inline bool WanService(const std::string &urn)
{
    return urn == "urn:schemas-upnp-org:service:WANIPConnection:1" || urn == "urn:schemas-upnp-org:service:WANIPConnection:2" ||
           urn == "urn:schemas-upnp-org:service:WANPPPConnection:1";
}

// a control address as the description gives it (absolute, or relative to the base or to the description's own
// address), made absolute; the result is checked with OnGateway like any other
inline std::string JoinUrl(const std::string &base, const std::string &ref)
{
    if ( ref.compare(0, 7, "http://") == 0 || ref.compare(0, 8, "https://") == 0 )
        return ref;
    const size_t hostEnd = base.find('/', base.compare(0, 7, "http://") == 0 ? 7 : 0);
    const std::string root = hostEnd == std::string::npos ? base : base.substr(0, hostEnd);
    if ( !ref.empty() && ref[0] == '/' )
        return root + ref;
    std::string dir = hostEnd == std::string::npos ? std::string("/") : base.substr(hostEnd);
    dir = dir.substr(0, dir.find_last_of('/') + 1);
    return root + dir + ref;
}

// ---- the router's answer to one question (the worker fills it in) ----
enum Answer : uint8_t
{
    ANS_OK = 0,        // the mapping is in place and read back as ours
    ANS_NO_ROUTER,     // no home link with a gateway, nobody answered, or no usable gateway service
    ANS_REFUSED,       // the router refused (or could not say whether the port is free: nothing added)
    ANS_TAKEN,         // the port is forwarded to another device already
    ANS_EXISTING,      // a rule for the port to this computer that is not ours: left alone
    ANS_UNVERIFIED,    // the router said yes, the read-back did not show our entry as asked
    ANS_TIMED_OUT,     // the question's deadline passed (whatever it added is cleaned up, or left to the lease)
    ANS_LOST,          // a renewal: the entry is not ours any more, or this computer's address changed
    ANS_CANCELLED,     // the question was given up before it finished
    ANS_NOT_CONFINED   // the sockets could not be pinned to the home interface: nothing was sent
};

struct Reply
{
    Answer answer = ANS_NO_ROUTER;
    std::string lan;           // this computer's address on the home link
    std::string external;      // the router's internet address as it reports it (empty: none or not a valid address)
    uint32_t leaseSecs = 0;    // the lease read back
};

inline State StateOf(Answer a)
{
    switch ( a )
    {
    case ANS_OK: return ST_FORWARDED;
    case ANS_REFUSED: return ST_REFUSED;
    case ANS_TAKEN: return ST_TAKEN;
    case ANS_EXISTING: return ST_EXISTING;
    case ANS_UNVERIFIED: return ST_UNVERIFIED;
    case ANS_TIMED_OUT: return ST_TIMED_OUT;
    case ANS_CANCELLED: return ST_OFF;
    case ANS_LOST: return ST_ASKING;
    case ANS_NOT_CONFINED: return ST_NOT_CONFINED;
    case ANS_NO_ROUTER:
    default: return ST_NO_ROUTER;
    }
}

// ---- times and limits ----
const uint32_t kSearchMs = 2000;         // the router search on the home link
const uint32_t kAskLimitMs = 8000;       // the whole question: the worker ends it by then ("no answer in time")
const uint32_t kExchangeMs = 3000;       // one HTTP exchange at most (connect, send, the whole reply)
const uint32_t kRemoveMs = 1500;         // a removal (read back, delete) at most; unsure: left to the lease
const uint32_t kLeaseSecs = 900;         // the lease asked for: a crash leaves the port open for 15 minutes at most
const uint32_t kLeaseSlackSecs = 60;     // a read-back lease may be this much longer than asked (routers round up)
const uint32_t kQuitWaitMs = 2000;       // at quit: the longest wait for the router to remove the mapping
static_assert(kRemoveMs + 300 <= kQuitWaitMs, "a removal (or the reconciliation after a given-up add) fits the quit wait");
const size_t kMaxAnswers = 16;           // search answers taken at most (more are not read)
const size_t kMaxDatagram = 2048;        // a search answer's size at most
const size_t kHeaderCap = 8192;          // an HTTP reply's header at most
const size_t kDescCap = 65536;           // the router's description at most
const size_t kSoapCap = 16384;           // a control reply at most

// when to renew a mapping accepted at okMs with a lease of leaseSecs: halfway
inline uint32_t RenewAtMs(uint32_t okMs, uint32_t leaseSecs)
{
    const uint32_t half = (leaseSecs ? leaseSecs : kLeaseSecs) * 500u;
    return okMs + half;
}

// ---- the read-back of the router's entry for our port ----
struct Entry
{
    std::string client;        // NewInternalClient
    long internalPort = -1;    // NewInternalPort
    std::string enabled;       // NewEnabled ("1")
    long lease = -1;           // NewLeaseDuration (0: permanent)
    std::string description;   // NewPortMappingDescription
};

enum Verdict : uint8_t
{
    V_OURS = 0,        // our marker, this computer, our port, enabled, a finite lease no longer than asked (+ slack)
    V_OURS_BAD,        // our marker, this computer and port, but disabled or a permanent / longer lease: ours, unusable
    V_OTHER_DEVICE,    // a rule for another device
    V_NOT_OURS         // a rule for this computer without our marker (or another port): not ours
};

inline Verdict Judge(const Entry &e, const std::string &client, uint16_t port, const std::string &marker, uint32_t askedLease)
{
    if ( e.client != client )
        return V_OTHER_DEVICE;
    if ( e.internalPort != (long)port || marker.empty() || e.description != marker )
        return V_NOT_OURS;
    if ( e.enabled != "1" || e.lease <= 0 || e.lease > (long)(askedLease + kLeaseSlackSecs) )
        return V_OURS_BAD;
    return V_OURS;
}

// our marker: the game's name and a number of this mapping (a rule set up by anyone else never carries it)
inline std::string Marker(uint32_t token)
{
    char t[40];
    snprintf(t, sizeof(t), "UA Reforged co-op %08x", (unsigned)token);
    return t;
}

// a description in our marker's exact form (any number): a rule an earlier run of this game set up
inline bool IsMarker(const std::string &description)
{
    const std::string prefix = "UA Reforged co-op ";
    if ( description.size() != prefix.size() + 8 || description.compare(0, prefix.size(), prefix) != 0 )
        return false;
    for ( size_t i = prefix.size(); i < description.size(); i++ )
        if ( !((description[i] >= '0' && description[i] <= '9') || (description[i] >= 'a' && description[i] <= 'f')) )
            return false;
    return true;
}

// An earlier run's rule, left behind when that game ended without removing it (a crash, a killed game): our marker's
// form, this computer, this port (the entry asked for is UDP). Taken over on a new question: added again with the new
// marker and lease, then read back, renewed and removed like any rule of ours. Anything else is left alone.
// What makes this safe: a rule of this form for this computer and port can only be a run that no longer hosts. The
// hosting game opens its UDP port (the transport's socket) before it asks the router, and that socket does not allow
// port sharing (SDLNet_UDP_Open sets no SO_REUSEADDR / SO_REUSEPORT), so a second copy of the game on this computer
// cannot host on the same port at the same time. Keep both: if the router were asked first, or the socket allowed
// sharing, two live copies could take the rule from each other at every question. A renewal never takes over.
inline bool Leftover(const Entry &e, const std::string &client, uint16_t port)
{
    return e.client == client && e.internalPort == (long)port && IsMarker(e.description);
}

// ---- the lifecycle (the frame's side; the worker gets the jobs and keeps the deadlines) ----
enum Job : uint8_t
{
    JOB_NONE = 0,
    JOB_ASK,           // find the router and add the mapping (generation `gen`)
    JOB_REMOVE         // remove the mapping this game added, if the read-back still shows it as ours
};

struct Outcome
{
    bool changed = false;      // what the lobby shows changed
    Job job = JOB_NONE;        // a job for the worker (a lost forwarding is asked for once more)
};

struct Lifecycle
{
    bool option = false;       // the host's choice
    bool hosting = false;      // a co-op session is hosted by this game
    bool built = true;         // this build has the router helper
    bool again = false;        // asking once more after the forwarding was lost
    State state = ST_OFF;
    uint32_t gen = 0;          // the current question; answers of an older one are ignored
    Reply last;                // the answer the state came from

    bool Wanted() const { return option && hosting && built; }

    State Shown() const { return !built ? ST_UNAVAILABLE : (Wanted() ? state : ST_OFF); }

    // the option or the session changed: a new question, or the removal (the worker keeps them in order, so a removal
    // queued after a question cleans up whatever that question added)
    Job Set(bool newOption, bool newHosting)
    {
        const bool was = Wanted();
        option = newOption;
        hosting = newHosting;
        if ( !built )
            return JOB_NONE;
        if ( Wanted() && !was )
        {
            gen++;
            state = ST_ASKING;
            again = false;
            last = Reply();
            return JOB_ASK;
        }
        if ( !Wanted() && was )
        {
            gen++;
            state = ST_OFF;
            again = false;
            last = Reply();
            return JOB_REMOVE;   // (the worker removes only what it holds; nothing held: nothing sent)
        }
        return JOB_NONE;
    }

    // an answer of question `g` (the worker's own answer by its deadline, or a renewal's), whenever the frame reads it
    Outcome Answered(uint32_t g, const Reply &r)
    {
        Outcome o;
        if ( g != gen || !Wanted() || r.answer == ANS_CANCELLED )
            return o;   // an old question (given up, or the option went off since): its mapping is removed by then
        if ( r.answer == ANS_LOST )
        {
            if ( state != ST_FORWARDED )
                return o;
            // the forwarding stopped (renewal refused, entry gone, address changed): not shown as forwarded any more,
            // asked once more on the home link
            gen++;
            state = ST_ASKING;
            again = true;
            last = Reply();
            o.changed = true;
            o.job = JOB_ASK;
            return o;
        }
        if ( state != ST_ASKING && state != ST_FORWARDED )
            return o;
        const State s = StateOf(r.answer);
        o.changed = s != state || r.external != last.external || r.lan != last.lan || again;
        state = s;
        again = false;
        last = r;
        return o;
    }
};

// ---- the texts ----
// One lobby view of the helper: the row's value, and the lines under the list while the row is selected (the first:
// the home-network address and the port; the second: what it does or the state; the third: what to do, the internet
// address the router reports, or the warning). Each line is a text id and its argument (a port or an address).
struct Line
{
    int id = 0;                // Locale::ADV_*, 0 = no line
    bool port = false;         // its argument is the port (%d) ...
    bool address = false;      // ... or an address (%s); an id with both takes the address, then the port
    bool error = false;        // drawn as a warning
};

struct View
{
    int value = 0;             // the row's value (Locale::ADV_*)
    Line top, save, state, advice;   // (save: the choice could not be saved in the profile)
    bool externalShown = false;
};

inline View Describe(State s, const std::string &external, bool again = false, bool saveFailed = false)
{
    using namespace Locale;
    View v;
    v.top.id = ADV_UPNP_ADDRESSES;
    v.top.address = v.top.port = true;
    if ( saveFailed )
    {
        v.save.id = ADV_UPNP_SAVE_FAILED;
        v.save.error = true;
    }
    switch ( s )
    {
    case ST_OFF:
        v.value = ADV_VAL_OFF;
        v.state.id = ADV_UPNP_TIP;
        v.state.port = true;
        break;
    case ST_ASKING:
        v.value = ADV_UPNP_ASKING;
        v.state.id = again ? ADV_UPNP_MSG_AGAIN : ADV_UPNP_MSG_ASKING;
        v.state.port = !again;
        break;
    case ST_FORWARDED:
    {
        v.value = ADV_UPNP_FORWARDED;
        v.state.id = ADV_UPNP_MSG_FORWARDED;
        v.state.port = true;
        const AddrKind k = Classify(external);
        if ( k == ADDR_PUBLIC )
        {
            v.advice.id = ADV_UPNP_MSG_INTERNET;   // what the router reports, not tested from outside
            v.advice.address = true;
            v.externalShown = true;
        }
        else if ( k == ADDR_PRIVATE || k == ADDR_SHARED )
        {
            v.advice.id = ADV_UPNP_MSG_PRIVATE;
            v.advice.address = true;
            v.advice.error = true;
            v.externalShown = true;
        }
        else
            v.advice.id = ADV_UPNP_MSG_NO_EXTERNAL;
        break;
    }
    case ST_REFUSED:
        v.value = ADV_UPNP_REFUSED;
        v.state.id = ADV_UPNP_MSG_REFUSED;
        v.state.port = v.state.error = true;
        break;
    case ST_NO_ROUTER:
        v.value = ADV_UPNP_NO_ROUTER;
        v.state.id = ADV_UPNP_MSG_NO_ROUTER;
        v.state.error = true;
        break;
    case ST_TIMED_OUT:
        v.value = ADV_UPNP_TIMED_OUT;
        v.state.id = ADV_UPNP_MSG_TIMED_OUT;
        v.state.error = true;
        break;
    case ST_TAKEN:
        v.value = ADV_UPNP_TAKEN;
        v.state.id = ADV_UPNP_MSG_TAKEN;
        v.state.port = v.state.error = true;
        break;
    case ST_UNVERIFIED:
        v.value = ADV_UPNP_UNVERIFIED;
        v.state.id = ADV_UPNP_MSG_UNVERIFIED;
        v.state.port = v.state.error = true;
        break;
    case ST_EXISTING:
        v.value = ADV_UPNP_EXISTING;
        v.state.id = ADV_UPNP_MSG_EXISTING;
        v.state.port = v.state.error = true;
        break;
    case ST_NOT_CONFINED:
        v.value = ADV_UPNP_NO_ROUTER;
        v.state.id = ADV_UPNP_MSG_NOT_CONFINED;
        v.state.error = true;
        break;
    case ST_UNAVAILABLE:
        v.value = ADV_UPNP_UNAVAILABLE;
        v.state.id = ADV_UPNP_MSG_BY_HAND;
        v.state.port = true;
        break;
    }
    if ( s == ST_REFUSED || s == ST_NO_ROUTER || s == ST_TIMED_OUT || s == ST_TAKEN || s == ST_UNVERIFIED || s == ST_NOT_CONFINED )
    {
        v.advice.id = ADV_UPNP_MSG_BY_HAND;
        v.advice.port = true;
    }
    return v;
}

inline const char *StateName(State s)
{
    switch ( s )
    {
    case ST_OFF: return "off";
    case ST_ASKING: return "asking the router";
    case ST_FORWARDED: return "forwarded";
    case ST_REFUSED: return "refused";
    case ST_NO_ROUTER: return "no router";
    case ST_TIMED_OUT: return "timed out";
    case ST_TAKEN: return "port taken by another device";
    case ST_UNAVAILABLE: return "not in this build";
    case ST_UNVERIFIED: return "not confirmed by the read-back";
    case ST_EXISTING: return "a rule for this computer that is not ours";
    case ST_NOT_CONFINED: return "not pinned to the home network: nothing sent";
    }
    return "?";
}

// ---- the profile's file: one line "router_port_forwarding 0|1" ----
// a failed save of the choice: shown in the row's panel until a save works or the session ends
struct SaveState
{
    bool failed = false;
    void Saved(bool ok) { failed = !ok; }
    void SessionEnded() { failed = false; }
    bool Failed() const { return failed; }
};

inline bool ParseOption(const std::string &text, bool *on)
{
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t end = text.find('\n', at);
        if ( end == std::string::npos )
            end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        while ( !line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t') )
            line.pop_back();
        const std::string key = "router_port_forwarding ";
        if ( line.compare(0, key.size(), key) == 0 && line.size() == key.size() + 1 && (line.back() == '0' || line.back() == '1') )
        {
            *on = line.back() == '1';
            return true;
        }
    }
    return false;
}

inline std::string FormatOption(bool on)
{
    return std::string("; co-op host: ask the home router (UPnP) to forward the game's port\nrouter_port_forwarding ") + (on ? "1" : "0") + "\n";
}

// ---- the router exchange (src/net_helper_upnp.cpp over a transport; a stand-in in tests) ----
// Every call blocks the worker only, and ends by its own deadline. `cancelled` is polled inside every wait; when it
// says so, a question stops (what it may have added is read back and removed if ours) and answers ANS_CANCELLED.
class Router
{
public:
    virtual ~Router() {}
    // search the home link, read the addresses, check the port, add the mapping of `port` (UDP) for `leaseSecs`, read
    // it back; ends within kAskLimitMs
    virtual Reply Ask(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx) = 0;
    // the half-lease renewal of the mapping held: the home link checked again, the entry read back as ours, renewed,
    // read back again; ANS_LOST when it is not ours any more or this computer's address changed
    virtual Reply Renew(uint16_t port, uint32_t leaseSecs, bool (*cancelled)(void *), void *ctx) = 0;
    // remove the mapping held if a read-back shows it still ours (within kRemoveMs); true when one was removed
    virtual bool Remove() = 0;
    // a mapping this object added (or may have added) and has not removed
    virtual bool Holds() const = 0;
    // one line about the last exchange for the log (no addresses)
    virtual std::string Note() const = 0;
};

} // namespace NetHelp

#endif
