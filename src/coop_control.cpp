// 2026-12-03: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the roster
// sent on change and every few seconds, and releasing what a slot's previous player held before the slot is reused.
// See src/coop_control.h and src/net_seats.h for what is done differently and why.
#include "coop_control.h"

#include <algorithm>

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstring>
#include <vector>

#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "log.h"
#include "net_join.h"
#include "coop_campaign.h"
#include "coop_diag.h"
#include "coop_page.h"
#include "coop_flow_net.h"
#include "join_run_net.h"
#include "shared_play.h"
#include "station_flight_game.h"
#include "station_turn_game.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "windp.h"

namespace CoopControl
{
namespace
{

NetMsgCheck::ControlRegistry s_reg;
Handler s_handlers[NetMsgCheck::kControlMaxKinds] = {nullptr};
bool s_builtins = false;

Traffic s_traffic;
uint32_t s_rosterSentRev = 0xffffffffu;   // the table revision the last roster showed
uint32_t s_rosterNext = 0;                // wall ms of the next roster repeat
uint32_t s_heartbeatNext = 0;
uint32_t s_heartbeatNonce = 0;
uint32_t s_refusedLines = 0;
NetMsgCheck::Counters s_dropped;
uint32_t s_rtt[NetSeats::kSeats] = {0};   // the host: each guest's last heartbeat round trip (ms)
struct Notice
{
    std::string text;
    bool mission;      // queued while a mission was loading or running (dropped when the lobby comes back)
};
std::vector<Notice> s_notes;               // the host: lines for the lobby (TakeNote)
CoopCampaign::StagedSelection s_staged;    // a guest: the newest selection that came while it was not in its lobby

void Note(int textId, const std::string &name, bool mission)
{
    if ( s_notes.size() >= 8 )
        s_notes.erase(s_notes.begin());
    s_notes.push_back(Notice{fmt::sprintf(Locale::Text::Advanced(textId), name), mission});
}

uint32_t Now() { return SDL_GetTicks(); }

void Log(const std::string &s)
{
    printf("[SEATS] %s\n", s.c_str());
    fflush(stdout);
}

uint8_t SeatPhase(uint8_t state)
{
    switch ( state )
    {
    case NetSeats::LOADING: return NetShared::PHASE_LOADING;
    case NetSeats::MISSION: return NetShared::PHASE_MISSION;
    default: return NetShared::PHASE_LOBBY;
    }
}

// ---- the foundation's handlers ----
bool OnSeat(const Inbound &in)
{
    NetSeats::SeatMsg m;
    if ( !g_netShared.Guest() || !NetSeats::DecodeSeat(in.msg.payload, in.msg.payloadBytes, &m) )
    {
        Log("a seat message that does not fit was dropped");
        return false;
    }
    NC_STACK_windp *dp = in.yw->_netDriver;
    const uint8_t was = g_netShared.mySeat;
    // only this one seat is ours; any other record keeps no connection of ours
    for ( NetSeats::Slot &s : g_netShared.table.slots )
        if ( s.conn == dp->MyId() )
            s.conn = 0;
    NetSeats::Slot &me = g_netShared.table.slots[m.seat];
    me.state = m.state;
    me.conn = dp->MyId();
    me.generation = m.generation;
    me.participant = m.participant;
    if ( me.name.empty() )
        me.name = NetSeats::Table::Clip(in.yw->_GameShell->netPlayerName);
    NetSeats::Slot &host = g_netShared.table.slots[NetSeats::kHostSeat];
    host.conn = in.conn;
    if ( host.state == NetSeats::FREE )
        host.state = NetSeats::LOBBY;
    g_netShared.mySeat = NetSeats::WireSeat(m.seat);
    g_netShared.SyncSeats();
    if ( was != g_netShared.mySeat )
        Log(fmt::sprintf("guest: the host gave this computer seat %d (generation %u)", (int)m.seat, m.generation));
    // the host re-sends the seat until this arrives (a lost or early-dropped seat message cannot leave this computer
    // without a seat)
    uint8_t ack[4];
    NetSeats::PutU32LE(ack, m.generation);
    SendToHost(in.yw, CK_SEAT_ACK, ack, sizeof(ack));
    return true;
}

uint32_t s_rosterTaken = 0;   // a guest: the revision of the last roster it took (0: none yet)

bool OnRoster(const Inbound &in)
{
    std::vector<NetSeats::RosterEntry> es;
    const char *why = "";
    uint32_t rev = 0;
    if ( !g_netShared.Guest() || !NetSeats::DecodeRoster(in.msg.payload, in.msg.payloadBytes, &es, &why, &rev) )
    {
        Log(std::string("a roster that does not fit was dropped: ") + why);
        return false;
    }
    // an older roster (delayed on the way) cannot undo a newer seat binding
    if ( rev && s_rosterTaken && rev != s_rosterTaken && !NetSeats::RosterNewer(rev, s_rosterTaken) )
    {
        Log(fmt::sprintf("guest: a roster older than the one held (revision %u, held %u) was ignored", rev, s_rosterTaken));
        return true;
    }
    if ( rev )
        s_rosterTaken = rev;
    NC_STACK_windp *dp = in.yw->_netDriver;
    const int mine = NetSeats::SeatOfWire(g_netShared.mySeat);
    std::string line;
    NetSeats::Table t;
    t.nextGeneration = g_netShared.table.nextGeneration;
    for ( const NetSeats::RosterEntry &e : es )
    {
        NetSeats::Slot &s = t.slots[e.seat];
        s.state = e.state;
        s.generation = e.generation;
        s.participant = e.participant;
        s.name = e.name;
        s.ready = (e.flags & NetSeats::RF_READY) != 0;
        // the connections this guest knows: the host's (the bytes came on it) and its own; other guests' none
        if ( e.seat == NetSeats::kHostSeat )
            s.conn = in.conn;
        else if ( e.seat == mine && g_netShared.table.slots[mine].generation == e.generation )
            s.conn = dp->MyId();
        line += fmt::sprintf("%s%d:%s(%s%s)", line.empty() ? "" : ", ", (int)e.seat, e.name, NetSeats::StateName(e.state),
                             s.ready ? ",ready" : "");
    }
    t.revision = g_netShared.table.revision + 1;
    const bool changed = !g_netShared.rosterSeen || line != [&]() {
        std::string old;
        for ( int i = 0; i < NetSeats::kSeats; i++ )
        {
            const NetSeats::Slot &s = g_netShared.table.slots[i];
            if ( s.state == NetSeats::FREE || s.state == NetSeats::LEAVING )
                continue;
            old += fmt::sprintf("%s%d:%s(%s%s)", old.empty() ? "" : ", ", i, s.name, NetSeats::StateName(s.state), s.ready ? ",ready" : "");
        }
        return old;
    }();
    g_netShared.table = t;
    g_netShared.rosterSeen = true;
    g_netShared.SyncSeats();
    if ( changed )
        Log("guest: roster " + line);
    return true;
}

bool OnHeartbeat(const Inbound &in)
{
    if ( !g_netShared.Guest() )
        return false;
    SendToHost(in.yw, CK_HEARTBEAT_ACK, in.msg.payload, in.msg.payloadBytes, false);
    return true;
}

bool OnHeartbeatAck(const Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    // an answer to a heartbeat this host sent (its nonce from the recent past and its own clock value): else nothing
    const uint32_t nonce = NetSeats::GetU32LE(in.msg.payload);
    const uint32_t sent = NetSeats::GetU32LE(in.msg.payload + 4);
    const uint32_t now = Now();
    if ( nonce == 0 || nonce > s_heartbeatNonce || s_heartbeatNonce - nonce > 64 || (int32_t)(now - sent) < 0 || now - sent >= 60000 )
        return false;
    s_rtt[in.seat] = now - sent;
    return true;
}

bool OnLeave(const Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) || in.msg.payload[0] != 0 || in.msg.payload[1] ||
         in.msg.payload[2] || in.msg.payload[3] )
        return false;
    Disconnected(in.yw, in.conn, g_netShared.table.slots[in.seat].name, true);
    return true;
}

bool OnSeatAck(const Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    NetSeats::Slot &s = g_netShared.table.slots[in.seat];
    if ( NetSeats::GetU32LE(in.msg.payload) != s.generation )
        return false;   // an old binding's acknowledgement: not this seat's
    if ( !s.seatAcked )
        Log(fmt::sprintf("host: seat %d (%s) acknowledged its seat (generation %u)", in.seat, s.name, s.generation));
    s.seatAcked = true;
    return true;
}

void BeginAckNow(NC_STACK_ypaworld *yw);

bool OnBegin(const Inbound &in)
{
    if ( !g_netShared.Guest() || in.msg.payload[5] || in.msg.payload[6] || in.msg.payload[7] )
        return false;
    const uint32_t station = NetSeats::GetU32LE(in.msg.payload);
    const uint8_t mask = in.msg.payload[4];
    const uint32_t serial = NetSeats::GetU32LE(in.msg.payload + 8);
    const uint32_t start = NetSeats::GetU32LE(in.msg.payload + 12);
    // the start this BEGIN belongs to must be the one this computer loaded (an earlier start's BEGIN arriving late
    // latches nothing)
    if ( start == 0 || start != g_netShared.startId )
    {
        Log(fmt::sprintf("guest: a BEGIN for start %08x ignored (this computer loaded start %08x)", start, g_netShared.startId));
        return true;
    }
    const int mine = NetSeats::SeatOfWire(g_netShared.mySeat);
    // not loaded yet (or no seat yet): no answer, the host sends it again until this computer answers
    if ( !g_netShared.loaded || station == 0 || serial == 0 || mine == NetSeats::kNone || !(mask & (1u << mine)) )
    {
        Log(fmt::sprintf("guest: a start this computer cannot take yet ignored (station %08x, seats %02x, loaded %d)", station,
                         mask, (int)g_netShared.loaded));
        return false;
    }
    if ( g_netShared.beginSeen && g_netShared.startSerial != serial )
        return false;   // another start's BEGIN (this one already began)
    if ( !g_netShared.beginSeen )
        Log(fmt::sprintf("guest: the host's start %08x came (station %08x, seats %02x)", serial, station, mask));
    g_netShared.beginSeen = true;
    g_netShared.beginStation = station;
    g_netShared.startSerial = serial;
    // the answer once this computer is in the mission itself (the load barrier starts it on this BEGIN and answers then,
    // SendBeginAck): the host turns to the mission only on every answer, so no mission message reaches this computer
    // while it is still loading. A repeat of the same BEGIN after that is answered again and changes nothing.
    if ( in.yw->_isNetGameStarted )
        BeginAckNow(in.yw);
    return true;
}

void BeginAckNow(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Guest() || !g_netShared.beginSeen || !g_netShared.startSerial )
        return;
    uint8_t ack[4];
    NetSeats::PutU32LE(ack, g_netShared.startSerial);
    SendToHost(yw, CK_BEGIN_ACK, ack, sizeof(ack), true);
    yw->_netDriver->FlushBroadcastBuffer();
}

bool OnSelection(const Inbound &in)
{
    if ( !g_netShared.Guest() )
        return false;
    const uint32_t level = NetSeats::GetU32LE(in.msg.payload);
    const uint32_t rev = NetSeats::GetU32LE(in.msg.payload + 4);
    if ( level == 0 || level > 255 || rev == 0 )
        return false;
    if ( !CoopCampaign::TakeSelection(rev, g_netShared.selectionRev) )
    {
        Log(fmt::sprintf("guest: an older mission selection (%u, revision %u; taken %u) changes nothing", level, rev, g_netShared.selectionRev));
        return true;   // a valid message: the host is heard
    }
    if ( !CoopPage::AcceptsLevelChange() )
    {
        // not in the lobby now (a briefing, a start): kept and taken when this guest is in its lobby again
        s_staged.Offer(level, rev);
        Log(fmt::sprintf("guest: mission selection %u (revision %u) kept until this computer is in its lobby", level, rev));
        return true;
    }
    const bool sameMission = (int)level == g_netShared.level;
    if ( !yw_NetSharedTakeSelection(in.yw, (int)level) )
        return true;
    g_netShared.selectionRev = rev;
    // the same mission under a newer revision: the host changed a lobby option, a READY given before is taken back
    if ( sameMission )
        CoopPage::GuestOptionChanged(in.yw);
    return true;
}

bool OnReady(const Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) || in.msg.payload[0] > 1 || in.msg.payload[2] || in.msg.payload[3] )
        return false;
    CoopPage::NoteReadyRev(in.yw, in.seat, in.msg.payload[0] != 0, in.msg.payload[1], (int)NetSeats::GetU32LE(in.msg.payload + 12),
                           NetSeats::GetU32LE(in.msg.payload + 4), NetSeats::GetU32LE(in.msg.payload + 8),
                           NetSeats::GetU32LE(in.msg.payload + 16));
    return true;
}

bool OnBeginAck(const Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    const uint32_t serial = NetSeats::GetU32LE(in.msg.payload);
    if ( serial == 0 || serial != g_netShared.startSerial )
        return false;   // another start's answer
    NetSeats::Slot &s = g_netShared.table.slots[in.seat];
    if ( s.begunSerial != serial )
        Log(fmt::sprintf("host: seat %d (%s) answered BEGIN %08x", in.seat, s.name, serial));
    s.begunSerial = serial;
    // a friend joining the running mission commits right here, before any deadline or END of this frame is judged
    JoinRunNet::HostBeginAck(in.yw, in.seat, in.binding, serial);
    return true;
}

bool OnEndAck(const Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    NetSeats::Slot &s = g_netShared.table.slots[in.seat];
    const uint32_t serial = NetSeats::GetU32LE(in.msg.payload);
    if ( serial == 0 || serial != g_netShared.endSerial )
        return false;
    // the session flow keeps waiting for this answer after the host is back in its lobby (src/coop_flow_net.h)
    CoopFlowNet::NoteEndAck(in.seat, in.binding, serial);
    if ( s.state != NetSeats::ENDING )
        return true;
    s.endAck = serial;
    SharedPlay::EndAcked(in.binding.conn, in.binding.generation);
    return true;
}

void RegisterBuiltins()
{
    if ( s_builtins )
        return;
    s_builtins = true;
    using namespace NetMsgCheck;
    // policies: a guest receiving from the host judges by its own phase (lobby, loading or mission); the host judges
    // a guest's message by that seat's state, so each guest kind names the states it may come from
    ControlKind k;
    k.kind = CK_SEAT; k.version = 1; k.minPayload = k.maxPayload = NetSeats::kSeatMsgBytes; k.phases = PB_ANY;
    k.direction = DIR_HOST_TO_GUEST; k.name = "seat";
    Register(k, OnSeat);
    k = ControlKind();
    k.kind = CK_SEAT_ACK; k.version = 1; k.minPayload = k.maxPayload = 4; k.phases = PB_ALL;
    k.direction = DIR_GUEST_TO_HOST; k.name = "seat answer";
    Register(k, OnSeatAck);
    k = ControlKind();
    k.kind = CK_BEGIN; k.version = 3; k.minPayload = k.maxPayload = 16; k.phases = PB_LOADING | PB_MISSION;
    k.direction = DIR_HOST_TO_GUEST; k.name = "begin";
    Register(k, OnBegin);
    k = ControlKind();
    k.kind = CK_SELECTION; k.version = 1; k.minPayload = k.maxPayload = 8; k.phases = PB_LOBBY;
    k.direction = DIR_HOST_TO_GUEST; k.name = "selection";
    Register(k, OnSelection);
    k = ControlKind();
    k.kind = CK_READY; k.version = 2; k.minPayload = k.maxPayload = 20; k.phases = PB_LOBBY | PB_JOINING;
    k.direction = DIR_GUEST_TO_HOST; k.name = "ready";
    Register(k, OnReady);
    k = ControlKind();
    k.kind = CK_BEGIN_ACK; k.version = 1; k.minPayload = k.maxPayload = 4; k.phases = PB_LOADING | PB_MISSION;
    k.direction = DIR_GUEST_TO_HOST; k.name = "begin answer";
    Register(k, OnBeginAck);
    k = ControlKind();
    k.kind = CK_END_ACK; k.version = 1; k.minPayload = k.maxPayload = 4; k.phases = PB_ANY | PB_ENDING;   // the host: ending only (its handler)
    k.direction = DIR_GUEST_TO_HOST; k.name = "end answer";
    Register(k, OnEndAck);
    k = ControlKind();
    k.kind = CK_ROSTER; k.version = 1; k.minPayload = NetSeats::kRosterHead + NetSeats::kRosterEntryHead + 1;
    k.maxPayload = NetSeats::kRosterMax; k.phases = PB_ANY; k.direction = DIR_HOST_TO_GUEST; k.name = "roster";
    Register(k, OnRoster);
    k = ControlKind();
    k.kind = CK_HEARTBEAT; k.version = 1; k.minPayload = k.maxPayload = 8; k.phases = PB_ANY;
    k.direction = DIR_HOST_TO_GUEST; k.reliable = false; k.name = "heartbeat";
    Register(k, OnHeartbeat);
    k.kind = CK_HEARTBEAT_ACK; k.direction = DIR_GUEST_TO_HOST; k.phases = PB_ALL; k.name = "heartbeat answer";
    Register(k, OnHeartbeatAck);
    k = ControlKind();
    k.kind = CK_LEAVE; k.version = 1; k.minPayload = k.maxPayload = 4; k.phases = PB_ALL;
    k.direction = DIR_GUEST_TO_HOST; k.name = "leave";
    Register(k, OnLeave);
}

// one control message, built and sent to one connection (0 = the host, for a guest)
bool SendRaw(NC_STACK_ypaworld *yw, uint64_t conn, int seat, uint8_t kind, const void *payload, uint16_t bytes, bool reliable)
{
    RegisterBuiltins();
    const NetMsgCheck::ControlKind *k = s_reg.Find(kind);
    if ( !k || bytes < k->minPayload || bytes > k->maxPayload || !yw->_netDriver || !conn || !g_netShared.Active() )
        return false;
    // one bounded buffer for every control message (the transport copies it): no allocation per send
    static uint8_t buf[NetMsgCheck::kControlHeader + NetMsgCheck::kControlMaxPayload];
    const size_t size = NetMsgCheck::kControlHeader + bytes;
    NetMsgCheck::PutControlHeader(buf, UAMSG_COOP_CONTROL, (uint32_t)g_netShared.level, SharedPlay::MissionNumber(),
                                  kind, k->version, bytes);
    if ( bytes )
        memcpy(buf + NetMsgCheck::kControlHeader, payload, bytes);
    uamessage_base *m = (uamessage_base *)buf;
    if ( yw->_GameShell->noSent || !yw_NetSharedOutgoing(yw, m) )
        return false;
    if ( !yw->_netDriver->SendTo(conn, buf, size, reliable) )
        return false;
    if ( NetSeats::Valid(seat) )
    {
        s_traffic.bytesTo[seat] += size;
        s_traffic.messagesTo[seat]++;
    }
    return true;
}

bool IsMe(int seat)
{
    return NetSeats::WireSeat(seat) == g_netShared.mySeat;
}

// the host: the seats a fan-out reaches (admitted or joining guests, not this machine)
bool Reaches(int seat)
{
    const NetSeats::Slot &s = g_netShared.table.slots[seat];
    return NetSeats::GuestSeat(seat) && !IsMe(seat) && s.conn &&
           (s.state == NetSeats::JOINING || s.Admitted());
}

// ... and a fan-out of the world's messages: not a friend still joining the running mission (its mission state is not in:
// src/join_run.h); it gets the control channel's kinds (seat, roster, heartbeat) as every seat does
bool ReachesWorld(int seat)
{
    return Reaches(seat) && !g_netShared.table.slots[seat].provisional;
}

void SendSeat(NC_STACK_ypaworld *yw, int seat)
{
    NetSeats::Slot &s = g_netShared.table.slots[seat];
    s.seatSentWall = Now();
    NetSeats::SeatMsg m;
    m.seat = (uint8_t)seat;
    m.state = s.state;
    m.generation = s.generation;
    m.participant = s.participant;
    uint8_t b[NetSeats::kSeatMsgBytes];
    NetSeats::EncodeSeat(m, b);
    SendToSeat(yw, seat, CK_SEAT, b, sizeof(b));
}

// the host: the lobby's mission and its revision to one seat (seat < 0: every guest)
void SendSelection(NC_STACK_ypaworld *yw, int seat)
{
    const int level = yw->_GameShell->netLevelID;
    if ( level <= 0 || level >= 256 )
        return;
    if ( g_netShared.selectionRev == 0 )
        g_netShared.selectionRev = 1;
    uint8_t b[8];
    NetSeats::PutU32LE(b, (uint32_t)level);
    NetSeats::PutU32LE(b + 4, g_netShared.selectionRev);
    if ( seat >= 0 )
        SendToSeat(yw, seat, CK_SELECTION, b, sizeof(b), true);
    else
        SendToGuests(yw, CK_SELECTION, b, sizeof(b), true);
    Log(fmt::sprintf("host: %s told the current mission %d (revision %u)", seat >= 0 ? fmt::sprintf("seat %d", seat).c_str() : "every guest",
                     level, g_netShared.selectionRev));
}

void SendRoster(NC_STACK_ypaworld *yw)
{
    uint8_t b[NetSeats::kRosterMax];
    const size_t n = NetSeats::EncodeRoster(g_netShared.table, b, sizeof(b));
    if ( n )
        SendToGuests(yw, CK_ROSTER, b, (uint16_t)n);
    s_rosterSentRev = g_netShared.table.revision;
    s_rosterNext = Now() + NetSeats::kRosterRepeatMs;
}

std::string RosterLine()
{
    std::string line;
    for ( int i = 0; i < NetSeats::kSeats; i++ )
    {
        const NetSeats::Slot &s = g_netShared.table.slots[i];
        if ( s.state == NetSeats::FREE )
            continue;
        line += fmt::sprintf("%s%d:%s(%s%s)", line.empty() ? "" : ", ", i, s.name, NetSeats::StateName(s.state), s.ready ? ",ready" : "");
    }
    return line.empty() ? std::string("(empty)") : line;
}

// the host: frees a guest seat now, with everything it held (lease, queued orders), and disconnects that connection
// by its id (a seat given up is a place given up: the transport keeps no player that holds no seat). kickDelay: time
// for a refusal sent just before to arrive.
// `kickReason`: what the player is told on its disconnect (src/windp.h kKick*); a live host never gives none, so the
// player is never told that the host left
void Free(NC_STACK_ypaworld *yw, int seat, const char *why, uint32_t kickDelay = 500, int noteText = -1,
          uint8_t kickReason = NC_STACK_windp::kKickRemoved)
{
    NetSeats::Slot *s = g_netShared.table.At(seat);
    if ( !s || !NetSeats::GuestSeat(seat) || s->state == NetSeats::FREE )
        return;
    const uint64_t conn = s->conn;
    const std::string name = s->name;
    JoinRunNet::HostSeatGone(yw, seat, *s);   // a join of the running mission ends; a player who leaves it is remembered
    Note(noteText >= 0 ? noteText : s->leftClean ? Locale::ADV_COOP_LEFT_SESSION : CoopFlowNet::LostText(seat), name,
         g_netShared.loaded || yw->_isNetGameStarted);
    for ( auto it = g_netShared.startSet.begin(); it != g_netShared.startSet.end(); )
        it = it->conn == conn ? g_netShared.startSet.erase(it) : it + 1;
    g_netShared.table.BeginLeave(conn, false);
    g_netShared.SyncSeats();
    SharedPlay::SeatGone(yw, NetSeats::WireSeat(seat));   // its lease ends, its queued orders go
    StationFlightGame::SeatGone(yw, seat, name);   // a flight it flies stops where it is
    StationTurnGame::SeatGone(seat);               // the helm it held is free
    g_netShared.dataByConnection.erase(conn);
    g_netShared.table.Release(seat);
    g_netShared.SyncSeats();
    if ( yw->_netDriver && yw->_netDriver->Connected(conn) )
        yw->_netDriver->KickIdLater(conn, kickDelay, kickReason);
    Log(fmt::sprintf("host: seat %d (%s) freed: %s; seats now %s", seat, name, why, RosterLine()));
}

} // namespace

void SendBeginAck(NC_STACK_ypaworld *yw)
{
    BeginAckNow(yw);
}

bool Register(const NetMsgCheck::ControlKind &spec, Handler h)
{
    if ( !h || !s_reg.Register(spec) )
        return false;
    s_handlers[spec.kind] = h;
    return true;
}

const NetMsgCheck::ControlRegistry &Registry()
{
    RegisterBuiltins();
    return s_reg;
}

const Traffic &Sent()
{
    return s_traffic;
}

uint32_t RoundTrip(int seat)
{
    return NetSeats::Valid(seat) ? s_rtt[seat] : 0;
}

const char *KindName(uint8_t kind)
{
    const NetMsgCheck::ControlKind *k = Registry().Find(kind);
    return k ? k->name : "?";
}

bool TakeNote(std::string *text)
{
    if ( s_notes.empty() )
        return false;
    *text = s_notes.front().text;
    s_notes.erase(s_notes.begin());
    return true;
}

size_t DropMissionNotes()
{
    const size_t n = s_notes.size();
    s_notes.erase(std::remove_if(s_notes.begin(), s_notes.end(), [](const Notice &x) { return x.mission; }), s_notes.end());
    return n - s_notes.size();
}

bool SendToSeat(NC_STACK_ypaworld *yw, int seat, uint8_t kind, const void *payload, uint16_t bytes, bool reliable)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(seat) || IsMe(seat) )
        return false;
    return SendRaw(yw, g_netShared.table.slots[seat].conn, seat, kind, payload, bytes, reliable);
}

int SendToGuests(NC_STACK_ypaworld *yw, uint8_t kind, const void *payload, uint16_t bytes, bool reliable)
{
    return SendToAllBut(yw, NetSeats::kNone, kind, payload, bytes, reliable);
}

int SendToActive(NC_STACK_ypaworld *yw, uint8_t kind, const void *payload, uint16_t bytes, bool reliable)
{
    if ( !g_netShared.Host() )
        return 0;
    int n = 0;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        if ( ReachesWorld(s) && SendRaw(yw, g_netShared.table.slots[s].conn, s, kind, payload, bytes, reliable) )
            n++;
    return n;
}

int SendToAllBut(NC_STACK_ypaworld *yw, int exceptSeat, uint8_t kind, const void *payload, uint16_t bytes, bool reliable)
{
    if ( !g_netShared.Host() )
        return 0;
    int n = 0;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        if ( s != exceptSeat && Reaches(s) && SendRaw(yw, g_netShared.table.slots[s].conn, s, kind, payload, bytes, reliable) )
            n++;
    return n;
}

bool SendToHost(NC_STACK_ypaworld *yw, uint8_t kind, const void *payload, uint16_t bytes, bool reliable)
{
    if ( !g_netShared.Guest() || !yw->_netDriver )
        return false;
    return SendRaw(yw, yw->_netDriver->HostId(), NetSeats::kHostSeat, kind, payload, bytes, reliable);
}

bool MessageToSeat(NC_STACK_ypaworld *yw, int seat, uamessage_base *m, size_t size, bool reliable)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(seat) || IsMe(seat) || !yw->_netDriver )
        return false;
    const uint64_t conn = g_netShared.table.slots[seat].conn;
    if ( !conn || yw->_GameShell->noSent || !yw_NetSharedOutgoing(yw, m) )
        return false;
    if ( !yw->_netDriver->SendTo(conn, m, size, reliable) )
        return false;
    s_traffic.bytesTo[seat] += size;
    s_traffic.messagesTo[seat]++;
    return true;
}

bool MessageToBinding(NC_STACK_ypaworld *yw, const NetSeats::Binding &b, uamessage_base *m, size_t size, bool reliable)
{
    const int seat = g_netShared.table.SeatOfBinding(b);
    return seat != NetSeats::kNone && MessageToSeat(yw, seat, m, size, reliable);
}

bool SendToBinding(NC_STACK_ypaworld *yw, const NetSeats::Binding &b, uint8_t kind, const void *payload, uint16_t bytes, bool reliable)
{
    const int seat = g_netShared.table.SeatOfBinding(b);
    return seat != NetSeats::kNone && SendToSeat(yw, seat, kind, payload, bytes, reliable);
}

void Detach(NC_STACK_ypaworld *yw, int seat, const char *why, int noteText, bool now, uint8_t kickReason)
{
    if ( !g_netShared.Host() )
        return;
    const uint64_t conn = g_netShared.table.BindingOf(seat).conn;
    const uint8_t told = kickReason ? kickReason : (uint8_t)NC_STACK_windp::kKickRemoved;
    Free(yw, seat, why, 1500, noteText, told);
    if ( now && conn && yw->_netDriver )
        yw->_netDriver->KickIdNow(conn, told);   // out of the session before anything else is sent (a start's world
                                                      // above all); the reason survives on the disconnect
}

bool MessageToHost(NC_STACK_ypaworld *yw, uamessage_base *m, size_t size, bool reliable)
{
    if ( !g_netShared.Guest() || !yw->_netDriver )
        return false;
    const uint64_t host = yw->_netDriver->HostId();
    if ( !host || yw->_GameShell->noSent || !yw_NetSharedOutgoing(yw, m) )
        return false;
    return yw->_netDriver->SendTo(host, m, size, reliable);
}

int MessageToGuests(NC_STACK_ypaworld *yw, uamessage_base *m, size_t size, bool reliable)
{
    return MessageToAllBut(yw, NetSeats::kNone, m, size, reliable);
}

int MessageToAllBut(NC_STACK_ypaworld *yw, int exceptSeat, uamessage_base *m, size_t size, bool reliable)
{
    if ( !g_netShared.Host() )
        return 0;
    int n = 0;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        if ( s != exceptSeat && ReachesWorld(s) && MessageToSeat(yw, s, m, size, reliable) )
            n++;
    return n;
}

size_t Receive(NC_STACK_ypaworld *yw, const uint8_t *p, size_t left, uint64_t conn, const std::string &senderName)
{
    RegisterBuiltins();
    const NetMsgCheck::SharedContext c = yw_NetSharedContext(yw, conn, p, true);
    NetMsgCheck::ControlView v;
    const NetMsgCheck::Verdict vd = NetMsgCheck::CheckControl(p, left, s_reg, c, &v);
    if ( vd.result != NetMsgCheck::OK )
    {
        s_dropped.Add(vd.result);
        CoopDiag::Event(CoopDiag::EV_REFUSED, left >= NetMsgCheck::kControlHeader ? (int)p[24] : -1, (int32_t)vd.result);
        if ( ++s_refusedLines <= 40 || (s_refusedLines % 200) == 0 )
            log_netlog("[SEATS] control message (kind %d) from %s (seat %d) dropped: %s\n", left >= NetMsgCheck::kControlHeader ? (int)p[24] : -1,
                       senderName.c_str(), c.senderSeat, NetMsgCheck::Why(vd.result));
        return vd.size;   // 0 when it could not be measured: the caller drops the rest of the packet
    }
    const int fromSeat = c.receiverIsHost ? c.senderSeat : NetSeats::kHostSeat;
    Inbound in;
    in.yw = yw;
    in.seat = fromSeat;
    in.conn = conn;
    in.binding = g_netShared.table.BindingOf(fromSeat);
    in.msg = v;
    Handler h = s_handlers[v.kind];
    if ( !h || !h(in) )
        return vd.size;   // framed right but its payload did not decode or did not apply: no credit for it
    if ( const NetMsgCheck::ControlKind *k = s_reg.Find(v.kind) )
        if ( !k->liveness )
            return vd.size;   // a kind that gives no credit (display only)
    // a control message that decoded and applied keeps its sender's seat alive (heartbeat answers above all: in the
    // lobby a guest may send nothing else)
    const uint32_t now = Now();
    g_netShared.table.Heard(fromSeat, now, yw->_updateMessage.gTime);
    if ( NetShared::Seat *r = g_netShared.SeatRec(NetSeats::WireSeat(fromSeat)) )
    {
        r->lastHeardWall = now;
        r->lastHeard = yw->_updateMessage.gTime;
    }
    return vd.size;
}

void Connected(NC_STACK_ypaworld *yw, uint64_t conn, const std::string &name)
{
    if ( !g_netShared.Host() )
        return;
    RegisterBuiltins();
    const bool running = g_netShared.loaded || yw->_isNetGameStarted;
    NetSeats::AdmitResult r;
    bool late = false;
    if ( running && g_netShared.table.SeatOf(conn) == NetSeats::kNone )
    {
        // the mission runs: the host's switch, a free seat and a mission in play decide (src/join_run.h AdmitDecide)
        int prefer = NetSeats::kNone;
        uint32_t participant = 0;
        const JoinRun::AdmitVerdict v = JoinRunNet::HostAdmission(yw, name, &prefer, &participant);
        if ( v == JoinRun::ADMIT_LATE )
        {
            r = g_netShared.table.AdmitLate(conn, name, Now(), prefer, participant);
            late = r.fresh;
        }
        else
            r.refusal = v == JoinRun::REFUSE_FULL ? NetSeats::REFUSE_FULL : NetSeats::REFUSE_IN_MISSION;
    }
    else
        r = g_netShared.table.Admit(conn, name, running, Now());
    if ( r.refusal != NetSeats::REFUSE_NONE )
    {
        // refused with a reason the joiner shows (src/net_join.h), then the connection is closed
        uamessage_refuse rf;
        rf.msgID = UAMSG_REFUSE;
        rf.owner = 0;
        rf.reason = r.refusal == NetSeats::REFUSE_FULL ? NetJoin::REFUSE_FULL : NetJoin::REFUSE_STARTED;
        if ( yw_NetSharedOutgoing(yw, &rf) && yw->_netDriver )
            yw->_netDriver->SendTo(conn, &rf, sizeof(rf), true);
        if ( yw->_netDriver )
            yw->_netDriver->KickIdLater(conn, 2000, r.refusal == NetSeats::REFUSE_FULL ? NC_STACK_windp::kKickFull
                                                                                    : NC_STACK_windp::kKickStarted);
        Note(r.refusal == NetSeats::REFUSE_FULL ? Locale::ADV_COOP_REFUSED_FULL : Locale::ADV_COOP_REFUSED_RUNNING, name, running);
        Log(fmt::sprintf("host: %s (connection %llx) refused: %s; seats %s", name, (unsigned long long)conn,
                         NetSeats::RefusalName(r.refusal), RosterLine()));
        return;
    }
    if ( !r.fresh )
        return;
    // a fresh binding: its round trip and traffic start from nothing (the seat's earlier player's are not its)
    s_rtt[r.seat] = 0;
    s_traffic.bytesTo[r.seat] = 0;
    s_traffic.messagesTo[r.seat] = 0;
    NetSeats::Slot &s = g_netShared.table.slots[r.seat];
    s.versionOk = true;   // the network library's join already compared the version (src/net_join.h)
    g_netShared.SyncSeats();
    Log(fmt::sprintf("host: %s (connection %llx) takes seat %d (generation %u, participant %u, joining%s); seats %s", name,
                     (unsigned long long)conn, r.seat, s.generation, s.participant, late ? " the running mission" : "", RosterLine()));
    Note(late ? Locale::ADV_JOIN_JOINING : Locale::ADV_COOP_JOINED, name, running);
    if ( late )
        JoinRunNet::HostAdmitted(yw, r.seat);   // provisional until its mission state is in
    CoopDiag::Event(CoopDiag::EV_SEAT_IN, r.seat, late ? 1 : 0);
    SendSeat(yw, r.seat);
    // a lobby join: the current selection (with its revision), to this newcomer only, before its installed data is
    // judged: it answers with its data checksum for exactly this mission (whatever the transport's session name told it).
    // Not to a friend admitted into the running mission: the lobby's selection is a lobby message (refused there, and
    // counted as an error in its diagnostics), the join itself names the mission, and back in the lobby every guest is
    // told the next mission with a new revision (HostSetMission)
    if ( !late )
        SendSelection(yw, r.seat);
    SendRoster(yw);
}

void Disconnected(NC_STACK_ypaworld *yw, uint64_t conn, const std::string &name, bool clean)
{
    if ( !g_netShared.Host() )
        return;
    const int seat = g_netShared.table.SeatOf(conn);
    if ( !NetSeats::GuestSeat(seat) )
        return;
    NetSeats::Slot &s = g_netShared.table.slots[seat];
    s.leftClean = s.leftClean || clean;
    if ( clean )
    {
        NetShared::Seat &r = g_netShared.seats[NetSeats::WireSeat(seat)];
        r.status = 3;   // left normally: no "connection lost" line
    }
    CoopDiag::Event(CoopDiag::EV_SEAT_OUT, seat, clean ? 1 : 0);
    Free(yw, seat, clean ? "it left" : "its connection closed");
    (void)name;
    SendRoster(yw);
}

void DataChecked(NC_STACK_ypaworld *yw, uint64_t conn, int level, uint32_t sum, bool match)
{
    if ( !g_netShared.Host() )
        return;
    const int seat = g_netShared.table.SeatOf(conn);
    NetSeats::Slot *s = g_netShared.table.At(seat);
    if ( !s || !NetSeats::GuestSeat(seat) )
        return;
    s->dataLevel = level;
    s->dataSum = sum;
    s->dataOk = match;
    if ( match && s->state == NetSeats::JOINING && s->late )
    {
        // a friend joining the running mission: checked, it builds the mission now (src/join_run_net.h)
        if ( level == g_netShared.level )
            JoinRunNet::HostChecked(yw, seat);
        return;
    }
    if ( match && s->state == NetSeats::JOINING && g_netShared.table.Move(seat, NetSeats::LOBBY) )
    {
        g_netShared.SyncSeats();
        Log(fmt::sprintf("host: seat %d (%s) checked (version and mission data): in the lobby; seats %s", seat, s->name, RosterLine()));
        SendSeat(yw, seat);
    }
}

void PhaseChanged(NC_STACK_ypaworld *yw, uint8_t phase)
{
    const uint8_t to = phase == NetShared::PHASE_MISSION ? NetSeats::MISSION
                     : phase == NetShared::PHASE_LOADING ? NetSeats::LOADING : NetSeats::LOBBY;
    // a seat still being checked when the mission starts does not hold the start up: it is refused as late
    if ( to != NetSeats::LOBBY && g_netShared.Host() )
        for ( int s = 1; s < NetSeats::kSeats; s++ )
            if ( g_netShared.table.slots[s].state == NetSeats::JOINING )
            {
                // a friend that connected in the same instant as GO: removed now and told the game has already started
                // (the reason rides on the disconnect, which survives the removal: src/windp.h KickIdNow)
                const uint64_t conn = g_netShared.table.slots[s].conn;
                Free(yw, s, "the mission started before its checks finished", 500, Locale::ADV_COOP_REFUSED_RUNNING,
                     NC_STACK_windp::kKickStarted);
                if ( conn && yw->_netDriver )
                    yw->_netDriver->KickIdNow(conn, NC_STACK_windp::kKickStarted);
            }
    for ( int s = 0; s < NetSeats::kSeats; s++ )
    {
        NetSeats::Slot &g = g_netShared.table.slots[s];
        if ( !g.Counted() || g.state == to )
            continue;   // (a friend still joining moves by its own steps: src/join_run_net.h)
        // the mission state only from loading; back to the lobby from either
        if ( to == NetSeats::MISSION && g.state == NetSeats::LOBBY )
            g_netShared.table.Move(s, NetSeats::LOADING);
        g_netShared.table.Move(s, to);
    }
    g_netShared.SyncSeats();
    if ( g_netShared.Host() )
        Log(fmt::sprintf("host: seats move to %s: %s", NetSeats::StateName(to), RosterLine()));
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() || !yw->_netDriver )
        return;
    RegisterBuiltins();
    const uint32_t now = Now();
    if ( g_netShared.Guest() )
        return;   // a guest's view of the host's silence: src/yw_net.cpp (the mission) and the transport (the lobby)

    // this machine is seat 0
    NC_STACK_windp *dp = yw->_netDriver;
    if ( dp->MyId() && g_netShared.table.slots[NetSeats::kHostSeat].conn != dp->MyId() )
    {
        g_netShared.table.BindHost(dp->MyId(), yw->_GameShell->netPlayerName, now);
        g_netShared.mySeat = NetSeats::WireSeat(NetSeats::kHostSeat);
        g_netShared.SyncSeats();
        Log(fmt::sprintf("host: this computer is seat 0 (%s)", yw->_GameShell->netPlayerName));
    }
    else if ( dp->MyId() )
        g_netShared.table.SetName(NetSeats::kHostSeat, yw->_GameShell->netPlayerName);
    g_netShared.table.slots[NetSeats::kHostSeat].lastHeardWall = now;

    // a seat whose connection is gone without a leave event (the event can be lost when the session closes), a lobby
    // or joining seat that went silent: freed, only that seat
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        NetSeats::Slot &g = g_netShared.table.slots[s];
        if ( g.state == NetSeats::FREE )
            continue;
        if ( g.state == NetSeats::LEAVING )
        {
            Free(yw, s, "it was leaving");
            continue;
        }
        if ( !dp->Connected(g.conn) )
        {
            Free(yw, s, "its connection is gone");
            continue;
        }
        if ( g.state == NetSeats::JOINING && now - g.admittedWall > NetSeats::kJoiningLimitMs )
        {
            Free(yw, s, "its checks did not finish in time", 500, g.late ? Locale::ADV_JOIN_FAILED_NOTE : -1);
            continue;
        }
        if ( (g.state == NetSeats::JOINING || g.state == NetSeats::LOBBY) && NetSeats::Silent(g, now, NetSeats::kLobbySilenceMs) )
        {
            Free(yw, s, "silent in the lobby", 500, -1, NC_STACK_windp::kKickTimedOut);
            continue;
        }
        // in the mission the silence limit is the game's own (net.kicktime, src/yw_net.cpp yw_netSharedCheckPlayers)
        // the seat message again until this connection acknowledges this generation
        if ( !g.seatAcked && now - g.seatSentWall >= 1000 )
            SendSeat(yw, s);
    }

    if ( now >= s_heartbeatNext )
    {
        s_heartbeatNext = now + NetSeats::kHeartbeatMs;
        uint8_t b[8];
        NetSeats::PutU32LE(b, ++s_heartbeatNonce);
        NetSeats::PutU32LE(b + 4, now);
        SendToGuests(yw, CK_HEARTBEAT, b, sizeof(b), false);
    }
    if ( g_netShared.table.revision != s_rosterSentRev || now >= s_rosterNext )
    {
        const bool changed = g_netShared.table.revision != s_rosterSentRev;
        SendRoster(yw);
        if ( changed )
            Log("host: roster " + RosterLine());
    }
}

void SayLeaving(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Guest() || !yw->_netDriver || !yw->_netDriver->IsConnected() )
        return;
    uint8_t b[4] = {0, 0, 0, 0};
    if ( SendToHost(yw, CK_LEAVE, b, sizeof(b), true) )
    {
        yw->_netDriver->FlushBroadcastBuffer();
        Log("guest: told the host this computer leaves");
    }
}

void TakeStagedSelection(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Guest() || !s_staged.Held() || !CoopPage::AcceptsLevelChange() )
        return;
    uint32_t level = 0, rev = 0;
    if ( !s_staged.Take(g_netShared.selectionRev, &level, &rev) )
    {
        Log("guest: the mission selection kept from outside the lobby is older than the one taken: dropped");
        return;
    }
    if ( !yw_NetSharedTakeSelection(yw, (int)level) )
        return;
    g_netShared.selectionRev = rev;
    Log(fmt::sprintf("guest: the mission selection kept from outside the lobby is taken now: mission %u (revision %u)", level, rev));
}

void Reset()
{
    s_traffic = Traffic();
    s_notes.clear();
    s_rosterSentRev = 0xffffffffu;
    s_rosterNext = 0;
    s_rosterTaken = 0;
    s_heartbeatNext = 0;
    s_refusedLines = 0;
    s_staged = CoopCampaign::StagedSelection();
    for ( uint32_t &r : s_rtt )
        r = 0;
}

} // namespace CoopControl
