#ifndef UA_SHARED_PLAY_H
#define UA_SHARED_PLAY_H

// Shared station, playing together (COOP-PLAN.md §3.3 M4): on top of the shared session (src/net_shared.h: the host
// simulates the world, the guest shows it), the guest
//   - gives squad orders and makes squads: its clicks become order records (src/remote_orders.h) that travel in
//     UAMSG_GORDER to the host; the host runs them through the station's click path and answers with UAMSG_GRESULT;
//   - drives one vehicle or one of the station's guns (the drive lease; every guest its own, up to three at once while
//     the host drives a fourth): the host grants the lease (UAMSG_LEASE); while it
//     holds it, the guest's machine simulates that one vehicle (movement, aiming, firing) and streams its state and
//     shots to the host (UAMSG_LEASESTATE); the host moves its copy from that state within bounds and fires the shots
//     itself, so every hit, kill and death is decided on the host. Everything else stays host-simulated. Of a shot the
//     host uses only the weapon, the aim (checked against the vehicle's own firing geometry) and the target unit
//     (checked: alive, an enemy its side sees); the muzzle, the launch flags and the vehicle's place are its own. The
//     shot's direction and the machine gun's travel in the vehicle's own frame at the moment of firing (ToLocal).
//     Shots count only from a report the host accepted (newer than the last one, within the move budget).
//   - confirms the end of the mission (the control kind CK_END_ACK, src/coop_control.h, through the normal checked
//     dispatcher): the host waits for it, with a time limit, before it leaves the session, so the guest sees won or
//     lost and not a closed connection.
// Retries: a reliable message can reach the host twice (a lost transport acknowledgement). An order is executed at
// most once per binding, mission and sequence (OrderRecord: a retry gets the first answer again); a lease ask carries
// a request number per binding (LeaseReplay: a retry gets the earlier answer, never a second lease); a grant the guest
// already holds is ignored.
//
// Wire (shared session only; a versus game never sends or accepts these ids; little-endian; the body follows the
// 16-byte message header, whose seat byte the receiver never trusts: the seat is the connection's):
//   every body starts with  0 u32 level (the campaign mission)   4 u32 mission (the host's number for this mission,
//   announced in a lease message of kind MISSION; a message with another number is from another mission: dropped)
//   UAMSG_GORDER (guest -> host)   8 u8[48] an ORDER record (src/remote_orders.h)                     56 bytes
//   UAMSG_GRESULT (host -> guest)  8 u8[12] a RESULT record, 20 u32 0                                 24 bytes
//   UAMSG_LEASE (both)             8 u8 kind  9 u8 why  10 u16 0  12 u32 unit id  16 u32 lease number
//                                  20 u32 request number (ASK and its GRANT / REFUSE: nonzero; others 0) 24 bytes
//   UAMSG_LEASESTATE (guest->host) 8 u32 unit  12 u32 lease  16 u32 seq  20 u32 guest ms since the lease began
//                                  24 f32[3] position  36 f32[3] velocity (direction * speed)  48 f32[9] rotation
//                                  84 u8 flags (STF_*)  85 u8 shots (0..kMaxShots)  86 u16 a station gun's mount number
//                                  its aim is on (CK_MOUNT; 0 = none yet; vehicles 0)  88 f32 machine gun
//                                  amount since the last state (the engine's per-frame factor, summed)  92 f32[3]
//                                  its direction (vehicle frame)  104 shots, kShotBytes each: u16 weapon, u8 target
//                                  kind, u8 flags, u32 target unit, f32[3] start point (the launcher's own frame, not
//                                  used by the host), f32[3] direction (the vehicle's frame at firing),
//                                  f32[3] target point                                                 280 bytes
//
//   CK_TAKEN (src/coop_control.h, kind 28; host -> guests, mission phase, this mission's number): who drives what, for
//                                  every machine's "next unit", its refusals and its marker (OCCUPANCY below)
//
// 2026-12-04: the four-seat control parts (LeaseTable, the occupancy message, the station gun checks) contain code
// adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: several players drive at once, one unit
// one driver, "next unit" skips a unit another player drives, the station's guns are drivable. The lease, its checks
// and the messages are this game's own: the host still checks every movement and shot and decides all damage.
//
// No engine headers: tests/shared_play_test.cpp checks it on its own.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <set>
#include <vector>

namespace SharedPlay
{
enum : uint32_t
{
    kOrderBody = 56,
    kResultBody = 24,
    kLeaseBody = 24,
    kStateBody = 284,   // ... the last 4: the pause revision the report was made under (src/coop_flow.h)
    kStateShotsEnd = 280,
    kMaxShots = 4,
    kShotBytes = 44
};

enum LeaseKind : uint8_t
{
    LK_NONE = 0,
    LK_ASK = 1,       // guest: may I drive unit?
    LK_LEAVE = 2,     // guest: I left that vehicle (lease number)
    LK_END_ACK = 3,   // guest: the mission's end reached me
    LK_GRANT = 10,    // host: you drive it now (lease number)
    LK_REFUSE = 11,   // host: no (why)
    LK_END = 12,      // host: your lease ended (why); the host drives it again
    LK_MISSION = 13   // host: this mission's number (in the body's mission field)
};

enum LeaseWhy : uint8_t
{
    LW_OK = 0,
    LW_STATION = 1,      // the station itself (and its guns): the host's seat
    LW_TAKEN = 2,        // another player drives it
    LW_STATE = 3,        // dead, dying, being made or beaming
    LW_NOT_OURS = 4,     // not the shared station's, or no such unit
    LW_NOT_VEHICLE = 5,  // not a vehicle one can drive (a missile, a gun)
    LW_NO_MISSION = 6,   // the host is not in the mission (or not taking leases)
    LW_LEFT = 7,         // the guest left the vehicle
    LW_DIED = 8,         // the vehicle was destroyed
    LW_GONE = 9,         // the guest left the session or went silent
    LW_END = 10,         // the mission ended
    LW_BROKEN = 11,      // the guest's state broke the bounds too often
    LW_REPLACED = 12,    // the guest asked for another vehicle (one lease each)
    LW_BEAM = 13,        // the vehicle started beaming (the station's gate): the host's update takes it through
    LW_COUNT
};

enum StateFlags : uint8_t
{
    STF_LAND = 1,
    STF_NORENDER = 2,
    STF_MGUN = 4,
    STF_ALL = 7
};

inline const char *WhyName(uint8_t w)
{
    static const char *n[] = {"ok", "the station", "taken", "dead or busy", "not ours", "not a vehicle", "no mission",
                              "left", "destroyed", "gone", "mission end", "broken state", "replaced",
                              "beaming"};
    return w < LW_COUNT ? n[w] : "?";
}

// ---- little-endian helpers -------------------------------------------------------------------------------------
inline void PutU32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t GetU32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void PutU16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline uint16_t GetU16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline void PutF32(uint8_t *p, float f) { uint32_t u; memcpy(&u, &f, 4); PutU32(p, u); }
inline float GetF32(const uint8_t *p) { uint32_t u = GetU32(p); float f; memcpy(&f, &u, 4); return f; }

// the mission a body belongs to (its first 8 bytes)
struct Envelope
{
    uint32_t level = 0;
    uint32_t mission = 0;
};
inline void PutEnvelope(uint8_t *b, const Envelope &e) { PutU32(b, e.level); PutU32(b + 4, e.mission); }
inline Envelope GetEnvelope(const uint8_t *b) { Envelope e; e.level = GetU32(b); e.mission = GetU32(b + 4); return e; }
// a body is for this mission: the same level and the host's mission number (0 = none known yet: nothing matches)
inline bool SameMission(const Envelope &e, uint32_t level, uint32_t mission)
{
    return mission != 0 && e.mission == mission && e.level == level;
}

// ---- lease messages ----------------------------------------------------------------------------------------------
struct Lease
{
    uint8_t kind = LK_NONE;
    uint8_t why = LW_OK;
    uint32_t unit = 0;
    uint32_t lease = 0;
    uint32_t request = 0;   // ASK, GRANT, REFUSE: the guest's request number (per binding); others 0
};

inline bool KindKnown(uint8_t k)
{
    return k == LK_ASK || k == LK_LEAVE || k == LK_END_ACK || k == LK_GRANT || k == LK_REFUSE || k == LK_END || k == LK_MISSION;
}
// which side may send a kind
inline bool KindFromGuest(uint8_t k) { return k == LK_ASK || k == LK_LEAVE || k == LK_END_ACK; }

inline void EncodeLease(const Envelope &e, const Lease &l, uint8_t out[kLeaseBody])
{
    memset(out, 0, kLeaseBody);
    PutEnvelope(out, e);
    out[8] = l.kind;
    out[9] = l.why;
    PutU32(out + 12, l.unit);
    PutU32(out + 16, l.lease);
    PutU32(out + 20, l.request);
}

// false = malformed (unknown kind or reason, a field a kind does not use that is not 0, a missing one)
inline bool DecodeLease(const uint8_t in[kLeaseBody], Envelope *e, Lease *l)
{
    *e = GetEnvelope(in);
    l->kind = in[8];
    l->why = in[9];
    l->unit = GetU32(in + 12);
    l->lease = GetU32(in + 16);
    l->request = GetU32(in + 20);
    if ( !KindKnown(l->kind) || l->why >= LW_COUNT || GetU16(in + 10) != 0 )
        return false;
    const bool numbered = l->kind == LK_ASK || l->kind == LK_GRANT || l->kind == LK_REFUSE;
    if ( numbered != (l->request != 0) )
        return false;
    switch ( l->kind )
    {
    case LK_ASK: return l->unit != 0 && l->lease == 0 && l->why == LW_OK;
    case LK_LEAVE: return l->unit != 0 && l->lease != 0 && l->why == LW_OK;
    case LK_END_ACK: return l->unit == 0 && l->lease == 0 && l->why == LW_OK;
    case LK_GRANT: return l->unit != 0 && l->lease != 0 && l->why == LW_OK;
    case LK_REFUSE: return l->unit != 0 && l->lease == 0 && l->why != LW_OK;
    case LK_END: return l->unit != 0 && l->lease != 0 && l->why != LW_OK;
    case LK_MISSION: return l->unit == 0 && l->lease == 0 && l->why == LW_OK && e->mission != 0;
    default: return false;
    }
}

// ---- the leased vehicle's state ----------------------------------------------------------------------------------
struct Shot
{
    uint16_t weapon = 0;
    uint8_t targetKind = 0;   // the engine's target types: 0 none, 1 sector, 2 unit, 4 a direction (3, formation, is no shot's)
    uint8_t flags = 0;        // the launch flags (1 viewer follows, 2 target point height, 4 ignore buildings)
    uint32_t target = 0;      // targetKind 2: the target unit's id
    float start[3] = {0, 0, 0};
    float dir[3] = {0, 0, 0};
    float targetPos[3] = {0, 0, 0};
};

struct State
{
    uint32_t unit = 0;
    uint32_t lease = 0;
    uint32_t seq = 0;
    uint32_t ms = 0;
    float pos[3] = {0, 0, 0};
    float vel[3] = {0, 0, 0};
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    uint8_t flags = 0;
    uint8_t shots = 0;
    uint16_t mount = 0;   // a station gun: the mount number its aim is on (0 = none yet)
    float mgun = 0.0f;
    float mgunDir[3] = {0, 0, 0};
    Shot shot[kMaxShots];
    uint32_t pauseRev = 0;   // the shared pause revision the driver had (the host takes only its current one)
};

enum StateError
{
    ST_OK = 0,
    ST_FIELD,      // a reserved byte, flag or count out of range
    ST_NUMBER,     // a number not finite or beyond its ceiling
    ST_ROTATION    // not a rotation (rows not unit length or not at right angles)
};

inline const char *StateErrorName(StateError e)
{
    switch ( e )
    {
    case ST_OK: return "ok";
    case ST_FIELD: return "bad field";
    case ST_NUMBER: return "bad number";
    case ST_ROTATION: return "not a rotation";
    default: return "?";
    }
}

inline void EncodeState(const Envelope &e, const State &s, uint8_t out[kStateBody])
{
    memset(out, 0, kStateBody);
    PutEnvelope(out, e);
    PutU32(out + 8, s.unit);
    PutU32(out + 12, s.lease);
    PutU32(out + 16, s.seq);
    PutU32(out + 20, s.ms);
    for ( int i = 0; i < 3; i++ )
    {
        PutF32(out + 24 + 4 * i, s.pos[i]);
        PutF32(out + 36 + 4 * i, s.vel[i]);
        PutF32(out + 92 + 4 * i, s.mgunDir[i]);
    }
    for ( int i = 0; i < 9; i++ )
        PutF32(out + 48 + 4 * i, s.rot[i]);
    out[84] = s.flags;
    out[85] = s.shots;
    PutU16(out + 86, s.mount);
    PutF32(out + 88, s.mgun);
    for ( uint32_t k = 0; k < kMaxShots && k < s.shots; k++ )
    {
        uint8_t *p = out + 104 + kShotBytes * k;
        const Shot &h = s.shot[k];
        PutU16(p, h.weapon);
        p[2] = h.targetKind;
        p[3] = h.flags;
        PutU32(p + 4, h.target);
        for ( int i = 0; i < 3; i++ )
        {
            PutF32(p + 8 + 4 * i, h.start[i]);
            PutF32(p + 20 + 4 * i, h.dir[i]);
            PutF32(p + 32 + 4 * i, h.targetPos[i]);
        }
    }
    PutU32(out + kStateShotsEnd, s.pauseRev);
}

inline bool Finite(float v, float lim) { return std::isfinite(v) && std::fabs(v) <= lim; }

// what is checked here: the shape and the numbers (positions within 1e7, speeds within 1e5, a real rotation, a machine
// gun amount 0..10 with a unit direction, shots: counted slots only, target kinds 0, 1, 2, 4 and known flags, finite
// numbers).
// What the host's world decides (the lease, the unit, how far it moved, which weapon) is checked by the caller.
inline StateError DecodeState(const uint8_t in[kStateBody], Envelope *e, State *s)
{
    *e = GetEnvelope(in);
    s->unit = GetU32(in + 8);
    s->lease = GetU32(in + 12);
    s->seq = GetU32(in + 16);
    s->ms = GetU32(in + 20);
    for ( int i = 0; i < 3; i++ )
    {
        s->pos[i] = GetF32(in + 24 + 4 * i);
        s->vel[i] = GetF32(in + 36 + 4 * i);
        s->mgunDir[i] = GetF32(in + 92 + 4 * i);
    }
    for ( int i = 0; i < 9; i++ )
        s->rot[i] = GetF32(in + 48 + 4 * i);
    s->flags = in[84];
    s->shots = in[85];
    s->mount = GetU16(in + 86);
    s->mgun = GetF32(in + 88);
    s->pauseRev = GetU32(in + kStateShotsEnd);
    if ( !s->unit || !s->lease || (s->flags & ~STF_ALL) || s->shots > kMaxShots )
        return ST_FIELD;
    // unused shot slots are zero (nothing hides behind the count)
    for ( uint32_t b = 104 + kShotBytes * s->shots; b < kStateShotsEnd; b++ )
        if ( in[b] )
            return ST_FIELD;
    for ( int i = 0; i < 3; i++ )
        if ( !Finite(s->pos[i], 1e7f) || !Finite(s->vel[i], 1e5f) || !Finite(s->mgunDir[i], 1.01f) )
            return ST_NUMBER;
    for ( int i = 0; i < 9; i++ )
        if ( !Finite(s->rot[i], 1.01f) )
            return ST_NUMBER;
    if ( !Finite(s->mgun, 10.0f) || s->mgun < 0.0f )
        return ST_NUMBER;
    if ( (s->flags & STF_MGUN) || s->mgun > 0.0f )
    {
        const float l = std::sqrt(s->mgunDir[0] * s->mgunDir[0] + s->mgunDir[1] * s->mgunDir[1] + s->mgunDir[2] * s->mgunDir[2]);
        if ( std::fabs(l - 1.0f) > 0.05f )
            return ST_NUMBER;
    }
    // rows of unit length and at right angles (a rotation, up to the engine's float drift)
    for ( int r = 0; r < 3; r++ )
    {
        const float *a = s->rot + 3 * r;
        if ( std::fabs(a[0] * a[0] + a[1] * a[1] + a[2] * a[2] - 1.0f) > 0.05f )
            return ST_ROTATION;
        for ( int q = r + 1; q < 3; q++ )
        {
            const float *b = s->rot + 3 * q;
            if ( std::fabs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) > 0.05f )
                return ST_ROTATION;
        }
    }
    for ( uint32_t k = 0; k < s->shots; k++ )
    {
        const uint8_t *p = in + 104 + kShotBytes * k;
        Shot &h = s->shot[k];
        h.weapon = GetU16(p);
        h.targetKind = p[2];
        h.flags = p[3];
        h.target = GetU32(p + 4);
        for ( int i = 0; i < 3; i++ )
        {
            h.start[i] = GetF32(p + 8 + 4 * i);
            h.dir[i] = GetF32(p + 20 + 4 * i);
            h.targetPos[i] = GetF32(p + 32 + 4 * i);
        }
        if ( h.targetKind > 4 || h.targetKind == 3 || (h.flags & ~7) || (h.targetKind == 2) != (h.target != 0) )
            return ST_FIELD;
        for ( int i = 0; i < 3; i++ )
            if ( !Finite(h.start[i], 1e4f) || !Finite(h.dir[i], 1e5f) || !Finite(h.targetPos[i], 1e7f) )
                return ST_NUMBER;
    }
    return ST_OK;
}

// ---- the host's decisions ------------------------------------------------------------------------------------------
// What the host found for a lease request (its own world, at the moment it decides)
struct LeaseFacts
{
    bool mission = false;       // the mission runs and the host takes leases
    bool exists = false;        // the unit is in the host's world
    bool ours = false;          // it belongs to the shared station's tree
    bool station = false;       // it is the station itself (everyone's shared view, nobody's lease)
    bool vehicle = false;       // a kind one drives (not a missile, not a gun)
    bool gun = false;           // one of the shared station's own mounted guns (drivable as the host player can)
    bool alive = false;         // not dead, not dying
    bool busy = false;          // being made or beaming
    bool hostDrives = false;    // the host player sits in it now
    bool otherSeat = false;     // another guest's lease holds it
};

// the order of the checks is the order of the reasons a player can do something about
inline uint8_t LeaseDecide(const LeaseFacts &f)
{
    if ( !f.mission )
        return LW_NO_MISSION;
    if ( !f.exists || !f.ours )
        return LW_NOT_OURS;
    if ( f.station )
        return LW_STATION;
    if ( !f.vehicle && !f.gun )
        return LW_NOT_VEHICLE;
    if ( !f.alive || f.busy )
        return LW_STATE;
    if ( f.hostDrives || f.otherSeat )
        return LW_TAKEN;
    return LW_OK;
}

// A budget that fills at `perMs` per millisecond of the host's clock up to `cap`; Take spends from it. Used for how far a
// leased vehicle may move (distance per host time) and how much machine gun fire it may report.
struct Budget
{
    double perMs = 0.0, cap = 0.0, avail = 0.0;
    int last = 0;
    bool started = false;
    void Start(int nowMs, double perMs_, double cap_, double initial)
    {
        perMs = perMs_;
        cap = cap_;
        avail = initial < cap_ ? initial : cap_;
        last = nowMs;
        started = true;
    }
    void Refill(int nowMs)
    {
        if ( !started )
            return;
        if ( nowMs > last )
        {
            avail += (double)(nowMs - last) * perMs;
            if ( avail > cap )
                avail = cap;
        }
        last = nowMs;   // a clock that went back only restarts the count (it never adds)
    }
    bool Take(double amount, int nowMs)
    {
        Refill(nowMs);
        if ( !started || !(amount >= 0.0) || amount > avail )
            return false;
        avail -= amount;
        return true;
    }
};

// whole events per time: `burst` at once, one more every `refillMs` (state messages, shots)
struct Bucket
{
    int burst = 1, refillMs = 1000, tokens = 1, last = 0;
    bool started = false;
    void Start(int nowMs, int burst_, int refillMs_)
    {
        burst = burst_ > 0 ? burst_ : 1;
        refillMs = refillMs_ > 0 ? refillMs_ : 1;
        tokens = burst;
        last = nowMs;
        started = true;
    }
    bool Take(int nowMs)
    {
        if ( !started )
            return false;
        if ( nowMs < last )
            last = nowMs;
        const int add = (nowMs - last) / refillMs;
        if ( add > 0 )
        {
            tokens = tokens + add > burst ? burst : tokens + add;
            last += add * refillMs;
        }
        if ( tokens <= 0 )
            return false;
        tokens--;
        return true;
    }
};

// The farthest a vehicle can go per second (world units): its top speed from the engine's drive (force against air,
// the speed the movement code approaches; the engine moves a unit by speed * 6 per second), with room for a flyer's
// dive, a push from a blast and the replay of a late state, never below kMinSpeed.
constexpr double kMinSpeed = 600.0;
inline double MaxSpeed(double force, double airconst)
{
    const double top = airconst > 0.01 ? force / airconst : 0.0;
    const double v = 6.0 * top * 2.0 + 300.0;
    return v > kMinSpeed ? v : kMinSpeed;
}
// the move budget's size: two seconds at top speed plus a sector's slack for the first state (the guest's copy can
// stand a little off the host's at the grant)
inline double MoveCap(double maxSpeed) { return maxSpeed * 2.0 + 1200.0; }

// a state that breaks the bounds is not used; this many in a row end the lease (a broken or hostile guest)
constexpr int kBrokenInRow = 8;
// no state for this long (host game time): the lease ends
constexpr int kSilentMs = 4000;
// the guest's state rate: every kStateMs, and at once when kMaxShots shots wait; the host takes at most kStateBurst at
// once and one more each kStateRefillMs (a guest that sends faster loses the rest)
constexpr int kStateMs = 100;
constexpr int kStateBurst = 6;
constexpr int kStateRefillMs = 50;
// the host's wait for the guests' end confirmations (wall clock)
constexpr uint32_t kEndWaitMs = 6000;      // at most this long in all, however slow a guest's link (EndQuietFor)
constexpr uint32_t kEndSilentMs = 3000;   // a guest silent this long when the end goes out is not waited for

// ---- the host's own checks of one report (MUST: nothing a guest says is used before these) ----------------------
// The sector a world position lies in (y grows downwards, z negative into the map); false outside any sector index
inline bool SectorOf(double x, double z, int mapW, int mapH, int *sx, int *sy)
{
    if ( !std::isfinite(x) || !std::isfinite(z) )
        return false;
    const double fx = std::floor(x / 1200.0), fy = std::floor(-z / 1200.0);
    if ( fx < 0.0 || fy < 0.0 || fx >= mapW || fy >= mapH )
        return false;
    *sx = (int)fx;
    *sy = (int)fy;
    return true;
}

// The reported velocity's length capped at the vehicle's top speed (engine units: world units per second / 6)
inline double CapSpeed(double len, double maxSpeedPerSecond)
{
    const double cap = maxSpeedPerSecond / 6.0;
    return !(len >= 0.0) ? 0.0 : (len > cap ? cap : len);
}

// How each kind of vehicle aims a shot when a player drives it (the engine's own user layers):
//   AIM_FORWARD  aircraft, helicopters, ufos: straight along the vehicle's nose (the host uses its own nose)
//   AIM_PITCH    cars: the nose tilted up/down by the gun angle (no sideways part)
//   AIM_TURRET   tanks: the nose tilted up/down and turned sideways within the turret's range
enum AimKind { AIM_FORWARD = 0, AIM_PITCH = 1, AIM_TURRET = 2 };
// the turret's range in the vehicle's own frame (the shot's own aim, ToLocal) (x right, y up/down as the engine's, z ahead), per unit ahead: the
// gun angle -0.3..0.8 and side -0.8..0.8 (src/ypatank.cpp), times the screen's aspect correction (at most 2 here);
// kAimSlack covers the copy's rotation being one state behind the guest's
constexpr double kAimUp = 0.8 * 2.0, kAimDown = 0.3 * 2.0, kAimSide = 0.8 * 2.0, kAimSlack = 0.15;
// is a direction given in the vehicle's frame (lx, ly, lz) one its gun can fire along?
inline bool AimOk(int kind, double lx, double ly, double lz)
{
    if ( !std::isfinite(lx) || !std::isfinite(ly) || !std::isfinite(lz) || !(lz > 0.05) )
        return false;
    const double sx = lx / lz, sy = ly / lz;
    if ( kind == AIM_FORWARD )
        return std::fabs(sx) <= kAimSlack && std::fabs(sy) <= kAimSlack;
    if ( std::fabs(sy) > kAimUp + kAimSlack || sy > kAimDown + kAimSlack )
        return false;
    if ( kind == AIM_PITCH )
        return std::fabs(sx) <= kAimSlack;
    return std::fabs(sx) <= kAimSide + kAimSlack;
}

// The host takes a report only when its number is above the highest it accepted and at most kSeqAhead above it: a
// report is used once, never after a newer one, and a spent number can never come back (reports are sent guaranteed
// and in order, so an honest guest's numbers only rise)
constexpr uint32_t kSeqAhead = 256;
inline bool SeqAccept(uint32_t highest, uint32_t seq)
{
    return seq > highest && seq - highest <= kSeqAhead;
}

// The guest's orders made before the host's mission number arrived (they go out once it does): at most kHeldMax; an
// order past that is refused before it counts as sent
struct HeldOrders
{
    enum { kHeldMax = 16 };
    std::vector<std::vector<uint8_t>> items;
    bool Offer(const uint8_t *data, size_t len)
    {
        if ( items.size() >= kHeldMax )
            return false;
        items.push_back(std::vector<uint8_t>(data, data + len));
        return true;
    }
    std::vector<std::vector<uint8_t>> Drain()
    {
        std::vector<std::vector<uint8_t>> out;
        out.swap(items);
        return out;
    }
    void Clear() { items.clear(); }
};

// How the host's mission ended, as a guest heard it: kept after the mission is taken down, until a reader takes it or
// the next shared mission starts. The one place another part of the game reads a shared mission's result from.
enum GuestOutcome : uint8_t
{
    OUTCOME_NONE = 0,
    OUTCOME_WON = 1,
    OUTCOME_LOST = 2,
    OUTCOME_HOST_LEFT = 3,  // the host quit, the connection closed or the host went silent
    OUTCOME_HOST_ENDED = 4, // the host ended the mission from its menu (Exit Mission): the session goes on
    OUTCOME_RESTART = 5,    // the host restarts this mission (src/coop_flow.h): back to the lobby, the same mission again
    OUTCOME_RETURN = 6      // the host returned everyone to the lobby
};

// The result field of the host's end message (uamessage_shared::Result has the same values). Exit Mission on the host
// (its mission aborted, the host stays in the game) is not a lost connection: the guest is told and rejoins the lobby
// as after a win or a loss. A host that closes the game in the middle of a mission still sends "the host left".
enum EndResult : uint8_t
{
    END_RESULT_WON = 1,
    END_RESULT_LOST = 2,
    END_RESULT_QUIT = 3,
    END_RESULT_ENDED = 4,
    END_RESULT_RESTART = 5,   // the host's menu: restart this mission (src/coop_flow.h)
    END_RESULT_RETURN = 6     // the host's menu: return everyone to the lobby
};
inline uint8_t EndResultFor(bool completed, bool stationDestroyed, bool aborted)
{
    if ( completed )
        return END_RESULT_WON;
    if ( stationDestroyed )
        return END_RESULT_LOST;
    return aborted ? END_RESULT_ENDED : END_RESULT_QUIT;
}
// ... and what the guest keeps of it
inline uint8_t OutcomeOfEnd(uint8_t result)
{
    switch ( result )
    {
    case END_RESULT_WON: return OUTCOME_WON;
    case END_RESULT_LOST: return OUTCOME_LOST;
    case END_RESULT_ENDED: return OUTCOME_HOST_ENDED;
    case END_RESULT_RESTART: return OUTCOME_RESTART;
    case END_RESULT_RETURN: return OUTCOME_RETURN;
    default: return OUTCOME_HOST_LEFT;
    }
}
struct OutcomeLatch
{
    uint8_t outcome = OUTCOME_NONE;
    int level = 0;
    // the first result of a mission counts: a later "host left" (the connection closing after the end) changes nothing
    void Set(int level_, uint8_t outcome_)
    {
        if ( outcome != OUTCOME_NONE || outcome_ == OUTCOME_NONE || outcome_ > OUTCOME_RETURN )
            return;
        outcome = outcome_;
        level = level_;
    }
    uint8_t Peek(int *level_) const
    {
        if ( level_ )
            *level_ = level;
        return outcome;
    }
    uint8_t Take(int *level_)
    {
        const uint8_t o = Peek(level_);
        Clear();
        return o;
    }
    void Clear()
    {
        outcome = OUTCOME_NONE;
        level = 0;
    }
};

// A shot's or the machine gun's aim travels in the vehicle's own frame at the moment it fired (x right, y as the engine's
// up/down, z ahead): the host turns it back with its own copy's rotation, so a vehicle that turned since then is not
// taken for one firing sideways
inline void ToLocal(const double ax[3], const double ay[3], const double az[3], const double w[3], float out[3])
{
    out[0] = (float)(ax[0] * w[0] + ax[1] * w[1] + ax[2] * w[2]);
    out[1] = (float)(ay[0] * w[0] + ay[1] * w[1] + ay[2] * w[2]);
    out[2] = (float)(az[0] * w[0] + az[1] * w[1] + az[2] * w[2]);
}

// the host carries a copy on by its last speed for at most this long after a report (then it stands still)
constexpr int kCarryMs = 300;

// ---- retries -------------------------------------------------------------------------------------------------------
// Serial comparison of 32-bit numbers that wrap (orders, lease requests): a is newer than b when it is ahead by less
// than half the number space. 0 is never used as a number.
inline bool SerialNewer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

// The host's record of one order seat's orders, for its current binding and mission: a sliding window of the
// sequence numbers already seen (kWindow below the newest), the orders in flight (queued, not answered: never
// dropped from the record) and the answers kept for retries (kKeep, newest first out; refusals for "too many" are
// not kept). A sequence number older than the window, or seen in it, is retired: never executed again, even once its
// answer is no longer kept. A new binding or a new mission starts a new record. Equal numbers of different seats are
// independent (one record per seat). Numbers wrap (SerialNewer); 0 is never a valid number.
struct OrderRecord
{
    enum Verdict { NEW = 0, PENDING = 1, DONE = 2, RETIRED = 3, INVALID = 4 };
    enum : uint32_t { kWindow = 1024, kKeep = 64, kResultBytes = 12, kInFlightMax = 256 };
    struct Kept
    {
        uint32_t seq = 0;
        uint8_t result[kResultBytes] = {0};
    };
    uint32_t generation = 0, mission = 0;
    uint32_t high = 0;                 // the newest number seen (0 = none yet)
    std::vector<uint8_t> seen;         // seen[i]: high - i was seen (i < kWindow)
    std::vector<uint32_t> inFlight;    // queued, not answered
    std::vector<Kept> kept;            // answers kept for retries, oldest first

    void Clear() { *this = OrderRecord(); }
    void Rebind(uint32_t gen, uint32_t mis)
    {
        if ( gen != generation || mis != mission )
        {
            Clear();
            generation = gen;
            mission = mis;
        }
    }
    bool InFlight(uint32_t seq) const
    {
        for ( uint32_t q : inFlight )
            if ( q == seq )
                return true;
        return false;
    }
    // the window position of seq (-1: newer than high; >= kWindow: older than the window)
    int64_t Age(uint32_t seq) const { return SerialNewer(seq, high) ? -1 : (int64_t)(uint32_t)(high - seq); }

    Verdict Check(uint32_t gen, uint32_t mis, uint32_t seq, const uint8_t **result)
    {
        Rebind(gen, mis);
        if ( seq == 0 )
            return INVALID;
        if ( InFlight(seq) )
            return PENDING;
        for ( const Kept &k : kept )
            if ( k.seq == seq )
            {
                if ( result )
                    *result = k.result;
                return DONE;
            }
        if ( high != 0 )
        {
            const int64_t age = Age(seq);
            if ( age >= (int64_t)kWindow || (age >= 0 && seen[(size_t)age]) )
                return RETIRED;
        }
        if ( inFlight.size() >= kInFlightMax )
            return PENDING;   // (the order queue refuses long before this: nothing more is taken in)
        // seen from now on: move the window when it is the newest
        if ( high == 0 )
        {
            seen.assign(kWindow, 0);
            high = seq;
            seen[0] = 1;
        }
        else if ( SerialNewer(seq, high) )
        {
            const uint32_t shift = seq - high;
            std::vector<uint8_t> n(kWindow, 0);
            for ( uint32_t i = 0; i + shift < kWindow && i < kWindow; i++ )
                n[i + shift] = seen[i];
            seen.swap(n);
            high = seq;
            seen[0] = 1;
        }
        else
            seen[(size_t)Age(seq)] = 1;
        inFlight.push_back(seq);
        return NEW;
    }
    // the answer to seq went out (captured binding and mission must still match: else false and nothing kept).
    // keep = false for an answer not worth replaying ("too many": a retry of it stays retired, unanswered)
    bool Done(uint32_t gen, uint32_t mis, uint32_t seq, const uint8_t result[kResultBytes], bool keep)
    {
        if ( gen != generation || mis != mission || !InFlight(seq) )
            return false;
        for ( size_t i = 0; i < inFlight.size(); i++ )
            if ( inFlight[i] == seq )
            {
                inFlight.erase(inFlight.begin() + i);
                break;
            }
        if ( keep )
        {
            Kept k;
            k.seq = seq;
            memcpy(k.result, result, kResultBytes);
            kept.push_back(k);
            if ( kept.size() > kKeep )
                kept.erase(kept.begin());
        }
        return true;
    }
};

// The host's lease requests of one seat, for its current binding and mission: the newest request number taken (the
// watermark) and the recent answers. A request newer than the watermark is a new ask. A request at or below it is a
// retry: answered again from the recent answers when kept, else dropped. It never reaches the lease decision, so an
// old request can never change who holds a vehicle.
struct LeaseReplay
{
    enum Verdict { NEW = 0, REPLAY = 1, DROP = 2 };
    enum : size_t { kKeep = 8 };
    struct Kept
    {
        uint32_t request = 0;
        Lease answer;
    };
    uint32_t generation = 0, mission = 0, watermark = 0;
    std::vector<Kept> kept;

    Verdict Check(uint32_t gen, uint32_t mis, uint32_t req, Lease *out)
    {
        if ( gen != generation || mis != mission )
        {
            *this = LeaseReplay();
            generation = gen;
            mission = mis;
        }
        if ( req == 0 )
            return DROP;
        if ( watermark == 0 || SerialNewer(req, watermark) )
        {
            watermark = req;
            return NEW;
        }
        for ( const Kept &k : kept )
            if ( k.request == req )
            {
                if ( out )
                    *out = k.answer;
                return REPLAY;
            }
        return DROP;
    }
    void Note(uint32_t req, const Lease &a)
    {
        for ( Kept &e : kept )
            if ( e.request == req )
            {
                e.answer = a;   // a later answer to the same request replaces the kept one
                return;
            }
        Kept k;
        k.request = req;
        k.answer = a;
        kept.push_back(k);
        if ( kept.size() > kKeep )
            kept.erase(kept.begin());
    }
};

// The guest's view of a lease reply: is it the answer to the request it is waiting for, a copy of a grant it already
// holds (ignored), or an answer it does not want (a grant is handed back)?
enum ReplyUse { REPLY_TAKE = 0, REPLY_DUPLICATE = 1, REPLY_UNWANTED = 2, REPLY_STALE = 3 };
inline ReplyUse GuestReplyUse(uint8_t kind, uint32_t request, uint32_t lease, uint32_t unit, bool asked, bool held,
                              uint32_t myRequest, uint32_t myLease, uint32_t myUnit)
{
    if ( kind == LK_GRANT && held && lease == myLease && unit == myUnit )
        return REPLY_DUPLICATE;                    // the grant arrived twice: the lease stays
    if ( asked && request == myRequest && unit == myUnit )
        return REPLY_TAKE;
    if ( kind == LK_GRANT && !(held && lease == myLease) )
        return REPLY_UNWANTED;                     // a grant for an ask this guest moved on from: handed back
    return REPLY_STALE;                            // an old refusal: nothing to do
}

// ---- several leases at once (four-seat control) ----------------------------------------------------------------
// The host's leases: at most one per wire seat (1..4; the host's own seat never holds one: the host player simply
// sits in its vehicle), never two on one unit, never one on the unit the host player sits in. Ownership is looked up
// by seat and by unit; one seat's lease ending never touches another's.
constexpr int kLeaseSeats = 4;
struct LeaseRow
{
    bool on = false;
    uint32_t unit = 0;
    uint32_t lease = 0;
    uint32_t generation = 0;   // the seat's binding generation when it was granted
    bool gun = false;          // a station gun (aim and fire only, no movement)
};
struct LeaseTable
{
    LeaseRow row[kLeaseSeats + 1];
    static bool SeatOk(int s) { return s >= 1 && s <= kLeaseSeats; }
    // the seat whose lease holds unit (0: none)
    int HolderOf(uint32_t unit) const
    {
        if ( !unit )
            return 0;
        for ( int s = 1; s <= kLeaseSeats; s++ )
            if ( row[s].on && row[s].unit == unit )
                return s;
        return 0;
    }
    bool Holds(int seat) const { return SeatOk(seat) && row[seat].on; }
    const LeaseRow &Of(int seat) const { static const LeaseRow none; return SeatOk(seat) ? row[seat] : none; }
    int Count() const
    {
        int n = 0;
        for ( int s = 1; s <= kLeaseSeats; s++ )
            n += row[s].on ? 1 : 0;
        return n;
    }
    // may `seat` take `unit`? LW_TAKEN when another seat's lease holds it or the host player sits in it (hostUnit);
    // the seat's own lease on it is no obstacle (asking again replaces it)
    uint8_t Occupied(int seat, uint32_t unit, uint32_t hostUnit) const
    {
        if ( unit && unit == hostUnit )
            return LW_TAKEN;
        const int h = HolderOf(unit);
        return (h && h != seat) ? LW_TAKEN : LW_OK;
    }
    // the seat's lease is now this one (its old one, if any, is replaced); false (nothing changed) when the unit is
    // another seat's or a field is missing
    bool Grant(int seat, uint32_t unit, uint32_t lease, uint32_t generation, bool gun)
    {
        if ( !SeatOk(seat) || !unit || !lease )
            return false;
        const int h = HolderOf(unit);
        if ( h && h != seat )
            return false;
        LeaseRow r;
        r.on = true;
        r.unit = unit;
        r.lease = lease;
        r.generation = generation;
        r.gun = gun;
        row[seat] = r;
        return true;
    }
    // that seat's lease ends (false: it held none); no other row changes
    bool End(int seat)
    {
        if ( !Holds(seat) )
            return false;
        row[seat] = LeaseRow();
        return true;
    }
    void Clear()
    {
        for ( LeaseRow &r : row )
            r = LeaseRow();
    }
};

// ---- who drives what: the host's occupancy message (CK_TAKEN) --------------------------------------------------
// payload: 0 u32 revision (new on every change, per mission; a guest takes only a newer one)  4 u8 count (0..4)
//          5 u8[3] 0, then count entries of 8 bytes: u8 seat (1..4), u8 kind (OK_*), u16 0, u32 unit
// The host's own seat is listed when its player sits in a vehicle or a gun (looking through one of its own missiles
// counts as its launcher); the station itself is never listed: everyone can look from it.
enum : uint8_t { kTakenKind = 28 };
enum OccupantKind : uint8_t { OK_VEHICLE = 0, OK_GUN = 1, OK_COUNT };
constexpr uint16_t kTakenHead = 8, kTakenEntry = 8, kTakenMax = kTakenHead + kTakenEntry * kLeaseSeats;
constexpr int kTakenResendMs = 2000;   // the same view again (unreliable) when nothing changed
struct Occupant
{
    uint8_t seat = 0;
    uint8_t kind = OK_VEHICLE;
    uint32_t unit = 0;
};
struct Occupancy
{
    uint32_t revision = 0;
    uint8_t count = 0;
    Occupant who[kLeaseSeats];
    // the seat that drives unit (0: nobody)
    int SeatOf(uint32_t unit) const
    {
        for ( int i = 0; unit && i < count && i < kLeaseSeats; i++ )
            if ( who[i].unit == unit )
                return who[i].seat;
        return 0;
    }
    bool Add(uint8_t seat, uint8_t kind, uint32_t unit)
    {
        if ( count >= kLeaseSeats || !unit || seat < 1 || seat > kLeaseSeats || kind >= OK_COUNT || SeatOf(unit) )
            return false;
        for ( int i = 0; i < count; i++ )
            if ( who[i].seat == seat )
                return false;
        who[count].seat = seat;
        who[count].kind = kind;
        who[count].unit = unit;
        count++;
        return true;
    }
    // the same people in the same units (the revision aside)
    bool SameAs(const Occupancy &o) const
    {
        if ( o.count != count )
            return false;
        for ( int i = 0; i < count; i++ )
            if ( who[i].seat != o.who[i].seat || who[i].kind != o.who[i].kind || who[i].unit != o.who[i].unit )
                return false;
        return true;
    }
};
inline uint16_t EncodeTaken(const Occupancy &o, uint8_t out[kTakenMax])
{
    memset(out, 0, kTakenMax);
    const uint8_t n = o.count <= kLeaseSeats ? o.count : (uint8_t)kLeaseSeats;
    PutU32(out, o.revision);
    out[4] = n;
    for ( int i = 0; i < n; i++ )
    {
        uint8_t *p = out + kTakenHead + kTakenEntry * i;
        p[0] = o.who[i].seat;
        p[1] = o.who[i].kind;
        PutU32(p + 4, o.who[i].unit);
    }
    return (uint16_t)(kTakenHead + kTakenEntry * n);
}
// false = malformed: a length that is not 8 + 8 * count, a count over 4, a reserved byte, a seat outside 1..4, a
// seat or unit listed twice, a unit 0, an unknown kind, revision 0
inline bool DecodeTaken(const uint8_t *in, size_t len, Occupancy *o)
{
    *o = Occupancy();
    if ( len < kTakenHead || len > kTakenMax )
        return false;
    const uint32_t rev = GetU32(in);
    const uint8_t n = in[4];
    if ( !rev || n > kLeaseSeats || len != (size_t)(kTakenHead + kTakenEntry * n) || in[5] || in[6] || in[7] )
        return false;
    Occupancy r;
    r.revision = rev;
    for ( int i = 0; i < n; i++ )
    {
        const uint8_t *p = in + kTakenHead + kTakenEntry * i;
        if ( p[2] || p[3] || !r.Add(p[0], p[1], GetU32(p + 4)) )
            return false;
    }
    *o = r;
    return true;
}

// ---- the station's guns (a guest drives one: aim and fire only) -------------------------------------------------
// Is the gun's nose (world, unit length) within its mount's range? up / down: the angle above / below the mount's
// plane (rott: the mount's axis, as the gun's own code, y down) at most maxUp / maxDown; sideways: from the mount's
// basis at most maxSide; all with kGunSlack for the copy being one report behind. The gun's own code turns it only
// within these (src/ypagun.cpp User_layer); a nose outside is not a gun's.
constexpr double kGunSlack = 0.12;
inline bool GunAimOk(const double nose[3], const double rott[3], const double basis[3], double maxUp, double maxDown,
                     double maxSide)
{
    for ( int i = 0; i < 3; i++ )
        if ( !std::isfinite(nose[i]) || !std::isfinite(rott[i]) || !std::isfinite(basis[i]) )
            return false;
    const double nl = std::sqrt(nose[0] * nose[0] + nose[1] * nose[1] + nose[2] * nose[2]);
    if ( std::fabs(nl - 1.0) > 0.05 )
        return false;
    const double along = nose[0] * rott[0] + nose[1] * rott[1] + nose[2] * rott[2];   // + = down (y grows down)
    const double a = std::asin(std::max(-1.0, std::min(1.0, along)));
    if ( -a > maxUp + kGunSlack || a > maxDown + kGunSlack )
        return false;
    double h[3] = {nose[0] - rott[0] * along, nose[1] - rott[1] * along, nose[2] - rott[2] * along};
    const double hl = std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
    if ( hl <= 0.1 )
        return true;   // straight up or down: no side to speak of
    const double c = (h[0] * basis[0] + h[1] * basis[1] + h[2] * basis[2]) / hl;
    return std::acos(std::max(-1.0, std::min(1.0, c))) <= maxSide + kGunSlack;
}
// Did the nose turn no faster than the gun can (maxRot radians per second, as its own code) since the last accepted
// report? Twice the rate plus kGunSlack: reports are 100 ms apart and can bunch up.
// The time between two gun reports for the turn-rate check: reports travel bunched (two can arrive in one frame), so
// the guest's own report clock counts, but never more than kReportGapSlackMs beyond the host's own elapsed time
constexpr int kReportGapSlackMs = 500;
inline int ReportGapMs(int hostMs, int guestMs)
{
    if ( hostMs < 0 )
        hostMs = 0;
    if ( guestMs < 0 )
        return hostMs;
    const int g = guestMs < hostMs + kReportGapSlackMs ? guestMs : hostMs + kReportGapSlackMs;
    return g > hostMs ? g : hostMs;
}
inline bool GunTurnOk(const double from[3], const double to[3], double maxRot, int ms)
{
    const double c = from[0] * to[0] + from[1] * to[1] + from[2] * to[2];
    const double ang = std::acos(std::max(-1.0, std::min(1.0, c)));
    const double dt = ms > 0 ? ms / 1000.0 : 0.0;
    return ang <= maxRot * dt * 2.0 + kGunSlack;
}

// ---- the guest's lease steps (four-seat control) ----------------------------------------------------------------
// NONE: no lease; ASKED: a request from the station is in flight; HELD: driving; REBIND: driving, the host's full update
// of this machine's world is being taken in (the same lease, bound again to the rebuilt unit by its id next frame).
// HELD and REBIND both hold the lease: an END for it ends it (and the rebind), a second copy of its GRANT is ignored.
enum GuestStep : uint8_t { G_NONE = 0, G_ASKED, G_HELD, G_REBIND };
inline bool HoldsLease(uint8_t step) { return step == G_HELD || step == G_REBIND; }
// the host's END for this machine's lease
inline bool EndIsMine(uint8_t kind, uint32_t lease, uint8_t step, uint32_t myLease)
{
    return kind == LK_END && HoldsLease(step) && lease != 0 && lease == myLease;
}

// A switch from the vehicle a guest drives to another: the guest keeps its vehicle, view and lease until the host
// answers the new request; a grant moves it over (the host ended the old lease when it granted the new one), a refusal
// changes nothing.
// Exactly one switch at a time, kept apart from the current lease (it survives that lease ending or its vehicle dying);
// a further click while one is pending is not sent. The request goes again with the same number every
// kSwitchRetryMs until answered, at most kSwitchTries times; going back to the station cancels it.
constexpr int kSwitchRetryMs = 1500;
constexpr int kSwitchTries = 5;
struct PendingSwitch
{
    uint32_t unit = 0;
    uint32_t request = 0;
    int sentAt = 0;
    int tries = 0;
    enum Use { NOT_IT = 0, MOVE = 1, STAY = 2 };
    bool Active() const { return unit != 0 && request != 0; }
    void Start(uint32_t unit_, uint32_t request_, int now = 0) { unit = unit_; request = request_; sentAt = now; tries = 1; }
    void Clear() { unit = request = 0; sentAt = tries = 0; }
    // time to send the same request again (true: sent now, counted); false also when the tries are used up
    bool Retry(int now)
    {
        if ( !Active() || tries >= kSwitchTries || now - sentAt < kSwitchRetryMs )
            return false;
        sentAt = now;
        tries++;
        return true;
    }
    bool GaveUp(int now) const { return Active() && tries >= kSwitchTries && now - sentAt >= kSwitchRetryMs; }
    // a GRANT or REFUSE: is it the answer to the pending switch, and what follows from it
    Use OnReply(uint8_t kind, uint32_t request_, uint32_t unit_) const
    {
        if ( !Active() || request_ != request || unit_ != unit || (kind != LK_GRANT && kind != LK_REFUSE) )
            return NOT_IT;
        return kind == LK_GRANT ? MOVE : STAY;
    }
};

// ---- a driven station gun's mount (CK_MOUNT, kind 29: host -> the seat driving that gun) ------------------------
// The host turns its guns with the station (yparobo.cpp sub_4A1270): the mount's basis (the gun's rest direction) and
// axis (its up, "rott") change. Each change gets a new mount number (per lease, never 0). The driving guest gets every
// mount with the gun's current aim on the host: the first one it takes for its lease seeds its aim and axes together
// (a replicated aim with stale axes is never used); later ones re-mount its own aim (RemountAim). Its reports name the
// mount number their aim is on, and the host checks each against that very mount (MountHistory).
// payload: 0 u32 gun unit id, 4 u32 lease, 8 u32 mount number, 12 f32[3] basis, 24 f32[3] axis (unit length, at right
// angles), 36 f32[9] the gun's aim on the host (rows x, y, z, each unit length)                      72 bytes
enum : uint8_t { kMountKind = 29 };
constexpr uint16_t kMountBytes = 72;
struct Mount
{
    uint32_t unit = 0;
    uint32_t lease = 0;
    uint32_t seq = 0;
    float basis[3] = {0, 0, 1};
    float axis[3] = {0, 1, 0};
    float aim[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
};
inline void EncodeMount(const Mount &m, uint8_t out[kMountBytes])
{
    PutU32(out, m.unit);
    PutU32(out + 4, m.lease);
    PutU32(out + 8, m.seq);
    for ( int i = 0; i < 3; i++ )
    {
        PutF32(out + 12 + 4 * i, m.basis[i]);
        PutF32(out + 24 + 4 * i, m.axis[i]);
    }
    for ( int i = 0; i < 9; i++ )
        PutF32(out + 36 + 4 * i, m.aim[i]);
}
inline bool DecodeMount(const uint8_t *in, size_t len, Mount *m)
{
    if ( len != kMountBytes )
        return false;
    m->unit = GetU32(in);
    m->lease = GetU32(in + 4);
    m->seq = GetU32(in + 8);
    for ( int i = 0; i < 3; i++ )
    {
        m->basis[i] = GetF32(in + 12 + 4 * i);
        m->axis[i] = GetF32(in + 24 + 4 * i);
        if ( !Finite(m->basis[i], 1.01f) || !Finite(m->axis[i], 1.01f) )
            return false;
    }
    for ( int i = 0; i < 9; i++ )
    {
        m->aim[i] = GetF32(in + 36 + 4 * i);
        if ( !Finite(m->aim[i], 1.01f) )
            return false;
    }
    for ( int r = 0; r < 3; r++ )
    {
        const float *a = m->aim + 3 * r;
        if ( std::fabs(a[0] * a[0] + a[1] * a[1] + a[2] * a[2] - 1.0f) > 0.05f )
            return false;
    }
    const float lb = m->basis[0] * m->basis[0] + m->basis[1] * m->basis[1] + m->basis[2] * m->basis[2];
    const float la = m->axis[0] * m->axis[0] + m->axis[1] * m->axis[1] + m->axis[2] * m->axis[2];
    const float d = m->basis[0] * m->axis[0] + m->basis[1] * m->axis[1] + m->basis[2] * m->axis[2];
    return m->unit != 0 && m->lease != 0 && m->seq != 0 && std::fabs(lb - 1.0f) <= 0.05f && std::fabs(la - 1.0f) <= 0.05f &&
           std::fabs(d) <= 0.05f;
}
// The gun's rows (x, y, z axes; 9 values) kept at the same place relative to its mount when the mount turns from
// (oldBasis, oldAxis) to (newBasis, newAxis): each row r becomes R r, R = Fnew * Fold^T with F = [basis, axis,
// basis x axis] as columns
inline void RemountAim(float rows[9], const float ob[3], const float oa[3], const float nb[3], const float na[3])
{
    const double oc[3] = {(double)ob[1] * oa[2] - (double)ob[2] * oa[1], (double)ob[2] * oa[0] - (double)ob[0] * oa[2],
                          (double)ob[0] * oa[1] - (double)ob[1] * oa[0]};
    const double nc[3] = {(double)nb[1] * na[2] - (double)nb[2] * na[1], (double)nb[2] * na[0] - (double)nb[0] * na[2],
                          (double)nb[0] * na[1] - (double)nb[1] * na[0]};
    const double F0[3][3] = {{ob[0], oa[0], oc[0]}, {ob[1], oa[1], oc[1]}, {ob[2], oa[2], oc[2]}};
    const double F1[3][3] = {{nb[0], na[0], nc[0]}, {nb[1], na[1], nc[1]}, {nb[2], na[2], nc[2]}};
    double R[3][3];
    for ( int i = 0; i < 3; i++ )
        for ( int j = 0; j < 3; j++ )
        {
            R[i][j] = 0.0;
            for ( int k = 0; k < 3; k++ )
                R[i][j] += F1[i][k] * F0[j][k];
        }
    for ( int r = 0; r < 3; r++ )
    {
        const double v[3] = {rows[3 * r], rows[3 * r + 1], rows[3 * r + 2]};
        for ( int i = 0; i < 3; i++ )
            rows[3 * r + i] = (float)(R[i][0] * v[0] + R[i][1] * v[1] + R[i][2] * v[2]);
    }
}

// a guest: a mount heard for a lease it does not hold (yet) is kept when it is for another lease than the one kept, or
// newer for the same lease (taken when it holds that lease: GRANT, switch, rebind)
inline bool KeepEarlyMount(const Mount &kept, const Mount &m)
{
    return kept.lease != m.lease || SerialNewer(m.seq, kept.seq);
}

// The host's recent mounts of one gun lease, by mount number: a report is checked against the mount it names. Mount
// changes go out at most every kMountSendMs, so kMountKeep of them cover several seconds of a continuous turn.
constexpr int kMountSendMs = 100;
struct MountHistory
{
    enum { kMountKeep = 64 };
    std::vector<Mount> items;   // oldest first
    void Clear() { items.clear(); }
    void Add(const Mount &m)
    {
        items.push_back(m);
        if ( items.size() > kMountKeep )
            items.erase(items.begin());
    }
    const Mount *Find(uint32_t seq) const
    {
        for ( const Mount &m : items )
            if ( seq && m.seq == seq )
                return &m;
        return nullptr;
    }
    const Mount *Current() const { return items.empty() ? nullptr : &items.back(); }
};
// A gun report against the mount it names: GC_MISSING when that mount is not (or no longer) known here, or the report
// names none (it counts as a report without aim: nothing is applied or fired, never towards ending the lease);
// GC_BAD when its aim is outside that mount's range or turned faster than the gun can from the last accepted aim
// (that aim turned into the same mount's frame when it is known); GC_OK: `rows` is the aim turned onto the current
// mount, ready to apply.
enum GunCheckResult { GC_MISSING = 0, GC_BAD = 1, GC_OK = 2 };
inline int GunCheck(float rows[9], uint32_t seq, const MountHistory &h, const float lastNose[3], uint32_t lastSeq,
                    double maxUp, double maxDown, double maxSide, double maxRot, int ms)
{
    const Mount *m = h.Find(seq);
    const Mount *cur = h.Current();
    if ( !m || !cur )
        return GC_MISSING;
    const double nose[3] = {rows[6], rows[7], rows[8]};
    const double mb[3] = {m->basis[0], m->basis[1], m->basis[2]}, ma[3] = {m->axis[0], m->axis[1], m->axis[2]};
    if ( !GunAimOk(nose, ma, mb, maxUp, maxDown, maxSide) )
        return GC_BAD;
    if ( const Mount *lm = h.Find(lastSeq) )
    {
        float last[9] = {0, 0, 0, 0, 0, 0, lastNose[0], lastNose[1], lastNose[2]};
        if ( lm != m )
            RemountAim(last, lm->basis, lm->axis, m->basis, m->axis);
        const double l[3] = {last[6], last[7], last[8]};
        if ( !GunTurnOk(l, nose, maxRot, ms) )
            return GC_BAD;
    }
    if ( m != cur )
        RemountAim(rows, m->basis, m->axis, cur->basis, cur->axis);
    return GC_OK;
}

// ---- shared builds: one sequence per sector for starts and finishes ---------------------------------------------
// The host numbers every start and finish it announces in a sector (16 bits, never 0); a guest applies a transition
// only when it is newer than the last one it applied there, so a late or repeated start never reopens a finished
// building and an older finish never ends a newer start. A finish is applied even when its start never arrived.
struct BuildSeqs
{
    std::vector<uint16_t> last;   // by cell index (0 = nothing applied / announced yet)
    void Clear() { last.clear(); }
    uint16_t Next(uint32_t cell)   // the host
    {
        if ( cell >= last.size() )
            last.resize(cell + 1, 0);
        last[cell] = (uint16_t)(last[cell] + 1 ? last[cell] + 1 : 1);
        return last[cell];
    }
    bool Take(uint32_t cell, uint16_t seq)   // a guest: true = apply it
    {
        if ( !seq || cell > 65535 )
            return false;
        if ( cell >= last.size() )
            last.resize(cell + 1, 0);
        if ( last[cell] && (int16_t)(uint16_t)(seq - last[cell]) <= 0 )
            return false;
        last[cell] = seq;
        return true;
    }
};

// ---- shared regroups: a revision on every reorganisation and squad-id refresh -----------------------------------
// The host numbers its shared reorganisations (24 bits in the reorder message's mode word, above the 1998 mode) and
// tags its squad-id refreshes with the current number; a guest places a unit only by a revision not older than the
// one that placed it last. Revision 0: not numbered (taken as the 1998 game takes it).
constexpr uint32_t kReorderModeBits = 8;
inline uint32_t ReorderMode(uint32_t word) { return word & ((1u << kReorderModeBits) - 1); }
inline uint32_t ReorderRev(uint32_t word) { return word >> kReorderModeBits; }
inline uint32_t ReorderWord(uint32_t mode, uint32_t rev) { return (mode & 0xFF) | ((rev & 0xFFFFFF) << kReorderModeBits); }
struct PlacementRevs
{
    std::vector<std::pair<uint32_t, uint32_t>> rev;   // unit id, revision
    void Clear() { rev.clear(); }
    bool Take(uint32_t gid, uint32_t r)
    {
        if ( r == 0 )
            return true;
        for ( auto &e : rev )
            if ( e.first == gid )
            {
                if ( e.second > r )
                    return false;
                e.second = r;
                return true;
            }
        rev.push_back(std::make_pair(gid, r));
        return true;
    }
};

// the host's build check: a sector in which any actively leased unit stands now, by its current position (the sector
// lists move only in the later unit update)
inline bool AnyLeaseAt(const std::vector<std::pair<int, int>> &leaseCells, int x, int y)
{
    for ( const auto &c : leaseCells )
        if ( c.first == x && c.second == y )
            return true;
    return false;
}

// ---- squad ids after the host's reorganisation (UAMSG_REORDER on a mirror) ----
// A shared station's mirror gives every listed member the host's squad id (the host gave it to them); a versus game
// keeps the 1998 behaviour (the member keeps its own). The squad id this player's interface remembers for its own
// vehicle ("next squad") follows when that vehicle was moved.
inline uint32_t MemberSquadAfterReorder(bool shared, uint32_t hostSquad, uint32_t current)
{
    return shared ? hostSquad : current;
}
inline uint32_t DriverSquadAfterReorder(bool shared, bool driverMoved, uint32_t hostSquad, uint32_t remembered)
{
    return shared && driverMoved ? hostSquad : remembered;
}

// ---- "next squad" past taken leaders ------------------------------------------------------------------------------
// The first entry from `start` on (start itself first, then onwards, wrapping) that taken() does not name; `none` when
// every entry is taken or the list is empty. start outside the list: from the front.
template <class T, class Taken>
T FirstFree(const std::vector<T> &list, size_t start, Taken taken, T none)
{
    const size_t n = list.size();
    if ( !n )
        return none;
    if ( start >= n )
        start = 0;
    for ( size_t k = 0; k < n; k++ )
    {
        const T &c = list[(start + k) % n];
        if ( !taken(c) )
            return c;
    }
    return none;
}

// The host's wait for the END_ACK of every guest still in the session
// keyed by binding (connection, generation): an answer or a departure of an old occupant never counts for a new one
struct EndWait
{
    typedef std::pair<uint64_t, uint32_t> Key;
    std::set<Key> pending;
    void Start(const std::set<Key> &bindings) { pending = bindings; }
    void Ack(const Key &b) { pending.erase(b); }
    void Gone(const Key &b) { pending.erase(b); }
    bool Waiting(const Key &b) const { return pending.count(b) != 0; }
    bool Done() const { return pending.empty(); }
};
constexpr uint32_t kEndResendMs = 300;   // the same END again to every binding that has not answered
constexpr uint32_t kEndQuietMs = 1000;   // a binding on a quick link that has sent nothing for this long since the END is not
                                         // waited for any more (the time before 2026-12-12 for every guest)
constexpr uint32_t kEndQuietUnknownMs = 2500;   // ... when its round trip has not been measured yet
// How long the host's end wait holds for a guest that has not answered: three of its last measured round trips (the END
// out, the answer back, one copy lost) and a margin, never under kEndQuietMs and never past kEndWaitMs. A guest on a
// slow link (a round trip of a second or more) is waited for instead of being left to the lobby's resends after 1 s
inline uint32_t EndQuietFor(uint32_t rttMs)
{
    if ( rttMs == 0 )
        return kEndQuietUnknownMs;
    const uint64_t t = 3ull * rttMs + 700;
    return t < kEndQuietMs ? kEndQuietMs : t > kEndWaitMs ? kEndWaitMs : (uint32_t)t;
}
}

// ---- the engine side (src/shared_play.cpp; not used by the unit test) ----------------------------------------------
class NC_STACK_ypaworld;
class NC_STACK_ypabact;
class NC_STACK_ypamissile;
struct bact_arg79;
struct bact_arg105;

namespace SharedPlay
{
// The leases on this machine. On a guest: the vehicle (or station gun) this machine drives (simulated here), nullptr =
// none. On the host: the copies of the vehicles the guests drive, by wire seat (moved by each guest's own state);
// g_copyCount of them. Both are empty on every machine outside a shared mission.
extern NC_STACK_ypabact *g_leased;                    // a guest's own; always nullptr on the host
extern NC_STACK_ypabact *g_copies[kLeaseSeats + 1];   // the host's, by wire seat (nullptr = that seat drives nothing)
extern int g_copyCount;
// the other players' units (a guest: from the host's occupancy message; the host: the guests' leases)
extern int g_takenCount;
inline bool AnyLease() { return g_leased || g_copyCount; }
inline bool IsCopy(const NC_STACK_ypabact *u)
{
    if ( !g_copyCount || !u )
        return false;
    for ( int s = 1; s <= kLeaseSeats; s++ )
        if ( g_copies[s] == u )
            return true;
    return false;
}

// The unit's own update (src/ypabact.cpp Update / NetUpdate): which one runs for this unit on this machine. Both are
// false for every unit unless a lease is held (one test).
//   CopyHere:   Update was called, but this machine only copies the unit (NetUpdate runs instead): on the host each
//               guest-driven vehicle; on the guest every unit but its own vehicle (the followers of a squad it leads),
//               never a missile (every machine flies the missiles it shows itself)
//   UpdateHere: NetUpdate was called, but this machine simulates the unit (Update runs instead): on the guest its own
//               vehicle; on the host every unit below a guest-driven vehicle (its squad's followers)
bool CopyHereSlow(const NC_STACK_ypabact *u);
bool UpdateHereSlow(const NC_STACK_ypabact *u);
inline bool CopyHere(const NC_STACK_ypabact *u) { return AnyLease() && CopyHereSlow(u); }
inline bool UpdateHere(const NC_STACK_ypabact *u) { return AnyLease() && UpdateHereSlow(u); }
bool SimulatedHere(const NC_STACK_ypabact *u);
// the host's copy of a vehicle a guest drives: it takes the reduced damage of a vehicle a player drives
inline bool DrivenByGuest(const NC_STACK_ypabact *u) { return IsCopy(u); }
// the guest's own vehicle: its energy and death are the host's (no local drain, firing cost or energy death)
inline bool GuestDrives(const NC_STACK_ypabact *u) { return g_leased && g_leased == u; }
// another player drives this unit (a guest: the host player or another guest, as the host's occupancy says; the
// host: a guest's lease): "next unit" skips it, a click into it is refused, the marker shows it
bool TakenSlow(const NC_STACK_ypabact *u);
inline bool TakenByOther(const NC_STACK_ypabact *u) { return g_takenCount && TakenSlow(u); }

// ---- who drives what (for the presentation and kill-credit code; valid on the host and on every guest) ----
// the wire seat (1..4) of the player who drives the unit with this id now (the host player's own seat included),
// 0 = nobody
int DriverSeatOf(uint32_t gid);
// the host, when a shared pause ends (src/coop_flow_net.h): gun mounts and the drivers' view sent again at once
void HostResumed(NC_STACK_ypaworld *yw);
// a guest: the shared pause held or resumed here (queued shots go; after a resume its reports wait for the host's
// fresh occupancy and gun mount)
void GuestPauseBoundary(NC_STACK_ypaworld *yw, bool resumed);
// every player who drives something now (seat, kind, unit), as this machine knows it (the host's with its revision)
Occupancy Drivers();
// a late joiner (src/join_run_net.h): the drivers' view as the host had it when it took the mission state; the host's
// next one replaces it as usual (only a newer revision counts)
void GuestSeedDrivers(NC_STACK_ypaworld *yw, const Occupancy &o);
// the host, when a friend's snapshot hold ends: the lease asks and leaves that came during it, now (src/join_run_net.h)
void HostSnapshotEnded(NC_STACK_ypaworld *yw);
// the host: the drivers' view again with a new revision (to every active seat: a friend that just got in included)
void HostPublishOccupancy(NC_STACK_ypaworld *yw);
// a late joiner's replication state (src/join_run_net.h): the host's build numbers per sector (cell index of BuildSeqs),
// seeded on the guest after the mission's own start cleared them, with the host's regroup revision for every unit
std::vector<std::pair<uint16_t, uint16_t>> BuildSeqsSnapshot();
void SeedReplication(NC_STACK_ypaworld *yw, const std::vector<std::pair<uint16_t, uint16_t>> &seqs, uint32_t reorderRev,
                     const std::vector<uint32_t> &units);
uint16_t BuildSeqOf(uint32_t cell);   // (test builds: the comparison)
uint32_t PlacementOf(uint32_t gid);
// the host: the sectors the actively leased units stand in now, by their current positions (World::PositionToSectorID)
std::vector<std::pair<int, int>> LeaseCells();
// shared builds (BuildSeqs): the host's next number for a start or finish in that sector; a guest: apply it?
uint16_t NextBuildSeq(int x, int y);
bool TakeBuildSeq(int x, int y, uint16_t seq);
// shared regroups (PlacementRevs): the reorder message's mode word (a new revision on a shared host, the 1998 mode
// elsewhere); the host's current revision (squad-id refreshes carry it); a guest: may this revision place that unit?
uint32_t ReorderModeWord(uint32_t mode);
uint32_t CurrentReorderRev();
bool TakePlacement(uint32_t gid, uint32_t rev);
// a view moved onto a unit another player drives (the F7 view action): refused with a line; false outside a shared
// mission or for a free unit
bool ViewRefused(NC_STACK_ypaworld *yw, NC_STACK_ypabact *to);
// the host: the unit the guest in this wire seat drives (0 = none); the guest: its own (seat ignored)
uint32_t LeasedUnitOf(int seat);

// mission start (both sides: binds the guest orders) and teardown
void MissionStart(NC_STACK_ypaworld *yw);
void MissionStop(NC_STACK_ypaworld *yw);
// each frame at the order point, before the units' update (the guest's scripted test clicks, the state stream, the
// host's lease checks)
void Frame(NC_STACK_ypaworld *yw);
// messages (the sender's seat from its connection; the bodies are complete: the message check measured them)
void OnOrder(NC_STACK_ypaworld *yw, int seat, const uint8_t *body);
void OnResult(NC_STACK_ypaworld *yw, const uint8_t *body);
void OnLease(NC_STACK_ypaworld *yw, int seat, const uint8_t *body);
void OnState(NC_STACK_ypaworld *yw, int seat, const uint8_t *body);
void SeatGone(NC_STACK_ypaworld *yw, int seat);   // a wire seat (src/net_seats.h WireSeat): only that seat's lease ends
// this mission's number (the session's epoch: 0 before the host made it / before a guest was told it)
uint32_t MissionNumber();
// a guest, before the host's full update replaces the shared station's squads (src/yw_net.cpp): its lease is kept by
// unit id (no pointer into the old tree stays) and its view returns to the station; once the update is in, the
// same lease is bound to the rebuilt unit (same id, still drivable), else handed back. Only this guest's world
// changes: no other lease is touched.
void GuestBeforeResync(NC_STACK_ypaworld *yw, NC_STACK_ypabact *station);
// a unit object is going away (src/yw.cpp ypaworld_func144): no pointer to it is kept (its lease ends next frame)
void UnitGone(NC_STACK_ypabact *u);
// the interface switches the player's view into `to` (src/yw_game_ui.cpp sb_0x4c66f8): true = refused, do not switch
bool ViewSwitch(NC_STACK_ypaworld *yw, NC_STACK_ypabact *to, NC_STACK_ypabact *from);
// the guest's leased vehicle fired (src/ypabact.cpp): the shot goes to the host, which fires it there
void GuestShot(NC_STACK_ypabact *launcher, const bact_arg79 *arg);
void GuestMinigun(NC_STACK_ypabact *launcher, const bact_arg105 *arg);
// a guest: a weapon the host made for this machine's leased vehicle (the guest made its own already): true = drop it
bool GuestDropsWeapon(uint32_t launcher);
// a guest: the host's unit data for this machine's leased vehicle: only its energy is taken; true = skip the rest
bool GuestKeepsOwnState(NC_STACK_ypabact *u, int hostEnergy);
// a guest's driven station gun, every update of it on a station that flies: placed on its mount from the hull as it is
// now, its aim turned with the hull (src/station_flight_game.h)
void GuestPlaceDrivenGun(NC_STACK_ypabact *u);
// the host's mission end: wait (bounded) for every guest's confirmation; the guest: confirm it
void HostEndWait(NC_STACK_ypaworld *yw);
void GuestEndAck(NC_STACK_ypaworld *yw, uint32_t serial);   // serial: the one the host's end carried
void EndAcked(uint64_t conn, uint32_t generation);           // the host: CK_END_ACK of that binding (src/coop_control.cpp)
// THE result of the last shared mission as this guest heard it (OutcomeLatch above): set when the host's end message
// arrives (won, lost, host left) or when the host goes away without one (host left; the first result counts); kept
// through the mission's teardown; cleared when the next shared mission starts, or by a reader with Take/Clear. Read it
// after the mission: SharedPlay::g_guestOutcome.Peek(&level) / .Take(&level).
extern OutcomeLatch g_guestOutcome;
// the guest's view while it sits in the station: its own turret view, turned by its own input (src/yw_net.cpp)
void GuestStationView(NC_STACK_ypaworld *yw);
#ifdef UA_TEST_HOOKS
// a hit decided on this machine: logged when the vehicle a guest drives took it or (through its weapons) dealt it
void TestNoteHit(NC_STACK_ypabact *by, NC_STACK_ypabact *victim, int energy, bool kills);
// a crash touch of the vehicle this guest drives (its energy cost is not taken here)
void TestNoteCrash(NC_STACK_ypabact *u, double cost);
#endif
}

#endif
