#ifndef UA_JOIN_OFFER_H
#define UA_JOIN_OFFER_H

#include "invite_message.h"

// "Join a friend" (src/coop_page.cpp): what fills the join box when the player opens the page. A join link the game was
// started with comes first (src/join_link.h); else an invite the player copied before (the whole message, its link or
// its bare code) is offered from the clipboard, exactly as if it had been pasted: the box filled, "Invite from NAME
// found. Press Enter or A to join." The clipboard is read once, at that moment only (never in the background), and only
// where the system lets a game read it without asking the player (src/clip_quiet.h); its text is never logged or kept.
// Anything that is not one valid invite (no code, two codes, too long) is ignored without a word: the player did not
// paste it. No dependencies but the message reader (tests/join_offer_test.cpp).
namespace JoinOffer
{

enum Source
{
    SRC_NONE = 0,    // the box stays as it is
    SRC_LINK,        // the pending join link's code
    SRC_CLIPBOARD,   // read the clipboard once and offer what it holds (Take)
};

// linkPending: a join link waits (JoinLink::Pending); boxTyped: the box holds text the player typed (not an invite that
// was pasted or offered before: a newer one replaces that); quietRead: the clipboard can be read without a system prompt
inline Source Pick(bool linkPending, bool boxTyped, bool quietRead)
{
    if ( linkPending )
        return SRC_LINK;
    if ( boxTyped || !quietRead )
        return SRC_NONE;
    return SRC_CLIPBOARD;
}

// the clipboard's text, as InviteMessage::Find read it: offered only when it is one valid invite
inline bool Take(const InviteMessage::Result &r)
{
    return r.found == InviteMessage::FOUND && !r.code.empty();
}

// macOS 15.4 and later ask the player ("... would like to paste from ...") when a program reads the general pasteboard
// on its own, unless the player chose "Always allow" for it (NSPasteboard accessBehavior). hasBehavior: the system knows
// accessBehavior (15.4 and later); behavior: its value (0 default = ask on the first read, 1 ask, 2 always allow,
// 3 always deny). Older systems never ask.
inline bool MacQuietRead(bool hasBehavior, long behavior)
{
    return !hasBehavior || behavior == 2;
}

}

#endif
