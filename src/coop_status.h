#ifndef UA_COOP_STATUS_H
#define UA_COOP_STATUS_H

#include <string>
#include <vector>

#include "locale/strid.h"

// The co-op page's status line (src/coop_page.cpp): one line under the page's title on every co-op page that says what
// is happening now and what the player can do next. Facts in, a text id and its values out; the page looks the text up
// and fills it (Fill). An error the page shows (a refused join, a port in use) takes the line instead (the page does
// that: Pick is the line when nothing went wrong). No dependencies but the text ids (tests/coop_status_test.cpp).
namespace CoopStatus
{

enum Page { P_MENU, P_HOST, P_JOIN, P_LOBBY, P_SAVES, P_MORE, P_NETWORK };

struct Facts
{
    Page page = P_MENU;
    bool host = false, guest = false;
    bool vr = false;
    std::string hostName;        // a guest: the host's callsign ("" when not known)
    // the host's lobby
    int players = 1;             // in the session, the host included
    std::string joiningName;     // a guest whose data is still being checked
    std::string notReadyName;    // the first guest not ready yet
    std::string returningName;   // a guest still on its way back from the debriefing
    // a guest
    int lookingSecs = -1;        // the join looks for the host's game: seconds so far (-1: not looking)
    bool joining = false;        // in the session, its seat not checked yet
    bool myReady = false;
    bool rejoining = false;      // after a mission: this game joins the host's next session by itself
    int rejoinAttempt = 0;       // ... the try that comes next and the last one (0: not known)
    int rejoinOf = 0;
    int netCheckingSecs = -1;    // the host: the automatic network set-up still runs (seconds so far; -1: done)
    bool inviteCopied = false;   // the host: the invite message is on the clipboard
    bool invitePasted = false;   // the join page: an invite was pasted (Enter joins)
    bool homeOnly = false;       // this invite contains no usable internet destination
    bool manualAddress = false;  // the player explicitly chose Host address in Network
    bool typedInvite = false;    // the field now holds a complete invite, without a clipboard or link
    bool hostEnded = false;      // the join page after the host ended the game (after a mission): who did ("": the host)
    std::string endedBy;
    int homeGames = 0;           // the join page: games listed on the home network that can be joined (src/lan_find.h)
    bool homeListJoin = false;   // the join's host was chosen from that list (no invite)
    bool tryAgain = false;       // the join page: the box holds something and a retry can work (after a problem, Connect or
                                 // Try again is the row chosen: the strip lights Connect)
    // back in the lobby after a shared mission (until the next one starts): what happens next
    bool backFromMission = false;
    std::string nextMission;     // the host: the mission its lobby offers now ("" when not known)
    int homeSecs = -1;           // the join looks for the host on the home network (src/home_join.h): seconds so far
    bool homeSlow = false;       // ... long enough that the page says what to check
    bool homeOffline = false;    // ... because no outside address could be learned (no internet here)
    // the reply step (src/reply_step.h): a guest's reply is needed (seconds left; -1: not now), copied, pasted by the host
    int replyLeft = -1;
    bool replyCopied = false;
    bool replyCame = false;
    int hostPrompt = 0;          // the host's lobby: ReplyStep::Prompt (1: a reply may come, 2: one is on the clipboard)
    bool retryHelps = true;      // the join page after a failed join: the same press can work (else the box must change)
    bool asking = false;         // the lobby's question is open: only the question's own words are shown
};

struct Line
{
    int id = 0;                       // Locale::ADV_* (0: no line)
    std::vector<std::string> args;    // the %s values, in order
    int n = -1;                       // the %d value (-1: none)
};

inline Line Make(int id, const std::string &a = std::string(), int n = -1)
{
    Line l;
    l.id = id;
    if ( !a.empty() )
        l.args.push_back(a);
    l.n = n;
    return l;
}

// a text with its values: each %s takes the next value (the last one again when they run out), %d the number; any other
// '%' is kept. A value is never read as a template
inline std::string Fill(const std::string &tmpl, const std::vector<std::string> &args, int n = -1)
{
    std::string o;
    size_t s = 0;
    for ( size_t i = 0; i < tmpl.size(); i++ )
    {
        if ( tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == 's' )
        {
            if ( !args.empty() )
                o += args[s < args.size() ? s : args.size() - 1];
            s++;
            i++;
        }
        else if ( tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == 'd' )
        {
            o += std::to_string(n < 0 ? 0 : n);
            i++;
        }
        else if ( tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == '%' )
        {
            o += '%';
            i++;
        }
        else
            o += tmpl[i];
    }
    return o;
}

inline Line Pick(const Facts &f)
{
    using namespace Locale;
    const bool named = !f.hostName.empty();
    if ( f.asking )
        return Line();
    switch ( f.page )
    {
    case P_MENU:
        return Make(ADV_ST_MENU);
    case P_HOST:
        return Make(ADV_ST_HOST_PAGE);
    case P_SAVES:
        return Make(ADV_ST_SAVES);
    case P_JOIN:
        if ( f.hostEnded )
            return f.endedBy.empty() ? Make(ADV_RJ_ENDED_LINE_ANY) : Make(ADV_RJ_ENDED_LINE, f.endedBy);
        if ( f.replyLeft >= 0 && f.replyCame )
            return named ? Make(ADV_HJ_REPLY_CAME, f.hostName, f.replyLeft) : Make(ADV_HJ_REPLY_CAME_ANY, std::string(), f.replyLeft);
        if ( f.replyLeft >= 0 && f.replyCopied )
            return named ? Make(ADV_HJ_REPLY_SENT, f.hostName, f.replyLeft) : Make(ADV_HJ_REPLY_SENT_ANY, std::string(), f.replyLeft);
        if ( f.replyLeft >= 0 )
            return named ? Make(ADV_HJ_REPLY_STEPS, f.hostName, f.replyLeft) : Make(ADV_HJ_REPLY_STEPS_ANY, std::string(), f.replyLeft);
        if ( f.homeSecs >= 0 && f.homeSlow )
            return Make(ADV_HJ_HOME_SLOW, std::string(), f.homeSecs);
        if ( f.homeSecs >= 0 && f.homeOffline )
            return named ? Make(ADV_HJ_OFFLINE_LOOK, f.hostName, f.homeSecs) : Make(ADV_HJ_OFFLINE_LOOK_ANY, std::string(), f.homeSecs);
        if ( f.homeSecs >= 0 )
            return named ? Make(ADV_HJ_HOME_LOOK, f.hostName, f.homeSecs) : Make(ADV_HJ_HOME_LOOK_ANY, std::string(), f.homeSecs);
        if ( f.lookingSecs >= 0 )
            return named ? Make(ADV_ST_LOOKING, f.hostName, f.lookingSecs) : Make(ADV_ST_LOOKING_ANY, std::string(), f.lookingSecs);
        // a listed game's address in the box (after Stop, or a refusal a retry can fix): Connect asks that very game,
        // as the step strip says, never "paste the invite" (the page's lanfind part)
        if ( f.homeListJoin && f.tryAgain && named && !f.rejoining )
            return Make(ADV_LF_STATUS_JOIN, f.hostName);
        if ( f.homeOnly ) return Make(ADV_LOCAL_INVITE);
        if ( f.manualAddress ) return Make(ADV_FIELD_DIRECT);
        if ( f.typedInvite ) return Make(ADV_RETURN_CONNECT_TIP);
        if ( f.invitePasted )
            return named ? Make(ADV_ST_PASTED, f.hostName) : Make(ADV_ST_PASTED_ANY);
        return Make(ADV_HJ_JOIN_IDLE);
    case P_MORE:
    case P_NETWORK:
    case P_LOBBY:
        break;
    }
    if ( f.guest )
    {
        const std::string who = named ? f.hostName : std::string("?");
        if ( f.rejoining && f.rejoinAttempt > 0 && f.rejoinOf > 0 )
        {
            Line l = Make(ADV_RJ_LINE);
            l.args = {std::to_string(f.rejoinAttempt), std::to_string(f.rejoinOf)};
            return l;
        }
        if ( f.rejoining )
            return Make(ADV_COOP_REJOIN);
        if ( f.joining )
            return named ? Make(ADV_ST_JOINING, who) : Make(ADV_ST_JOINING_ANY);
        if ( f.myReady )
            return named ? Make(ADV_ST_GUEST_READY, who) : Make(ADV_ST_GUEST_READY_ANY);
        if ( f.backFromMission )
            return Make(ADV_ST_BACK_GUEST);
        if ( f.vr )
            return named ? Make(ADV_ST_GUEST_IN_VR, who) : Make(ADV_ST_GUEST_IN_VR_ANY);
        return named ? Make(ADV_ST_GUEST_IN, who) : Make(ADV_ST_GUEST_IN_ANY);
    }
    if ( !f.host )
        return Make(ADV_ST_MENU);
    if ( f.players < 2 && f.netCheckingSecs >= 0 )
        return Make(ADV_ST_NET_CHECKING, std::string(), f.netCheckingSecs);
    // after a shared mission the host's lobby names the mission it offers next (already chosen: the next open one)
    const bool back = f.backFromMission && !f.nextMission.empty();
    // a friend's reply on the clipboard is offered first (one key lets them in); after a mission the next mission's
    // line comes before the general "paste their reply here" prompt
    if ( f.hostPrompt == 2 )
        return Make(ADV_HJ_HOST_CLIP);
    if ( f.players < 2 && back )
        return Make(ADV_ST_BACK_HOST_ALONE, f.nextMission);
    if ( f.hostPrompt == 1 )
        return Make(ADV_HJ_HOST_WAIT_OUT);
    if ( f.players < 2 && f.inviteCopied )
        return Make(f.homeOnly ? ADV_LOCAL_COPIED : ADV_HJ_COPIED_WAIT);
    if ( f.players < 2 )
        return Make(ADV_ST_HOST_ALONE2);
    if ( !f.returningName.empty() )
        return Make(ADV_FLOW_WAIT_RETURN, f.returningName);
    if ( !f.joiningName.empty() )
        return Make(ADV_ST_HOST_JOINING, f.joiningName);
    if ( !f.notReadyName.empty() )
    {
        if ( !back )
            return Make(ADV_ST_HOST_NOTREADY, f.notReadyName);
        Line l = Make(ADV_ST_BACK_HOST_WAIT, f.nextMission);
        l.args.push_back(f.notReadyName);
        return l;
    }
    return back ? Make(ADV_ST_BACK_HOST_READY, f.nextMission) : Make(ADV_ST_HOST_ALLREADY);
}

// the host's automatic network set-up, once it is done: who can come in (the line under the lobby's list). homeToo: the
// invite also reaches friends in this home (an internet invite holds the home-network address too, src/invite_code.h;
// without one, friends at home are not called ready: the home's own outside address does not answer from inside)
enum NetReach { NR_DIRECT, NR_REPLY, NR_HOME };

inline Line NetSummary(NetReach r, bool homeToo = true)
{
    using namespace Locale;
    if ( !homeToo && r != NR_HOME )
        return Make(r == NR_DIRECT ? ADV_HJ_NET_DIRECT_NH : ADV_HJ_NET_REPLY_NH);
    return Make(r == NR_DIRECT ? ADV_ST_NET_DIRECT : r == NR_REPLY ? ADV_ST_NET_REPLY : ADV_ST_NET_HOME);
}

// a join that failed, in plain words: what happened (the status line) and what to do (the line under the page). The
// host's name when the guest knows it (from the invite message), the two versions as their labels ("0.8.7")
enum Failure { F_NO_ANSWER, F_NO_ANSWER_HOME, F_NO_ANSWER_ADDRESS, F_VERSION, F_FULL, F_STARTED, F_OLD_INVITE };

struct Explained
{
    Line head, advice;
};

inline Explained Explain(Failure f, const std::string &hostName, const std::string &hostVersion, const std::string &myVersion,
                         int port, int seats)
{
    using namespace Locale;
    const bool named = !hostName.empty();
    Explained e;
    switch ( f )
    {
    case F_NO_ANSWER:
        e.head = named ? Make(ADV_ST_NOANSWER_NAMED, hostName) : Make(ADV_ST_NOANSWER);
        e.advice = named ? Make(ADV_ST_NOANSWER_DO_NAMED, hostName) : Make(ADV_ST_NOANSWER_DO);
        break;
    case F_NO_ANSWER_HOME:
        e.head = Make(ADV_LOCAL_INVITE);
        e.advice = Make(ADV_LOCAL_RETRY);
        break;
    case F_NO_ANSWER_ADDRESS:
        e.head = Make(ADV_ST_NOANSWER);
        e.advice = Make(ADV_ST_NOANSWER_ADDR, std::string(), port);
        break;
    case F_VERSION:
        if ( !hostVersion.empty() && hostVersion == myVersion )
        {
            // the same label, another build (a preview): the labels alone would read as the same version
            e.head = named ? Make(ADV_ST_VERSION_BUILD, hostName) : Make(ADV_ST_VERSION_BUILD_ANY);
            e.head.args.push_back(hostVersion);
        }
        else
        {
            e.head = named ? Make(ADV_ST_VERSION_GUEST, hostName) : Make(ADV_ST_VERSION_GUEST_ANY);
            e.head.args.push_back(hostVersion);
            e.head.args.push_back(myVersion);
        }
        e.advice = Make(ADV_ST_VERSION_DO);
        break;
    case F_FULL:
        e.head = named ? Make(ADV_ST_FULL, hostName, seats) : Make(ADV_ST_FULL_ANY, std::string(), seats);
        break;
    case F_STARTED:
        e.head = named ? Make(ADV_ST_STARTED, hostName) : Make(ADV_ST_STARTED_ANY);
        break;
    case F_OLD_INVITE:
        e.head = named ? Make(ADV_ST_OLD_INVITE, hostName) : Make(ADV_ST_OLD_INVITE_ANY);
        break;
    }
    return e;
}

// the host: a friend's game of another version was refused (the name as the friend's game sent it)
inline Line VersionTried(const std::string &name, const std::string &version)
{
    Line l = Make(Locale::ADV_ST_VERSION_HOST, name);
    l.args.push_back(version);
    return l;
}

}

#endif
