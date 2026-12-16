#ifndef FLYER_WATCH_H_INCLUDED
#define FLYER_WATCH_H_INCLUDED

// TEST ONLY (UA_TEST_HOOKS builds, never shipped; every part is also off unless its environment variable is
// set): finds computer-flown aircraft that get stuck, unattended.
//
//   UA_FLYER_WATCH=1        log every stuck episode (closed as dead or gone when the unit dies or leaves, OPEN
//                           at the mission end when still stuck) of an aircraft (flyer_stuck.h rules) with where it is,
//                           where it wants to go, its state, speed and what is in front of and below it
//                           ("flywatch:" lines), every arrival of a routed squad and a summary per mission.
//   UA_FLYER_ROUTES=1       a few seconds into the mission give the player one squad of every aircraft type the
//                           level knows (all factions) and keep sending every player aircraft squad across the
//                           map: corners, the map edge, the highest and the steepest sectors, power stations,
//                           beam gates, the lowest sector; half of the squads get the legs as a waypoint chain.
//       UA_FLYER_SQUAD=<n>  units per spawned squad (default 3); UA_FLYER_AGGR=<0..100> their aggression
//                           (default 25: no hunting, and no retreat to the host station as 0 would order); UA_FLYER_TOUGH=1 makes them hard to shoot down;
//                           UA_FLYER_LEG_SECS=<s> gives up on a leg after this long (default 150).
//   UA_FLYER_STUCK_SECS=<s> the stuck window (default 30 s of game time); UA_FLYER_PROGRESS=<units> the progress
//                           asked for within it (default 200).
//   UA_FLYER_SAMPLES=1      one line per second and aircraft with the stuck test's raw input ("fs:").
//   UA_FLYER_END_SECS=<s>  end the mission after <s> seconds of game time (the next UA_AUTOSTART_LEVEL id follows).
//   UA_FLYER_FOLLOW=<gid>,<gid>  log those units' flight every 250 ms of game time ("flyfollow:").
//   UA_UNIT_TRACE=<ms>      log every unit's position every <ms> of game time ("utrace:"), to compare runs.
#ifdef UA_TEST_HOOKS
class NC_STACK_ypaworld;
void ypaworld_FlyerWatch(NC_STACK_ypaworld *yw); // once per world update, after the units moved
#endif

#endif
