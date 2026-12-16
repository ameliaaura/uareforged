// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the session kept
// between missions, the pause that holds the game while the network keeps running, the restart from the in-mission
// menu, the history sent in pieces after the end. See src/coop_flow.h for what is done differently and why.
#include "coop_flow_net.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "coop_chat.h"
#include "coop_control.h"
#include "coop_flow.h"
#include "coop_report_net.h"
#include "join_run_net.h"
#include "coop_save_net.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "log.h"
#include "net_shared.h"
#include "shared_play.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "windp.h"

bool yw_NetRefusalText(NC_STACK_windp *dp, std::string *l1, std::string *l2);   // src/yw_func2.cpp
#include "font.h"
#include "ypabact.h"

extern bool SPEED_DOWN_NET;   // yw_net.cpp
#if defined(UA_TEST_HOOKS) && !defined(__ANDROID__)
bool yw_TestClickMenuRow(NC_STACK_ypaworld *yw, int id);   // src/yw_game_ui.cpp (not on Android)
#endif

namespace CoopFlowNet
{
namespace
{
using namespace CoopFlow;

bool s_registered = false;
// Borrowed on the game thread from BEGIN until MissionStopped or SessionEnd.
NC_STACK_ypaworld *s_missionWorld = nullptr;
HeadsetPresence s_presence;   // this computer's headset (the Quest app's activity), see HeadsetActive
bool s_seatAway[NetSeats::kSeats] = {false};   // each seat's last headset notice in this mission: away

// ---- pause ----
PauseHost s_pauseHost;
PauseGuest s_pauseGuest;
uint32_t s_pauseAcked[NetSeats::kSeats] = {0};   // the host: the revision each seat acknowledged
uint32_t s_pauseSent[NetSeats::kSeats] = {0};    // ... and when it was last sent to it
uint32_t s_heldSinceWall = 0;                    // this machine: when the hold began (for the log)
uint32_t s_pauseAnswer[NetSeats::kSeats] = {0};  // the host: each seat's last pause request id (its replies echo it)

// ---- the end ----
enum Transition { TR_NONE = 0, TR_RESTART = 1, TR_RETURN = 2 };
Transition s_transition = TR_NONE;   // the host's menu asked for this
uint8_t s_result = 0;                // the last mission end here (EndResult)
uint32_t s_restartLevel = 0;
bool s_kept = false;                 // the session was kept at the last end
uint32_t s_endLevel = 0, s_endMission = 0;   // the mission whose end this machine took / sent (the report's key)
uint32_t s_endSerial = 0;
// the host: the bindings of the seats that were in the ended mission, and which of them are back in their lobby
NetSeats::Binding s_endBinding[NetSeats::kSeats];
bool s_returned[NetSeats::kSeats] = {false};
// the host: seats whose END answer is still awaited (the same END is sent again from the lobby), since when
bool s_endWait[NetSeats::kSeats] = {false};
uint32_t s_endWaitStart = 0, s_endResendWall = 0;
// a guest: back in its lobby, telling the host until it answers
bool s_returnPending = false;
uint32_t s_returnSentWall = 0, s_returnStartWall = 0;

// ---- the shared report's transfers ----
struct SeatXfer
{
    NetSeats::Binding b;
    XferOut sum, rep;
    XferOut base;                    // a late joiner's mission state (src/join_run_net.h)
    NetSeats::Binding baseB;         // ... and the binding it is for
};
SeatXfer s_out[NetSeats::kSeats];
bool s_repGo = false;                // the host: the END is out, the full reports may go
XferIn s_in[3];                      // a guest: [0] the summary, [1] the full report, [2] a late joiner's mission state
uint32_t s_ackSentWall[3] = {0, 0, 0};
const char *const kSlotName[3] = {"summary", "report", "mission state"};
int SlotOf(uint8_t type) { return type == XFER_SUMMARY ? 0 : type == XFER_BASELINE ? 2 : 1; }

#ifdef UA_TEST_HOOKS
// ---- a guest's world messages at a hold's edges (test builds only: the hold's fingerprint after they are in, and each
//      message applied while held or between the resume and the next frame, with its source and stamp) ----
uint32_t s_holdApplied = 0, s_holdNewest = 0, s_holdLastWall = 0, s_holdHostTime = 0, s_resumeHostTime = 0;
bool s_holdSettled = false, s_resumePass = false;
int s_boundaryLogged = 0;
uint32_t HoldPrint(NC_STACK_ypaworld *yw, int *units);   // below, with NoteHold
#endif

// ---- the tally's roster (host) ----
struct Noted
{
    uint32_t participant = 0;
    std::string name;
    bool present = false;
};
Noted s_noted[NetSeats::kSeats];

uint32_t Now() { return SDL_GetTicks(); }

void Log(const std::string &s)
{
    printf("[FLOW] %s\n", s.c_str());
    fflush(stdout);
}

std::string SeatName(int seat)
{
    if ( !NetSeats::Valid(seat) )
        return "?";
    const std::string &n = g_netShared.table.slots[seat].name;
    return n.empty() ? fmt::sprintf("seat %d", seat + 1) : n;
}

bool MissionSeat(int seat)
{
    const NetSeats::Slot &s = g_netShared.table.slots[seat];
    return NetSeats::GuestSeat(seat) && s.state == NetSeats::MISSION && s.conn;
}

// ---- pause ----
void SendPauseTo(NC_STACK_ypaworld *yw, int seat)
{
    uint8_t b[kPauseStateBytes];
    EncodePauseFlags(b, s_pauseHost.rev, (uint32_t)yw->_timeStamp, s_pauseHost.Flags(), s_pauseHost.actor, s_pauseAnswer[seat]);
    CoopControl::SendToSeat(yw, seat, CK_PAUSE_STATE, b, sizeof(b), true);
    s_pauseSent[seat] = Now();
}

void HostPauseChanged(NC_STACK_ypaworld *yw)
{
    const uint32_t now = Now();
    const bool holding = s_pauseHost.Holding();
    Log(fmt::sprintf("host: pause revision %u: %s%s%s by %s (seat %d) at game time %u ms%s", s_pauseHost.rev,
                     holding ? "held" : "resumed", s_pauseHost.held ? " (a player's pause)" : "",
                     s_pauseHost.snap ? " (snapshot hold: a friend joins)" : "", SeatName(s_pauseHost.actor), (int)s_pauseHost.actor,
                     (uint32_t)yw->_timeStamp,
                     !holding && s_heldSinceWall ? fmt::sprintf(" (held %u ms of wall time)", now - s_heldSinceWall).c_str() : ""));
    if ( !holding )
        s_heldSinceWall = 0;
    else if ( !s_heldSinceWall )
        s_heldSinceWall = now;
    // the end of a pause: every gun driver's mount (a new number) and the drivers' view go first, guaranteed, so a
    // guest has them before it reports under the new revision (src/shared_play.h HostResumed); reports of the old
    // revision are dropped from here on (one pause boundary for every seat)
    if ( !holding )
        SharedPlay::HostResumed(yw);
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        if ( MissionSeat(s) )
            SendPauseTo(yw, s);
    yw->_netDriver->FlushBroadcastBuffer();   // the mission's own flush may not run before the hold
}

bool OnPauseIntent(const CoopControl::Inbound &in)
{
    uint32_t rev = 0, reqId = 0;
    bool manual = false;
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) || !s_missionWorld ||
         !DecodePauseIntent(in.msg.payload, in.msg.payloadBytes, &rev, &manual, &reqId) )
        return false;
    s_pauseAnswer[in.seat] = reqId;   // every reply to this seat now settles exactly this request
    const PauseVerdict v = s_pauseHost.Request((uint8_t)in.seat, rev, manual);
    if ( v == PAUSE_APPLIED )
        HostPauseChanged(in.yw);
    else
    {
        // stale or unchanged: this requester gets the state as it is (idempotent)
        Log(fmt::sprintf("host: a pause request from seat %d (%s against revision %u) is %s: answered with revision %u", in.seat,
                         manual ? "pause" : "resume", rev, v == PAUSE_STALE ? "stale" : "already so", s_pauseHost.rev));
        SendPauseTo(in.yw, in.seat);
    }
    return true;
}

bool OnPauseState(const CoopControl::Inbound &in)
{
    uint32_t rev = 0, answers = 0;
    uint8_t flags = 0;
    uint8_t actor = 0;
    if ( !g_netShared.Guest() || !s_missionWorld || !DecodePauseFlags(in.msg.payload, in.msg.payloadBytes, &rev, &flags, &actor, &answers) )
        return false;
    const bool wasHeld = s_pauseGuest.Holding();
    const uint32_t wasRev = s_pauseGuest.rev;
    if ( s_pauseGuest.TakeFlags(rev, flags, actor, answers) )
        Log(fmt::sprintf("guest: pause revision %u: %s%s%s by %s (seat %d) at game time %u ms (host %u ms)", rev, flags ? "held" : "resumed",
                         (flags & HOLD_MANUAL) ? " (a player's pause)" : "", (flags & HOLD_SNAPSHOT) ? " (snapshot hold: a friend joins)" : "",
                         SeatName(actor), (int)actor, (uint32_t)in.yw->_timeStamp, NetSeats::GetU32LE(in.msg.payload + 4)));
    if ( wasHeld != s_pauseGuest.Holding() )
    {
        s_heldSinceWall = s_pauseGuest.Holding() ? Now() : 0;
#ifdef UA_TEST_HOOKS
        if ( s_pauseGuest.Holding() )
            s_holdHostTime = NetSeats::GetU32LE(in.msg.payload + 4);   // the host's game time when its hold began
        else
        {
            s_resumeHostTime = NetSeats::GetU32LE(in.msg.payload + 4);
            s_resumePass = true;   // until the frame's own "resumed" print (NoteHold)
            s_boundaryLogged = 0;
            // the world as it is when the resume itself is applied: the host's first unit data after its resume can be
            // read in this same receive pass, before the frame's own "resumed" fingerprint (NoteHold) is taken
            int n = 0;
            const uint32_t h = HoldPrint(in.yw, &n);
            printf("[FLOW-TEST] world at the resume message: %d units, fingerprint %08x, game time %u ms\n", n, h,
                   (uint32_t)in.yw->_timeStamp);
            fflush(stdout);
        }
#endif
    }
    if ( wasRev != s_pauseGuest.rev && wasHeld != s_pauseGuest.Holding() )
        SharedPlay::GuestPauseBoundary(in.yw, !s_pauseGuest.Holding());   // held or resumed: queued shots go, reports wait
    if ( rev == 0 )
        return true;   // the unchanged answer before the first pause: nothing to acknowledge
    uint8_t a[kPauseAckBytes];
    PutU32(a, rev);
    CoopControl::SendToHost(in.yw, CK_PAUSE_ACK, a, sizeof(a), true);
    return true;
}

bool OnPauseAck(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    const uint32_t rev = GetU32(in.msg.payload);
    if ( rev == 0 || RevNewer(rev, s_pauseHost.rev) )
        return false;   // a revision this host never made
    if ( RevNewer(rev, s_pauseAcked[in.seat]) )
        s_pauseAcked[in.seat] = rev;
    return true;
}

// ---- returns ----
bool OnReturned(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    const uint32_t serial = GetU32(in.msg.payload);
    if ( serial == 0 || serial != s_endSerial )
        return false;   // another mission end's return
    if ( in.binding == s_endBinding[in.seat] && !s_returned[in.seat] )
    {
        s_returned[in.seat] = true;
        Log(fmt::sprintf("host: %s (seat %d) is back in its lobby after the end %08x", SeatName(in.seat), in.seat, serial));
    }
    // a return to this end from the same binding proves the END was taken: its wait is settled as by the answer
    if ( in.binding == s_endBinding[in.seat] && s_endWait[in.seat] )
    {
        s_endWait[in.seat] = false;
        Log(fmt::sprintf("host: %s (seat %d) took the END %08x (its return came first)", SeatName(in.seat), in.seat, serial));
    }
    uint8_t a[kReturnedAckBytes];
    PutU32(a, serial);
    CoopControl::SendToSeat(in.yw, in.seat, CK_RETURNED_ACK, a, sizeof(a), true);
    // the lobby's mission and its revision again for this seat: a selection the host made while this guest was still
    // in its debriefing was not taken there (a guest takes a selection only in its lobby)
    const int level = in.yw->_GameShell->netLevelID;
    if ( level > 0 && level < 256 && g_netShared.selectionRev )
    {
        uint8_t sel[8];
        PutU32(sel, (uint32_t)level);
        PutU32(sel + 4, g_netShared.selectionRev);
        CoopControl::SendToSeat(in.yw, in.seat, CoopControl::CK_SELECTION, sel, sizeof(sel), true);
    }
    return true;
}

bool OnReturnedAck(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() )
        return false;
    if ( GetU32(in.msg.payload) != s_endSerial || s_endSerial == 0 )
        return false;
    if ( s_returnPending )
        Log(fmt::sprintf("guest: the host has this computer's return (end %08x)", s_endSerial));
    s_returnPending = false;
    return true;
}

// the host: the END again to every seat of the ended mission that has not answered it (from the lobby too). The release
// of a seat still silent after kEndLimitMs (longer on a slow link: EndLimitFor) is decided after the frame's messages are read (HostEndReleases), so an
// answer that arrived in time is never lost to the deadline; the seats that answered never wait for it
void HostEndResends(NC_STACK_ypaworld *yw)
{
    const uint32_t now = Now();
    bool due = now - s_endResendWall >= kResendMs;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        if ( !s_endWait[s] )
            continue;
        if ( g_netShared.table.SeatOfBinding(s_endBinding[s]) != s )
        {
            s_endWait[s] = false;   // that player is gone
            continue;
        }
        if ( due && !Deadline(now, s_endWaitStart, EndLimitFor(CoopControl::RoundTrip(s))) )
            yw_NetSharedResendEnd(yw, s_endBinding[s]);
    }
    if ( due )
        s_endResendWall = now;
}

void HostEndReleases(NC_STACK_ypaworld *yw)
{
    const uint32_t now = Now();
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        const uint32_t limit = EndLimitFor(CoopControl::RoundTrip(s));
        if ( !s_endWait[s] || g_netShared.table.SeatOfBinding(s_endBinding[s]) != s || !Deadline(now, s_endWaitStart, limit) )
            continue;
        s_endWait[s] = false;
        Log(fmt::sprintf("host: %s (seat %d) never answered the END %08x in %u s", SeatName(s), s, s_endSerial, limit / 1000));
        ReleaseSeat(yw, s, REL_NO_END);
    }
}

// ---- transfers ----
uint32_t StreamId(int seat, uint8_t type)
{
    uint32_t id = (Now() * 2654435761u) ^ ((uint32_t)seat << 28) ^ ((uint32_t)type << 24) ^ s_endSerial;
    return id ? id : 1;
}

void SendOpen(NC_STACK_ypaworld *yw, int seat, const XferOpen &o)
{
    uint8_t b[kXferOpenBytes];
    EncodeOpen(o, b);
    CoopControl::SendToSeat(yw, seat, CK_XFER_OPEN, b, sizeof(b), true);
}

void SendParts(NC_STACK_ypaworld *yw, int seat, XferOut &x, uint32_t perTick = kXferPartsPerTick)
{
    bool openAgain = false;
    const std::vector<uint32_t> due = x.Due(Now(), perTick, &openAgain);
    if ( openAgain )
        SendOpen(yw, seat, x.o);
    uint8_t b[kXferPartHead + kChunk];
    for ( uint32_t idx : due )
    {
        const uint32_t off = idx * x.o.chunk;
        const uint16_t n = (uint16_t)std::min<uint32_t>(x.o.chunk, x.o.total - off);
        const size_t len = EncodePart(x.o.id, off, x.data.data() + off, n, b);
        CoopControl::SendToSeat(yw, seat, CK_XFER_PART, b, (uint16_t)len, true);
    }
}

void HostTransfers(NC_STACK_ypaworld *yw)
{
    const uint32_t now = Now();
    bool any = false;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        SeatXfer &x = s_out[s];
        if ( !x.b.Valid() && !x.base.Active() )
            continue;
        if ( x.base.Active() )
        {
            if ( g_netShared.table.SeatOfBinding(x.baseB) != s )
                x.base = XferOut();   // that joiner is gone
            else
            {
                SendParts(yw, s, x.base, JoinRun::kPartsPerTick);
                any = true;
            }
        }
        if ( g_netShared.table.SeatOfBinding(x.b) != s )
        {
            const XferOut base = x.base;
            const NetSeats::Binding baseB = x.baseB;
            x = SeatXfer();   // that player is gone: nothing more for this seat
            x.base = base;
            x.baseB = baseB;
            continue;
        }
        for ( XferOut *o : {&x.sum, &x.rep} )
        {
            if ( !o->Active() )
                continue;
            if ( o == &x.rep && !s_repGo )
                continue;
            if ( o == &x.sum && o->o.mission != g_netShared.startId && s_missionWorld && MissionSeat(s) )
            {
                // that guest plays the next start now: it left the debriefing the summary was for
                Log(fmt::sprintf("host: the summary of %08x for %s (seat %d) ends: it plays the next start", o->o.mission, SeatName(s), s));
                *o = XferOut();
                continue;
            }
            if ( o->Expire(now) )
            {
                Log(fmt::sprintf("host: the %s for %s (seat %d) given up after %u s (%u of %u pieces acknowledged)",
                                 o->o.type == XFER_SUMMARY ? "summary" : "report", SeatName(s), s, kXferLimitMs / 1000,
                                 o->ackedCount, (uint32_t)o->acked.size()));
                continue;
            }
            SendParts(yw, s, *o);
            any = true;
        }
    }
    if ( any )
        yw->_netDriver->FlushBroadcastBuffer();
}

void SendXferAck(NC_STACK_ypaworld *yw, int slot)
{
    const std::vector<uint8_t> b = EncodeAckWhole(s_in[slot].Ack());   // (a refusal's reason with it)
    CoopControl::SendToHost(yw, CK_XFER_ACK, b.data(), (uint16_t)b.size(), true);
    s_ackSentWall[slot] = Now();
}

void GuestStage(NC_STACK_ypaworld *yw, int slot)
{
    XferIn &x = s_in[slot];
    const uint32_t fnv = Fnv(x.buf.data(), x.buf.size());
    if ( slot == 2 )
    {
        const bool ok = JoinRunNet::GuestStage(yw, x.buf.data(), x.buf.size(), x.o.level, x.o.mission);
        Log(fmt::sprintf("guest: the mission state arrived whole: %u bytes, fnv %08x, level %u, start %08x; staged: %s",
                         (uint32_t)x.buf.size(), fnv, x.o.level, x.o.mission, ok ? "yes" : "refused"));
        if ( !ok )
            x.Refuse(JoinRunNet::GuestRefused());   // its reason goes to the host with the failed answer
        return;
    }
    const int e = slot == 0 ? CoopReportNet::StageSummaryOnGuest(x.buf.data(), x.buf.size(), x.o.level, x.o.mission)
                            : CoopReportNet::DecodeOnGuest(x.buf.data(), x.buf.size(), x.o.level, x.o.mission);
    Log(fmt::sprintf("guest: the shared %s arrived whole: %u bytes, fnv %08x, level %u, mission %08x; staged: %s", slot == 0 ? "summary" : "report",
                     (uint32_t)x.buf.size(), fnv, x.o.level, x.o.mission, e == 0 ? "yes" : fmt::sprintf("refused (%d)", e).c_str()));
}

// a late joiner's mission state belongs to the start this computer loaded (and has not entered yet)
bool ExpectedBaselineKey(NC_STACK_ypaworld *yw, uint32_t *level, uint32_t *mission)
{
    if ( g_netShared.Guest() && g_netShared.loaded && g_netShared.startId && !yw->_isNetGameStarted )
    {
        *level = (uint32_t)g_netShared.level;
        *mission = g_netShared.startId;
        return true;
    }
    *level = *mission = 0;
    return false;
}

bool ExpectedKey(uint32_t *level, uint32_t *mission)
{
    if ( s_endLevel )
    {
        *level = s_endLevel;
        *mission = s_endMission;
        return true;
    }
    if ( g_netShared.loaded && SharedPlay::MissionNumber() )
    {
        *level = (uint32_t)g_netShared.level;
        *mission = SharedPlay::MissionNumber();
        return true;
    }
    *level = *mission = 0;
    return false;
}

bool OnXferOpen(const CoopControl::Inbound &in)
{
    XferOpen o;
    if ( !g_netShared.Guest() || !DecodeOpen(in.msg.payload, in.msg.payloadBytes, &o) )
        return false;
    const int slot = SlotOf(o.type);
    uint32_t level = 0, mission = 0;
    if ( slot == 2 )
        ExpectedBaselineKey(in.yw, &level, &mission);
    else
        ExpectedKey(&level, &mission);
    const int r = s_in[slot].Open(o, level, mission);
    if ( r == XR_OK && slot == 2 )
        JoinRunNet::GuestNoteReceiving(true);
    if ( r == XR_OK )
        Log(fmt::sprintf("guest: the host opens the shared %s: %u bytes in %u pieces (stream %08x)", kSlotName[slot],
                         o.total, o.Chunks(), o.id));
    else if ( r == XR_WRONG_MISSION && !CoopFlow::StartNewer(g_netShared.startId, o.mission) )
    {
        // not (yet) the mission this computer knows: no answer; the host sends the OPEN again until it is acknowledged,
        // and a copy that arrives once the key is known is taken
        Log(fmt::sprintf("guest: a shared %s transfer for level %u mission %08x waits (expected %u / %08x)", kSlotName[slot],
                         o.level, o.mission, level, mission));
        return true;
    }
    else if ( r != XR_DUPLICATE )
    {
        Log(fmt::sprintf("guest: a shared %s transfer refused: %s (level %u mission %08x, expected %u / %08x)", kSlotName[slot],
                         XferWhy(r), o.level, o.mission, level, mission));
        // the host learns it gave up on this one: a failed acknowledgement for that stream
        XferAck a;
        a.id = o.id;
        a.status = 2;
        a.reason = (uint8_t)r;
        uint8_t b[kXferAckBytes];
        EncodeAck(a, b);
        CoopControl::SendToHost(in.yw, CK_XFER_ACK, b, sizeof(b), true);
        return true;
    }
    SendXferAck(in.yw, slot);
    return true;
}

bool OnXferPart(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.msg.payloadBytes <= kXferPartHead || in.msg.payload[10] || in.msg.payload[11] )
        return false;
    const uint32_t id = GetU32(in.msg.payload);
    const uint32_t off = GetU32(in.msg.payload + 4);
    const uint16_t n = GetU16(in.msg.payload + 8);
    if ( (size_t)n + kXferPartHead != in.msg.payloadBytes )
        return false;
    for ( int slot = 0; slot < 3; slot++ )
    {
        XferIn &x = s_in[slot];
        if ( !x.open || x.o.id != id )
            continue;
        const int r = x.Part(id, off, in.msg.payload + kXferPartHead, n);
        if ( r == XR_COMPLETE )
        {
            GuestStage(in.yw, slot);
            SendXferAck(in.yw, slot);
        }
        else if ( r == XR_CONFLICT || r == XR_CHECKSUM )
        {
            Log(fmt::sprintf("guest: the shared %s failed: %s", kSlotName[slot], XferWhy(r)));
            SendXferAck(in.yw, slot);
        }
        else if ( r == XR_DUPLICATE && x.done )
            SendXferAck(in.yw, slot);   // the host did not hear the completion: told again
        else if ( r == XR_FAILED )
            SendXferAck(in.yw, slot);   // the host did not hear the failure: told again
        else if ( Now() - s_ackSentWall[slot] >= 100 )
            SendXferAck(in.yw, slot);
        return r != XR_BAD_RANGE;
    }
    return true;   // a piece of a stream not open here (its OPEN not arrived yet): dropped, the host sends it again
}

// An answer counts as hearing from its seat only when it answers a stream of that binding still running here; an
// answer to a stream that ended or was given up (a late or repeated one) is taken without that credit.
bool OnXferAck(const CoopControl::Inbound &in)
{
    XferAck a;
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) || !DecodeAck(in.msg.payload, in.msg.payloadBytes, &a) )
        return false;
    SeatXfer &x = s_out[in.seat];
    if ( x.baseB == in.binding && x.base.o.id == a.id )
    {
        const bool active = x.base.Active();
        const bool was = x.base.done || x.base.failed;
        x.base.TakeAck(a);
        if ( !was && (x.base.done || x.base.failed) )
        {
            Log(fmt::sprintf("host: %s (seat %d) %s the mission state (%u bytes%s%s)", SeatName(in.seat), in.seat,
                             x.base.done ? "staged" : "refused", x.base.o.total,
                             x.base.failed ? fmt::sprintf(", %s", XferWhy(a.reason)).c_str() : "",
                             a.detail.empty() ? "" : fmt::sprintf(": %s", a.detail).c_str()));
            JoinRunNet::HostBaselineAnswer(in.yw, in.seat, in.binding, x.base.done, a.reason, a.detail);
        }
        return active;
    }
    if ( !(x.b == in.binding) )
        return false;
    bool active = false;
    for ( XferOut *o : {&x.sum, &x.rep} )
    {
        if ( o->o.id != a.id )
            continue;
        active = active || o->Active();
        const bool was = o->done || o->failed;
        o->TakeAck(a);
        if ( !was && o->done )
            Log(fmt::sprintf("host: %s (seat %d) has the whole shared %s (%u bytes)", SeatName(in.seat), in.seat,
                             o->o.type == XFER_SUMMARY ? "summary" : "report", o->o.total));
        else if ( !was && o->failed )
            Log(fmt::sprintf("host: %s (seat %d) refused the shared %s (%s)", SeatName(in.seat), in.seat,
                             o->o.type == XFER_SUMMARY ? "summary" : "report", XferWhy(a.reason)));
    }
    return active;
}

// ---- the tally's roster ----
void NoteRoster(bool all)
{
    for ( int s = 0; s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[s];
        Noted n;
        n.present = s == NetSeats::kHostSeat ? sl.Bound() : sl.Counted();   // (a friend still joining: once it is in)
        n.participant = n.present ? sl.participant : 0;
        n.name = n.present ? sl.name : std::string();
        Noted &was = s_noted[s];
        if ( was.present && (!n.present || was.participant != n.participant) )
        {
            CoopReportNet::NoteParticipant(s, was.participant, was.name, false);
            Log(fmt::sprintf("host: the tally's roster: participant %u (%s) left seat %d", was.participant, was.name, s));
        }
        if ( n.present && (all || !was.present || was.participant != n.participant || was.name != n.name) )
        {
            CoopReportNet::NoteParticipant(s, n.participant, n.name, true);
            if ( !was.present || was.participant != n.participant || was.name != n.name )
                Log(fmt::sprintf("host: the tally's roster: participant %u (%s) in seat %d", n.participant, n.name, s));
        }
        was = n;
    }
}

#ifdef UA_TEST_HOOKS
// UA_TEST_FLOW=<step>[,<step>...] in a shared mission: <step> = [m<k>@]<seconds>:<action>, the seconds counted on the wall
// clock from the mission's start here (a held game clock does not stop it), m<k> only in the k-th shared mission of this
// run (else in every one). Actions: pause, resume (this player's pause action when it would change the state), restart,
// return (the host's menu rows), exit (Exit Mission as the menu does), vanish (the game stops at once: a dropped player).
struct TestStep { int mission = 0; uint32_t at = 0; std::string action; bool done = false; };
std::vector<TestStep> s_test;
bool s_testParsed = false;
uint32_t s_missionStartWall = 0;
int s_missionCount = 0;

void TestParse()
{
    if ( s_testParsed )
        return;
    s_testParsed = true;
    const char *v = getenv("UA_TEST_FLOW");
    if ( !v )
        return;
    std::string all = std::string(v) + ",", item;
    for ( char c : all )
    {
        if ( c != ',' )
        {
            item += c;
            continue;
        }
        TestStep t;
        size_t at = 0;
        if ( !item.empty() && item[0] == 'm' && item.find('@') != std::string::npos )
        {
            t.mission = atoi(item.c_str() + 1);
            at = item.find('@') + 1;
        }
        const size_t colon = item.find(':', at);
        if ( colon != std::string::npos )
        {
            t.at = (uint32_t)atoi(item.c_str() + at) * 1000;
            t.action = item.substr(colon + 1);
            s_test.push_back(t);
        }
        item.clear();
    }
    printf("[FLOW-TEST] %d step(s)\n", (int)s_test.size());
}

void TestFrame(NC_STACK_ypaworld *yw)
{
    TestParse();
    if ( s_test.empty() || !s_missionWorld || !yw->_isNetGameStarted )
        return;
    const uint32_t t = Now() - s_missionStartWall;
    for ( TestStep &st : s_test )
    {
        if ( st.done || (st.mission && st.mission != s_missionCount) || t < st.at )
            continue;
        st.done = true;
        printf("[FLOW-TEST] mission %d at %u ms (game time %u ms): %s\n", s_missionCount, t, (uint32_t)yw->_timeStamp, st.action.c_str());
        fflush(stdout);
        const bool held = Held();
        if ( st.action == "pause" && !held )
            TogglePause(yw);
        else if ( st.action == "resume" && held )
            TogglePause(yw);
        else if ( st.action == "away" || st.action == "back" )
            HeadsetActive(st.action == "back");
        else if ( st.action == "restart" )
            HostRestart(yw);
        else if ( st.action == "return" )
            HostReturn(yw);
        else if ( st.action == "exit" )
        {
            // as the menu's Exit Mission (src/yw_game_ui.cpp): a shared host says it with its END alone
            const bool sharedHost = HostMayTransition(yw);
            yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
            if ( !sharedHost )
                yw->NetSendExitMsg(1);
        }
        else if ( st.action == "vanish" )
            std::_Exit(0);
        else if ( st.action == "sysquit" )
        {
            // the system asks the game to quit (the window closed): the game's own shutdown
            SDL_Event e;
            SDL_zero(e);
            e.type = SDL_QUIT;
            SDL_PushEvent(&e);
        }
        else if ( st.action.compare(0, 4, "key:") == 0 )
        {
            // a real key press through SDL's event queue (the Pause key, Esc, the arrows, Enter: the menu and the hotkey
            // take it as a player's)
            static const struct { const char *n; SDL_Keycode k; SDL_Scancode c; } keys[] = {
                {"pause", SDLK_PAUSE, SDL_SCANCODE_PAUSE}, {"esc", SDLK_ESCAPE, SDL_SCANCODE_ESCAPE}, {"up", SDLK_UP, SDL_SCANCODE_UP},
                {"down", SDLK_DOWN, SDL_SCANCODE_DOWN}, {"enter", SDLK_RETURN, SDL_SCANCODE_RETURN}};
            for ( const auto &k : keys )
                if ( st.action.substr(4) == k.n )
                {
                    SDL_Event e;
                    memset(&e, 0, sizeof(e));
                    e.type = SDL_KEYDOWN;
                    e.key.state = SDL_PRESSED;
                    e.key.keysym.sym = k.k;
                    e.key.keysym.scancode = k.c;
                    SDL_PushEvent(&e);
                    e.type = SDL_KEYUP;
                    e.key.state = SDL_RELEASED;
                    SDL_PushEvent(&e);
                }
        }
        else if ( st.action.compare(0, 4, "row:") == 0 )
        {
#if !defined(__ANDROID__)
            if ( !yw_TestClickMenuRow(yw, atoi(st.action.c_str() + 4)) )
                printf("[FLOW-TEST] the in-mission menu has no row %s open\n", st.action.c_str() + 4);
#else
            printf("[FLOW-TEST] menu row clicks are not built on Android\n");
#endif
        }
        else if ( st.action.compare(0, 5, "shot:") == 0 )
        {
            GFX::Engine.SaveScreenshot(st.action.substr(5));   // (into UA_SHOT_DIR, as the menu's screenshots)
        }
    }
}
#endif

std::string ResultName(uint8_t r)
{
    static const char *n[] = {"none", "won", "lost", "the host left", "ended by the host", "restart", "return to the lobby"};
    return r <= RES_RETURN ? n[r] : "?";
}
} // namespace

void NoteEndAck(int seat, const NetSeats::Binding &b, uint32_t serial)
{
    if ( !NetSeats::GuestSeat(seat) || serial != s_endSerial || !(b == s_endBinding[seat]) || !s_endWait[seat] )
        return;
    s_endWait[seat] = false;
    Log(fmt::sprintf("host: %s (seat %d) answered the END %08x after %u ms", SeatName(seat), seat, serial, Now() - s_endWaitStart));
}

void StartAccepted(NC_STACK_ypaworld *yw)
{
    CoopReportNet::Clear();   // the previous start's staged report, its key and replay buffers
    s_in[0].Clear();
    s_in[1].Clear();
    s_in[2].Clear();
    s_endLevel = s_endMission = 0;
    s_result = 0;
    (void)yw;
}

void RegisterKinds()
{
    if ( s_registered )
        return;
    s_registered = true;
    CoopControl::Registry();   // the foundation's kinds first
    for ( const NetMsgCheck::ControlKind &k : Kinds() )
    {
        CoopControl::Handler h = nullptr;
        switch ( k.kind )
        {
        case CK_RETURNED: h = OnReturned; break;
        case CK_RETURNED_ACK: h = OnReturnedAck; break;
        case CK_XFER_OPEN: h = OnXferOpen; break;
        case CK_XFER_PART: h = OnXferPart; break;
        case CK_XFER_ACK: h = OnXferAck; break;
        case CK_PAUSE_INTENT: h = OnPauseIntent; break;
        case CK_PAUSE_STATE: h = OnPauseState; break;
        case CK_PAUSE_ACK: h = OnPauseAck; break;
        default: break;
        }
        if ( !h || !CoopControl::Register(k, h) )
            Log(fmt::sprintf("the control kind %d (%s) could not be registered", (int)k.kind, k.name));
    }
}

void AfterReceive(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() || !yw->_netDriver || !g_netShared.Host() )
        return;
    HostEndReleases(yw);
}

static void TellPresence(NC_STACK_ypaworld *yw);   // (below, with the pause)

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() || !yw->_netDriver )
        return;
    RegisterKinds();
#ifdef UA_TEST_HOOKS
    TestFrame(yw);
#endif
    if ( s_missionWorld == yw )
        TellPresence(yw);
    CoopChat::NoticeFrame(yw);   // a guest's headset notice again until the host has shown it
    const uint32_t now = Now();
    if ( g_netShared.Host() )
    {
        NoteRoster(false);
        // the pause state again to every seat in the mission that has not acknowledged it
        if ( s_missionWorld && s_pauseHost.rev )
            for ( int s = 1; s < NetSeats::kSeats; s++ )
                if ( MissionSeat(s) && s_pauseAcked[s] != s_pauseHost.rev && now - s_pauseSent[s] >= kResendMs )
                    SendPauseTo(yw, s);
        HostTransfers(yw);
        HostEndResends(yw);
        return;
    }
    // a guest: its pause request again until answered
    if ( s_missionWorld && s_pauseGuest.IntentDue(now) )
    {
        uint8_t b[kPauseIntentBytes];
        EncodePauseIntent(b, s_pauseGuest.intentRev, s_pauseGuest.intentManual, s_pauseGuest.intentId);
        CoopControl::SendToHost(yw, CK_PAUSE_INTENT, b, sizeof(b), true);
        yw->_netDriver->FlushBroadcastBuffer();
        s_pauseGuest.intentSentWall = now;
    }
    // its return again until the host has it (bounded: a host that never answers is gone anyway)
    if ( s_returnPending && now - s_returnSentWall >= kResendMs )
    {
        if ( now - s_returnStartWall > 30000 )
            s_returnPending = false;
        else
        {
            uint8_t b[kReturnedBytes];
            EncodeReturned(b, s_endSerial, s_endSerial);
            CoopControl::SendToHost(yw, CK_RETURNED, b, sizeof(b), true);
            s_returnSentWall = now;
        }
    }
    // what arrived of the transfers, every 250 ms while one is incomplete
    for ( int slot = 0; slot < 3; slot++ )
        if ( s_in[slot].open && !s_in[slot].done && !s_in[slot].failed && now - s_ackSentWall[slot] >= 250 )
            SendXferAck(yw, slot);
}

uint32_t PauseRevision()
{
    if ( !s_missionWorld || !g_netShared.Active() )
        return 0;
    return g_netShared.Host() ? s_pauseHost.rev : s_pauseGuest.rev;
}

bool Held()
{
    if ( !s_missionWorld || !g_netShared.Active() )
        return false;
    return g_netShared.Host() ? s_pauseHost.Holding() : s_pauseGuest.Holding();
}

bool SnapshotHeld()
{
    if ( !s_missionWorld || !g_netShared.Active() )
        return false;
    return g_netShared.Host() ? s_pauseHost.snap : s_pauseGuest.snap;
}

// the hold of a resumed saved game (src/coop_save_net.h): the restored world stays still until its ready group entered;
// it shares the snapshot hold on the wire (bit 1), and a friend's join ending its own snapshot hold does not end it
bool s_resumeHold = false;
bool s_serveHold = false;

void SetSnapshotHold(NC_STACK_ypaworld *yw, bool on)
{
    if ( !g_netShared.Host() || !s_missionWorld )
        return;
    s_serveHold = on;
    if ( s_pauseHost.Snapshot(on || s_resumeHold) )
        HostPauseChanged(yw);
    if ( !on && !s_resumeHold )
        SharedPlay::HostSnapshotEnded(yw);   // drive requests held back during the hold, in their order
}

void SetResumeHold(NC_STACK_ypaworld *yw, bool on)
{
    if ( !g_netShared.Host() || !s_missionWorld || s_resumeHold == on )
        return;
    s_resumeHold = on;
    Log(fmt::sprintf("host: the resumed saved game is %s", on ? "held until its ready group entered" : "released: everyone of it entered (or "
                                                                                                    "was released with the reason)"));
    if ( s_pauseHost.Snapshot(on || s_serveHold) )
        HostPauseChanged(yw);
    if ( !on && !s_serveHold )
        SharedPlay::HostSnapshotEnded(yw);
}

bool ResumeHeld()
{
    return s_resumeHold;
}

void NoteRosterNow()
{
    NoteRoster(false);
}

void HostSendPauseTo(NC_STACK_ypaworld *yw, int seat)
{
    if ( !g_netShared.Host() || !s_missionWorld || !NetSeats::GuestSeat(seat) )
        return;
    SendPauseTo(yw, seat);
    yw->_netDriver->FlushBroadcastBuffer();
}

uint8_t HostEndResultPreview(uint8_t normal)
{
    return s_transition == TR_RESTART ? (uint8_t)RES_RESTART : s_transition == TR_RETURN ? (uint8_t)RES_RETURN : normal;
}

void PauseForBaseline(uint32_t *rev, uint8_t *flags, uint8_t *actor)
{
    *rev = s_pauseHost.rev;
    *flags = s_pauseHost.Flags();
    *actor = s_pauseHost.actor;
}

void GuestSeedPause(NC_STACK_ypaworld *yw, uint32_t rev, uint8_t flags, uint8_t actor)
{
    if ( !g_netShared.Guest() || !s_missionWorld || !rev )
        return;
    if ( s_pauseGuest.TakeFlags(rev, flags, actor, 0) )
    {
        Log(fmt::sprintf("guest: the pause as the host had it when this computer joined: revision %u%s%s", rev,
                         (flags & HOLD_MANUAL) ? ", a player's pause" : "", (flags & HOLD_SNAPSHOT) ? ", the snapshot hold" : ""));
        if ( s_pauseGuest.Holding() )
        {
            s_heldSinceWall = Now();
            SharedPlay::GuestPauseBoundary(yw, false);
        }
    }
}

bool HostStartBaseline(NC_STACK_ypaworld *yw, int seat, const std::vector<uint8_t> &bytes, uint32_t level, uint32_t start)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(seat) || bytes.empty() || bytes.size() > kMaxBaseline )
        return false;
    SeatXfer &x = s_out[seat];
    XferOpen o;
    o.id = StreamId(seat, XFER_BASELINE);
    o.level = level;
    o.mission = start;
    o.total = (uint32_t)bytes.size();
    o.chunk = kChunk;
    o.type = XFER_BASELINE;
    o.sum = Fnv(bytes.data(), bytes.size());
    x.base.Start(o, bytes, Now());
    x.base.noLimit = true;   // the join's own limit ends it (src/join_run.h kHoldLimitMs)
    x.baseB = g_netShared.table.BindingOf(seat);
    Log(fmt::sprintf("host: the mission state to %s (seat %d): %u bytes in %u pieces, fnv %08x (stream %08x)", SeatName(seat), seat,
                     o.total, o.Chunks(), o.sum, o.id));
    SendParts(yw, seat, x.base, JoinRun::kPartsPerTick);
    yw->_netDriver->FlushBroadcastBuffer();
    return true;
}

void HostStopBaseline(int seat)
{
    if ( NetSeats::GuestSeat(seat) )
    {
        s_out[seat].base = XferOut();
        s_out[seat].baseB = NetSeats::Binding();
    }
}

#ifdef UA_TEST_HOOKS
bool BoundaryWatched()
{
    return g_netShared.Guest() && (Held() || s_resumePass);
}

void NoteWorldApplied(uint32_t msgId, uint32_t hostTime, const std::string &source, uint32_t gameTime, bool changed)
{
    if ( !g_netShared.Guest() )
        return;
    const bool held = Held();
    if ( !held && !s_resumePass )
        return;
    if ( held && changed )
    {
        s_holdApplied++;
        if ( hostTime > s_holdNewest )
            s_holdNewest = hostTime;
        s_holdLastWall = Now();
    }
    // each one, with where it comes from: stamped before the host's hold began (still on its way when the hold came),
    // during it, or at or after the host's resume (the first data of the resumed world)
    if ( s_boundaryLogged++ < 24 )
    {
        const char *when = s_holdHostTime && hostTime < s_holdHostTime ? "sent before the host's hold"
                         : !held && s_resumeHostTime && hostTime >= s_resumeHostTime ? "sent at or after the host's resume"
                         : "sent while the host held";
        printf("[FLOW-TEST] boundary: message %u from %s stamped %u ms %s %s at game time %u ms (%s)\n", msgId, source.c_str(),
               hostTime, changed ? "applied" : "handled, changing nothing,",
               held ? "while held here" : "after the resume message, before the next frame", gameTime, when);
        fflush(stdout);
    }
}
#endif

bool InSharedMission()
{
    return s_missionWorld && g_netShared.Active();
}

bool PauseAvailable(NC_STACK_ypaworld *yw)
{
    return s_missionWorld && g_netShared.Active() && yw->_isNetGameStarted && yw->_levelInfo.State != TLevelInfo::STATE_ABORTED &&
           yw->_levelInfo.State != TLevelInfo::STATE_COMPLETED;
}

// the headset's state to the session when it may hear it: now, or at the first frame of the mission where the shared
// pause is possible (an event during the load or the briefing is kept until then)
static void TellPresence(NC_STACK_ypaworld *yw)
{
    if ( !yw || !yw->_netDriver )
        return;
    const int due = s_presence.Due(PauseAvailable(yw));
    if ( !due )
        return;
    const bool away = due > 0;
    Log(fmt::sprintf("this computer's headset: %s", away ? "away (the activity paused)" : "back"));
    if ( g_netShared.Host() && s_pauseHost.HeadsetAway(away) )
        HostPauseChanged(yw);
    // the notice to every player: a guest's is sent again until the host has shown it (the chat limit never loses it)
    CoopChat::PresenceNotice(yw, Locale::Text::Advanced(away ? Locale::ADV_VR_AWAY : Locale::ADV_VR_BACK));
}

void HeadsetActive(bool active)
{
    s_presence.Device(active, Now());   // kept whatever the session is doing (a mission loading, the briefing, the lobby)
    TellPresence(s_missionWorld);
}

void NotePresence(int seat, bool away)
{
    if ( seat < 0 || seat >= NetSeats::kSeats || s_seatAway[seat] == away )
        return;
    s_seatAway[seat] = away;
    Log(fmt::sprintf("seat %d's headset: %s", seat, away ? "away" : "back"));
}

bool SeatAway(int seat)
{
    return seat >= 0 && seat < NetSeats::kSeats && s_seatAway[seat];
}

int LostText(int seat)
{
    switch ( DropReason(s_presence.AwayRecently(Now()), SeatAway(seat)) )
    {
    case DROP_SELF_ASLEEP: return Locale::ADV_COOP_SELF_ASLEEP;
    case DROP_PEER_ASLEEP: return Locale::ADV_COOP_LOST_ASLEEP;
    default: return Locale::ADV_COOP_LOST;
    }
}

void TogglePause(NC_STACK_ypaworld *yw)
{
    if ( !PauseAvailable(yw) )
        return;
    if ( g_netShared.Host() )
    {
        const bool was = s_pauseHost.held;
        if ( s_pauseHost.Request(0, s_pauseHost.rev, !s_pauseHost.held) == PAUSE_APPLIED )
            HostPauseChanged(yw);
        (void)was;
        return;
    }
    const bool want = s_pauseGuest.intent ? !s_pauseGuest.intentManual : !s_pauseGuest.held;
    s_pauseGuest.Want(want, Now());
    Log(fmt::sprintf("guest: asks the host to %s (against revision %u)", want ? "pause" : "resume", s_pauseGuest.rev));
}

void DrawPause(NC_STACK_ypaworld *yw)
{
    if ( !Held() )
        return;
    const uint8_t actor = g_netShared.Host() ? s_pauseHost.actor : s_pauseGuest.actor;
    const bool manual = g_netShared.Host() ? s_pauseHost.held : s_pauseGuest.held;
    // the snapshot hold alone (a friend joins): its own line; a player's pause shows as before (and goes on after it)
    const std::string line1 = manual ? fmt::sprintf(Locale::Text::Advanced(Locale::ADV_FLOW_PAUSED_BY), SeatName(actor))
                                     : std::string(Locale::Text::Advanced(s_resumeHold ? Locale::ADV_SAVE_HOLD : Locale::ADV_JOIN_HOLD));
    // a guest while the host's headset is off: a resume is refused until the host is back, so no resume hint
    const bool hostAway = !g_netShared.Host() && s_seatAway[NetSeats::kHostSeat];
    const std::string line2 = !manual ? std::string()
                            : std::string(Locale::Text::Advanced(hostAway ? Locale::ADV_FLOW_HOST_AWAY : Locale::ADV_FLOW_RESUME_HINT));
    CmdStream c;
    c.reserve(512);
    FontUA::select_tileset(&c, 15);
    FontUA::set_xpos(&c, 0);
    FontUA::set_center_ypos(&c, -yw->_fontH);
    if ( (SDL_GetTicks() / 500) & 1 )
        FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &c, line1, yw->_screenSize.x);
    FontUA::set_xpos(&c, 0);
    FontUA::set_center_ypos(&c, yw->_fontH);
    FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &c, line2, yw->_screenSize.x);
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
}

void MissionStarted(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    RegisterKinds();
    s_resumeHold = s_serveHold = false;
    s_missionWorld = yw;
    s_presence.MissionStarted();   // a headset taken off during the load is told at the mission's first frame (Frame)
    for ( bool &a : s_seatAway )
        a = false;   // each seat tells its state again in this mission
#ifdef UA_TEST_HOOKS
    s_missionStartWall = Now();
    s_missionCount++;
#endif
    s_pauseHost.Reset();
    s_pauseGuest.Reset();
    for ( int s = 0; s < NetSeats::kSeats; s++ )
        s_pauseAcked[s] = s_pauseSent[s] = s_pauseAnswer[s] = 0;
    s_heldSinceWall = 0;
    s_transition = TR_NONE;
    s_result = 0;
    s_restartLevel = 0;
    s_kept = false;
    s_endLevel = s_endMission = 0;
    s_repGo = false;
    for ( SeatXfer &x : s_out )
    {
        // the last END's summary goes on to a seat that has not acknowledged it (a guest still in that debriefing);
        // the full report of that mission ends here
        SeatXfer keep;
        if ( x.sum.Active() )
        {
            keep.b = x.b;
            keep.sum = x.sum;
        }
        x = keep;
    }
    s_in[0].Clear();
    s_in[1].Clear();
    s_in[2].Clear();
    s_returnPending = false;
#ifdef UA_TEST_HOOKS
    s_holdApplied = s_holdNewest = s_holdLastWall = s_holdHostTime = s_resumeHostTime = 0;
    s_holdSettled = s_resumePass = false;
    s_boundaryLogged = 0;
#endif
    if ( g_netShared.Host() )
    {
        CoopReportNet::SetMission(SharedPlay::MissionNumber());
        NoteRoster(true);
        Log(fmt::sprintf("host: mission %08x began: the shared pause, the tally's roster is on (lease credit: src/shared_play.cpp CreditAdapterBind)", SharedPlay::MissionNumber()));
    }
    (void)yw;
}

#ifdef UA_TEST_HOOKS
namespace
{
// every unit's id, position (to a hundredth) and energy, in list order
uint32_t HoldPrint(NC_STACK_ypaworld *yw, int *units)
{
    uint32_t h = 2166136261u;
    int n = 0;
    auto mix = [&h](uint32_t v) { for ( int i = 0; i < 4; i++ ) h = (h ^ ((v >> (8 * i)) & 0xff)) * 16777619u; };
    for ( NC_STACK_ypabact *u : yw->_unitsList )
    {
        mix(u->_gid);
        mix((uint32_t)(int32_t)lround(u->_position.x * 100.0));
        mix((uint32_t)(int32_t)lround(u->_position.y * 100.0));
        mix((uint32_t)(int32_t)lround(u->_position.z * 100.0));
        mix((uint32_t)u->_energy);
        n++;
        for ( NC_STACK_ypabact *k : u->_kidList )
        {
            mix(k->_gid);
            mix((uint32_t)(int32_t)lround(k->_position.x * 100.0));
            mix((uint32_t)(int32_t)lround(k->_position.z * 100.0));
            mix((uint32_t)k->_energy);
            n++;
        }
    }
    *units = n;
    return h;
}

// UA_TEST_HOLD_DUMP=1: the same units sorted by id (an order-free fingerprint) and, with =2, one line per unit (id,
// position to a hundredth, energy): where two seats' held worlds differ
void HoldDump(NC_STACK_ypaworld *yw, const char *when)
{
    const char *v = getenv("UA_TEST_HOLD_DUMP");
    if ( !v )
        return;
    struct U { uint32_t id; int32_t x, y, z, e; };
    std::vector<U> all;
    for ( NC_STACK_ypabact *u : yw->_unitsList )
    {
        all.push_back({u->_gid, (int32_t)lround(u->_position.x * 100.0), (int32_t)lround(u->_position.y * 100.0),
                       (int32_t)lround(u->_position.z * 100.0), u->_energy});
        for ( NC_STACK_ypabact *k : u->_kidList )
            all.push_back({k->_gid, (int32_t)lround(k->_position.x * 100.0), 0, (int32_t)lround(k->_position.z * 100.0), k->_energy});
    }
    std::sort(all.begin(), all.end(), [](const U &a, const U &b) { return a.id < b.id; });
    uint32_t h = 2166136261u;
    auto mix = [&h](uint32_t x) { for ( int i = 0; i < 4; i++ ) h = (h ^ ((x >> (8 * i)) & 0xff)) * 16777619u; };
    for ( const U &u : all )
    {
        mix(u.id); mix((uint32_t)u.x); mix((uint32_t)u.y); mix((uint32_t)u.z); mix((uint32_t)u.e);
    }
    // ... and at the network's precision (positions as the unit messages carry them, src/net_pos.h: whole units / 2), without
    // the effects every computer makes for itself (owner 0: explosions, debris)
    uint32_t hn = 2166136261u;
    int nn = 0;
    auto mixn = [&hn](uint32_t x) { for ( int i = 0; i < 4; i++ ) hn = (hn ^ ((x >> (8 * i)) & 0xff)) * 16777619u; };
    for ( const U &u : all )
    {
        if ( (u.id >> 24) == 0 )
            continue;
        mixn(u.id); mixn((uint32_t)(u.x / 100 / 2)); mixn((uint32_t)(u.y / 100 / 2)); mixn((uint32_t)(u.z / 100 / 2)); mixn((uint32_t)u.e);
        nn++;
    }
    printf("[HOLD-DUMP] %s: %d units sorted by id, fingerprint %08x; at the network's precision without local effects: %d units, "
           "fingerprint %08x\n", when, (int)all.size(), h, nn, hn);
    if ( atoi(v) >= 2 )
        for ( const U &u : all )
            printf("[HOLD-DUMP] %s: %08x %d %d %d e%d\n", when, u.id, u.x, u.y, u.z, u.e);
    fflush(stdout);
}
}

uint32_t WorldPrint(NC_STACK_ypaworld *yw)
{
    int n = 0;
    return HoldPrint(yw, &n);
}
#endif

void NoteHold(NC_STACK_ypaworld *yw, bool held)
{
    static bool was = false;
    const bool shared = held && Held() && s_missionWorld;
#ifdef UA_TEST_HOOKS
    int n = 0;
    if ( shared != was )
    {
        const uint32_t h = HoldPrint(yw, &n);
        printf("[FLOW-TEST] world %s: %d units, fingerprint %08x, game time %u ms\n", shared ? "held" : "resumed", n, h, (uint32_t)yw->_timeStamp);
        if ( shared && g_netShared.Host() )
            HoldDump(yw, "held");
        // a guest: the host's world messages applied here while held (sent before the host's hold, still on their way when
        // this computer took the pause state): they move the copy once more, so the hold's own fingerprint is the one
        // taken after them ("settled" below), not the one at the moment the pause state arrived
        if ( !shared && g_netShared.Guest() )
            printf("[FLOW-TEST] during the hold %u of the host's world messages were applied here (newest stamped %u ms, the host's hold "
                   "began at %u ms)\n", s_holdApplied, s_holdNewest, s_holdHostTime);
        if ( !shared )
            s_resumePass = false;   // the resumed frame: what is applied from now on is ordinary play
        if ( shared )
        {
            s_boundaryLogged = 0;
            s_holdApplied = s_holdNewest = 0;
            s_holdLastWall = Now();
            s_holdSettled = g_netShared.Host();   // the host applies nothing of anyone's world: its first print is settled
        }
        fflush(stdout);
    }
    else if ( shared && !s_holdSettled && Now() - s_holdLastWall >= 500 )
    {
        // no world message of the host for half a second of the hold: everything it sent before its hold is in
        s_holdSettled = true;
        const uint32_t h = HoldPrint(yw, &n);
        printf("[FLOW-TEST] world held, settled: %d units, fingerprint %08x, game time %u ms (%u host world messages applied since the "
               "hold began, newest stamped %u ms, the host's hold began at %u ms)\n", n, h, (uint32_t)yw->_timeStamp, s_holdApplied,
               s_holdNewest, s_holdHostTime);
        fflush(stdout);
        HoldDump(yw, "held, settled");
    }
#else
    (void)yw;
#endif
    was = shared;
}

void MissionStopped(NC_STACK_ypaworld *yw)
{
    s_resumeHold = s_serveHold = false;
    if ( s_missionWorld && Held() )
        Log(fmt::sprintf("the mission ends while held (held %u ms)", s_heldSinceWall ? Now() - s_heldSinceWall : 0));
    s_missionWorld = nullptr;
    s_pauseHost.Reset();
    s_pauseGuest.Reset();
    (void)yw;
}

bool HostMayTransition(NC_STACK_ypaworld *yw)
{
    return g_netShared.Host() && s_missionWorld && yw->_isNetGameStarted &&
           (yw->_levelInfo.State == TLevelInfo::STATE_PLAYING || yw->_levelInfo.State == TLevelInfo::STATE_PAUSED);
}

void HostRestart(NC_STACK_ypaworld *yw)
{
    if ( !HostMayTransition(yw) )
        return;
    s_transition = TR_RESTART;
    yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
    Log(fmt::sprintf("host: restart of mission %d asked from the menu", g_netShared.level));
}

void HostReturn(NC_STACK_ypaworld *yw)
{
    if ( !HostMayTransition(yw) )
        return;
    s_transition = TR_RETURN;
    yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
    Log("host: return to the lobby asked from the menu");
}

uint8_t HostEndResult(uint8_t normal, uint32_t *restartLevel)
{
    uint8_t r = normal;
    if ( s_transition == TR_RESTART )
        r = RES_RESTART;
    else if ( s_transition == TR_RETURN )
        r = RES_RETURN;
    *restartLevel = r == RES_RESTART ? (uint32_t)g_netShared.level : 0;
    s_result = r;
    s_restartLevel = *restartLevel;
    s_endSerial = g_netShared.endSerial;
    s_endLevel = (uint32_t)g_netShared.level;
    s_endMission = SharedPlay::MissionNumber();
    for ( int s = 0; s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[s];
        s_endBinding[s] = NetSeats::GuestSeat(s) && sl.state == NetSeats::ENDING ? g_netShared.table.BindingOf(s) : NetSeats::Binding();
        s_returned[s] = false;
        s_endWait[s] = s_endBinding[s].Valid();
    }
    s_endWaitStart = s_endResendWall = Now();
    return r;
}

void HostSendReports(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Host() || !ShowsDebriefing() )
        return;
    std::vector<uint8_t> sum, rep;
    const bool okSum = CoopReportNet::EncodeOnHost(yw, &sum, true);
    const bool okRep = CoopReportNet::EncodeOnHost(yw, &rep, false);
    if ( !okSum || sum.empty() || sum.size() > kMaxSummary )
    {
        Log(fmt::sprintf("host: no shared summary to send (%s, %u bytes)", okSum ? "encoded" : "not encoded", (uint32_t)sum.size()));
        return;
    }
#ifdef UA_TEST_HOOKS
    // UA_TEST_FLOW_NOREPORT=1: the full report (the history) is never sent: a guest shows the totals from the summary
    const bool noReport = getenv("UA_TEST_FLOW_NOREPORT") != nullptr;
#else
    const bool noReport = false;
#endif
    Log(fmt::sprintf("host: the shared report frozen: summary %u bytes fnv %08x, report %u bytes fnv %08x (level %u, mission %08x)%s",
                     (uint32_t)sum.size(), Fnv(sum.data(), sum.size()), (uint32_t)rep.size(), okRep ? Fnv(rep.data(), rep.size()) : 0,
                     s_endLevel, s_endMission, noReport ? "; the report is withheld (test)" : ""));
    const uint32_t now = Now();
    int n = 0;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        if ( !s_endBinding[s].Valid() )
            continue;
        SeatXfer &x = s_out[s];
        x = SeatXfer();
        x.b = s_endBinding[s];
        XferOpen o;
        o.level = s_endLevel;
        o.mission = s_endMission;
        o.chunk = kChunk;
        o.type = XFER_SUMMARY;
        o.id = StreamId(s, XFER_SUMMARY);
        o.total = (uint32_t)sum.size();
        o.sum = Fnv(sum.data(), sum.size());
        x.sum.Start(o, sum, now);
        x.sum.noLimit = true;   // the totals reach every guest that took the END (closing a debriefing or a new start ends nothing)
        SendParts(yw, s, x.sum);   // now: before the END, on the same channel
        if ( okRep && !rep.empty() && rep.size() <= kMaxReport && !noReport )
        {
            o.type = XFER_REPORT;
            o.id = StreamId(s, XFER_REPORT);
            o.total = (uint32_t)rep.size();
            o.sum = Fnv(rep.data(), rep.size());
            x.rep.Start(o, rep, now);
        }
        n++;
    }
    s_repGo = false;
    yw->_netDriver->FlushBroadcastBuffer();
    Log(fmt::sprintf("host: the summary went to %d seat(s); the full report follows the END", n));
}

void HostEndSent()
{
    s_repGo = true;
}

void GuestEndTaken(NC_STACK_ypaworld *yw, uint32_t level, uint32_t mission, uint8_t result, uint32_t endSerial)
{
    s_endLevel = level;
    s_endMission = mission;
    s_result = result;
    s_endSerial = endSerial;
    if ( ShowsDebriefing() )
        CoopReportNet::ExpectOnGuest(level, mission);
    Log(fmt::sprintf("guest: the host's end taken: %s (level %u, mission %08x, end %08x)", ResultName(result), level, mission, endSerial));
    (void)yw;
}

bool KeepsSession(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return false;
    if ( g_netShared.Host() )   // ... or the host's saved game could not be loaded: nobody got a start, everyone stays
        return HostKeepsSession(s_result) || CoopSaveNet::LoadFailed();
    int lvl = 0;
    const uint8_t o = SharedPlay::g_guestOutcome.Peek(&lvl);
    return GuestKeepsSession(o, yw->_netDriver && yw->_netDriver->IsConnected());
}

void KeepSession(NC_STACK_ypaworld *yw)
{
    UserData *usr = yw->_GameShell;
    yw->_netDriver->FlushBroadcastBuffer();
    yw->_isNetGameStarted = false;
    usr->netSelMode = UserData::NETSCREEN_INSESSION;
    usr->netProblem = 0;
    usr->netProblemCountDown = 0;
    usr->problemTimer = 0;
    usr->sentAQ = false;
    usr->noSent = false;
    usr->msgBuffers.clear();
    usr->lastSender.clear();
    SPEED_DOWN_NET = 0;
    for ( UserData::TNetPlayerData &pl : usr->netPlayers )
    {
        pl.DestroyFlags = 0;
        pl.Ready = false;
    }
    for ( UserData::TNetPlayerLobbyData &pl : usr->lobbyPlayers )
    {
        pl.Ready = false;
        pl.IsTrouble = false;
    }
    usr->rdyStart = usr->isHost;
    const int32_t me = yw->_netDriver->GetMyIndex();
    if ( me >= 0 && (size_t)me < usr->lobbyPlayers.size() )
        usr->lobbyPlayers[me].Ready = usr->isHost;
    // the session's mission state (the seats, their bindings, participants and the selection revision stay)
    g_netShared.loaded = false;
    g_netShared.loadedWall = 0;
    g_netShared.earlyReady.clear();
    g_netShared.startSet.clear();
    g_netShared.startSerial = 0;
    g_netShared.beginSentWall = g_netShared.beginLastWall = 0;
    g_netShared.beginSeen = false;
    g_netShared.beginStation = 0;
    g_netShared.endSent = false;
    g_netShared.myReady = false;
    for ( int st = 1; st <= NetShared::kSeats; st++ )
        g_netShared.seats[st] = NetShared::Seat();   // every seat's record starts again from the registry (an Exit or a
                                                     // departure seen in the mission does not stay for the next one)
    if ( g_netShared.Host() )
    {
        CoopControl::PhaseChanged(yw, NetShared::PHASE_LOBBY);
        // friends may join between missions again; not while a restart is coming (it starts the same seats again)
        int lock = s_result == RES_RESTART ? NC_STACK_windp::LOCK_STARTED : NC_STACK_windp::LOCK_OPEN;
        yw->_netDriver->LockSession(&lock);
    }
    g_netShared.SyncSeats();
    s_kept = true;
    Log(fmt::sprintf("%s: the mission is over (%s): the session is kept, every player back in the lobby in the same seat",
                     g_netShared.Host() ? "host" : "guest", ResultName(LastResult())));
}

bool ShowsDebriefing()
{
    return CoopFlow::ShowsDebriefing(LastResult());
}

uint8_t LastResult()
{
    if ( g_netShared.Host() || s_result )
        return s_result;
    // a guest that took no END: the latch (host left)
    return SharedPlay::g_guestOutcome.Peek(nullptr);
}

uint32_t LastRestartLevel()
{
    return s_result == RES_RESTART ? (s_restartLevel ? s_restartLevel : s_endLevel) : 0;
}

bool SessionKept()
{
    return s_kept;
}

void GuestBackInLobby(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Guest() || !s_endSerial )
        return;
#ifdef UA_TEST_HOOKS
    // UA_TEST_FLOW_NORETURN=1: this guest never tells the host it is back (a restart waits for it, then goes on without it)
    if ( getenv("UA_TEST_FLOW_NORETURN") )
    {
        Log("guest: back in the lobby, but the host is not told (test)");
        return;
    }
#endif
    s_returnPending = true;
    s_returnStartWall = Now();
    s_returnSentWall = s_returnStartWall - kResendMs;
    Log(fmt::sprintf("guest: back in the lobby after the end %08x: the host is told", s_endSerial));
    Frame(yw);
}

bool SeatReturned(int seat)
{
    return NetSeats::GuestSeat(seat) && s_returned[seat];
}

bool SeatWasInEnd(int seat)
{
    return NetSeats::GuestSeat(seat) && s_endBinding[seat].Valid() && g_netShared.table.SeatOfBinding(s_endBinding[seat]) == seat;
}

void ClearEnd()
{
    for ( int s = 0; s < NetSeats::kSeats; s++ )
    {
        s_endBinding[s] = NetSeats::Binding();
        s_returned[s] = false;
        s_endWait[s] = false;
    }
}

void ReleaseSeat(NC_STACK_ypaworld *yw, int seat, uint8_t reason)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(seat) || !ReleaseValid(reason) )
        return;
    static const char *why[] = {"", "not ready in time", "its briefing did not show in time", "its mission did not load in time",
                                "it did not answer the start in time", "it did not come back for the restart in time",
                                "the end of the mission did not reach it in time", "its mission state did not arrive in time",
                                "the mission ended while it was joining", "the host's campaign is not playable on its computer",
                                "it joins, and the host's campaign is not playable on its computer",
                                "its computer refused the mission state"};
    static_assert(sizeof(why) / sizeof(why[0]) == REL_COUNT, "a reason for every release");
    Log(fmt::sprintf("host: %s (seat %d) is left behind: %s", SeatName(seat), seat, why[reason]));
    CoopControl::Detach(yw, seat, why[reason], Locale::ADV_FLOW_LEFT_NOTE, true, (uint8_t)(NC_STACK_windp::kKickReleased + reason));
}

// the release's text id for a kick reason (0: not a release)
static int ReleaseText(uint8_t r)
{
    if ( r < NC_STACK_windp::kKickReleased || !ReleaseValid((uint8_t)(r - NC_STACK_windp::kKickReleased)) )
        return 0;
    static const int ids[] = {0, Locale::ADV_FLOW_LEFT_NOT_READY, Locale::ADV_FLOW_LEFT_NO_BRIEFING, Locale::ADV_FLOW_LEFT_NO_LOAD,
                              Locale::ADV_FLOW_LEFT_NO_BEGIN, Locale::ADV_FLOW_LEFT_NO_RETURN, Locale::ADV_FLOW_LEFT_NO_END,
                              Locale::ADV_JOIN_LEFT_NO_STATE, Locale::ADV_JOIN_LEFT_CHANGED, Locale::ADV_MAN_LEFT_NO_CAMPAIGN,
                              Locale::ADV_MAN_JOIN_NO_CAMPAIGN, Locale::ADV_JOIN_LEFT_REFUSED};
    static_assert(sizeof(ids) / sizeof(ids[0]) == REL_COUNT, "a text for every release");
    return ids[r - NC_STACK_windp::kKickReleased];
}

std::string GoneLine(NC_STACK_ypaworld *yw, int kind, bool mission)
{
    int id = 0;
    // the connection lost or timed out while this computer's headset was off (a Quest that slept), or after the host's
    // last notice said its headset was off: said so (nothing on the wire tells it for sure)
    if ( kind == NC_STACK_windp::END_LOST || kind == NC_STACK_windp::END_TIMED_OUT )
    {
        const DropWhy why = DropReason(s_presence.AwayRecently(Now()), SeatAway(NetSeats::kHostSeat));
        if ( why == DROP_SELF_ASLEEP )
            return fmt::sprintf(Locale::Text::Advanced(Locale::ADV_COOP_SELF_ASLEEP), g_netShared.table.slots[NetSeats::kHostSeat].name);
        if ( why == DROP_PEER_ASLEEP && kind == NC_STACK_windp::END_LOST )
            return Locale::Text::Advanced(Locale::ADV_SHARED_END_HOST_ASLEEP);
    }
    switch ( kind )
    {
    case NC_STACK_windp::END_LOST: id = mission ? Locale::ADV_SHARED_END_CONN_LOST : Locale::ADV_COOP_HOST_CONN_LOST; break;
    case NC_STACK_windp::END_TIMED_OUT: id = mission ? Locale::ADV_SHARED_END_DROPPED : Locale::ADV_COOP_HOST_DROPPED; break;
    case NC_STACK_windp::END_REMOVED: id = mission ? Locale::ADV_SHARED_END_REMOVED : Locale::ADV_COOP_HOST_REMOVED; break;
    case NC_STACK_windp::END_RELEASED:
        id = yw->_netDriver ? ReleaseText(yw->_netDriver->EndKick()) : 0;
        if ( !id )
            id = mission ? Locale::ADV_SHARED_END_REMOVED : Locale::ADV_COOP_HOST_REMOVED;
        break;
    case NC_STACK_windp::END_REFUSED:
    {
        std::string l1, l2;
        if ( yw->_netDriver && yw_NetRefusalText(yw->_netDriver, &l1, &l2) && !l1.empty() )
            return l1;
        id = mission ? Locale::ADV_SHARED_END_REMOVED : Locale::ADV_COOP_HOST_REMOVED;
        break;
    }
    default: id = mission ? Locale::ADV_SHARED_END_QUIT : Locale::ADV_COOP_HOST_LEFT; break;
    }
    return Locale::Text::Advanced(id);
}

int TakeReleased(NC_STACK_ypaworld *yw)
{
    if ( !yw->_netDriver )
        return 0;
    const uint8_t r = yw->_netDriver->PeekKickReason();
    if ( r < NC_STACK_windp::kKickReleased || !ReleaseValid((uint8_t)(r - NC_STACK_windp::kKickReleased)) )
        return 0;
    yw->_netDriver->TakeKickReason();
    Log(fmt::sprintf("guest: the host left this computer behind (reason %d)", r - NC_STACK_windp::kKickReleased));
    return ReleaseText(r);
}

void SessionEnd()
{
    s_missionWorld = nullptr;
    s_pauseHost.Reset();
    s_pauseGuest.Reset();
    s_transition = TR_NONE;
    s_result = 0;
    s_restartLevel = 0;
    s_kept = false;
    s_endLevel = s_endMission = s_endSerial = 0;
    ClearEnd();
    for ( SeatXfer &x : s_out )
        x = SeatXfer();
    s_in[0].Clear();
    s_in[1].Clear();
    s_in[2].Clear();
    s_returnPending = false;
    for ( Noted &n : s_noted )
        n = Noted();
    CoopReportNet::SessionEnd();
}
} // namespace CoopFlowNet
