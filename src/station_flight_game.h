#ifndef UA_STATION_FLIGHT_GAME_H
#define UA_STATION_FLIGHT_GAME_H

// The engine side of the Host Station's movement in a shared co-op campaign (rules: src/station_flight.h). Only in a
// shared-station session (src/net_shared.h): solo, Skirmish and versus never reach any of it (Flies() is false there and
// every hook keeps the 1998 path exactly).
//
// The option: the host's choice lives in the session (Teleports at every new session) and travels in the campaign
// manifest (src/coop_manifest.h byte 47) that every guest holds before READY and that a friend joining a running mission
// gets in its join. It is taken for a mission at its start and fixed until its end; a restart and a return to the map
// keep the session's choice. Nothing of it is written to any file.
//
// The flight (Flies only): only the host simulates it, for the shared station, in the station's own update (the player
// update while the host sits in the station, the other one while the host drives something else). The station's move
// order (the host's click, or a guest's order record, src/remote_orders.h ACT_BEAM) starts or redirects it; the
// station's place, height and heading reach every guest in the ordinary vehicle updates. While it flies the station keeps
// over terrain, buildings and other stations by itself (it looks ahead ten times a second) and the ordinary collision
// push is not used; it never goes through a gate it flies over, only one it stops on; its energy comes from the sector it
// stands in, as anywhere. When the guest whose order is in force leaves the session the station brakes to a stop where it
// is (the host is told); the shared pause stops the world and the flight with it.
//
// 2026-12-06: adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (the flight's motion, its look
// ahead and the gate rule; see src/station_flight.h).

#include <cstdint>
#include <string>
#include <vector>

#include "station_flight.h"
#include "vectors.h"

class NC_STACK_ypaworld;
class NC_STACK_yparobo;
struct update_msg;

namespace StationFlightGame
{

// ---- the session -------------------------------------------------------------------------------------------------
void SessionReset();                       // a new shared session (or none): Teleports
uint8_t HostMode();                        // the host's choice (what its manifest carries)
// the host's choice: false (nothing changes) during a mission, for an unknown value or when it stays the same
bool HostSet(uint8_t mode, const char *why);
// what this computer shows: the mission's while one runs, else the host's choice (host) or the held manifest's (guest)
uint8_t Shown();
bool ShownKnown();                         // false: a guest that holds no manifest of the host's yet (nothing shown)
std::string ModeText(int mode);            // "Flies" in this computer's language
std::string PanelLine();                   // "Station movement: Flies" (empty: nothing to show)

// ---- a mission -----------------------------------------------------------------------------------------------------
void MissionStart(NC_STACK_ypaworld *yw);  // src/shared_play.cpp MissionStart: the host the manifest's, a guest its held one
void MissionStop(NC_STACK_ypaworld *yw);
bool InMission();
uint8_t Mission();
extern bool g_flies;                       // a shared mission on Flies is running (the host and every guest)
inline bool Flies() { return g_flies; }

// ---- the host's flight (each false / nothing unless Flies() on the host) ----------------------------------------------
// the move order's checks at the point (StationFlight::Refusal)
uint8_t OrderCheck(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, double x, double z);
// a move order to `to` from seat `seat` (src/net_seats.h; 0 the host): the flight starts or turns there; true when it flies now
bool Order(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const vec3d &to, int seat);
// the seat whose move order the station's click path runs now (a guest's order record sets it around the call)
void SetOrderSeat(int seat);
int OrderSeat();
// this station's movement is the flight's (Flies, the host, the shared station)
bool Hosts(const NC_STACK_yparobo *robo);
// it has flown in this mission (the ordinary collision push stays off from then on)
bool Flown(const NC_STACK_yparobo *robo);
bool InAir(const NC_STACK_yparobo *robo);
// one frame of the flight, before the station's hover (wallow)
void Update(NC_STACK_yparobo *robo, update_msg *arg);
// Flies: the flying shared station's hull reaches into that sector (a building is never started under it, also where
// the station stopped near a sector's edge); false without Flies
bool HullOver(NC_STACK_ypaworld *yw, int cellX, int cellY);
// the gate's exit may run for this station now (not while it flies over the gate or still brakes on it)
bool GateMayTake(const NC_STACK_yparobo *robo);
// where the won state is saved from when the station leaves through a gate: its last take-off point that was not on a
// gate (as a beam saves from where it came from); false: none (it never flew this mission)
bool SavePlace(const NC_STACK_yparobo *robo, vec3d *at);
// a guest's seat left the session (src/coop_control.cpp): the flight it flies stops where it is
void SeatGone(NC_STACK_ypaworld *yw, int seat, const std::string &name);
// a saved co-op game (src/coop_save_net.h): the destination of the leg the host's station is flying now (false: it
// does not fly), and that leg flown on by the host after the saved game was loaded (false: nothing flies)
bool HostLeg(float *x, float *z);
bool ResumeLeg(NC_STACK_ypaworld *yw, float x, float z);

// the host's and every guest's network frame: a leg cancelled when the station is destroyed, the motion record sent
// (on every change reliably, again every second), test aids
void Frame(NC_STACK_ypaworld *yw);

// ---- late and concurrent orders (the host) --------------------------------------------------------------------------
// the flight revision in force (a guest: the one of the record it holds); a guest's fly order carries it
uint16_t Revision();
// a guest's fly order from `seat` (its number, its tag): 0 = it may run; 1 = given on an older revision (another
// player's order came first); 2 = older than that seat's last fly order (a late first send)
uint8_t OrderFence(int seat, uint32_t seq, uint16_t tag);

// ---- what every seat sees (the motion record, control kind 50: src/station_flight.h) -------------------------------
void RegisterKinds();                                            // (once, with the session's other kinds)
// the motion record in a friend's join snapshot (src/join_run_net.h extension kJoinExt): captured with the world's state
// and applied with it; u8 1 + the 20-byte record, or u8 0 (Teleports, nothing flown yet)
constexpr uint16_t kJoinExt = 50;
std::vector<uint8_t> JoinCapture(NC_STACK_ypaworld *yw);
bool JoinCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
void JoinApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
void HostJoinCommitted(NC_STACK_ypaworld *yw, int seat);         // a friend's join completed: the record at once
void HostRepairSent(NC_STACK_ypaworld *yw, uint64_t conn);       // a full update went to that connection: the record too
// the map's mark: the destination and the line for it ("Station: flying here", "... stopped, no safe route"); false:
// nothing to show now
bool MapMark(float *x, float *z, std::string *line);
// a guest looking from the station: the station's turn is taken off its view (as the host's own view); `viewing`
// false (looking from something else) seeds it anew
void GuestKeepView(NC_STACK_ypaworld *yw, NC_STACK_yparobo *r, bool viewing);
void GuestViewReset();

} // namespace StationFlightGame

#endif
