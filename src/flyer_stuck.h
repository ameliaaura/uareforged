#ifndef FLYER_STUCK_H_INCLUDED
#define FLYER_STUCK_H_INCLUDED

// Stuck test for computer-flown aircraft (helicopters, planes, gliders, airships, UFOs).
//
// The unit's active objective is where it is flying to right now: the sector of its own current order or
// waypoint, or, for a unit flying in formation, its slot in the formation (which moves with the leader). A unit
// is watched while it has such an objective, is free to fly to it (no fight, landing, docking, retreat,
// building, player control) and is farther from it than the arrival radius.
//
// Progress is judged within the current window only: the unit is stuck when, over the last `WindowMs` of game
// time (30 s), it has not come `Progress` units (200) closer to its objective than it was at the start of that window. A
// unit that came that much closer at any time in the window is not stuck, whatever happened before. A unit in
// formation must also not have moved `Progress` units itself (a follower that keeps up with a leader who flies
// away is not stuck). Coming that much closer, arriving, a new objective or losing it ends an episode.
//
// Pure logic, no engine types: the unit tests drive it directly (tests/flyer_stuck_test.cpp).

#include <cstdint>
#include <cmath>

namespace FlyerStuck
{

struct Params
{
    uint32_t WindowMs = 30000;   // judged over this much game time (chosen from an offline replay of recorded runs)
    uint32_t SampleMs = 1000;    // distances are kept at most this often
    float Progress = 200.0f;     // "real progress": this much closer within the window
    float ArriveRadius = 450.0f; // inside this distance of the objective the unit has arrived
    bool Follower = false;       // objective is a formation slot: it moves, and the unit must not move either
};

struct Sample
{
    uint32_t t;
    float dist, x, z;
};

// Cap = how many samples a track keeps: one window's worth plus one at the sample rate it is fed with (the
// game feeds about every 5 s: 8 of 10 fit a 30 s window; test aids feed every frame, kept at 1 s: Track).
template <int CapN>
struct TrackT
{
    static const int Cap = CapN;
    bool Active = false;       // an objective is being watched
    float GoalX = 0.0f, GoalZ = 0.0f;
    bool Follower = false;
    uintptr_t Assignment = 0;  // who set the objective (a formation's leader): another one = a new objective
    Sample S[CapN];            // oldest first; S[0] is the last sample at or before the window start
    int N = 0;
    bool Stuck = false;
    uint32_t StuckSince = 0;   // game time the episode started
};
using Track = TrackT<64>;
using GameTrack = TrackT<10>;

enum class Event
{
    None,
    Started, // the unit has just been classed as stuck
    Freed    // a stuck episode has just ended (progress, arrival, new objective, objective lost)
};

// Window result for the unit as the track stands (both values 0 until a full window is covered).
struct Window
{
    bool Covered;  // samples reach back a full window
    float Closing; // how much closer than at the window start it got at best
    float Moved;   // how far the unit itself moved since the window start
};

template <int C>
inline Window Judge(const TrackT<C> &t, uint32_t now, uint32_t windowMs)
{
    Window w = {false, 0.0f, 0.0f};
    if ( t.N < 2 || (uint32_t)(now - t.S[0].t) < windowMs )
        return w;
    w.Covered = true;
    float best = t.S[1].dist;
    for ( int i = 2; i < t.N; i++ )
        if ( t.S[i].dist < best )
            best = t.S[i].dist;
    w.Closing = t.S[0].dist - best;
    w.Moved = std::hypot(t.S[t.N - 1].x - t.S[0].x, t.S[t.N - 1].z - t.S[0].z);
    return w;
}

// One observation. `watch` = the unit has an active objective and is free to fly to it. `dist` = horizontal
// distance to the objective (gx, gz), (ux, uz) = the unit's own position.
// `assignment` names who set the objective (for a formation slot: the leader); a change is a new objective.
template <int C>
inline Event Update(TrackT<C> &t, const Params &p, uint32_t now, bool watch, float gx, float gz, float dist, float ux, float uz,
                    uintptr_t assignment = 0)
{
    if ( !watch || !(dist > p.ArriveRadius) )
    {
        const bool was = t.Stuck;
        t = TrackT<C>();
        return was ? Event::Freed : Event::None;
    }

    const bool newGoal = t.Active && (t.Follower != p.Follower || t.Assignment != assignment ||
                                      (!p.Follower && std::hypot(gx - t.GoalX, gz - t.GoalZ) > p.Progress));
    if ( !t.Active || newGoal )
    {
        const bool was = t.Stuck;
        t = TrackT<C>();
        t.Active = true;
        t.Assignment = assignment;
        t.Follower = p.Follower;
        t.GoalX = gx;
        t.GoalZ = gz;
        t.S[0] = Sample{now, dist, ux, uz};
        t.N = 1;
        return was ? Event::Freed : Event::None;
    }
    t.GoalX = gx;
    t.GoalZ = gz;

    if ( (uint32_t)(now - t.S[t.N - 1].t) >= p.SampleMs )
    {
        if ( t.N == C )
        {
            for ( int i = 1; i < t.N; i++ )
                t.S[i - 1] = t.S[i];
            t.N--;
        }
        t.S[t.N++] = Sample{now, dist, ux, uz};
    }
    // keep exactly one sample at or before the window start
    int drop = 0;
    while ( drop + 1 < t.N && (uint32_t)(now - t.S[drop + 1].t) >= p.WindowMs )
        drop++;
    if ( drop )
    {
        for ( int i = drop; i < t.N; i++ )
            t.S[i - drop] = t.S[i];
        t.N -= drop;
    }

    const Window w = Judge(t, now, p.WindowMs);
    if ( !w.Covered )
        return Event::None;
    const bool progressing = w.Closing >= p.Progress || (p.Follower && w.Moved >= p.Progress);

    if ( t.Stuck && progressing )
    {
        t.Stuck = false;
        return Event::Freed;
    }
    if ( !t.Stuck && !progressing )
    {
        t.Stuck = true;
        t.StuckSince = now;
        return Event::Started;
    }
    return Event::None;
}

// The progress a unit must make: Progress, but never more than a quarter of what it covers at its top speed in
// one window, so a unit that is slow by design (a top speed of a few units per second) is not called stuck.
inline float ProgressFor(const Params &p, float topSpeed)
{
    const float quarter = 0.25f * topSpeed * (p.WindowMs / 1000.0f);
    return quarter < p.Progress ? (quarter > 1.0f ? quarter : 1.0f) : p.Progress;
}

// The rules for one unit; a unit flying in formation has arrived when it is within 900 units of its slot.
inline Params ParamsFor(bool follower, float topSpeed, uint32_t windowMs = 30000, float progress = 200.0f, uint32_t sampleMs = 1000)
{
    Params p;
    p.WindowMs = windowMs;
    p.SampleMs = sampleMs;
    p.Progress = progress;
    p.Follower = follower;
    if ( follower )
        p.ArriveRadius = 900.0f;
    p.Progress = ProgressFor(p, topSpeed);
    return p;
}


// ---- the recovery (NC_STACK_ypabact::FlyerUnstick) ----

// After a recovery, when one is cancelled, when the player takes or hands back the unit and when it is given a new
// order: a fresh start, the next window is measured from here.
template <int C>
inline void Rearm(TrackT<C> &t)
{
    t = TrackT<C>();
}

// What the recovery of a stuck unit does. There is no move to another place: a unit is only ever steered.
enum class Action
{
    None,       // nothing found to act on (a helicopter or plane with a clear way that circles; a UFO facing its goal)
    Climb,      // the way to the objective is blocked (a wall, a cliff, a walled pocket) or the unit sits inside a host
                // station's collision sphere: climb until the way is clear
    TurnToGoal  // a UFO with a clear way facing more than the game's own dead band away from its objective
};

constexpr float UfoTurnDeadBand = 0.2f; // radians: the UFO's own heading correction ignores less (AI_layer3)

inline Action Choose(bool insideStation, bool wayBlocked, bool ufo, float headingError)
{
    if ( insideStation || wayBlocked )
        return Action::Climb;
    if ( ufo && headingError > UfoTurnDeadBand )
        return Action::TurnToGoal;
    return Action::None;
}

// What a recovery was started for. It still applies while the unit is free to fly to the same objective: the
// switch allows it (single player), the unit is watched (no player control, fight, landing, docking, retreat,
// death or beam), it has the same owner (not captured), and the same objective (within `progress` for a sector;
// the same leader for a formation slot, which moves with the leader).
struct Claim
{
    float GoalX = 0.0f, GoalZ = 0.0f;
    bool Follower = false;
    uintptr_t Leader = 0; // compared only
    int Owner = -1;
};

inline bool StillValid(const Claim &c, bool allowed, bool watch, bool follower, float gx, float gz, uintptr_t leader, int owner,
                       float progress)
{
    if ( !allowed || !watch || follower != c.Follower || owner != c.Owner )
        return false;
    if ( follower )
        return leader == c.Leader;
    return std::hypot(gx - c.GoalX, gz - c.GoalZ) <= progress;
}

// A recovery's own UFO turn (kept apart from the UFO's ordinary avoidance flags): how far to rotate this frame
// towards the remaining angle at `maxStep` radians per frame, and the angle left. Returns true once done.
inline bool TurnStep(float &remaining, float maxStep, float *step)
{
    float s = remaining;
    if ( s > maxStep ) s = maxStep;
    if ( s < -maxStep ) s = -maxStep;
    *step = s;
    remaining -= s;
    return std::fabs(remaining) < 1e-6f;
}

}

#endif
