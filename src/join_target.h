#ifndef UA_JOIN_TARGET_H
#define UA_JOIN_TARGET_H

#include <algorithm>
#include <string>

#include "coop_campaign.h"   // AddressOk, AddressHost: the address box's typing rules
#include "invite_code.h"
#include "netlib/netsecure.h"   // HomeSource: an internet code's outside address may carry another port

// Join a mission: what the box holds, as the host to connect to. The player chooses the box's mode:
//   - Host address: IPv6 literal, IPv4 address or name, with one exception: a text that
//     reads as an invite code that may hold a join key (CodeLike: a valid code, or an internet code's shape with a typo)
//     is read as a code,
//     exactly as in invite code mode, and never as a name or an address. Such a text may hold a hosted game's join key,
//     so it must never be looked up as a host name (that would send it to a name server), connected to, or logged.
//   - Invite code: InviteCode::Read only. Every refusal ends here with its reason; the host is set only for a code
//     that decoded to a usable address of the game's port (an internet code with an outside address: any port). No text in this mode ever reaches name lookup or a connect.
//     A keyed code (the internet kind) also gives the join key the join sends; every other way of joining sends none.
// Connects() is the one gate the page asks before it takes the campaign copy, opens the network or connects.
// No dependencies beyond the two headers (tests/invite_code_test.cpp).
namespace JoinTarget
{

enum Kind
{
    ADDRESS,          // an address or a name, as typed (host = the part before an optional ":port")
    CODE,             // an invite code: host = its address as a dotted IPv4 text
    ADDRESS_BAD,      // the address box's text is not one it takes (empty, a character it never took, another port)
    CODE_EMPTY,       // invite code mode, nothing typed
    CODE_BAD,         // a typo: a symbol wrong, missing or extra, a character that is no symbol
    CODE_NEWER,       // a valid code of a kind this game does not know
    CODE_NO_ADDRESS,  // a valid code without a usable address or port
    CODE_OTHER_PORT,  // a valid code for another port than the game's
};

struct Result
{
    Kind kind = ADDRESS_BAD;
    std::string host;   // only for ADDRESS and CODE
    int codePort = 0;   // CODE_OTHER_PORT: the code's port
    int port = 0;       // CODE: the port to join at (the game's, or an internet code's outside port)
    bool keyed = false; // CODE from a keyed code: `key` is the host's join key (send it with the join)
    uint64_t key = 0;
    bool homeOnly = false;   // a valid invite containing only a private IPv4 destination
    bool fromAddressBox = false;   // address mode, but the text read as an invite code (CodeLike): resolved as a code
    bool has6 = false;  // CODE from a code with an IPv6 address: addr6 (its port included) is tried first. An IPv6-only
    ZNDNet::NetAddr addr6;   // code leaves host empty
    uint32_t home = 0;  // CODE from a code with the host's home-network address (an internet code): tried as well, at
                        // the game's port, when this computer is in the same home (src/coop_page.cpp Join)
};

// the symbols of a text that holds only symbols, look-alikes, dashes, spaces, tabs and line ends; -1 for any other text
inline int CodeSymbols(const std::string &t)
{
    int n = 0;
    for ( char c : t )
    {
        if ( c == '-' || c == ' ' || c == '\t' || c == '\r' || c == '\n' )
            continue;
        if ( InviteCode::SymbolValue(c) < 0 )
            return -1;
        n++;
    }
    return n;
}

// Whether a text reads as an invite code that may hold a join key, valid or with a typo (the host part of "host:port"
// counts alone). Only a text of symbols, look-alikes, dashes and blanks, and then only when one of these holds:
//   1. InviteCode::Read calls it a code (OK: a valid home code then simply joins), or an internet code without a usable
//      address (NO_ADDRESS at the internet code's length);
//   2. Read calls it a newer kind, it has 16 or more symbols (a shorter one cannot hold an address and a 40-bit key) and
//      it is bare or grouped like a code (no group longer than 5 symbols);
//   3. 19..21 symbols (the internet code give or take one) without separators, or in four or more groups of 3..9
//      symbols (one dash missing, a symbol more or less);
//   4. four or more groups between separators, every group of 2..5 symbols (an internet code with dropped symbols that
//      kept its dashes; a home code has three groups).
// Computer names keep working as names: "Toms-Mac-mini", "Jonathans-MacBook-Pro", "Toms-MacBook-Pro-2",
// "basement-gaming-tower", "living-room-gaming-pc" and single words have too few symbols, fewer than four groups, a
// group longer than 9 or one of 1 or 2 symbols. A home code with a typo is looked up as a name, as before invite codes
// (it holds no key). Not caught: an internet code with two of its dashes missing and a slip, or with two symbols
// dropped and no dashes at all; such a text is looked up as a name.
inline bool CodeLike(const std::string &text)
{
    const std::string t = text.substr(0, text.find(':'));
    const int n = CodeSymbols(t);
    if ( n <= 0 )
        return false;
    int groups = 0, run = 0, longest = 0, shortest = 1000;
    for ( size_t i = 0; i <= t.size(); i++ )
    {
        if ( i == t.size() || t[i] == '-' || t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n' )
        {
            if ( run )
            {
                groups++;
                longest = std::max(longest, run);
                shortest = std::min(shortest, run);
            }
            run = 0;
        }
        else
            run++;
    }
    InviteCode::Code c;
    const InviteCode::Result r = InviteCode::Read(t, &c);
    if ( r == InviteCode::OK || (r == InviteCode::NO_ADDRESS && (n == InviteCode::kSymbolsKeyed || n == InviteCode::kSymbols6 ||
                                                                 n == InviteCode::kSymbolsBoth || n == InviteCode::kSymbolsHome ||
                                                                 n == InviteCode::kSymbolsHome6)) )
        return true;
    // an IPv6 code with a typo: 39 symbols or more, bare or in groups of at most 9 (no name of the game's boxes is that
    // long in such symbols alone)
    if ( n >= InviteCode::kSymbols6 - 1 && (groups == 1 || longest <= 9) )
        return true;
    if ( r == InviteCode::NEWER && n >= 16 && (groups == 1 || longest <= 5) )
        return true;
    if ( n >= InviteCode::kSymbolsKeyed - 1 && n <= InviteCode::kSymbolsKeyed + 1 &&
         (groups == 1 || (groups >= 4 && shortest >= 3 && longest <= 9)) )
        return true;
    return groups >= 4 && shortest >= 2 && longest <= 5;
}

// A box text as a log line may name it: a text that reads as an invite code by InviteCode::LogText (its kind and its
// addresses masked) or as "a text that reads as an invite code (not logged)"; an address by src/log_mask.h (its kind
// and a mark), a computer name by its length only. Every log line that can carry the join box's text goes through here.
inline std::string LogText(const std::string &text)
{
    if ( text.find(':') != text.rfind(':') || text.find_first_of("[]") != std::string::npos )
    {
        ZNDNet::NetAddr a;
        return ZNDNet::ParseHostPort(text, &a) && a.Is6() ? LogMask::V6(a.ip, a.Port()) : "an incomplete address";
    }
    if ( !CodeLike(text) )
    {
        if ( text.empty() )
            return "nothing";
        if ( text.find_first_not_of("0123456789.:") == std::string::npos )
            return LogMask::Text(text);
        return LogMask::Full() ? text : "a computer name of " + std::to_string(text.size()) + " characters";
    }
    InviteCode::Code c;
    if ( InviteCode::Read(text.substr(0, text.find(':')), &c) == InviteCode::OK )
        return InviteCode::LogText(text.substr(0, text.find(':')));
    return "a text that reads as an invite code (not logged)";
}

// the join key the join sends (the transport's join secret, src/windp.h SetJoinSecret): the keyed code's, else none
inline std::string JoinKey(const Result &r)
{
    return r.kind == CODE && r.keyed ? InviteCode::KeyText(r.key) : std::string();
}

inline bool Connects(const Result &r)
{
    return (r.kind == ADDRESS || r.kind == CODE) && (!r.host.empty() || r.has6);
}

inline Result Resolve(bool codeMode, const std::string &text, int gamePort)
{
    Result r;
    if ( !codeMode && CodeLike(text) )
    {
        // an invite code in the address box: read as a code, never looked up (it may hold a join key)
        r = Resolve(true, text.substr(0, text.find(':')), gamePort);
        r.fromAddressBox = true;
        return r;
    }
    if ( !codeMode )
    {
        // Parse literals here so a malformed IPv6 address never becomes a DNS lookup.
        // Like a typed IPv4 endpoint, only the game's own port is accepted.
        if ( text.find(':') != text.rfind(':') || text.find_first_of("[]") != std::string::npos )
        {
            ZNDNet::NetAddr a;
            if ( !ZNDNet::ParseHostPort(text, &a) || !a.Is6() || !ZNDNet::PeerAllowed(a) ||
                 (a.Port() && a.Port() != gamePort) || gamePort < 1 || gamePort > 65535 ||
                 !(ZNDNet::Addr6::Global(a.ip) || ZNDNet::Addr6::UniqueLocal(a.ip) || ZNDNet::Addr6::Loopback(a.ip)) )
                return r;
            a.SetPort((uint16_t)gamePort);
            r.kind = ADDRESS;
            r.has6 = true;
            r.addr6 = a;
            return r;
        }
        // IPv4 and host names retain the existing rules.
        std::string host;
        if ( CoopCampaign::AddressOk(text) && CoopCampaign::AddressHost(text, gamePort, &host) )
        {
            r.kind = ADDRESS;
            r.host = host;
        }
        return r;
    }
    bool blank = true;
    for ( char c : text )
        if ( c != ' ' && c != '-' && c != '\t' && c != '\r' && c != '\n' )
            blank = false;
    if ( blank )
    {
        r.kind = CODE_EMPTY;
        return r;
    }
    InviteCode::Code c;
    switch ( InviteCode::Read(text, &c) )
    {
    case InviteCode::OK:
        if ( c.has6 )
        {
            // a code with an IPv6 address (version 2, always keyed): any port, as an internet code's
            r.kind = CODE;
            r.has6 = true;
            r.addr6 = ZNDNet::NetAddr::V6(c.ip6, c.port6);
            r.host = c.has4 ? InviteCode::IPv4Text(c.ip) : std::string();
            r.port = c.has4 ? c.port : 0;
            r.keyed = true;
            r.key = c.key;
            r.home = c.hasHome ? c.home : 0;
            return r;
        }
        // an internet code whose address is outside the home may name another port than the game's: a host joined
        // without router setup is reached at the outside port its router gives the game (src/net_punch.h), which some
        // routers do not keep equal to the game's own. A home code (its address on the home network) must name the
        // game's port: never another service on the friend's own network. (Loopback counts as outside only with the
        // test switch: test runs that stand two computers in on one; the reader refuses it otherwise.)
        if ( (int)c.port != gamePort && !(c.keyed && InviteCode::OutsideAddressOk(c.ip, c.port)) )
        {
            r.kind = CODE_OTHER_PORT;
            r.codePort = c.port;
            return r;
        }
        r.kind = CODE;
        r.homeOnly = InviteCode::HomeAddressOk(c.ip);
        r.host = InviteCode::IPv4Text(c.ip);
        r.port = c.port;
        r.keyed = c.keyed;
        r.key = c.key;
        r.home = c.hasHome ? c.home : 0;
        return r;
    case InviteCode::NEWER:
        r.kind = CODE_NEWER;
        return r;
    case InviteCode::NO_ADDRESS:
        r.kind = CODE_NO_ADDRESS;
        return r;
    case InviteCode::BAD:
    default:
        r.kind = CODE_BAD;
        return r;
    }
}

// what the invite code box takes as typed: symbols, look-alikes, dashes and spaces, 1..kCodeTextMax characters (the
// IPv4 and IPv6 code is 62 with its dashes, the one with the home-network address too 69: room for a few more spaces or
// dashes)
enum { kCodeTextMax = 72 };

inline bool CodeTextOk(const std::string &t)
{
    if ( t.empty() || t.size() > kCodeTextMax )
        return false;
    for ( char c : t )
        if ( c != '-' && c != ' ' && InviteCode::SymbolValue(c) < 0 )
            return false;
    return true;
}

// ---- the host's side: the option "Friends outside need the invite code" in the profile (coopkey.def) ----
// On (the default, also when the file is missing or unreadable): a joiner whose source address is outside the home
// (ZNDNet::Secure::HomeSource) is admitted only with the hosted game's join key, which only the internet code holds.
// Off: anyone who can reach the host joins with its address, as before the join key existed.
inline bool ParseOutsideOption(const std::string &text)
{
    const std::string key = "outside_needs_code ";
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
        if ( line.compare(0, key.size(), key) == 0 )
            return line.substr(key.size()) != "0";
    }
    return true;
}

inline std::string FormatOutsideOption(bool on)
{
    return std::string("; co-op host: friends outside the home join only with the invite code (its join key)\noutside_needs_code ") +
           (on ? "1" : "0") + "\n";
}

// the address box's own rule as a plain function (for CleanPaste)
inline bool AddressTextOk(const std::string &t)
{
    return CoopCampaign::AddressOk(t);
}

}

#endif
