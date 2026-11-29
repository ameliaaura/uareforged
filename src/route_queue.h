#ifndef ROUTE_QUEUE_H_INCLUDED
#define ROUTE_QUEUE_H_INCLUDED

// Shift-click routes on the map / in the 3D view.
//
// The 1998 game already queues routes: while the "Map: Set Waypoints" key (Shift) is
// held, the first click starts a new route for the selected squad, every further click
// adds a waypoint (silently nothing once the 32-point route is full), and a click back on
// the first point makes the route a loop. Releasing Shift and holding it again started a
// NEW route, throwing the old one away.
//
// With "Shift adds to route" on (Input Settings, off by default) every click made while
// Shift is down adds to the squad's route:
//   - squad on a route (also a loop: the loop gets the new stop) -> APPEND at the end;
//   - squad heading to (or standing at) a plain map position -> AFTER: "that position,
//     then the click";
//   - squad on an attack order (a unit as target, or the ground path towards one) -> a new
//     route, as in 1998: the move replaces the attack;
//   - no room left (32 points) -> FULL: the click is refused with a message, the route kept;
//   - a later click of the hold back on its first point -> CYCLE (1998).
// APPEND and AFTER also refuse (and keep the route) when the stop does not fit: a ground
// path that would run past 32 points.
// With the option off every click is decided exactly as in 1998.
// No game headers: tests/route_queue_test.cpp builds this on its own.
namespace RouteQueue
{
enum Click
{
    CLICK_BEGIN = 0,  // start a new route at the click (1998)
    CLICK_ADD,        // add the click at the end of the route (1998, later clicks of a hold)
    CLICK_CYCLE,      // close the route into a loop (1998)
    CLICK_AFTER,      // route = current map target, then the click (option on)
    CLICK_APPEND,     // add the click at the end, refused with a message when it does not fit (option on)
    CLICK_FULL,       // route full: refuse the click, keep the route, tell the player (option on)
};

enum { MAX_WAYPOINTS = 32 }; // the 1998 route array

struct Squad
{
    bool onRoute = false;    // the 1998 route flag is set
    bool loop = false;       // ... and the route is a loop
    int  count = 0;          // waypoints in the route
    bool cellTarget = false; // the squad's order is a map position (not a unit)
    bool attacking = false;  // a unit target is pending (the 1998 ground path to an enemy keeps it apart)
};

// What a left click with Shift held does.
//   appendOn     : the Input Settings option
//   clickInHold  : 0 for the first click of this Shift hold (or the first for this squad), 1, 2 ... after
//   nearFirst    : the click is within 100 units of the first point of this hold (1998 loop test)
inline Click Decide(bool appendOn, int clickInHold, bool nearFirst, const Squad &s)
{
    if ( !appendOn )
    {
        if ( clickInHold > 0 )
            return nearFirst ? CLICK_CYCLE : CLICK_ADD;   // 1998, unchanged
        return CLICK_BEGIN;                               // 1998
    }

    if ( clickInHold > 0 )
    {
        if ( nearFirst )
            return CLICK_CYCLE;
        if ( s.onRoute && s.count > 0 && !s.attacking )
            return s.count >= MAX_WAYPOINTS ? CLICK_FULL : CLICK_APPEND;
        return CLICK_BEGIN;  // the route went away meanwhile (finished, or a new order)
    }

    if ( s.attacking )
        return CLICK_BEGIN;
    if ( s.onRoute && s.count > 0 )
        return s.count >= MAX_WAYPOINTS ? CLICK_FULL : CLICK_APPEND;
    if ( !s.onRoute && s.cellTarget )
        return CLICK_AFTER;
    return CLICK_BEGIN;
}

// Whether a click made at the moment Shift goes down is a Shift-click. In 1998 the frame
// that sees Shift go down only notes it (the click falls through as a plain order); with
// the option on, a click in that same frame counts as Shift-click.
inline bool ClickOnShiftDown(bool appendOn)
{
    return appendOn;
}

// Whether a stop of `steps` points (the ground path to it; 0 = no path, the click itself)
// fits after a route of `count` points.
inline bool Fits(int count, int steps)
{
    return count + (steps > 0 ? steps : 1) <= MAX_WAYPOINTS;
}
}

#endif
