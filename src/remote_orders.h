#ifndef REMOTE_ORDERS_H_INCLUDED
#define REMOTE_ORDERS_H_INCLUDED

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

// Orders from a shared-station guest (COOP-PLAN.md §3.1). In a shared host station game the host simulates the
// world; a guest's interface clicks are not executed on the guest. Each click becomes one ORDER record (below) that
// goes to the host. The host checks it against its live world and runs it through the station's own click path
// (NC_STACK_yparobo::doUserCommands, the same call a local click reaches), so energy, path finding and refusals are
// the click's own. The host answers with one RESULT record: accepted, or refused with a reason the guest shows as a
// message-log line (text ids 705-713).
//
// Nothing here is active until the network side binds it: IsGuest() and IsHost() are false, every hook returns at
// once, and campaign, skirmish and versus run exactly as before.
//
// ---- Binding (the network side calls these, on the game's main thread) -------------------------------------------
//   Guest machine:
//     RemoteOrders::BindGuest(send, ctx)       from now on the interface's orders are sent with send(bytes, len, ctx)
//                                              (false = not taken: the order is not tracked, no answer awaited)
//                                              and not executed here; RemoteOrders::IsGuest() is true
//     RemoteOrders::DeliverResult(yw, b, n)    bytes of one RESULT record from the host (shows a refusal line)
//     RemoteOrders::UnbindGuest()              the session ended (the interface executes locally again)
//   Host machine:
//     RemoteOrders::BindHost(reply, ctx)       guests' orders are accepted from now on; each answer goes out with
//                                              reply(seat, bytes, len, ctx) to that seat only
//     RemoteOrders::DeliverOrder(seat, b, n)   bytes of one ORDER record from seat 1..MAX_SEAT (the seat id from the
//                                              message header, never from the record). Queued, run in arrival order
//                                              at the next order point of the world update
//     RemoteOrders::SeatGone(seat)             that guest left: its queued orders are dropped
//     RemoteOrders::UnbindHost()               the session ended
//   What the transport must guarantee (this file trusts it for these and checks everything else):
//     - the seat passed to DeliverOrder is the seat of the authenticated connection the bytes came on, never a number
//       read from the packet; one connection, one seat
//     - DeliverResult only gets bytes from the bound host's connection (results from any other peer are dropped before)
//     - traffic of an earlier mission or session is not delivered: drop packets from before the current mission start
//       (MissionReset clears the queues, but a late packet after it would count for the new mission)
//     - the byte spans passed to send / reply live only during the call: copy them before returning if they are sent
//       later; the spans given to DeliverOrder / DeliverResult are read during the call only
//     - all calls on the game's main thread (or serialised with it)
//   Both: RemoteOrders::MissionReset() at mission start and teardown (yw.cpp calls it; queues, rate limits, sequence
//   numbers and squad claims are per mission).
//
// ---- Records (version 1, little-endian, fixed size; RemoteOrders::Encode*/Decode*) --------------------------------
//   ORDER, 48 bytes
//     0  u8   version (1)                  1  u8   kind (1 = order)
//     2  u8   action (Action below)        3  u8   aggression value (ACT_AGGR: 0, 25, 50, 75, 100; else 0)
//     4  u32  seq: the guest's order number (echoed in the result; 0 is not used)
//     8  u32  squad: the squad leader's unit id (_gid), 0 = none
//     12 u32  unit: the target unit's id (ACT_ATTACK_UNIT), 0 = none
//     16 u16  sector x                     18 u16  sector y          (0xFFFF = none)
//     20 u16  type: vehicle (ACT_NEW_SQUAD, ACT_ADD_UNIT) or building (ACT_BUILD), 0xFFFF = none
//     22 u16  route tag (the waypoint clicks; 0 for every other action): the route the click was decided on, as the
//             guest saw it (1..0x7FFF: src/coop_targets.h RouteTag) or, with bit 15, "as my route click with these low 15
//             bits of its seq left it" (the next click of the same hold); 0 = not checked (a test loopback)
//     24 f64  point x   32 f64 point y   40 f64 point z              (IEEE-754 bits; finite, |v| <= 1e6; the
//             engine's own double precision, so the host places a unit exactly where the click did)
//   RESULT, 12 bytes
//     0  u8   version (1)   1 u8 kind (2 = result)   2 u8 action (echo)   3 u8 why (Why below)
//     4  u32  seq (echo)    8 u32 made: the new squad leader's unit id (ACT_NEW_SQUAD accepted), else 0
//   A record of another length, version, kind, action or why, a field an action does not use that is not "none",
//   or a field it needs that is missing or out of range, is refused whole. Unit and squad ids are network-stable
//   unit ids, never pointers; the host looks every id up in its own world when the order runs.
//
// ---- What a guest may order (version 1) --------------------------------------------------------------------------
//   squad to a map point / sector, squad against a unit, new squad (vehicle type, position), a vehicle added to a
//   squad, the five waypoint clicks, a squad's aggression, a building (type, sector next to the station), the
//   station's beam (a point in a sector: the host works out the landing height and the price itself, never from the
//   record), one bank of the station's fill mode on or off, and a squad list regroup (split off, merge, make leader).
//   Every player gives every station order (four-seat control): the host checks each one in its own world when it
//   runs (energy, place, the mission's rules, beam and gate rules) and answers accepted or why not. Orders of several
//   players run one at a time on the host, in arrival order, each seat with its own budget per frame. Making a squad
//   from a box selection is not an order: on a guest it is refused locally.
//   ACT_FILL value: bit 0..3 the bank (1 vehicles, 4 the station's life, 8 the beam; exactly one), bit 7 on (1) or off
//   (0): setting a bank, not toggling it, so two players changing different banks at once both keep their change and a
//   repeat changes nothing.
//   ACT_REGROUP: squad = the unit dragged, unit = the squad it goes to (0 when none), value = what (Regroup below).

class NC_STACK_ypaworld;
class NC_STACK_ypabact;
struct update_msg;

namespace RemoteOrders
{
enum : uint8_t { VERSION = 1 };
enum : uint8_t { KIND_ORDER = 1, KIND_RESULT = 2 };
enum : size_t { ORDER_BYTES = 48, RESULT_BYTES = 12 };
enum : uint16_t { NONE16 = 0xFFFF };
enum { MAX_SEAT = 7 };   // guests are seats 1..7; seat 0 is the host's own interface

enum Action : uint8_t
{
    ACT_NONE = 0,
    ACT_MOVE = 1,         // squad -> map point in a sector (DOACTION_2 with a sector)
    ACT_ATTACK_UNIT = 2,  // squad -> unit (DOACTION_2 with a unit)
    ACT_NEW_SQUAD = 3,    // vehicle type at a point (DOACTION_ADD_UNIT1)
    ACT_ADD_UNIT = 4,     // vehicle type at a point, joins the squad (DOACTION_ADD_UNIT2)
    ACT_WP_BEGIN = 5,     // the waypoint clicks (DOACTION_WP_*), squad + map point
    ACT_WP_ADD = 6,
    ACT_WP_CYCLE = 7,     // squad only
    ACT_WP_AFTER = 8,
    ACT_WP_APPEND = 9,
    ACT_AGGR = 10,        // squad's aggression (the keys 1..5 / the squad list's bar)
    ACT_BUILD = 11,       // a building of `type` in sector sx, sy (the station's build click, DOACTION_6)
    ACT_BEAM = 12,        // the station beams to the point in sector sx, sy (DOACTION_10; the host's height and price)
    ACT_FILL = 13,        // one bank of the station's fill mode on or off (value, above)
    ACT_REGROUP = 14,     // a squad list regroup (value: Regroup)
    ACT_COUNT
};

enum Why : uint8_t
{
    WHY_OK = 0,
    WHY_ENERGY = 1,       // not enough energy at the moment it ran
    WHY_SQUAD = 2,        // the squad is gone (dead, not the shared station's, never existed)
    WHY_TARGET = 3,       // the target is gone (unit dead or unseen, sector off the map) or not a valid target
    WHY_NOT_ALLOWED = 4,  // not allowed for guests (build, beam; the host is not taking orders)
    WHY_TOO_MANY = 5,     // too many orders from this seat (rate limit or queue)
    WHY_BLOCKED = 6,      // the click path could not carry it out (no route, no room)
    WHY_TYPE = 7,         // that vehicle is not available to the station
    WHY_NO_STATION = 8,   // the shared station is gone or not in a mission
    WHY_UNIT_LIMIT = 9,   // the level's unit limit is reached
    WHY_PLACE = 10,       // not a place for it (a building: next to the station, not an enemy's, not a gate; a beam: no
                          // level ground, too close, at the map's edge, an enemy station there)
    WHY_BUSY = 11,        // a building is already under way (the mission allows one at a time) or the station moves
    WHY_UNSEEN = 12,      // the station's side does not see that sector (nothing more is said about it)
    WHY_FORBIDDEN = 13,   // this mission does not allow it (the building is not available to the station)
    WHY_NO_LEADER = 14,   // a leader alone cannot leave its squad: its other units could not get a new leader
    WHY_ROUTE = 15,       // a route click: the squad's route is no longer the one the click was decided on (or the
                          // guest did not know it yet); nothing changed
    // the station's move order on Flies (src/station_flight.h)
    WHY_FLY_STALE = 16,   // another player's newer flight order is in force (or this seat's newer one ran already)
    WHY_FLY_CLOSE = 17,   // too close for a flight
    WHY_FLY_SITE = 18,    // the landing site (a seen sector) is under construction or another side's station is there
    WHY_COUNT
};

// ACT_REGROUP values: what the squad list's drag (or the "make leader" key) meant, decided on the guest from its own
// list and re-checked on the host against the live tree
enum Regroup : uint8_t
{
    RG_NONE = 0,
    RG_SPLIT_ONE = 1,     // the unit leaves its squad and leads a new one
    RG_SPLIT_TAIL = 2,    // the unit and the ones after it in its squad leave and form a new squad (it leads)
    RG_MERGE_ONE = 3,     // the unit joins squad `unit`
    RG_MERGE_TAIL = 4,    // the unit and the ones after it (its whole squad when it leads) join squad `unit`
    RG_PROMOTE = 5,       // the unit becomes its squad's leader
    RG_COUNT
};
// fill mode banks (the station's energy panel)
enum : uint8_t { FILL_VEHICLE = 1, FILL_LIFE = 4, FILL_BEAM = 8, FILL_ON = 0x80 };

struct Order
{
    uint8_t action = ACT_NONE;
    uint8_t value = 0;            // ACT_AGGR
    uint32_t seq = 0;
    uint32_t squad = 0;
    uint32_t unit = 0;
    uint16_t sx = NONE16, sy = NONE16;
    double px = 0.0, py = 0.0, pz = 0.0;
    uint16_t type = NONE16;
    uint16_t tag = 0;             // the waypoint clicks: the route tag (above); ACT_BEAM on Flies: the flight revision
                                  // it was given on (src/station_flight.h OrderTag), else 0
};

struct Result
{
    uint8_t action = ACT_NONE;
    uint8_t why = WHY_OK;
    uint32_t seq = 0;
    uint32_t made = 0;
};

// what a decode refused (for logs and tests)
enum DecodeError
{
    DEC_OK = 0,
    DEC_LENGTH,
    DEC_VERSION,
    DEC_KIND,
    DEC_ACTION,
    DEC_FIELD,     // a field out of range, or used / missing against the action's shape
    DEC_WHY,
};
const char *DecodeErrorName(DecodeError e);
const char *ActionName(uint8_t a);   // "move", "attack", ... (logs)
const char *WhyName(uint8_t w);      // "ok", "energy", ... (logs)

// --- no world needed (remote_orders_codec.cpp; tests/remote_orders_test.cpp) ---
// the action's shape: which fields it needs and which must be "none"
DecodeError CheckShape(const Order &o);
// false (and nothing written) when the order does not fit its shape
bool EncodeOrder(const Order &o, std::vector<uint8_t> *out);
DecodeError DecodeOrder(const uint8_t *data, size_t len, Order *out);
bool EncodeResult(const Result &r, std::vector<uint8_t> *out);
DecodeError DecodeResult(const uint8_t *data, size_t len, Result *out);

// per-seat rate limit: a bucket of `burst` orders, refilled one per `refillMs` of game time (defaults: the execution
// limit, 10 at once and one more every 200 ms)
struct RateGate
{
    enum { BURST = 10, REFILL_MS = 200 };
    int burst, refillMs;
    int tokens[MAX_SEAT + 1];
    int lastMs[MAX_SEAT + 1];
    explicit RateGate(int burst_ = BURST, int refillMs_ = REFILL_MS) : burst(burst_), refillMs(refillMs_) { Reset(); }
    void Reset();
    bool Take(int seat, int nowMs);   // false = refused (too many)
};

// one diagnostic line at most every `periodMs` (game time); the lines held back in between are counted and handed to
// the next line that is allowed. Peers can send any number of bad packets: their log lines must not follow that number.
struct LogGate
{
    int periodMs;
    int last;
    long held;
    explicit LogGate(int periodMs_ = 10000) : periodMs(periodMs_) { Reset(); }
    void Reset();
    bool Allow(int nowMs, long *heldBefore);   // true = print now (heldBefore = lines held back since the last one)
};

// A guest's New Squad in flight (the guest's interface): the click puts the interface in Add mode, which would pick the
// newest EXISTING squad while the new one does not exist on the guest yet. While this holds, that automatic pick waits;
// the acknowledged leader is selected once it is in the guest's world, unless the player picked a squad meanwhile.
struct NewSquadWait
{
    enum { TIMEOUT_MS = 15000 };   // an answer that never comes ends the wait (game time)
    bool active = false;
    uint32_t seq = 0;      // the New Squad order it waits for
    uint32_t leader = 0;   // its leader's unit id, once the host accepted it
    int since = 0;
    enum Step { NOTHING = 0, SELECT, RELEASE };
    void Sent(uint32_t seq_, int now) { active = true; seq = seq_; leader = 0; since = now; }
    // accepted: wait for the leader; refused: the wait ends (there is no squad to wait for)
    void Result(uint32_t seq_, uint8_t why, uint32_t made);
    // each frame: the leader is in the guest's squad list / the player picked a squad himself. SELECT = select the
    // leader now (and Add mode, as the local click ends up); RELEASE = stop holding, select nothing (both end the wait)
    Step Frame(bool leaderPresent, bool playerPicked, int now);
    bool Holds() const { return active; }
    void Clear() { active = false; seq = leader = 0; }
};

// "last order wins" for a squad ordered from several seats: who ordered each squad last
struct Claims
{
    std::map<uint32_t, int> last;
    // records `seat` for `squad`; returns the seat that held it before when that was another seat, else -1
    int Note(uint32_t squad, int seat);
    void Clear() { last.clear(); }
};

// What the host found in its world for one order, gathered when it runs (remote_orders.cpp); Check decides on it
struct Facts
{
    bool station = false;        // the shared station is alive and normal
    bool squad = false;          // the named squad is the station's own squad leader, alive
    bool routeActive = false;    // that squad has a route now (route flag on, 1..32 waypoints)
    bool sectorOnMap = false;    // the named sector is a game sector of this map
    bool targetAlive = false;    // ACT_ATTACK_UNIT: the unit exists and is alive
    bool targetSeen = false;     //   seen by the station's side now
    bool targetFriendly = false; //   the station's own or an ally's
    bool targetPickable = false; //   the interface's picker would offer it: not being made, not beaming, not a missile
    bool typeEnabled = false;    // the vehicle type exists and the station may make it
    bool unitLimit = false;      // the level's unit limit is reached (counted just before this order)
    int cost = 0;                // the vehicle's energy, as the click computes it (with this order's unit count)
    int battery = 0;             // the station's vehicle battery now
    double createDist = 0.0;     // the new vehicle's place, from the station's centre
    double createReach = 0.0;    // the farthest the click's creation search can put that vehicle from it (CreateReach)
    int createSpot = 0;          // what the place is (SpotKind: open, to lift onto the ground, under a roof, too deep)
    double createY = 0.0;        // the height the host makes the vehicle at (the place's own, or lifted onto the ground)
    // ACT_BUILD (the build click's rules, NC_STACK_ypaworld::UserActBuildCheck, for the shared station)
    bool buildEnabled = false;   // the building exists and this mission lets the station build it
    bool cellSeen = false;       // the station's side sees the sector (build and beam)
    int cellOwner = 0;
    int stationOwner = 0;
    int dx = 0, dy = 0;          // the sector's distance from the station's sector
    int purpose = 0;             // the sector's purpose (cellArea::PT_*: 1 constructing, 4 tech, 5/6 gates, 7, 8)
    bool buildRunning = false;   // a building of the station's side is under way
    bool multiBuild = false;     // the mission allows several at once
    bool netGame = true;
    int buildCost = 0;           // round(price factor * building energy), as the click
    int buildBattery = 0;        // the station's vehicle battery now
    bool drivenInCell = false;   // a player drives a unit in that sector now (the host's own or a guest's lease):
                                 // nothing is built over a driver (the host's placement check refuses it too)
    // ACT_BEAM (the beam click's rules, NC_STACK_ypaworld::ypaworld_func64__sub21__sub3, at the order's point)
    bool landingSectorOk = true; // the point lies in the claimed sector by the engine's own position-to-sector rule
                                 // (World::PositionToSectorID): every other beam fact is about that sector
    bool stationMoving = false;  // the station beams already (or is not in its normal state)
    bool gateExit = false;       // the station's gate exit has begun (its countdown after landing on an open gate)
    bool groundFound = false;    // the 7 x 7 probe found ground around the point
    float beamDist = 0.0f;       // from the station to the point (on the host's ground)
    int beamCost = 0;            // dist^2 / 230.4, 0 to an open gate or the station's own power station
    int beamBattery = 0;         // the station's beam battery now
    bool otherStation = false;   // another side's station stands in that sector
    float heightSpan = 0.0f;     // the probe's highest minus lowest ground
    float mapX = 0.0f, mapY = 0.0f;   // the map's length in world units
    // ACT_BEAM in a shared mission on Flies (src/station_flight.h): the order flies the station there; its own checks
    bool flies = false;
    uint8_t fly = 0;             // StationFlight::Check's verdict at the order's point (FLY_OK = 0)
    // ACT_REGROUP: the host's verdict on the live tree (RegroupFacts, remote_orders.cpp): WHY_OK or the reason
    uint8_t regroup = WHY_OK;
};
// a fill order's value is one known bank, with or without "on"
bool FillValueOk(uint8_t value);
// a shared station may not beam while it stands on an open gate: its exit begins there (also on the frame after landing,
// before its first gate update has started the countdown); a closed gate, or a countdown value left from an earlier
// gate while the station stands elsewhere, does not block a beam
inline bool GateExitBlocksBeam(bool shared, bool onOpenGate) { return shared && onOpenGate; }
// a squad leader may leave its squad alone (a merge of the leader only) only when the members it leaves behind get a
// new leader: the engine promotes a non-UFO member when there is one, and a UFO only in place of a UFO leader
// (ypabact.cpp sb_0x493984); otherwise the members would hang one level too deep, out of every lookup
inline bool LeaderReplaceable(bool leaderUfo, int liveMembers, int liveNonUfoMembers)
{
    return liveMembers == 0 || leaderUfo || liveNonUfoMembers > 0;
}
// the build click's rules on these facts (WHY_OK = may be built there)
uint8_t BuildCheck(const Facts &f);
// the beam click's rules on these facts (WHY_OK = the station may beam there), the point's x, z
uint8_t BeamCheck(const Facts &f, double x, double z);
// the same order on Flies: the point in its sector, then the flight's own checks (WHY_OK = it may fly there)
uint8_t FlyCheck(const Facts &f);
// The click's creation search (yw_MouseFindCreationPoint) puts the vehicle at viewer + C^T * v, where
//   v = L * (n + s * (cos t, sin t, 0)),  L = vehicle radius * 4 + 200,  n = the pointer's direction (sx, sy, 1) / |..|
//   with sx, sy in [-1, 1], s = 0, 0.1, .. < 1 (float steps: up to 1), t = 0, 0.349, .. < 2 pi,
// and C the view rotation with the screen's aspect correction (row 0 times cW, row 1 times cH, GFXEngine's rule:
// 1 and 1 below 1.4 : 1, cW growing and cH shrinking for wider screens). PickerReachFactor is the largest |C^T v| / L
// over all of that, for screens up to MAX_ASPECT : 1 (wider than 32:9): pointer anywhere on the screen, sideways
// step along or against the pointer's own offset. The search reaches that far on the widest such screen and never
// farther; the host does not know the guest's screen, so a narrower guest's points can be accepted a little past
// its own maximum, never past this one.
const double MAX_ASPECT = 4.0;
double PickerReachFactor();
// the farthest a guest's click can place that vehicle from the station's centre: the viewer's largest distance from
// the station's centre (its own viewer offset, or a station gun the player sits in) + PickerReachFactor * L, + 1
double CreateReach(double vehicleRadius, double viewerOffset);
// The place a guest's creation search found, in the host's world (y grows downwards). The 1998 search can return a
// place a little under the ground when it looks down near the station (its ray misses the terrain there); the local
// game would make the vehicle inside the ground. The host lifts such a place straight up onto the ground, and refuses
// it only under a building or too deep:
//   topY      the topmost surface at that x/z (ground or building), terrainY the ground there without buildings (the
//             highest sector floor at that spot)
//   SPOT_OPEN  above the topmost surface: made where it is
//   SPOT_LIFT  under it, the topmost surface is the ground (within ROOF_TOLERANCE of terrainY), and the lift to
//              topY - (radius + LIFT_MARGIN) is at most LiftLimit(radius) = radius * 4 + 200 (the search's own step)
//   SPOT_ROOF  under it and the topmost surface is a building (more than ROOF_TOLERANCE above the ground)
//   SPOT_DEEP  under the ground by more than the lift limit
enum SpotKind { SPOT_OPEN = 0, SPOT_LIFT, SPOT_ROOF, SPOT_DEEP };
const double ROOF_TOLERANCE = 30.0;
const double LIFT_MARGIN = 10.0;
double LiftLimit(double radius);
int SpotPlan(double y, double topY, double terrainY, double radius, double *madeY);
// the level's unit limit for a network game (the click's sb_0x4d3d44 test), on a count made just before the order
bool UnitLimitReached(bool netGame, uint32_t limitType, uint32_t limit, uint32_t count);
// the map point lies in the named sector (a click's point and sector come from the same pointer position)
bool PointInSector(const Order &o, double sectorLength);
// Which of the queued orders run this frame (the host): walking them in arrival order (seats[i] = the seat of the
// i-th queued order), at most perSeat of one seat and at most total in all; the others wait for the next frame in
// their place. One busy seat never uses up the turn of the others. Returns the indices, in arrival order.
std::vector<size_t> FairPick(const std::vector<int> &seats, int perSeat, int total);
// the host's checks for one decoded order, in this order: action list, station, squad, route (add and loop
// waypoint clicks), sector and point, vehicle type, unit limit, energy, place (reach, then SpotPlan: open or liftable), target
// unit. WHY_OK = may run through
// the click path.
uint8_t Check(const Order &o, const Facts &f);

// --- the world (remote_orders.cpp) ---
// returns false when the order could not be taken (then it is not counted as sent: no answer is awaited)
typedef bool (*SendFn)(const uint8_t *data, size_t len, void *ctx);
typedef void (*ReplyFn)(int seat, const uint8_t *data, size_t len, void *ctx);

void BindGuest(SendFn send, void *ctx);
void UnbindGuest();
bool IsGuest();
void BindHost(ReplyFn reply, void *ctx);
void UnbindHost();
bool IsHost();

void DeliverOrder(int seat, const uint8_t *data, size_t len);
void DeliverResult(NC_STACK_ypaworld *yw, const uint8_t *data, size_t len);
void SeatGone(int seat);
void MissionReset();

// The hooks (yw.cpp at the order point, yw_game_ui.cpp). Each does nothing unless bound.
// Before the station's click path runs: on a guest, the pending interface order in `msg` is turned into a record,
// handed to the sink and taken out of `msg` (user_action cleared); returns true when it did. On a host, the host's
// own order is noted as seat 0 (last order wins).
bool BeforeUserCommands(NC_STACK_ypaworld *yw, update_msg *msg);
// After the station's click path: the host runs the guests' queued orders in arrival order and answers each.
void HostRun(NC_STACK_ypaworld *yw);
// The squad list's aggression bar and keys 1..5: on a guest the change becomes an order (returns true: do not apply
// it here); else false (apply it as before).
bool GuestAggression(NC_STACK_ypaworld *yw, NC_STACK_ypabact *squad, int value);
// The squad list's automatic pick in create / add mode (yw_game_ui.cpp sub_4C40AC): true on a guest while its New Squad
// is in flight (the newest existing squad must not be picked meanwhile); false when not bound.
bool GuestHoldsAutoPick();
// The energy panel's fill mode buttons on a guest: the bank set on or off becomes an order (returns true: the caller
// shows the change on its own panel only); false when not a guest (apply it as before).
bool GuestFill(NC_STACK_ypaworld *yw, int bank, bool on);
// The squad list's drag and the "make leader" key on a guest: the regroup becomes an order (true: do not change the
// squads here; the host's reorganisation comes back to every machine); false when not a guest.
bool GuestRegroup(NC_STACK_ypaworld *yw, NC_STACK_ypabact *unit, NC_STACK_ypabact *into, uint8_t what);
// The host's own squad list drag of a leader alone onto another squad, in a shared session: refused (with a line) when
// the members it leaves behind could not get a new leader; false when allowed or not a shared host.
bool HostRefusesLeaderMerge(NC_STACK_ypaworld *yw, NC_STACK_ypabact *leader);
// Interface actions that are not orders (making a squad from a box selection): on a guest they are refused here
// with a "not allowed for guests" line; returns true = do not do it.
bool GuestRefusesLocal(NC_STACK_ypaworld *yw);

// UA_TEST_HOOKS: UA_RORD_LOOP=1 binds both sides in-process in a solo mission (the player's clicks go capture ->
// encode -> decode -> check -> execute -> result); UA_RORD_SCRIPT="<s>:<click>;..." makes clicks at game seconds from the mission start (see
// remote_orders.cpp); on a shared station's guest the script's clicks go to the host. Both do nothing in a release build.
void TestFrame(NC_STACK_ypaworld *yw);
#ifdef UA_TEST_HOOKS
// test aid: one order of `seat` checked and run on the host now (as HostRun runs it), its answer sent; the reason
uint8_t TestRunNow(NC_STACK_ypaworld *yw, int seat, Order o);
#endif
}

#endif
