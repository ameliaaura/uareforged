// Who may send which game message (src/net_authority.h). No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/net_authority_test.cpp -o net_authority_test
#include "net_authority.h"

#include <cstdio>

static int g_checks = 0, g_failed = 0;
static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok ) { g_failed++; printf("FAIL: %s\n", what); }
}

using namespace NetAuthority;

int main()
{
    Rule station;                                   // default: owner-bound
    Rule hostOnly; hostOnly.hostOnly = true;
    Rule lobby; lobby.lobbyOnly = true;
    Rule kick; kick.hostOnly = true; kick.ownerBound = false;
    Rule damage; damage.ownerBound = false; damage.attackerBound = true;

    Context c; c.started = true; c.senderOwner = 6; c.claimedOwner = 6;
    ::Check(Authorize(station, c) == OK, "a player speaks for its own station");
    c.claimedOwner = 1;
    ::Check(Authorize(station, c) == WRONG_OWNER, "wrong sender: a guest speaks for the host's station");
    c.senderOwner = 0; c.claimedOwner = 6;
    ::Check(Authorize(station, c) == WRONG_OWNER, "a sender without a station speaks for one");
    c.claimedOwner = 0;
    ::Check(Authorize(station, c) == OK, "owner 0 (nobody) is not bound");
    c.started = false; c.senderOwner = 0; c.claimedOwner = 3;
    ::Check(Authorize(station, c) == OK, "lobby: owners not handed out yet");

    Context g; g.senderIsHost = false; g.started = false;
    ::Check(Authorize(hostOnly, g) == NOT_HOST, "a guest sends a host-only message (start, level, score)");
    g.senderIsHost = true;
    ::Check(Authorize(hostOnly, g) == OK, "the host sends it");
    Context k; k.senderIsHost = true; k.started = true; k.senderOwner = 1; k.claimedOwner = 6;
    ::Check(Authorize(kick, k) == OK, "the host kicks player 6 (owner field names the kicked player)");
    k.senderIsHost = false; k.senderOwner = 6; k.claimedOwner = 1;
    ::Check(Authorize(kick, k) == NOT_HOST, "a guest kicks someone");

    Context l; l.started = true;
    ::Check(Authorize(lobby, l) == WRONG_PHASE, "a lobby message during the mission");
    l.started = false;
    ::Check(Authorize(lobby, l) == OK, "a lobby message in the lobby");

    Context d; d.started = true; d.senderOwner = 6; d.claimedOwner = 1; d.attackerOwner = 6;
    ::Check(Authorize(damage, d) == OK, "damage to the host's unit by the guest's unit (victim-owned)");
    d.attackerOwner = 3;
    ::Check(Authorize(damage, d) == WRONG_ATTACKER, "damage claimed for another player's attacker");

    printf("net_authority_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
