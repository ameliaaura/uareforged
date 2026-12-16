#ifndef UA_NET_HELPER_GAME_H
#define UA_NET_HELPER_GAME_H

// 2026-12-06: the co-op host's router helper (src/net_helper.h), the game's side: the host's option, the session's
// start and end, the frame's look at the worker's answers, and the wait at quit. Only the co-op page calls it (the
// host's lobby); single player, Skirmish, versus and every guest never do. Nothing here touches the router unless the
// host turned the option on while hosting: the worker and the router library are first used then.

#include <cstdint>
#include <memory>
#include <string>

#include "net_helper.h"

namespace NetHelpGame
{
// this build has the helper (the Quest app has not)
bool Built();

// the host's choice (the profile's file is read and written by the co-op page: src/coop_page.cpp)
bool Option();
void SetOption(bool on);

// a co-op session hosted by this game opened on `port` / ended (every way: leave, lost, quit)
void HostStarted(uint16_t port);
void HostEnded();

// every menu frame: the worker's answers, applied in order whenever they are read (the deadlines are the worker's);
// true when what the lobby shows changed
bool Frame();
// asking once more after the forwarding stopped (the lobby says so)
bool Again();

NetHelp::State Shown();
uint16_t Port();
std::string External();     // the internet address as the router reported it ("" when it did not)
std::string RouterLan();    // this computer's address as the router sees it ("" before an answer)

// the game quits: the mapping is removed, waiting at most NetHelp::kQuitWaitMs (no wait when nothing was ever asked)
void AtQuit();
} // namespace NetHelpGame

#endif
