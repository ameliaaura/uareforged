#ifndef UA_LAN_FIND_H
#define UA_LAN_FIND_H

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "coop_chat.h"   // CodepointAt, PrintableCp: the strict UTF-8 reading of the chat's lines
#include "coop_netdefaults.h"   // Read: the option file's line

// Games on your home network (src/lan_find_net.h finds them, src/coop_page.cpp shows them on Join a friend).
//
// While Join a friend is open, the game asks its home network which co-op games are open: one small UDP question to the
// broadcast address of each home-network interface, at the game's own port, every kAskEveryMs. A co-op host answers
// on the socket of its hosted game (src/netlib/zndNet.h ForeignTap), so the answer comes from the address and port a
// join goes to. Nothing is announced when nobody asks, no server is involved and no internet is needed.
//
// Who is asked: only interfaces whose own address is in a private range (10/8, 172.16/12, 192.168/16) or link-local
// (169.254/16), with a network mask of /8../30, up, broadcast-capable, not loopback, not point-to-point (no tunnel or
// VPN): the question goes to that subnet's broadcast address only, which no router forwards (and the socket's TTL is 1).
// Who is answered: a question whose source address is private or link-local AND on one of the host's own directly
// connected subnets (the same rule for the guest, which takes answers from such sources only). Never anything else:
// a public, carrier-grade (100.64/10), loopback (outside test builds) or foreign-subnet source gets no answer at all.
// Answers are rate limited per source address and overall (RateLimit below), and an answer is never larger than the
// question (both are kSize bytes), so a forged source cannot make the host send more than it was sent.
//
// What an answer reveals, to that home network only: the host's callsign as the lobby shows it, the mission's id and
// name, the players seated and the seats, whether joining is possible now (lobby open, full, a mission running and
// whether friends may join it), and the game version's id (Compat, a hash of the join identity's protocol, build and
// release label: src/net_join.h CheckJoin), so another version is shown as such instead of failing later. The source
// address of the answer is the host's home-network address, which every device on that network can see anyway.
// NEVER the join key (a home-network join needs none: src/netlib/zndNet.h OutsideSource, the host's rule
// SECRET_OUTSIDE or SECRET_NOBODY), never an outside address, never the invite.
//
// Message (both kinds kSize = 96 bytes, numbers big-endian):
//     0..3    magic "UALF" (0x55 0x41 0x4C 0x46; the transport's own packets never start with 0x55: its first byte is a
//             flags byte, src/netlib/types.h)
//     4       version (kVersion = 2; 1 had no session number); a message of any other version is ignored without an answer
//     5       kind: 1 question, 2 answer
//     6..7    length: 96
//     8..11   the question's number (random per page visit and round); the answer repeats it
//     12..15  the sender's version id (Compat)
//     16      answer: the state (State below); question: 0
//     17      answer: players seated (1..seats); question: 0
//     18      answer: seats (1..kSeatsMax, the game's four); question: 0
//     19      0 (spare)
//     20..21  answer: the mission's id (1..65535); question: 0
//     22..23  0 (spare)
//     24..47  answer: the callsign, ASCII 32..126 without '|', at most 20 characters, zero-filled; question: zeros
//     48..87  answer: the mission's name, UTF-8, at most 39 bytes, zero-filled (at least one zero); question: zeros
//     88..91  answer: the hosted session's number (random, not 0, new each time this computer starts hosting); question: 0
//     92..95  CRC-32 (IEEE, as zlib) of bytes 0..91
// Strict reading: the exact size, magic, version, kind, length, checksum, zero spare bytes; a question carries nothing
// else; an answer's state, seats (at most the game's four), mission, session, callsign and name must be valid: each text
// field ends in a zero with only zeros after it, the callsign is printable ASCII, the name is UTF-8 read as strictly as
// the chat's lines (src/coop_chat.h: no overlong form, no surrogate, nothing past U+10FFFF, no C0 or C1 control, no
// direction override or isolate, no line separator). Anything else is dropped without an answer.
//
// The list (List below): a game appears with its first answer, stays while it keeps answering and leaves after
// kGoneMs of silence. Its place in the list is kept (first seen first), so a row never moves while the list refreshes.
// A game is one address and port with one callsign and one session number: an answer from the same address with another
// callsign or session (the host restarted, or another program took the port) is another game with a new id, never the
// old row with new contents, so a press or a choice made on the old one cannot act on the new one. One address replaces
// its game at most once per question round: further different answers from it in that round are folded (dropped).
// No dependencies beyond the two header-only files above (tests/lan_find_test.cpp).
namespace LanFind
{

const size_t kSize = 96;
const uint8_t kVersion = 2;
const uint32_t kAskEveryMs = 2500;   // a question round while Join a friend is shown
const uint32_t kGoneMs = 8000;       // a game that stopped answering leaves the list after this long
const size_t kShown = 4;             // rows for games on Join a friend (more games: kShown - 1 of them and a count line)
const size_t kListMax = 16;          // games kept (the rest of the answers are ignored)
const size_t kCallsignBytes = 24, kCallsignMax = 20;
const size_t kNameBytes = 40, kNameMax = 39;
const uint8_t kSeatsMax = 4;         // the game's seats (src/net_seats.h kSeats; checked where both are seen)

// The host's "Show to people on this network" until its player changes it: Off (the owner's call, made here only). Off,
// the host answers nobody and a joiner from the home network needs the invite's key like anybody else; On, its game is
// listed and a keyless join from the home network asks the host's player first (src/lan_ask.h).
const bool kShowDefault = false;

// the option as the profile's coopfind.def gives it: the line "show_on_home_network 0|1"; no file, a file that could not
// be read, or one without that line: kShowDefault
inline bool ShowOn(bool fileRead, const std::string &text)
{
    const CoopNetDefaults::Choice c = fileRead ? CoopNetDefaults::Read(text, "show_on_home_network") : CoopNetDefaults::NONE;
    return c == CoopNetDefaults::NONE ? kShowDefault : c == CoopNetDefaults::ON;
}

enum Kind : uint8_t { K_QUESTION = 1, K_ANSWER = 2 };

enum State : uint8_t
{
    S_LOBBY = 1,            // the host's lobby is open (joinable while a seat is free)
    S_RUNNING_OPEN = 2,     // a mission runs and the host lets friends join a running mission
    S_RUNNING_CLOSED = 3,   // a mission runs (or starts: briefing, loading) and joining is not possible now
};

struct Answer
{
    uint32_t number = 0;
    uint32_t compat = 0;
    uint8_t state = S_LOBBY;
    uint8_t seated = 1, seats = 4;
    uint16_t mission = 0;
    uint32_t session = 0;     // the hosted session's number (not 0)
    std::string callsign;
    std::string missionName;
};

enum Read { RD_OK = 0, RD_NOT_OURS, RD_SIZE, RD_VERSION, RD_KIND, RD_CHECKSUM, RD_FIELDS };

// ---- bytes
inline uint32_t Crc32(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    for ( size_t i = 0; i < n; i++ )
    {
        c ^= p[i];
        for ( int k = 0; k < 8; k++ )
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

inline void Put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

inline uint32_t Get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// a callsign the answer may carry (the lobby's own rule, src/coop_campaign.h CallsignOk)
inline bool CallsignOk(const std::string &n)
{
    if ( n.empty() || n.size() > kCallsignMax || n[0] == ' ' )
        return false;
    for ( char c : n )
        if ( c < 32 || c > 126 || c == '|' )
            return false;
    return true;
}

// valid UTF-8 of printable characters only, read as strictly as a chat line (src/coop_chat.h)
inline bool TextOk(const std::string &s)
{
    const uint8_t *p = (const uint8_t *)s.data();
    for ( size_t i = 0; i < s.size(); )
    {
        uint32_t cp = 0;
        const size_t n = CoopChat::CodepointAt(p, i, s.size(), &cp);
        if ( !n || !CoopChat::PrintableCp(cp) )
            return false;
        i += n;
    }
    return true;
}

// the longest start of s (UTF-8) of at most `max` bytes that does not end inside a character
inline std::string CutUtf8(const std::string &s, size_t max)
{
    if ( s.size() <= max )
        return s;
    size_t n = max;
    while ( n > 0 && ((uint8_t)s[n] & 0xC0) == 0x80 )
        n--;
    return s.substr(0, n);
}

inline void Head(uint8_t *b, Kind k, uint32_t number, uint32_t compat)
{
    memset(b, 0, kSize);
    b[0] = 0x55; b[1] = 0x41; b[2] = 0x4C; b[3] = 0x46;
    b[4] = kVersion;
    b[5] = k;
    b[6] = 0;
    b[7] = (uint8_t)kSize;
    Put32(b + 8, number);
    Put32(b + 12, compat);
}

inline void Seal(uint8_t *b)
{
    Put32(b + kSize - 4, Crc32(b, kSize - 4));
}

inline void MakeQuestion(uint8_t out[kSize], uint32_t number, uint32_t compat)
{
    Head(out, K_QUESTION, number, compat);
    Seal(out);
}

// false: the answer's fields cannot be sent (an invalid callsign, state or seats); nothing is written then
inline bool MakeAnswer(uint8_t out[kSize], const Answer &a)
{
    if ( !CallsignOk(a.callsign) || a.state < S_LOBBY || a.state > S_RUNNING_CLOSED || a.seats < 1 || a.seats > kSeatsMax ||
         a.seated < 1 || a.seated > a.seats || a.mission == 0 || a.session == 0 )
        return false;
    std::string name = a.missionName;
    if ( !TextOk(name) )
        name.clear();
    name = CutUtf8(name, kNameMax);
    Head(out, K_ANSWER, a.number, a.compat);
    out[16] = a.state;
    out[17] = a.seated;
    out[18] = a.seats;
    out[20] = (uint8_t)(a.mission >> 8);
    out[21] = (uint8_t)a.mission;
    memcpy(out + 24, a.callsign.data(), a.callsign.size());
    memcpy(out + 48, name.data(), name.size());
    Put32(out + 88, a.session);
    Seal(out);
    return true;
}

// the first bytes are this format's magic (the rest may still be bad): the transport passes such a datagram here
inline bool Ours(const uint8_t *p, size_t n)
{
    return n >= 4 && p[0] == 0x55 && p[1] == 0x41 && p[2] == 0x4C && p[3] == 0x46;
}

namespace detail
{
// a zero-filled text field: its text, or false (no zero at all, or a byte after the first zero is not zero)
inline bool Field(const uint8_t *p, size_t n, std::string *out)
{
    size_t len = 0;
    while ( len < n && p[len] )
        len++;
    if ( len == n )
        return false;
    for ( size_t i = len; i < n; i++ )
        if ( p[i] )
            return false;
    out->assign((const char *)p, len);
    return true;
}
}

// reads a message; `kind` gets its kind, `a` its fields (a question: number and compat only)
inline Read Parse(const uint8_t *p, size_t n, Kind *kind, Answer *a)
{
    if ( !Ours(p, n) )
        return RD_NOT_OURS;
    if ( n != kSize )
        return RD_SIZE;
    if ( p[4] != kVersion )
        return RD_VERSION;
    if ( p[5] != K_QUESTION && p[5] != K_ANSWER )
        return RD_KIND;
    if ( p[6] != 0 || p[7] != kSize )
        return RD_SIZE;
    if ( Get32(p + kSize - 4) != Crc32(p, kSize - 4) )
        return RD_CHECKSUM;
    Answer r;
    r.number = Get32(p + 8);
    r.compat = Get32(p + 12);
    if ( p[19] || p[22] || p[23] )
        return RD_FIELDS;
    if ( p[5] == K_QUESTION )
    {
        for ( size_t i = 16; i < kSize - 4; i++ )
            if ( p[i] )
                return RD_FIELDS;
        *kind = K_QUESTION;
        *a = r;
        return RD_OK;
    }
    r.state = p[16];
    r.seated = p[17];
    r.seats = p[18];
    r.mission = (uint16_t)(p[20] << 8 | p[21]);
    r.session = Get32(p + 88);
    if ( r.state < S_LOBBY || r.state > S_RUNNING_CLOSED || r.seats < 1 || r.seats > kSeatsMax || r.seated < 1 || r.seated > r.seats ||
         r.mission == 0 || r.session == 0 )
        return RD_FIELDS;
    if ( !detail::Field(p + 24, kCallsignBytes, &r.callsign) || !CallsignOk(r.callsign) )
        return RD_FIELDS;
    if ( !detail::Field(p + 48, kNameBytes, &r.missionName) || !TextOk(r.missionName) )
        return RD_FIELDS;
    *kind = K_ANSWER;
    *a = r;
    return RD_OK;
}

// ---- a translated sentence with the values a network message brought (a callsign, a mission's name): every %s and %d
// takes the next value in turn, %% is one '%'. The values are inserted as they are, never read as a format (a callsign
// may be "50%" or hold braces), and nothing here throws: a value too few leaves its place empty, one too many is unused.
inline std::string Fill(const std::string &tmpl, const std::vector<std::string> &values)
{
    std::string o;
    size_t next = 0;
    for ( size_t i = 0; i < tmpl.size(); i++ )
    {
        if ( tmpl[i] == '%' && i + 1 < tmpl.size() )
        {
            const char c = tmpl[i + 1];
            if ( c == '%' )
            {
                o += '%';
                i++;
                continue;
            }
            if ( c == 's' || c == 'd' )
            {
                if ( next < values.size() )
                    o += values[next];
                next++;
                i++;
                continue;
            }
        }
        o += tmpl[i];
    }
    return o;
}

// ---- the home network (addresses as numbers: a.b.c.d = a << 24 | b << 16 | c << 8 | d)
// a home-network address: private (10/8, 172.16/12, 192.168/16) or link-local (169.254/16)
inline bool HomeRange(uint32_t ip)
{
    const uint32_t a = ip >> 24, b = ip >> 16 & 255;
    return a == 10 || (a == 172 && (b & 0xF0) == 16) || (a == 192 && b == 168) || (a == 169 && b == 254);
}

inline bool Loopback(uint32_t ip)
{
    return (ip >> 24) == 127;
}

struct Subnet
{
    uint32_t addr = 0, mask = 0;
    uint32_t Broadcast() const { return addr | ~mask; }
};

// a network mask of one contiguous run of ones, /8 to /30
inline bool MaskOk(uint32_t m)
{
    const uint32_t inv = ~m;
    return (inv & (inv + 1)) == 0 && (m >> 24) == 0xFF && (inv >> 1) != 0;
}

// an interface the question may go out of: its own address in a home range, a usable mask (the platform layer has
// already checked up, broadcast-capable, not loopback, not point-to-point)
inline bool AskOn(const Subnet &s)
{
    return HomeRange(s.addr) && MaskOk(s.mask) && s.addr != s.Broadcast() && (s.addr & ~s.mask) != 0;
}

// ---- which interfaces are asked (the platform layer gathers the facts; these rules decide)
// Linux: the invite code's rule (src/invite_code.h LinuxLinkEligible: a real Ethernet or Wi-Fi device, not virtual, not a
// TUN/TAP). Windows: the invite code's rule too (WindowsAdapterEligible). macOS and the other BSD-style systems (BsdLink
// below): up, broadcast, not loopback or point-to-point, an Ethernet or Wi-Fi link type, and not a name the system
// gives to bridges, virtual machines' and VPN adapters or its peer-to-peer Wi-Fi.
struct BsdLink
{
    bool up = false, loopback = false, pointToPoint = false, broadcast = false;
    int linkType = -1;   // the link-level address's interface type (IFT_ETHER 6, IFT_IEEE80211 71; -1: none found)
    std::string name;
};

inline bool VirtualLinkName(const std::string &n)
{
    static const char *const kPrefixes[] = {"bridge", "vmnet", "vmenet", "feth", "utun", "awdl", "llw", "anpi", "ap", "gif", "stf",
                                            "ipsec", "ppp", "tap", "tun", "vboxnet", "docker", "veth", "zt", "lo"};
    for ( const char *p : kPrefixes )
        if ( n.compare(0, strlen(p), p) == 0 )
            return true;
    return false;
}

inline bool BsdLinkEligible(const BsdLink &l)
{
    return l.up && !l.loopback && !l.pointToPoint && l.broadcast && (l.linkType == 6 || l.linkType == 71) && !VirtualLinkName(l.name);
}

// adds a subnet to the interfaces asked: never twice (two interfaces on one network: one question), at most kAskMax
const size_t kAskMax = 8;
inline bool AddSubnet(std::vector<Subnet> *out, const Subnet &s)
{
    if ( !AskOn(s) )
        return false;
    for ( const Subnet &o : *out )
        if ( o.mask == s.mask && (o.addr & o.mask) == (s.addr & s.mask) )
            return false;
    if ( out->size() >= kAskMax )
        return false;
    out->push_back(s);
    return true;
}

// a source to answer (the host) or to take an answer from (the guest): a home-range address on one of this computer's
// own subnets (not that subnet's network or broadcast address); loopback only when `loopbackOk` (test builds)
inline bool FromHome(uint32_t src, const std::vector<Subnet> &mine, bool loopbackOk)
{
    if ( Loopback(src) )
        return loopbackOk;
    if ( !HomeRange(src) )
        return false;
    for ( const Subnet &s : mine )
        if ( AskOn(s) && (src & s.mask) == (s.addr & s.mask) && src != s.Broadcast() && (src & ~s.mask) != 0 )
            return true;
    return false;
}

// ---- answers rate limited: per source address (kPerSourceBurst, then one per kPerSourceMs) and overall
// (kAllBurst, then one per kAllMs). A full table forgets its oldest source.
struct RateLimit
{
    static const uint32_t kPerSourceBurst = 3, kPerSourceMs = 1000;
    static const uint32_t kAllBurst = 20, kAllMs = 100;
    static const size_t kTable = 32;
    struct Bucket { uint32_t ip = 0; uint32_t tokens = 0; uint32_t at = 0; bool used = false; };
    Bucket b[kTable];
    uint32_t allTokens = kAllBurst, allAt = 0;
    bool allStarted = false;

    static void Refill(uint32_t *tokens, uint32_t *at, uint32_t now, uint32_t every, uint32_t burst)
    {
        const uint32_t gained = (now - *at) / every;
        if ( gained )
        {
            *tokens = *tokens + gained > burst ? burst : *tokens + gained;
            *at += gained * every;
        }
        if ( *tokens >= burst )
            *at = now;
    }

    bool Allow(uint32_t ip, uint32_t now)
    {
        if ( !allStarted )
        {
            allStarted = true;
            allAt = now;
        }
        Refill(&allTokens, &allAt, now, kAllMs, kAllBurst);
        Bucket *x = nullptr, *spare = nullptr;
        for ( Bucket &e : b )
        {
            if ( e.used && e.ip == ip )
            {
                x = &e;
                break;
            }
            // a free entry first, else the one used longest ago
            if ( !spare || (spare->used && (!e.used || now - e.at > now - spare->at)) )
                spare = &e;
        }
        if ( !x )
        {
            x = spare;
            *x = Bucket();
            x->used = true;
            x->ip = ip;
            x->tokens = kPerSourceBurst;
            x->at = now;
        }
        Refill(&x->tokens, &x->at, now, kPerSourceMs, kPerSourceBurst);
        if ( !x->tokens || !allTokens )
            return false;
        x->tokens--;
        allTokens--;
        return true;
    }
};

// ---- the version id: the parts of the join identity the host compares (src/net_join.h CheckJoin)
inline uint32_t Compat(int protocol, const std::string &build, const std::string &releaseLabel)
{
    const std::string s = std::to_string(protocol) + "|" + build + "|" + releaseLabel;
    const uint32_t c = Crc32((const uint8_t *)s.data(), s.size());
    return c ? c : 1;   // (0: unknown)
}

// ---- the list on Join a friend
enum Can { CAN_JOIN, CAN_JOIN_RUNNING, FULL, IN_MISSION, OTHER_VERSION };

struct Game
{
    uint32_t id = 0;          // this list's own number for it (never reused while the page is open)
    uint32_t ip = 0;
    uint16_t port = 0;
    Answer a;
    uint32_t firstAt = 0, lastAt = 0;
    uint32_t round = 0;       // the question round its last taken answer belongs to (the answer's number)
};

// (a version id of 0 is unknown, on either side: never joinable; a build without an id is refused by the host anyway,
// src/net_join.h CheckJoin)
inline Can CanJoin(const Answer &a, uint32_t myCompat)
{
    if ( a.compat == 0 || myCompat == 0 || a.compat != myCompat )
        return OTHER_VERSION;
    if ( a.state == S_RUNNING_CLOSED )
        return IN_MISSION;
    if ( a.seated >= a.seats )
        return FULL;
    return a.state == S_RUNNING_OPEN ? CAN_JOIN_RUNNING : CAN_JOIN;
}

inline bool Joinable(Can c)
{
    return c == CAN_JOIN || c == CAN_JOIN_RUNNING;
}

// what an answer did to the list
enum Seen
{
    SEEN_NEW,         // a game not listed before (also: the same address with another callsign or session: the old game left)
    SEEN_CHANGED,     // a listed game's row changed (its state, players, mission or version)
    SEEN_SAME,        // a listed game answered again, nothing to show differs (only its time is refreshed)
    SEEN_IGNORED,     // the list is full (kListMax): the answer is dropped
    SEEN_FOLDED,      // another game at a listed address in the round that address answered already: dropped (one
                      // replacement per address and round at most, so an address that keeps changing cannot churn the list)
};

struct List
{
    std::vector<Game> games;   // first seen first
    uint32_t nextId = 1;

    void Clear()
    {
        games.clear();
    }

    // an answer from ip:port: a new game at the end, or the known one refreshed in its place
    Seen Saw(uint32_t ip, uint16_t port, const Answer &a, uint32_t now)
    {
        for ( size_t i = 0; i < games.size(); i++ )
        {
            Game &g = games[i];
            if ( g.ip != ip || g.port != port )
                continue;
            if ( g.a.callsign == a.callsign && g.a.session == a.session )
            {
                const bool same = g.a.state == a.state && g.a.seated == a.seated && g.a.seats == a.seats && g.a.mission == a.mission &&
                                  g.a.compat == a.compat && g.a.missionName == a.missionName;
                g.a = a;
                g.lastAt = now;
                g.round = a.number;
                return same ? SEEN_SAME : SEEN_CHANGED;
            }
            if ( g.round == a.number )
                return SEEN_FOLDED;   // (that address answered this round already as another game)
            games.erase(games.begin() + (long)i);   // another game at this address now: the old one left
            break;
        }
        if ( games.size() >= kListMax )
            return SEEN_IGNORED;
        Game g;
        g.id = nextId++;
        if ( !nextId )
            nextId = 1;
        g.ip = ip;
        g.port = port;
        g.a = a;
        g.firstAt = g.lastAt = now;
        g.round = a.number;
        games.push_back(g);
        return SEEN_NEW;
    }

    // games silent for kGoneMs leave; true: the list changed
    bool Age(uint32_t now)
    {
        const size_t n = games.size();
        for ( size_t i = 0; i < games.size(); )
            if ( now - games[i].lastAt >= kGoneMs )
                games.erase(games.begin() + (long)i);
            else
                i++;
        return games.size() != n;
    }

    const Game *Find(uint32_t id) const
    {
        for ( const Game &g : games )
            if ( id && g.id == id )
                return &g;
        return nullptr;
    }

    // a listed game that has answered within kGoneMs (Age may not have run since: the input comes first in a frame,
    // and a computer that slept can come back with games long silent)
    const Game *Fresh(uint32_t id, uint32_t now) const
    {
        const Game *g = Find(id);
        return g && now - g->lastAt < kGoneMs ? g : nullptr;
    }

};

// The games shown in the section's kShown rows: the ones that can be joined first, then the rest, each part in the order
// they first answered. When more games are listed than rows, kShown - 1 are shown and *more says how many are not (the
// section's last row counts them), so a game that can be joined is never hidden behind full or other-version ones while
// a row is free for it.
inline std::vector<const Game *> Rows(const List &l, uint32_t myCompat, size_t *more)
{
    std::vector<const Game *> all;
    for ( int pass = 0; pass < 2; pass++ )
        for ( const Game &g : l.games )
            if ( Joinable(CanJoin(g.a, myCompat)) == (pass == 0) )
                all.push_back(&g);
    *more = 0;
    if ( all.size() > kShown )
    {
        *more = all.size() - (kShown - 1);
        all.resize(kShown - 1);
    }
    return all;
}

// a game as a list join chose it: Try again goes only to this very game (the same session at the same address and
// port), still fresh in the list; anything else answering there now is another game, chosen again from the list
struct Listing
{
    uint32_t session = 0, ip = 0;
    uint16_t port = 0;
    std::string callsign;
};

inline Listing ListingOf(const Game &g)
{
    Listing l;
    l.session = g.a.session;
    l.ip = g.ip;
    l.port = g.port;
    l.callsign = g.a.callsign;
    return l;
}

inline const Game *SameListing(const List &l, const Listing &want, uint32_t now)
{
    if ( !want.session )
        return nullptr;
    for ( const Game &g : l.games )
        if ( g.ip == want.ip && g.port == want.port && g.a.session == want.session && g.a.callsign == want.callsign )
            return l.Fresh(g.id, now);
    return nullptr;
}

// The automatic rejoin after a mission, for a game joined from the list (want: that game's listing; none: a join by
// invite or address, which rejoins its address as before). It never goes to a game it cannot verify:
//   G_TRY     that very game (session, address, port, callsign) answers fresh and can be joined: try now
//   G_HOLD    that very game answers but cannot be joined now (its host still in the mission or its debriefing, full):
//             no try (a join now would only be refused); the next look comes with the next try's time
//   G_UNSEEN  nothing fresh from it (yet): no try
//   G_OTHER   another game answers fresh from that address and port (a new session or callsign): a replacement. The
//             rejoin ends and nothing is joined by itself; the player chooses again from the list
// A host's next session after a mission keeps its number (the page: LanSessionStarted), so that is the same game
enum Gate { G_TRY, G_HOLD, G_UNSEEN, G_OTHER };

inline Gate RejoinGate(const List &l, const Listing &want, uint32_t now, uint32_t myCompat)
{
    if ( !want.session )
        return G_TRY;
    if ( const Game *g = SameListing(l, want, now) )
        return Joinable(CanJoin(g->a, myCompat)) ? G_TRY : G_HOLD;
    for ( const Game &g : l.games )
        if ( g.ip == want.ip && g.port == want.port && l.Fresh(g.id, now) )
            return G_OTHER;
    return G_UNSEEN;
}

// what the section's rows show, as one number: the page builds its rows again only when it changes (an answer that
// changes nothing shown, or a game beyond the shown rows, does not)
inline uint64_t ShownSig(const List &l, uint32_t myCompat)
{
    size_t more = 0;
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) {
        for ( int i = 0; i < 8; i++ )
        {
            h ^= (v >> (8 * i)) & 0xff;
            h *= 1099511628211ull;
        }
    };
    for ( const Game *g : Rows(l, myCompat, &more) )
    {
        mix(g->id);
        mix((uint64_t)CanJoin(g->a, myCompat) << 32 | (uint64_t)g->a.seated << 8 | g->a.seats);
        mix(g->a.mission);
        for ( char c : g->a.callsign + "|" + g->a.missionName )
            mix((uint8_t)c);
    }
    mix(more);
    mix(l.games.size() ? 1 : 0);
    return h;
}

// The finder's log: counts gathered and said at most once every kSayEveryMs (never a line per game: a sender that
// keeps changing its answers fills nothing), always when asked to (Stop)
struct LogCounts
{
    static const uint32_t kSayEveryMs = 10000;
    uint32_t fresh = 0, replaced = 0, folded = 0, ignored = 0, gone = 0;
    uint32_t saidAt = 0;
    bool saidOnce = false;

    bool Any() const { return fresh || replaced || folded || ignored || gone; }
    // true: a line is due now (the counts are then the caller's to print and are reset)
    bool Due(uint32_t now, bool force = false)
    {
        if ( !Any() || (!force && saidOnce && now - saidAt < kSayEveryMs) )
            return false;
        saidAt = now;
        saidOnce = true;
        return true;
    }
    void Reset() { fresh = replaced = folded = ignored = gone = 0; }
};

// how many listed games can be joined now
inline int JoinableCount(const List &l, uint32_t myCompat)
{
    int n = 0;
    for ( const Game &g : l.games )
        n += Joinable(CanJoin(g.a, myCompat));
    return n;
}

// The row chosen for the player once, when Join a friend opened with nothing else to do: exactly one game it can join
// is listed, no invite is offered (a join link or the clipboard's invite, src/join_offer.h), nothing is typed in the box
// and the player has not moved the selection since the page opened. Returns that game's id, or 0.
inline uint32_t PreSelect(const List &l, uint32_t myCompat, bool inviteOffered, bool boxTyped, bool playerMoved)
{
    if ( inviteOffered || boxTyped || playerMoved )
        return 0;
    uint32_t one = 0;
    int n = 0;
    for ( const Game &g : l.games )
        if ( Joinable(CanJoin(g.a, myCompat)) )
        {
            one = g.id;
            n++;
        }
    return n == 1 ? one : 0;
}

// ---- the guest: an answer counts when it is an answer to this round's or the last round's question (not 0), from the
// game's port at a home-network address of this computer's own subnets (test builds: exactly one of the loopback targets)
inline bool AnswerCounts(uint32_t ip, uint16_t port, const Answer &a, uint32_t number, uint32_t lastNumber, uint16_t gamePort,
                         const std::vector<Subnet> &mine, const std::vector<std::pair<uint32_t, uint16_t>> *testTargets)
{
    if ( a.number == 0 || (a.number != number && a.number != lastNumber) )
        return false;
    if ( testTargets )
    {
        for ( const auto &t : *testTargets )
            if ( t.first == ip && t.second == port )
                return true;
        return false;
    }
    return port == gamePort && FromHome(ip, mine, false);
}

// ---- acting on a listed game: only a deliberate press on that very game. Enter, keypad Enter, Space and the
// controller's A: the page's fresh-press rule (src/fresh_press.h; the page marks a change whenever the list chooses or
// drops the chosen game). A click: the page's click rule (src/coop_page.cpp PointerRows, RowId): a game's row carries
// the game's id as its level, so a click that went down on one game and came up on the same place showing another game
// (or none: the list changed in between) does nothing. An id is never reused for another game (List::Saw).

// the interfaces changed (another network, a cable, Wi-Fi off): the rows and the question numbers from before are
// dropped (an address on the old network may be another device now)
inline bool SameSubnets(const std::vector<Subnet> &a, const std::vector<Subnet> &b)
{
    if ( a.size() != b.size() )
        return false;
    for ( size_t i = 0; i < a.size(); i++ )
        if ( a[i].addr != b[i].addr || a[i].mask != b[i].mask )
            return false;
    return true;
}

// a search socket that could not be opened is tried again after 1, 2, 4 ... at most 30 seconds (never every frame)
inline uint32_t RetryMs(int failures)
{
    uint32_t ms = 1000;
    for ( int i = 1; i < failures && ms < 30000; i++ )
        ms *= 2;
    return ms < 30000 ? ms : 30000;
}

// what the section says when it lists no game
enum Quiet { Q_NONE, Q_LOOKING, Q_NOTHING, Q_BLOCKED, Q_NO_NETWORK };

// lookingSinceMs: since the page opened; noInterface: no home-network interface; cannotSearch: what was actually seen,
// never a guess: the search socket could not be opened, or every send of the last two rounds came back refused by the
// system (Q_BLOCKED: "Could not search this network")
inline Quiet QuietLine(const List &l, uint32_t lookingSinceMs, bool noInterface, bool cannotSearch)
{
    if ( !l.games.empty() )
        return Q_NONE;
    if ( cannotSearch )
        return Q_BLOCKED;
    if ( noInterface )
        return Q_NO_NETWORK;
    return lookingSinceMs < kAskEveryMs + 1500 ? Q_LOOKING : Q_NOTHING;
}

}

#endif
