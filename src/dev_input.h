#ifndef DEV_INPUT_H_INCLUDED
#define DEV_INPUT_H_INCLUDED

#include <string>

class NC_STACK_ypaworld;

// Dev aid: scripted keyboard / mouse input during a mission (UA_GAME_INPUT), see dev_input.cpp.
// Inert unless the variable is set.
namespace DevInput
{
void GameplayFrame(NC_STACK_ypaworld *yw);
// after the frame's Process(): a save / load step takes effect here
void AfterProcess(NC_STACK_ypaworld *yw);
// the name of a screenshot asked for by a "shot" step, once (empty: none)
std::string PendingShot();
}

#endif
