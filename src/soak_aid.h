#pragma once
// Test builds only (UA_TEST_HOOKS), inert unless UA_SOAK=1: what a long unattended run needs from inside the game.
//   UA_SOAK=1               one line per mission start and end ("soak: mission <n> ... start|end ..."): mission frames,
//                           frame-time percentiles of the mission frames, resident memory, texture memory, open
//                           files, GL errors; a progress line every 60 game seconds
//   UA_SOAK_BEAT=<file>     a heartbeat: the file is rewritten about once a second from the main loop (title, briefing
//                           and mission), so a watcher outside sees a frozen main loop
//   UA_SOAK_STRESS=1        player-like actions during every mission, from UA_SOAK_SEED (default 1): the map and the
//                           squadron manager opened and closed, the in-mission menu and its Settings page, the look
//                           switch (F10) and back, one save and load round trip (both states logged and compared)
//   UA_SOAK_PLANT=<what>    planted problems that prove the watcher catches them: crash@<mission>:<game s>,
//                           hang@<mission>:<game s>, leak:<MB per mission>
struct NC_STACK_ypaworld;

namespace SoakAid
{
void LoopBeat(int screenMode);              // every frame of the main loop
void GameplayFrame(NC_STACK_ypaworld *yw);  // every mission frame, before the world update
void AfterProcess(NC_STACK_ypaworld *yw);   // after the world update (level states set here survive it)
}
