#ifndef UA_NET_AUTHORITY_H
#define UA_NET_AUTHORITY_H

// Who may send which game message (src/yw_net.cpp yw_netAuthorize). The sender is the connection the message came
// through (the network library checks that a peer's messages carry its own id); the claimed owner is the message's
// owner field. Rules:
//   - host-only messages (start, level, kick, score, problem state, refusals) only from the host;
//   - lobby messages not once the mission runs;
//   - in the mission, a message that speaks for a station (its owner field) only from the player of that station.
//     Exceptions are messages whose owner field names the OTHER side by design: damage to a unit is sent by the
//     shooter's machine with the victim's owner (the victim's machine decides), the end of a plasma hit names the
//     hit unit's owner, and a blast impulse (seen in combat runs) can carry the other side's owner. For damage the
//     attacker field must then be the sender's own.
//   - a shared-station mission (src/net_shared.h): the host simulates every owner, so its messages may speak for any
//     station; a guest simulates none, so it may send only what src/net_shared.h GuestMayOriginate lists (chat, ping
//     answer, summary, ready, leaving, data checksum, update request), and those for its own (the shared) owner.
// No engine headers: tests/net_authority_test.cpp checks it on its own.

#include <cstdint>

namespace NetAuthority {

struct Rule
{
    bool hostOnly = false;
    bool lobbyOnly = false;
    bool ownerBound = true;      // owner field (when not 0) must be the sender's own station in the mission
    bool attackerBound = false;  // the attacker owner field (when not 0) must be the sender's own station
};

struct Context
{
    bool senderIsHost = false;
    bool started = false;        // the mission runs (owners handed out)
    uint8_t senderOwner = 0;     // the sender's station owner, 0 = not known
    uint8_t claimedOwner = 0;    // the message's owner field
    uint8_t attackerOwner = 0;   // the attacker owner field, when the message has one
    bool shared = false;         // a shared-station session (src/net_shared.h)
    bool guestMayOriginate = false;   // shared: a guest may send it in the session's phase now (NetShared::GuestMayOriginate)
};

enum Result : uint8_t
{
    OK = 0,
    NOT_HOST,        // a host-only message from someone else
    WRONG_PHASE,     // a lobby message during the mission
    WRONG_OWNER,     // speaks for a station the sender does not play
    WRONG_ATTACKER,  // claims an attacker the sender does not play
    GUEST_WORLD      // shared station: a guest speaking for the world, which only the host simulates
};

inline const char *Why(Result r)
{
    switch ( r )
    {
    case OK: return "ok";
    case NOT_HOST: return "host-only message from a guest";
    case WRONG_PHASE: return "lobby message during the mission";
    case WRONG_OWNER: return "speaks for another player's station";
    case WRONG_ATTACKER: return "attacker of another player";
    case GUEST_WORLD: return "a shared station's guest speaking for the world";
    default: return "?";
    }
}

inline Result Authorize(const Rule &r, const Context &c)
{
    if ( r.hostOnly && !c.senderIsHost )
        return NOT_HOST;
    if ( r.lobbyOnly && c.started )
        return WRONG_PHASE;
    if ( c.shared )   // every phase of a shared session (the caller judges the phase in guestMayOriginate)
    {
        if ( c.senderIsHost )
            return OK;                   // the host simulates every station
        if ( !c.guestMayOriginate )
            return GUEST_WORLD;
    }
    if ( c.started && r.ownerBound && c.claimedOwner != 0 && c.claimedOwner != c.senderOwner )
        return WRONG_OWNER;
    if ( c.started && r.attackerBound && c.attackerOwner != 0 && c.attackerOwner != c.senderOwner )
        return WRONG_ATTACKER;
    return OK;
}

}

#endif
