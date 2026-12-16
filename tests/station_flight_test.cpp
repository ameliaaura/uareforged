// The Host Station's movement option of a shared co-op campaign (src/station_flight.h): the option's byte, who may
// change it, which order a move click is, the fly order's checks, the target inside the map, the motion (arrival,
// braking, a redirect, a long frame, the climb, the height), the one-pilot rule and the stop for a lost pilot. No engine.
//   c++ -std=c++14 -Wall -Isrc tests/station_flight_test.cpp -o station_flight_test
#include "station_flight.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <string>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

using namespace StationFlight;

static void Option()
{
    uint8_t m = 9;
    Check(Decode(0, &m) && m == TELEPORTS, "byte 0: Teleports");
    Check(Decode(1, &m) && m == FLIES, "byte 1: Flies");
    m = TELEPORTS;
    Check(!Decode(2, &m) && m == TELEPORTS, "an unknown value is refused and changes nothing");
    Check(!Decode(255, &m) && !Decode(-1, &m), "out of range both ways");
    Check(Other(TELEPORTS) == FLIES && Other(FLIES) == TELEPORTS, "the host's change gives the other one");
    Check(std::string(Name(TELEPORTS)) == "Teleports" && std::string(Name(FLIES)) == "Flies", "log names");
    Check(MayChange(true, true, false), "the host in the lobby or on the map");
    Check(!MayChange(false, true, false), "never a guest");
    Check(!MayChange(true, false, false), "never in a mission");
    Check(!MayChange(true, true, true), "never while a start or a restart is under way");
    Check(MoveUse(true, FLIES) == USE_FLY, "Flies in a shared mission: the move click flies");
    Check(MoveUse(true, TELEPORTS) == USE_BEAM, "Teleports: the 1998 beam");
    Check(MoveUse(false, FLIES) == USE_BEAM, "no shared mission (solo, skirmish, versus): always the beam");
}

static void Checks()
{
    Facts f;
    f.distance = 5000.0;
    Check(Check(f) == FLY_OK, "far, unseen: allowed (nothing hidden is judged)");
    f.constructing = f.otherStation = true;
    Check(Check(f) == FLY_OK, "an unseen sector's building or station is not found out by the click");
    f.seen = true;
    Check(Check(f) == FLY_BUILDING, "a seen sector under construction");
    f.constructing = false;
    Check(Check(f) == FLY_STATION, "a seen sector with another side's station");
    f.otherStation = false;
    Check(Check(f) == FLY_OK, "a seen, free sector");
    f.distance = 99.0;
    Check(Check(f) == FLY_TOO_CLOSE, "closer than 100");
    f.distance = NAN;
    Check(Check(f) == FLY_TOO_CLOSE, "no distance: refused");
    f.distance = 5000.0;
    f.gateExit = true;
    Check(Check(f) == FLY_GATE_EXIT, "the gate exit has begun");
    f.normal = false;
    Check(Check(f) == FLY_NOT_NORMAL, "the station is not normal (first)");
}

static void Clamp()
{
    double x = 100.0, z = 100.0;
    ClampTarget(&x, &z, 12000.0, 9600.0);
    Check(x == 1500.0 && z == -1500.0, "north-west corner kept 1500 inside");
    x = 20000.0;
    z = -20000.0;
    ClampTarget(&x, &z, 12000.0, 9600.0);
    Check(x == 10500.0 && z == -8100.0, "south-east corner kept 1500 inside");
    x = 6000.0;
    z = -4000.0;
    ClampTarget(&x, &z, 12000.0, 9600.0);
    Check(x == 6000.0 && z == -4000.0, "a point inside is kept");
    x = NAN;
    z = INFINITY;
    ClampTarget(&x, &z, 12000.0, 9600.0);
    Check(std::isfinite(x) && std::isfinite(z) && x == 1500.0 && z == -1500.0, "not a number: a corner, never NaN");
}

// flies b to (tx, tz) with steps of `ms`; the steps it took (-1: never arrived within `limit`)
static int Fly(Body *b, double tx, double tz, const Engine &e, int ms, int limit, double *topSeen)
{
    for ( int i = 0; i < limit; i++ )
    {
        const double v = std::sqrt(b->vx * b->vx + b->vz * b->vz);
        if ( topSeen && v > *topSeen )
            *topSeen = v;
        if ( Step(b, tx, tz, e, 1e9, StepSeconds(ms)) )
            return i + 1;
    }
    return -1;
}

static void Moves()
{
    const Engine e = EngineOf(4000.0, 400.0, 30.0);   // acc 60, top 800
    Check(std::fabs(e.acc - 60.0) < 1e-9 && std::fabs(e.top - 800.0) < 1e-9, "the enemy stations' engine figures");
    const Engine low = EngineOf(0.0, 0.0, 0.0);
    Check(low.acc == 1000.0 * 6.0 && low.top == 100.0 * 6.0, "missing script values: the floors (no division by zero)");

    Body b;
    double top = 0.0;
    int n = Fly(&b, 6000.0, 0.0, e, 16, 100000, &top);
    Check(n > 0 && b.x == 6000.0 && b.z == 0.0 && b.vx == 0.0 && b.vz == 0.0, "arrives exactly, at rest");
    Check(top <= e.top + 1e-6, "never over the top speed");
    Body slow;
    const int n100 = Fly(&slow, 6000.0, 0.0, e, 100, 100000, nullptr);
    Check(n100 > 0 && std::fabs(n100 * 0.1 - n * 0.016) < 3.0, "a low frame rate arrives at about the same time");
    Body big;
    Check(Fly(&big, 6000.0, 0.0, e, 5000, 100000, nullptr) > 0 && big.x == 6000.0, "a very long frame counts as 200 ms");
    Check(StepSeconds(5000) == 0.2 && StepSeconds(-5) == 0.0 && StepSeconds(0) == 0.0, "frame time clamp; a pause moves nothing");
    Body still;
    still.x = 10.0;
    Check(!Step(&still, 6000.0, 0.0, e, 1e9, 0.0) && still.x == 10.0, "no time, no movement");

    // a redirect behind it: it brakes first (stronger than it sped up), keeps no speed toward the old way for long
    Body r;
    for ( int i = 0; i < 600; i++ )
        Step(&r, 20000.0, 0.0, e, 1e9, 0.016);
    const double v0 = r.vx;
    int brakeSteps = 0;
    while ( r.vx > 0.0 && brakeSteps < 100000 )
    {
        Step(&r, 0.0, 0.0, e, 1e9, 0.016);
        brakeSteps++;
    }
    const double accelSteps = v0 / (e.acc * 0.016);
    Check(v0 > 100.0 && brakeSteps < accelSteps / 2.0, "turning back brakes much faster than it sped up");
    Check(Fly(&r, 0.0, 0.0, e, 16, 100000, nullptr) > 0 && r.x == 0.0, "and then arrives at the new target");

    // the cap from what lies ahead
    Body c;
    for ( int i = 0; i < 300; i++ )
        Step(&c, 20000.0, 0.0, e, 50.0, 0.016);
    Check(c.vx <= 50.0 + 1e-6, "the speed stays under the cap of what lies ahead");
    Check(ClimbCap(500.0, 10.0, 100.0) == 500.0, "a small climb: no cap");
    Check(ClimbCap(500.0, 900.0, 200.0) == 0.0, "a high wall right ahead: stop");
    Check(ClimbCap(500.0, 900.0, 3000.0) > 0.0 && ClimbCap(500.0, 900.0, 3000.0) < 500.0, "a high wall far away: slower");
    Check(ClimbCap(500.0, 900.0, 3000.0) < ClimbCap(500.0, 900.0, 6000.0) || ClimbCap(500.0, 900.0, 6000.0) == 500.0,
          "the farther the wall, the faster it may go");

    // height (up is -y): climbs, never faster than its top, settles exactly
    double y = 0.0, vy = 0.0;
    int k = 0;
    bool there = false;
    double vmax = 0.0;
    for ( ; k < 100000 && !there; k++ )
    {
        there = StepHeight(&y, &vy, -2000.0, 0.016);
        vmax = std::max(vmax, std::fabs(vy));
    }
    Check(there && y == -2000.0 && vy == 0.0, "climbs 2000 and settles exactly");
    Check(vmax <= kClimbTop + 1e-6, "never climbs faster than its top");
    Check(StepHeight(&y, &vy, -2000.5, 0.016) && y == -2000.5, "within one unit: snaps");
}

static void Pilot()
{
    Flight f;
    Check(f.state == IDLE && f.pilot == kNoPilot && !GateMayTake(f), "at rest without a leg onto the gate: no pilot, no gate exit");
    Ordered(&f, 2, 5000.0, -3000.0);
    Check(f.state == FLYING && f.pilot == 2 && f.InAir() && !GateMayTake(f), "an order: seat 2 flies it; over a gate is not through it");
    Ordered(&f, 0, 7000.0, -3000.0);
    Check(f.pilot == 0 && f.tx == 7000.0, "a newer order (the host's) takes over: one pilot at a time");
    Check(!LostPilot(f, 2), "the earlier pilot leaving stops nothing");
    Check(!LostPilot(f, 0), "the host's seat is never lost");
    Ordered(&f, 3, 7000.0, -3000.0);
    Check(LostPilot(f, 3), "the pilot in force leaving: it must stop");
    Check(!LostPilot(f, 1), "another seat leaving: nothing");

    // the stop: from full speed, the stop point is ahead and the step brakes to it and stays there
    const Engine e = EngineOf(4000.0, 400.0, 30.0);
    Body b;
    for ( int i = 0; i < 900; i++ )
        Step(&b, 50000.0, 0.0, e, 1e9, 0.016);
    double sx = 0.0, sz = 0.0;
    StopPoint(b, e, &sx, &sz);
    const double x0 = b.x;
    Check(sx > b.x && sz == 0.0, "the stop point lies ahead on its way");
    Stop(&f, sx, sz);
    Check(f.state == STOPPING && f.pilot == kNoPilot && f.InAir() && !LostPilot(f, 3), "stopping: no pilot, still in the air");
    int n = Fly(&b, sx, sz, e, 16, 100000, nullptr);
    Check(n > 0 && b.x == sx, "it comes to rest at the stop point");
    Check(b.x - x0 < 0.6 * (50000.0 - x0), "and does not fly on to the old target");
    Body rest;
    rest.x = 77.0;
    StopPoint(rest, e, &sx, &sz);
    Check(sx == 77.0 && sz == 0.0, "at rest: the stop point is where it is");
}

// the arrival never snaps sideways; the gate arms only after an intentional, arrived leg; the blocked rule
static void Legs()
{
    const Engine e = EngineOf(4000.0, 400.0, 30.0);
    // fast sideways past the target: a step whose move along the way would reach it but drifts sideways does not snap
    Body b;
    b.x = -10.0;
    b.z = -50.0;
    b.vx = 500.0;   // sideways (across the way to the target at 0,0 ... the way is +z)
    b.vz = 600.0;
    const bool snapped = Step(&b, 0.0, 0.0, e, 1e9, 0.2);
    Check(!snapped || (b.x == 0.0 && b.z == 0.0 && std::fabs(500.0 * 0.2) <= kArrive), "no snap onto a target passed sideways");
    Check(!snapped, "the sideways pass goes on, it is not there");
    Body s;
    s.z = -50.0;
    s.vz = 600.0;   // straight at it
    Check(Step(&s, 0.0, 0.0, e, 1e9, 0.2) && s.z == 0.0, "straight at it: there");

    Flight f;
    Ordered(&f, 0, 1000.0, -1000.0, true);
    Check(f.rev == 2 && f.toGate && !f.armed, "an order onto a gate: a new revision, not armed yet");
    Check(!GateMayTake(f), "flying over or onto it: no exit");
    Arrived(&f);
    Check(f.state == SETTLING && f.reason == R_ARRIVED && !GateMayTake(f), "arrived, still settling: no exit");
    Settled(&f, true);
    Check(f.state == IDLE && f.armed && GateMayTake(f), "settled on the open gate after an intentional leg: the exit may run");
    Ordered(&f, 1, 0.0, 0.0, false);
    Check(!f.armed && !GateMayTake(f), "a new order disarms it");
    Stop(&f, 10.0, 10.0);
    Arrived(&f);
    Check(f.reason == R_PILOT_LEFT, "a braking stop keeps its reason when it comes to rest");
    Settled(&f, true);
    Check(!f.armed && !GateMayTake(f), "a braking stop on the open gate never arms the exit");
    Ordered(&f, 0, 0.0, 0.0, false);
    Arrived(&f);
    Settled(&f, true);
    Check(!f.armed, "a leg not ordered onto a gate never arms it, even when it ends on one");
    Ordered(&f, 0, 0.0, 0.0, true);
    Halt(&f, R_SITE);
    Settled(&f, true);
    Check(!f.armed && f.reason == R_SITE, "a taken site never arms it");
    Ordered(&f, 0, 0.0, 0.0, true);
    Halt(&f, R_DESTROYED);
    Check(f.state == IDLE && !f.InAir() && !GateMayTake(f), "destroyed: the leg is cancelled at once");
    Flight g;
    Ordered(&g, 2, 0.0, 0.0);
    Check(!Blocked(&g, 1000) && !Blocked(&g, 1000) && Blocked(&g, 1000), "blocked 3 s in a row: stop");
    Ordered(&g, 2, 0.0, 0.0);
    Check(g.blockedMs == 0, "a new order starts the count again");
    Check(Substeps(10.0) == 1 && Substeps(130.0) == 3 && Substeps(100000.0) == kMaxSubsteps, "bounded substeps");
    Check(LookStep(1200.0) == kLookStep && LookStep(9000.0) * kLookMax >= 9000.0 - 1e-6 && 9000.0 / LookStep(9000.0) <= kLookMax + 1e-9, "bounded look-ahead samples");
    Facts gh;
    gh.distance = 30.0;
    gh.gateHere = true;
    Check(Check(gh) == FLY_OK, "a short leg onto the open gate it stands on is allowed (it arms the exit)");
    Check(NextRev(0x7FFF) == 1 && NextRev(1) == 2, "the revision wraps past 0x7FFF to 1, never 0");
}

static void Orders()
{
    Check(TagIsFlight(OrderTag(5)) && !TagIsFlight(0) && !TagIsFlight(0x8000), "the order's flight tag");
    Check(!Superseded(OrderTag(5), 5) && Superseded(OrderTag(4), 5) && !Superseded(0, 5), "given on an older revision: refused; none: not judged");
    Check(OrderTag(0x7FFF + 3) == OrderTag(2), "the tag keeps 15 bits");
    SeqFence q;
    Check(q.Take(1, 10) && q.Take(1, 11), "newer orders of a seat run");
    Check(!q.Take(1, 9), "a lost first send that arrives after a newer one is refused");
    Check(!q.Take(1, 11), "the same again: refused");
    Check(q.Take(2, 3), "another seat has its own numbers");
    Check(q.Take(1, 0xFFFFFFF0u) == false, "far behind across the wrap: refused");
    q.Forget(1);
    Check(q.Take(1, 2), "a new binding of the seat starts afresh");
    Check(!q.Take(9, 5) && !q.Take(-1, 5) && !q.Take(1, 0), "out of range");
    Check(RunsFirst(1, 2) && !RunsFirst(3, 1), "the lower seat first");
}

static void Record()
{
    Motion m;
    m.seq = 77;
    m.state = FLYING;
    m.reason = R_NONE;
    m.pilot = 2;
    m.flags = 1;
    m.rev = 9;
    m.tx = 12345.5f;
    m.tz = -6789.25f;
    uint8_t b[kMotionBytes];
    EncodeMotion(m, b);
    Motion r;
    Check(DecodeMotion(b, kMotionBytes, &r) && r.seq == 77 && r == m, "the record round-trips");
    Check(!DecodeMotion(b, kMotionBytes - 1, &r), "a short record is refused");
    uint8_t c[kMotionBytes];
    memcpy(c, b, kMotionBytes);
    c[4] = 4;
    Check(!DecodeMotion(c, kMotionBytes, &r), "an unknown state");
    memcpy(c, b, kMotionBytes);
    c[5] = R_COUNT;
    Check(!DecodeMotion(c, kMotionBytes, &r), "an unknown reason");
    memcpy(c, b, kMotionBytes);
    c[6] = 5;
    Check(!DecodeMotion(c, kMotionBytes, &r), "a seat out of range");
    memcpy(c, b, kMotionBytes);
    c[7] = 2;
    Check(!DecodeMotion(c, kMotionBytes, &r), "an unknown flag");
    memcpy(c, b, kMotionBytes);
    c[10] = 1;
    Check(!DecodeMotion(c, kMotionBytes, &r), "the reserved bytes");
    memcpy(c, b, kMotionBytes);
    c[0] = c[1] = c[2] = c[3] = 0;
    Check(!DecodeMotion(c, kMotionBytes, &r), "sequence 0");
    memcpy(c, b, kMotionBytes);
    c[15] = 0x7F;
    c[14] = 0xC0;   // a NaN in x
    Check(!DecodeMotion(c, kMotionBytes, &r), "not a number");
    Check(MotionNewer(0, 5) && MotionNewer(5, 6) && !MotionNewer(6, 5) && !MotionNewer(6, 6), "only newer records are taken");
}

int main()
{
    Option();
    Checks();
    Clamp();
    Moves();
    Pilot();
    Legs();
    Orders();
    Record();
    printf("station_flight_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
