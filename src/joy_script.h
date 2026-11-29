#ifndef JOY_SCRIPT_H_INCLUDED
#define JOY_SCRIPT_H_INCLUDED

#include <stdint.h>
#include "joy_bind.h"

class NC_STACK_ypaworld;
struct TInputState;

// Dev aid: UA_JOY_SCRIPT attaches SDL virtual joysticks (not game controllers: flight
// sticks, throttles ...) and moves their axes / presses their buttons on a timetable, so a
// hidden, unattended run goes through the real SDL joystick path. Inert unless set.
//
//   UA_JOY_SCRIPT="dev s name=Virtual Flight Stick axes=4 buttons=12 hats=1 rest=3;
//                  dev t name=Virtual Throttle axes=2 rest=0 type=throttle;
//                  m=2 s a1 -20000; m=2 t a0 -32768; m=4 s b0 down; m=4.2 s b0 up;
//                  m=5 s h0 up; m=6 unplug s; m=8 plug s"
//     dev <id> name=<rest of words until a key=> axes= buttons= hats= rest=<a,b>  (axes resting
//         at +32767, a throttle pulled back) low=<a,b> (axes resting at -32768)
//         type=stick|throttle|wheel   declares a device;
//         it is plugged in at the start unless it has "later"
//     t=<s> / m=<s> / p=<s>   seconds after the start / the first mission frame / the
//         STICK AND THROTTLE page opened
//     <id> a<n> <value>       axis n to value (-32768..32767)
//     <id> b<n> down|up       button
//     <id> h<n> up|down|left|right|centre   hat
//     unplug <id> / plug <id>  hot-plug
//     key <esc|return|up|down|left|right|backspace|space>   one keyboard hit
//   UA_JOY_TAKE=<heli|jet|tank|car>[,frame]  sit in the first player unit of that class
//         after n mission frames (default 100)
// Every step is logged ("joy script: ..."), and twice a second what the bindings made of the
// devices and where the player's unit is (position, heading, speed).
namespace JoyScript
{
void Init();             // before the device scan
void Tick();             // once per input poll
bool Active();
void MissionStarted();
void PageOpened();
void Report(const JoyBind::Output &o, int x, int y, int thr, int rud, int povx, int povy, uint32_t bits,
            float lever, bool leverOn, bool off);
void GameFrame(NC_STACK_ypaworld *yw);   // every mission frame (UA_JOY_TAKE, unit log)
void GameInput(const TInputState *in);   // after the input precompute: the sliders the vehicle gets
}

#endif
