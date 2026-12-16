#ifndef UA_STATION_TURN_GAME_H
#define UA_STATION_TURN_GAME_H

// The engine side of turning the Host Station (rules and messages: src/station_turn.h).
//
// In force (InForce) in a shared co-op mission whose manifest says On (the host and every guest), and in single player
// while the Options switch is on. Everywhere else, and whenever it is not in force, every hook returns at once and the
// station, its view and its guns run exactly as in 1998: versus never reaches any of it.
//
// The option: the host's choice lives in the session (Off at every new session) and travels in the campaign manifest
// (src/coop_manifest.h byte 62); it is taken for a mission at its start and fixed until its end. The single player
// switch is saved in the profile ("station_turning = on|off", off when missing).

#include <cstdint>
#include <string>
#include <vector>

#include "station_turn.h"

class NC_STACK_ypaworld;
class NC_STACK_yparobo;
struct update_msg;

namespace StationTurnGame
{

// ---- the session (co-op) ---------------------------------------------------------------------------------------------
void SessionReset();                       // a new shared session (or none): Off
uint8_t HostMode();                        // the host's choice (what its manifest carries)
bool HostSet(uint8_t mode, const char *why);   // false during a mission, for an unknown value or when it stays the same
uint8_t Shown();                           // the mission's while one runs, else the host's choice or the held manifest's
bool ShownKnown();                         // false: a guest that holds no manifest of the host's yet
std::string ModeText(int mode);            // "On" / "Off" in this computer's language
std::string PanelLine();                   // "Station turning: On" (empty: nothing to show)

// ---- single player -----------------------------------------------------------------------------------------------------
extern bool g_solo;                        // Options "Turn the Host Station" (single player; off by default)

// ---- a mission -------------------------------------------------------------------------------------------------------
void MissionStart(NC_STACK_ypaworld *yw);  // src/shared_play.cpp MissionStart: the host the manifest's, a guest its held one
void MissionStop(NC_STACK_ypaworld *yw);
// turning is in force for this world now (a shared mission on On, or single player with the switch on)
bool InForce(const NC_STACK_ypaworld *yw);

// ---- the station's update (the host, single player) -----------------------------------------------------------------
// The player looking from the station: true when its steer turns the station (then it does not turn the view); the steer
// goes to the helm. Called in the station's player update before its view turn.
bool TakeSteer(NC_STACK_yparobo *robo, float steer);
// one frame of the turn, after the flight's update in both of the station's updates
void Update(NC_STACK_yparobo *robo, update_msg *arg);

// ---- a guest -----------------------------------------------------------------------------------------------------------
// each frame after the world's update: the station eased to the host's heading; when this guest looks from the station
// its steer goes to the host. Returns true when the steer was taken (then the view does not turn by it).
bool GuestFrame(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, float steer, bool viewing);

// ---- the network ------------------------------------------------------------------------------------------------------
void RegisterKinds();
void Frame(NC_STACK_ypaworld *yw);                       // the host's state sent when due; test aids; the mission notice
void HostJoinCommitted(NC_STACK_ypaworld *yw, int seat); // a friend's join completed: the state at once
void SeatGone(int seat);                                 // a guest left: the helm it held is free at once

} // namespace StationTurnGame

#endif
