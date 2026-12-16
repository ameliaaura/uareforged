#ifndef UA_REPLY_STEP_H
#define UA_REPLY_STEP_H

#include <cstdint>
#include <string>

#include "locale/strid.h"
#include "reply_code.h"

// The reply step of a join over the internet without router setup, as both players see it (src/coop_page.cpp). Two
// texts travel between them and the screens always call them the same: "your invite" (host -> friend) and "your reply"
// / "your friend's reply" (friend -> host). The friend's status line says the numbered steps; the host's lobby asks for
// the reply on its main page (no need to open Network (advanced)) and takes it with Ctrl+V there, or with one Enter when
// the clipboard already holds it (looked at once when the host opens the lobby or comes back to the game, never in the
// background, and only where the system does not ask the player: as src/join_offer.h). A paste that is not a reply for
// this game is refused on the status line in plain words. No dependencies but the reply code reader and the text ids (tests/coop_status_test.cpp).
namespace ReplyStep
{

const uint32_t kPromptAfterMs = 15000;   // alone this long with an internet invite out: the host is told a reply may come

// what a paste on the host's lobby means: 0 = take it, else the refusal's text id. cleanOk: the clipboard held text a
// code box takes (src/invite_code.h CleanPaste)
inline int Refusal(bool cleanOk, ReplyCode::Result r)
{
    using namespace Locale;
    if ( !cleanOk )
        return ADV_HJ_REFUSE_TEXT;
    switch ( r )
    {
    case ReplyCode::OK: return 0;
    case ReplyCode::INVITE: return ADV_HJ_REFUSE_INVITE;
    case ReplyCode::OTHER_GAME: return ADV_HJ_REFUSE_OLD;
    case ReplyCode::NEWER: return ADV_HJ_REFUSE_NEWER;
    case ReplyCode::BAD:
    case ReplyCode::NO_ADDRESS:
    default: return ADV_HJ_REFUSE_TYPO;
    }
}

enum Prompt { PROMPT_NONE, PROMPT_WAIT, PROMPT_CLIP };

// the host's lobby: whether to ask for a friend's reply. replyWay: friends outside get in with a reply (the exchange is
// ready); freeSeat: a seat is still free; sinceInvite: how long the invite has been out (since the session opened);
// clipReply: the clipboard holds a reply for this game that was not taken yet
inline Prompt HostPrompt(bool replyWay, bool freeSeat, bool alone, uint32_t sinceInvite, bool clipReply)
{
    if ( !replyWay || !freeSeat )
        return PROMPT_NONE;
    if ( clipReply )
        return PROMPT_CLIP;
    return alone && sinceInvite >= kPromptAfterMs ? PROMPT_WAIT : PROMPT_NONE;
}

// the paste key as this computer's system names it: the texts say Ctrl+V (German Strg+V); a Mac shows Cmd+V (the game
// takes both chords there: src/winp.cpp). Only whole "Ctrl+V" / "Strg+V" words change
inline std::string PasteKeyFor(std::string text, bool mac)
{
    if ( !mac )
        return text;
    for ( const char *from : {"Ctrl+V", "Strg+V"} )
    {
        const std::string f(from);
        for ( size_t at = text.find(f); at != std::string::npos; at = text.find(f, at + 5) )
            text.replace(at, f.size(), "Cmd+V");
    }
    return text;
}

}

#endif
