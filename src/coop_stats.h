#ifndef UA_COOP_STATS_H
#define UA_COOP_STATS_H

// Anonymous usage stats for co-op (opt-in; docs/usage-stats.md, v4 events coop_host and coop_join): what the co-op
// page already knows, turned into the fixed values the stats send. Nothing here keeps or sends anything (the runtime
// is UsageStats::CoopHost* / CoopJoin*, src/usage_stats.h); no code, address, name or time of day ever goes in.
// The value functions need nothing but the two pure network headers below (tests/coop_stats_test.cpp); the small
// hooks at the end are what src/coop_page.cpp calls (one line each there).

#include "net_join.h"
#include "net_punch.h"
#include "usage_stats.h"

namespace CoopStats
{

// The host lobby's "who can come in" (the line under the player list, src/coop_status.h NetSummary) as a stats value:
//   direct     the router forwards the game's port and its own address is public (Outside: ready (direct))
//   reply      friends outside can come in with one reply message (the two-code exchange is ready)
//   off        the player turned both outside options off (router port opening and "without router setup")
//   home_only  no internet seen: no STUN server answered (or none could be looked up) and the router forwarded nothing
//   blocked    every other end: friends outside may not get in
//   ""         the automatic set-up is still running (nothing known yet: not recorded)
// routerOn / punchOn: the two options as the host has them; noInternet: the STUN probe ended with no answer at all.
inline const char *Reach(NetPunch::Reach r, bool routerOn, bool punchOn, bool noInternet)
{
    switch ( r )
    {
    case NetPunch::REACH_CHECKING: return "";
    case NetPunch::REACH_ROUTER: return "direct";
    case NetPunch::REACH_CODES: return "reply";
    default: break;
    }
    if ( !routerOn && !punchOn )
        return "off";
    if ( punchOn && noInternet && r != NetPunch::REACH_INNER )
        return "home_only";
    return "blocked";
}

// How a join attempt was started (the join page): from a join link the system handed to the game (and not edited
// since), an invite pasted on the join page (the whole message, a link or a code), a code typed (or edited after a
// paste), or a typed address (Network page: Join with Address). A join from the list of games on the home network
// (src/coop_page_lanfind.h) is the route "home_list" (JoinStartedHomeList below).
inline const char *Route(bool fromLink, bool pasted, bool codeMode)
{
    if ( pasted )
        return fromLink ? "link" : "paste";
    return codeMode ? "typed" : "address";
}

// A join that did not get in, as the status line tells it (src/coop_status.h Explain): the transport's last refusal
// (NetJoin::Refusal); notCoop: the host's session is not a co-op mission.
inline const char *JoinOutcome(int refusal, bool notCoop)
{
    if ( notCoop )
        return "other";
    switch ( refusal )
    {
    case NetJoin::REFUSE_NONE:
    case NetJoin::REFUSE_NO_ANSWER: return "no_answer";
    case NetJoin::REFUSE_FULL: return "full";
    case NetJoin::REFUSE_STARTED: return "started";
    case NetJoin::REFUSE_VERSION: return "version";
    case NetJoin::REFUSE_SECRET: return "stale_invite";
    default: return "other";
    }
}

// ---- the co-op page's hooks (main thread; each a no-op unless the player said yes to usage stats)
// A join the player started: Begin with how it was started (a join link's code not edited since, a paste, typed).
inline void JoinStarted(bool pasted, bool codeMode)
{
    UsageStats::CoopJoinBegin(Route(UsageStats::CoopJoinLinked(), pasted, codeMode));
}
// A join started from "Games on your home network" (Enter, a click or A on a listed game)
inline void JoinStartedHomeList()
{
    UsageStats::CoopJoinBegin("home_list");
}
// Connect with a code the join box refused before any connect (a typo, a newer kind, no usable address, another port).
inline void JoinCodeRefused(bool pasted)
{
    JoinStarted(pasted, true);
    UsageStats::CoopJoinEnd("bad_code");
}
// The host lobby, every frame it is shown: the reach line's value and how many guests sit in the lobby.
inline void HostFrame(NetPunch::Reach r, bool routerOn, bool punchOn, bool noInternet, int guestsSeated)
{
    UsageStats::CoopHostFrame(Reach(r, routerOn, punchOn, noInternet), guestsSeated);
}

}

#endif
