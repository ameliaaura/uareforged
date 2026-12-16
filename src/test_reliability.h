#ifndef TEST_RELIABILITY_H_INCLUDED
#define TEST_RELIABILITY_H_INCLUDED

// TEST ONLY: staged cases for the station hand-over, the rock sled's blast and machine guns. Test-hook builds only.
// Times are seconds since the mission's first frame.
//   UA_TEST_STATION_KILL=<s>:<owner>:<n>  at <s> seconds of game time destroy the first <n> living host stations
//       of <owner>, one per frame, each killed by the player's station; log that owner's and the player's sector
//       counts after each kill and 3 s later ("[TEST-STATION]").
//   UA_TEST_SLED=<s>[:<sled vehicle>[:<target vehicle>]]  at <s> seconds place a rock sled (default vehicle 11)
//       three sectors from the player's station, and around it five target units (default vehicle 1, a hundred
//       times their energy): right, left, behind, behind-left and in front, 1300 or 1000/1000 away; one second
//       later set off the sled's blast and log each target's sector offset, distance and energy ("[TEST-SLED]").
//   UA_TEST_MG=<s>  at <s> seconds find, near the player's station, a spot with a building or a hill on one side and
//       open ground on another; place a gun tank there and two tough enemy tanks: one behind the obstacle, one in the
//       open. From <s>+3 the gun fires its machine gun at the hidden one for 2 s, then at the open one for 2 s, every
//       frame, facing it; log the sight ray's result and each target's energy before and after ("[TEST-MG]").
//       UA_TEST_MG=<s>:<gun vehicle>:<target vehicle>:<mode>: mode 1 aims off the target's centre by 90 % of its
//       radius; mode 2 puts the gun right against a wall with the hidden target beyond it; mode 3 makes the two enemy
//       tanks the computer's shooters at the (held) gun and logs their machine-gun shots and cover.
//   UA_TEST_SLED: also an enemy unit with its normal energy 300 to the left (killed by the blast: its killer logged).
//   UA_TEST_SLED_STATION=<s>[:<blasts>]  a sled of this player set off <blasts> times 100 from another owner's station.
//   UA_TEST_SECTORS=<s>  every <s> seconds each owner's sectors and stations ("[TEST-SECTORS]").
//   UA_TEST_MG_STRESS=<n>  with UA_TEST_MG: <n> more guns on the gun's spot fire at the same targets every frame (a
//       load test of the sight rays).
//   UA_TEST_MG_COST=<s>  every <s> seconds of game time: machine-gun sight rays, how many blocked, their time
//       ("[TEST-MGCOST]").
#ifdef UA_TEST_HOOKS
class NC_STACK_ypaworld;
void ypaworld_ReliabilityProbe(NC_STACK_ypaworld *yw); // once per world update, after the units moved
#endif

#endif
