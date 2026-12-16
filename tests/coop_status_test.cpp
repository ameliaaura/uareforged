// The co-op page's status line (src/coop_status.h): the line each page and lobby state picks, the plain words for a
// failed join (both versions shown, the port named, the host's name when known), and the text filling, with values that
// look like templates or hold control characters. No SDL, no network.
//   c++ -std=c++14 -Wall -Isrc tests/coop_status_test.cpp -o coop_status_test
#include "coop_status.h"
#include "coop_steps.h"
#include "home_join.h"
#include "reply_step.h"

#include <cstdio>
#include <string>

using namespace CoopStatus;
using namespace Locale;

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

static Facts Lobby(bool host)
{
    Facts f;
    f.page = P_LOBBY;
    f.host = host;
    f.guest = !host;
    return f;
}

int main()
{
    // the pages before a session
    {
        Facts f;
        Check(Pick(f).id == ADV_ST_MENU, "menu");
        f.page = P_HOST;
        Check(Pick(f).id == ADV_ST_HOST_PAGE, "host page");
        f.page = P_SAVES;
        Check(Pick(f).id == ADV_ST_SAVES, "saves");
        f.page = P_JOIN;
        Check(Pick(f).id == ADV_HJ_JOIN_IDLE, "join idle");
        f.lookingSecs = 3;
        Line l = Pick(f);
        Check(l.id == ADV_ST_LOOKING_ANY && l.n == 3, "looking, host unknown");
        f.hostName = "Thandi";
        l = Pick(f);
        Check(l.id == ADV_ST_LOOKING && l.args.size() == 1 && l.args[0] == "Thandi" && l.n == 3, "looking for Thandi");
        f.lookingSecs = 0;
        Check(Pick(f).n == 0, "looking: second zero counts");
        f.lookingSecs = -1;
        f.invitePasted = true;
        l = Pick(f);
        Check(l.id == ADV_ST_PASTED && l.args[0] == "Thandi", "an invite pasted: Enter joins");
        f.hostName.clear();
        Check(Pick(f).id == ADV_ST_PASTED_ANY, "an invite without a name");
        f.homeOnly = true;
        Check(Pick(f).id == ADV_LOCAL_INVITE, "a pasted local invite warns before joining");
        f.invitePasted = false;
        f.typedInvite = true;
        Check(Pick(f).id == ADV_LOCAL_INVITE, "the same warning for typed codes");
        f.homeOnly = f.typedInvite = false;
        f.invitePasted = true;
        f.lookingSecs = 1;
        Check(Pick(f).id == ADV_ST_LOOKING_ANY, "looking wins over pasted");
    }
    // the host's lobby
    {
        Facts f = Lobby(true);
        Check(Pick(f).id == ADV_ST_HOST_ALONE2, "host alone");
        f.players = 2;
        Check(Pick(f).id == ADV_ST_HOST_ALLREADY, "all ready");
        f.notReadyName = "Pieter";
        Line l = Pick(f);
        Check(l.id == ADV_ST_HOST_NOTREADY && l.args[0] == "Pieter", "not ready");
        f.joiningName = "Sipho";
        l = Pick(f);
        Check(l.id == ADV_ST_HOST_JOINING && l.args[0] == "Sipho", "joining before not ready");
        f.returningName = "Aisha";
        l = Pick(f);
        Check(l.id == ADV_FLOW_WAIT_RETURN && l.args[0] == "Aisha", "returning first");
        f.players = 1;
        Check(Pick(f).id == ADV_ST_HOST_ALONE2, "alone wins over stale names");
        f.netCheckingSecs = 2;
        l = Pick(f);
        Check(l.id == ADV_ST_NET_CHECKING && l.n == 2, "alone, the network set-up still running");
        f.inviteCopied = true;
        Check(Pick(f).id == ADV_ST_NET_CHECKING, "copied but still checking: the set-up line");
        f.netCheckingSecs = -1;
        Check(Pick(f).id == ADV_HJ_COPIED_WAIT, "invite copied, waiting");
        f.homeOnly = true;
        Check(Pick(f).id == ADV_LOCAL_COPIED, "host warns before sharing a home-only invite");
        f.homeOnly = false;
        f.netCheckingSecs = 2;
        f.players = 2;
        Check(Pick(f).id != ADV_ST_NET_CHECKING, "a friend in: the set-up line gives way");
        Check(NetSummary(NR_DIRECT).id == ADV_ST_NET_DIRECT && NetSummary(NR_REPLY).id == ADV_ST_NET_REPLY &&
              NetSummary(NR_HOME).id == ADV_ST_NET_HOME, "who can come in");
    }
    // the guest's lobby
    {
        Facts f = Lobby(false);
        Check(Pick(f).id == ADV_ST_GUEST_IN_ANY, "guest in, host unknown");
        f.hostName = "Thandi";
        Line l = Pick(f);
        Check(l.id == ADV_ST_GUEST_IN && l.args[0] == "Thandi", "guest in");
        f.vr = true;
        Check(Pick(f).id == ADV_ST_GUEST_IN_VR, "guest in, VR");
        f.myReady = true;
        Check(Pick(f).id == ADV_ST_GUEST_READY, "guest ready");
        f.joining = true;
        Check(Pick(f).id == ADV_ST_JOINING, "joining first");
        f.rejoining = true;
        Check(Pick(f).id == ADV_COOP_REJOIN, "rejoin first");
        f = Lobby(false);
        f.myReady = true;
        Check(Pick(f).id == ADV_ST_GUEST_READY_ANY, "guest ready, host unknown");
        f = Lobby(false);
        f.joining = true;
        Check(Pick(f).id == ADV_ST_JOINING_ANY && Pick(f).args.empty(), "joining, host unknown");
        Facts none;
        none.page = P_LOBBY;
        Check(Pick(none).id == ADV_ST_MENU, "a lobby with no role");
    }
    // a failed join in plain words
    {
        Explained e = Explain(F_NO_ANSWER, std::string(), std::string(), std::string(), 61234, 4);
        Check(e.head.id == ADV_ST_NOANSWER && e.advice.id == ADV_ST_NOANSWER_DO, "no answer");
        e = Explain(F_NO_ANSWER_HOME, "Thandi", "", "", 61234, 4);
        Check(e.head.id == ADV_LOCAL_INVITE && e.advice.id == ADV_LOCAL_RETRY, "a local timeout offers to swap hosts");
        e = Explain(F_NO_ANSWER, "Thandi", std::string(), std::string(), 61234, 4);
        Check(e.head.id == ADV_ST_NOANSWER_NAMED && e.advice.id == ADV_ST_NOANSWER_DO_NAMED && e.advice.args[0] == "Thandi",
              "no answer, named");
        e = Explain(F_NO_ANSWER_ADDRESS, std::string(), std::string(), std::string(), 61300, 4);
        Check(e.advice.id == ADV_ST_NOANSWER_ADDR && e.advice.n == 61300, "no answer at an address: the port in use");
        e = Explain(F_VERSION, std::string(), "0.8.7", "0.8.6", 61234, 4);
        Check(e.head.id == ADV_ST_VERSION_GUEST_ANY && e.head.args.size() == 2 && e.head.args[0] == "0.8.7" && e.head.args[1] == "0.8.6",
              "version: both labels, the host's first");
        Check(e.advice.id == ADV_ST_VERSION_DO, "version: what to do");
        e = Explain(F_VERSION, "Thandi", "0.8.7", "0.8.6", 61234, 4);
        Check(e.head.id == ADV_ST_VERSION_GUEST && e.head.args.size() == 3 && e.head.args[0] == "Thandi", "version, named");
        e = Explain(F_VERSION, std::string(), "0.8.7", "0.8.7", 61234, 4);
        Check(e.head.id == ADV_ST_VERSION_BUILD_ANY && e.head.args.size() == 1, "same label, another build");
        e = Explain(F_FULL, std::string(), std::string(), std::string(), 61234, 4);
        Check(e.head.id == ADV_ST_FULL_ANY && e.head.n == 4, "full: seats");
        e = Explain(F_STARTED, "Thandi", std::string(), std::string(), 61234, 4);
        Check(e.head.id == ADV_ST_STARTED && e.advice.id == 0, "started");
        e = Explain(F_OLD_INVITE, std::string(), std::string(), std::string(), 61234, 4);
        Check(e.head.id == ADV_ST_OLD_INVITE_ANY, "old invite");
        Line v = VersionTried("Pieter", "0.8.6");
        Check(v.id == ADV_ST_VERSION_HOST && v.args.size() == 2 && v.args[1] == "0.8.6", "host: who tried with which version");
    }
    // back in the lobby after a shared mission: what happens next
    {
        Facts f;
        f.page = P_LOBBY;
        f.guest = true;
        f.hostName = "Thandi";
        f.backFromMission = true;
        Check(Pick(f).id == ADV_ST_BACK_GUEST, "guest back, not ready: ready up for the next mission");
        f.vr = true;
        Check(Pick(f).id == ADV_ST_BACK_GUEST, "... in VR too");
        f.myReady = true;
        Check(Pick(f).id == ADV_ST_GUEST_READY, "guest back and ready: waiting for the host to start");
        f.myReady = false;
        f.rejoining = true;
        Check(Pick(f).id == ADV_COOP_REJOIN, "guest still rejoining: says so first");
        f.rejoinAttempt = 2;
        f.rejoinOf = 24;
        {
            const Line l = Pick(f);
            Check(l.id == ADV_RJ_LINE && l.args.size() == 2 && l.args[0] == "2" && l.args[1] == "24",
                  "guest rejoining: the attempt and the last one (\"attempt 2 of 24\")");
        }
        f.rejoinAttempt = f.rejoinOf = 0;
        f.rejoining = false;
        {
            Facts j;
            j.page = P_JOIN;
            j.hostEnded = true;
            j.endedBy = "THANDI";
            Check(Pick(j).id == ADV_RJ_ENDED_LINE && Pick(j).args.size() == 1 && Pick(j).args[0] == "THANDI",
                  "join page after the host ended the game: says who ended it");
            j.endedBy.clear();
            Check(Pick(j).id == ADV_RJ_ENDED_LINE_ANY, "... the host when its name is not known");
            j.hostEnded = false;
            Check(Pick(j).id != ADV_RJ_ENDED_LINE && Pick(j).id != ADV_RJ_ENDED_LINE_ANY, "... and only then");
        }
        f.rejoining = true;
        f.rejoining = false;
        f.joining = true;
        Check(Pick(f).id == ADV_ST_JOINING, "guest's seat still checked: joining first");
        f.joining = false;
        f.backFromMission = false;
        f.vr = false;
        Check(Pick(f).id == ADV_ST_GUEST_IN, "not back from a mission: the first arrival's line as before");

        Facts h;
        h.page = P_LOBBY;
        h.host = true;
        h.players = 3;
        h.backFromMission = true;
        h.nextMission = "Skull Alley";
        h.notReadyName = "Pieter";
        Line l = Pick(h);
        Check(l.id == ADV_ST_BACK_HOST_WAIT && l.args.size() == 2 && l.args[0] == "Skull Alley" && l.args[1] == "Pieter",
              "host back: the next mission and who is not ready");
        Check(Fill("Next mission: %s. Waiting for %s.", l.args, l.n) == "Next mission: Skull Alley. Waiting for Pieter.",
              "host back: the line filled");
        h.returningName = "Aisha";
        Check(Pick(h).id == ADV_FLOW_WAIT_RETURN, "host: a player still in the debriefing comes first");
        h.returningName.clear();
        h.joiningName = "Sipho";
        Check(Pick(h).id == ADV_ST_HOST_JOINING, "host: a joining friend comes first");
        h.joiningName.clear();
        h.notReadyName.clear();
        l = Pick(h);
        Check(l.id == ADV_ST_BACK_HOST_READY && l.args.size() == 1 && l.args[0] == "Skull Alley", "host back, all ready: start the named mission");
        h.players = 1;
        h.inviteCopied = true;
        l = Pick(h);
        Check(l.id == ADV_ST_BACK_HOST_ALONE && l.args[0] == "Skull Alley", "host back alone: copy the invite again");
        h.netCheckingSecs = 4;
        Check(Pick(h).id == ADV_ST_NET_CHECKING, "host back alone, the network set-up runs: that first");
        h.netCheckingSecs = -1;
        h.nextMission.clear();
        Check(Pick(h).id == ADV_HJ_COPIED_WAIT, "no mission name known: the lines as before (invite copied: send it to your friend)");
        h.backFromMission = false;
        h.nextMission = "Skull Alley";
        h.players = 2;
        Check(Pick(h).id == ADV_ST_HOST_ALLREADY, "not back from a mission: the lines as before");
        const int ids[] = {ADV_ST_BACK_GUEST, ADV_ST_BACK_HOST_WAIT, ADV_ST_BACK_HOST_READY, ADV_ST_BACK_HOST_ALONE};
        for ( int id : ids )
            Check(id >= 1480 && id < 1500 && id < ADV_MAX, "the new ids in 1480-1499");
    }
    // filling
    {
        Check(Fill("%s has %s, you have %s.", {"Thandi", "0.8.7", "0.8.6"}) == "Thandi has 0.8.7, you have 0.8.6.", "three values");
        Check(Fill("Is %s there? %s may need ...", {"Thandi"}) == "Is Thandi there? Thandi may need ...", "the last value again");
        Check(Fill("%d s", {}, 12) == "12 s", "number");
        Check(Fill("%d s", {}) == "0 s", "no number");
        Check(Fill("100%% %x", {}) == "100% %x", "other percent signs kept");
        Check(Fill("%s", {"%s%d%%"}, 5) == "%s%d%%", "a value is never a template");
        Check(Fill("%s", {}) == "", "no values");
        Check(Fill("end %", {"x"}) == "end %", "a percent at the end");
        const std::string ctl = std::string("a\x01" "b\n", 4);
        Check(Fill("[%s]", {ctl}) == "[" + ctl + "]", "control characters pass through unchanged (the page cleans names)");
    }
    // the ids stay in the easy-join block
    {
        const int ids[] = {ADV_ST_MENU, ADV_ST_HOST_ALONE, ADV_ST_VERSION_HOST, ADV_ST_TRY_AGAIN, ADV_ST_DIAG_SAVED};
        for ( int id : ids )
            Check(id >= 1400 && id < 1500 && id < ADV_MAX, "id in 1400-1499");
    }
    // a friend in the host's home (src/home_join.h): one home when the outside addresses match; the home-network address
    // is on this computer's own network; the stages of the look; the status line for it
    {
        using namespace HomeJoin;
        const uint32_t pub = 198u << 24 | 51u << 16 | 100u << 8 | 7u, pub2 = pub + 1;
        Check(SameHome(true, pub, pub) && !SameHome(true, pub2, pub) && !SameHome(false, pub, pub) && !SameHome(true, 0, 0),
              "one home only when this computer's outside address (an answer came) is the invite's");
        const uint32_t home = 192u << 24 | 168u << 16 | 68u << 8 | 126u;
        // the decision: once, at the first verdict; released only for one home or no internet, and only with a home address
        Decision d;
        d.Begin(home, pub);
        Check(!d.Release() && d.Verdict(true, pub) && d.Release() && !d.Verdict(true, pub2) && d.Release(), "one home: released, once");
        d.Begin(home, pub);
        Check(!d.Verdict(true, pub2) && !d.Release() && !d.Verdict(true, pub) && !d.Verdict(false, 0) && !d.Release(),
              "another home: never released, not by a later answer either");
        d.Begin(home, pub);
        Check(d.Verdict(false, 0) && d.place == OFFLINE, "no answer at all: released (no internet here)");
        d.Begin(0, pub);
        Check(!d.Verdict(true, pub) && d.place == SAME && !d.Release(), "one home but no home address in the invite: nothing to release");
        // where this computer is: outside address known and equal / known and different / unknown (no answer)
        Check(Where(true, pub, pub) == SAME, "outside address known and the invite's: one home");
        Check(Where(true, pub2, pub) == ELSEWHERE, "outside address known and different: another home, never the home address");
        Check(Where(true, 0, pub) == ELSEWHERE, "an answer without a usable address (the port changes): still not offline");
        Check(Where(false, 0, pub) == OFFLINE && Where(false, pub, pub) == OFFLINE, "no server answered: no internet here");
        Check(Where(true, pub, 0) == ELSEWHERE, "an invite without an outside address: never one home by the address");
        Check(StageAt(0) == LOOKING && StageAt(kSlowMs - 1) == LOOKING && StageAt(kSlowMs) == SLOW && StageAt(kGiveUpMs - 1) == SLOW &&
              StageAt(kGiveUpMs) == GIVE_UP, "looking, then what to check, then give up");
        Facts f;
        f.page = P_JOIN;
        f.lookingSecs = 3;
        f.homeSecs = 2;
        f.hostName = "THANDI";
        Line l = Pick(f);
        Check(l.id == ADV_HJ_HOME_LOOK && l.args.size() == 1 && l.args[0] == "THANDI" && l.n == 2, "the host seems to be at home: looking there");
        f.hostName.clear();
        Check(Pick(f).id == ADV_HJ_HOME_LOOK_ANY && Pick(f).n == 2, "... without the host's name");
        f.homeSlow = true;
        f.homeSecs = 9;
        Check(Pick(f).id == ADV_HJ_HOME_SLOW && Pick(f).n == 9, "not found yet: the slow line counts on");
        f.homeOffline = true;
        Check(Pick(f).id == ADV_HJ_HOME_SLOW, "no internet here: the same advice once slow");
        f.homeSlow = false;
        f.homeSecs = 4;
        Check(Pick(f).id == ADV_HJ_OFFLINE_LOOK_ANY && Pick(f).n == 4, "no internet here: says so while looking");
        f.hostName = "THANDI";
        Check(Pick(f).id == ADV_HJ_OFFLINE_LOOK && Pick(f).args.size() == 1 && Pick(f).n == 4, "... with the host's name");
        f.hostName.clear();
        f.homeOffline = false;
        f.homeSecs = -1;
        Check(Pick(f).id == ADV_ST_LOOKING_ANY, "not looking at home: the plain looking line");
        // the host's summary: friends at home ready only when the invite reaches them
        Check(NetSummary(NR_DIRECT).id == ADV_ST_NET_DIRECT && NetSummary(NR_REPLY, true).id == ADV_ST_NET_REPLY, "home too: as before");
        Check(NetSummary(NR_DIRECT, false).id == ADV_HJ_NET_DIRECT_NH && NetSummary(NR_REPLY, false).id == ADV_HJ_NET_REPLY_NH,
              "an internet invite without the home address: friends at home not called ready");
        Check(NetSummary(NR_HOME, false).id == ADV_ST_NET_HOME, "a home invite: friends at home ready");
        for ( int id : {ADV_HJ_HOME_LOOK, ADV_HJ_NET_REPLY_NH} )
            Check(id >= 1580 && id < 1620 && id < ADV_MAX, "id in the home-join block 1580-1619");
    }

    // the reply step on the friend's status line: the numbered steps with the time left, then what is left once the
    // reply is copied, then that the host took it; the host named when known; the reply step beats every other join line
    {
        Facts f;
        f.page = P_JOIN;
        f.lookingSecs = 12;
        f.homeSecs = 3;
        f.replyLeft = 85;
        Check(Pick(f).id == ADV_HJ_REPLY_STEPS_ANY && Pick(f).n == 85, "reply needed: the numbered steps, the host unnamed");
        f.hostName = "THANDI";
        const Line l = Pick(f);
        Check(l.id == ADV_HJ_REPLY_STEPS && l.n == 85 && l.args.size() == 1 && l.args[0] == "THANDI", "reply needed: the host named");
        const std::string steps = Fill("%s's game could not be reached directly. It needs your reply:\n1: press C (or X) to copy your reply"
                                       "   2: send it to %s   3: wait here (%d s)", l.args, l.n);
        Check(steps == "THANDI's game could not be reached directly. It needs your reply:\n1: press C (or X) to copy your reply"
                       "   2: send it to THANDI   3: wait here (85 s)", "the steps filled: the host named twice, the seconds left");
        f.replyCopied = true;
        Check(Pick(f).id == ADV_HJ_REPLY_SENT && Pick(f).n == 85, "reply copied: send it and wait");
        f.replyCame = true;
        Check(Pick(f).id == ADV_HJ_REPLY_CAME, "the host pasted the reply: getting in");
        f.hostName.clear();
        Check(Pick(f).id == ADV_HJ_REPLY_CAME_ANY, "... the host unnamed");
        f.replyCame = false;
        Check(Pick(f).id == ADV_HJ_REPLY_SENT_ANY, "reply copied, the host unnamed");
        Facts idle;
        idle.page = P_JOIN;
        Check(Pick(idle).id == ADV_HJ_JOIN_IDLE, "join page before anything: paste the invite your friend sent you");
    }

    // the host's lobby: the prompt for a friend's reply (only while friends outside need one and a seat is free; offered
    // with one key when the clipboard holds it; after a while alone)
    {
        using ReplyStep::HostPrompt;
        Check(HostPrompt(false, true, true, 60000, true) == ReplyStep::PROMPT_NONE, "no reply way: no prompt (even with a reply on the clipboard)");
        Check(HostPrompt(true, false, false, 60000, true) == ReplyStep::PROMPT_NONE, "every seat taken: no prompt");
        Check(HostPrompt(true, true, true, ReplyStep::kPromptAfterMs - 1, false) == ReplyStep::PROMPT_NONE, "just opened: no prompt yet");
        Check(HostPrompt(true, true, true, ReplyStep::kPromptAfterMs, false) == ReplyStep::PROMPT_WAIT, "alone a while: the prompt");
        Check(HostPrompt(true, true, false, 60000, false) == ReplyStep::PROMPT_NONE, "a friend in already: no prompt (the lobby's own line)");
        Check(HostPrompt(true, true, false, 0, true) == ReplyStep::PROMPT_CLIP, "a reply on the clipboard: offered at once, also with a friend in");
        Facts h = Lobby(true);
        h.players = 1;
        h.inviteCopied = true;
        Check(Pick(h).id == ADV_HJ_COPIED_WAIT, "invite copied: send it to your friend, waiting");
        h.hostPrompt = ReplyStep::PROMPT_WAIT;
        Check(Pick(h).id == ADV_HJ_HOST_WAIT_OUT, "alone a while: paste their reply here");
        h.hostPrompt = ReplyStep::PROMPT_CLIP;
        Check(Pick(h).id == ADV_HJ_HOST_CLIP, "a reply on the clipboard: Enter lets them in");
        h.netCheckingSecs = 4;
        Check(Pick(h).id == ADV_ST_NET_CHECKING, "the network check still running comes first");
    }

    // a paste on the host's lobby that is not a reply for this game: refused in plain words, never "invalid code"
    {
        using ReplyStep::Refusal;
        Check(Refusal(true, ReplyCode::OK) == 0, "a reply for this game: taken");
        Check(Refusal(false, ReplyCode::OK) == ADV_HJ_REFUSE_TEXT, "not text a code takes");
        Check(Refusal(true, ReplyCode::INVITE) == ADV_HJ_REFUSE_INVITE, "the host's own invite: paste the reply your friend sent you");
        Check(Refusal(true, ReplyCode::OTHER_GAME) == ADV_HJ_REFUSE_OLD, "a reply for another game (an older invite)");
        Check(Refusal(true, ReplyCode::NEWER) == ADV_HJ_REFUSE_NEWER, "a reply from a newer game");
        Check(Refusal(true, ReplyCode::BAD) == ADV_HJ_REFUSE_TYPO && Refusal(true, ReplyCode::NO_ADDRESS) == ADV_HJ_REFUSE_TYPO,
              "a typo / no address: check it was copied whole");
        // the host's own internet invite with its home address (the new kinds) pasted where a reply goes: "that is your invite"
        const std::string mine = InviteCode::EncodeHome(0xC6336407u /* 198.51.100.7 */, 61234, 0xC0A80114u /* 192.168.1.20 */, 0x1234);
        Check(!mine.empty() && Refusal(true, ReplyCode::Read(mine, 0x1234, nullptr)) == ADV_HJ_REFUSE_INVITE,
              "the host's own invite with its home address: refused as the invite, not a typo");
        // the paste key as each system names it
        Check(ReplyStep::PasteKeyFor("paste it here: Ctrl+V", false) == "paste it here: Ctrl+V", "Windows / Linux: Ctrl+V");
        Check(ReplyStep::PasteKeyFor("paste it here: Ctrl+V", true) == "paste it here: Cmd+V", "Mac: Cmd+V");
        Check(ReplyStep::PasteKeyFor("einfügen (Strg+V), Strg+V", true) == "einfügen (Cmd+V), Cmd+V", "Mac, German: every Strg+V");
        Check(ReplyStep::PasteKeyFor("Ctrl+Vx no Ctrl+C", true) == "Cmd+Vx no Ctrl+C", "only the paste chord changes");
        for ( int id : {ADV_HJ_REPLY_STEPS, ADV_HJ_REPLY_ROW, ADV_HJ_REFUSE_INVITE, ADV_HJ_JOINED} )
            Check(id >= 1580 && id < 1620 && id < ADV_MAX, "id in the home-join block 1580-1619");
    }

    // the join page after a failed join: Connect is chosen only when the same press can work; after a refusal that
    // needs a new invite (a missing or old key, another build, not a co-op game) the box is
    {
        Facts f;
        f.page = P_JOIN;
        f.invitePasted = true;
        Check(CoopSteps::Make(f, true, false).act == CoopSteps::A_CONNECT, "a failed join that a retry can fix: Connect chosen");
        f.retryHelps = false;
        Check(CoopSteps::Make(f, true, false).act == CoopSteps::A_PASTE_INVITE, "a refusal that needs a new invite: the box chosen");
        f.invitePasted = false;
        Check(CoopSteps::Make(f, true, false).act == CoopSteps::A_PASTE_INVITE, "... with nothing pasted as well");
        f.retryHelps = true;
        Check(CoopSteps::Make(f, false, false).act == CoopSteps::A_PASTE_INVITE, "no problem, nothing pasted: the box");
        f.invitePasted = true;
        Check(CoopSteps::Make(f, false, false).act == CoopSteps::A_CONNECT, "no problem, an invite pasted: Connect");
        // Try again shown (and chosen): the strip lights Connect, never "1 Paste the invite"
        f.tryAgain = true;
        CoopSteps::Strip t = CoopSteps::Make(f, true, false);
        Check(t.steps.size() == 3 && t.steps[0].mark == CoopSteps::DONE && t.steps[0].id == ADV_STEP_PASTE_INVITE &&
                  t.NowAt() == 1 && t.steps[1].id == ADV_STEP_CONNECT && t.act == CoopSteps::A_CONNECT,
              "Try again chosen: the invite's step done, Connect the step now");
        f.invitePasted = false;
        f.homeListJoin = true;
        t = CoopSteps::Make(f, true, false);
        Check(t.steps[0].id == ADV_STEP_CHOOSE_GAME && t.steps[0].mark == CoopSteps::DONE && t.NowAt() == 1 &&
                  t.act == CoopSteps::A_CONNECT && t.who == CoopSteps::W_NONE,
              "a listed game's Try again: the game chosen, Connect now, no invite cue");
        f.homeListJoin = false;
        f.retryHelps = false;   // (never both: the page sets Try again only when a retry helps)
        f.tryAgain = false;
        t = CoopSteps::Make(f, true, false);
        Check(t.NowAt() == 0 && t.steps[0].id == ADV_STEP_PASTE_INVITE && t.act == CoopSteps::A_PASTE_INVITE,
              "refused for a missing key: the box, and the strip lights the invite's step");
        f.tryAgain = true;
        Check(CoopSteps::Make(f, false, false).NowAt() == 0, "no problem on the status line: the strip as before");
        // a problem on the line with an empty box (a listed game no longer listed, its address taken out): the invite's
        // step and the box, never Connect on nothing
        Facts e;
        e.page = P_JOIN;
        t = CoopSteps::Make(e, true, false);
        Check(t.act == CoopSteps::A_PASTE_INVITE && t.NowAt() == 0, "a problem with an empty box: the box, not Connect");
        // a rejoin stopped (no problem on the line): the box holds the listed game's address, Connect is chosen
        e.homeListJoin = true;
        e.tryAgain = true;
        t = CoopSteps::Make(e, false, false);
        Check(t.steps[0].id == ADV_STEP_CHOOSE_GAME && t.steps[0].mark == CoopSteps::DONE && t.NowAt() == 1 &&
                  t.act == CoopSteps::A_CONNECT, "a list join's address in the box after Stop: the game chosen, Connect now");
        // ... and the status line says the same: Connect asks that game, never "paste the invite"
        e.hostName = "THANDI";
        Line s = Pick(e);
        Check(s.id == ADV_LF_STATUS_JOIN && s.args.size() == 1 && s.args[0] == "THANDI",
              "a list join's address in the box after Stop: the line asks that game, not for an invite");
        e.rejoining = true;
        Check(Pick(e).id != ADV_LF_STATUS_JOIN, "... not while the rejoin itself runs (its own line)");
        e.rejoining = false;
        e.tryAgain = false;
        Check(Pick(e).id == ADV_HJ_JOIN_IDLE, "... and not when a retry cannot help (the box is for the invite)");
    }

    // a question open in the lobby: no status line and no step strip (only the question's own words; the guest's "Enter
    // or A when ready" would be wrong while Enter answers the question)
    {
        Facts f;
        f.page = P_LOBBY;
        f.guest = true;
        Check(Pick(f).id != 0, "question test: a guest's lobby has a status line");
        Check(CoopSteps::Make(f, false, false).Shown(), "question test: ... and a step strip");
        f.asking = true;
        Check(Pick(f).id == 0, "a question open: no status line");
        Check(!CoopSteps::Make(f, false, false).Shown(), "a question open: no step strip");
        f.guest = false;
        f.host = true;
        Check(Pick(f).id == 0 && !CoopSteps::Make(f, false, false).Shown(), "a question open on the host: neither");
    }

    // the step strip (src/coop_steps.h): the steps of each page and state, the step to do now, the warning only with the
    // reply step, the band's tone, who sends what, the row the step acts on
    {
        using namespace CoopSteps;
        auto marks = [](const Strip &s) {
            std::string o;
            for ( const Step &st : s.steps )
                o += st.mark == DONE ? 'd' : st.mark == NOW ? 'N' : st.mark == WARN ? '!' : '.';
            return o;
        };
        auto has = [](const Strip &s, int id) {
            for ( const Step &st : s.steps )
                if ( st.id == id )
                    return true;
            return false;
        };
        Facts f;
        f.page = P_LOBBY;
        f.host = true;
        f.netCheckingSecs = 3;
        Strip s = Make(f, false, false);
        Check(marks(s) == "N..." && s.act == A_NONE && s.who == W_INVITE_OUT && s.tone == T_WAIT, "host, the invite not ready yet: step 1, nothing to press");
        f.netCheckingSecs = -1;
        Check(Make(f, false, false).act == A_COPY, "host, the invite ready but not copied: Copy is the next row");
        f.inviteCopied = true;
        s = Make(f, false, false);
        Check(marks(s) == "dN.." && s.steps[1].id == ADV_STEP_SEND && s.who == W_INVITE_OUT && !has(s, ADV_STEP_NO_DIRECT),
              "host, invite copied: send it; no reply step on a direct way");
        f.hostPrompt = 1;
        s = Make(f, false, false);
        Check(marks(s) == "dd!N." && s.steps[2].id == ADV_STEP_NO_DIRECT && s.steps[3].id == ADV_STEP_PASTE_REPLY && s.who == W_REPLY_IN &&
              s.act == A_PASTE_REPLY, "host, no direct way in: the warning, then paste their reply");
        f.hostPrompt = 2;
        Check(Make(f, false, false).act == A_PASTE_REPLY, "host, a reply on the clipboard: the paste row");
        f.players = 2;
        s = Make(f, false, false);
        Check(marks(s) == "ddN." && s.act == A_PASTE_REPLY && s.who == W_REPLY_IN && Pick(f).id == ADV_HJ_HOST_CLIP,
              "host, a friend in and another's reply on the clipboard: the strip and the status line both say paste it");
        f.hostPrompt = 0;   // (taken: no reply is offered any more)
        f.notReadyName = "PIETER";
        s = Make(f, false, false);
        Check(marks(s) == "dddN" && s.act == A_START && s.tone == T_WAIT && s.who == W_NONE && !has(s, ADV_STEP_NO_DIRECT),
              "host, a friend in but not ready: Start, waiting");
        f.notReadyName.clear();
        Check(Make(f, false, false).tone == T_GOOD, "host, every friend ready: good");
        Check(Make(f, true, false).tone == T_PROBLEM, "a problem on the status line: the problem colour");
        Check(!Make(f, false, true).Shown(), "a child page (More options, Network): no strip");
        f.backFromMission = true;
        Check(!Make(f, false, false).Shown(), "back from a mission: the lobby's own lines, no strip");
        f = Facts();
        f.page = P_LOBBY;
        f.host = true;
        f.vr = true;
        Check(!Make(f, false, false).Shown(), "VR: no strip");
        // the guest
        f = Facts();
        f.page = P_JOIN;
        s = Make(f, false, false);
        Check(marks(s) == "N.." && s.steps[0].id == ADV_STEP_PASTE_INVITE && s.act == A_PASTE_INVITE && s.who == W_INVITE_IN,
              "join page: paste the invite first");
        f.manualAddress = true;
        s = Make(f, false, false);
        Check(s.steps[0].id == ADV_COOP_ADDRESS && s.who == W_NONE && Pick(f).id == ADV_FIELD_DIRECT,
              "host address entry never asks for an invitation");
        f.tryAgain = true;
        s = Make(f, false, false);
        Check(s.act == A_CONNECT && s.who == W_NONE && marks(s) == "dN.", "address leads to Connect");
        f.manualAddress = f.tryAgain = false;
        f.typedInvite = true;
        s = Make(f, false, false);
        Check(s.act == A_CONNECT && marks(s) == "dN." && Pick(f).id == ADV_RETURN_CONNECT_TIP,
              "typed code leads to Connect without a second paste prompt");
        f.typedInvite = false;
        f.invitePasted = true;   // (also the invite the page offered from the clipboard)
        s = Make(f, false, false);
        Check(marks(s) == "dN." && s.act == A_CONNECT, "an invite in the box is complete, Connect is current");
        f.lookingSecs = 2;
        s = Make(f, false, false);
        Check(marks(s) == "dN." && s.steps[1].id == ADV_STEP_CONNECT && s.who == W_NONE && !has(s, ADV_STEP_NO_DIRECT),
              "joining: connect; no reply step yet");
        f.homeSecs = 3;
        Check(marks(Make(f, false, false)) == "dN." && !has(Make(f, false, false), ADV_STEP_NO_DIRECT), "looking at home: never the reply step");
        f.homeSecs = -1;
        f.replyLeft = 80;
        s = Make(f, false, false);
        Check(marks(s) == "d!N." && s.steps[2].id == ADV_STEP_SEND_REPLY && s.who == W_REPLY_OUT && s.act == A_REPLY,
              "the reply step: the warning, then send your reply to the host");
        f.replyLeft = -1;
        f.lookingSecs = -1;
        s = Make(f, true, false);
        Check(s.tone == T_PROBLEM && s.act == A_CONNECT && marks(s) == "dN.", "a join that ended with a problem: Connect (Try again) is next");
        f = Facts();
        f.page = P_LOBBY;
        f.guest = true;
        f.joining = true;
        s = Make(f, false, false);
        Check(marks(s) == "dN." && s.tone == T_WAIT, "in the session, the seat being checked: connect");
        f.joining = false;
        s = Make(f, false, false);
        Check(marks(s) == "ddN" && s.act == A_READY && s.tone == T_GOOD, "in: ready is the next row");
        f.myReady = true;
        Check(marks(Make(f, false, false)) == "ddd" && Make(f, false, false).act == A_NONE, "ready: every step done");
        f.rejoining = true;
        Check(!Make(f, false, false).Shown(), "rejoining: its own line, no strip");
        // a game listed on the home network (src/lan_find.h): no invite to paste, the first step is choosing the game
        f = Facts();
        f.page = P_JOIN;
        f.homeGames = 1;
        s = Make(f, false, false);
        Check(marks(s) == "N.." && s.steps[0].id == ADV_STEP_CHOOSE_GAME && s.steps[1].id == ADV_STEP_CONNECT &&
                  s.act == A_CHOOSE_GAME && s.who == W_NONE, "home games listed: choose a game, then connect, then ready");
        f.invitePasted = true;
        s = Make(f, false, false);
        Check(s.steps[0].id == ADV_STEP_PASTE_INVITE && s.act == A_CONNECT, "an invite in the box beats the list: the invite's steps");
        f = Facts();
        f.page = P_JOIN;
        f.homeListJoin = true;
        f.lookingSecs = 1;
        s = Make(f, false, false);
        Check(marks(s) == "dN." && s.steps[0].id == ADV_STEP_CHOOSE_GAME && !has(s, ADV_STEP_PASTE_INVITE),
              "joining a listed game: chosen, connecting");
        f = Facts();
        f.page = P_LOBBY;
        f.guest = true;
        f.homeListJoin = true;
        s = Make(f, false, false);
        Check(marks(s) == "ddN" && s.steps[0].id == ADV_STEP_CHOOSE_GAME, "in from the list: the lobby's first step is the chosen game");
        // back on the join page after a list join with the list now empty: nothing to choose, the invite's step
        f = Facts();
        f.page = P_JOIN;
        f.homeListJoin = true;
        s = Make(f, false, false);
        Check(s.steps[0].id == ADV_STEP_PASTE_INVITE && s.act != A_CHOOSE_GAME, "an empty list never asks to choose a game");
        f = Facts();
        f.page = P_LOBBY;
        f.guest = true;
        f.homeGames = 2;   // (the list counts only on the join page)
        Check(Make(f, false, false).steps[0].id == ADV_STEP_PASTE_INVITE, "in by invite: the lobby's first step stays the invite");
        for ( int id : {ADV_STEP_COPY, ADV_STEP_PASTE_INVITE} )
            Check(id >= 1613 && id < 1620 && id < ADV_MAX, "strip ids 1613-1619");
        for ( int id : {ADV_STEP_CONNECT, ADV_WHO_THEIR_REPLY} )
            Check(id >= 1720 && id < 1780 && id < ADV_MAX, "strip ids 1720-1779");

        // key names: whole words, the one-letter keys only where they stand alone and do not start a sentence
        auto keys = [](const std::string &l) {
            std::string o;
            for ( const auto &k : KeySpans(l) )
                o += "[" + l.substr(k.first, k.second) + "]";
            return o;
        };
        Check(keys("Press Enter or A when you're ready.") == "[Enter][A]", "Enter and the controller's A");
        Check(keys("Paste the invite (Ctrl+V), then press Enter.") == "[Ctrl+V][Enter]", "the paste chord");
        Check(keys("paste it here: Cmd+V") == "[Cmd+V]", "the Mac's paste chord");
        Check(keys("1: press C (or X) to copy your reply") == "[C][X]", "C and the controller's X");
        Check(keys("A friend's reply. A key. Cable, Xbox, Enters, Escape") == "", "a sentence's first A, longer words: no keys");
        Check(keys("Mission (Enter / A: map)") == "[Enter][A]", "a row's keys");
        Check(keys("Drücken Sie Eingabe oder A") == "[Eingabe][A]" && keys("Entrée (ou A) le fait entrer. Échap arrête.") == "[Entrée][A][Échap]",
              "German and French key names");
        Check(keys("Esc stops.") == "[Esc]" && keys("1 : C (ou X) copie") == "[C][X]", "Esc; a numbered step's key");
        Check(keys("ホストの ファイアウォールで UA Reforged が 許可 されて いますか? Esc で 中止。") == "[Esc]", "Japanese: Esc between spaces; UA is no key");
        // the waiting dots
        Check(DotsAt("Waiting for them to join...").first == 24 && DotsAt("Waiting...").second == 3, "the three dots");
        Check(DotsAt("ゲームを 探しています\xe2\x80\xa6 3").second == 3 && DotsAt("no dots").second == 0, "the one-character ellipsis; none");
        // the labels that fit: all, then the step to do now and the warning, then the step to do now alone
        Facts g;
        g.page = P_JOIN;
        g.lookingSecs = 1;
        g.replyLeft = 60;
        const Strip r = Make(g, false, false);
        const std::vector<int> w = {80, 90, 100, 40};
        std::vector<bool> fit = Fit(r, w, 14, 6, 1000);
        Check(fit == std::vector<bool>({true, true, true, true}), "room: every label");
        fit = Fit(r, w, 14, 6, 280);
        Check(fit == std::vector<bool>({false, true, true, false}), "narrow: the warning and the step to do now");
        fit = Fit(r, w, 14, 6, 185);
        Check(fit == std::vector<bool>({false, false, true, false}), "narrower: the step to do now alone");
    }

    printf("coop_status_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
