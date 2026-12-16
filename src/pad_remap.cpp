#include "pad_remap.h"
#include "locale/strid.h"

#include <ctype.h>
#include <string.h>

namespace PadRemap
{

// Order = the order of the CONTROLLER BUTTONS page. The first block is everything a
// controller did before (defaults = the 0.8.2 mapping in winp.cpp); then the keyboard
// hotkeys of the 1998 key list (no default button). Not listed: Abort/Quit/Escape and
// Pause Game (= "In-mission menu" and "Pause" here) and Send Chat Message (needs typing).
static const Action kActions[] =
{
    { "fire",         "Fire weapon",                     KIND_JOYBIT,    0,    BTN_RIGHTTRIGGER },
    { "machinegun",   "Fire machine gun",                KIND_JOYBIT,    1,    BTN_LEFTTRIGGER },
    { "missilecam",   "Missile camera",                  KIND_JOYBIT,    2,    BTN_Y },
    { "brake",        "Brake",                           KIND_JOYBIT,    3,    BTN_A },
    { "forward",      "Drive forward / climb",           KIND_THROTTLE, -300,  BTN_RIGHTSHOULDER },
    { "reverse",      "Drive back / descend",            KIND_THROTTLE,  300,  BTN_LEFTSHOULDER },
    { "aimup",        "Aim up",                          KIND_HAT,       0,    BTN_DPUP },
    { "aimdown",      "Aim down",                        KIND_HAT,       1,    BTN_DPDOWN },
    { "aimleft",      "Aim left",                        KIND_HAT,       2,    BTN_DPLEFT },
    { "aimright",     "Aim right",                       KIND_HAT,       3,    BTN_DPRIGHT },
    { "menu",         "In-mission menu",                 KIND_ESC,       0,    BTN_START },
    { "pause",        "Pause",                           KIND_PAUSE,     0,    BTN_BACK },
    { "pause2",       "Pause (second button)",           KIND_PAUSE,     0,    BTN_TOUCHPAD },
    { "joyb4",        "Joystick button 5 (key list)",    KIND_JOYBIT,    4,    BTN_B },
    { "joyb5",        "Joystick button 6 (key list)",    KIND_JOYBIT,    5,    BTN_X },
    { "joyb6",        "Joystick button 7 (key list)",    KIND_JOYBIT,    6,    BTN_LEFTSTICK },
    { "joyb7",        "Joystick button 8 (key list)",    KIND_JOYBIT,    7,    BTN_RIGHTSTICK },
    { "waypoints",    "Map: set waypoints (hold)",       KIND_INPBUTTON, 4,    BTN_NONE },
    { "map",          "Map on/off",                      KIND_HOTKEY,    8,    BTN_NONE },
    { "squadmanager", "Squadron manager on/off",         KIND_HOTKEY,    9,    BTN_NONE },
    { "order",        "Give order to units",             KIND_HOTKEY,    0,    BTN_NONE },
    { "create",       "Create vehicle or building",      KIND_HOTKEY,    2,    BTN_NONE },
    { "add",          "Add vehicle to current squad",    KIND_HOTKEY,    3,    BTN_NONE },
    { "nextunit",     "Cycle through units",             KIND_HOTKEY,    22,   BTN_NONE },
    { "nextleader",   "Cycle through squad leaders",     KIND_HOTKEY,    20,   BTN_NONE },
    { "tohost",       "Jump to host station",            KIND_HOTKEY,    21,   BTN_NONE },
    { "toleader",     "Jump to current squad leader",    KIND_HOTKEY,    23,   BTN_NONE },
    { "lastunit",     "Jump to last occupied unit",      KIND_HOTKEY,    44,   BTN_NONE },
    { "lastmessage",  "Jump to last message sender",     KIND_HOTKEY,    31,   BTN_NONE },
    { "jump",         "Jump into vehicle",               KIND_HOTKEY,    4,    BTN_NONE },
    { "turret",       "Host station bridge to gun turret", KIND_HOTKEY,  1,    BTN_NONE },
    { "becomeleader", "Become current squad leader",     KIND_HOTKEY,    45,   BTN_NONE },
    { "beam",         "Beam host station",               KIND_HOTKEY,    7,    BTN_NONE },
    { "aggr1",        "Aggressiveness level 1",          KIND_HOTKEY,    38,   BTN_NONE },
    { "aggr2",        "Aggressiveness level 2",          KIND_HOTKEY,    39,   BTN_NONE },
    { "aggr3",        "Aggressiveness level 3",          KIND_HOTKEY,    40,   BTN_NONE },
    { "aggr4",        "Aggressiveness level 4",          KIND_HOTKEY,    41,   BTN_NONE },
    { "aggr5",        "Aggressiveness level 5",          KIND_HOTKEY,    42,   BTN_NONE },
    { "hud",          "HUD on/off",                      KIND_HOTKEY,    25,   BTN_NONE },
    { "infolog",      "Information log on/off",          KIND_HOTKEY,    27,   BTN_NONE },
    { "mapdetail",    "Map: sector detail",              KIND_HOTKEY,    10,   BTN_NONE },
    { "mapowner",     "Map: sector ownership",           KIND_HOTKEY,    11,   BTN_NONE },
    { "mapstatus",    "Map: vehicle status",             KIND_HOTKEY,    12,   BTN_NONE },
    { "mapsize",      "Map: toggle size",                KIND_HOTKEY,    18,   BTN_NONE },
    { "maplock",      "Map: lock on occupied unit",      KIND_HOTKEY,    14,   BTN_NONE },
    { "zoomin",       "Map: zoom in",                    KIND_HOTKEY,    16,   BTN_NONE },
    { "zoomout",      "Map: zoom out",                   KIND_HOTKEY,    17,   BTN_NONE },
    { "analyzer",     "Situation analyzer",              KIND_HOTKEY,    46,   BTN_NONE },
    { "help",         "Help",                            KIND_HOTKEY,    43,   BTN_NONE },
    { "ping",         "Co-op: ping",                     KIND_HOTKEY,    52,   BTN_NONE },   // src/coop_ping.h (no game hotkey)
};

static const int kActionCount = (int)(sizeof(kActions) / sizeof(kActions[0]));
static_assert(sizeof(kActions) / sizeof(kActions[0]) <= 64, "Bindings holds 64 actions");

static const char *const kNames[BTN_COUNT] =
{
    "a", "b", "x", "y", "back", "guide", "start",
    "leftstick", "rightstick", "leftshoulder", "rightshoulder",
    "dpup", "dpdown", "dpleft", "dpright",
    "misc1", "paddle1", "paddle2", "paddle3", "paddle4", "touchpad",
    "lefttrigger", "righttrigger",
};

static bool SameNoCase(const std::string &a, const char *b)
{
    size_t n = strlen(b);
    if ( a.size() != n )
        return false;
    for (size_t i = 0; i < n; i++)
        if ( tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]) )
            return false;
    return true;
}

int ActionCount()
{
    return kActionCount;
}

const Action &GetAction(int i)
{
    return kActions[(i >= 0 && i < kActionCount) ? i : 0];
}

int FindAction(const std::string &key)
{
    for (int i = 0; i < kActionCount; i++)
        if ( SameNoCase(key, kActions[i].key) )
            return i;
    return -1;
}

int ActionTextId(int i)
{
    static const struct { const char *key; int id; } kOwn[] =
    {
        { "forward",  Locale::ADV_PADACT_FORWARD },  { "reverse",   Locale::ADV_PADACT_REVERSE },
        { "aimup",    Locale::ADV_PADACT_AIMUP },    { "aimdown",   Locale::ADV_PADACT_AIMDOWN },
        { "aimleft",  Locale::ADV_PADACT_AIMLEFT },  { "aimright",  Locale::ADV_PADACT_AIMRIGHT },
        { "menu",     Locale::ADV_PADACT_MENU },     { "pause",     Locale::ADV_PADACT_PAUSE },
        { "pause2",   Locale::ADV_PADACT_PAUSE2 },   { "joyb4",     Locale::ADV_PADACT_JOYB4 },
        { "joyb5",    Locale::ADV_PADACT_JOYB5 },    { "joyb6",     Locale::ADV_PADACT_JOYB6 },
        { "joyb7",    Locale::ADV_PADACT_JOYB7 },
    };
    if ( i < 0 || i >= kActionCount )
        return -1;
    for (const auto &o : kOwn)
        if ( !strcmp(o.key, kActions[i].key) )
            return o.id;
    return -1;
}

const char *ButtonName(int btn)
{
    if ( btn < 0 || btn >= BTN_COUNT )
        return "none";
    return kNames[btn];
}

int ButtonFromName(const std::string &name)
{
    if ( SameNoCase(name, "none") )
        return BTN_NONE;
    for (int i = 0; i < BTN_COUNT; i++)
        if ( SameNoCase(name, kNames[i]) )
            return i;
    return -2;
}

std::string ButtonLabel(int btn, Style style)
{
    struct L { const char *gen, *xbox, *ps4, *ps5; };
    static const L labels[BTN_COUNT] =
    {
        { "A / Cross",          "A",            "Cross",      "Cross" },
        { "B / Circle",         "B",            "Circle",     "Circle" },
        { "X / Square",         "X",            "Square",     "Square" },
        { "Y / Triangle",       "Y",            "Triangle",   "Triangle" },
        { "Back / Share",       "View (Back)",  "Share",      "Create" },
        { "Guide / PS",         "Xbox button",  "PS button",  "PS button" },
        { "Start / Options",    "Menu (Start)", "Options",    "Options" },
        { "L3 (left stick)",    "Left stick click",  "L3",    "L3" },
        { "R3 (right stick)",   "Right stick click", "R3",    "R3" },
        { "L1 / LB",            "LB",           "L1",         "L1" },
        { "R1 / RB",            "RB",           "R1",         "R1" },
        { "D-pad up",           "D-pad up",     "D-pad up",   "D-pad up" },
        { "D-pad down",         "D-pad down",   "D-pad down", "D-pad down" },
        { "D-pad left",         "D-pad left",   "D-pad left", "D-pad left" },
        { "D-pad right",        "D-pad right",  "D-pad right","D-pad right" },
        { "Misc (Share / Mic)", "Share",        "Misc",       "Mic" },
        { "Paddle 1",           "Paddle P1",    "Paddle 1",   "Paddle 1" },
        { "Paddle 2",           "Paddle P2",    "Paddle 2",   "Paddle 2" },
        { "Paddle 3",           "Paddle P3",    "Paddle 3",   "Paddle 3" },
        { "Paddle 4",           "Paddle P4",    "Paddle 4",   "Paddle 4" },
        { "Touchpad click",     "Touchpad",     "Touchpad",   "Touchpad" },
        { "L2 / LT",            "LT",           "L2",         "L2" },
        { "R2 / RT",            "RT",           "R2",         "R2" },
    };
    if ( btn < 0 || btn >= BTN_COUNT )
        return "-";
    const L &l = labels[btn];
    switch ( style )
    {
    case STYLE_XBOX: return l.xbox;
    case STYLE_PS4:  return l.ps4;
    case STYLE_PS5:  return l.ps5;
    default:         return l.gen;
    }
}

int ButtonLabelTextId(const std::string &label)
{
    static const struct { const char *en; int id; } kWords[] =
    {
        { "D-pad up", Locale::ADV_PADBTN_DUP },
        { "D-pad down", Locale::ADV_PADBTN_DDOWN },
        { "D-pad left", Locale::ADV_PADBTN_DLEFT },
        { "D-pad right", Locale::ADV_PADBTN_DRIGHT },
        { "Touchpad click", Locale::ADV_PADBTN_TOUCHCLICK },
        { "Touchpad", Locale::ADV_PADBTN_TOUCH },
        { "Left stick click", Locale::ADV_PADBTN_LSCLICK },
        { "Right stick click", Locale::ADV_PADBTN_RSCLICK },
        { "L3 (left stick)", Locale::ADV_PADBTN_L3 },
        { "R3 (right stick)", Locale::ADV_PADBTN_R3 },
        { "Xbox button", Locale::ADV_PADBTN_XBOX },
        { "PS button", Locale::ADV_PADBTN_PS },
    };
    for (const auto &w : kWords)
        if ( label == w.en )
            return w.id;
    return -1;
}

void Bindings::Reset()
{
    for (int i = 0; i < 64; i++)
    {
        btn[i] = (i < kActionCount) ? (int8_t)kActions[i].def : (int8_t)BTN_NONE;
        explicitSet[i] = false;
    }
}

bool Bindings::IsDefault() const
{
    for (int i = 0; i < kActionCount; i++)
        if ( btn[i] != kActions[i].def )
            return false;
    return true;
}

int Bindings::ActionOn(int button) const
{
    if ( button < 0 || button >= BTN_COUNT )
        return -1;
    for (int i = 0; i < kActionCount; i++)
        if ( btn[i] == button )
            return i;
    return -1;
}

bool Bindings::operator==(const Bindings &o) const
{
    for (int i = 0; i < kActionCount; i++)
        if ( btn[i] != o.btn[i] )
            return false;
    return true;
}

BindResult Bind(Bindings &b, int action, int button)
{
    BindResult r;
    if ( action < 0 || action >= kActionCount || button < BTN_NONE || button >= BTN_COUNT )
        return r;
    const int old = b.btn[action];
    if ( old == button )
        return r;
    r.changed = true;
    if ( button != BTN_NONE )
    {
        const int other = b.ActionOn(button);
        if ( other >= 0 && other != action )
        {
            b.btn[other] = (int8_t)old;
            r.other = other;
            r.otherNow = old;
        }
    }
    b.btn[action] = (int8_t)button;
    return r;
}

static std::string Trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if ( a == std::string::npos )
        return std::string();
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(a, e - a + 1);
}

bool ParseLine(Bindings &b, const std::string &keyIn, const std::string &valueIn, std::string *warn)
{
    const std::string key = Trim(keyIn);
    const size_t pl = strlen(kKeyPrefix);
    if ( key.size() < pl || !SameNoCase(key.substr(0, pl), kKeyPrefix) )
        return false;

    const int action = FindAction(key.substr(pl));
    // value: up to an inline comment
    std::string value = valueIn;
    size_t sc = value.find(';');
    if ( sc != std::string::npos )
        value = value.substr(0, sc);
    value = Trim(value);
    const int button = ButtonFromName(value);

    if ( action < 0 || button == -2 )
    {
        if ( warn )
            *warn = (action < 0) ? "unknown controller action " + key : "unknown controller button '" + value + "' for " + key;
        return true; // ours, ignored
    }

    if ( button != BTN_NONE )
    {
        for (int i = 0; i < kActionCount; i++)
        {
            if ( i != action && b.btn[i] == button )
            {
                b.btn[i] = BTN_NONE; // the later profile line wins; a default gives way
                if ( warn && b.explicitSet[i] )
                    *warn = std::string("controller button ") + ButtonName(button) + " set twice, kept for " + key;
            }
        }
    }
    b.btn[action] = (int8_t)button;
    b.explicitSet[action] = true;
    return true;
}

std::vector<std::string> ProfileLines(const Bindings &b)
{
    std::vector<std::string> l;
    for (int i = 0; i < kActionCount; i++)
        if ( b.btn[i] != kActions[i].def )
            l.push_back(std::string(kKeyPrefix) + kActions[i].key + " = " + ButtonName(b.btn[i]));
    return l;
}

Output Evaluate(const Bindings &b, const bool *pressed)
{
    Output o;
    bool hat[4] = { false, false, false, false };
    for (int i = 0; i < kActionCount; i++)
    {
        const int bt = b.btn[i];
        if ( bt < 0 || bt >= BTN_COUNT || !pressed[bt] )
            continue;
        const Action &a = kActions[i];
        switch ( a.kind )
        {
        case KIND_JOYBIT:    o.joyBits |= 1u << a.param; break;
        case KIND_THROTTLE:  o.throttle += a.param; break;
        case KIND_HAT:       hat[a.param] = true; break;
        case KIND_ESC:       o.esc = true; break;
        case KIND_PAUSE:     o.pause = true; break;
        case KIND_INPBUTTON: o.inpButtons |= 1u << a.param; break;
        case KIND_HOTKEY:    o.hotkeys |= (uint64_t)1 << a.param; break;
        }
    }
    // same precedence as the old D-pad code: up before down, right before left
    o.hatY = hat[0] ? 300 : (hat[1] ? -300 : 0);
    o.hatX = hat[3] ? 300 : (hat[2] ? -300 : 0);
    // lock-out rule: Start always opens the menu
    if ( pressed[BTN_START] )
        o.esc = true;
    return o;
}

Bindings &Active()
{
    static Bindings b;
    return b;
}

// ---------------------------------------------------------------------------
// presets

// MODERN: the buttons that differ from 1998 (every other action keeps its 1998 button)
static const struct { const char *key; Button btn; } kModern[] =
{
    { "aimup",        BTN_NONE },
    { "aimdown",      BTN_NONE },
    { "aimleft",      BTN_NONE },
    { "aimright",     BTN_NONE },
    { "joyb4",        BTN_NONE },
    { "joyb5",        BTN_NONE },
    { "tohost",       BTN_B },
    { "add",          BTN_X },
    { "nextleader",   BTN_DPLEFT },
    { "nextunit",     BTN_DPRIGHT },
    { "map",          BTN_DPUP },
    { "squadmanager", BTN_DPDOWN },
};

Bindings PresetButtons(int preset)
{
    Bindings b;
    if ( preset == PRESET_MODERN )
        for (const auto &m : kModern)
        {
            const int a = FindAction(m.key);
            if ( a >= 0 )
                b.btn[a] = (int8_t)m.btn;
        }
    for (int i = 0; i < 64; i++)
        b.explicitSet[i] = false;
    return b;
}

Sticks PresetSticks(int preset)
{
    Sticks s;
    if ( preset == PRESET_MODERN )
    {
        s.nose = NOSE_RIGHT;
        s.side = SIDE_AIM;
    }
    return s;
}

int DetectPreset(const Bindings &b)
{
    if ( b == PresetButtons(PRESET_1998) )
        return PRESET_1998;
    if ( b == PresetButtons(PRESET_MODERN) )
        return PRESET_MODERN;
    return PRESET_CUSTOM;
}

int NextPreset(Bindings &b, Sticks &s, Kept &k)
{
    const int now = DetectPreset(b);
    int next = PRESET_1998;
    if ( now == PRESET_CUSTOM )
    {
        k.set = true;
        k.btn = b;
        k.sticks = s;
        next = PRESET_1998;
    }
    else if ( now == PRESET_1998 )
        next = PRESET_MODERN;
    else if ( k.set )
    {
        b = k.btn;
        s = k.sticks;
        return DetectPreset(b);
    }
    b = PresetButtons(next);
    s = PresetSticks(next);
    return next;
}

void ResetPreset(Bindings &b, Sticks &s, Kept &k)
{
    if ( DetectPreset(b) == PRESET_CUSTOM )
    {
        k.set = true;
        k.btn = b;
        k.sticks = s;
    }
    b = PresetButtons(PRESET_1998);
    s = PresetSticks(PRESET_1998);
}

Sticks &ActiveSticks()
{
    static Sticks s;
    return s;
}

Kept &ActiveKept()
{
    static Kept k;
    return k;
}

static const char *const kNoseNames[NOSE_COUNT] = { "left", "right", "both" };
static const char *const kSideNames[SIDE_COUNT] = { "turnaim", "aim", "updown" };

static int NameIndex(const std::string &v, const char *const *names, int n)
{
    for (int i = 0; i < n; i++)
        if ( SameNoCase(v, names[i]) )
            return i;
    return -1;
}

bool ParseSetupLine(Sticks &s, Kept &k, const std::string &keyIn, const std::string &valueIn, std::string *warn)
{
    const std::string key = Trim(keyIn);
    std::string value = valueIn;
    const size_t sc = value.find(';');
    if ( sc != std::string::npos )
        value = value.substr(0, sc);
    value = Trim(value);

    Sticks *target = NULL;
    std::string what;
    if ( SameNoCase(key, "padstick_nose") || SameNoCase(key, "padstick_side") )
    {
        target = &s;
        what = key.substr(9);
    }
    else if ( SameNoCase(key, "padcustom_nose") || SameNoCase(key, "padcustom_side") )
    {
        k.set = true;
        target = &k.sticks;
        what = key.substr(10);
    }
    if ( target )
    {
        const bool nose = SameNoCase(what, "nose");
        const int v = nose ? NameIndex(value, kNoseNames, NOSE_COUNT) : NameIndex(value, kSideNames, SIDE_COUNT);
        if ( v < 0 )
        {
            if ( warn )
                *warn = "unknown value '" + value + "' for " + key;
            return true;
        }
        if ( nose )
            target->nose = (int8_t)v;
        else
            target->side = (int8_t)v;
        return true;
    }
    if ( SameNoCase(key, kCustomPrefix) )
    {
        k.set = true;
        return true;
    }
    const size_t pl = strlen(kCustomPrefix) + 1;
    if ( key.size() > pl && SameNoCase(key.substr(0, pl), (std::string(kCustomPrefix) + "_").c_str()) )
    {
        k.set = true;
        return ParseLine(k.btn, std::string(kKeyPrefix) + key.substr(pl), value, warn);
    }
    return false;
}

std::vector<std::string> SetupProfileLines(const Sticks &s, const Kept &k)
{
    std::vector<std::string> l;
    l.push_back(std::string("padstick_nose = ") + kNoseNames[s.nose >= 0 && s.nose < NOSE_COUNT ? s.nose : 0]);
    l.push_back(std::string("padstick_side = ") + kSideNames[s.side >= 0 && s.side < SIDE_COUNT ? s.side : 0]);
    if ( k.set )
    {
        l.push_back(std::string(kCustomPrefix) + " = yes");
        l.push_back(std::string(kCustomPrefix) + "_nose = " + kNoseNames[k.sticks.nose >= 0 && k.sticks.nose < NOSE_COUNT ? k.sticks.nose : 0]);
        l.push_back(std::string(kCustomPrefix) + "_side = " + kSideNames[k.sticks.side >= 0 && k.sticks.side < SIDE_COUNT ? k.sticks.side : 0]);
        for (const std::string &b : ProfileLines(k.btn))
            l.push_back(std::string(kCustomPrefix) + "_" + b.substr(strlen(kKeyPrefix)));
    }
    return l;
}

static int Clamp300(int v)
{
    return v > 300 ? 300 : (v < -300 ? -300 : v);
}

StickOut MapSticks(const StickIn &in, const Sticks &s, int vehicle)
{
    // 1998 (0.8.6): left stick = joyx / joyy, right stick X = rudder and hat X, right stick Y =
    // hat Y (up = +300), the aim buttons' hat only while the right stick is idle
    StickOut o;
    o.x = in.lx;
    o.y = in.ly;
    o.throttle = in.throttle;
    o.rudder = in.rx;
    int hx = in.rx, hy = -in.ry;

    if ( vehicle == VEH_TANK )
    {
        if ( s.side != SIDE_TURNAIM )
            o.rudder = 0;
        if ( s.side == SIDE_UPDOWN )
            hx = 0;
    }
    // VEH_CAR: as 1998 whatever the side choice: a car has no sideways gun, so its right stick's
    // left / right steers (rudder) and its up / down moves the gun
    else if ( vehicle == VEH_AIR )
    {
        if ( s.nose == NOSE_RIGHT )
        {
            o.y = in.ry;
            o.throttle = Clamp300(in.throttle + in.ly); // pushed up = negative = ahead
        }
        else if ( s.nose == NOSE_BOTH )
            o.y = Clamp300(in.ly + in.ry);
    }
    else if ( vehicle == VEH_STATION )
    {
        // no speed to set: either stick looks / aims up and down
        if ( s.nose != NOSE_LEFT )
            o.y = Clamp300(in.ly + in.ry);
    }

    if ( hx == 0 && hy == 0 )
    {
        hx = in.hatX;
        hy = in.hatY;
    }
    o.hatX = hx;
    o.hatY = hy;
    return o;
}

}
