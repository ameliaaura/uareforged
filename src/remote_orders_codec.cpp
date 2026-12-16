// Guest order records (remote_orders.h): the wire format, the shape of each action, the per-seat rate limit and the
// "last order wins" claims. No engine; unit tests in tests/remote_orders_test.cpp.
#include "remote_orders.h"
#include "station_flight.h"

#include <climits>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace RemoteOrders
{
namespace
{
const double POINT_LIMIT = 1.0e6;
const uint16_t SECTOR_LIMIT = 256;   // no map is that large; the host checks the real map

void Put8(std::vector<uint8_t> &b, uint8_t v) { b.push_back(v); }
void Put16(std::vector<uint8_t> &b, uint16_t v)
{
    b.push_back((uint8_t)(v & 0xFF));
    b.push_back((uint8_t)(v >> 8));
}
void Put32(std::vector<uint8_t> &b, uint32_t v)
{
    for ( int i = 0; i < 4; i++ )
        b.push_back((uint8_t)((v >> (8 * i)) & 0xFF));
}
void PutD(std::vector<uint8_t> &b, double d)
{
    uint64_t u;
    memcpy(&u, &d, 8);
    Put32(b, (uint32_t)(u & 0xFFFFFFFFu));
    Put32(b, (uint32_t)(u >> 32));
}
uint16_t Get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t Get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
double GetD(const uint8_t *p)
{
    const uint64_t u = (uint64_t)Get32(p) | ((uint64_t)Get32(p + 4) << 32);
    double d;
    memcpy(&d, &u, 8);
    return d;
}

bool PointOk(double v) { return std::isfinite(v) && std::fabs(v) <= POINT_LIMIT; }
bool Zero(double v)
{
    uint64_t u;
    memcpy(&u, &v, 8);
    return u == 0;   // exactly +0.0: an unused point carries no bits at all
}

enum Need { NO = 0, YES = 1 };
struct Shape
{
    uint8_t squad, unit, sector, point, type;
};
// per action: which fields it carries (everything else must be "none")
const Shape SHAPES[ACT_COUNT] = {
    /* NONE        */ {NO, NO, NO, NO, NO},
    /* MOVE        */ {YES, NO, YES, YES, NO},
    /* ATTACK_UNIT */ {YES, YES, NO, NO, NO},
    /* NEW_SQUAD   */ {NO, NO, NO, YES, YES},
    /* ADD_UNIT    */ {YES, NO, NO, YES, YES},
    /* WP_BEGIN    */ {YES, NO, YES, YES, NO},
    /* WP_ADD      */ {YES, NO, YES, YES, NO},
    /* WP_CYCLE    */ {YES, NO, NO, NO, NO},
    /* WP_AFTER    */ {YES, NO, YES, YES, NO},
    /* WP_APPEND   */ {YES, NO, YES, YES, NO},
    /* AGGR        */ {YES, NO, NO, NO, NO},
    /* BUILD       */ {NO, NO, YES, YES, YES},
    /* BEAM        */ {NO, NO, YES, YES, NO},
    /* FILL        */ {NO, NO, NO, NO, NO},
    /* REGROUP     */ {YES, NO, NO, NO, NO},   // unit: required for the merges, 0 otherwise (CheckShape)
};
}

const char *DecodeErrorName(DecodeError e)
{
    switch ( e )
    {
    case DEC_OK: return "ok";
    case DEC_LENGTH: return "length";
    case DEC_VERSION: return "version";
    case DEC_KIND: return "kind";
    case DEC_ACTION: return "action";
    case DEC_FIELD: return "field";
    case DEC_WHY: return "why";
    }
    return "?";
}

const char *ActionName(uint8_t a)
{
    static const char *const names[ACT_COUNT] = {"none", "move", "attack", "new", "add", "wp_begin", "wp_add",
                                                 "wp_cycle", "wp_after", "wp_append", "aggr", "build", "beam",
                                                 "fill", "regroup"};
    return a < ACT_COUNT ? names[a] : "?";
}

const char *WhyName(uint8_t w)
{
    static const char *const names[WHY_COUNT] = {"ok", "energy", "squad_gone", "target_gone", "not_allowed",
                                                 "too_many", "blocked", "type", "no_station", "unit_limit",
                                                 "place", "busy", "unseen", "forbidden", "no_leader", "route",
                                                 "fly_stale", "fly_close", "fly_site"};
    return w < WHY_COUNT ? names[w] : "?";
}

DecodeError CheckShape(const Order &o)
{
    if ( o.action == ACT_NONE || o.action >= ACT_COUNT )
        return DEC_ACTION;
    const Shape &s = SHAPES[o.action];
    if ( o.seq == 0 )
        return DEC_FIELD;
    if ( (o.squad != 0) != (s.squad == YES) )
        return DEC_FIELD;
    if ( o.action == ACT_REGROUP )
    {
        // the merges name the squad the unit goes to; the others name none
        const bool merge = o.value == RG_MERGE_ONE || o.value == RG_MERGE_TAIL;
        if ( o.value == RG_NONE || o.value >= RG_COUNT || (o.unit != 0) != merge || o.unit == o.squad )
            return DEC_FIELD;
    }
    else if ( (o.unit != 0) != (s.unit == YES) )
        return DEC_FIELD;
    const bool hasX = o.sx != NONE16, hasY = o.sy != NONE16;
    if ( hasX != hasY || hasX != (s.sector == YES) )
        return DEC_FIELD;
    if ( hasX && (o.sx >= SECTOR_LIMIT || o.sy >= SECTOR_LIMIT) )
        return DEC_FIELD;
    if ( s.point == YES )
    {
        if ( !PointOk(o.px) || !PointOk(o.py) || !PointOk(o.pz) )
            return DEC_FIELD;
    }
    else if ( !Zero(o.px) || !Zero(o.py) || !Zero(o.pz) )
        return DEC_FIELD;
    if ( (o.type != NONE16) != (s.type == YES) )
        return DEC_FIELD;
    if ( o.tag != 0 && !(o.action >= ACT_WP_BEGIN && o.action <= ACT_WP_APPEND) &&
         !(o.action == ACT_BEAM && StationFlight::TagIsFlight(o.tag)) )
        return DEC_FIELD;   // a route tag belongs to the waypoint clicks only; a flight revision to the station's move
    if ( o.action == ACT_AGGR )
    {
        if ( o.value > 100 || o.value % 25 != 0 )
            return DEC_FIELD;
    }
    else if ( o.action == ACT_FILL )
    {
        if ( !FillValueOk(o.value) )
            return DEC_FIELD;
    }
    else if ( o.action == ACT_REGROUP )
        ;   // checked above
    else if ( o.value != 0 )
        return DEC_FIELD;
    return DEC_OK;
}

bool EncodeOrder(const Order &o, std::vector<uint8_t> *out)
{
    if ( !out || CheckShape(o) != DEC_OK )
        return false;
    std::vector<uint8_t> b;
    b.reserve(ORDER_BYTES);
    Put8(b, VERSION);
    Put8(b, KIND_ORDER);
    Put8(b, o.action);
    Put8(b, o.value);
    Put32(b, o.seq);
    Put32(b, o.squad);
    Put32(b, o.unit);
    Put16(b, o.sx);
    Put16(b, o.sy);
    Put16(b, o.type);
    Put16(b, o.tag);
    PutD(b, o.px);
    PutD(b, o.py);
    PutD(b, o.pz);
    *out = b;
    return true;
}

DecodeError DecodeOrder(const uint8_t *data, size_t len, Order *out)
{
    if ( !data || len != ORDER_BYTES )
        return DEC_LENGTH;
    if ( data[0] != VERSION )
        return DEC_VERSION;
    if ( data[1] != KIND_ORDER )
        return DEC_KIND;
    if ( data[2] == ACT_NONE || data[2] >= ACT_COUNT )
        return DEC_ACTION;
    Order o;
    o.action = data[2];
    o.value = data[3];
    o.seq = Get32(data + 4);
    o.squad = Get32(data + 8);
    o.unit = Get32(data + 12);
    o.sx = Get16(data + 16);
    o.sy = Get16(data + 18);
    o.type = Get16(data + 20);
    o.tag = Get16(data + 22);
    o.px = GetD(data + 24);
    o.py = GetD(data + 32);
    o.pz = GetD(data + 40);
    const DecodeError e = CheckShape(o);
    if ( e != DEC_OK )
        return e;
    if ( out )
        *out = o;
    return DEC_OK;
}

static DecodeError CheckResult(const Result &r)
{
    if ( r.action == ACT_NONE || r.action >= ACT_COUNT )
        return DEC_ACTION;
    if ( r.why >= WHY_COUNT )
        return DEC_WHY;
    if ( r.seq == 0 )
        return DEC_FIELD;
    // a new squad's leader only with an accepted new squad
    if ( r.made != 0 && !(r.action == ACT_NEW_SQUAD && r.why == WHY_OK) )
        return DEC_FIELD;
    return DEC_OK;
}

bool EncodeResult(const Result &r, std::vector<uint8_t> *out)
{
    if ( !out || CheckResult(r) != DEC_OK )
        return false;
    std::vector<uint8_t> b;
    b.reserve(RESULT_BYTES);
    Put8(b, VERSION);
    Put8(b, KIND_RESULT);
    Put8(b, r.action);
    Put8(b, r.why);
    Put32(b, r.seq);
    Put32(b, r.made);
    *out = b;
    return true;
}

DecodeError DecodeResult(const uint8_t *data, size_t len, Result *out)
{
    if ( !data || len != RESULT_BYTES )
        return DEC_LENGTH;
    if ( data[0] != VERSION )
        return DEC_VERSION;
    if ( data[1] != KIND_RESULT )
        return DEC_KIND;
    Result r;
    r.action = data[2];
    r.why = data[3];
    r.seq = Get32(data + 4);
    r.made = Get32(data + 8);
    const DecodeError e = CheckResult(r);
    if ( e != DEC_OK )
        return e;
    if ( out )
        *out = r;
    return DEC_OK;
}

bool PointInSector(const Order &o, double L)
{
    if ( o.sx == NONE16 || o.sy == NONE16 )
        return false;
    const double m = 1.0;
    return o.px >= o.sx * L - m && o.px <= (o.sx + 1) * L + m && -o.pz >= o.sy * L - m && -o.pz <= (o.sy + 1) * L + m;
}

double PickerReachFactor()
{
    static double k = -1.0;
    if ( k >= 0.0 )
        return k;
    // the screen shapes up to MAX_ASPECT : 1: no correction below 1.4 : 1 (cW = cH = 1), else cW = 1 / (0.57145 (1 + 1/a)) and
    // cH = 1 / (0.428575 (a + 1)) (GFXEngine::...SetResolution); cW grows towards 1.75 for very wide screens
    std::vector<std::pair<double, double>> corr = {{1.0, 1.0}};
    for ( double a = 1.4; a <= MAX_ASPECT; a *= 1.01 )
        corr.push_back({1.0 / ((double)(float)1.1429 * 0.5 * (1.0 + 1.0 / a)), 1.0 / ((double)(float)0.85715 * 0.5 * (a + 1.0))});
    corr.push_back({1.0 / ((double)(float)1.1429 * 0.5 * (1.0 + 1.0 / MAX_ASPECT)),
                    1.0 / ((double)(float)0.85715 * 0.5 * (MAX_ASPECT + 1.0))});
    double best = 0.0;
    for ( int iy = -20; iy <= 20; iy++ )
        for ( int ix = -20; ix <= 20; ix++ )
        {
            const double sx = ix / 20.0, sy = iy / 20.0;
            const double nl = std::sqrt(sx * sx + sy * sy + 1.0);
            const double nx = sx / nl, ny = sy / nl, nz = 1.0 / nl;
            for ( int ks = 0; ks <= 10; ks++ )
            {
                const double sd = ks / 10.0;
                for ( int kt = 0; kt < 19; kt++ )
                {
                    const double t = kt * 0.349;
                    const double vx = nx + sd * std::cos(t), vy = ny + sd * std::sin(t), vz = nz;
                    for ( const auto &c : corr )
                    {
                        const double d = std::sqrt(c.first * c.first * vx * vx + c.second * c.second * vy * vy + vz * vz);
                        if ( d > best )
                            best = d;
                    }
                }
            }
        }
    // the sideways angle steps by 0.349 and the pointer can sit between the grid points: allow the last bit
    k = best * 1.001;
    return k;
}

double CreateReach(double r, double viewerOffset)
{
    if ( !(r >= 0.0) || !(viewerOffset >= 0.0) )
        return 0.0;
    return viewerOffset + PickerReachFactor() * (r * 4.0 + 200.0) + 1.0;
}

double LiftLimit(double r)
{
    return r >= 0.0 ? r * 4.0 + 200.0 : 0.0;
}

int SpotPlan(double y, double topY, double terrainY, double r, double *madeY)
{
    if ( madeY )
        *madeY = y;
    if ( !std::isfinite(y) || !std::isfinite(topY) || !std::isfinite(terrainY) || !(r >= 0.0) )
        return SPOT_DEEP;
    if ( y < topY )
        return SPOT_OPEN;
    if ( topY < terrainY - ROOF_TOLERANCE )
        return SPOT_ROOF;   // the surface above is well over the ground: a building
    const double lifted = topY - (r + LIFT_MARGIN);
    if ( y - lifted > LiftLimit(r) )
        return SPOT_DEEP;
    if ( madeY )
        *madeY = lifted;
    return SPOT_LIFT;
}

bool UnitLimitReached(bool net, uint32_t limitType, uint32_t limit, uint32_t count)
{
    return net && limitType == 0 && limit <= count;
}

std::vector<size_t> FairPick(const std::vector<int> &seats, int perSeat, int total)
{
    std::vector<size_t> out;
    std::vector<int> ran(MAX_SEAT + 1, 0);
    for ( size_t i = 0; i < seats.size() && (int)out.size() < total; i++ )
    {
        const int st = seats[i];
        if ( st < 0 || st > MAX_SEAT || ran[st] >= perSeat )
            continue;
        ran[st]++;
        out.push_back(i);
    }
    return out;
}

bool FillValueOk(uint8_t v)
{
    const uint8_t bank = v & 0x7F;
    return bank == FILL_VEHICLE || bank == FILL_LIFE || bank == FILL_BEAM;
}

// the 1998 build click's tests, in its order (UserActBuildCheck), after what the mission allows and what the side sees
uint8_t BuildCheck(const Facts &f)
{
    if ( !f.buildEnabled )
        return WHY_FORBIDDEN;
    if ( !f.cellSeen )
        return WHY_UNSEEN;
    if ( f.buildCost < 0 || f.buildCost > f.buildBattery )
        return WHY_ENERGY;
    if ( f.cellOwner && f.cellOwner != f.stationOwner )
        return WHY_PLACE;                                   // not owned
    if ( f.drivenInCell )
        return WHY_PLACE;                                   // a player drives a unit there
    const int ax = f.dx < 0 ? -f.dx : f.dx, ay = f.dy < 0 ? -f.dy : f.dy;
    if ( (ax == 0 && ay == 0) || ax > 1 || ay > 1 )
        return WHY_PLACE;                                   // too close / too far
    if ( f.purpose == 1 || (!f.multiBuild && f.buildRunning) )
        return WHY_BUSY;                                    // a building is under way
    if ( f.purpose == 4 || f.purpose == 5 || f.purpose == 6 || f.purpose == 8 || (f.purpose == 7 && f.netGame) )
        return WHY_PLACE;                                   // never built over (tech, gates, Stoudson)
    return WHY_OK;
}

// the 1998 beam click's tests, in its order (ypaworld_func64__sub21__sub3), at the order's point on the host's ground
uint8_t BeamCheck(const Facts &f, double x, double z)
{
    if ( !f.landingSectorOk )
        return WHY_TARGET;                                  // the point is not in the sector it names
    if ( f.stationMoving || f.gateExit )
        return WHY_BUSY;
    if ( !f.cellSeen )
        return WHY_UNSEEN;
    if ( f.purpose == 1 )
        return WHY_PLACE;                                   // under construction
    if ( !(f.beamDist >= 100.0f) )
        return WHY_PLACE;                                   // too close
    if ( f.beamCost < 0 || f.beamCost > f.beamBattery )
        return WHY_ENERGY;
    if ( f.otherStation )
        return WHY_PLACE;
    if ( !f.groundFound || f.heightSpan > 800.0f )
        return WHY_PLACE;                                   // no level ground
    if ( x < 1500.0 || z > -1500.0 || x > f.mapX - 1500.0 || z < 1500.0 - f.mapY )
        return WHY_PLACE;                                   // at the map's edge
    return WHY_OK;
}

uint8_t FlyCheck(const Facts &f)
{
    if ( !f.landingSectorOk )
        return WHY_TARGET;                                  // the point is not in the sector it names
    switch ( f.fly )
    {
    case 0:
        return WHY_OK;
    case 1:                                                 // not normal
    case 2:                                                 // its gate exit has begun
        return WHY_BUSY;
    case 3:                                                 // too close
        return WHY_FLY_CLOSE;
    default:                                                // a seen building site or another side's station there
        return WHY_FLY_SITE;
    }
}

uint8_t Check(const Order &o, const Facts &f)
{
    if ( CheckShape(o) != DEC_OK )
        return WHY_NOT_ALLOWED;
    if ( !f.station )
        return WHY_NO_STATION;
    if ( o.squad && !f.squad && o.action != ACT_REGROUP )   // a regroup names a unit (any of a squad): f.regroup
        return WHY_SQUAD;
    // a stop added to a route, or the route made a loop: only to a route the squad still has (a late order after the
    // route ended would mark the squad as on a route with no points)
    if ( (o.action == ACT_WP_ADD || o.action == ACT_WP_CYCLE) && !f.routeActive )
        return WHY_BLOCKED;
    if ( o.sx != NONE16 && (!f.sectorOnMap || !PointInSector(o, 1200.0)) )
        return WHY_TARGET;
    if ( o.action == ACT_NEW_SQUAD || o.action == ACT_ADD_UNIT )
    {
        if ( !f.typeEnabled )
            return WHY_TYPE;
        if ( f.unitLimit )
            return WHY_UNIT_LIMIT;
        if ( f.cost < 0 || f.cost > f.battery )
            return WHY_ENERGY;
        // the place as the click's search can give it: within its reach from the station, open or liftable onto the ground
        if ( !(f.createDist >= 0.0 && f.createDist <= f.createReach) ||
             (f.createSpot != SPOT_OPEN && f.createSpot != SPOT_LIFT) )
            return WHY_BLOCKED;
    }
    if ( o.action == ACT_ATTACK_UNIT && (!f.targetAlive || !f.targetPickable || !f.targetSeen || f.targetFriendly) )
        return WHY_TARGET;
    if ( o.action == ACT_BUILD )
        return BuildCheck(f);
    if ( o.action == ACT_BEAM )
        return f.flies ? FlyCheck(f) : BeamCheck(f, o.px, o.pz);
    if ( o.action == ACT_REGROUP )
        return f.regroup;
    return WHY_OK;
}

void LogGate::Reset()
{
    last = INT_MIN;
    held = 0;
}

bool LogGate::Allow(int now, long *heldBefore)
{
    if ( last != INT_MIN && now >= last && (long long)now - last < periodMs )
    {
        held++;
        return false;
    }
    if ( heldBefore )
        *heldBefore = held;
    held = 0;
    last = now;
    return true;
}

void NewSquadWait::Result(uint32_t s, uint8_t why, uint32_t made)
{
    if ( !active || s != seq )
        return;
    if ( why == WHY_OK && made )
        leader = made;   // wait for it to appear on the guest
    else
        Clear();         // refused: nothing will come
}

NewSquadWait::Step NewSquadWait::Frame(bool leaderPresent, bool playerPicked, int now)
{
    if ( !active )
        return NOTHING;
    if ( playerPicked )
    {
        Clear();         // the player's own pick stays
        return RELEASE;
    }
    if ( leader && leaderPresent )
    {
        Clear();
        return SELECT;
    }
    if ( now < since || (long long)now - since >= TIMEOUT_MS )
    {
        Clear();
        return RELEASE;
    }
    return NOTHING;
}

void RateGate::Reset()
{
    for ( int i = 0; i <= MAX_SEAT; i++ )
    {
        tokens[i] = burst;
        lastMs[i] = INT_MIN;
    }
}

bool RateGate::Take(int seat, int nowMs)
{
    if ( seat < 1 || seat > MAX_SEAT )
        return false;
    int &t = tokens[seat];
    int &last = lastMs[seat];
    if ( last == INT_MIN || nowMs < last )
    {
        // first order of this seat, or the clock went back (a new mission): a full bucket
        t = burst;
        last = nowMs;
    }
    else
    {
        const long long add = ((long long)nowMs - last) / refillMs;
        if ( add > 0 )
        {
            if ( t + add >= burst )
            {
                t = burst;
                last = nowMs;
            }
            else
            {
                t += (int)add;
                last += (int)(add * refillMs);
            }
        }
    }
    if ( t <= 0 )
        return false;
    t--;
    return true;
}

int Claims::Note(uint32_t squad, int seat)
{
    if ( !squad )
        return -1;
    auto it = last.find(squad);
    if ( it == last.end() )
    {
        if ( last.size() >= 1024 )   // long missions: forget the old claims (only the log line is lost)
            last.clear();
        last[squad] = seat;
        return -1;
    }
    const int before = it->second;
    it->second = seat;
    return before != seat ? before : -1;
}
}
