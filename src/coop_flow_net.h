#ifndef UA_COOP_FLOW_NET_H
#define UA_COOP_FLOW_NET_H

// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (see
// src/coop_flow.h for what is taken and what is done differently).
//
// The engine side of the co-op session flow (src/coop_flow.h has the rules as data): the shared pause, the session kept
// between missions, restart and return to the lobby from the in-mission menu, the shared debriefing's transfer and the
// release of a seat that was left behind. Everything here is inert outside a shared session (g_netShared inactive):
// single player, Skirmish and versus never reach it.

#include <cstdint>
#include <string>
#include <vector>

#include "net_seats.h"

class NC_STACK_ypaworld;

namespace CoopFlowNet
{
// the control kinds (src/coop_flow.h) with their sizes, directions and phases; called once by the control channel's
// first use (idempotent)
void RegisterKinds();

// every network frame (the menu, the debriefing, the mission, the loading wait): pause resends, transfers, returns,
// the tally's roster
void Frame(NC_STACK_ypaworld *yw);
// after the frame's network messages are read: the host's END release deadline (an answer already received counts)
void AfterReceive(NC_STACK_ypaworld *yw);

// ---- the shared pause ----
bool Held();                                    // the simulation is held by the shared pause on this machine
uint32_t PauseRevision();                       // the shared pause revision here (the host's, or the newest a guest took)
bool PauseAvailable(NC_STACK_ypaworld *yw);     // a shared mission runs here (the pause rows and key work)
bool InSharedMission();                         // ... as far as the session flow knows (the menu's labels)
// Called on the game thread by Android before the XR event pump can go idle.
void HeadsetActive(bool active);
// a seat's headset notice as the chat brought it (src/coop_chat.cpp): away or back again; kept until the next mission
void NotePresence(int seat, bool away);
bool SeatAway(int seat);                        // that seat's last notice in this mission was "away"
// the host: the line for a guest seat whose connection was lost ("%s" its name): put down to this computer's headset
// having been off, or to the seat's last notice saying its headset was off, else the plain "connection lost"
int LostText(int seat);
void TogglePause(NC_STACK_ypaworld *yw);        // this player's pause action (key or menu row)
void DrawPause(NC_STACK_ypaworld *yw);          // "Paused by <player>" while held
void MissionStarted(NC_STACK_ypaworld *yw);     // the shared mission began here (BEGIN): a fresh pause, the tally's roster
void MissionStopped(NC_STACK_ypaworld *yw);     // the mission is being taken down
// every network mission frame, once the frame's hold is decided (test builds: the world's fingerprint is logged when a
// shared hold begins and when it ends, so every machine shows its world did not move while held)
void NoteHold(NC_STACK_ypaworld *yw, bool held);
#ifdef UA_TEST_HOOKS
// test builds, a guest: one of the host's world messages was applied here (its id, the host's stamp, its sender, this
// computer's game time): while held or between the resume and the next frame it is printed with where it comes from,
// and a hold's fingerprint is taken only after the host's messages sent before its hold are in (NoteHold); `changed`:
// the world's fingerprint moved with it (a message whose handler skipped it is printed as such and not counted)
void NoteWorldApplied(uint32_t msgId, uint32_t hostTime, const std::string &source, uint32_t gameTime, bool changed);
// ... whether such a message is watched now (held, or between the resume and the next frame), and the fingerprint
bool BoundaryWatched();
uint32_t WorldPrint(NC_STACK_ypaworld *yw);
#endif
// the snapshot hold while a friend joins (src/join_run_net.h), the host only: its own reason, apart from a player's pause
void SetSnapshotHold(NC_STACK_ypaworld *yw, bool on);
// the host: a resumed saved game held until its ready group entered (src/coop_save_net.h); the same hold on the wire
void SetResumeHold(NC_STACK_ypaworld *yw, bool on);
bool ResumeHeld();
bool SnapshotHeld();
// the host: a joiner's row in the kill tally's roster now (its commit); the pause state to that one seat now
void NoteRosterNow();
void HostSendPauseTo(NC_STACK_ypaworld *yw, int seat);
// the pause state as a baseline carries it (revision, hold reasons, actor seat), and a joiner's copy of it
void PauseForBaseline(uint32_t *rev, uint8_t *flags, uint8_t *actor);
void GuestSeedPause(NC_STACK_ypaworld *yw, uint32_t rev, uint8_t flags, uint8_t actor);
// the host: a late joiner's baseline to that seat in checked pieces (one at a time per seat); false = not started
bool HostStartBaseline(NC_STACK_ypaworld *yw, int seat, const std::vector<uint8_t> &bytes, uint32_t level, uint32_t start);
void HostStopBaseline(int seat);

// ---- the end of a mission ----
// the host's menu: restart this mission / return everyone to the lobby (the mission ends now on every machine)
bool HostMayTransition(NC_STACK_ypaworld *yw);
void HostRestart(NC_STACK_ypaworld *yw);
void HostReturn(NC_STACK_ypaworld *yw);
// the host, deciding the END: the result it carries (restart / return when asked from the menu, else `normal`) and
// the level a restart starts again (0 otherwise)
uint8_t HostEndResult(uint8_t normal, uint32_t *restartLevel);
// ... what it will be, without deciding it (nothing changes)
uint8_t HostEndResultPreview(uint8_t normal);
// the host, right before the END goes out: the shared report frozen and its transfers started to every ending seat
// (the summary first: it is sent before the END on the same channel; the full report after it)
void HostSendReports(NC_STACK_ypaworld *yw);
void HostEndSent();                             // ... the END is out: the full reports go from now on
// the host: a seat answered the END (also after the host is back in its lobby: until then the same END is sent to it
// again from the lobby, and a seat that has not answered after kEndLimitMs is released with the reason)
void NoteEndAck(int seat, const NetSeats::Binding &b, uint32_t serial);
// a guest accepted a start (LOAD): the previous start's report key, staged report and transfers are gone
void StartAccepted(NC_STACK_ypaworld *yw);
// a guest took the host's END for (level, mission number) with this result
void GuestEndTaken(NC_STACK_ypaworld *yw, uint32_t level, uint32_t mission, uint8_t result, uint32_t endSerial);
// the mission is being taken down: is the session kept (everyone back in the lobby, no reconnect)? Then KeepSession
// replaces the network cleanup. ShowsDebriefing: the debriefing follows (not after a restart or return).
bool KeepsSession(NC_STACK_ypaworld *yw);
void KeepSession(NC_STACK_ypaworld *yw);
bool ShowsDebriefing();
// the last mission's end on this machine: its result (src/coop_flow.h EndResult; 0 none) and a restart's level
uint8_t LastResult();
uint32_t LastRestartLevel();
bool SessionKept();                             // the last mission end kept the session (until the next start)

// ---- the lobby after a mission ----
void GuestBackInLobby(NC_STACK_ypaworld *yw);   // a guest is back in its lobby: CK_RETURNED until the host answers
bool SeatReturned(int seat);                    // the host: that seat's guest is back in its lobby after the last end
bool SeatWasInEnd(int seat);                    // the host: that seat (its binding) was in the mission that ended
void ClearEnd();                                // the host: the ended mission's returns are no longer needed

// ---- seats left behind ----
// the host: the guest in `seat` is told why it is left behind (src/coop_flow.h Release), then its seat is freed and its
// connection closed a moment later (the message goes first)
void ReleaseSeat(NC_STACK_ypaworld *yw, int seat, uint8_t reason);
// a guest: the host left this computer behind (the reason's text id; 0 none). Taken once.
int TakeReleased(NC_STACK_ypaworld *yw);
// a guest: what it is shown when its connection to the host ended (`kind`: NC_STACK_windp::EndKind, as it was when the
// end was seen): the line in the mission (`mission`) or on the title and in the menus. "The host left" only when the
// host left; a host that let this computer go, removed it, left it behind or refused it says so
std::string GoneLine(NC_STACK_ypaworld *yw, int kind, bool mission);

// the session closed: nothing of it stays
void SessionEnd();
}

#endif
