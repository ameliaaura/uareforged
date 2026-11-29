#ifndef JOY_BIND_H_INCLUDED
#define JOY_BIND_H_INCLUDED

#include <stdint.h>
#include <map>
#include <string>
#include <vector>

#include "pad_remap.h"

// Joystick-class devices (flight sticks, throttles, rudder pedals, wheels: anything SDL does
// not know as a game controller): which axis / button / hat of which device does what.
// Pure logic, no SDL and no game headers, so tests/joy_bind_test.cpp builds it alone.
//
// Every device has its own binding set, kept under a device key ("<SDL GUID>#<n>": n tells
// two identical devices apart by the order SDL lists them) and saved in joystick.txt in
// the app's settings folder. A device that is not connected keeps its set for next time.
//
// Axis actions (Steer, Pitch, Throttle, Rudder, Gun up/down, Gun left/right) take one axis
// each, with invert / dead zone / response curve, and for the throttle "rest = minimum"
// (absolute lever: its rest position = 0). Button actions are the CONTROLLER BUTTONS page's
// actions (src/pad_remap.h: fire, brake, map, the 1998 hotkeys ...) and take a button or
// one direction of a hat. Binding a control on the page takes it from any other action of
// the same device (the page says so); the file may give one control two actions (a
// migrated joyconf.txt alias). Two devices may do the same action (two sticks): axes take
// the one pushed furthest, buttons add up.
//
// Nothing moves until the player moves it (src/joy_devices.h): an axis counts only after it
// has travelled away from where it rested when the device was seen (DeviceState::axisAwake),
// and a button or hat held at that moment counts only after its release (the mask is applied
// to DeviceState before Evaluate).
namespace JoyBind
{

enum Axis
{
    AX_STEER = 0,   // tanks: steer; aircraft: turn (the game banks by itself); host station: look left/right
    AX_PITCH,       // aircraft: nose up/down; tanks: drive (or gun, "Tank stick layout"); station: look up/down
    AX_THROTTLE,    // aircraft: speed; tanks in the throttle layout: drive
    AX_RUDDER,      // twist / pedals: adds to steering (the game has no separate yaw)
    AX_GUNY,        // gun / cannon up-down (the 1998 hat axis)
    AX_GUNX,        // gun left-right (the 1998 hat axis)
    AX_COUNT
};

enum Curve { CURVE_LINEAR = 0, CURVE_GENTLE, CURVE_SOFT, CURVE_COUNT };
static const int kDeadZoneSteps[] = { 0, 5, 10, 15, 20, 25 };   // percent
static const int kDeadZoneStepCount = 6;

enum SrcType { SRC_NONE = 0, SRC_AXIS, SRC_BUTTON, SRC_HAT };
enum HatDir { HAT_UP = 1, HAT_RIGHT = 2, HAT_DOWN = 4, HAT_LEFT = 8 };   // SDL_HAT_* values

struct Source
{
    int type = SRC_NONE;
    int index = 0;      // axis / button / hat number
    int dir = 0;        // hat: one HatDir
    bool operator==(const Source &o) const { return type == o.type && index == o.index && (type != SRC_HAT || dir == o.dir); }
    bool operator!=(const Source &o) const { return !(*this == o); }
};

std::string SourceName(const Source &s);             // "a0", "b11", "h0up", "none"
bool SourceFromName(const std::string &n, Source *s);

struct AxisBind
{
    Source src;              // SRC_AXIS or SRC_NONE
    bool invert = false;
    int deadZone = 10;       // percent
    int curve = CURVE_LINEAR;
    bool throttle = false;   // absolute lever, rest = minimum (AX_THROTTLE only)
};

struct DeviceBinds
{
    std::string name;        // the name SDL gave it, for the page and the file
    AxisBind axis[AX_COUNT];
    std::vector<Source> button;    // per PadRemap action (size = PadRemap::ActionCount())

    DeviceBinds();
    bool operator==(const DeviceBinds &o) const;
    bool operator!=(const DeviceBinds &o) const { return !(*this == o); }
};

// What a device looks like when it is first seen (defaults).
struct DeviceShape
{
    std::string name;
    int type = 0;                // SDL_JoystickType (0 = unknown)
    int axes = 0, buttons = 0, hats = 0;
    std::vector<int> axisInit;   // where each axis rested when the device settled; shorter = not known
};

enum DeviceKind { KIND_STICK = 0, KIND_THROTTLE, KIND_PEDALS, KIND_WHEEL };
enum { TYPE_WHEEL = 2, TYPE_FLIGHT_STICK = 4, TYPE_THROTTLE = 9 };   // the SDL_JoystickType values used here
DeviceKind KindFromName(const std::string &name);
DeviceKind KindOf(const DeviceShape &s);   // the SDL type first, then the name

// Admission (src/joy_devices.h): a device that does not look like a game control is not used.
// Returns NULL when it is admitted, else the reason (for the log).
const char *Ignored(const std::string &name, int type, int axes, int buttons, int hats);

// Defaults for a new device (only from where its axes rested once it settled; an axis whose
// rest is not known gets no rudder / throttle / gun job):
//   stick:    axis 0 = steer, axis 1 = pitch (each only if it rests in the middle); of the axes
//             after them the first one resting at an end (a throttle lever or slider) = throttle
//             with "rest = minimum" and the polarity of that end (rest = 0 thrust), the first one
//             resting in the middle (twist) = rudder; hat 0 = aim; buttons 0..7 = the 1998
//             joystick buttons (trigger = fire, machine gun, missile camera, brake, 4 key-list
//             buttons), only on a device with at least two axes
//   throttle: (SDL type throttle, or the name says "throttle" / "TWCS") axis 0 = throttle "rest =
//             minimum", polarity from its rest, the first centred axis after it = rudder; no buttons
//   pedals:   (name says "pedal" / "rudder") the first centred axis = rudder (toe brakes left free)
//   wheel:    (SDL type wheel, or the name says "wheel") axis 0 = steer if centred; nothing else
//             (pedal and button layouts differ too much to guess)
DeviceBinds Defaults(const DeviceShape &shape);

// Axis maths. raw = SDL value -32768..32767.
// Centred axis: -1..1 after invert, dead zone (rescaled so output starts at 0) and curve.
float CenteredValue(int raw, const AxisBind &b);
// Absolute throttle: 0 (rest) .. 1 (full). Rest = the raw maximum (+32767, pulled back, the usual
// way throttles report) unless inverted; the dead zone sits at the rest end.
float ThrottleValue(int raw, const AxisBind &b);
float ApplyCurve(float x, int curve);   // x in -1..1 (sign kept)

// Bind results for the page.
struct BindResult
{
    bool changed = false;
    bool isAxis = false;
    int other = -1;          // action of this device that lost the control (-1 none)
};
// Give axis action `ax` the axis `src` (SRC_NONE clears); an axis action using that axis loses it.
BindResult BindAxis(DeviceBinds &d, int ax, const Source &src);
// Give button action `act` (PadRemap index) the control `src`; another button action using it loses it.
BindResult BindButton(DeviceBinds &d, int act, const Source &src);
int AxisUsing(const DeviceBinds &d, const Source &src);     // -1 none
int ButtonUsing(const DeviceBinds &d, const Source &src);   // -1 none

// The live state of one device for one poll.
struct DeviceState
{
    std::vector<int> axes;       // raw
    std::vector<bool> buttons;   // masked: a button held when the device settled is false until released
    std::vector<int> hats;       // SDL hat bits (masked the same way)
    std::vector<bool> axisAwake; // empty = every axis counts; else an axis counts only when true
};

struct Output
{
    // centred axes -1..1; axis[AX_THROTTLE] is a centred (speed-change) throttle axis only
    float axis[AX_COUNT] = { 0, 0, 0, 0, 0, 0 };
    bool axisBound[AX_COUNT] = { false, false, false, false, false, false };   // a bound, awake axis took part
    // an absolute throttle lever ("rest = minimum"), kept apart from a centred throttle axis so the
    // two never swap meaning because one is pushed further: 0 (rest) .. 1 (full)
    bool leverBound = false;
    float lever = 0.0f;
    float leverMid = 0.0f;      // that lever about its physical middle: -1 (rest end) .. +1 (other end)
    bool pressed[64] = {};      // per PadRemap action, held now
};

// Adds one device's contribution: axes keep the larger magnitude, buttons add up.
void Evaluate(const DeviceBinds &d, const DeviceState &s, Output &out);
// The button actions as the CONTROLLER BUTTONS evaluation gives them (joy bits, hotkeys, ...).
// A diagonal of the aim actions gives 212 / 212 (the 1998 hat diagonal), not 300 / 300.
PadRemap::Output ButtonActions(const Output &o);

// Steering and rudder add up in the engine (input slider 12 = joyx + joyrudder); with a stick in
// play the rudder is trimmed so that the sum stays within -300..300.
int ClampRudder(int x, int rudder);

// Throttle arbitration, one call per poll. Rule: the input moved last wins between an absolute
// lever and the relative throttle inputs (game controller R1/L1, stick forward/back buttons, a
// centred throttle axis): a lever counts as moved when it appears (bound and awake) or changes by
// more than 2 %; a relative input counts when it starts (from 0) or changes by more than 15 of 300.
// On the same poll the relative input wins. A lever in charge that is gone (unplugged, cleared,
// reset) stays in charge at 0, no thrust, until another throttle input is used.
#define JOY_BIND_HAS_LEVER 1
struct ThrottleArb
{
    bool leverOn = false;
    bool leverSeen = false;
    float leverLast = 0.0f;
    int relLast = 0;
};
// returns the lever value in charge (0..1), or -1 when the relative input is in charge
float Arbitrate(ThrottleArb &a, bool leverBound, float lever, int rel);

// joystick.txt
//   [device <key>]
//   name = <SDL name>
//   axis_<steer|pitch|throttle|rudder|guny|gunx> = <a<n>|none> [invert] [dz=<pct>] [curve=<0..2>] [rest=min]
//   btn_<PadRemap action key> = <b<n>|h<n><up|down|left|right>|none>
// A device section lists every binding (it replaces the defaults whole). Unknown keys /
// actions / devices are kept out without failing; a broken file gives defaults.
const char *AxisKey(int ax);
std::string Serialize(const std::map<std::string, DeviceBinds> &all);
std::map<std::string, DeviceBinds> Parse(const std::string &text, std::vector<std::string> *warn = NULL);

// ---- the 1998 single-device mapping (joyconf.txt), ported exactly from the old winp.cpp ----
// A device the player chose in env/sdlJoy.txt or set up in joyconf.txt, and has not changed on
// the STICK AND THROTTLE page, keeps this mapping and its behaviour unchanged.
struct LegacyMap
{
    int axis[32];        // engine axis -> device axis (0 X, 1 Y, 2 throttle, 3 rudder)
    bool inv[32];
    int btn[32];         // engine button -> device button (0..7 used)
    int hat[4];          // engine hat -> device hat (0 used)
    LegacyMap();         // identity, nothing inverted
};
// The first line of joyconf.txt whose first word is this GUID (case-insensitive), "" if none.
std::string LegacyLineFor(const std::string &joyconf, const std::string &guid);
// Applies "aN:M / aN M / bN:M / hN:M ..." pairs exactly as the old parser did (a negative M
// inverts an axis and the invert is never undone; out-of-range pairs are skipped). Where the old
// parser threw (no number), the pair is skipped instead of ending the game.
void LegacyParse(const std::string &line, LegacyMap &m);

struct LegacyOut
{
    int x = 0, y = 0;    // -300..300 (JOYX, JOYY)
    int zx = 0, zy = 0;  // throttle (GetSlider negates it), rudder
    int povx = 0, povy = 0;
    uint32_t bits = 0;   // JOYB0..7
};
// One poll exactly as the old legacy branch: 20 % dead zone, raw / 109, clamp 300; throttle
// -300 (full ahead) on a device with 2 axes or fewer; hat diagonals 212.
LegacyOut LegacyEvaluate(const LegacyMap &m, const DeviceState &s);
int LegacyAxis(int raw, bool inv);

// The same mapping as STICK AND THROTTLE bindings (shown on the page; saved the first time the
// player changes something for that device): X / Y / throttle (a speed-change axis, not a
// lever) / rudder at 20 % dead zone, buttons 1-8, hat 0; two engine slots on one control stay.
DeviceBinds FromLegacy(const LegacyMap &m, const std::string &name);

}

#endif
