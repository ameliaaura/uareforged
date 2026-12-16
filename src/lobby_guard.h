#ifndef UA_LOBBY_GUARD_H
#define UA_LOBBY_GUARD_H

#include <cstdint>
#include <string>
#include <vector>

// The co-op lobby's protections for the group (src/coop_page.cpp): what a press of Start, Back or an arrow may do, and
// the page's own questions. A question has a safe answer (chosen when it opens, and what Back, Esc or B give) and the
// answer that changes something for the others below it; only a fresh press (src/fresh_press.h) or a click that went
// down and came up on that row answers it, and Left / Right never do (the same rules as the home network's request,
// src/lan_ask.h). No dependencies (tests/lobby_guard_test.cpp).
namespace LobbyGuard
{

// ---- Start with friends not ready (the host) ----
// Start never leaves a friend behind by itself: the first press waits for everyone (the briefing opens once all are
// ready, however long that takes); only the host's confirmed "Continue without ..." leaves those not ready behind, and it
// is offered only while another friend is ready to play.
struct Guest
{
    int seat = -1;
    std::string name;
    bool ready = false;        // READY, its seat checked
};

enum StartAct
{
    START_NOBODY,   // no friend in the session: nothing to start
    START_OPEN,     // everyone is ready: the briefing opens
    START_WAIT,     // wait for those not ready (nobody is left behind)
    START_ASK       // waiting already and a friend is ready: ask "Continue without ...?" (WAIT chosen)
};

inline int ReadyCount(const std::vector<Guest> &g)
{
    int n = 0;
    for ( const Guest &x : g )
        n += x.ready ? 1 : 0;
    return n;
}

// a press of Start. waiting: the wait for everyone runs already (an earlier press)
inline StartAct StartPress(const std::vector<Guest> &g, bool waiting)
{
    if ( g.empty() )
        return START_NOBODY;
    const int ready = ReadyCount(g);
    if ( ready == (int)g.size() )
        return START_OPEN;
    if ( !waiting )
        return START_WAIT;
    return ready > 0 ? START_ASK : START_WAIT;
}

// the line while Start waits for friends not ready: when another friend is ready a second press asks "Continue without
// ...?", and the line says so (with the names still in it) instead of the plain wait; on the shared map, where the
// question cannot be shown, it points to the lobby
enum WaitWords { WAIT_PLAIN, WAIT_START_AGAIN, WAIT_MAP_TO_LOBBY };

inline WaitWords WaitSays(const std::vector<Guest> &g, bool onMap)
{
    if ( StartPress(g, true) != START_ASK )
        return WAIT_PLAIN;
    return onMap ? WAIT_MAP_TO_LOBBY : WAIT_START_AGAIN;
}

// the wait for everyone is over: every friend still here is ready (it has no time limit)
inline bool WaitDone(const std::vector<Guest> &g)
{
    return !g.empty() && ReadyCount(g) == (int)g.size();
}

// those the question names: the friends not ready when it opened (their seats)
inline std::vector<int> NotReadySeats(const std::vector<Guest> &g)
{
    std::vector<int> s;
    for ( const Guest &x : g )
        if ( !x.ready )
            s.push_back(x.seat);
    return s;
}

// the question still means what it said: one it named is still here and not ready, and another friend is ready
inline bool AskHolds(const std::vector<Guest> &now, const std::vector<int> &asked)
{
    bool named = false;
    for ( const Guest &x : now )
        for ( int s : asked )
            if ( x.seat == s && !x.ready )
                named = true;
    return named && ReadyCount(now) > 0;
}

// the question still says the truth: exactly the friends it named are the ones not ready now (one got ready or left, or a
// new friend is not ready: the group changed), and another friend is ready. When it does not, the page goes back to WAIT
// with the new names and the host decides again (src/coop_page.cpp)
inline bool AskSameGroup(const std::vector<Guest> &now, const std::vector<int> &asked)
{
    std::vector<int> unready = NotReadySeats(now);
    if ( unready.size() != asked.size() || ReadyCount(now) == 0 )
        return false;
    for ( int s : unready )
    {
        bool in = false;
        for ( int a : asked )
            in = in || a == s;
        if ( !in )
            return false;
    }
    return true;
}

// the confirmed answer leaves behind exactly those it named that are still not ready (one that got ready meanwhile, or
// a friend who came after the question, is never left behind)
inline std::vector<int> LeaveBehind(const std::vector<Guest> &now, const std::vector<int> &asked)
{
    std::vector<int> out;
    for ( const Guest &x : now )
        for ( int s : asked )
            if ( x.seat == s && !x.ready )
                out.push_back(s);
    return out;
}

// "PIETER", "PIETER and SIPHO", "PIETER, SIPHO and AISHA" (`and` is the language's word)
inline std::string Names(const std::vector<std::string> &n, const std::string &and_)
{
    std::string o;
    for ( size_t i = 0; i < n.size(); i++ )
    {
        if ( i )
            o += i + 1 == n.size() ? " " + and_ + " " : ", ";
        o += n[i];
    }
    return o;
}

// ---- a question and the pointer ----
// Every question that opens or closes is a new generation. A press of the mouse (or the laser) counts on an answer only
// when it went down and came up on that answer in the question's own generation, and not as the second click of the
// double-click that opened it (a press within kAnswerGuardMs of the opening). The pointer's events of the poll that
// opened the question are not taken at all (src/coop_page.cpp PointerRows).
constexpr uint32_t kAnswerGuardMs = 500;

inline bool AnswerClickCounts(uint32_t pressGen, uint32_t releaseGen, uint32_t nowGen, uint32_t pressMs, uint32_t openedMs)
{
    return pressGen == nowGen && releaseGen == nowGen && (uint32_t)(pressMs - openedMs) >= kAnswerGuardMs;
}

// the answer that changes something is never on the screen row that opened the question (a click there is not taken
// for it): one blank row more above the answers when it would be
inline int AnswerShift(int openerRow, int goRow)
{
    return openerRow >= 0 && openerRow == goRow ? 1 : 0;
}

// the key that steps back wins over a press of Enter / A in the same poll, and a held Esc (its repeats) steps back once
inline bool BackTakes(bool backPressed, bool backRepeat)
{
    return backPressed && !backRepeat;
}

// ---- a question's rows: what a key does ----
enum Answer { ANS_NONE, ANS_SAFE, ANS_GO };

// onGo: the chosen row is the changing answer's. dir: Left / Right (-1 / 1) or 0. fresh: a fresh press of Enter / A or a
// click that went down and came up on the row. back: Back, Esc or B
inline Answer AskKey(bool onGo, int dir, bool fresh, bool back)
{
    if ( back )
        return ANS_SAFE;
    if ( dir != 0 || !fresh )
        return ANS_NONE;
    return onGo ? ANS_GO : ANS_SAFE;
}

// ---- Back, Esc, B and the controller's Start (the co-op page) ----
// One step at a time, the first that applies: the question's safe answer; a start or join in progress stops; typing stops
// (the text is kept); a child page closes; then leaving: a host or a guest in a session is asked first (STAY chosen).
enum BackStep
{
    BACK_ANSWER_SAFE,   // the lobby's question: its safe answer
    BACK_STOP_WAIT,     // a start (GO) or a join waiting for its host stops
    BACK_STOP_TYPING,   // typing in a row stops; the row's text stays
    BACK_CLOSE_CHILD,   // More options, Network, quick phrases, the saved games: back to the page they came from
    BACK_ASK_END,       // the host in its lobby: "End this game for everyone?"
    BACK_ASK_LEAVE,     // a guest in a session: "Leave game?"
    BACK_PAGE           // no session: the page before (Join, Host: the menu; the menu: closed)
};

struct BackFacts
{
    bool asking = false;     // the lobby's question is shown
    bool waiting = false;    // GO waits for briefings, or a join waits for its host
    bool typing = false;     // the player is typing in a row (src/coop_page.cpp Editing)
    bool child = false;      // a child page is shown (a sub-page, quick phrases, the saved games)
    bool inSession = false;  // the lobby of a session (the host's or a guest's)
    bool host = false;
};

inline BackStep Back(const BackFacts &f)
{
    if ( f.asking )
        return BACK_ANSWER_SAFE;
    if ( f.waiting )
        return BACK_STOP_WAIT;
    if ( f.typing )
        return BACK_STOP_TYPING;
    if ( f.child )
        return BACK_CLOSE_CHILD;
    if ( f.inSession )
        return f.host ? BACK_ASK_END : BACK_ASK_LEAVE;
    return BACK_PAGE;
}

// Left / Right act only on rows that hold a value (an option, a choice); a row that does something (Start, Leave, Copy,
// Back) never does on an arrow
inline bool ArrowActs(bool valueRow, int dir)
{
    return dir == 0 || valueRow;
}

// "Friends outside need the invite code": turning it off lets anyone outside the home who knows the address in, so it is
// asked first (KEEP THE INVITE chosen); turning it on is not
inline bool RelaxNeedsAsk(bool onNow, bool wantOn)
{
    return onNow && !wantOn;
}

// ---- the rejoin after a mission (item 11): what the page shows while this game joins the host's next session

// the line's numbers: the try that comes next (1-based, never past the last) and the seconds until it starts
struct RejoinView
{
    int attempt = 1;
    int of = 1;
    int nextSecs = 0;
};

inline RejoinView Rejoin(int triesDone, int maxTries, uint32_t nextAt, uint32_t now)
{
    RejoinView v;
    v.of = maxTries > 0 ? maxTries : 1;
    v.attempt = triesDone + 1 < 1 ? 1 : triesDone + 1 > v.of ? v.of : triesDone + 1;
    const int32_t left = (int32_t)(nextAt - now);
    v.nextSecs = left <= 0 ? 0 : (int)((left + 999) / 1000);
    return v;
}

// one frame of the rejoin: a try under way is looked at (ConnectStep: 0 still waiting, 1 joined, -1 ended) and counts
// only once it has ended; with none under way a new one begins when it is due. Stop cancels a try under way, so the
// page never stops answering while a try waits for the host
enum RejoinAct { RJ_WAIT, RJ_BEGIN, RJ_ENDED_IN, RJ_ENDED_FAILED };

inline RejoinAct RejoinNext(bool inFlight, int step, bool due)
{
    if ( inFlight )
        return step > 0 ? RJ_ENDED_IN : step < 0 ? RJ_ENDED_FAILED : RJ_WAIT;
    return due ? RJ_BEGIN : RJ_WAIT;
}

// the join's refusal (NetJoin::Refusal's numbers; src/coop_page.cpp checks they match)
enum Refused
{
    RF_NONE = 0, RF_STARTED = 1, RF_FULL = 2, RF_VERSION = 3, RF_DATA = 4, RF_NAME = 5, RF_NO_ANSWER = 6,
    RF_SEND_FAILED = 7, RF_SECRET = 8
};

// "Try again" only where the same press can work: no answer, a full or started game (a seat or the lobby may come
// back), a send that failed. Never after a different build or data, a missing or old join key (the box needs the
// host's current invite), or a game that is not co-op: the row says Connect and the box is chosen (something in it has
// to change first)
inline bool RetryHelps(int refused, bool hadKey, bool notCoop)
{
    if ( notCoop )
        return false;
    switch ( refused )
    {
    case RF_VERSION:
    case RF_DATA:
    case RF_NAME:
        return false;
    case RF_SECRET:
        (void)hadKey;   // with or without a key: the invite in the box has to change (or the host's option)
        return false;
    default:
        return true;
    }
}

// a new reply code is advised only when the way opened by the reply codes has closed while the host's session is
// still there: a connection lost or timed out, not a session the host closed or ended, and no try that heard back
// from a host saying no
inline bool AdviseNewReply(bool joinedByReply, bool lostOrTimedOut, bool sessionClosed)
{
    return joinedByReply && lostOrTimedOut && !sessionClosed;
}

// how a guest's connection to the host ended after a mission whose session was kept (NC_STACK_windp::EndKind, mapped
// by src/coop_page.cpp), whether the end came during the debriefing or already while the mission was taken down: only a
// connection that was lost or timed out is joined again by itself. A host that ended the session on purpose, removed
// or released this player or refused it is never tried again: the join page says what happened instead (no attempts,
// no countdown). An end with no recorded cause is not tried either: a plain line and Connect, the player's choice
enum GoneHow { GONE_UNKNOWN, GONE_LOST, GONE_HOST_ENDED, GONE_REMOVED, GONE_REFUSED };

inline bool RejoinsAfter(GoneHow how)
{
    return how == GONE_LOST;
}

// the rows a message under the list may take (needed = the rows it wraps to): an error's advice (up) 3, under the
// hint unless it needs all 3 on the join page; on the join page a message with no second line that needs 3 rows takes
// the hint's row (the chosen row still names the paste key), so a long callsign or a wide font does not push its end
// off the screen; otherwise 2
inline int MsgRows(bool up, bool joinPage, bool alone, int needed)
{
    if ( up )
        return 3;
    return joinPage && alone && needed > 2 ? 3 : 2;
}

inline bool HintShown(bool up, bool joinPage, bool alone, int needed)
{
    if ( up )
        return !(joinPage && needed > 2);   // (an error's advice that needs its 3 rows: the hint gives up its row too)
    return MsgRows(up, joinPage, alone, needed) == 2;
}

// a lobby too short for the hint, the message and a chat row (the message shown in the hint's row): a message wider
// than that row takes a second row from the chat while it is shown, so its end (a long callsign) is not cut off
inline int ShortLobbyMsgRows(int needed)
{
    return needed > 1 ? 2 : 1;
}

// ---- "Remove NAME from the game?" (the host's lobby) ----
// A press on a friend's player row asks first (KEEP chosen, REMOVE below; the question's usual rules above). It acts only
// on the seat and the connection that were pressed: when that friend left, or the seat holds somebody else now, or the
// lobby is no longer the lobby (the mission starts), the question closes as KEEP and nobody is removed. There is no
// block: the same invite lets that friend back in.

// the row offers it: the host, in its lobby, no question open, a friend's seat (never the host's own row)
inline bool RemoveOffered(bool host, bool lobby, bool asking, bool hostSeat, bool seated)
{
    return host && lobby && !asking && !hostSeat && seated;
}

// the question still means what it said: still the lobby, and the seat still holds the connection that was pressed
// (the same connection id and seat generation; a new occupant of the seat has a new one)
inline bool RemoveHolds(bool lobby, uint64_t askedConn, uint32_t askedGen, uint64_t nowConn, uint32_t nowGen)
{
    return lobby && askedConn != 0 && askedGen != 0 && askedConn == nowConn && askedGen == nowGen;
}

// what an answer does: REMOVE acts only while the question holds; KEEP, Back and a question that no longer holds never do
inline bool RemoveActs(Answer a, bool holds)
{
    return a == ANS_GO && holds;
}

}   // namespace LobbyGuard

#endif
