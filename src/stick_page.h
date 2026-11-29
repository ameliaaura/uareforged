#ifndef STICK_PAGE_H_INCLUDED
#define STICK_PAGE_H_INCLUDED

class NC_STACK_ypaworld;
struct TInputState;

// The STICK AND THROTTLE page (desktop, Options > Input): flight sticks, throttles, pedals
// and other joystick-class devices (src/joy_devices.h). One row per axis action with its
// options (invert, dead zone, response, and for the throttle "rest = minimum"), then one
// row per button action (the CONTROLLER BUTTONS page's list). Choose a row and move an
// axis / press a button on any connected device to bind it; a control another action of
// that device used is taken from it and the page says so. "Clear a binding", "Reset to
// defaults", "Back". A 1998-style list window like the CONTROLLER BUTTONS page; works with
// the mouse and the keyboard (arrows, Enter, Esc, Backspace = clear). Changes apply at
// once and are written to joystick.txt when the page closes.
namespace StickPage
{
void Open(NC_STACK_ypaworld *yw);
void Close(NC_STACK_ypaworld *yw);
bool IsOpen();
void Handle(NC_STACK_ypaworld *yw, TInputState *inpt);
void Draw(NC_STACK_ypaworld *yw);
}

#endif
