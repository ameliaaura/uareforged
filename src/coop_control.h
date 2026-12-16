#ifndef UA_COOP_CONTROL_H
#define UA_COOP_CONTROL_H

// 2026-12-03: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the host's
// roster is sent when it changes and again every few seconds, and a slot's previous player is released before the
// slot is reused. The message, its checks and the seat binding are this game's own (src/net_seats.h).
//
// The co-op control channel of a shared-station session (src/net_shared.h): one shared-only message id,
// UAMSG_COOP_CONTROL, carrying a kind, a version and an exact payload length behind the session's envelope
// (src/net_msgcheck.h CheckControl has the layout). It is known only while a shared session is active; ordinary
// versus never registers it, never sends it and drops it as an unknown id.
//
// The foundation's kinds:
//   CK_SEAT           host -> one guest  12 bytes  your seat (src/net_seats.h SeatMsg); every phase
//   CK_ROSTER         host -> guests     4..176    who sits where (src/net_seats.h EncodeRoster); every phase
//   CK_HEARTBEAT      host -> guests     8 bytes   u32 nonce, u32 host wall ms; every phase, every 2 s (unreliable)
//   CK_HEARTBEAT_ACK  guest -> host      8 bytes   the same two values back (unreliable)
//   CK_LEAVE          guest -> host      4 bytes   u8 reason (0 left the session), u8[3] 0; the host frees that seat
//                                                  only (a clean leave: no "connection lost" line) and disconnects it
//   CK_SEAT_ACK, CK_BEGIN, CK_END_ACK: see the enum below
// Every kind names the policy phases it is accepted in (src/net_msgcheck.h PB_*: joining, lobby, loading, mission,
// ending, as the receiver sees the sender's seat).
//
// Later co-op parts register their own kinds here with Register: one call says the kind's version, its payload size range,
// the phases it is accepted in, its direction and whether its mission field must be the current mission. Every
// message is measured and checked (direction, seat, phase, mission) BEFORE the handler runs; the handler gets the
// sender's seat from its connection, never from the bytes. Kind numbers are allocated below so they do not collide.

#include <cstddef>
#include <cstdint>
#include <string>

#include "net_msgcheck.h"
#include "net_seats.h"

class NC_STACK_ypaworld;
struct uamessage_base;

namespace CoopControl
{

enum Kind : uint8_t
{
    CK_NONE = 0,
    // foundation (src/coop_control.cpp)
    CK_SEAT = 1,
    CK_ROSTER = 2,
    CK_HEARTBEAT = 3,
    CK_HEARTBEAT_ACK = 4,
    CK_LEAVE = 5,
    CK_SEAT_ACK = 6,      // guest -> host  4 bytes  u32 generation: the seat message arrived (until then it is re-sent)
    CK_BEGIN = 7,         // host -> guest  16 bytes u32 station id, u8 seat mask, u8[3] 0, u32 start number, u32 start
                          //                         id (src/coop_flow.h; the one LOAD named): enter play now (every seat
                          //                         GO started reported loaded); re-sent every 250 ms until answered,
                          //                         version 3
    CK_END_ACK = 8,       // guest -> host  4 bytes  u32 end serial: the mission's end reached this guest
    CK_BEGIN_ACK = 9,     // guest -> host  4 bytes  u32 start number: this computer took that BEGIN (every copy answered)
    CK_SELECTION = 10,    // host -> guest  8 bytes  u32 level, u32 selection revision: the lobby's mission (an older
                          //                         revision arriving late changes nothing)
    CK_READY = 11,        // guest -> host  20 bytes u8 ready, u8 briefing id, u16 0, u32 selection revision, u32 READY
                          //                         revision, u32 briefing's mission, u32 campaign manifest held (0 when
                          //                         not ready): this guest's READY and briefing acknowledgement, tied to
                          //                         that selection, briefing and manifest (version 2)
    // 12..15: foundation reserve (session state and admission for join in progress: JOIN_HELLO, SESSION_STATE)
    // 16..23: four-seat lobby and flow (READY, START_PREPARE, LOADED, BEGIN, END, END_ACK, MAP_READY,
    //         RETURN_INTENT)
    // 24..27: lobby and flow: shared pause (PAUSE_INTENT, PAUSE_STATE), restart
    // 28..31: four-seat control (several leases, per-seat order results beyond GORDER/GRESULT; 30, 31 the Host
    //         Station's turn, src/station_turn.h)
    // 32..39: campaign map and briefing (MAP_STATE, POINTER_SEND, POINTER_STATE, BRIEF_STATE, BRIEF_ACK,
    //         CHAT_SEND, CHAT_LINE)
    // 40..51: world streams (SYNC_REQUEST, STREAM_OPEN, STREAM_PART, STREAM_ACK, SYNC_COMMIT, SYNC_CANCEL,
    //         DIGEST v2; 43, 44 pings in a mission, src/coop_ping.h)
    // 52..59: campaign manifests and presentation (PRESENCE, VIEW_REQUEST, STATION_STATE, STATION_LOG; 58 the seats that
    //         sit out the host's campaign, src/coop_manifest_net.h)
    // 60..63: test aids
    CK_FIRST_FREE = 6
};

// What a handler gets: the checked message and the sender's seat from its connection
struct Inbound
{
    NC_STACK_ypaworld *yw = nullptr;
    int seat = NetSeats::kNone;   // the sender's seat (a guest receiving: the host's, 0)
    uint64_t conn = 0;            // the sender's connection
    NetSeats::Binding binding;    // the sender's binding (connection + generation; the host's view)
    NetMsgCheck::ControlView msg; // kind, version, level, mission, payload (exactly msg.payloadBytes bytes)
};
// returns true when the payload decoded and was used (only then does the message count as hearing from the sender)
typedef bool (*Handler)(const Inbound &in);

// One kind: its rule and its handler. False when the kind is taken or the rule is not valid (src/net_msgcheck.h
// ControlRegistry::Register); the caller should treat that as a programming error.
bool Register(const NetMsgCheck::ControlKind &spec, Handler h);
const NetMsgCheck::ControlRegistry &Registry();

// ---- sending ----------------------------------------------------------------------------------------------------
// A control message of `kind` (its registered version) with `bytes` of payload. Level is the session's; mission is
// the current mission number (0 before a mission). The host sends to seats, a guest to the host only.
bool SendToSeat(NC_STACK_ypaworld *yw, int seat, uint8_t kind, const void *payload, uint16_t bytes, bool reliable = true);
int SendToGuests(NC_STACK_ypaworld *yw, uint8_t kind, const void *payload, uint16_t bytes, bool reliable = true);
// ... to the active guests only: admitted and counted (a friend still joining a running mission gets no world state)
int SendToActive(NC_STACK_ypaworld *yw, uint8_t kind, const void *payload, uint16_t bytes, bool reliable = true);
int SendToAllBut(NC_STACK_ypaworld *yw, int exceptSeat, uint8_t kind, const void *payload, uint16_t bytes, bool reliable = true);
bool SendToHost(NC_STACK_ypaworld *yw, uint8_t kind, const void *payload, uint16_t bytes, bool reliable = true);

// Any game message to one seat, to every guest, or to every guest but one, addressed by connection (never by name).
// It goes through the session's outgoing path (seat and phase bytes; a guest's world messages are held back there).
bool MessageToSeat(NC_STACK_ypaworld *yw, int seat, uamessage_base *m, size_t size, bool reliable);
int MessageToGuests(NC_STACK_ypaworld *yw, uamessage_base *m, size_t size, bool reliable);
int MessageToAllBut(NC_STACK_ypaworld *yw, int exceptSeat, uamessage_base *m, size_t size, bool reliable);
// the host: to one binding (nothing when that seat no longer holds it: a reply never reaches the next occupant)
bool MessageToBinding(NC_STACK_ypaworld *yw, const NetSeats::Binding &b, uamessage_base *m, size_t size, bool reliable);
bool SendToBinding(NC_STACK_ypaworld *yw, const NetSeats::Binding &b, uint8_t kind, const void *payload, uint16_t bytes,
                   bool reliable = true);
// the host: frees a guest seat (its lease, queued orders and receipts go) and disconnects that connection by id
void Detach(NC_STACK_ypaworld *yw, int seat, const char *why, int noteText, bool now = false,   // now: disconnect at once
            uint8_t kickReason = 0);   // told why on the disconnect (src/windp.h kKick*; 0: removed by the host)
// a guest: any game message to the host's connection
bool MessageToHost(NC_STACK_ypaworld *yw, uamessage_base *m, size_t size, bool reliable);

// ---- engine hooks (src/yw_net.cpp) -------------------------------------------------------------------------------
// One control message at p (left bytes in the packet); returns its size when it was measured (also when refused:
// the caller skips exactly it), 0 when it could not be measured (the rest of the packet is dropped).
size_t Receive(NC_STACK_ypaworld *yw, const uint8_t *p, size_t left, uint64_t conn, const std::string &senderName);

// The host: a transport connection appeared / went away (the network library's join and leave events, by id)
void Connected(NC_STACK_ypaworld *yw, uint64_t conn, const std::string &name);
void Disconnected(NC_STACK_ypaworld *yw, uint64_t conn, const std::string &name, bool clean);
// The host: a joining seat's data check came (match: it enters the lobby; else it is refused by the caller)
void DataChecked(NC_STACK_ypaworld *yw, uint64_t conn, int level, uint32_t sum, bool match);
// Every network frame, in the lobby and in the mission: the host's own seat, roster, heartbeats and the silence
// limit; a guest's silence limit for the host
void Frame(NC_STACK_ypaworld *yw);
// A guest leaves on purpose (the page's LEAVE, Exit Mission): the host learns it before the connection closes
void SayLeaving(NC_STACK_ypaworld *yw);
// The session's phase for seats changed (the start, the mission's end): every admitted seat moves with it
void PhaseChanged(NC_STACK_ypaworld *yw, uint8_t phase);
// a guest: the answer to the host's BEGIN, sent once this computer has started the mission (and to each repeat after)
void SendBeginAck(NC_STACK_ypaworld *yw);
// a guest in its lobby: a selection that came while it was elsewhere (a briefing, a start) is taken now when newer
void TakeStagedSelection(NC_STACK_ypaworld *yw);
// The session ends (reset); nothing of the table stays
void Reset();

// The per-recipient sends since the session began (bytes, messages) and by seat; for the bandwidth line
struct Traffic
{
    uint64_t bytesTo[NetSeats::kSeats] = {0};
    uint32_t messagesTo[NetSeats::kSeats] = {0};
};
const Traffic &Sent();
// the host: a guest seat's last heartbeat round trip in ms (0: none yet); for the local diagnostics (src/coop_diag.h)
uint32_t RoundTrip(int seat);

const char *KindName(uint8_t kind);

// The host: a line for the lobby about the seats (a player joined, left, was lost, a joiner was refused), oldest
// first; false when there is none. The page shows them (src/coop_page.cpp).
bool TakeNote(std::string *text);
// ... and the lines queued while a mission was loading or running: dropped when the host's lobby comes back, so a stale
// "... is joining the mission" does not replace the mission's result line (a join or a loss after the mission ended,
// while the host was still in its debriefing, stays); the count dropped
size_t DropMissionNotes();

} // namespace CoopControl

#endif
