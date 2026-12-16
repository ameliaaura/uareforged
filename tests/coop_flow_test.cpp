// The session flow of a shared-station co-op session (src/coop_flow.h): the per-seat barriers, the shared pause, the
// end of a mission (kept session, restart, return), what a guest reads between missions, and the chunked transfer of
// the shared debriefing. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_flow_test.cpp -o coop_flow_test
#include "coop_flow.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace CF = CoopFlow;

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

static CF::BarrierMember M(int seat, bool present, bool done)
{
    CF::BarrierMember m;
    m.seat = seat;
    m.present = present;
    m.done = done;
    return m;
}

static void Barriers()
{
    // two, three and four players (one to three guests): every present member done = go at once
    for ( int guests = 1; guests <= 3; guests++ )
    {
        std::vector<CF::BarrierMember> m;
        for ( int s = 1; s <= guests; s++ )
            m.push_back(M(s, true, true));
        const CF::BarrierPlan p = CF::BarrierDecide(m, false);
        Check(p.step == CF::BAR_GO && p.leftBehind.empty() && p.done == guests, std::to_string(guests + 1) + " players: all done, go");
    }
    // one slow guest of three: wait, and it is named
    {
        std::vector<CF::BarrierMember> m = {M(1, true, true), M(2, true, false), M(3, true, true)};
        CF::BarrierPlan p = CF::BarrierDecide(m, false);
        Check(p.step == CF::BAR_WAIT && p.waitingFor.size() == 1 && p.waitingFor[0] == 2, "one slow guest: wait for seat 2");
        // the deadline: the slow one is left behind, the rest go
        p = CF::BarrierDecide(m, true);
        Check(p.step == CF::BAR_GO && p.leftBehind.size() == 1 && p.leftBehind[0] == 2 && p.done == 2,
              "deadline: seat 2 left behind, two go");
    }
    // a member that is gone is neither waited for nor left behind
    {
        std::vector<CF::BarrierMember> m = {M(1, true, true), M(2, false, false), M(3, false, false)};
        const CF::BarrierPlan p = CF::BarrierDecide(m, false);
        Check(p.step == CF::BAR_GO && p.leftBehind.empty() && p.waitingFor.empty(), "gone members: not waited for");
    }
    // nobody done at the deadline: cancelled, the silent ones are still left behind
    {
        std::vector<CF::BarrierMember> m = {M(1, true, false), M(2, true, false)};
        CF::BarrierPlan p = CF::BarrierDecide(m, false);
        Check(p.step == CF::BAR_WAIT && p.waitingFor.size() == 2, "nobody done: wait");
        p = CF::BarrierDecide(m, true);
        Check(p.step == CF::BAR_CANCEL && p.leftBehind.size() == 2, "nobody done at the deadline: cancel");
    }
    // nobody at all: cancel at once
    {
        const CF::BarrierPlan p = CF::BarrierDecide({}, false);
        Check(p.step == CF::BAR_CANCEL, "no member: cancel");
    }
    // the deadline and the seconds shown
    Check(!CF::Deadline(29999, 0, 30000) && CF::Deadline(30000, 0, 30000), "a wait begun at 0 runs its full time");
    Check(!CF::Deadline(1000 + 29999, 1000, 30000) && CF::Deadline(1000 + 30000, 1000, 30000), "deadline at the limit");
    Check(CF::Deadline(5u, 0xfffffff0u, 20), "deadline across the wall clock's wrap");
    Check(CF::SecondsLeft(1000, 1000, 30000) == 30 && CF::SecondsLeft(1000 + 29001, 1000, 30000) == 1 &&
          CF::SecondsLeft(1000 + 31000, 1000, 30000) == 0, "seconds left");
    Check(CF::ReleaseValid(CF::REL_NOT_READY) && CF::ReleaseValid(CF::REL_NO_RETURN) && !CF::ReleaseValid(CF::REL_NONE) &&
          !CF::ReleaseValid(CF::REL_COUNT), "release reasons");
}

static void Pause()
{
    CF::PauseHost h;
    // a guest (seat 2) pauses against revision 0
    Check(h.Request(2, 0, true) == CF::PAUSE_APPLIED && h.held && h.actor == 2 && h.rev == 1, "seat 2 pauses: revision 1");
    // a second request against the same old revision (made at the same moment): stale, nothing changes
    Check(h.Request(3, 0, true) == CF::PAUSE_STALE && h.rev == 1 && h.actor == 2, "a simultaneous pause: stale");
    Check(h.Request(1, 0, false) == CF::PAUSE_STALE && h.held, "a conflicting resume against the old revision: stale");
    // the same wish against the current revision: no change
    Check(h.Request(3, 1, true) == CF::PAUSE_SAME && h.rev == 1, "pause while paused: same");
    // the host (seat 0) resumes
    Check(h.Request(0, 1, false) == CF::PAUSE_APPLIED && !h.held && h.actor == 0 && h.rev == 2, "the host resumes: revision 2");
    // a late duplicate of the guest's pause (revision 0) changes nothing
    Check(h.Request(2, 0, true) == CF::PAUSE_STALE && !h.held && h.rev == 2, "a duplicated old pause: stale");
    // all four take turns
    for ( uint8_t s = 0; s < 4; s++ )
    {
        const uint32_t r = h.rev;
        Check(h.Request(s, r, !h.held) == CF::PAUSE_APPLIED && h.actor == s && h.rev == r + 1, "seat " + std::to_string(s) + " toggles");
    }
    // the revision wraps without becoming 0
    {
        CF::PauseHost w;
        w.rev = 0xffffffffu;
        Check(w.Request(1, 0xffffffffu, true) == CF::PAUSE_APPLIED && w.rev == 1, "revision wraps to 1");
    }

    {
        CF::PauseHost vr;
        Check(vr.HeadsetAway(true) && vr.Holding() && vr.actor == 0, "inactive host pauses the mission");
        Check(!vr.HeadsetAway(true) && vr.rev == 1, "repeat pause is idempotent");
        Check(vr.Request(1, vr.rev, false) == CF::PAUSE_SAME && vr.Holding(), "no resume while the host is away");
        Check(!vr.HeadsetAway(false) && vr.held, "putting on the headset does not resume play");
        Check(vr.Request(0, vr.rev, false) == CF::PAUSE_APPLIED && !vr.Holding(), "explicit resume when present");
        vr.Request(2, vr.rev, true);
        Check(!vr.HeadsetAway(true) && vr.actor == 2, "keep the original pause and actor");
        vr.Reset();
        vr.Snapshot(true);
        Check(vr.HeadsetAway(true) && vr.snap && vr.held, "headset and snapshot holds are independent");
        Check(vr.Snapshot(false) && vr.Holding(), "finishing a snapshot cannot unpause an absent host");
        vr.Reset();
        Check(!vr.away && !vr.Holding(), "no headset state leaks into a new mission");
    }
    // the headset taken off while the mission loads or in the briefing: kept, and told at the mission's first frame
    {
        CF::HeadsetPresence p;
        CF::PauseHost h;
        p.Device(false);                                   // the activity paused during the load
        Check(p.Due(false) == 0 && p.deviceAway, "during the load: kept, nothing told yet");
        Check(p.Due(false) == 0, "still loading: nothing told");
        const int due = p.Due(true);                       // the mission's first frame with the pause possible
        Check(due == 1, "the mission starts: away is told");
        Check(due == 1 && h.HeadsetAway(true) && h.Holding() && h.actor == 0, "... and the host's pause holds the mission");
        Check(p.Due(true) == 0, "told once");
        p.Device(true);
        Check(p.Due(true) == -1 && !h.HeadsetAway(false) && h.Holding(), "back: told, the pause stays for a resume");
        Check(p.Due(true) == 0, "back told once");
        // off and on again during a load: nothing to tell at the start
        CF::HeadsetPresence q;
        q.Device(false);
        q.Device(true);
        Check(q.Due(true) == 0, "off and on before the mission: nothing told");
        // away in one mission and still away when the next one starts: told again in the new one (its pause is new)
        CF::HeadsetPresence r;
        r.Device(false);
        Check(r.Due(true) == 1, "away in the first mission");
        r.MissionStarted();
        Check(r.Due(false) == 0 && r.Due(true) == 1, "still away in the next mission: told again at its first frame");
        // the rule before: an event before the pause was possible was dropped (the mission ran with nobody there)
        CF::HeadsetPresence s2;
        s2.MissionStarted();
        Check(s2.Due(true) == 0, "present: nothing to tell");
    }
    // a dropped connection, put down to a headset that slept (no word on the wire says it)
    {
        CF::HeadsetPresence me;
        Check(!me.AwayRecently(5000), "never away");
        me.Device(false, 1000);
        Check(me.AwayRecently(500000), "off: away");
        me.Device(true, 200000);                   // the Quest wakes (the app resumes) long after
        Check(me.AwayRecently(200000 + 15000), "back 15 s ago: the drop is its sleep's");
        Check(!me.AwayRecently(200000 + CF::kAwayRecentMs), "back a minute ago: a later drop is not");
        me.Device(true, 300000);
        Check(me.backAt == 200000, "back again without being away: nothing new");
        Check(CF::DropReason(true, false) == CF::DROP_SELF_ASLEEP, "own headset off: told so");
        Check(CF::DropReason(true, true) == CF::DROP_SELF_ASLEEP, "own first (both off)");
        Check(CF::DropReason(false, true) == CF::DROP_PEER_ASLEEP, "the other side said away: told so");
        Check(CF::DropReason(false, false) == CF::DROP_PLAIN, "nothing known: the plain line");
    }
    // the guest's copy: only newer revisions
    CF::PauseGuest g;
    Check(g.Take(1, true, 2, 0) && g.held && g.actor == 2, "guest takes revision 1");
    Check(!g.Take(1, false, 0, 0) && g.held, "the same revision again: no change");
    Check(g.Take(3, false, 0, 0) && !g.held && g.rev == 3, "revision 3 (2 lost): taken");
    Check(!g.Take(2, true, 1, 0) && !g.held && g.rev == 3, "revision 2 arriving late: no change");
    // its own request: an id of its own, sent at once, again every 500 ms until the answer to that very request settles it
    g.Want(true, 10000);
    const uint32_t first = g.intentId;
    Check(g.intent && g.IntentDue(10000) && g.intentRev == 3 && first != 0, "request due at once, against revision 3, with an id");
    g.intentSentWall = 10000;
    Check(!g.IntentDue(10499) && g.IntentDue(10500), "request again after 500 ms (the first was lost)");
    Check(!g.Take(3, false, 0, 0) && g.intent, "an old copy of the current state (answering nothing) does not settle it");
    Check(!g.Take(3, false, 0, first + 7) && g.intent, "an answer to another request id does not settle it");
    Check(g.Take(4, true, 1, first) && !g.intent && g.held, "the host applied it: the answer echoes its id and settles it");
    // a stale request is settled by the current state coming back unchanged, with its id
    g.Want(false, 20000);
    const uint32_t second = g.intentId;
    Check(second != first, "every request has a new id");
    Check(!g.Take(4, true, 1, first) && g.intent, "a late echo of the earlier request does not settle the new one");
    Check(!g.Take(4, true, 1, second) && !g.intent, "a stale request is answered with the state now and its id: settled");

    // the host: a request applied against the current revision, and its answer echoes the request id
    uint8_t b[CF::kPauseStateBytes];
    CF::EncodePauseState(b, 7, 123456, true, 3, 41);
    uint32_t rev = 0, ans = 0, req = 0;
    bool held = false;
    uint8_t actor = 0;
    Check(CF::DecodePauseState(b, sizeof(b), &rev, &held, &actor, &ans) && rev == 7 && held && actor == 3 && ans == 41, "pause state round trip");
    Check(!CF::DecodePauseState(b, sizeof(b) - 1, &rev, &held, &actor, &ans), "pause state: short");
    b[8] = 4;
    Check(!CF::DecodePauseState(b, sizeof(b), &rev, &held, &actor, &ans), "pause state: a hold reason that does not exist");
    // the two hold reasons travel apart: a player's pause (1), the snapshot hold while a friend joins (2), both (3)
    {
        uint8_t f = 0;
        CF::EncodePauseFlags(b, 9, 5, CF::HOLD_SNAPSHOT, 0, 0);
        Check(CF::DecodePauseFlags(b, sizeof(b), &rev, &f, &actor, &ans) && rev == 9 && f == CF::HOLD_SNAPSHOT,
              "pause state: the snapshot hold alone");
        Check(CF::DecodePauseState(b, sizeof(b), &rev, &held, &actor, &ans) && !held, "pause state: the snapshot hold is not a player's pause");
        CF::EncodePauseFlags(b, 10, 5, CF::HOLD_ALL, 2, 0);
        Check(CF::DecodePauseFlags(b, sizeof(b), &rev, &f, &actor, &ans) && f == CF::HOLD_ALL && actor == 2, "pause state: both reasons");
        CF::EncodePauseFlags(b, 0, 5, CF::HOLD_SNAPSHOT, 0, 7);
        Check(!CF::DecodePauseFlags(b, sizeof(b), &rev, &f, &actor, &ans), "pause state: revision 0 only as the unheld answer");
    }
    b[8] = 1;
    b[9] = 4;
    Check(!CF::DecodePauseState(b, sizeof(b), &rev, &held, &actor, &ans), "pause state: actor past seat 3");
    b[9] = 0;
    b[11] = 1;
    Check(!CF::DecodePauseState(b, sizeof(b), &rev, &held, &actor, &ans), "pause state: reserved byte");
    CF::EncodePauseState(b, 0, 0, false, 0, 0);
    Check(!CF::DecodePauseState(b, sizeof(b), &rev, &held, &actor, &ans), "pause state: revision 0 answering nothing");
    CF::EncodePauseState(b, 0, 0, true, 0, 6);
    Check(!CF::DecodePauseState(b, sizeof(b), &rev, &held, &actor, &ans), "pause state: revision 0 cannot be held");
    // before the first pause: the unchanged answer (revision 0, not held) to a request settles exactly that request
    {
        CF::PauseGuest g0;
        g0.Want(false, 1000);
        g0.Want(false, 1000);   // pressed twice before the first request reached the host
        CF::EncodePauseState(b, 0, 0, false, 0, g0.intentId);
        Check(CF::DecodePauseState(b, sizeof(b), &rev, &held, &actor, &ans) && rev == 0 && !held && ans == g0.intentId,
              "pause state: the unchanged answer at revision 0 decodes");
        Check(!g0.Take(rev, held, actor, ans) && !g0.intent && g0.rev == 0, "... and settles the request without changing the state");
    }
    uint8_t i[CF::kPauseIntentBytes];
    CF::EncodePauseIntent(i, 9, true, 5);
    bool manual = false;
    Check(CF::DecodePauseIntent(i, sizeof(i), &rev, &manual, &req) && rev == 9 && manual && req == 5, "pause request round trip");
    i[5] = 1;
    Check(!CF::DecodePauseIntent(i, sizeof(i), &rev, &manual, &req), "pause request: reserved byte");
    i[5] = 0;
    i[4] = 3;
    Check(!CF::DecodePauseIntent(i, sizeof(i), &rev, &manual, &req), "pause request: manual other than 0/1");
    Check(!CF::DecodePauseIntent(i, sizeof(i) + 1, &rev, &manual, &req), "pause request: one byte extra");
    CF::EncodePauseIntent(i, 9, true, 0);
    Check(!CF::DecodePauseIntent(i, sizeof(i), &rev, &manual, &req), "pause request: no request id");
}

// The load deadline counted the old way: the input periods of the frames, in 1/1024-second ticks, taken off a limit in
// milliseconds (so 150,000 "ms" ran out after 146.5 s, and one stalled frame counted as one period).
static int32_t OldLoadCountdown(int32_t limitMs, uint32_t frames, uint32_t ticksPerFrame) { return limitMs - (int32_t)(frames * ticksPerFrame); }

static void Timers()
{
    // the END from the lobby: a seat that has not answered is released after 10 s, or later on a slow link, never past 30 s
    Check(CF::EndLimitFor(0) == CF::kEndLimitMs && CF::EndLimitFor(200) == CF::kEndLimitMs, "unmeasured or quick: 10 s, as before");
    Check(CF::EndLimitFor(1500) == 19000, "a 1.5 s round trip: 19 s (ten round trips and a margin)");
    Check(CF::EndLimitFor(2600) == CF::kEndLimitMaxMs && CF::EndLimitFor(0xFFFFFFFFu) == CF::kEndLimitMaxMs, "never past 30 s (no overflow)");
    {
        bool ok = true;
        uint32_t last = 0;
        for ( uint32_t r = 0; r <= 20000; r += 25 )
        {
            const uint32_t l = CF::EndLimitFor(r);
            ok = ok && l >= CF::kEndLimitMs && l <= CF::kEndLimitMaxMs && l >= last;
            last = l;
        }
        Check(ok, "the release time grows with the round trip, inside 10..30 s");
    }

    // a wait on the wall clock: armed apart from its start time, so a start at 0 or at any odd or even millisecond works
    CF::WallWait w;
    Check(!w.armed && !w.Expired(123456, 30000), "not armed: never expired");
    w.Arm(0);
    Check(!w.Expired(0, 30000) && !w.Expired(29999, 30000) && w.Expired(30000, 30000), "armed at 0: expires at the limit");
    for ( uint32_t start : {1000u, 1001u, 2000000u} )
    {
        w.Arm(start);
        Check(!w.Expired(start, 30000), "armed at " + std::to_string(start) + ": not expired in the very millisecond it began");
        Check(w.Left(start, 30000) == 30 && w.Left(start + 29001, 30000) == 1 && w.Left(start + 30000, 30000) == 0, "seconds left");
    }
    w.Arm(0xfffffff0u);
    Check(!w.Expired(5u, 30000) && w.Expired(0xfffffff0u + 30000u, 30000), "across the wall clock's wrap");
    Check(w.Elapsed(5u) == 21u, "elapsed across the wrap");
    w.Disarm();
    Check(!w.armed && !w.Expired(0xffffffffu, 0), "disarmed");
    // the load deadline: net.waitstart is 150,000 ms; the old countdown took input periods in 1/1024-second ticks
    // off it, so it ran out when 150,000 ticks had passed (146.48 s of wall time; at 60 frames a second, 17 ticks a frame)
    const uint32_t frames = 150000 / 17 + 1;
    Check(OldLoadCountdown(150000, frames, 17) <= 0, "the old countdown expired after 8,824 frames of 17 ticks");
    const uint32_t wallMs = (uint32_t)(frames * 17ull * 1000 / 1024);
    Check(wallMs < 146600 && wallMs > 146400, "... which is about 146.5 s of wall time, not 150 s");
    Check(!CF::Deadline(wallMs, 0, 150000) && CF::Deadline(150000, 0, 150000), "the wall-clock deadline runs the full 150 s");
    // one stalled frame of 5 s counted as one period in the old countdown; on the wall clock it is 5 s
    Check(OldLoadCountdown(150000, 1, 17) > 149000 && CF::Deadline(5000, 0, 5000), "a stalled frame counts its real time");
}

static void StartIds()
{
    // the start tag: 1..255, never 0, never the previous one; it cycles; the serial rises by one per start
    uint32_t prev = 0;
    for ( int k = 0; k < 600; k++ )
    {
        const uint32_t id = CF::MakeStartId(prev, (uint32_t)k * 2654435761u);
        const uint8_t t = CF::StartTag(id);
        if ( t == 0 || (prev && t == CF::StartTag(prev)) || id == 0 || (prev && !CF::StartNewer(id, prev)) ||
             (prev && CF::StartSerial(id) != ((CF::StartSerial(prev) + 1) & 0xffffff ? (CF::StartSerial(prev) + 1) & 0xffffff : 1)) )
        {
            Check(false, "start id " + std::to_string(k) + ": tag 0 or repeated, id 0, or the serial not one more");
            break;
        }
        prev = id;
    }
    Check(CF::MakeStartId(0, 0) == 0x101, "no entropy still gives an id (serial 1, tag 1)");
    Check(CF::StartTag(CF::MakeStartId(0x12345fff, 0)) == 1 && CF::StartSerial(CF::MakeStartId(0x12345fff, 0)) == 0x123460,
          "after tag 255 comes 1, the serial one more");
    Check(CF::StartSerial(CF::MakeStartId(0xffffff05, 0)) == 1, "the serial wraps past 0 to 1");
    // a guest takes only a newer start: a repeat or an older one is refused before anything is checked
    const uint32_t s1 = CF::MakeStartId(0, 0x55aa1100u), s2 = CF::MakeStartId(s1, 0), s3 = CF::MakeStartId(s2, 0);
    Check(CF::StartNewer(s1, 0) && CF::StartNewer(s2, s1) && CF::StartNewer(s3, s1), "a later start is newer");
    Check(!CF::StartNewer(s1, s1) && !CF::StartNewer(s1, s2) && !CF::StartNewer(s2, s3), "a repeated or older start is not");
    Check(!CF::StartNewer(0, s1) && !CF::StartNewer(0, 0), "no id is never newer");
    Check(CF::StartNewer(CF::MakeStartId(0xffffff05, 0), 0xffffff05), "newer across the serial's wrap");
    // a message of the previous start of the same level is refused; this start's is taken; nothing loaded: no check
    const uint32_t a = CF::MakeStartId(0, 0xabcdef00u), b2 = CF::MakeStartId(a, 0xabcdef00u);
    Check(CF::StartTagOk(CF::StartTag(b2), b2) && !CF::StartTagOk(CF::StartTag(a), b2), "the previous start's tag refused");
    Check(CF::StartTagOk(CF::StartTag(a), 0) && CF::StartTagOk(0, 0), "nothing loaded: no start check");
    Check(!CF::StartTagOk(0, b2), "a message with no tag refused while a start is loaded");
}

static void Endings()
{
    // the host keeps the session for every result but "the host left"
    Check(CF::HostKeepsSession(CF::RES_WON) && CF::HostKeepsSession(CF::RES_LOST) && CF::HostKeepsSession(CF::RES_ENDED) &&
          CF::HostKeepsSession(CF::RES_RESTART) && CF::HostKeepsSession(CF::RES_RETURN), "host keeps: won, lost, ended, restart, return");
    Check(!CF::HostKeepsSession(CF::RES_QUIT) && !CF::HostKeepsSession(0) && !CF::HostKeepsSession(7), "host does not keep: quit, unknown");
    // a guest keeps it only with the host's word and a connection
    for ( uint8_t o : {1, 2, 4, 5, 6} )
    {
        Check(CF::GuestKeepsSession(o, true), "guest keeps for outcome " + std::to_string(o));
        Check(!CF::GuestKeepsSession(o, false), "guest without a connection: the old rejoin (outcome " + std::to_string(o) + ")");
    }
    Check(!CF::GuestKeepsSession(0, true) && !CF::GuestKeepsSession(3, true), "guest: no outcome or the host left: not kept");
    // the debriefing: not after a restart or a return to the lobby
    Check(CF::ShowsDebriefing(CF::RES_WON) && CF::ShowsDebriefing(CF::RES_LOST) && CF::ShowsDebriefing(CF::RES_ENDED),
          "debriefing after won, lost, ended");
    Check(!CF::ShowsDebriefing(CF::RES_RESTART) && !CF::ShowsDebriefing(CF::RES_RETURN), "no debriefing for restart, return");

    // a restart with three players (two guests) where one does not come back in time: the rest restart without it
    {
        std::vector<CF::BarrierMember> m = {M(1, true, true), M(2, true, false)};
        Check(CF::BarrierDecide(m, false).step == CF::BAR_WAIT, "restart: waits for seat 2");
        const CF::BarrierPlan p = CF::BarrierDecide(m, CF::Deadline(1000 + CF::kRestartLimitMs, 1000, CF::kRestartLimitMs));
        Check(p.step == CF::BAR_GO && p.leftBehind == std::vector<int>{2}, "restart: seat 2 left behind after 20 s");
    }
    // ... and the first seat back does not start it for the others (the other weakness this avoids)
    {
        std::vector<CF::BarrierMember> m = {M(1, true, true), M(2, true, false), M(3, true, false)};
        Check(CF::BarrierDecide(m, false).step == CF::BAR_WAIT, "restart: the first seat back does not start it");
    }
    // nobody back: the restart is cancelled (the host stays in its lobby)
    {
        std::vector<CF::BarrierMember> m = {M(1, true, false)};
        Check(CF::BarrierDecide(m, true).step == CF::BAR_CANCEL, "restart: nobody back: cancelled");
    }
}

static void Fence()
{
    // what a guest reads from the host between missions
    for ( uint32_t id : {0u, 18u, 19u, 21u, 22u, 23u, 36u, 37u, 44u, 53u} )
        Check(CF::LobbyMessage(id, 0), "lobby message " + std::to_string(id));
    for ( uint32_t id : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 9u, 10u, 11u, 13u, 16u, 20u, 25u, 35u, 45u, 46u, 47u, 48u, 49u, 51u, 52u} )
        Check(!CF::LobbyMessage(id, 0), "world message " + std::to_string(id) + " dropped between missions");
    Check(CF::LobbyMessage(50, 2) && CF::LobbyMessage(50, 5), "the shared message's end and briefing kinds");
    Check(!CF::LobbyMessage(50, 1) && !CF::LobbyMessage(50, 3) && !CF::LobbyMessage(50, 4), "the shared message's world kinds");
}

static std::vector<uint8_t> Bytes(size_t n, uint8_t seed)
{
    std::vector<uint8_t> v(n);
    for ( size_t i = 0; i < n; i++ )
        v[i] = (uint8_t)(seed + i * 7 + (i >> 8));
    return v;
}

static CF::XferOpen OpenOf(const std::vector<uint8_t> &d, uint8_t type, uint32_t id = 77, uint32_t level = 12, uint32_t mission = 5)
{
    CF::XferOpen o;
    o.id = id;
    o.level = level;
    o.mission = mission;
    o.total = (uint32_t)d.size();
    o.chunk = CF::kChunk;
    o.type = type;
    o.sum = CF::Fnv(d.data(), d.size());
    return o;
}

static int Piece(CF::XferIn &in, const CF::XferOpen &o, const std::vector<uint8_t> &d, uint32_t idx)
{
    const uint32_t off = idx * o.chunk;
    const size_t n = std::min<size_t>(o.chunk, d.size() - off);
    return in.Part(o.id, off, d.data() + off, n);
}

static void Transfer()
{
    // the wire forms
    {
        const std::vector<uint8_t> d = Bytes(5000, 3);
        const CF::XferOpen o = OpenOf(d, CF::XFER_REPORT);
        uint8_t b[CF::kXferOpenBytes];
        CF::EncodeOpen(o, b);
        CF::XferOpen r;
        Check(CF::DecodeOpen(b, sizeof(b), &r) && r.id == 77 && r.total == 5000 && r.type == CF::XFER_REPORT && r.sum == o.sum &&
              r.Chunks() == 5, "open round trip");
        Check(!CF::DecodeOpen(b, sizeof(b) - 1, &r), "open: short");
        b[19] = 1;
        Check(!CF::DecodeOpen(b, sizeof(b), &r), "open: reserved byte");
        CF::XferOpen big = o;
        big.total = CF::kMaxReport + 1;
        CF::EncodeOpen(big, b);
        Check(!CF::DecodeOpen(b, sizeof(b), &r), "open: over the report's maximum");
        big = o;
        big.type = CF::XFER_SUMMARY;
        big.total = CF::kMaxSummary + 1;
        CF::EncodeOpen(big, b);
        Check(!CF::DecodeOpen(b, sizeof(b), &r), "open: over the summary's maximum");
        big = o;
        big.type = 9;
        CF::EncodeOpen(big, b);
        Check(!CF::DecodeOpen(b, sizeof(b), &r), "open: unknown type");
        big = o;
        big.chunk = 1025;
        CF::EncodeOpen(big, b);
        Check(!CF::DecodeOpen(b, sizeof(b), &r), "open: piece over 1024 bytes");
        CF::XferAck a;
        a.id = 77;
        a.status = 1;
        a.contiguous = 3;
        a.bitmap = 0x8000000000000005ull;
        uint8_t ab[CF::kXferAckBytes];
        CF::EncodeAck(a, ab);
        CF::XferAck ar;
        Check(CF::DecodeAck(ab, sizeof(ab), &ar) && ar.id == 77 && ar.status == 1 && ar.contiguous == 3 && ar.bitmap == a.bitmap,
              "acknowledgement round trip");
        ab[4] = 3;
        Check(!CF::DecodeAck(ab, sizeof(ab), &ar), "acknowledgement: unknown status");
        // a refusal carries its reason in the answer itself (printable, cut at kXferDetailMax); nothing else carries one
        a.status = 2;
        a.reason = CF::XR_REFUSED;
        a.detail = std::string("sector 0: building 255 unknown\n") + std::string(300, 'x');
        std::vector<uint8_t> w = CF::EncodeAckWhole(a);
        Check(w.size() == CF::kXferAckBytes + CF::kXferDetailMax, "refusal answer: reason cut at its limit");
        Check(CF::DecodeAck(w.data(), w.size(), &ar) && ar.status == 2 && ar.reason == CF::XR_REFUSED &&
              ar.detail.compare(0, 31, "sector 0: building 255 unknown?") == 0 && ar.detail.size() == CF::kXferDetailMax,
              "refusal answer: reason round trip, control bytes replaced");
        a.reason = CF::XR_CHECKSUM;
        Check(CF::EncodeAckWhole(a).size() == CF::kXferAckBytes, "a failed answer that is not a refusal carries no reason");
        w[5] = CF::XR_CHECKSUM;
        Check(!CF::DecodeAck(w.data(), w.size(), &ar), "a reason on an answer that is not a refusal is refused");
        w.push_back('x');
        w[5] = CF::XR_REFUSED;
        Check(!CF::DecodeAck(w.data(), w.size(), &ar), "a reason over the limit is refused");
    }

    // in order, complete
    {
        const std::vector<uint8_t> d = Bytes(3000, 1);
        const CF::XferOpen o = OpenOf(d, CF::XFER_REPORT);
        CF::XferIn in;
        Check(in.Open(o, 12, 5) == CF::XR_OK, "opened");
        Check(Piece(in, o, d, 0) == CF::XR_OK && Piece(in, o, d, 1) == CF::XR_OK, "pieces 0 and 1");
        Check(!in.done && in.Ack().contiguous == 2 && in.Ack().status == 0, "not complete yet: 2 contiguous");
        Check(Piece(in, o, d, 2) == CF::XR_COMPLETE && in.done && in.buf == d, "the last piece completes it, bytes equal");
        Check(in.Ack().status == 1 && in.Ack().contiguous == 3, "complete acknowledgement");
        Check(Piece(in, o, d, 1) == CF::XR_DUPLICATE, "a repeat after completion: repeat");
    }
    // out of order and a missing piece
    {
        const std::vector<uint8_t> d = Bytes(6 * 1024 + 10, 9);
        const CF::XferOpen o = OpenOf(d, CF::XFER_REPORT);
        CF::XferIn in;
        in.Open(o, 12, 5);
        for ( uint32_t idx : {6u, 4u, 0u, 5u, 3u} )
            Check(Piece(in, o, d, idx) == CF::XR_OK, "out of order piece " + std::to_string(idx));
        const CF::XferAck a = in.Ack();
        Check(!in.done && a.contiguous == 1 && (a.bitmap & 1) == 0 && (a.bitmap & 2) && (a.bitmap & 4) && (a.bitmap & 8) && (a.bitmap & 16),
              "pieces 1 and 2 missing: contiguous 1, bitmap names 3..6");
        // the host takes the acknowledgement and sends only the missing ones again
        CF::XferOut out;
        out.Start(o, d, 1000);
        bool again = false;
        Check(out.Due(1000, 100, &again).size() == 7 && again, "first send: every piece and the open");
        out.TakeAck(a);
        Check(out.openAcked && !out.done, "the open is acknowledged");
        Check(out.Due(1100, 100, &again).empty(), "nothing again before the resend time");
        const std::vector<uint32_t> due = out.Due(1000 + CF::kXferResendMs, 100, &again);
        Check(due == std::vector<uint32_t>({1, 2}) && !again, "again: only pieces 1 and 2");
        Check(Piece(in, o, d, 2) == CF::XR_OK && Piece(in, o, d, 1) == CF::XR_COMPLETE && in.buf == d, "the missing pieces complete it");
        out.TakeAck(in.Ack());
        Check(out.done && !out.Active(), "the host's transfer is done");
    }
    // repeated piece identical: fine; differing: the stream fails
    {
        const std::vector<uint8_t> d = Bytes(2048, 4);
        const CF::XferOpen o = OpenOf(d, CF::XFER_REPORT);
        CF::XferIn in;
        in.Open(o, 12, 5);
        Check(Piece(in, o, d, 0) == CF::XR_OK && Piece(in, o, d, 0) == CF::XR_DUPLICATE, "identical repeat");
        std::vector<uint8_t> bad(d.begin(), d.begin() + 1024);
        bad[10] ^= 0xff;
        Check(in.Part(o.id, 0, bad.data(), bad.size()) == CF::XR_CONFLICT && in.failed, "a differing repeat fails the stream");
        Check(Piece(in, o, d, 1) == CF::XR_FAILED && !in.done, "a failed stream takes nothing more");
        Check(in.Ack().status == 2, "failed acknowledgement");
        CF::XferOut out;
        out.Start(o, d, 0);
        out.TakeAck(in.Ack());
        Check(out.failed && !out.Active(), "the host stops a stream the guest failed");
    }
    // ranges: not at a boundary, past the end, wrong length, final piece's exact length
    {
        const std::vector<uint8_t> d = Bytes(1500, 2);
        const CF::XferOpen o = OpenOf(d, CF::XFER_REPORT);
        CF::XferIn in;
        in.Open(o, 12, 5);
        Check(in.Part(o.id, 10, d.data() + 10, 1024) == CF::XR_BAD_RANGE, "offset not at a chunk boundary");
        Check(in.Part(o.id, 2048, d.data(), 10) == CF::XR_BAD_RANGE, "offset past the end");
        Check(in.Part(o.id, 0, d.data(), 1000) == CF::XR_BAD_RANGE, "a piece shorter than its chunk");
        Check(in.Part(o.id, 1024, d.data() + 1024, 477) == CF::XR_BAD_RANGE, "a final piece one byte long");
        Check(in.Part(o.id, 1024, d.data() + 1024, 476) == CF::XR_OK, "the final piece's exact length");
        Check(!in.failed, "bad ranges do not fail the stream");
    }
    // a piece before its open (the open lost or overtaken): dropped, taken when sent again after the open
    {
        const std::vector<uint8_t> d = Bytes(100, 5);
        const CF::XferOpen o = OpenOf(d, CF::XFER_SUMMARY);
        CF::XferIn in;
        Check(Piece(in, o, d, 0) == CF::XR_UNKNOWN_STREAM, "a piece of an unknown stream");
        Check(in.Open(o, 12, 5) == CF::XR_OK && Piece(in, o, d, 0) == CF::XR_COMPLETE && in.buf == d, "after the open: complete");
        Check(in.Open(o, 12, 5) == CF::XR_DUPLICATE && in.done, "the open again: repeat, nothing reset");
        CF::XferOpen other = o;
        other.sum ^= 1;
        CF::XferIn in2;
        in2.Open(o, 12, 5);
        Check(in2.Open(other, 12, 5) == CF::XR_CONFLICT && in2.failed, "the same stream id with other metadata: fails");
    }
    // oversized and wrong mission
    {
        const std::vector<uint8_t> d = Bytes(10, 6);
        CF::XferOpen o = OpenOf(d, CF::XFER_SUMMARY);
        o.total = CF::kMaxSummary + 1;
        CF::XferIn in;
        Check(in.Open(o, 12, 5) == CF::XR_TOO_BIG && !in.open, "an oversized open is refused");
        o = OpenOf(d, CF::XFER_SUMMARY, 77, 12, 6);
        Check(in.Open(o, 12, 5) == CF::XR_WRONG_MISSION && !in.open, "another mission number is refused");
        o = OpenOf(d, CF::XFER_SUMMARY, 77, 13, 5);
        Check(in.Open(o, 12, 5) == CF::XR_WRONG_MISSION, "another level is refused");
        o = OpenOf(d, CF::XFER_SUMMARY);
        Check(in.Open(o, 0, 0) == CF::XR_WRONG_MISSION, "no mission ended here: refused");
    }
    // a checksum that does not match fails the stream even when every chunk is there
    {
        const std::vector<uint8_t> d = Bytes(2000, 8);
        CF::XferOpen o = OpenOf(d, CF::XFER_REPORT);
        o.sum ^= 0x55;
        CF::XferIn in;
        in.Open(o, 12, 5);
        Piece(in, o, d, 0);
        Check(Piece(in, o, d, 1) == CF::XR_CHECKSUM && in.failed && !in.done, "checksum mismatch: failed, not used");
    }
    // overlapping pieces cannot make a stream look complete (their byte count could)
    {
        const std::vector<uint8_t> d = Bytes(3 * 1024, 1);
        const CF::XferOpen o = OpenOf(d, CF::XFER_REPORT);
        CF::XferIn in;
        in.Open(o, 12, 5);
        Check(Piece(in, o, d, 0) == CF::XR_OK, "piece 0");
        Check(in.Part(o.id, 512, d.data() + 512, 1024) == CF::XR_BAD_RANGE, "an overlapping piece is refused");
        Check(Piece(in, o, d, 0) == CF::XR_DUPLICATE && Piece(in, o, d, 0) == CF::XR_DUPLICATE && !in.done, "repeats never complete it");
    }
    // the host's limits: a bounded number of pieces per tick, given up after its time
    {
        const std::vector<uint8_t> d = Bytes(CF::kMaxReport, 7);
        const CF::XferOpen o = OpenOf(d, CF::XFER_REPORT);
        CF::XferOut out;
        out.Start(o, d, 5000);
        bool again = false;
        Check(out.Due(5000, CF::kXferPartsPerTick, &again).size() == CF::kXferPartsPerTick, "at most the parts per tick");
        const std::vector<uint32_t> next = out.Due(5000 + CF::kXferResendMs, CF::kXferPartsPerTick, &again);
        Check(!next.empty() && next.front() == CF::kXferPartsPerTick, "the next tick goes on where the last stopped");
        Check(!out.Expire(5000 + CF::kXferLimitMs - 1) && out.Expire(5000 + CF::kXferLimitMs) && !out.Active(),
              "given up after the transfer's time");
        Check(out.Due(5000 + CF::kXferLimitMs + 1000, 10, &again).empty(), "nothing sent after it was given up");
    }
    // the END summary has no time limit: it goes until acknowledged or refused
    {
        const std::vector<uint8_t> d = Bytes(900, 5);
        CF::XferOut sum;
        sum.Start(OpenOf(d, CF::XFER_SUMMARY), d, 5000);
        sum.noLimit = true;
        bool again = false;
        Check(!sum.Expire(5000 + 10 * CF::kXferLimitMs) && sum.Active() &&
              !sum.Due(5000 + 10 * CF::kXferLimitMs, 10, &again).empty(), "the summary is still sent long after the transfer limit");
        CF::XferAck fail;
        fail.id = sum.o.id;
        fail.status = 2;
        sum.TakeAck(fail);
        Check(!sum.Active(), "a refusal from the guest (it moved on to a newer start) ends it");
    }
    // a whole report through lost, repeated and reordered pieces, the host resending from acknowledgements
    {
        const std::vector<uint8_t> d = Bytes(40000, 11);
        const CF::XferOpen o = OpenOf(d, CF::XFER_REPORT, 1234, 25, 9);
        CF::XferOut out;
        out.Start(o, d, 0);
        CF::XferIn in;
        bool opened = false;
        uint32_t t = 0;
        int lost = 0;
        for ( int round = 0; round < 50 && !out.done; round++, t += CF::kXferResendMs )
        {
            bool again = false;
            std::vector<uint32_t> due = out.Due(t, 16, &again);
            if ( again && round != 0 )   // the first open is lost
                opened = in.Open(o, 25, 9) == CF::XR_OK || opened;
            for ( size_t k = due.size(); k-- > 0; )   // backwards: out of order
            {
                if ( (due[k] * 7 + round) % 5 == 0 )
                {
                    lost++;
                    continue;   // lost
                }
                Piece(in, o, d, due[k]);
                Piece(in, o, d, due[k]);   // and doubled
            }
            if ( opened )
                out.TakeAck(in.Ack());
        }
        Check(in.done && out.done && in.buf == d && lost > 0, "40,000 bytes through loss, repeats and reordering: complete and equal");
    }
}

// ---- the kinds' rules through the control channel's own check (src/net_msgcheck.h CheckControl) ----
static std::vector<uint8_t> ControlMsg(uint8_t kind, uint8_t version, size_t payload, uint32_t level, uint32_t mission,
                                       uint8_t wireSeat, int phase)
{
    using namespace NetMsgCheck;
    std::vector<uint8_t> m(kControlHeader + payload, 0);
    PutControlHeader(m.data(), 1053, level, mission, kind, version, (uint16_t)payload);
    m[13] = wireSeat;
    if ( phase >= 0 )
        PutPhase(m.data(), (uint8_t)phase);
    return m;
}

static void KindRules()
{
    using namespace NetMsgCheck;
    ControlRegistry reg;
    const std::vector<ControlKind> ks = CF::Kinds();
    Check(ks.size() == 8, "eight kinds");
    for ( const ControlKind &k : ks )
    {
        Check(reg.Register(k), std::string("registered: ") + k.name);
        Check(k.kind >= 16 && k.kind <= 27, std::string("in the lobby and flow range 16..27: ") + k.name);
        Check(k.maxPayload <= kControlMaxPayload, std::string("under the message cap: ") + k.name);
    }
    for ( const ControlKind &k : ks )
        Check(!reg.Register(k), std::string("a second registration refused: ") + k.name);

    const uint32_t level = 25, mission = 0x1234;
    for ( const ControlKind &k : ks )
    {
        const bool toGuest = k.direction == DIR_HOST_TO_GUEST;
        // the receiver, in a phase the kind accepts
        SharedContext c;
        c.receiverIsHost = !toGuest;
        c.senderIsHost = toGuest;
        c.senderSeat = toGuest ? 0 : 2;
        c.senderAdmitted = true;
        uint8_t ok = 0;
        for ( uint8_t b : {PB_MISSION, PB_LOBBY, PB_LOADING, PB_ENDING} )
            if ( k.phases & b )
            {
                ok = b;
                break;
            }
        c.senderPolicy = ok;
        c.level = level;
        c.epoch = mission;
        const int phase = ok == PB_MISSION ? 2 : ok == PB_LOADING ? 1 : 0;
        const uint8_t wire = toGuest ? 1 : 3;
        const uint32_t msn = k.missionBound ? mission : 0;
        auto run = [&](const std::vector<uint8_t> &m, size_t left, SharedContext cc) {
            cc.statedSeat = m[13] >= 1 && m[13] <= 4 ? m[13] - 1 : -1;
            cc.statedPhase = ReadPhase(m.data());
            ControlView v;
            return CheckControl(m.data(), left, reg, cc, &v).result;
        };
        const std::string n = k.name;
        std::vector<uint8_t> m = ControlMsg(k.kind, 1, k.minPayload, level, msn, wire, phase);
        Check(run(m, m.size(), c) == OK, n + ": accepted");
        if ( k.maxPayload != k.minPayload )
        {
            std::vector<uint8_t> mx = ControlMsg(k.kind, 1, k.maxPayload, level, msn, wire, phase);
            Check(run(mx, mx.size(), c) == OK, n + ": its largest form accepted");
        }
        // every truncation of the packet is refused before a byte is used
        bool allShort = true;
        for ( size_t cut = 0; cut < m.size(); cut++ )
            if ( run(m, cut, c) == OK )
                allShort = false;
        Check(allShort, n + ": every truncation refused");
        if ( k.minPayload > 0 )
        {
            std::vector<uint8_t> s1 = ControlMsg(k.kind, 1, k.minPayload - 1, level, msn, wire, phase);
            Check(run(s1, s1.size(), c) == BAD_SIZE_FIELD, n + ": one byte short refused");
        }
        std::vector<uint8_t> l1 = ControlMsg(k.kind, 1, k.maxPayload + 1, level, msn, wire, phase);
        Check(run(l1, l1.size(), c) == BAD_SIZE_FIELD, n + ": one byte extra refused");
        std::vector<uint8_t> v2 = ControlMsg(k.kind, 2, k.minPayload, level, msn, wire, phase);
        Check(run(v2, v2.size(), c) == BAD_VERSION, n + ": another version refused");
        // wrong direction: the same bytes from the other side
        SharedContext w = c;
        w.receiverIsHost = toGuest;
        w.senderIsHost = !toGuest;
        w.senderSeat = toGuest ? 2 : 0;
        std::vector<uint8_t> wd = ControlMsg(k.kind, 1, k.minPayload, level, msn, toGuest ? 3 : 1, phase);
        Check(run(wd, wd.size(), w) == WRONG_DIRECTION, n + ": wrong direction refused");
        // a phase the kind does not accept
        uint8_t bad = 0;
        for ( uint8_t b : {PB_LOBBY, PB_LOADING, PB_MISSION, PB_JOINING, PB_ENDING} )
            if ( !(k.phases & b) )
            {
                bad = b;
                break;
            }
        if ( bad )
        {
            SharedContext p = c;
            p.senderPolicy = bad;
            Check(run(m, m.size(), p) == WRONG_PHASE, n + ": wrong phase refused");
        }
        // the host: the seat byte must be the sender's own seat
        if ( !toGuest )
        {
            std::vector<uint8_t> ws = ControlMsg(k.kind, 1, k.minPayload, level, msn, 2, phase);
            Check(run(ws, ws.size(), c) == WRONG_SEAT, n + ": a seat byte that is not the sender's refused");
        }
        // a mission-bound kind: another mission's number is refused
        if ( k.missionBound )
        {
            std::vector<uint8_t> st = ControlMsg(k.kind, 1, k.minPayload, level, mission + 1, wire, phase);
            Check(run(st, st.size(), c) == STALE_EPOCH, n + ": another mission refused");
            std::vector<uint8_t> z = ControlMsg(k.kind, 1, k.minPayload, level, 0, wire, phase);
            Check(run(z, z.size(), c) == STALE_EPOCH, n + ": no mission number refused");
        }
    }
}

// The snapshot hold (a friend joins the running mission) is its own reason: a player's request never clears it, its end
// never clears a player's pause, and each change of either is a new revision a guest takes
static void SnapshotHold()
{
    CF::PauseHost h;
    Check(h.Snapshot(true) && h.rev == 1 && h.Holding() && !h.held, "snapshot hold: on (a new revision), the world held");
    Check(!h.Snapshot(true) && h.rev == 1, "snapshot hold: on again changes nothing");
    // a guest asks to resume while only the snapshot hold holds: nothing changes (it never touches the snapshot)
    Check(h.Request(2, h.rev, false) == CF::PAUSE_SAME && h.Holding() && h.snap, "snapshot hold: a resume request leaves it in force");
    // a player pauses during it, the snapshot ends: the player's pause stays
    Check(h.Request(1, h.rev, true) == CF::PAUSE_APPLIED && h.rev == 2 && h.held && h.snap, "snapshot hold: a player's pause on top");
    Check(h.Snapshot(false) && h.rev == 3 && h.Holding() && h.held && !h.snap, "snapshot hold: its end leaves the player's pause");
    Check(h.Flags() == CF::HOLD_MANUAL, "snapshot hold: flags a player's pause alone");
    // a guest's copy follows the revisions and both reasons
    CF::PauseGuest g;
    Check(g.TakeFlags(1, CF::HOLD_SNAPSHOT, 0, 0) && g.Holding() && !g.held && g.snap, "guest: the snapshot hold taken");
    Check(g.TakeFlags(3, CF::HOLD_MANUAL, 1, 0) && g.Holding() && g.held && !g.snap, "guest: a newer revision replaces both reasons");
    Check(!g.TakeFlags(2, CF::HOLD_SNAPSHOT, 0, 0) && g.held && !g.snap, "guest: an older revision changes nothing");
    Check(g.TakeFlags(4, 0, 1, 0) && !g.Holding(), "guest: resumed");
    // a manual-only host behaves as before: one toggle per revision
    CF::PauseHost m;
    Check(m.Request(0, 0, true) == CF::PAUSE_APPLIED && m.Holding() && m.Flags() == CF::HOLD_MANUAL, "a player's pause alone, as before");
}

// The baseline transfer (a late joiner's mission state): pieces lost, repeated, out of order, too big, of an older start
static void BaselineTransfer()
{
    const uint32_t level = 21, start = 0x00123401u;
    std::vector<uint8_t> data(5000);
    for ( size_t i = 0; i < data.size(); i++ )
        data[i] = (uint8_t)(i * 7 + 3);
    CF::XferOpen o;
    o.id = 77;
    o.level = level;
    o.mission = start;
    o.total = (uint32_t)data.size();
    o.chunk = CF::kChunk;
    o.type = CF::XFER_BASELINE;
    o.sum = CF::Fnv(data.data(), data.size());
    Check(CF::XferMax(CF::XFER_BASELINE) == CF::kMaxBaseline, "baseline: its own maximum");
    // a mission state from an older start of the same level is refused at its OPEN
    {
        CF::XferIn in;
        CF::XferOpen old = o;
        old.mission = 0x00123301u;
        Check(in.Open(old, level, start) == CF::XR_WRONG_MISSION && !in.open, "baseline: an older start's state refused");
    }
    // too big: refused at its OPEN, nothing allocated
    {
        CF::XferIn in;
        CF::XferOpen big = o;
        big.total = CF::kMaxBaseline + 1;
        uint8_t b[CF::kXferOpenBytes];
        CF::EncodeOpen(big, b);
        CF::XferOpen d;
        Check(!CF::DecodeOpen(b, sizeof(b), &d), "baseline: an OPEN over the maximum does not decode");
        Check(in.Open(big, level, start) == CF::XR_TOO_BIG && in.buf.empty(), "baseline: too big, nothing allocated");
    }
    // pieces out of order, one lost then sent again, one repeated: complete once, checksum right
    {
        CF::XferIn in;
        Check(in.Open(o, level, start) == CF::XR_OK, "baseline: open");
        const uint32_t n = o.Chunks();
        Check(n == 5, "baseline: five pieces");
        auto part = [&](uint32_t i) {
            const uint32_t off = i * o.chunk;
            const uint32_t len = std::min<uint32_t>(o.chunk, o.total - off);
            return in.Part(o.id, off, data.data() + off, len);
        };
        Check(part(4) == CF::XR_OK && part(2) == CF::XR_OK && part(0) == CF::XR_OK, "baseline: pieces out of order");
        Check(part(2) == CF::XR_DUPLICATE, "baseline: a repeated piece changes nothing");
        CF::XferAck a = in.Ack();
        // chunk 0 here, 1 missing; the bitmap from chunk 2: 2 here, 3 missing, 4 here
        Check(a.contiguous == 1 && (a.bitmap & 1) && (a.bitmap & 2) == 0 && (a.bitmap & 4), "baseline: the answer names the lost pieces");
        CF::XferOut out;
        out.Start(o, data, 1000);
        out.TakeAck(a);
        bool openAgain = true;
        const std::vector<uint32_t> due = out.Due(1000 + CF::kXferResendMs, 96, &openAgain);
        Check(due.size() == 2 && due[0] == 1 && due[1] == 3 && !openAgain, "baseline: only the lost pieces go again");
        Check(part(1) == CF::XR_OK && part(3) == CF::XR_COMPLETE && in.done, "baseline: complete when the lost pieces came");
        Check(memcmp(in.buf.data(), data.data(), data.size()) == 0, "baseline: the bytes as sent");
        // the receiver refuses what it holds whole: the stream fails with that reason and the host learns it
        in.Refuse("a test reason");
        a = in.Ack();
        Check(a.status == 2 && a.reason == CF::XR_REFUSED && a.detail == "a test reason",
              "baseline: refused content is a failed answer, with its reason");
        Check(in.Ack().detail == "a test reason", "baseline: the reason goes with the failed answer each time it is sent");
        out.TakeAck(a);
        Check(out.failed && !out.Active(), "baseline: the host's transfer ends on a refusal");
    }
    // a piece that differs from the one already placed fails the stream; a piece off a chunk boundary is refused
    {
        CF::XferIn in;
        in.Open(o, level, start);
        std::vector<uint8_t> bad(data.begin(), data.begin() + o.chunk);
        bad[3] ^= 1;
        Check(in.Part(o.id, 0, data.data(), o.chunk) == CF::XR_OK, "baseline: first piece");
        Check(in.Part(o.id, 0, bad.data(), o.chunk) == CF::XR_CONFLICT && in.failed, "baseline: a conflicting repeat fails it");
        CF::XferIn in2;
        in2.Open(o, level, start);
        Check(in2.Part(o.id, 10, data.data(), 100) == CF::XR_BAD_RANGE, "baseline: a piece off the boundary refused");
        Check(in2.Part(o.id + 1, 0, data.data(), o.chunk) == CF::XR_UNKNOWN_STREAM, "baseline: a piece of another stream refused");
    }
    // a joiner's mission state comes in 1 KiB pieces only (its piece count stays what the size implies)
    {
        CF::XferOpen small = o;
        small.chunk = 16;
        uint8_t b[CF::kXferOpenBytes];
        CF::EncodeOpen(small, b);
        CF::XferOpen d;
        Check(!CF::DecodeOpen(b, sizeof(b), &d), "baseline: an OPEN with smaller pieces does not decode");
        CF::XferIn in;
        Check(in.Open(small, level, start) == CF::XR_TOO_BIG && in.have.empty(), "baseline: smaller pieces refused, nothing allocated");
        CF::XferOpen rep = small;
        rep.type = CF::XFER_REPORT;
        CF::EncodeOpen(rep, b);
        Check(CF::DecodeOpen(b, sizeof(b), &d) && d.chunk == 16, "baseline: other transfers keep their piece sizes");
    }
    // the host believes no answer that claims more than the stream has; complete only on the receiver's word with every
    // piece counted
    {
        CF::XferOut out;
        out.Start(o, data, 1000);
        const uint32_t n = o.Chunks();
        CF::XferAck a;
        a.id = o.id;
        a.contiguous = n + 1;
        out.TakeAck(a);
        Check(out.ackedCount == 0 && !out.done, "ack: more pieces than the stream has: nothing taken");
        a.contiguous = 0xFFFFFFFFu;
        a.bitmap = ~0ull;
        out.TakeAck(a);
        Check(out.ackedCount == 0 && !out.done, "ack: a contiguous count at the top of the range: nothing taken (no wrap)");
        Check(!out.openAcked, "ack: an answer that does not fit is no word that the OPEN arrived");
        a.contiguous = n - 3;
        a.bitmap = 1ull << 5;   // piece n + 3: past the end
        out.TakeAck(a);
        Check(out.ackedCount == 0 && !out.openAcked, "ack: a piece named past the end: nothing of the answer taken");
        a.contiguous = 0;
        a.bitmap = 0;
        a.status = 3;
        out.TakeAck(a);
        Check(out.ackedCount == 0 && !out.openAcked && !out.failed && !out.done, "ack: an unknown status: not believed");
        a.status = 1;
        a.contiguous = n;
        a.bitmap = 1;
        out.TakeAck(a);
        Check(!out.done && out.ackedCount == 0, "ack: complete with a piece named past the end: not believed");
        a.status = 0;
        a.contiguous = 0;
        a.bitmap = 0;
        out.TakeAck(a);
        Check(out.openAcked && out.ackedCount == 0, "ack: a fitting answer with nothing in yet: the OPEN arrived");
        a.contiguous = n - 1;
        a.bitmap = 0;
        a.status = 1;
        out.TakeAck(a);
        Check(!out.done && out.ackedCount == 0, "ack: complete with pieces missing: not believed");
        a.status = 0;
        out.TakeAck(a);
        Check(!out.done && out.ackedCount == n - 1, "ack: receiving, n-1 pieces: counted, not done");
        a.contiguous = n;
        out.TakeAck(a);
        Check(!out.done && out.ackedCount == n, "ack: every piece counted but not said complete: not done (its checksum is the receiver's)");
        bool again = false;
        const std::vector<uint32_t> poke = out.Due(1000 + 10 * CF::kXferResendMs, 96, &again);
        Check(poke.size() == 1 && poke[0] == n - 1, "ack: the complete answer lost: the last piece goes again to ask for it");
        a.status = 1;
        out.TakeAck(a);
        Check(out.done, "ack: complete with every piece: done");
    }
}

int main()
{
    Barriers();
    SnapshotHold();
    BaselineTransfer();
    Pause();
    Timers();
    StartIds();
    Endings();
    Fence();
    Transfer();
    KindRules();
    printf("coop_flow_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
