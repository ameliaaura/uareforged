#ifndef UA_LAN_FIND_NET_H
#define UA_LAN_FIND_NET_H

#include <cstdint>
#include <string>
#include <vector>

#include "lan_find.h"

// Games on your home network: the sockets (the format, the rules and the list are src/lan_find.h).
//
// The host: the co-op page tells HostSet what its lobby shows (or that nothing is to be answered: the option "Show this
// game on the home network" Off, no hosted game). The transport's receive thread hands every datagram that starts with
// the format's magic to Tap (src/netlib/zndNet.h ForeignTap), which answers from the hosted game's own socket when the
// rules allow (LanFind::FromHome on this computer's home subnets, rate limited) and never otherwise.
//
// The guest: Finder, while Join a friend is shown. Its own UDP socket (any free port; SO_BROADCAST; IP_TTL 1) sends one
// question to the broadcast address of each home-network interface (LanFind::AskOn), at the game's port, every
// LanFind::kAskEveryMs, and reads the answers that come back, never blocking (Frame, from the page's frame).
//
// Platforms: macOS, Linux, Windows and the Quest app use the same code (getifaddrs / GetAdaptersAddresses). macOS 15 and
// later may hold back the first sends to the home network until the player allows "Local Network" for the app; a send
// the system refuses is counted (Refused) and the page says what to do.
//
// Test builds (UA_TEST_HOOKS) only: UA_TEST_LANFIND_TARGETS="127.0.0.1:<port>[,...]" makes the guest send to these
// loopback addresses only and to no interface at all (two games on one computer; nothing leaves the computer), and
// UA_TEST_LANFIND_LOOPBACK=1 lets a host answer (and a guest take answers from) loopback sources.
namespace LanFindNet
{

// this computer's home-network interfaces (address and mask; LanFind::AskOn holds for each). why: when none
bool HomeSubnets(std::vector<LanFind::Subnet> *out, std::string *why);

// ---- the host
// what the host's lobby shows, given about twice a second by the co-op page (main thread). on = false: no answers.
// The interfaces are read again every few seconds here (never on the receive thread).
void HostSet(bool on, const LanFind::Answer &shown);
// friends at home can see this game in their list now: the option is on, a game is hosted and this computer has a
// home-network interface
bool HostVisible();
// the transport's receive thread: a datagram from srcIp:srcPort (host order) that begins with the format's magic.
// True: taken (never passed on to the transport); *answerLen > 0: send these bytes back to the source.
bool Tap(uint32_t srcIp, uint16_t srcPort, const uint8_t *data, size_t len, uint8_t *answer, size_t *answerLen);
// the counts since HostSet was last turned on (for the log): questions taken, answered, refused by the rules, limited
void HostCounts(uint32_t *asked, uint32_t *answered, uint32_t *refused, uint32_t *limited);
// installs Tap as the transport's ForeignTap (once; harmless when called again)
void Install();

// ---- the guest
class Finder
{
public:
    ~Finder() { Stop(); }
    // starts asking (a new socket, the list emptied); compat: this game's version id; port: the game's port
    bool Start(uint32_t compat, uint16_t port);
    void Stop();
    bool Running() const { return fd >= 0; }
    // the frame: a question round when it is due, the answers that came in, the silent games aged out. True: the list
    // or the quiet state changed (the page builds its rows again)
    bool Frame(uint32_t nowMs);
    const LanFind::List &List() const { return list; }
    bool NoInterface() const { return noInterface; }
    bool Refused() const { return refusedRounds >= 2; }
    uint32_t StartedAt() const { return startedAt; }
    uint32_t Compat() const { return compat; }
    // the game at ip:port may still be joined from here: its address is on one of this computer's home networks now
    // (re-read; a change drops every row) and the port is the game's (test builds: one of the loopback targets)
    bool StillHome(uint32_t ip, uint16_t port);

private:
    void Ask(uint32_t nowMs);
    void LinkChanged();
    bool Read(uint32_t nowMs);

    intptr_t fd = -1;
    uint32_t compat = 0;
    uint16_t port = 0;
    uint32_t startedAt = 0, askedAt = 0;
    bool asked = false;
    uint32_t number = 0, lastNumber = 0;
    std::vector<LanFind::Subnet> mine;
    std::vector<std::pair<uint32_t, uint16_t>> testTargets;   // test builds: loopback targets only
    bool testMode = false;
    bool noInterface = false;
    int refusedRounds = 0;
    bool lastNoInterface = false, lastRefused = false;
    bool linkChanged = false;
    bool partlySaid = false;   // a round where some interfaces' sends were refused and others went out was logged
    uint32_t rounds = 0, answers = 0, dropped = 0, ignored = 0;
    LanFind::LogCounts said;   // what the list did since the last summary line (src/lan_find.h LogCounts)
    void SayCounts(uint32_t nowMs, bool force);
    LanFind::List list;
};

}

#endif
