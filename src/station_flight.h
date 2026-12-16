#ifndef UA_STATION_FLIGHT_H
#define UA_STATION_FLIGHT_H

// The Host Station's movement in a shared co-op campaign: a session option the host chooses in the lobby and on the
// shared campaign map, carried in the campaign manifest every guest holds before READY (src/coop_manifest.h, header
// byte 47), fixed for a mission once it starts.
//   Teleports (0, the default): the 1998 behaviour, the station beams to a sector for its beam energy.
//   Flies (1): the station's move order (the same click, the same order record from a guest: src/remote_orders.h
//              ACT_BEAM) makes it fly there instead, free, with the engine the enemy stations use (force, mass and drag
//              of its own vehicle script); the beam energy stays as a reserve and no beam is possible.
// Only the host simulates the flight (src/station_flight_game.h); every guest sees the station move through the
// ordinary world updates. One player flies it at a time: the player whose move order is in force. A newer order from
// any player takes over (the station keeps its speed and turns); when the player whose order is in force leaves the
// session, the station brakes to a stop where it is and settles there.
//
// Here: the pure rules (the option's byte, which order a move click is, the fly order's checks, the target inside
// the map, the motion of one step, the stop for a lost pilot). No engine headers: tests/station_flight_test.cpp checks
// it on its own. Solo, Skirmish and versus never reach any of it.
//
// 2026-12-06: the flight itself (the order turned into a flight, the free price, the checks of the click, the target
// kept 1500 units inside the map, the speed and acceleration of the enemy stations' engine, braking stronger than
// speeding up, the turn toward the way it goes, the height kept over whatever lies ahead, the stop on a gate needed to
// go through it) is adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2. The option's agreement
// in the manifest, the one-pilot rule and the stop for a lost pilot are this game's own.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace StationFlight
{

// ---- the option ----------------------------------------------------------------------------------------------------
enum Mode : uint8_t
{
    TELEPORTS = 0,
    FLIES = 1,
    MODE_COUNT
};

inline bool ValidMode(int m) { return m >= TELEPORTS && m < MODE_COUNT; }
inline const char *Name(int m) { return m == FLIES ? "Flies" : m == TELEPORTS ? "Teleports" : "?"; }
// the host's Enter / Left / Right / click on the option: the other one
inline uint8_t Other(uint8_t m) { return m == FLIES ? TELEPORTS : FLIES; }

// the manifest's byte as the option: false (and *out unchanged) for an unknown value
inline bool Decode(int byte, uint8_t *out)
{
    if ( !ValidMode(byte) )
        return false;
    *out = (uint8_t)byte;
    return true;
}

// Who may change it, and when: only the host, only in the lobby or on the shared map before a start is agreed (a
// start, a pending restart or a running mission keeps the value it was agreed with), and only when the new value can be
// published in a manifest at once (otherwise it is refused or put back, as the difficulty is).
inline bool MayChange(bool host, bool lobby, bool startUnderway) { return host && lobby && !startUnderway; }

// ---- the move order -------------------------------------------------------------------------------------------------
enum Use : uint8_t
{
    USE_BEAM = 0,   // the 1998 beam (Teleports, or no shared session at all)
    USE_FLY = 1     // a flight there (Flies in a shared session's mission)
};
inline Use MoveUse(bool sharedMission, uint8_t mode) { return sharedMission && mode == FLIES ? USE_FLY : USE_BEAM; }

// The fly order's checks, in the click's order (adapted from the reference's move click): nothing about a sector the
// station's side does not see is judged (no hidden station or construction can be found out this way); the flight
// keeps over whatever is there by itself.
enum Refusal : uint8_t
{
    FLY_OK = 0,
    FLY_NOT_NORMAL,   // the station is not in its normal state (dying, beaming)
    FLY_GATE_EXIT,    // its gate exit has begun
    FLY_TOO_CLOSE,    // less than kMinDistance from the station
    FLY_BUILDING,     // a seen sector under construction
    FLY_STATION       // another side's station stands in a seen sector
};
constexpr double kMinDistance = 100.0;
struct Facts
{
    bool normal = true;
    bool gateExit = false;
    double distance = 0.0;     // horizontal, from the station to the point
    bool seen = false;         // the station's side sees that sector now
    bool constructing = false;
    bool otherStation = false;
    bool gateHere = false;     // the point is on the open gate the station stands on (a short leg there arms its exit)
};
inline uint8_t Check(const Facts &f)
{
    if ( !f.normal )
        return FLY_NOT_NORMAL;
    if ( f.gateExit )
        return FLY_GATE_EXIT;
    if ( !(f.distance >= kMinDistance) && !f.gateHere )
        return FLY_TOO_CLOSE;
    if ( f.seen && f.constructing )
        return FLY_BUILDING;
    if ( f.seen && f.otherStation )
        return FLY_STATION;
    return FLY_OK;
}

// The flight's target: kept kEdgeInset inside the map (lengths mapX, mapZ > 0; x grows east, z is 0 at the north edge
// and negative southwards), as the beam's edge rule.
constexpr double kEdgeInset = 1500.0;
inline void ClampTarget(double *x, double *z, double mapX, double mapZ)
{
    const double x0 = kEdgeInset, x1 = std::max(kEdgeInset, mapX - kEdgeInset);
    const double z1 = -kEdgeInset, z0 = std::min(-kEdgeInset, kEdgeInset - mapZ);
    if ( !std::isfinite(*x) )
        *x = x0;
    if ( !std::isfinite(*z) )
        *z = z1;
    *x = std::max(x0, std::min(*x, x1));
    *z = std::max(z0, std::min(*z, z1));
}

// ---- the motion (units per second; the engine's 6 units per unit of speed) -----------------------------------------
struct Engine
{
    double acc = 0.0;   // horizontal acceleration
    double top = 0.0;   // top speed
};
// the engine of the enemy stations from the vehicle script's force, mass and drag
inline Engine EngineOf(double force, double mass, double drag)
{
    Engine e;
    const double f = std::max(force, 1000.0), m = std::max(mass, 1.0), d = std::max(drag, 10.0);
    e.acc = f / m * 6.0;
    e.top = f / d * 6.0;
    return e;
}
constexpr double kBrakeFactor = 4.0;      // braking is stronger than speeding up
constexpr double kArrive = 4.0;           // closer than this: there
constexpr double kTurnFrom = 100.0;       // it turns toward the way it goes while farther than this
constexpr int kMaxStepMs = 200;           // a longer frame is taken as this long
constexpr double kClimbAcc = 90.0, kClimbTop = 350.0;   // vertical acceleration and top speed
inline double StepSeconds(int frameMs) { return std::max(0, std::min(frameMs, kMaxStepMs)) * 0.001; }

struct Body
{
    double x = 0.0, z = 0.0;     // place
    double vx = 0.0, vz = 0.0;   // horizontal velocity
};

// One horizontal step toward (tx, tz) with the engine `e`, at most `cap` fast (what lies ahead allows); true when it
// arrived (it is then exactly there, at rest). The speed it wants is the one it can still stop from there; the part of
// the change that opposes its velocity brakes (kBrakeFactor times the acceleration), the rest speeds up or steers, less
// the nearer the top speed.
inline bool Step(Body *b, double tx, double tz, const Engine &e, double cap, double dt)
{
    const double dx = tx - b->x, dz = tz - b->z;
    const double dist = std::sqrt(dx * dx + dz * dz);
    const double ux = dist > 0.001 ? dx / dist : 0.0, uz = dist > 0.001 ? dz / dist : 0.0;
    const double spd = std::sqrt(b->vx * b->vx + b->vz * b->vz);
    const double want = std::min(std::sqrt(2.0 * e.acc * 0.9 * dist), std::min(e.top, std::max(0.0, cap)));
    double cx = ux * want - b->vx, cz = uz * want - b->vz;
    const double up = e.acc * std::max(0.1, e.top > 0.0 ? 1.0 - spd / e.top : 0.1) * dt, brake = e.acc * kBrakeFactor * dt;
    double bx = 0.0, bz = 0.0;
    if ( spd > 0.001 )
    {
        const double ax = b->vx / spd, az = b->vz / spd;
        const double along = cx * ax + cz * az;
        if ( along < 0.0 )
        {
            bx = ax * along;
            bz = az * along;
            cx -= bx;
            cz -= bz;
        }
    }
    const double lb = std::sqrt(bx * bx + bz * bz), lu = std::sqrt(cx * cx + cz * cz);
    if ( lb > 0.0 )
    {
        b->vx += bx * (std::min(lb, brake) / lb);
        b->vz += bz * (std::min(lb, brake) / lb);
    }
    if ( lu > 0.0 )
    {
        b->vx += cx * (std::min(lu, up) / lu);
        b->vz += cz * (std::min(lu, up) / lu);
    }
    // there: close enough, or this step's move along the way reaches it while its sideways drift stays within kArrive
    // (a step that passes beside the target never snaps onto it)
    const double along = b->vx * ux + b->vz * uz;
    const double side = std::fabs(b->vx * uz - b->vz * ux);
    if ( dist <= kArrive || (along > 0.0 && along * dt >= dist && side * dt <= kArrive) )
    {
        b->x = tx;
        b->z = tz;
        b->vx = b->vz = 0.0;
        return true;
    }
    b->x += b->vx * dt;
    b->z += b->vz * dt;
    return false;
}

// The committed movement of a frame is checked in pieces of at most kSubstep (the hull swept along each piece against
// terrain, buildings and units); a frame moves at most kMaxSubsteps pieces (whatever its length or a blast's speed: what
// is beyond that is not flown), and the station stops at the last clear piece. Blocked for kBlockedLimitMs in a row: the flight stops ("no safe route").
constexpr double kSubstep = 60.0;
constexpr int kMaxSubsteps = 8;
constexpr int kBlockedLimitMs = 3000;
inline int Substeps(double move) { return std::max(1, std::min(kMaxSubsteps, (int)std::ceil(move / kSubstep))); }
// the look ahead's route samples per way: every kLookStep, at most kLookMax of them (a longer way: further apart)
constexpr double kLookStep = 120.0;
constexpr int kLookMax = 12;   // (each sample: three looks across the way)
inline double LookStep(double until) { return std::max(kLookStep, until / kLookMax); }

// Where a station at `b` comes to rest when it only brakes from now on: the stop for a lost pilot (the flight's target
// becomes this point; the ordinary step then brakes to it and stops there)
inline void StopPoint(const Body &b, const Engine &e, double *tx, double *tz)
{
    const double spd = std::sqrt(b.vx * b.vx + b.vz * b.vz);
    if ( spd < 0.001 || e.acc <= 0.0 )
    {
        *tx = b.x;
        *tz = b.z;
        return;
    }
    const double d = spd * spd / (2.0 * e.acc * kBrakeFactor);
    *tx = b.x + b.vx / spd * d;
    *tz = b.z + b.vz / spd * d;
}

// The fastest it may go with an obstacle `climb` units above it `d` away (it must be over it before it gets there):
// the time to climb that high from rest, the way in less a margin of 250
inline double ClimbCap(double cap, double climb, double d)
{
    if ( climb <= 30.0 )
        return cap;
    const double t = climb < kClimbTop * kClimbTop / kClimbAcc ? 2.0 * std::sqrt(climb / kClimbAcc)
                                                               : climb / kClimbTop + kClimbTop / kClimbAcc;
    return std::min(cap, std::max(0.0, d - 250.0) / t);
}

// One vertical step of the hover height `y` (up is -y) toward `want`; true when it is there (and at rest)
inline bool StepHeight(double *y, double *vy, double want, double dt)
{
    const double dy = want - *y;
    double wv = std::min(std::sqrt(2.0 * kClimbAcc * 0.8 * std::fabs(dy)), kClimbTop) * (dy < 0.0 ? -1.0 : 1.0);
    const double s = kClimbAcc * dt;
    *vy += std::max(-s, std::min(s, wv - *vy));
    const double m = *vy * dt;
    if ( std::fabs(dy) < 1.0 || (std::fabs(m) >= std::fabs(dy) && m * dy > 0.0) )
    {
        *y = want;
        *vy = 0.0;
        return true;
    }
    *y += m;
    return false;
}

// ---- the flight's state and its pilot -------------------------------------------------------------------------------
enum State : uint8_t
{
    IDLE = 0,
    FLYING = 1,     // on its way to the target
    SETTLING = 2,   // arrived (or stopped): only its height still settles
    STOPPING = 3    // its pilot left: it brakes to the stop point, then settles
};
constexpr int kStates = 4;
inline const char *StateName(int s)
{
    static const char *n[] = {"idle", "flying", "settling", "stopping"};
    return s >= 0 && s < kStates ? n[s] : "?";
}
// how the last leg ended (or why it is stopping)
enum Reason : uint8_t
{
    R_NONE = 0,
    R_ARRIVED = 1,      // it reached its destination
    R_NO_ROUTE = 2,     // blocked for kBlockedLimitMs: "Flight stopped. No safe route."
    R_SITE = 3,         // the destination (a seen sector) came under construction or another side's station is there
    R_PILOT_LEFT = 4,   // the player whose order was in force left the session
    R_DESTROYED = 5,    // the station was destroyed (or began its gate exit) during the leg
    R_COUNT
};
inline const char *ReasonName(int r)
{
    static const char *n[] = {"none", "arrived", "no safe route", "landing site taken", "pilot left", "destroyed"};
    return r >= 0 && r < R_COUNT ? n[r] : "?";
}
constexpr int kNoPilot = -1;
struct Flight
{
    uint8_t state = IDLE;
    uint8_t reason = R_NONE;
    int pilot = kNoPilot;   // the seat whose order is in force (src/net_seats.h: 0 = the host)
    double tx = 0.0, tz = 0.0;
    uint16_t rev = 1;       // the flight revision: one more on every accepted order (1..0x7FFF, never 0)
    bool toGate = false;    // this leg was ordered onto a gate sector
    bool armed = false;     // it completed a leg onto the open gate and settled there: the gate's exit may run
    int blockedMs = 0;      // blocked in a row on this leg
    bool InAir() const { return state == FLYING || state == STOPPING; }
};
inline uint16_t NextRev(uint16_t r) { return (uint16_t)(r >= 0x7FFF ? 1 : r + 1); }
// a move order from `seat` was accepted: that seat flies it now (the earlier pilot's order is replaced); a new revision
inline void Ordered(Flight *f, int seat, double tx, double tz, bool toGate = false)
{
    f->state = FLYING;
    f->reason = R_NONE;
    f->pilot = seat;
    f->tx = tx;
    f->tz = tz;
    f->rev = NextRev(f->rev);
    f->toGate = toGate;
    f->armed = false;
    f->blockedMs = 0;
}
// the destination was reached: its height settles from now on
inline void Arrived(Flight *f)
{
    if ( f->state == FLYING )
        f->reason = R_ARRIVED;
    f->state = SETTLING;
}
// its height settled: at rest. The gate's exit is armed only after an intentional leg onto a gate that arrived (never
// after a braking stop, a blocked route or a taken site), with the station now on the open gate
inline void Settled(Flight *f, bool onOpenGate)
{
    f->state = IDLE;
    f->armed = f->reason == R_ARRIVED && f->toGate && onOpenGate;
}
// one more blocked frame: true when the flight must stop now ("no safe route"); a clear frame clears the count
inline bool Blocked(Flight *f, int ms)
{
    f->blockedMs += std::max(0, ms);
    return f->blockedMs >= kBlockedLimitMs;
}
// the flight ends where it is (blocked, a taken site, destroyed): at rest horizontally, its height still settles
inline void Halt(Flight *f, uint8_t reason)
{
    f->state = reason == R_DESTROYED ? IDLE : SETTLING;
    f->reason = reason;
    f->pilot = kNoPilot;
    f->toGate = false;
    f->armed = false;
}
// `seat` left the session: true when it was the pilot of a flight still under way, which then must stop (the host
// never leaves a running session: its seat 0 is never lost)
inline bool LostPilot(const Flight &f, int seat) { return seat > 0 && f.pilot == seat && f.state == FLYING; }
// the stop for a lost pilot: no pilot any more, the target is where braking ends
inline void Stop(Flight *f, double tx, double tz)
{
    f->state = STOPPING;
    f->reason = R_PILOT_LEFT;
    f->pilot = kNoPilot;
    f->tx = tx;
    f->tz = tz;
    f->toGate = false;
    f->armed = false;
}
// Under Flies the gate's own exit (its open-gate and victory rules unchanged) runs only for a station at rest that
// completed an intentional leg onto the open gate: never while it flies over it, brakes or settles on it, nor after a
// braking stop there
inline bool GateMayTake(const Flight &f) { return f.state == IDLE && f.armed; }

// ---- late and concurrent orders ----------------------------------------------------------------------------------------
// A guest's fly order carries the flight revision it was given on, in the order record's route tag (src/remote_orders.h):
// bit 15 set, the low 15 bits the revision (0: an order that names none, the host's own and test loopbacks)
inline uint16_t OrderTag(uint16_t rev) { return (uint16_t)(0x8000u | (rev & 0x7FFFu)); }
inline bool TagIsFlight(uint16_t tag) { return (tag & 0x8000u) != 0 && (tag & 0x7FFFu) != 0; }
// refused: given on an older revision than the one in force (another player's order came first)
inline bool Superseded(uint16_t tag, uint16_t rev) { return TagIsFlight(tag) && (uint16_t)(tag & 0x7FFFu) != rev; }
// One seat's (one binding's) fly orders: one older than the newest it already had run is never run (a lost first send
// that arrives after a newer order). Serial numbers compare across the wrap.
struct SeqFence
{
    enum { kSeats = 8 };
    uint32_t last[kSeats] = {0, 0, 0, 0, 0, 0, 0, 0};
    void Clear() { *this = SeqFence(); }
    void Forget(int seat)
    {
        if ( seat >= 0 && seat < kSeats )
            last[seat] = 0;
    }
    // true: run it (and it is the newest now); false: superseded or out of range
    bool Take(int seat, uint32_t seq)
    {
        if ( seat < 0 || seat >= kSeats || seq == 0 )
            return false;
        if ( last[seat] != 0 && (int32_t)(seq - last[seat]) <= 0 )
            return false;
        last[seat] = seq;
        return true;
    }
};
// several fly orders in one host frame: the lower seat first (the host's own click, seat 0, ran before them all), so
// of two orders given on the same revision the lower seat's is the one in force and the other is superseded
inline bool RunsFirst(int seatA, int seatB) { return seatA < seatB; }

// ---- the motion record (control kind kMotionKind, host -> every guest in the mission) ------------------------------
// Little-endian, kMotionBytes: 0 u32 sequence (one more on every change; nonzero)  4 u8 state  5 u8 reason
// 6 u8 pilot seat (0..3, 0xFF none)  7 u8 flags (bit 0: the leg goes onto a gate; others 0)  8 u16 flight revision
// (1..0x7FFF)  10 u16 0  12 f32 destination x  16 f32 destination z. Sent reliably on every change, again unreliably
// every kMotionRepeatMs, and to a friend whose join (or repair) completes. Display only: a guest never moves the
// station by it; a record older than the one held is dropped.
constexpr uint8_t kMotionKind = 50;
constexpr uint16_t kMotionBytes = 20;
constexpr int kMotionRepeatMs = 1000;
struct Motion
{
    uint32_t seq = 0;
    uint8_t state = IDLE;
    uint8_t reason = R_NONE;
    uint8_t pilot = 0xFF;
    uint8_t flags = 0;
    uint16_t rev = 1;
    float tx = 0.0f, tz = 0.0f;
    bool operator==(const Motion &o) const
    {
        return state == o.state && reason == o.reason && pilot == o.pilot && flags == o.flags && rev == o.rev && tx == o.tx &&
               tz == o.tz;
    }
};
inline void PutU16m(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline void PutU32m(uint8_t *p, uint32_t v) { for ( int i = 0; i < 4; i++ ) p[i] = (uint8_t)(v >> (8 * i)); }
inline uint32_t GetU32m(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void EncodeMotion(const Motion &m, uint8_t out[kMotionBytes])
{
    PutU32m(out, m.seq);
    out[4] = m.state;
    out[5] = m.reason;
    out[6] = m.pilot;
    out[7] = m.flags;
    PutU16m(out + 8, m.rev);
    PutU16m(out + 10, 0);
    uint32_t u;
    memcpy(&u, &m.tx, 4);
    PutU32m(out + 12, u);
    memcpy(&u, &m.tz, 4);
    PutU32m(out + 16, u);
}
inline bool DecodeMotion(const uint8_t *in, size_t len, Motion *m)
{
    if ( !in || len != kMotionBytes )
        return false;
    Motion r;
    r.seq = GetU32m(in);
    r.state = in[4];
    r.reason = in[5];
    r.pilot = in[6];
    r.flags = in[7];
    r.rev = (uint16_t)(in[8] | (in[9] << 8));
    uint32_t u = GetU32m(in + 12);
    memcpy(&r.tx, &u, 4);
    u = GetU32m(in + 16);
    memcpy(&r.tz, &u, 4);
    if ( r.seq == 0 || r.state >= kStates || r.reason >= R_COUNT || (r.pilot >= 4 && r.pilot != 0xFF) || (r.flags & ~1u) ||
         r.rev == 0 || r.rev > 0x7FFF || in[10] || in[11] || !std::isfinite(r.tx) || !std::isfinite(r.tz) ||
         std::fabs(r.tx) > 1e6f || std::fabs(r.tz) > 1e6f )
        return false;
    *m = r;
    return true;
}
// a guest takes a record only when it is newer than the one it holds (0: none held)
inline bool MotionNewer(uint32_t held, uint32_t seq) { return held == 0 || (int32_t)(seq - held) > 0; }

} // namespace StationFlight

#endif
