#ifndef UA_COOP_FLOW_H
#define UA_COOP_FLOW_H

// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the session
// kept between missions (everyone back in the same lobby without reconnecting), a pause any player can give that
// holds the game while the network keeps running, a restart of the same mission from the in-mission menu, and the
// mission's history sent in pieces to the other players after the end. What is done differently, and why:
//   - one pause state with a revision on the host (theirs: every player broadcast its own pause or resume and each
//     machine kept the last request it heard, so two players could disagree); a request names the revision it was
//     made against and only the first one for a revision counts; the host answers a stale request with the state now;
//   - the pause and its answers are numbered, acknowledged and sent again until acknowledged (theirs relied on the
//     transport's 15 s retry and an explicit flush);
//   - a restart waits for EVERY seat of the ended mission to be back (theirs began as soon as the first other player
//     was back on the map), within a stated time; a seat that does not come back is told why and the rest restart;
//   - the history pieces carry a stream number, the mission they belong to and a checksum; a piece is placed only at
//     a chunk boundary with its exact length, a repeated piece must be identical, and the whole is used only when
//     every chunk is there and the checksum matches (theirs counted received bytes, so overlapping pieces could look
//     complete, and a stream was recognised only by its total size);
//   - the history never holds the result: the END and its summary are applied without it; a guest whose history does
//     not come still shows the totals.
//
// The session flow of a shared-station co-op session (src/net_shared.h) between the lobby and the next lobby, as data.
// No engine types: tests/coop_flow_test.cpp. The engine side is src/coop_flow_engine.cpp (control kinds, transfers,
// pause), src/coop_page.cpp (lobby, barriers, restart), src/yw.cpp (the hold, the kept session).
//
// Control kinds (src/coop_control.h numbering; each registered with its size, direction and phases):
//   CK_RETURNED     16  guest -> host  8 bytes   u32 end serial, u32 transition: this guest is back in its lobby after
//                                                that mission end (a restart waits for it); re-sent until answered
//   CK_RETURNED_ACK 18  host -> guest  4 bytes   u32 end serial: the host has this guest's return
//   CK_XFER_OPEN    19  host -> guest  24 bytes  a transfer (XferOpen)
//   CK_XFER_PART    20  host -> guest  12+1..1024 one piece (XferPart)
//   CK_XFER_ACK     21  guest -> host  20 bytes  what arrived (XferAck)
//   CK_PAUSE_INTENT 24  guest -> host  12 bytes  u32 expected revision, u8 manual (0/1), u8[3] 0, u32 request id
//   CK_PAUSE_STATE  25  host -> guest  16 bytes  u32 revision, u32 host game time, u8 hold reasons (bit 0 a player's
//                                                pause, bit 1 the snapshot hold while a friend joins: src/join_run.h),
//                                                u8 actor seat (0..3), u8[2] 0, u32 the request id of this guest it
//                                                answers (0 none)
//   CK_PAUSE_ACK    26  guest -> host  4 bytes   u32 revision: that pause state arrived here
// A player left behind is told why on the transport's disconnect itself (src/windp.h KickIdNow with a reason, the byte
// riding on the disconnect packet after the player's queued sends were cleared), so the reason survives the removal
// and nothing of the next step reaches that connection first.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "net_msgcheck.h"

namespace CoopFlow
{

enum Kind : uint8_t
{
    CK_RETURNED = 16,
    CK_RETURNED_ACK = 18,
    CK_XFER_OPEN = 19,
    CK_XFER_PART = 20,
    CK_XFER_ACK = 21,
    CK_PAUSE_INTENT = 24,
    CK_PAUSE_STATE = 25,
    CK_PAUSE_ACK = 26
};

constexpr size_t kReturnedBytes = 8;
constexpr size_t kReturnedAckBytes = 4;
constexpr size_t kPauseIntentBytes = 12;
constexpr size_t kPauseStateBytes = 16;
constexpr size_t kPauseAckBytes = 4;

// ---- stated time limits (wall clock) ----
constexpr uint32_t kBriefAckLimitMs = 15000;  // GO waits this long for a guest's briefing to show
constexpr uint32_t kRestartLimitMs = 20000;   // a restart waits this long for every seat of the ended mission
constexpr uint32_t kResendMs = 300;           // pause state, returns: sent again until acknowledged
constexpr uint32_t kIntentResendMs = 500;     // a guest's pause request again until the host answered it
constexpr uint32_t kXferLimitMs = 20000;      // a transfer to one guest is given up after this
constexpr uint32_t kXferResendMs = 300;       // pieces not acknowledged are sent again this often
constexpr uint32_t kXferPartsPerTick = 24;    // at most this many pieces to one guest per send tick
constexpr uint32_t kEndLimitMs = 10000;       // the END is sent again from the lobby to a seat that has not answered it,
                                              // this long; then that seat is released (told why)
constexpr uint32_t kEndLimitMaxMs = 30000;    // ... a seat on a slow link longer (EndLimitFor), never past this
// How long the host keeps sending the END to a seat that has not answered before it releases the seat: kEndLimitMs, or
// ten of the seat's last measured round trips and a margin when that is longer (a slow link: its answer may need several
// copies of the END, each a round trip), never past kEndLimitMaxMs. Unmeasured: kEndLimitMs, as before
inline uint32_t EndLimitFor(uint32_t rttMs)
{
    const uint64_t t = 10ull * rttMs + 4000;
    return t < kEndLimitMs ? kEndLimitMs : t > kEndLimitMaxMs ? kEndLimitMaxMs : (uint32_t)t;
}

inline void PutU32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t GetU32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void PutU16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline uint16_t GetU16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t Fnv(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    for ( size_t i = 0; i < n; i++ )
        h = (h ^ p[i]) * 16777619u;
    return h;
}
// wrapping 32-bit revisions: a is newer than b when ahead by less than half the space; 0 = none yet
inline bool RevNewer(uint32_t a, uint32_t b) { return b == 0 ? a != 0 : (int32_t)(a - b) > 0; }
inline uint32_t RevNext(uint32_t r) { return r + 1 ? r + 1 : 1; }

// ---- why a player was left behind (on the disconnect; the guest shows the reason's text) ----
enum Release : uint8_t
{
    REL_NONE = 0,
    REL_NOT_READY = 1,       // not READY within the time the host gave
    REL_NO_BRIEFING = 2,     // its briefing did not show within the time
    REL_NO_LOAD = 3,         // did not finish loading in time
    REL_NO_BEGIN = 4,        // did not answer the start in time
    REL_NO_RETURN = 5,       // did not come back for the restart in time
    REL_NO_END = 6,          // the end of the mission did not reach it in time
    REL_NO_BASELINE = 7,     // a late joiner: the mission state did not arrive within the time
    REL_MISSION_CHANGED = 8, // a late joiner: the mission ended or changed while it was joining
    REL_NO_CAMPAIGN = 9,     // the mission started without it: the host's campaign is not playable on its computer
    REL_JOIN_NO_CAMPAIGN = 10, // a joiner: the host's campaign is not playable on its computer (it was not admitted)
    REL_STATE_REFUSED = 11,  // a late joiner: its computer refused the mission state it received whole
    REL_COUNT
};
inline bool ReleaseValid(uint8_t r) { return r > REL_NONE && r < REL_COUNT; }

// ---- a barrier over the seats of one step (READY, briefing, load, start, restart) ----
// (The READY wait of the host's lobby has no deadline: it never leaves anyone behind by itself; only the host's
// confirmed "Continue without ..." does, src/lobby_guard.h. The deadlines below are the other steps'.)
// Each member is one binding; `present` = it still holds its seat and the transport lists it; `done` = it did what the
// step waits for. With every present member done the step goes on; at the deadline the present members not done are
// left behind (told why, their seats freed) and the step goes on with the rest; with nobody done it is cancelled.
// Members that are gone are neither waited for nor left behind (their seat is already free).
struct BarrierMember
{
    int seat = -1;
    bool present = false;
    bool done = false;
};
enum BarrierStep { BAR_WAIT = 0, BAR_GO = 1, BAR_CANCEL = 2 };
struct BarrierPlan
{
    BarrierStep step = BAR_WAIT;
    std::vector<int> leftBehind;   // seats
    std::vector<int> waitingFor;   // seats (while waiting)
    int done = 0;
};
inline BarrierPlan BarrierDecide(const std::vector<BarrierMember> &m, bool deadline)
{
    BarrierPlan p;
    for ( const BarrierMember &b : m )
    {
        if ( !b.present )
            continue;
        if ( b.done )
            p.done++;
        else
            p.waitingFor.push_back(b.seat);
    }
    if ( !p.waitingFor.empty() && !deadline )
    {
        p.step = BAR_WAIT;
        return p;
    }
    if ( deadline )
        p.leftBehind = p.waitingFor;
    p.step = p.done > 0 ? BAR_GO : BAR_CANCEL;
    return p;
}
// a deadline on the wall clock (SDL milliseconds, wrapping): `start` is the real moment the wait began
inline bool Deadline(uint32_t now, uint32_t start, uint32_t limit) { return (uint32_t)(now - start) >= limit; }
inline uint32_t SecondsLeft(uint32_t now, uint32_t start, uint32_t limit)
{
    const uint32_t gone = (uint32_t)(now - start);
    return gone >= limit ? 0 : (limit - gone + 999) / 1000;
}
// One wait (READY, briefing, restart, the load): whether it runs is kept apart from when it began, so no start time is a
// special value; the time is the real wall-clock moment.
struct WallWait
{
    bool armed = false;
    uint32_t start = 0;
    void Arm(uint32_t now) { armed = true; start = now; }
    void Disarm() { armed = false; start = 0; }
    bool Expired(uint32_t now, uint32_t limit) const { return armed && Deadline(now, start, limit); }
    uint32_t Left(uint32_t now, uint32_t limit) const { return armed ? SecondsLeft(now, start, limit) : limit / 1000; }
    uint32_t Elapsed(uint32_t now) const { return armed ? (uint32_t)(now - start) : 0; }
};

// ---- the start id: one number for one start of a mission, known to every machine from the start message ----
// The host makes it before LOAD and puts it in LOAD; it is echoed in each loaded receipt and in BEGIN, it is the mission
// number of every co-op message of that mission (pause, report key, END), and its low byte (the start tag, 1..255, never
// the previous start's) is stamped on every shared message (header byte 14) so a message of an earlier start of the
// same level is dropped before its handler. Its upper 24 bits are the session's start serial: the first start of a
// session takes them from the clock, every later start of the kept session is one more, so a guest can refuse a LOAD
// that is a repeat or older than the last start it took (StartNewer). Ordinary versus and single player never carry it.
inline uint8_t NextStartTag(uint8_t last) { return (uint8_t)(last % 255 + 1); }
inline uint32_t StartSerial(uint32_t startId) { return startId >> 8; }
inline uint32_t MakeStartId(uint32_t prev, uint32_t entropy)
{
    uint32_t serial = prev ? (StartSerial(prev) + 1) & 0xffffffu : (entropy >> 8) & 0xffffffu;
    if ( !serial )
        serial = 1;
    return (serial << 8) | NextStartTag((uint8_t)(prev & 0xff));
}
// `id` is a later start than `last` (0 = none taken yet: any id is): its serial ahead by less than half the 24-bit space
inline bool StartNewer(uint32_t id, uint32_t last)
{
    if ( !id )
        return false;
    if ( !last )
        return true;
    const uint32_t d = (StartSerial(id) - StartSerial(last)) & 0xffffffu;
    return d != 0 && d < 0x800000u;
}
inline uint8_t StartTag(uint32_t startId) { return (uint8_t)(startId & 0xff); }
// a shared message's start tag, at a machine whose own start is `current` (0 = none loaded): taken only when equal
inline bool StartTagOk(uint8_t msgTag, uint32_t current) { return current == 0 || msgTag == StartTag(current); }

// ---- the shared pause: one authoritative state on the host ----
// The host keeps (revision, held, actor). A request names the revision the requester last saw and what it wants
// (manual pause on or off). Only a request made against the current revision can change it, and only to the other
// value; it then gets a new revision and the requester as its actor. Every other request is stale or changes nothing:
// the requester gets the current state back (idempotent). The host's own pause key is a request from seat 0.
// A second, separate reason holds the world while a friend joins (the snapshot hold, src/join_run.h): only the host
// sets and clears it; a player's request never touches it, so resuming a player's pause leaves it in force, and its
// end leaves a player's pause in force. The world is held while either reason is on. Each change of either is a new
// revision.
enum PauseVerdict { PAUSE_APPLIED = 0, PAUSE_STALE = 1, PAUSE_SAME = 2 };
enum HoldFlags : uint8_t { HOLD_MANUAL = 1, HOLD_SNAPSHOT = 2, HOLD_ALL = 3 };
struct PauseHost
{
    uint32_t rev = 0;
    bool held = false;            // a player's pause
    bool snap = false;            // the snapshot hold
    bool away = false;            // local only, never changes the wire format
    uint8_t actor = 0;
    bool Holding() const { return held || snap; }
    uint8_t Flags() const { return (uint8_t)((held ? HOLD_MANUAL : 0) | (snap ? HOLD_SNAPSHOT : 0)); }
    // the snapshot hold on or off; true = it changed (a new revision)
    bool Snapshot(bool on)
    {
        if ( snap == on )
            return false;
        snap = on;
        rev = RevNext(rev);
        return true;
    }
    PauseVerdict Request(uint8_t seat, uint32_t expectedRev, bool manual)
    {
        if ( expectedRev != rev )
            return PAUSE_STALE;
        if ( manual == held || (away && !manual) )
            return PAUSE_SAME;
        held = manual;
        actor = seat;
        rev = RevNext(rev);
        return PAUSE_APPLIED;
    }
    // Pause before Android can stop rendering. Returning never releases an
    // existing pause. The next explicit resume works once the host is back.
    bool HeadsetAway(bool inactive)
    {
        away = inactive;
        return away && Request(0, rev, true) == PAUSE_APPLIED;
    }
    // a seat left: the pause stays as it is for the others to control (only that seat goes)
    void Reset() { *this = PauseHost(); }
};
// The headset's presence (the Quest app's activity pause and resume). The device's last event is always kept; the
// session hears of it (the host's pause, the away / back notice) only while the shared pause is possible. An event
// that came while a mission was loading or in its briefing is applied at the first frame the pause is possible, so a
// host who took the headset off during the load is paused when the mission starts.
constexpr uint32_t kAwayRecentMs = 60000;   // a drop this soon after the headset came back is put down to its sleep
struct HeadsetPresence
{
    bool deviceAway = false;   // the last activity event: paused
    bool told = false;         // what the session was last told (away = true)
    uint32_t backAt = 0;       // when the headset came back after being away (0: never)
    void Device(bool active, uint32_t now = 0)
    {
        if ( active && deviceAway )
            backAt = now ? now : 1;
        deviceAway = !active;
    }
    // the headset is off, or came back a short while ago (a sleeping Quest app wakes with its connections gone)
    bool AwayRecently(uint32_t now) const { return deviceAway || (backAt && now - backAt < kAwayRecentMs); }
    // the change to tell now: +1 away, -1 back, 0 nothing (also nothing while the pause is not possible)
    int Due(bool pauseAvailable)
    {
        if ( !pauseAvailable || deviceAway == told )
            return 0;
        told = deviceAway;
        return told ? 1 : -1;
    }
    // a new mission: nothing told yet in it; the device keeps its state
    void MissionStarted() { told = false; }
};

// What a dropped connection is most likely put down to, without a word on the wire: this computer's own headset was
// off (or just came back: a Quest that slept stops the app, and every connection times out), else the other side's
// last headset notice in the mission said "away", else nothing known.
enum DropWhy { DROP_PLAIN = 0, DROP_PEER_ASLEEP, DROP_SELF_ASLEEP };
inline DropWhy DropReason(bool selfAwayRecently, bool peerAnnouncedAway)
{
    return selfAwayRecently ? DROP_SELF_ASLEEP : peerAnnouncedAway ? DROP_PEER_ASLEEP : DROP_PLAIN;
}

// The guest's copy: only a newer revision changes it. Its own request is kept and sent again until an answer settles it
// (a newer state, or the current state answering a stale or unchanged request).
struct PauseGuest
{
    uint32_t rev = 0;
    bool held = false;            // a player's pause
    bool snap = false;            // the snapshot hold
    uint8_t actor = 0;
    bool Holding() const { return held || snap; }
    bool intent = false;          // a request is waiting for its answer
    bool intentManual = false;
    uint32_t intentRev = 0;       // the revision it was made against
    uint32_t intentId = 0;        // its id (the host's answer echoes it)
    uint32_t nextId = 0;
    uint32_t intentSentWall = 0;
    // `answers`: the request id the host's state echoes for this guest (0 = it answers no request of this guest)
    bool Take(uint32_t r, bool h, uint8_t a, uint32_t answers) { return TakeFlags(r, h ? HOLD_MANUAL : 0, a, answers); }
    bool TakeFlags(uint32_t r, uint8_t flags, uint8_t a, uint32_t answers)
    {
        bool changed = false;
        if ( RevNewer(r, rev) )
        {
            rev = r;
            held = (flags & HOLD_MANUAL) != 0;
            snap = (flags & HOLD_SNAPSHOT) != 0;
            actor = a;
            changed = true;
        }
        // only the answer to this very request settles it (an old copy of an earlier state does not)
        if ( intent && answers != 0 && answers == intentId )
            intent = false;
        return changed;
    }
    void Want(bool manual, uint32_t nowWall)
    {
        intent = true;
        intentManual = manual;
        intentRev = rev;
        nextId = RevNext(nextId);
        intentId = nextId;
        intentSentWall = nowWall - kIntentResendMs;   // due at once
    }
    bool IntentDue(uint32_t nowWall) const { return intent && (uint32_t)(nowWall - intentSentWall) >= kIntentResendMs; }
    void Reset() { *this = PauseGuest(); }
};
inline void EncodePauseFlags(uint8_t *b, uint32_t rev, uint32_t hostTick, uint8_t flags, uint8_t actor, uint32_t answers)
{
    PutU32(b, rev);
    PutU32(b + 4, hostTick);
    b[8] = (uint8_t)(flags & HOLD_ALL);
    b[9] = actor;
    b[10] = b[11] = 0;
    PutU32(b + 12, answers);
}
inline void EncodePauseState(uint8_t *b, uint32_t rev, uint32_t hostTick, bool held, uint8_t actor, uint32_t answers)
{
    EncodePauseFlags(b, rev, hostTick, held ? HOLD_MANUAL : 0, actor, answers);
}
// revision 0 is valid only as the unchanged, unheld answer to a request (before the first pause of the mission)
inline bool DecodePauseFlags(const uint8_t *b, size_t n, uint32_t *rev, uint8_t *flags, uint8_t *actor, uint32_t *answers)
{
    if ( n != kPauseStateBytes || b[8] > HOLD_ALL || b[9] > 3 || b[10] || b[11] )
        return false;
    *rev = GetU32(b);
    *flags = b[8];
    *actor = b[9];
    *answers = GetU32(b + 12);
    return *rev != 0 || (*flags == 0 && *answers != 0);
}
inline bool DecodePauseState(const uint8_t *b, size_t n, uint32_t *rev, bool *held, uint8_t *actor, uint32_t *answers)
{
    uint8_t f = 0;
    const bool ok = DecodePauseFlags(b, n, rev, &f, actor, answers);
    *held = (f & HOLD_MANUAL) != 0;
    return ok;
}
inline void EncodePauseIntent(uint8_t *b, uint32_t expectedRev, bool manual, uint32_t requestId)
{
    PutU32(b, expectedRev);
    b[4] = manual ? 1 : 0;
    b[5] = b[6] = b[7] = 0;
    PutU32(b + 8, requestId);
}
inline bool DecodePauseIntent(const uint8_t *b, size_t n, uint32_t *expectedRev, bool *manual, uint32_t *requestId)
{
    if ( n != kPauseIntentBytes || b[4] > 1 || b[5] || b[6] || b[7] )
        return false;
    *expectedRev = GetU32(b);
    *manual = b[4] != 0;
    *requestId = GetU32(b + 8);
    return *requestId != 0;
}

// ---- the end of a mission: what happens to the session ----
// The host's END result values (src/shared_play.h EndResult): won, lost, the host left (quit), ended by the host (Exit
// Mission), restart, return to the lobby. Every result but "the host left" keeps the session: everyone is back in the
// same lobby, in the same seats, without reconnecting. A guest keeps it only for the host's word (an END it took) and a
// connection that is still there; anything else is a lost connection, and the old automatic rejoin is the fallback.
enum EndResult : uint8_t { RES_WON = 1, RES_LOST = 2, RES_QUIT = 3, RES_ENDED = 4, RES_RESTART = 5, RES_RETURN = 6 };
inline bool HostKeepsSession(uint8_t result) { return result >= RES_WON && result <= RES_RETURN && result != RES_QUIT; }
// the guest's latch values (src/shared_play.h GuestOutcome): won 1, lost 2, host left 3, ended 4, restart 5, return 6
inline bool GuestKeepsSession(uint8_t outcome, bool connected)
{
    return connected && (outcome == 1 || outcome == 2 || outcome == 4 || outcome == 5 || outcome == 6);
}
// the debriefing is shown after a win, a loss and the host's Exit; a restart and a return to the lobby go straight back
inline bool ShowsDebriefing(uint8_t result) { return result != RES_RESTART && result != RES_RETURN; }

// ---- between missions: what a guest still reads from the host ----
// After the mission was taken down (the session kept) old world traffic can still arrive (a reliable message in flight,
// a retry). Only lobby messages are read then; every message of the world is dropped before its handler. Ids are
// offsets from UAMSG_BASE (src/yw_net.h). The shared message (50) only for its end and briefing kinds (2, 5).
// (The exit message is not among them: a host's Exit Mission says it with its END, and a real departure is the
// connection closing.)
inline bool LobbyMessage(uint32_t offset, uint8_t sharedKind)
{
    switch ( offset )
    {
    case 0:    // the start (its own checks)
    case 18:   // chat
    case 19:   // kick (the lines only)
    case 21: case 22: case 23:   // faction, welcome, ready
    case 36:   // mission selection (ignored in a shared session)
    case 37:   // data checksum
    case 44:   // refusal
    case 53:   // the control channel (its kinds' own phases)
        return true;
    case 50:
        return sharedKind == 2 || sharedKind == 5;
    default:
        return false;
    }
}

// ---- a transfer of bytes to one guest (the shared debriefing: the END summary, then the full report) ----
// Registered kinds, at most 1,024 bytes a piece, a stated maximum total per type, a checksum over the whole, the level and
// mission number it belongs to. The receiver keeps one buffer per stream, allocated at OPEN (never by a piece); a piece
// is placed only at a chunk boundary with its exact length; a repeat must be identical (a different repeat fails the
// stream); the bytes are used only when every chunk is there and the checksum matches. The host sends every piece not
// yet acknowledged again every kXferResendMs until all are acknowledged or kXferLimitMs passed (the END summary has no
// time limit: it goes until the guest acknowledges or refuses it, or its seat is gone).
// A third type carries a late joiner's mission state (src/join_run.h): keyed by the level and the start id it was taken
// in, at most kMaxBaseline bytes, acknowledged complete only once the joiner checked every record against its own
// mission (else it fails with XR_REFUSED).
enum XferType : uint8_t { XFER_SUMMARY = 1, XFER_REPORT = 2, XFER_BASELINE = 3 };
constexpr uint16_t kChunk = 1024;
constexpr uint32_t kMaxSummary = 4096;
constexpr uint32_t kMaxReport = 262144;
constexpr uint32_t kMaxBaseline = 4u << 20;
constexpr size_t kXferOpenBytes = 24;
constexpr size_t kXferPartHead = 12;
constexpr size_t kXferAckBytes = 20;
constexpr size_t kXferDetailMax = 200;   // a refusal's reason after the acknowledgement
inline uint32_t XferMax(uint8_t type)
{
    return type == XFER_SUMMARY ? kMaxSummary : type == XFER_REPORT ? kMaxReport : type == XFER_BASELINE ? kMaxBaseline : 0;
}

struct XferOpen
{
    uint32_t id = 0, level = 0, mission = 0, total = 0;
    uint16_t chunk = kChunk;
    uint8_t type = 0;
    uint32_t sum = 0;
    uint32_t Chunks() const { return chunk ? (total + chunk - 1) / chunk : 0; }
};
inline void EncodeOpen(const XferOpen &o, uint8_t *b)
{
    PutU32(b, o.id);
    PutU32(b + 4, o.level);
    PutU32(b + 8, o.mission);
    PutU32(b + 12, o.total);
    PutU16(b + 16, o.chunk);
    b[18] = o.type;
    b[19] = 0;
    PutU32(b + 20, o.sum);
}
inline bool DecodeOpen(const uint8_t *b, size_t n, XferOpen *o)
{
    if ( n != kXferOpenBytes || b[19] )
        return false;
    o->id = GetU32(b);
    o->level = GetU32(b + 4);
    o->mission = GetU32(b + 8);
    o->total = GetU32(b + 12);
    o->chunk = GetU16(b + 16);
    o->type = b[18];
    o->sum = GetU32(b + 20);
    // (a joiner's mission state comes in 1 KiB pieces only: its piece count stays within what is checked)
    return o->id != 0 && o->chunk >= 1 && o->chunk <= kChunk && o->total >= 1 && o->total <= XferMax(o->type) &&
           (o->type != XFER_BASELINE || o->chunk == kChunk);
}
inline size_t EncodePart(uint32_t id, uint32_t offset, const uint8_t *data, uint16_t n, uint8_t *b)
{
    PutU32(b, id);
    PutU32(b + 4, offset);
    PutU16(b + 8, n);
    b[10] = b[11] = 0;
    memcpy(b + kXferPartHead, data, n);
    return kXferPartHead + n;
}
enum XferResult
{
    XR_OK = 0,            // taken (a new piece, or the stream opened)
    XR_DUPLICATE,         // the same piece or OPEN again: nothing changes (answered again)
    XR_COMPLETE,          // this piece completed the stream and the checksum matches
    XR_UNKNOWN_STREAM,    // a piece of a stream that is not open here (an OPEN not yet arrived): dropped, sent again later
    XR_BAD_RANGE,         // offset not at a chunk boundary, past the end, or a length that is not the chunk's
    XR_CONFLICT,          // a repeat that differs: the stream fails
    XR_TOO_BIG,           // OPEN over the type's maximum (or a malformed OPEN)
    XR_WRONG_MISSION,     // OPEN for another level or mission number
    XR_CHECKSUM,          // every chunk is there but the checksum does not match: the stream fails
    XR_FAILED,            // the stream already failed: nothing is taken
    XR_REFUSED            // whole and checksummed, but its content was refused by the receiver's own checks
};
inline const char *XferWhy(int r)
{
    static const char *n[] = {"ok", "repeat", "complete", "unknown stream", "bad range", "conflicting repeat", "too big",
                              "wrong mission", "checksum", "failed", "content refused"};
    return r >= 0 && r <= XR_REFUSED ? n[r] : "?";
}

struct XferAck
{
    uint32_t id = 0;
    uint8_t status = 0;        // 0 receiving, 1 complete, 2 failed
    uint8_t reason = 0;
    uint32_t contiguous = 0;   // chunks 0..contiguous-1 are all here
    uint64_t bitmap = 0;       // bit i: chunk contiguous + 1 + i is here (chunk `contiguous` itself is missing)
    std::string detail;        // a refused stream (status 2, XR_REFUSED): why the receiver's checks refused it
};
inline void EncodeAck(const XferAck &a, uint8_t *b)
{
    PutU32(b, a.id);
    b[4] = a.status;
    b[5] = a.reason;
    b[6] = b[7] = 0;
    PutU32(b + 8, a.contiguous);
    PutU32(b + 12, (uint32_t)a.bitmap);
    PutU32(b + 16, (uint32_t)(a.bitmap >> 32));
}
// the acknowledgement with what follows it: a refused stream's answer carries its reason (printable, at most
// kXferDetailMax bytes), in the answer itself, also each time it is sent again
inline std::vector<uint8_t> EncodeAckWhole(const XferAck &a)
{
    std::vector<uint8_t> v(kXferAckBytes);
    EncodeAck(a, v.data());
    if ( a.status == 2 && a.reason == XR_REFUSED )
        for ( size_t i = 0; i < a.detail.size() && i < kXferDetailMax; i++ )
            v.push_back(a.detail[i] >= 32 && a.detail[i] < 127 ? (uint8_t)a.detail[i] : (uint8_t)'?');
    return v;
}
inline bool DecodeAck(const uint8_t *b, size_t n, XferAck *a)
{
    if ( n < kXferAckBytes || n > kXferAckBytes + kXferDetailMax || b[4] > 2 || b[6] || b[7] )
        return false;
    if ( n > kXferAckBytes && !(b[4] == 2 && b[5] == XR_REFUSED) )
        return false;   // only a refusal carries a reason
    a->detail.clear();
    for ( size_t i = kXferAckBytes; i < n; i++ )
        a->detail.push_back(b[i] >= 32 && b[i] < 127 ? (char)b[i] : '?');
    a->id = GetU32(b);
    a->status = b[4];
    a->reason = b[5];
    a->contiguous = GetU32(b + 8);
    a->bitmap = (uint64_t)GetU32(b + 12) | ((uint64_t)GetU32(b + 16) << 32);
    return a->id != 0;
}


struct XferIn
{
    bool open = false, done = false, failed = false;
    XferOpen o;
    std::vector<uint8_t> buf;
    std::vector<uint8_t> have;
    uint32_t haveCount = 0;
    uint8_t reason = 0;
    std::string refuseWhy;   // Refuse: why (it goes with every failed answer)

    void Clear() { *this = XferIn(); }
    // the receiver refused what arrived whole (its content): the stream fails with that reason
    void Refuse(const std::string &why = std::string()) { failed = true; done = false; reason = XR_REFUSED; refuseWhy = why.substr(0, kXferDetailMax); }
    // `level`, `mission`: what this machine expects (the mission whose end it took)
    int Open(const XferOpen &n, uint32_t level, uint32_t mission)
    {
        if ( n.id == 0 || n.chunk < 1 || n.chunk > kChunk || n.total < 1 || n.total > XferMax(n.type) ||
             (n.type == XFER_BASELINE && n.chunk != kChunk) )
            return XR_TOO_BIG;
        if ( n.level != level || n.mission != mission || level == 0 )
            return XR_WRONG_MISSION;
        if ( open && o.id == n.id )
        {
            if ( o.total != n.total || o.chunk != n.chunk || o.sum != n.sum || o.type != n.type || o.level != n.level ||
                 o.mission != n.mission )
            {
                failed = true;
                reason = XR_CONFLICT;
                return XR_CONFLICT;
            }
            return XR_DUPLICATE;
        }
        Clear();
        open = true;
        o = n;
        buf.assign(n.total, 0);
        have.assign(n.Chunks(), 0);
        return XR_OK;
    }
    int Part(uint32_t id, uint32_t offset, const uint8_t *data, size_t n)
    {
        if ( !open || id != o.id )
            return XR_UNKNOWN_STREAM;
        if ( failed )
            return XR_FAILED;
        if ( offset % o.chunk != 0 || offset >= o.total )
            return XR_BAD_RANGE;
        const uint32_t idx = offset / o.chunk;
        const uint32_t want = (uint32_t)std::min<uint64_t>(o.chunk, (uint64_t)o.total - offset);
        if ( n != want )
            return XR_BAD_RANGE;
        if ( have[idx] )
        {
            if ( memcmp(buf.data() + offset, data, n) != 0 )
            {
                failed = true;
                reason = XR_CONFLICT;
                return XR_CONFLICT;
            }
            return XR_DUPLICATE;
        }
        memcpy(buf.data() + offset, data, n);
        have[idx] = 1;
        haveCount++;
        if ( haveCount == have.size() )
        {
            if ( Fnv(buf.data(), buf.size()) != o.sum )
            {
                failed = true;
                reason = XR_CHECKSUM;
                return XR_CHECKSUM;
            }
            done = true;
            return XR_COMPLETE;
        }
        return XR_OK;
    }
    XferAck Ack() const
    {
        XferAck a;
        a.id = o.id;
        a.status = failed ? 2 : done ? 1 : 0;
        a.reason = reason;
        if ( failed && reason == XR_REFUSED )
            a.detail = refuseWhy;
        uint32_t c = 0;
        while ( c < have.size() && have[c] )
            c++;
        a.contiguous = c;
        for ( uint32_t i = 0; i < 64 && c + 1 + i < have.size(); i++ )
            if ( have[c + 1 + i] )
                a.bitmap |= (uint64_t)1 << i;
        return a;
    }
};

struct XferOut
{
    XferOpen o;
    std::vector<uint8_t> data;
    std::vector<uint8_t> acked;      // per chunk
    uint32_t ackedCount = 0;
    bool openAcked = false;          // any acknowledgement of this stream arrived (the OPEN is there)
    bool done = false, failed = false, abandoned = false;
    uint32_t startWall = 0, lastSendWall = 0;
    uint32_t cursor = 0;             // the next chunk to look at (round robin)
    bool sentOnce = false;
    bool noLimit = false;            // the END summary: sent until acknowledged, refused or its seat is gone (no time limit)

    void Start(const XferOpen &n, const std::vector<uint8_t> &bytes, uint32_t nowWall)
    {
        o = n;
        data = bytes;
        acked.assign(o.Chunks(), 0);
        ackedCount = 0;
        openAcked = done = failed = abandoned = sentOnce = false;
        startWall = nowWall;
        lastSendWall = 0;
        cursor = 0;
    }
    bool Active() const { return o.id != 0 && !done && !failed && !abandoned; }
    void TakeAck(const XferAck &a)
    {
        if ( a.id != o.id || !Active() )
            return;
        if ( a.status == 2 )
        {
            openAcked = true;
            failed = true;
            return;
        }
        const uint32_t n = (uint32_t)acked.size();
        // an answer that does not fit this stream (more pieces than it has, "complete" short of it or with pieces named
        // past it, a piece named past its end) is not believed: nothing of it is taken, not even that the OPEN arrived
        if ( !AckFits(a, n) )
            return;
        openAcked = true;
        for ( uint32_t i = 0; i < a.contiguous; i++ )
            Mark(i);
        for ( uint32_t i = 0; i < 64; i++ )
            if ( (a.bitmap >> i) & 1 )
                Mark(a.contiguous + 1 + i);
        // complete only when the receiver says so, with every piece counted (its checksum matched there)
        if ( a.status == 1 )
            done = true;
    }
    static bool AckFits(const XferAck &a, uint32_t n)
    {
        if ( a.status > 1 || a.contiguous > n || (a.status == 1 && (a.contiguous != n || a.bitmap)) )
            return false;
        for ( uint32_t i = 0; i < 64; i++ )
            if ( ((a.bitmap >> i) & 1) && (uint64_t)a.contiguous + 1 + i >= n )
                return false;
        return true;
    }
    void Mark(uint32_t i)
    {
        if ( !acked[i] )
        {
            acked[i] = 1;
            ackedCount++;
        }
    }
    // the pieces to send now (chunk indexes): all of them the first time, then those not acknowledged, at most `max`,
    // every kXferResendMs; also says whether the OPEN goes again (not acknowledged yet)
    std::vector<uint32_t> Due(uint32_t nowWall, uint32_t max, bool *openAgain)
    {
        std::vector<uint32_t> out;
        *openAgain = false;
        if ( !Active() )
            return out;
        if ( sentOnce && (uint32_t)(nowWall - lastSendWall) < kXferResendMs )
            return out;
        *openAgain = !openAcked;
        const uint32_t n = (uint32_t)acked.size();
        for ( uint32_t k = 0; k < n && out.size() < max; k++ )
        {
            const uint32_t i = (cursor + k) % n;
            if ( !acked[i] )
                out.push_back(i);
        }
        // every piece counted but the receiver's "complete" not here (that answer lost): the last piece again, so it
        // answers again (a repeat changes nothing there)
        if ( out.empty() && n && ackedCount == n && max )
            out.push_back(n - 1);
        else if ( !out.empty() )
            cursor = (out.back() + 1) % n;
        sentOnce = true;
        lastSendWall = nowWall;
        return out;
    }
    bool Expire(uint32_t nowWall)
    {
        if ( Active() && !noLimit && Deadline(nowWall, startWall ? startWall : 1, kXferLimitMs) )
            abandoned = true;
        return abandoned;
    }
};

// ---- the kinds' rules, registered with the control channel (src/coop_control.h Register) ----
// Phases as the receiver judges the sender: a guest receiving judges by its own phase, the host by the sender seat's
// state. The pause kinds belong to one mission (their mission field must be this mission's number).
inline std::vector<NetMsgCheck::ControlKind> Kinds()
{
    using namespace NetMsgCheck;
    std::vector<ControlKind> out;
    auto add = [&](uint8_t kind, size_t minB, size_t maxB, uint8_t phases, uint8_t dir, bool missionBound, const char *name) {
        ControlKind k;
        k.kind = kind;
        k.version = 1;
        k.minPayload = (uint16_t)minB;
        k.maxPayload = (uint16_t)maxB;
        k.phases = phases;
        k.direction = dir;
        k.missionBound = missionBound;
        k.name = name;
        out.push_back(k);
    };
    add(CK_RETURNED, kReturnedBytes, kReturnedBytes, PB_LOBBY | PB_ENDING, DIR_GUEST_TO_HOST, false, "returned");
    add(CK_RETURNED_ACK, kReturnedAckBytes, kReturnedAckBytes, PB_LOBBY, DIR_HOST_TO_GUEST, false, "returned answer");
    add(CK_XFER_OPEN, kXferOpenBytes, kXferOpenBytes, PB_ANY, DIR_HOST_TO_GUEST, false, "transfer open");
    add(CK_XFER_PART, kXferPartHead + 1, kXferPartHead + kChunk, PB_ANY, DIR_HOST_TO_GUEST, false, "transfer piece");
    add(CK_XFER_ACK, kXferAckBytes, kXferAckBytes + kXferDetailMax, PB_ANY | PB_ENDING, DIR_GUEST_TO_HOST, false, "transfer answer");
    add(CK_PAUSE_INTENT, kPauseIntentBytes, kPauseIntentBytes, PB_MISSION, DIR_GUEST_TO_HOST, true, "pause request");
    add(CK_PAUSE_STATE, kPauseStateBytes, kPauseStateBytes, PB_MISSION, DIR_HOST_TO_GUEST, true, "pause state");
    add(CK_PAUSE_ACK, kPauseAckBytes, kPauseAckBytes, PB_MISSION, DIR_GUEST_TO_HOST, true, "pause answer");
    return out;
}

// ---- the return to the lobby (restart and the debriefing) ----
inline void EncodeReturned(uint8_t *b, uint32_t endSerial, uint32_t transition)
{
    PutU32(b, endSerial);
    PutU32(b + 4, transition);
}

} // namespace CoopFlow

#endif
