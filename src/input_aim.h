#ifndef INPUT_AIM_H_INCLUDED
#define INPUT_AIM_H_INCLUDED

// Joystick / pad axes -> the game's vertical aim sliders (NC_STACK_ypaworld::ypaworld_func64__sub1).
// Engine conventions: stick Y (slider 13) is negative when pushed forward / up (SDL),
// the hat / right stick Y (slider 16) is positive when pushed up. Slider 5 (tank gun)
// and slider 1 (aircraft nose, station gun, host station view) are positive for UP.
// invert = false: push up -> aim / nose goes up. invert = true: the 1998 joystick
// mapping (stick up = gun / nose down, flight-sim style).
// Header only, no game headers, so tests/controller_settings_test.cpp can check it.
namespace InputAim
{
// Keyboard only, before combining the mouse, pad or joystick. W is positive
// on the speed axis but nose down is negative. Keep the arrow keys as well.
// Combining matching keys must never double the pitch rate.
inline void HelicopterKeys(float &pitch, float &thrust, float lift)
{
    const float tilt = pitch - thrust;
    pitch = tilt < -1.0f ? -1.0f : (tilt > 1.0f ? 1.0f : tilt);
    thrust = lift;
}

// tank / car, stick layout AIM: stick Y -> gun pitch
inline float StickToGun(float stickY, bool invert)
{
    return (invert ? stickY : -stickY) * 2.0f;
}

// tank / car, either layout: hat or right stick Y -> gun pitch
inline float HatToGun(float hatY, bool invert)
{
    return invert ? -hatY : hatY;
}

// aircraft, station guns, host station view: stick Y -> slider 1
inline float StickToPitch(float stickY, bool invert)
{
    return invert ? stickY : -stickY;
}

// The plain inverts (mouse up/down and left/right with the mouse captured, the
// stick's left/right steering): invert = false leaves the value as it was.
inline float Axis(float v, bool invert)
{
    return invert ? -v : v;
}

#ifndef __ANDROID__
// An absolute throttle lever (src/joy_bind.h, 0 = rest .. 1 = full) on an aircraft: the
// game's speed slider (2) only speeds up or slows down, so this steers the thrust towards
// the lever's position: full rate when far off, easing in over the last quarter, nothing
// within 1 %. thrust = the unit's current thrust / its maximum (0..1).
inline float LeverToSpeedRate(float lever, float thrust)
{
    const float d = lever - thrust;
    if ( d > -0.01f && d < 0.01f )
        return 0.0f;
    float r = d * 4.0f;
    return r > 1.0f ? 1.0f : (r < -1.0f ? -1.0f : r);
}

// An absolute lever on a tank / car in the throttle layout ("Tank stick layout: AIM"): the
// lever's position is the forward speed; at rest (under 5 %) the brake holds it.
inline bool LeverBrakes(float lever)
{
    return lever < 0.05f;
}
#endif
}

#endif
