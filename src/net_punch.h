#ifndef UA_NET_PUNCH_H
#define UA_NET_PUNCH_H

// Joining over the internet without router setup: the STUN servers asked, and looking their names up off the game's
// thread (src/netlib/stun.h asks them, src/coop_page.cpp drives the lobby rows).
//
// The defaults are three public STUN servers of three different operators, asked in this order; two answers are
// compared (src/netlib/stun.h Probe), so they come from two independent operators unless one of them does not answer.
// A player may replace the list with the profile's settings file coopstun.def (ServersFromText): lines
// "server <name>:<port>", at most eight, ';' starts a comment. Only STUN Binding requests are sent to them.
// STUN is IPv4 only. The IPv6 candidate uses the address bound by the join socket.

#include <cstdint>
#include <memory>
#include <string>
#include <algorithm>
#include <vector>

#include "netlib/stun.h"

namespace NetPunch
{

struct ServerName
{
    std::string host;
    uint16_t port = 0;
};

enum : uint32_t
{
    kMaxServers = 8,
    kGuestWaitMs = 120000,   // a guest waits this long for the host's player to paste its reply code (2 minutes; it was
                             // 5: a host whose game has closed cannot be told from one behind a closed router, so the wait
                             // is short, counted down on the screen, and says what an unanswered code most likely means)
    kGuestQuietHintMs = 45000, // ... nothing from the host's game this long after the reply code was shown: the guest is told
                               // that a host that quit sends nothing (Esc stops the wait)
    kGuestStunAfterMs = 1500, // ... and asks STUN only when the host did not answer directly by then (a forwarded host)
    // the host keeps its outside port (some routers forget a mapping after less than 25 s): while an internet invite is
    // out or a friend's way is open, one STUN server is asked every kStunAliveMs from the session's socket; the full check
    // (two servers compared) stays every kStunFullMs. Asked for at most kStunKeepForMs after the invite was last copied
    kStunAliveMs = 10000,
    kStunFullMs = 25000,
    kStunKeepForMs = 30 * 60 * 1000,
};

// what the host asks now to keep its outside port (KeepAsk): nothing, one server (keep-alive), or the full check.
// inviteOut: an internet invite is out (a free seat, the outside address known); exchangeOpen: a friend's way was
// opened (open, or failed and may be tried again) since; opening: datagrams to a friend are going out right now (they keep
// the mapping themselves); sinceInvite: since the invite was last copied (or the session opened); sinceFull / sinceAny:
// since the last full check / the last ask of either kind
enum Keep { KEEP_NONE, KEEP_ONE, KEEP_FULL };

inline Keep KeepAsk(bool inviteOut, bool exchangeOpen, bool opening, uint32_t sinceInvite, uint32_t sinceFull, uint32_t sinceAny)
{
    if ( opening || (!exchangeOpen && (!inviteOut || sinceInvite >= kStunKeepForMs)) )
        return KEEP_NONE;
    if ( sinceFull >= kStunFullMs )
        return KEEP_FULL;
    return sinceAny >= kStunAliveMs ? KEEP_ONE : KEEP_NONE;
}

// The host's keep-alive as the lobby feeds it (src/coop_page.cpp HostPunchFrame): what keeps it going and what stops it.
//  - An invite is out only from a successful internet copy (the invite message or the bare code), for kStunKeepForMs:
//    hosting alone, or a copy that failed, keeps nothing alive.
//  - A friend's exchange keeps it going while it opens and for kExchangeKeepMs after its last change (a way that opened
//    or failed is not "open" forever: the friend got in, gave up or tries again within that time).
//  - A start that sends nothing (StartFailed) is not tried every frame: it backs off 10 s, 20 s, 40 s, then each 60 s.
//  - A keep-alive whose one server names another address (Changed) asks the full check at once; until a full check
//    agrees, the address is unconfirmed (not shown or copied as agreed). A full check that failed or got no answer is
//    tried again at the full check's pace while something is out (never given up for good while an invite is out).
//  - A copy made when the last answer is older than kStunFreshMs (or unconfirmed) asks the full check first
//    (CopyNeedsCheck): an idle mapping may have expired, so the copy waits for the new answer.
// No engine (tests/punch_test.cpp Keeper).
enum
{
    kExchangeKeepMs = kGuestWaitMs,   // a friend's exchange counts this long after its last change
    kStunFreshMs = 20000,             // an answer this old is checked again before an invite is copied
    kStunBackoffMaxMs = 60000,
};

struct Keeper
{
    bool copied = false;          // a successful internet copy was made in this session
    uint32_t copyAt = 0;          // ... the last one
    bool exchanged = false;       // a friend's exchange changed state in this session
    uint32_t exchangeAt = 0;      // ... the last change
    bool answered = false;        // a probe answered with an address
    uint32_t answerAt = 0;        // ... the last time
    bool unconfirmed = false;     // a keep-alive named another address; no full check agreed since
    bool fullDue = false;         // a full check is wanted now (a changed answer, a copy waiting for a fresh one)
    int failures = 0;             // starts in a row that sent nothing
    uint32_t failAt = 0;
    uint32_t fullAt = 0, askedAt = 0;

    void Copied(uint32_t now)
    {
        copied = true;
        copyAt = now;
    }
    void Exchange(uint32_t now)
    {
        exchanged = true;
        exchangeAt = now;
    }
    bool ExchangeActive(uint32_t now, bool opening) const
    {
        return opening || (exchanged && now - exchangeAt < (uint32_t)kExchangeKeepMs);
    }
    bool InviteActive(uint32_t now, bool freeSeat) const
    {
        return freeSeat && copied && now - copyAt < (uint32_t)kStunKeepForMs;
    }
    // a copy of an internet invite now must first ask the full check
    bool CopyNeedsCheck(uint32_t now) const
    {
        return unconfirmed || !answered || now - answerAt >= (uint32_t)kStunFreshMs;
    }
    void WantFull() { fullDue = true; }

    Keep Ask(uint32_t now, bool freeSeat, bool opening) const
    {
        if ( failures > 0 )
        {
            const uint32_t wait = std::min((uint32_t)kStunBackoffMaxMs, (uint32_t)kStunAliveMs << std::min(failures - 1, 3));
            if ( now - failAt < wait )
                return KEEP_NONE;
        }
        if ( fullDue )
            return KEEP_FULL;   // (even while datagrams go out: the address they and the invite use is in doubt)
        const bool invite = InviteActive(now, freeSeat);
        const bool exchange = ExchangeActive(now, opening) && !opening;
        return KeepAsk(invite, exchange, opening, invite ? now - copyAt : kStunKeepForMs, now - fullAt, now - askedAt);
    }
    void Started(uint32_t now, bool full)
    {
        failures = 0;
        askedAt = now;
        if ( full )
        {
            fullAt = now;
            fullDue = false;
        }
    }
    void StartFailed(uint32_t now)
    {
        failures++;
        failAt = now;
    }
    // a probe's end: `full` the full check, `gotAddress` it named an address (OK or ONE), `same` that address is the one
    // held. True: the held address is to be replaced by the answer (a keep-alive's new one stays unconfirmed until a full
    // check names an address)
    bool Answer(uint32_t now, bool full, bool gotAddress, bool same)
    {
        if ( !gotAddress )
            return false;   // (no answer, or servers that disagree: a full check is asked again at its pace)
        answered = true;
        answerAt = now;
        if ( full )
        {
            unconfirmed = false;
            return true;
        }
        if ( !same )
        {
            unconfirmed = true;   // the full check at once; meanwhile the address is not agreed
            fullDue = true;
        }
        return !same;
    }
};

inline std::vector<ServerName> DefaultServers()
{
    return {
        {"stun.l.google.com", 19302},                // Google
        {"stun.cloudflare.com", 3478},               // Cloudflare (documented as free to use)
        {"stunserver2025.stunprotocol.org", 3478},   // the STUNTMAN open source project's public server
    };
}

// a host name as the list takes it: letters, digits, dots and dashes, 1..253 characters (also a dotted IPv4 address)
inline bool NameOk(const std::string &h)
{
    if ( h.empty() || h.size() > 253 || h[0] == '.' || h[0] == '-' )
        return false;
    for ( char c : h )
        if ( !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-') )
            return false;
    return true;
}

// The settings file's text as a server list. Every line that is not empty or a comment must be "server <name>:<port>"
// (port 1..65535); others are counted in `bad` and skipped. No server line at all: the defaults (`fromFile` false).
inline std::vector<ServerName> ServersFromText(const std::string &text, int *bad, bool *fromFile)
{
    std::vector<ServerName> out;
    *bad = 0;
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t end = text.find('\n', at);
        if ( end == std::string::npos )
            end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        const size_t semi = line.find(';');
        if ( semi != std::string::npos )
            line.resize(semi);
        while ( !line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t') )
            line.pop_back();
        size_t lead = 0;
        while ( lead < line.size() && (line[lead] == ' ' || line[lead] == '\t') )
            lead++;
        line = line.substr(lead);
        if ( line.empty() )
            continue;
        const std::string key = "server ";
        const size_t colon = line.rfind(':');
        if ( line.compare(0, key.size(), key) != 0 || colon == std::string::npos || colon < key.size() )
        {
            (*bad)++;
            continue;
        }
        size_t hs = key.size();
        while ( hs < line.size() && line[hs] == ' ' )
            hs++;
        const std::string host = line.substr(hs, colon - hs);
        const std::string port = line.substr(colon + 1);
        long p = 0;
        bool digits = !port.empty() && port.size() <= 5;
        for ( char c : port )
            if ( c < '0' || c > '9' )
                digits = false;
        if ( digits )
            p = std::stol(port);
        if ( !NameOk(host) || !digits || p < 1 || p > 65535 || out.size() >= kMaxServers )
        {
            (*bad)++;
            continue;
        }
        ServerName s;
        s.host = host;
        s.port = (uint16_t)p;
        out.push_back(s);
    }
    *fromFile = !out.empty();
    if ( out.empty() )
        out = DefaultServers();
    return out;
}

// Looks the names up on a thread of its own (a name lookup can take seconds); the game's thread asks Done() each frame.
// The thread only writes its own result object, which lives until both sides let go of it, so the page may drop a
// lookup at any time.
class Lookup
{
public:
    void Start(const std::vector<ServerName> &names);
    bool Started() const { return (bool)state; }
    bool Done() const;
    // in the list's order; a name that could not be looked up has address 0 (the probe skips it)
    std::vector<ZNDNet::Stun::Probe::Server> Result() const;
    void Drop() { state.reset(); }

    struct State;

private:
    std::shared_ptr<State> state;
};

// one name looked up as an IPv4 address (host order); false when it has none. Blocking: Lookup's thread only (and tests)
bool ResolveIPv4(const std::string &host, uint32_t *ip);

// The host lobby's line "Can friends reach me?", from what the game already knows (each state says only what is
// known; neither a hand-forwarded port nor this computer's firewall can be seen): the router row's result (its
// forwarding read back, and whether the router's own address is a public one) and this row's STUN answer. Nothing more
// is asked for it. In the order the invite code takes its address (src/coop_page.cpp InviteNow): the router's
// forwarding first, then the outside address the STUN servers saw.
enum Reach
{
    REACH_CHECKING,   // the router or the STUN servers are still being asked: nothing known yet
    REACH_NOAUTO,     // this game opened no way in (friends outside may still come in by a port forwarded by hand, or
                      // a public address: the game cannot know, so the line does not say "home only")
    REACH_ROUTER,     // the router says it forwards the game's port, and its own address is public (not tested from
                      // outside: this computer's firewall may still block)
    REACH_CODES,      // the invite has an outside address for the two-code exchange
    REACH_INNER,      // the router forwards the port, but its own address is private (another router in front)
};

struct ReachFacts
{
    bool routerForwarded = false;   // the router row: the forwarding was read back as ours
    bool routerPublic = false;      // ... and the router's own address is public (not a second router's private one)
    bool routerAsking = false;      // the router row is still asking
    bool punchOn = false;           // Internet without router setup: On
    bool stunOk = false;            // ... and the STUN servers agreed on one outside address and port
    bool ipv6 = false;              // the actual invite includes a global IPv6 address
    bool stunAsking = false;        // ... or they are still being asked
};

inline Reach ReachOf(const ReachFacts &f)
{
    if ( f.routerForwarded && f.routerPublic )
        return REACH_ROUTER;
    if ( f.punchOn && (f.stunOk || f.ipv6) )
        return REACH_CODES;
    if ( f.routerAsking || (f.punchOn && f.stunAsking) )
        return REACH_CHECKING;
    if ( f.routerForwarded )
        return REACH_INNER;
    return REACH_NOAUTO;
}

}

#endif
