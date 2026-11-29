#ifndef PAD_REMAP_H_INCLUDED
#define PAD_REMAP_H_INCLUDED

#include <stdint.h>
#include <string>
#include <vector>

// Game controller button remapping (desktop): which pad button does which action.
// Pure logic, no SDL and no game headers, so tests/pad_remap_test.cpp builds it alone.
//
// Buttons use SDL's game controller button numbers (SDL_CONTROLLER_BUTTON_A = 0 ..
// SDL_CONTROLLER_BUTTON_TOUCHPAD = 20) plus the two triggers read as buttons
// (pressed past 8192 of 32767, as before). Names are SDL's mapping names
// ("a", "dpup", "righttrigger", ...); they are what a profile stores.
//
// Each action has at most one button and each button does at most one action;
// binding a button that another action uses swaps the two (the other action gets
// the old button of the one being changed, or none).
//
// Lock-out rule: Start/Options always opens the in-mission menu (Esc), whatever it is
// bound to, so a player can never lock themselves out of the menu.
//
// Profile (user.txt, new_input section): one line per action that differs from the
// default, "padbtn_<action> = <button name>" or "= none"; absent = default; unknown
// actions / button names are ignored.
namespace PadRemap
{

enum Button
{
    BTN_NONE = -1,
    BTN_A = 0, BTN_B, BTN_X, BTN_Y, BTN_BACK, BTN_GUIDE, BTN_START,
    BTN_LEFTSTICK, BTN_RIGHTSTICK, BTN_LEFTSHOULDER, BTN_RIGHTSHOULDER,
    BTN_DPUP, BTN_DPDOWN, BTN_DPLEFT, BTN_DPRIGHT,
    BTN_MISC1, BTN_PADDLE1, BTN_PADDLE2, BTN_PADDLE3, BTN_PADDLE4, BTN_TOUCHPAD,
    BTN_LEFTTRIGGER, BTN_RIGHTTRIGGER,
    BTN_COUNT
};

enum Kind
{
    KIND_JOYBIT,    // param = engine joystick button 0..7 (JOYB0..7: fire, MG, missile cam, brake, 4 free)
    KIND_THROTTLE,  // param = -300 forward / +300 back (momentary throttle, like R1/L1)
    KIND_HAT,       // param = 0 up, 1 down, 2 left, 3 right (gun aim; the right stick wins when used)
    KIND_ESC,       // the Esc key: in-mission menu
    KIND_PAUSE,     // the Pause key: single player pause
    KIND_INPBUTTON, // param = input button index held (4 = map waypoints)
    KIND_HOTKEY,    // param = game hotkey id (the 1998 key list), pressed once per press
};

struct Action
{
    const char *key;     // profile key suffix: padbtn_<key>
    const char *name;    // built-in English caption
    Kind kind;
    int param;
    Button def;          // default button = the hard-wired mapping of 0.8.2
};

enum Style
{
    STYLE_GENERIC = 0,   // "A / Cross"
    STYLE_XBOX,
    STYLE_PS4,
    STYLE_PS5,
};

int ActionCount();
const Action &GetAction(int i);
int FindAction(const std::string &key);        // case-insensitive, -1 = unknown
// The text id (Locale ADV block) of the caption of an action the 1998 key list has no line for (the drive,
// aim, menu, pause and joystick-button actions), -1 for the others: they show the 1998 key list's caption in
// the player's language. Its English text is the action's name.
int ActionTextId(int i);

const char *ButtonName(int btn);                // SDL mapping name, "none" for BTN_NONE
int ButtonFromName(const std::string &name);    // case-insensitive; "none" -> BTN_NONE; unknown -> -2
std::string ButtonLabel(int btn, Style style);  // what the player sees
// The text id (Locale ADV block) of a ButtonLabel that is words ("D-pad up", "Touchpad click", "Xbox button" ...), -1
// for a printed name ("A", "Cross", "LB", "R2" ...). Its English text is the label itself.
int ButtonLabelTextId(const std::string &label);

static const char *const kKeyPrefix = "padbtn_";

struct Bindings
{
    int8_t btn[64];        // per action (ActionCount() <= 64)
    bool explicitSet[64];  // set by a profile line since the last Reset (parse-time conflicts)

    Bindings() { Reset(); }
    void Reset();
    bool IsDefault() const;
    int ActionOn(int button) const;       // action using that button, -1 = none
    bool operator==(const Bindings &o) const;
    bool operator!=(const Bindings &o) const { return !(*this == o); }
};

struct BindResult
{
    bool changed = false;
    int other = -1;            // action that lost the button (-1 = none)
    int otherNow = BTN_NONE;   // its button now (the changed action's old one, or none)
};

// Give `action` the button `button` (BTN_NONE clears it); swaps on conflict.
BindResult Bind(Bindings &b, int action, int button);

// Profile line "padbtn_x = y": true when the key is one of ours (applied or safely
// ignored: unknown action or button name). A profile-set button taken from an action
// not set by the profile clears that one; between two profile lines the later wins.
bool ParseLine(Bindings &b, const std::string &key, const std::string &value, std::string *warn = NULL);

// "padbtn_<key> = <name>" for every action that differs from the default, table order.
std::vector<std::string> ProfileLines(const Bindings &b);

struct Output
{
    uint32_t joyBits = 0;      // engine JOYB0..7
    int throttle = 0;          // -300 forward / +300 back / 0
    int hatX = 0, hatY = 0;    // +-300 from buttons (hat up = +300)
    bool esc = false;          // the Esc key held (in-mission menu)
    bool pause = false;        // the Pause key held
    uint32_t inpButtons = 0;   // input buttons held (bit = index)
    uint64_t hotkeys = 0;      // hotkey ids held (bit = id, ids < 64)
};

// pressed[BTN_COUNT] = physical state this poll
Output Evaluate(const Bindings &b, const bool *pressed);

Bindings &Active();       // the live bindings (profile + page)

// ---------------------------------------------------------------------------
// Controller presets (CONTROLLER: 1998 / MODERN / CUSTOM, on the CONTROLLER BUTTONS page and
// the in-mission controller settings) and the two right-stick choices.
//
// A preset is a button table plus the two stick choices it starts with. Which preset is in
// use is read from the buttons alone (as the keys row reads the keys): the stick rows are the
// player's own choices and never make the row say CUSTOM.
//   1998    the button table above (Action::def) = 0.8.6; aircraft nose on the left stick,
//           the right stick turns a tank and moves its gun sideways
//   MODERN  B = jump to host station, X = add to squad, D-pad left / right = next squad leader /
//           next unit, D-pad up = map, D-pad down = Squadron Manager (no D-pad aiming, B and X
//           no longer joystick buttons 5 and 6); aircraft nose on the right stick (the left
//           stick's up / down = speed); in tanks the right stick only aims
//   CUSTOM  any other button set (the player's own). Switching from CUSTOM to a preset keeps
//           it aside; the row comes back to it after MODERN.
// Profile (new_input section): "padstick_nose = left|right|both", "padstick_side =
// turnaim|aim|updown" (absent = the 1998 choice), and while a CUSTOM set is kept aside
// "padcustom = yes", "padcustom_nose", "padcustom_side" and "padcustom_<action> = <button>"
// for its buttons that differ from 1998. An old profile has none of them: 1998 sticks, its
// own buttons (CUSTOM when it changed any).
enum Preset
{
    PRESET_1998 = 0,
    PRESET_MODERN,
    PRESET_CUSTOM,
};

// aircraft / helicopter nose (up and down)
enum Nose
{
    NOSE_LEFT = 0,  // the left stick (1998)
    NOSE_RIGHT,     // the right stick; the left stick's up / down sets the speed
    NOSE_BOTH,      // either stick (the left one still moves the nose)
    NOSE_COUNT
};

// the right stick's left / right in a tank or car
enum Side
{
    SIDE_TURNAIM = 0, // turns the tank and moves the gun sideways (1998, as since 0.8.2)
    SIDE_AIM,         // moves the gun sideways only
    SIDE_UPDOWN,      // nothing sideways: the right stick only moves the gun up and down
    SIDE_COUNT
};

struct Sticks
{
    int8_t nose = NOSE_LEFT;
    int8_t side = SIDE_TURNAIM;
    bool operator==(const Sticks &o) const { return nose == o.nose && side == o.side; }
    bool operator!=(const Sticks &o) const { return !(*this == o); }
};

// a CUSTOM set kept aside while a preset is in use
struct Kept
{
    bool set = false;
    Bindings btn;
    Sticks sticks;
    bool operator==(const Kept &o) const { return set == o.set && (!set || (btn == o.btn && sticks == o.sticks)); }
    bool operator!=(const Kept &o) const { return !(*this == o); }
};

Bindings PresetButtons(int preset);   // 1998 or MODERN (anything else: 1998)
Sticks PresetSticks(int preset);
int DetectPreset(const Bindings &b);  // by the buttons

// The row's next step: CUSTOM -> 1998 (the custom set kept aside), 1998 -> MODERN,
// MODERN -> the kept CUSTOM set if there is one, else 1998. Returns the preset now in use.
int NextPreset(Bindings &b, Sticks &s, Kept &k);
// "Reset to defaults": the 1998 buttons and stick choices; a CUSTOM set in use is kept aside first,
// exactly as NextPreset does, so the row can come back to it (the player's own buttons are never lost).
void ResetPreset(Bindings &b, Sticks &s, Kept &k);

Sticks &ActiveSticks();
Kept &ActiveKept();

// padstick_* / padcustom* profile lines: true when the key is one of these (applied, or
// ignored with a warning when the value is unknown).
bool ParseSetupLine(Sticks &s, Kept &k, const std::string &key, const std::string &value, std::string *warn = NULL);
// padstick_nose / padstick_side always, then the kept CUSTOM set's lines if there is one.
std::vector<std::string> SetupProfileLines(const Sticks &s, const Kept &k);
static const char *const kCustomPrefix = "padcustom";

// What the sticks do. Inputs are the pad's axes after the dead zone (-300..300, SDL signs:
// pushed up / left = negative), the throttle buttons (-300 forward / +300 back) and the
// aim buttons' hat (+300 up / right). Output = the engine's virtual joystick (winp joyx,
// joyy, joythrottle, joyrudder, joyhatx, joyhaty). With the 1998 choices the result is the
// 0.8.6 mapping for every vehicle.
enum Vehicle
{
    VEH_OTHER = 0, // menus, VR, nothing to drive: the 1998 mapping
    VEH_TANK,      // tanks (the gun turns sideways)
    VEH_CAR,       // cars: no sideways gun, so the right stick's left / right always steers (as in 1998)
    VEH_AIR,       // aircraft, helicopters, hover craft
    VEH_STATION,   // the host station and station guns (look / aim, no speed)
};
struct StickIn
{
    int lx = 0, ly = 0, rx = 0, ry = 0;
    int throttle = 0;
    int hatX = 0, hatY = 0;
};
struct StickOut
{
    int x = 0, y = 0, throttle = 0, rudder = 0, hatX = 0, hatY = 0;
};
StickOut MapSticks(const StickIn &in, const Sticks &s, int vehicle);

}

#endif
