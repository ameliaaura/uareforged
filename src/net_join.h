#ifndef UA_NET_JOIN_H
#define UA_NET_JOIN_H

// Joining a network game: who may join whom, and why a join is refused.
//
// A joining game sends its identity with the join request; the host compares it with its own and answers with a
// refusal reason instead of staying silent. The identity is
//
//     UAR|<protocol>|<version>|<build>
//
// protocol = kProtocol below (raise it with every change to the network messages), version = the version players
// see (e.g. "0.9.3" or "0.9.4 beta 2"), build = the exact build (the source commit of a release). Two games may play
// together only when the protocol, the build and the release label (the version's "beta 2", ReleaseLabel) are equal:
// co-op and versus are played between exactly the same build, and a beta only with the same beta.
// The version's number itself is shown, not compared: the editions of one build show different numbers (the VR app
// built with the New Look says 0.9.2, the desktop game 0.8.7, src/version.h), and the build already says that their
// code is the same. Every pair of games whose outcome this changed has one build, so both run this same check (a game
// before it, of another build, refuses and is refused as before: by the build).
//
// No SDL, no engine headers: tests/net_join_test.cpp checks it on its own.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace NetJoin {

// 1 = the 1998 messages (every version up to 0.9.2 sends no identity at all).
// 2 = identity at join, refusal reasons, the start-of-game gun list with a count, the state summary message.
constexpr int kProtocol = 2;

// Longest identity sent or accepted (it travels in a one-byte length field).
constexpr size_t kIdentMax = 200;

// Why a join was refused. The numbers travel on the network: never renumber, only add.
enum Refusal : uint8_t
{
    REFUSE_NONE = 0,
    REFUSE_STARTED = 1,    // the host already started the game
    REFUSE_FULL = 2,       // every place in the game is taken
    REFUSE_VERSION = 3,    // a different version, build or protocol
    REFUSE_DATA = 4,       // different level or rules data (checked after joining, before the start)
    REFUSE_NAME = 5,       // no free player name could be made
    REFUSE_NO_ANSWER = 6,  // nothing came back (no host there, or the network blocks it)
    REFUSE_SEND_FAILED = 7, // this computer could not send at all (the system blocked it)
    REFUSE_SECRET = 8,     // the host needs its join secret and this game sent none or another one
    REFUSE_DENIED = 9      // the host's player did not let this computer in (a join from its home network's list)
};

struct Ident
{
    int protocol = 0;
    std::string version;
    std::string build;
    std::string caps;   // required shared capabilities, "" for ordinary play (see kSharedCap)
};

// The shared-station capability a co-op game carries in its identity (a fourth field, "|C13"): the four-seat co-op wire
// (the seat registry, the control channel, the phase byte; src/net_seats.h, src/coop_control.h) with the shared
// campaign map, briefing state and chat (src/coop_map.h, src/coop_chat.h), joining a running mission (the snapshot
// hold's pause state, the join status and the mission state's records: src/join_run.h), the shared squads' targets and
// routes (src/coop_targets.h; the mission state's actor records with their remembered target squads), the host's
// campaign manifest with the campaign's identity in the data check (src/coop_manifest.h), the session's difficulty and
// player scaling in that manifest (src/coop_difficulty.h), the chat inside a mission with the host's friendly-fire
// option (src/coop_chat.h, src/coop_combat.h), and the host station's movement (Teleports / Flies) in that manifest
// (src/station_flight.h), and the host's saved co-op game offered in that manifest for everyone to resume
// (src/coop_save.h), a friend's reason for refusing the host's mission state in the transfer's failed answer with its
// own release reason (src/coop_flow.h), and the host's reason on every disconnect it gives (the host left, it stopped
// hearing the player, a refusal, a removal; src/windp.h kKick*), and the hardened join (a challenge before any seat, a
// session token on every later packet, the join secret; src/netlib/single.cpp HandleJoin), and the players' pings in a
// mission with the Host Station's turning in the manifest (src/coop_ping.h, src/station_turn.h). A host of a shared session requires it of every joiner, so a game without it (the two-seat co-op
// of earlier builds, "C4", the four-seat wire before the shared map, "C5", the wire with the shared map before joins in
// progress, "C6", the wire before the targets and routes, "C7", the wire before the campaign manifest, "C8", the
// manifest before the difficulty, "C9", the difficulty without the chat inside a mission and the friendly-fire option,
// "C10", the manifest before the station's movement, "C11", the manifest without the saved game, "C12", the wire
// without the refusal's and the disconnect's reasons, "C13", the join without the challenge and the session token, and
// "C14", the wire without the pings and the manifest without the station's turning) and this one never
// pass admission together even when their configured identity is the same. Ordinary versus sends and requires no
// capability: its identity and check are exactly as before.
constexpr const char *kSharedCap = "C15";

// Whether this game's next join identity carries the shared capability: per transport attempt, off by default.
// Every new attempt (host or join) starts off; only the co-op page turns it on for its own attempt, after starting
// it; a reset of the transport turns it off. So no failed, abandoned or closed co-op attempt can leave it on for an
// ordinary game.
struct JoinCaps
{
    bool shared = false;
    void NewAttempt() { shared = false; }   // the transport is set up for a host or a join
    void CoopAttempt() { shared = true; }   // the co-op page, for the attempt it just started
    void Reset() { shared = false; }        // the transport is torn down (or the co-op page closes)
    std::string Caps() const { return shared ? kSharedCap : ""; }
};

// Field text for the identity: '|' separates fields, so it and '%', control and non-ASCII bytes are written as
// %XX (reversible: two different values never give the same text). Nothing is cut off.
inline std::string Clean(const std::string &s)
{
    static const char hex[] = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s)
    {
        if ( c >= 0x20 && c < 0x7f && c != '|' && c != '%' )
            o += (char)c;
        else
        {
            o += '%';
            o += hex[c >> 4];
            o += hex[c & 15];
        }
    }
    return o;
}

// A development build made without a source checkout: it cannot be told apart from another one, so it plays with
// nobody (src/CMakeLists.txt names development builds after their commit).
constexpr const char *kUnknownBuild = "dev-unknown";

// "0.9.3" + "" -> "0.9.3"; "0.9.4" + "beta 2" -> "0.9.4 beta 2"
inline std::string VersionText(const std::string &portVersion, const std::string &label)
{
    return label.empty() ? portVersion : portVersion + " " + label;
}

inline std::string MakeIdent(int protocol, const std::string &version, const std::string &build, const std::string &caps = std::string())
{
    // an identity without capabilities is exactly the three fields every earlier version sends (ordinary versus)
    return "UAR|" + std::to_string(protocol) + "|" + Clean(version) + "|" + Clean(build) + (caps.empty() ? "" : "|" + Clean(caps));
}

inline bool ParseIdent(const std::string &s, Ident *out)
{
    if ( s.size() > kIdentMax || s.compare(0, 4, "UAR|") != 0 )
        return false;
    const size_t p1 = s.find('|', 4);
    if ( p1 == std::string::npos )
        return false;
    const size_t p2 = s.find('|', p1 + 1);
    if ( p2 == std::string::npos )
        return false;
    // an optional fourth field: the capabilities (a co-op game's); never a fifth
    const size_t p3 = s.find('|', p2 + 1);
    if ( p3 != std::string::npos && s.find('|', p3 + 1) != std::string::npos )
        return false;
    const std::string proto = s.substr(4, p1 - 4);
    if ( proto.empty() || proto.size() > 5 )
        return false;
    int n = 0;
    for (char c : proto)
    {
        if ( c < '0' || c > '9' )
            return false;
        n = n * 10 + (c - '0');
    }
    Ident id;
    id.protocol = n;
    id.version = s.substr(p1 + 1, p2 - p1 - 1);
    id.build = p3 == std::string::npos ? s.substr(p2 + 1) : s.substr(p2 + 1, p3 - p2 - 1);
    if ( p3 != std::string::npos )
    {
        id.caps = s.substr(p3 + 1);
        bool ok = !id.caps.empty() && id.caps.size() <= 16;
        for ( char ch : id.caps )
            ok = ok && ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ',');
        if ( !ok )
            return false;
    }
    if ( id.version.empty() || id.build.empty() )
        return false;
    if ( out )
        *out = id;
    return true;
}

// The host's decision on a join request. guestIdent is empty for a game that sends none (0.9.2 and older).
// Order: a different version first (nothing the guest can wait for), then a started game, then a full one.
inline bool HasCap(const std::string &caps, const std::string &cap)
{
    size_t at = 0;
    while ( at <= caps.size() )
    {
        const size_t comma = caps.find(',', at);
        const std::string one = caps.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        if ( one == cap )
            return true;
        if ( comma == std::string::npos )
            break;
        at = comma + 1;
    }
    return false;
}

// a shown version's release label: "beta 2" of "0.9.4 beta 2", "" for a final release (the number never holds a space)
inline std::string ReleaseLabel(const std::string &version)
{
    const size_t sp = version.find(' ');
    return sp == std::string::npos ? std::string() : version.substr(sp + 1);
}

inline Refusal CheckJoin(const std::string &hostIdent, const std::string &guestIdent, bool open, bool hasSlot)
{
    Ident h, g;
    if ( guestIdent.empty() || !ParseIdent(guestIdent, &g) || !ParseIdent(hostIdent, &h) )
        return REFUSE_VERSION;
    // the network version: the protocol, the exact build and the release label (not the version's number, which
    // differs between the editions of one build)
    if ( g.protocol != h.protocol || g.build != h.build || ReleaseLabel(g.version) != ReleaseLabel(h.version) )
        return REFUSE_VERSION;
    // a shared host's capability is required of the joiner (ordinary versus hosts carry none and require none)
    if ( HasCap(h.caps, kSharedCap) && !HasCap(g.caps, kSharedCap) )
        return REFUSE_VERSION;
    if ( h.build == kUnknownBuild )
        return REFUSE_VERSION;
    if ( !open )
        return REFUSE_STARTED;
    if ( !hasSlot )
        return REFUSE_FULL;
    return REFUSE_NONE;
}

// What a player sees for the other game's version: "0.9.4 beta 2", the build when only the build differs
// ("0.9.3 (build 1a2b3c4)"), or "an older version" when the host could not tell (an old game sends no identity).
// unknownText is the localized "an older version".
inline std::string ShownVersion(const std::string &ident, const std::string &otherIdent, const std::string &unknownText)
{
    Ident a, b;
    if ( !ParseIdent(ident, &a) )
        return unknownText;
    std::string v = a.version;
    if ( ParseIdent(otherIdent, &b) && a.version == b.version && (a.build != b.build || a.protocol != b.protocol) )
        v += " (build " + a.build + ")";
    return v;
}

// Fills the first two "%s" of a localized template (the host's version, then this game's). Any other '%' is kept.
inline std::string FillTwo(const std::string &tmpl, const std::string &first, const std::string &second)
{
    std::string o;
    int n = 0;
    for (size_t i = 0; i < tmpl.size(); i++)
    {
        if ( tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == 's' && n < 2 )
        {
            o += (n == 0) ? first : second;
            n++;
            i++;
        }
        else
            o += tmpl[i];
    }
    return o;
}

}

#endif
