#ifndef UA_JOIN_RUN_NET_H
#define UA_JOIN_RUN_NET_H

// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (src/join_run.h says
// what is taken and what is done differently).
//
// The engine side of joining a running shared mission (src/join_run.h has the rules as data). Everything here is inert
// outside a shared session: single player, Skirmish and versus never reach it.
//
// The host, for each friend that connects while the mission runs (one served at a time):
//   1. admission: the host's switch, a free seat, the mission not ending; else refused with the reason. A late seat is
//      bound to its connection with a new generation and is PROVISIONAL: in no barrier, no world message reaches it
//      (the broadcast leaves it out, every targeted world send skips it), it cannot order or drive;
//   2. its version and mission data are checked as in the lobby; then it gets the LOAD of the running start (the same
//      start id) and builds the mission from its own files (the others play on);
//   3. its loaded receipt puts it in the queue; its turn comes when no other join holds the world and the host-wide
//      hold budget allows (src/join_run.h HoldBudget); until then it is told it waits, with the seconds expected;
//   4. its turn: the snapshot hold is claimed first (its own reason, apart from any player's pause), then the world is
//      taken in that very frame and sent to that seat alone in checked 1 KiB pieces (src/coop_flow.h XFER_BASELINE);
//      a world that cannot be represented refuses the join with the reason (the hold ends through the same cleanup);
//   5. the joiner stages every record, validates the whole model against its own mission, and only then applies it in
//      a fixed order (src/yw_net.cpp yw_JoinRunApply); any failure is a failed join before its BEGIN answer;
//   6. BEGIN; its answer commits the join in the receive step: counted from then on, a recipient of the world, its
//      debriefing row registered, a fresh drivers' revision and the pause state sent to it; the hold ends.
// The hold has a wall-clock limit (src/join_run.h kHoldLimitMs): past it the joiner is dropped with the reason and the
// hold ends for the others. A joiner whose seat goes away ends its join the same way; at the mission's end a joiner
// still provisional goes to the kept lobby (or is told why when the session closes).
//
// Why a hold and not a queue of the changes made during the transfer: with the world held from the capture until the
// joiner is in, nothing the host simulates changes in between, so the baseline is exactly the world the joiner enters,
// and every change after the hold reaches the joiner because it is a recipient by then. A queue would need a serial on
// every world message and a replay of them in order on the joiner (the world messages carry none today); the hold needs
// neither, and it lasts the transfer of a few hundred kilobytes on a local network (the level itself is built before
// the hold, while the others play).

#include <cstdint>
#include <string>
#include <vector>

#include "join_run.h"
#include "net_seats.h"

class NC_STACK_ypaworld;
struct uamessage_base;

namespace JoinRunNet
{
// ---- the host's switch: "Friends may join a running mission" (on by default; the host page and the in-mission menu) ----
bool AllowLate();
void SetAllowLate(NC_STACK_ypaworld *yw, bool on);

// the control kinds this part adds (the join status); once per session
void RegisterKinds();

// ---- the host ----
// a connection arrived while the mission is loading or running (src/coop_control.cpp Connected): admit it late or refuse
// it (with the reason); for a late admission *preferSeat / *participant say what a player who left this mission had
// (taken out of the mission's memory: src/join_run.h Returns)
JoinRun::AdmitVerdict HostAdmission(NC_STACK_ypaworld *yw, const std::string &name, int *preferSeat, uint32_t *participant);
// ... it took a late seat (bound to its connection, a new generation, provisional)
void HostAdmitted(NC_STACK_ypaworld *yw, int seat);
// a late seat's data check matched (DataChecked): it gets the LOAD now
void HostChecked(NC_STACK_ypaworld *yw, int seat);
// a guest of the lobby that resumes the host's saved game with it (src/coop_save_net.h; its seat was moved to a late,
// provisional LOADING seat at the start): now that the host's mission is in play it gets the LOAD of this start as a
// friend joining it does, and from its loaded receipt on the same steps (its turn is not held back by the hold budget:
// everybody of a resume enters right away, one after the other)
void HostResumeEnter(NC_STACK_ypaworld *yw, int seat);
// a provisional seat's loaded receipt (its station id and start id): it waits for its baseline
void HostLoaded(NC_STACK_ypaworld *yw, int seat, uint32_t station, uint32_t start);
// every network frame (the transport's admission state, the queue, the hold's limit, BEGIN again)
void HostFrame(NC_STACK_ypaworld *yw);
// the baseline transfer to that seat ended: staged (done) or refused (failed, reason src/coop_flow.h XR_*)
void HostBaselineAnswer(NC_STACK_ypaworld *yw, int seat, const NetSeats::Binding &b, bool done, uint8_t reason,
                        const std::string &why = std::string());   // why: a refusal's reason, as the answer carried it
// the joiner's answer to its BEGIN (src/coop_control.cpp OnBeginAck): the join commits right here, in the receive step
// (before any deadline or the mission's end is judged)
void HostBeginAck(NC_STACK_ypaworld *yw, int seat, const NetSeats::Binding &b, uint32_t serial);
// after the frame's messages are read: the join limits and the hold budget (an answer read this frame counts first)
void HostAfterReceive(NC_STACK_ypaworld *yw);
// a guest seat is being freed (called before the seat is released; `was` is its record): its join ends, and a player
// that leaves the mission is remembered for its return (one debriefing row)
void HostSeatGone(NC_STACK_ypaworld *yw, int seat, const NetSeats::Slot &was);
// the mission's end is about to go out: every joiner still provisional leaves the join (its transfer cancelled, in no
// ending barrier); with a kept session it goes to the lobby (`keep`), else it is told why and disconnected
void HostMissionEnding(NC_STACK_ypaworld *yw, bool keep);
// ... and the END itself: sent to those former joiners too, so their machines leave the loaded mission for the lobby
void HostMissionEndSent(NC_STACK_ypaworld *yw, uamessage_base *end, size_t size);
// a provisional seat (join in progress): no world message, no barrier, no order
bool Provisional(int seat);
// may a provisional seat send this message (msgID - UAMSG_BASE)?
bool ProvisionalMayOriginate(uint32_t offset);
// the host's journal of the mission (in play order): a building finished or started, a technology taken
void NoteBuilt(int x, int y, int building, int owner, uint16_t seq);
void NoteStarted(int x, int y, int building, int owner, uint16_t seq);
void NoteUpgrade(int x, int y, int upgrade, int owner);
// ... the technology part of it as it stands (a saved co-op game keeps it: src/coop_save_net.h)
std::vector<JoinRun::Tech> HostTechJournal();

// ---- the guest (the joiner) ----
// a shared start was accepted here; `late` = its LOAD said it is a late join (src/join_run.h kLoadLateBit)
void GuestStartAccepted(bool late);
// this start is a late join not yet committed: its BEGIN waits for the queue and the hold (JoinRun::LateBeginWaitMs)
bool GuestLateStart();
// a guest: why this computer refused the host's mission state of the current start ("" when it did not); Take: whether
// it did, then forgotten (the line on the title is shown once)
const std::string &GuestRefused();
bool TakeGuestRefused();
// the baseline arrived whole (level and start id as its OPEN named them): every record checked against this mission;
// true = staged, validated whole and its world part applied (while the host holds); false = refused, nothing applied
// (or, past validation, an apply that failed: this computer leaves the join)
bool GuestStage(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n, uint32_t level, uint32_t start);
// the start: may this computer start on the host's BEGIN (a late join only once its mission state is in)? Right after
// the session's play state started: the build numbers, regroup revision, drivers, pause and time origin
bool GuestMayBegin();
void GuestApplySession(NC_STACK_ypaworld *yw);
// this computer waits for its mission state (the waiting screen says so)
bool GuestReceiving();
void GuestNoteReceiving(bool on);
// ... what the waiting screen says (waiting for its turn, about N s / receiving the mission state)
std::string GuestWaitLine();

// the host's mission time at this computer's clock 0 of the mission (0 unless it joined a running mission): what the
// player sees as mission time is the local clock plus this; liveness and rendering keep the local clock
int32_t MissionTimeOrigin();
// a guest: ordinary world traffic is refused until this computer's late join committed (src/yw_net.cpp)
bool GuestFenced();

// ---- both ----
void MissionStarted(NC_STACK_ypaworld *yw);
void MissionStopped(NC_STACK_ypaworld *yw);
void SessionEnd();

// ---- super items in a shared mission (src/join_run.h SuperState) ----
// the host made a transition of super item `id` (called at the end of each transition): its active guests take it
void HostSuperChanged(NC_STACK_ypaworld *yw, int id);
// a guest in a shared mission makes no transition of its own: true = the transition asked for here is not made (only the
// host's message makes it)
bool SuperFollowsHost();

// ---- a later part's own state in the baseline (presence, station log, gauges) ----
// capture: the host's bytes for a joiner (empty: nothing); check: the joiner's test of those bytes (false refuses the
// whole baseline); apply: after the world is in place on the joiner. An id appears at most once in a baseline; a
// baseline with an id nobody registered here is refused.
typedef std::vector<uint8_t> (*ExtCapture)(NC_STACK_ypaworld *yw);
typedef bool (*ExtCheck)(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
typedef void (*ExtApply)(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
bool RegisterExtension(uint16_t id, ExtCapture capture, ExtCheck check, ExtApply apply);

// ---- the in-mission menu (the host's row: the switch) ----
bool MenuRowShown(NC_STACK_ypaworld *yw);
std::string MenuRowLabel();
void MenuRowClicked(NC_STACK_ypaworld *yw);
}

// ---- the world's records (src/yw_net.cpp: they use its full update, command id and station messages) ----
// The staged model: every record of a baseline decoded and sorted by kind. Nothing of it touches the world until the
// whole model was validated (yw_JoinRunValidate); then yw_JoinRunApply installs it in a fixed order.
struct JoinRunModel
{
    JoinRun::Header head;
    std::vector<JoinRun::Tech> tech;           // in capture order
    std::vector<JoinRun::Cell> cells;          // exactly one per sector, in index order
    std::vector<JoinRun::Power> power;         // the host's power station registry
    std::vector<JoinRun::Construct> builds;
    std::vector<uint32_t> stations;            // the stations alive on the host
    std::vector<std::vector<uint8_t>> updates; // one full update per listed station (aligned copies)
    std::vector<std::vector<uint8_t>> cmds;    // their command ids
    std::vector<uint8_t> pools;                // the shared station's pools (one station message)
    std::vector<JoinRun::Loose> loose;
    std::vector<JoinRun::Actor> actors;        // exactly one per tree actor and loose actor
    std::vector<JoinRun::Beam> beams;
    std::vector<JoinRun::Super> supers;        // exactly one per super item of the mission
    std::vector<JoinRun::Missile> missiles;    // projectiles on their carriers' lists (exploding ones: ids to retire)
    JoinRun::Watermark watermark;
    std::vector<uint8_t> occupancy;
    std::vector<std::pair<uint16_t, std::vector<uint8_t>>> exts;
    std::vector<uint32_t> unitIds;             // filled by the validation: every tree and loose actor
};

// the host: the world's records into `w` (false: it cannot be represented; *why says what, the join is refused)
bool yw_JoinRunCaptureWorld(NC_STACK_ypaworld *yw, JoinRun::Writer *w, std::string *why);
// the joiner: one record into the model (false: it does not decode or is not a kind a baseline carries)
bool yw_JoinRunStageRecord(NC_STACK_ypaworld *yw, const JoinRun::Record &r, JoinRunModel *m, std::string *why);
// the whole model against this computer's mission: counts, ranges, references between records, the final layout, no id
// in two trees, every required record (nothing is changed)
bool yw_JoinRunValidate(NC_STACK_ypaworld *yw, JoinRunModel *m, std::string *why);
// install it: technology (quietly, in order), sector layout and power stations, constructions, health and owners, the
// power values; the station trees (guns by mount) and command ids, loose actors, stations the host no longer has removed;
// targets, routes, motion and phase ages; station beams and super items; the pools. False = it could not be installed
// whole (the join fails: this computer leaves the mission)
bool yw_JoinRunApply(NC_STACK_ypaworld *yw, const JoinRunModel &m, std::string *why);
bool yw_JoinRunStationHere(NC_STACK_ypaworld *yw, uint32_t gid);
void yw_JoinRunKeepStations(NC_STACK_ypaworld *yw, const std::vector<uint32_t> &stations);
// a projectile id the mission state named as exploding on the host: a later message naming it is expected and asks for
// nothing (the joiner never built it); cleared with the mission
bool yw_JoinRunRetired(uint32_t id);
void yw_JoinRunForget();
// test builds: the world by category, as both sides compare it; each actor's targets (printed where they differ)
void yw_JoinRunCategories(NC_STACK_ypaworld *yw, std::vector<std::pair<std::string, uint32_t>> *out);
struct JoinRunTargetRow
{
    uint32_t id = 0;
    uint8_t primType = 0, secType = 0;
    uint32_t primUnit = 0, secUnit = 0;   // a unit's id (a sector target: its index)
    int32_t x = 0, z = 0;                 // the primary target's place, rounded as it travels
};
void yw_JoinRunTargetRows(NC_STACK_ypaworld *yw, std::vector<JoinRunTargetRow> *out);

#endif
