#ifndef ORDER_QUEUE_H_INCLUDED
#define ORDER_QUEUE_H_INCLUDED

#include <cstdint>
#include <string>
#include <vector>

// Orders as data: "station X: action, squad, target, type". Any source that is not the mouse (the computer
// teammate, the ally's answers to the player's requests, test scripts, later network guests) puts an order here.
// Each order runs through the station's own click path (NC_STACK_yparobo::doUserCommands) for the station it
// names, after the checks a click gets (the station is alive and owns the squad, the energy is there, the target is
// on the map and not a friend), and leaves a result: done, or refused with a reason. The mouse path is unchanged.
//
// The parser and the checks that need no world are in order_queue_parse.cpp (tests/order_queue_test.cpp).
//
// Text form (test scripts, logs):  <owner>:<action> <args>
//   6:move <squad> <x>-<y>            the squad to a sector (as a click on the map)
//   6:attack <squad> unit <gid>       the squad against a unit (as a click on it)
//   6:new <vehicle> <count> <x>-<y>   a new squad of <count> (1..8) vehicles of that type, sent to the sector
//   6:build <building> <x>-<y>        a building on that sector (as a build click)
//   6:beam <x>-<y>                    the station beams to that sector
//   6:aggr <squad> <level>            the squad's aggression, level 0..4 (as the keys 1..5)
// <squad> is the squad leader's unit id, or "first" (the station's first squad, for scripts that cannot know ids).

class NC_STACK_ypaworld;
class NC_STACK_ypabact;

namespace Orders
{
enum Action
{
    A_NONE = 0,
    A_MOVE,      // squad -> sector, or squad -> unit
    A_NEW,       // new squad: vehicle type, count, then sent to a sector
    A_BUILD,     // building type on a sector
    A_BEAM,      // the station to a sector
    A_AGGR,      // a squad's aggression
};

enum Source
{
    SRC_SCRIPT = 0,  // test scripts (may command any station)
    SRC_TEAMMATE,    // the computer teammate's link (only the allied computer station)
    SRC_REQUEST,     // the ally answering a player's request (only the allied computer station)
};

enum Intent
{
    I_NONE = 0,
    I_ATTACK,    // the target sector must still be an enemy's
    I_DEFEND,    // the target sector must still be a friend's
    I_EXPAND,    // the target sector must still be not a friend's
};

enum Why
{
    WHY_OK = 0,
    WHY_NO_STATION,    // no live station of that owner
    WHY_NOT_ALLOWED,   // this source may not command that station
    WHY_NO_SQUAD,      // no such squad, or not this station's
    WHY_PLAYER_SQUAD,  // the squad was made by the human player (never commanded from here)
    WHY_TARGET,        // the target is not on the map, gone, or a friend
    WHY_ENERGY,        // not enough energy (above the reserve, for the teammate)
    WHY_TYPE,          // that vehicle or building type is not available to this station
    WHY_BLOCKED,       // the click path refused it (no room, too far, a build already running, already beaming)
    WHY_QUEUE_FULL,    // too many orders waiting
    WHY_STALE,         // older than its limit when it came to run
    WHY_COUNT
};

const char *WhyName(Why w);  // "energy", "unknown_id", ... (the teammate link's words)

struct Order
{
    int owner = 0;           // the station's owner
    Action act = A_NONE;
    uint32_t squad = 0;      // squad leader's unit id (A_MOVE, A_AGGR); 0 with squadFirst
    bool squadFirst = false; // "first": the station's first squad
    bool squadNewest = false;// "newest": the station's most recently made squad (test scripts)
    int sx = -1, sy = -1;    // target sector
    uint32_t unit = 0;       // target unit id (A_MOVE on a unit)
    int type = -1;           // vehicle type (A_NEW), building type (A_BUILD)
    int count = 1;           // A_NEW: 1..8
    int level = 0;           // A_AGGR: 0..4
    int source = SRC_SCRIPT;
    int reserve = 0;         // energy the order may not spend below (the teammate's reserve; 0 = none)
    int tag = 0;             // the caller's number, given back with the result
    uint32_t stationGid = 0; // the exact station (its unit id); 0 = the live station of `owner` (test scripts only)
    int intent = I_NONE;     // what the target must still be when the order runs (the teammate's candidates)
    int decidedT = -1;       // game time the order was decided (the snapshot's time); -1 = now
    int maxAgeMs = 0;        // refused as stale when older than this when it runs (0 = no limit)
    int mission = -1;        // set by Push: the mission it belongs to (orders never outlive their mission)
    // what the target was when the order was offered, checked again when it runs (-1 / 0 = not checked)
    uint32_t targetGid = 0;  // the advertised unit (an enemy station): still alive, in the target sector, seen
    int targetOwner = -1;    // the sector's owner then
    int targetPurpose = -1;  // the sector's purpose then (an enemy power station, a free build site)
};

struct Result
{
    int tag = 0;
    int source = SRC_SCRIPT;
    Order order;
    Why why = WHY_OK;
    uint32_t made = 0;       // A_NEW: the new squad leader's unit id
    int units = 0;           // A_NEW: vehicles actually made
    bool ok() const { return why == WHY_OK; }
};

// --- no world needed (order_queue_parse.cpp) ---
bool Parse(const std::string &line, Order *out, std::string *err); // the text form above; false + reason
std::string Format(const Order &o);                                   // back to the text form
int AggrLevelValue(int level);                                        // 0..4 -> 0, 25, 50, 75, 100 (keys 1..5)
bool ShapeOk(const Order &o, std::string *err);                       // ranges and fields per action

// The click's rules for one station, without the world (the engine part gathers the facts; tests feed them).
// Sector purposes as in cellArea (yw.h; checked there by static_assert).
enum { PURPOSE_NONE = 0, PURPOSE_CONSTRUCTING = 1, PURPOSE_POWERSTATION = 2, PURPOSE_BUILDINGS = 3,
       PURPOSE_TECHUPGRADE = 4, PURPOSE_GATECLOSED = 5, PURPOSE_GATEOPENED = 6, PURPOSE_TECHDEACTIVE = 7,
       PURPOSE_STOUDSON = 8 };
// a build click (NC_STACK_ypaworld::UserActBuildCheck): the sector's owner, the distance to the station in sectors,
// its purpose, a build of this owner running, several builds allowed, a network game
Why BuildRule(int cellOwner, int stationOwner, int dx, int dy, int purpose, bool buildRunning, bool multiBuild, bool net);
// a beam click (NC_STACK_ypaworld::ypaworld_func64__sub21__sub3), in its order: sight, construction, distance >= 100,
// cost <= beam battery (minus the reserve), no other station there, ground height span <= 800, 1500 from the map edge
Why BeamRule(bool seen, int purpose, float dist, int cost, int battery, int reserve, bool otherStation, float heightSpan,
             float x, float z, float mapX, float mapY);
int BeamCost(float dist, int purpose, int cellOwner, int stationOwner); // the click's dist^2 / 230.4 (0 to a gate / own power station)
// the target sector still is what the order was for (intent), seen as now by the station's side
bool StillFits(int intent, bool cellFriendly, int cellOwner);
bool Expired(const Order &o, int now);                                // older than maxAgeMs (or from the future)
// the target is still what was offered: the advertised unit there and seen, the sector's owner and purpose unchanged
bool TargetStill(const Order &o, int cellOwner, int cellPurpose, bool unitThereAndSeen);
// the player's "hold" refuses the teammate's and the requests' attacks, expansions and beams when they run
bool HeldBack(const Order &o, bool holdOn);
// the one id in `after` that is not in `before` (the click path's new squad leader); 0 when not exactly one
uint32_t NewLeader(const std::vector<uint32_t> &before, const std::vector<uint32_t> &after);

// --- the world (order_queue.cpp) ---
enum { QUEUE_MAX = 8 };
bool Push(const Order &o);                             // false (and a WHY_QUEUE_FULL result) when full
void Run(NC_STACK_ypaworld *yw);                       // once per world update, before the units move
Result Execute(NC_STACK_ypaworld *yw, const Order &o); // now (the same checks); used by Run
std::vector<Result> TakeResults();                     // results since the last call, oldest first
void Clear();                                          // mission start or teardown: queued orders are dropped
void SetHold(bool on);                                 // the player's hold for the allied station (see HeldBack)
void Cancel(int source);                               // drop the queued orders of one source (its link went)
int PendingOf(int source);
size_t Pending();

// The station for an owner (alive), or NULL
NC_STACK_ypabact *Station(NC_STACK_ypaworld *yw, int owner);
// what a station's side sees now: the sector in its (shared) sight, and for a unit also not hidden from that side
bool SideSeesCell(int viewMask, int owner);
bool SideSees(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u, int owner);
// UA_TEST_HOOKS: UA_ORDERS="<game s>:<order>;<game s>:<order>;..." pushes each order at that game time
void ScriptUpdate(NC_STACK_ypaworld *yw);
}

#endif
