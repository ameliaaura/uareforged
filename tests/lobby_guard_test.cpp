// The co-op lobby's protections for the group (src/lobby_guard.h): Start never leaves a friend behind by itself, the
// lobby's questions answer only to a fresh press on their rows and give their safe answer to Back.
// No SDL, no network.
//   c++ -std=c++14 -Wall -Isrc tests/lobby_guard_test.cpp -o lobby_guard_test
#include "lobby_guard.h"

#include <cstdio>
#include <string>
#include <vector>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

using namespace LobbyGuard;

static Guest G(int seat, const char *name, bool ready)
{
    Guest g;
    g.seat = seat;
    g.name = name;
    g.ready = ready;
    return g;
}

static void StartWithFriends()
{
    Check(StartPress({}, false) == START_NOBODY, "nobody in: nothing to start");
    Check(StartPress({G(1, "PIETER", true)}, false) == START_OPEN, "everyone ready: the briefing opens");
    Check(StartPress({G(1, "PIETER", true), G(2, "SIPHO", true)}, true) == START_OPEN, "everyone ready while waiting: it opens");

    // the only friend is not ready: Start waits, however often it is pressed; it never offers to go on alone
    const std::vector<Guest> one = {G(1, "PIETER", false)};
    Check(StartPress(one, false) == START_WAIT, "one friend not ready: the first press waits");
    Check(StartPress(one, true) == START_WAIT, "one friend not ready: a second press still waits (nobody else to play with)");
    Check(!WaitDone(one), "the wait is not over while the friend is not ready (no time limit)");

    // two friends, one ready: the first press waits, the second asks (WAIT chosen); nobody is left behind by the press
    std::vector<Guest> two = {G(1, "PIETER", true), G(2, "SIPHO", false)};
    Check(StartPress(two, false) == START_WAIT, "a friend not ready: the first press waits, it does not ask yet");
    Check(StartPress(two, true) == START_ASK, "a second press while another friend is ready: the question");
    Check(NotReadySeats(two) == std::vector<int>{2}, "the question names the friend not ready");
    Check(AskHolds(two, {2}), "the question holds while the named friend is still not ready");

    // the friend gets ready during the question: it no longer applies, and nobody would be left behind
    two[1].ready = true;
    Check(!AskHolds(two, {2}), "the named friend got ready: the question closes");
    Check(LeaveBehind(two, {2}).empty(), "... and its answer leaves nobody behind");
    Check(WaitDone(two), "everyone ready: the wait is over, the briefing opens");

    // a friend who came after the question is never left behind by it; one who left is not named any more
    const std::vector<Guest> three = {G(1, "PIETER", true), G(2, "SIPHO", false), G(3, "AISHA", false)};
    Check(LeaveBehind(three, {2}) == std::vector<int>{2}, "only the friends the question named are left behind");
    const std::vector<Guest> gone = {G(1, "PIETER", true), G(3, "AISHA", false)};
    Check(!AskHolds(gone, {2}), "the named friend left: the question closes");

    // the friend who was ready left meanwhile: nobody to continue with, the question closes
    const std::vector<Guest> noneReady = {G(2, "SIPHO", false)};
    Check(!AskHolds(noneReady, {2}), "nobody else ready: the question closes");

    // four players: two not ready
    const std::vector<Guest> four = {G(1, "PIETER", true), G(2, "SIPHO", false), G(3, "AISHA", false)};
    Check(StartPress(four, true) == START_ASK && NotReadySeats(four) == std::vector<int>({2, 3}), "four players: both not ready are named");
    Check(Names({"SIPHO", "AISHA"}, "and") == "SIPHO and AISHA", "two names");
    Check(Names({"PIETER", "SIPHO", "AISHA"}, "and") == "PIETER, SIPHO and AISHA", "three names");
    Check(Names({"SIPHO"}, "and") == "SIPHO", "one name");
}

static void AskKeys()
{
    Check(AskKey(true, 1, true, false) == ANS_NONE && AskKey(true, -1, true, false) == ANS_NONE, "Left / Right never answer");
    Check(AskKey(true, 0, false, false) == ANS_NONE, "a held or early Enter / A does not answer");
    Check(AskKey(true, 0, true, false) == ANS_GO, "a fresh press on the changing answer");
    Check(AskKey(false, 0, true, false) == ANS_SAFE, "a fresh press on the safe answer");
    Check(AskKey(true, 0, false, true) == ANS_SAFE && AskKey(true, 1, true, true) == ANS_SAFE, "Back, Esc, B: the safe answer");
}

static void BackOrder()
{
    BackFacts f;
    f.inSession = true;
    f.host = true;
    Check(Back(f) == BACK_ASK_END, "the host's lobby: Back asks to end the game (it never ends it at once)");
    f.host = false;
    Check(Back(f) == BACK_ASK_LEAVE, "a guest's lobby: Back asks to leave");
    f.child = true;
    Check(Back(f) == BACK_CLOSE_CHILD, "a child page closes first");
    f.typing = true;
    Check(Back(f) == BACK_STOP_TYPING, "typing stops before a page closes");
    f.waiting = true;
    Check(Back(f) == BACK_STOP_WAIT, "a start or join in progress stops first");
    f.asking = true;
    Check(Back(f) == BACK_ANSWER_SAFE, "a question open: its safe answer");
    BackFacts none;
    Check(Back(none) == BACK_PAGE, "no session: the page before");

    // back out of the chat twice: the first stops typing, the second asks (the session goes on either way)
    BackFacts chat;
    chat.inSession = chat.host = chat.typing = true;
    Check(Back(chat) == BACK_STOP_TYPING, "chat, first Back: typing stops");
    chat.typing = false;
    Check(Back(chat) == BACK_ASK_END, "chat, second Back: the question, not the end");
    // the Network page twice: it closes, then the question
    BackFacts net;
    net.inSession = net.host = net.child = true;
    Check(Back(net) == BACK_CLOSE_CHILD, "Network, first Back: the page closes");
    net.child = false;
    Check(Back(net) == BACK_ASK_END, "Network, second Back: the question");
}

static void Arrows()
{
    Check(!ArrowActs(false, 1) && !ArrowActs(false, -1), "Left / Right never act on an action row (Start, Leave, Copy)");
    Check(ArrowActs(false, 0), "Enter acts on an action row");
    Check(ArrowActs(true, 1) && ArrowActs(true, -1), "Left / Right change a value row");
    Check(RelaxNeedsAsk(true, false), "turning off \"friends outside need the invite code\" is asked first");
    Check(!RelaxNeedsAsk(false, true), "turning it on is not");
}

static void RejoinLine()
{
    RejoinView v = Rejoin(0, 24, 1000, 0);
    Check(v.attempt == 1 && v.of == 24 && v.nextSecs == 1, "before the first try: attempt 1 of 24, in 1 s");
    v = Rejoin(1, 24, 5000, 3001);
    Check(v.attempt == 2 && v.nextSecs == 2, "one try failed: attempt 2 of 24, the next in 2 s (rounded up)");
    v = Rejoin(3, 24, 100, 200);
    Check(v.attempt == 4 && v.nextSecs == 0, "a try due now: 0 s, never negative");
    v = Rejoin(30, 24, 0, 0);
    Check(v.attempt == 24, "never past the last attempt");
    v = Rejoin(2, 24, 0xFFFFFF00u + 3000u, 0xFFFFFF00u);
    Check(v.nextSecs == 3, "the clock wrapping round keeps the seconds right");
}

static void RetryRow()
{
    Check(RetryHelps(RF_NO_ANSWER, false, false) && RetryHelps(RF_NO_ANSWER, true, false), "no answer: Try again");
    Check(RetryHelps(RF_FULL, true, false) && RetryHelps(RF_STARTED, true, false), "a full or started game: Try again");
    Check(RetryHelps(RF_SEND_FAILED, false, false), "a send that failed: Try again");
    Check(!RetryHelps(RF_VERSION, true, false) && !RetryHelps(RF_DATA, true, false), "a different build or data: no Try again");
    Check(!RetryHelps(RF_SECRET, true, false), "an old invite's key: no Try again (a new invite is needed)");
    Check(!RetryHelps(RF_SECRET, false, false), "a typed address refused for a missing key: no Try again (the invite is needed)");
    Check(!RetryHelps(RF_NONE, false, true), "a game that is not co-op: no Try again");
    Check(!RetryHelps(RF_NAME, false, false), "no free player name: no Try again");
}

static void NewReply()
{
    Check(AdviseNewReply(true, true, false), "joined by reply codes, the connection lost, the session still there: a new reply");
    Check(!AdviseNewReply(true, true, true), "the session itself closed: never a new reply");
    Check(!AdviseNewReply(true, false, false), "the host ended it: never a new reply");
    Check(!AdviseNewReply(false, true, false), "not joined by reply codes: never a new reply");
}

static void RejoinOrNot()
{
    Check(RejoinsAfter(GONE_LOST), "a lost connection (or one the host stopped hearing): the rejoin");
    Check(!RejoinsAfter(GONE_UNKNOWN), "an end with no recorded cause: no rejoin (a plain line and Connect)");
    Check(!RejoinsAfter(GONE_HOST_ENDED), "the host ended the session on purpose: no rejoin");
    Check(!RejoinsAfter(GONE_REMOVED), "removed or left behind by the host: no rejoin");
    Check(!RejoinsAfter(GONE_REFUSED), "refused: no rejoin");
}

// a rejoin try under way is followed a frame at a time: never waited for, counted only once it has ended
static void RejoinSteps()
{
    Check(RejoinNext(false, 0, false) == RJ_WAIT, "no try under way, not due: wait (the countdown)");
    Check(RejoinNext(false, 0, true) == RJ_BEGIN, "no try under way, due: a try begins");
    Check(RejoinNext(true, 0, true) == RJ_WAIT, "a try under way with no answer yet: the page goes on (Stop still works)");
    Check(RejoinNext(true, 0, false) == RJ_WAIT, "... whatever the clock says");
    Check(RejoinNext(true, 1, false) == RJ_ENDED_IN, "a try that joined: ended, in");
    Check(RejoinNext(true, -1, true) == RJ_ENDED_FAILED, "a try that failed: ended, counted; never a second try in the same frame");
    // the attempt shown while a try is under way is the one running (tries are counted when they end)
    Check(Rejoin(0, 24, 0, 5).attempt == 1 && Rejoin(0, 24, 0, 5).nextSecs == 0, "the first try under way: attempt 1, trying now");
    Check(Rejoin(23, 24, 0, 5).attempt == 24, "the last try under way: attempt 24 of 24");
}

static void MessageRows()
{
    Check(MsgRows(false, true, true, 3) == 3, "the host ended the game, the message needs 3 rows on the join page: it gets 3");
    Check(!HintShown(false, true, true, 3), "... and the hint gives up its row");
    Check(MsgRows(false, true, true, 2) == 2 && HintShown(false, true, true, 2), "a message that fits in 2: the hint stays");
    Check(MsgRows(false, true, false, 3) == 2, "a message with a second line: 2 rows, as before");
    Check(MsgRows(false, false, true, 3) == 2 && HintShown(false, false, true, 3), "the lobby: 2 rows and the hint, as before");
    Check(MsgRows(true, true, true, 2) == 3 && HintShown(true, true, true, 2), "an error's advice in 2 rows: hint kept, as before");
    Check(MsgRows(true, true, true, 3) == 3 && !HintShown(true, true, true, 3),
          "an error's advice that needs 3 rows on the join page (the join code tip, 1998 look): the hint gives way");
    Check(HintShown(true, false, true, 3), "an error's advice in the lobby: hint kept, as before");
    Check(ShortLobbyMsgRows(1) == 1, "a short lobby, the message fits its row: one row, the chat keeps its rows");
    Check(ShortLobbyMsgRows(2) == 2 && ShortLobbyMsgRows(3) == 2, "a short lobby, a longer message: two rows, not cut off");
}

static void QuestionClicks()
{
    Check(AnswerClickCounts(4, 4, 4, 2000, 1000), "a down and an up on the answer in its own question, after the guard: counts");
    Check(!AnswerClickCounts(3, 4, 4, 2000, 1000), "a press from before the question opened (the old page): never counts");
    Check(!AnswerClickCounts(4, 4, 5, 2000, 1000), "the question closed or another opened meanwhile: never counts");
    Check(!AnswerClickCounts(4, 4, 4, 1200, 1000), "the second click of the double-click that opened it: not counted");
    Check(AnswerClickCounts(4, 4, 4, 1500, 1000), "... a click half a second later counts");
    Check(AnswerShift(3, 3) == 1 && AnswerShift(3, 4) == 0 && AnswerShift(-1, 3) == 0,
          "the changing answer is moved off the row that opened the question, and only then");
    Check(BackTakes(true, false), "Back alone, or with Enter / A in the same poll: Back wins");
    Check(!BackTakes(true, true), "a held Esc's repeats: no second step back");
    Check(!BackTakes(false, false), "no Back: nothing");
}

static void WithoutGroup()
{
    std::vector<Guest> g(3);
    g[0].seat = 1; g[0].ready = true;
    g[1].seat = 2; g[1].ready = false;
    g[2].seat = 3; g[2].ready = false;
    const std::vector<int> asked = {2, 3};
    Check(AskSameGroup(g, asked), "the same friends not ready, one ready: the question still says the truth");
    std::vector<Guest> h = g;
    h[1].ready = true;
    Check(!AskSameGroup(h, asked), "one named friend got ready: back to WAIT with the new names");
    h = g;
    h.erase(h.begin() + 2);
    Check(!AskSameGroup(h, asked), "one named friend left: back to WAIT");
    h = g;
    Guest n;
    n.seat = 4;
    h.push_back(n);
    Check(!AskSameGroup(h, asked), "a new friend who is not ready: back to WAIT (the question never named them)");
    h = g;
    h[0].ready = false;
    Check(!AskSameGroup(h, asked), "nobody ready any more: back to WAIT");
}

static void RemoveGuest()
{
    Check(RemoveOffered(true, true, false, false, true), "the host's lobby, a friend's row: Remove is offered");
    Check(!RemoveOffered(true, true, false, true, true), "the host's own row: never");
    Check(!RemoveOffered(false, true, false, false, true), "a guest's lobby: never");
    Check(!RemoveOffered(true, false, false, false, true), "not in the lobby (the mission starts, a rejoin): never");
    Check(!RemoveOffered(true, true, true, false, true), "another question is open: never two at once");
    Check(!RemoveOffered(true, true, false, false, false), "a free seat: nothing to remove");
    Check(RemoveHolds(true, 41, 3, 41, 3), "the same seat, connection and generation: the question holds");
    Check(!RemoveHolds(true, 41, 3, 0, 0), "the friend left meanwhile (the seat is free): it closes");
    Check(!RemoveHolds(true, 41, 3, 57, 4), "the seat has a new occupant: it closes, the newcomer is not removed");
    Check(!RemoveHolds(true, 41, 3, 41, 4), "the same connection id, a new seat generation: it closes");
    Check(!RemoveHolds(false, 41, 3, 41, 3), "the mission starts while it is open: it closes");
    Check(!RemoveHolds(true, 0, 0, 0, 0), "nothing was pressed: it never holds");
    Check(RemoveActs(ANS_GO, true), "REMOVE while it holds: the friend is removed");
    Check(!RemoveActs(ANS_GO, false), "REMOVE after it stopped holding: nobody is removed");
    Check(!RemoveActs(ANS_SAFE, true) && !RemoveActs(ANS_NONE, true), "KEEP, or a key that does not answer: nobody is removed");
    Check(!RemoveActs(AskKey(true, 1, true, false), true) && !RemoveActs(AskKey(true, -1, true, false), true),
          "Left / Right on REMOVE: nobody is removed");
    Check(!RemoveActs(AskKey(true, 0, false, false), true), "a held Enter / A (not a fresh press) on REMOVE: nobody is removed");
    Check(!RemoveActs(AskKey(true, 0, true, true), true), "Back, Esc or B on REMOVE: KEEP");
    Check(RemoveActs(AskKey(true, 0, true, false), true), "a fresh press of Enter / A (or a click) on REMOVE: removed");
}

int main()
{
    StartWithFriends();
    AskKeys();
    BackOrder();
    Arrows();
    RejoinLine();
    RetryRow();
    NewReply();
    RejoinOrNot();
    RejoinSteps();
    MessageRows();
    QuestionClicks();
    WithoutGroup();
    RemoveGuest();
    printf("lobby_guard_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
