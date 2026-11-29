#include "joy_bind.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace JoyBind
{

static const char *const kAxisKeys[AX_COUNT] = { "steer", "pitch", "throttle", "rudder", "guny", "gunx" };

const char *AxisKey(int ax)
{
    return (ax >= 0 && ax < AX_COUNT) ? kAxisKeys[ax] : "?";
}

static std::string Lower(const std::string &s)
{
    std::string r = s;
    for (char &c : r)
        c = (char)tolower((unsigned char)c);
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

static bool ReadInt(const std::string &s, int *v)
{
    if ( s.empty() )
        return false;
    char *end = NULL;
    long l = strtol(s.c_str(), &end, 10);
    if ( !end || *end || l < 0 || l > 255 )
        return false;
    *v = (int)l;
    return true;
}

std::string SourceName(const Source &s)
{
    switch ( s.type )
    {
    case SRC_AXIS:   return "a" + std::to_string(s.index);
    case SRC_BUTTON: return "b" + std::to_string(s.index);
    case SRC_HAT:
    {
        const char *d = s.dir == HAT_UP ? "up" : s.dir == HAT_DOWN ? "down" : s.dir == HAT_LEFT ? "left" : "right";
        return "h" + std::to_string(s.index) + d;
    }
    default:         return "none";
    }
}

bool SourceFromName(const std::string &nIn, Source *s)
{
    const std::string n = Lower(Trim(nIn));
    Source r;
    if ( n == "none" || n.empty() )
    {
        *s = r;
        return true;
    }
    if ( n[0] == 'a' || n[0] == 'b' )
    {
        int v;
        if ( !ReadInt(n.substr(1), &v) )
            return false;
        r.type = n[0] == 'a' ? SRC_AXIS : SRC_BUTTON;
        r.index = v;
        *s = r;
        return true;
    }
    if ( n[0] == 'h' )
    {
        static const struct { const char *nm; int d; } dirs[] = { {"up", HAT_UP}, {"down", HAT_DOWN}, {"left", HAT_LEFT}, {"right", HAT_RIGHT} };
        for (const auto &d : dirs)
        {
            const size_t l = strlen(d.nm);
            if ( n.size() > l + 1 && n.compare(n.size() - l, l, d.nm) == 0 )
            {
                int v;
                if ( !ReadInt(n.substr(1, n.size() - 1 - l), &v) )
                    return false;
                r.type = SRC_HAT;
                r.index = v;
                r.dir = d.d;
                *s = r;
                return true;
            }
        }
    }
    return false;
}

DeviceBinds::DeviceBinds()
{
    button.resize(PadRemap::ActionCount());
}

static bool SameAxis(const AxisBind &a, const AxisBind &b)
{
    return a.src == b.src && a.invert == b.invert && a.deadZone == b.deadZone && a.curve == b.curve && a.throttle == b.throttle;
}

bool DeviceBinds::operator==(const DeviceBinds &o) const
{
    for (int i = 0; i < AX_COUNT; i++)
        if ( !SameAxis(axis[i], o.axis[i]) )
            return false;
    return button == o.button;
}

DeviceKind KindFromName(const std::string &name)
{
    const std::string n = Lower(name);
    if ( n.find("pedal") != std::string::npos || n.find("rudder") != std::string::npos )
        return KIND_PEDALS;
    if ( n.find("throttle") != std::string::npos || n.find("twcs") != std::string::npos )
        return KIND_THROTTLE;
    if ( n.find("wheel") != std::string::npos || n.find("racing") != std::string::npos )
        return KIND_WHEEL;
    return KIND_STICK;
}

DeviceKind KindOf(const DeviceShape &s)
{
    const DeviceKind byName = KindFromName(s.name);
    if ( byName == KIND_PEDALS )
        return KIND_PEDALS;   // pedals often report as a "flight stick"
    if ( s.type == TYPE_WHEEL )
        return KIND_WHEEL;
    if ( s.type == TYPE_THROTTLE )
        return KIND_THROTTLE;
    return byName;
}

const char *Ignored(const std::string &name, int type, int axes, int buttons, int hats)
{
    // SDL_JOYSTICK_TYPE_DANCE_PAD 5, GUITAR 6, DRUM_KIT 7: not vehicle controls (their axes idle at ends)
    if ( type == 5 || type == 6 || type == 7 )
        return "SDL type dance pad / guitar / drum kit";
    if ( axes <= 0 && buttons <= 0 && hats <= 0 )
        return "no axes, buttons or hats";
    if ( axes > 32 )
        return "more than 32 axes (not a game control)";
    if ( buttons > 128 )
        return "more than 128 buttons (a keyboard-like interface)";
    static const char *const patterns[] = {
        "accelerometer", "gyro", "motion sensor", "sensor", "keyboard", "mouse", "trackpad", "touchpad",
        "touchscreen", "touch screen", "digitizer", "tablet", "rgb", "led controller", "lighting",
        "virtual hid", "consumer control", "system control", "vendor defined", "webcam", "camera",
        "headset", "headphone", "speaker", "microphone", "audio", "battery", "power supply",
    };
    const std::string n = Lower(name);
    for (const char *p : patterns)
        if ( n.find(p) != std::string::npos )
            return p;
    return NULL;
}

// where axis a rested: 0 unknown, 1 middle, 2 high end (+), 3 low end (-)
static int Rest(const DeviceShape &s, int a)
{
    if ( a >= (int)s.axisInit.size() )
        return 0;
    const int v = s.axisInit[a];
    if ( v > 24000 )
        return 2;
    if ( v < -24000 )
        return 3;
    if ( v > -16000 && v < 16000 )
        return 1;
    return 0;   // somewhere in between: not a rest a default can trust
}

static int FindAction(const char *key)
{
    return PadRemap::FindAction(key);
}

static void SetThrottle(DeviceBinds &d, int a, int rest)
{
    d.axis[AX_THROTTLE].src = Source{SRC_AXIS, a, 0};
    d.axis[AX_THROTTLE].throttle = true;
    d.axis[AX_THROTTLE].deadZone = 5;
    d.axis[AX_THROTTLE].invert = rest == 3;   // rest at the low end: invert, so rest = 0 thrust
}

DeviceBinds Defaults(const DeviceShape &s)
{
    DeviceBinds d;
    d.name = s.name;
    const DeviceKind kind = KindOf(s);
    auto setAxis = [&](int ax, int a) {
        d.axis[ax].src.type = SRC_AXIS;
        d.axis[ax].src.index = a;
    };

    if ( kind == KIND_THROTTLE )
    {
        if ( s.axes > 0 && Rest(s, 0) != 0 )
            SetThrottle(d, 0, Rest(s, 0));
        for (int a = 1; a < s.axes; a++)
            if ( Rest(s, a) == 1 )
            {
                setAxis(AX_RUDDER, a);
                break;
            }
        return d;
    }

    if ( kind == KIND_PEDALS )
    {
        for (int a = 0; a < s.axes; a++)
            if ( Rest(s, a) == 1 )
            {
                setAxis(AX_RUDDER, a);
                break;
            }
        return d;
    }

    if ( kind == KIND_WHEEL )
    {
        if ( s.axes > 0 && Rest(s, 0) == 1 )
            setAxis(AX_STEER, 0);
        return d;
    }

    if ( s.axes > 0 && Rest(s, 0) == 1 )
        setAxis(AX_STEER, 0);
    if ( s.axes > 1 && Rest(s, 1) == 1 )
        setAxis(AX_PITCH, 1);
    for (int a = 2; a < s.axes; a++)
    {
        const int r = Rest(s, a);
        if ( r == 2 || r == 3 )
        {
            if ( d.axis[AX_THROTTLE].src.type == SRC_NONE )
                SetThrottle(d, a, r);
        }
        else if ( r == 1 && d.axis[AX_RUDDER].src.type == SRC_NONE )
            setAxis(AX_RUDDER, a);
    }

    if ( s.axes < 2 )
        return d;   // a button-only interface gets no buttons by default

    if ( s.hats > 0 )
    {
        static const struct { const char *k; int dir; } hat[] = { {"aimup", HAT_UP}, {"aimdown", HAT_DOWN}, {"aimleft", HAT_LEFT}, {"aimright", HAT_RIGHT} };
        for (const auto &h : hat)
        {
            const int act = FindAction(h.k);
            if ( act >= 0 )
            {
                d.button[act].type = SRC_HAT;
                d.button[act].index = 0;
                d.button[act].dir = h.dir;
            }
        }
    }

    // the 1998 joystick buttons 1..8
    static const char *const btn[8] = { "fire", "machinegun", "missilecam", "brake", "joyb4", "joyb5", "joyb6", "joyb7" };
    for (int b = 0; b < 8 && b < s.buttons; b++)
    {
        const int act = FindAction(btn[b]);
        if ( act >= 0 )
        {
            d.button[act].type = SRC_BUTTON;
            d.button[act].index = b;
        }
    }
    return d;
}

float ApplyCurve(float x, int curve)
{
    // blend of linear and cubic: gentler near the centre, full travel still reaches 1
    const float k = curve == CURVE_GENTLE ? 0.5f : (curve == CURVE_SOFT ? 1.0f : 0.0f);
    return (1.0f - k) * x + k * x * x * x;
}

static float Norm(int raw)
{
    float n = raw / 32767.0f;
    if ( n > 1.0f )
        n = 1.0f;
    if ( n < -1.0f )
        n = -1.0f;
    return n;
}

float CenteredValue(int raw, const AxisBind &b)
{
    float n = Norm(raw);
    if ( b.invert )
        n = -n;
    const float dz = b.deadZone / 100.0f;
    const float m = fabsf(n);
    if ( m <= dz || dz >= 1.0f )
        return 0.0f;
    float v = (m - dz) / (1.0f - dz);
    if ( v > 1.0f )
        v = 1.0f;
    v = ApplyCurve(v, b.curve);
    return n < 0 ? -v : v;
}

float ThrottleValue(int raw, const AxisBind &b)
{
    float n = Norm(raw);
    if ( b.invert )
        n = -n;
    float t = (1.0f - n) * 0.5f;   // +1 (rest) -> 0, -1 -> 1
    const float dz = b.deadZone / 100.0f;
    if ( t <= dz || dz >= 1.0f )
        return 0.0f;
    t = (t - dz) / (1.0f - dz);
    if ( t > 1.0f )
        t = 1.0f;
    return ApplyCurve(t, b.curve);
}

int AxisUsing(const DeviceBinds &d, const Source &src)
{
    if ( src.type == SRC_NONE )
        return -1;
    for (int i = 0; i < AX_COUNT; i++)
        if ( d.axis[i].src == src )
            return i;
    return -1;
}

int ButtonUsing(const DeviceBinds &d, const Source &src)
{
    if ( src.type == SRC_NONE )
        return -1;
    for (size_t i = 0; i < d.button.size(); i++)
        if ( d.button[i] == src )
            return (int)i;
    return -1;
}

BindResult BindAxis(DeviceBinds &d, int ax, const Source &src)
{
    BindResult r;
    r.isAxis = true;
    if ( ax < 0 || ax >= AX_COUNT || (src.type != SRC_AXIS && src.type != SRC_NONE) )
        return r;
    if ( d.axis[ax].src == src )
        return r;
    const int o = AxisUsing(d, src);
    if ( o >= 0 && o != ax )
    {
        d.axis[o].src = Source();
        r.other = o;
    }
    d.axis[ax].src = src;
    r.changed = true;
    return r;
}

BindResult BindButton(DeviceBinds &d, int act, const Source &src)
{
    BindResult r;
    if ( act < 0 || act >= (int)d.button.size() || src.type == SRC_AXIS )
        return r;
    if ( d.button[act] == src )
        return r;
    const int o = ButtonUsing(d, src);
    if ( o >= 0 && o != act )
    {
        d.button[o] = Source();
        r.other = o;
    }
    d.button[act] = src;
    r.changed = true;
    return r;
}

void Evaluate(const DeviceBinds &d, const DeviceState &s, Output &out)
{
    for (int ax = 0; ax < AX_COUNT; ax++)
    {
        const AxisBind &b = d.axis[ax];
        const int i = b.src.index;
        if ( b.src.type != SRC_AXIS || i < 0 || i >= (int)s.axes.size() )
            continue;
        if ( !s.axisAwake.empty() && (i >= (int)s.axisAwake.size() || !s.axisAwake[i]) )
            continue;   // not moved by the player since the device settled
        const int raw = s.axes[i];
        if ( ax == AX_THROTTLE && b.throttle )
        {
            const float v = ThrottleValue(raw, b);
            if ( !out.leverBound || v > out.lever )
            {
                out.lever = v;
                float n = raw / 32767.0f;
                n = n > 1.0f ? 1.0f : (n < -1.0f ? -1.0f : n);
                out.leverMid = b.invert ? n : -n;
            }
            out.leverBound = true;
            continue;
        }
        const float v = CenteredValue(raw, b);
        if ( !out.axisBound[ax] || fabsf(v) > fabsf(out.axis[ax]) )
            out.axis[ax] = v;
        out.axisBound[ax] = true;
    }
    const int n = (int)d.button.size() < 64 ? (int)d.button.size() : 64;
    for (int a = 0; a < n; a++)
    {
        const Source &src = d.button[a];
        bool on = false;
        if ( src.index < 0 )
            continue;
        if ( src.type == SRC_BUTTON )
            on = src.index < (int)s.buttons.size() && s.buttons[src.index];
        else if ( src.type == SRC_HAT )
            on = src.index < (int)s.hats.size() && (s.hats[src.index] & src.dir);
        if ( on )
            out.pressed[a] = true;
    }
}

PadRemap::Output ButtonActions(const Output &o)
{
    PadRemap::Output r;
    bool hat[4] = { false, false, false, false };
    const int n = PadRemap::ActionCount() < 64 ? PadRemap::ActionCount() : 64;
    for (int i = 0; i < n; i++)
    {
        if ( !o.pressed[i] )
            continue;
        const PadRemap::Action &a = PadRemap::GetAction(i);
        switch ( a.kind )
        {
        case PadRemap::KIND_JOYBIT:    r.joyBits |= 1u << a.param; break;
        case PadRemap::KIND_THROTTLE:  r.throttle += a.param; break;
        case PadRemap::KIND_HAT:       hat[a.param] = true; break;
        case PadRemap::KIND_ESC:       r.esc = true; break;
        case PadRemap::KIND_PAUSE:     r.pause = true; break;
        case PadRemap::KIND_INPBUTTON: r.inpButtons |= 1u << a.param; break;
        case PadRemap::KIND_HOTKEY:    r.hotkeys |= (uint64_t)1 << a.param; break;
        }
    }
    r.hatY = hat[0] ? 300 : (hat[1] ? -300 : 0);
    r.hatX = hat[3] ? 300 : (hat[2] ? -300 : 0);
    if ( r.hatX && r.hatY )
    {
        r.hatX = r.hatX > 0 ? 212 : -212;   // the 1998 hat diagonal
        r.hatY = r.hatY > 0 ? 212 : -212;
    }
    return r;
}

float Arbitrate(ThrottleArb &a, bool leverBound, float lever, int rel)
{
    bool leverMoved = false;
    if ( leverBound )
    {
        leverMoved = !a.leverSeen || fabsf(lever - a.leverLast) > 0.02f;
        a.leverLast = lever;
    }
    a.leverSeen = leverBound;
    const bool relEvent = rel != 0 && (a.relLast == 0 || abs(rel - a.relLast) > 15);
    a.relLast = rel;
    if ( leverMoved )
        a.leverOn = true;
    if ( relEvent )
        a.leverOn = false;
    if ( !a.leverOn )
        return -1.0f;
    return leverBound ? lever : 0.0f;
}

int ClampRudder(int x, int rudder)
{
    const int hi = 300 - x, lo = -300 - x;
    return rudder > hi ? hi : (rudder < lo ? lo : rudder);
}

std::string Serialize(const std::map<std::string, DeviceBinds> &all)
{
    std::string t = "; UA Reforged stick and throttle bindings (Options > Input > STICK AND THROTTLE).\n"
                    "; One section per device; a device that is not connected keeps its bindings.\n";
    for (const auto &kv : all)
    {
        const DeviceBinds &d = kv.second;
        t += "\n[device " + kv.first + "]\n";
        std::string nm = d.name;
        for (char &c : nm)
            if ( c == '\n' || c == '\r' )
                c = ' ';
        t += "name = " + nm + "\n";
        for (int ax = 0; ax < AX_COUNT; ax++)
        {
            const AxisBind &b = d.axis[ax];
            t += std::string("axis_") + kAxisKeys[ax] + " = " + SourceName(b.src);
            if ( b.invert )
                t += " invert";
            t += " dz=" + std::to_string(b.deadZone) + " curve=" + std::to_string(b.curve);
            if ( b.throttle )
                t += " rest=min";
            t += "\n";
        }
        for (size_t a = 0; a < d.button.size(); a++)
            t += std::string("btn_") + PadRemap::GetAction((int)a).key + " = " + SourceName(d.button[a]) + "\n";
    }
    return t;
}

std::map<std::string, DeviceBinds> Parse(const std::string &text, std::vector<std::string> *warn)
{
    std::map<std::string, DeviceBinds> all;
    DeviceBinds *cur = NULL;
    size_t at = 0;
    int lineNo = 0;
    auto note = [&](const std::string &m) {
        if ( warn && warn->size() < 50 )
            warn->push_back("joystick.txt line " + std::to_string(lineNo) + ": " + m.substr(0, 80));
    };
    while ( at < text.size() )
    {
        size_t e = text.find('\n', at);
        if ( e == std::string::npos )
            e = text.size();
        if ( e - at > 512 )
        {
            at = e + 1;
            lineNo++;
            note("line longer than 512 characters skipped");
            continue;
        }
        const std::string line = Trim(text.substr(at, e - at));
        at = e + 1;
        lineNo++;
        if ( line.find('\0') != std::string::npos )
        {
            note("NUL in line, skipped");
            continue;
        }
        if ( line.empty() || line[0] == ';' || line[0] == '#' )
            continue;
        if ( line[0] == '[' )
        {
            cur = NULL;
            const std::string l = Lower(line);
            if ( l.compare(0, 8, "[device ") == 0 && line.back() == ']' )
            {
                const std::string key = Trim(line.substr(8, line.size() - 9));
                if ( !key.empty() && all.size() >= 64 && !all.count(key) )
                {
                    note("more than 64 devices: section skipped");
                    cur = NULL;
                    continue;
                }
                if ( !key.empty() )
                {
                    // a section replaces the defaults whole: start with nothing bound
                    DeviceBinds d;
                    for (int ax = 0; ax < AX_COUNT; ax++)
                        d.axis[ax] = AxisBind();
                    all[key] = d;
                    cur = &all[key];
                    continue;
                }
            }
            note("unknown section skipped");
            continue;
        }
        if ( !cur )
            continue;
        const size_t eq = line.find('=');
        if ( eq == std::string::npos )
        {
            note("no '='");
            continue;
        }
        const std::string k = Lower(Trim(line.substr(0, eq)));
        const std::string v = Trim(line.substr(eq + 1));
        if ( k == "name" )
        {
            cur->name = v;
            continue;
        }
        if ( k.compare(0, 5, "axis_") == 0 )
        {
            int ax = -1;
            for (int i = 0; i < AX_COUNT; i++)
                if ( k.substr(5) == kAxisKeys[i] )
                    ax = i;
            if ( ax < 0 )
            {
                note("unknown axis action " + k);
                continue;
            }
            AxisBind b;
            size_t p = 0;
            bool first = true, ok = true;
            while ( p < v.size() )
            {
                size_t q = v.find_first_of(" \t", p);
                if ( q == std::string::npos )
                    q = v.size();
                const std::string w = Lower(v.substr(p, q - p));
                p = v.find_first_not_of(" \t", q);
                if ( p == std::string::npos )
                    p = v.size();
                if ( w.empty() )
                    continue;
                int n;
                if ( first )
                {
                    first = false;
                    Source s;
                    if ( !SourceFromName(w, &s) || (s.type != SRC_AXIS && s.type != SRC_NONE) )
                    {
                        ok = false;
                        break;
                    }
                    b.src = s;
                }
                else if ( w == "invert" )
                    b.invert = true;
                else if ( w == "rest=min" )
                    b.throttle = ax == AX_THROTTLE;
                else if ( w.compare(0, 3, "dz=") == 0 && ReadInt(w.substr(3), &n) && n <= 50 )
                    b.deadZone = n;
                else if ( w.compare(0, 6, "curve=") == 0 && ReadInt(w.substr(6), &n) && n < CURVE_COUNT )
                    b.curve = n;
                else
                    note("unknown word '" + w + "' ignored");
            }
            if ( ok )
                cur->axis[ax] = b;
            else
                note("bad axis value for " + k);
            continue;
        }
        if ( k.compare(0, 4, "btn_") == 0 )
        {
            const int act = PadRemap::FindAction(k.substr(4));
            Source s;
            if ( act < 0 )
                note("unknown action " + k);
            else if ( !SourceFromName(v, &s) || s.type == SRC_AXIS )
                note("bad control for " + k);
            else
            {
                // the file may give one control two actions (a migrated joyconf.txt alias)
                cur->button[act] = s;
            }
            continue;
        }
        note("unknown key " + k);
    }
    return all;
}

LegacyMap::LegacyMap()
{
    for (int i = 0; i < 4; i++)
        hat[i] = i;
    for (int i = 0; i < 32; i++)
    {
        axis[i] = i;
        inv[i] = false;
        btn[i] = i;
    }
}

// the old tokenizer (Stok::Split with " :\t\n\r"): words between separators, empty ones skipped
static std::vector<std::string> LegacySplit(const std::string &str)
{
    static const char *const seps = " :\t\n\r";
    std::vector<std::string> r;
    size_t p = str.find_first_not_of(seps);
    while ( p != std::string::npos )
    {
        const size_t q = str.find_first_of(seps, p);
        r.push_back(str.substr(p, q == std::string::npos ? std::string::npos : q - p));
        if ( q == std::string::npos )
            break;
        p = str.find_first_not_of(seps, q);
    }
    return r;
}

// std::stoi without throwing: leading spaces, sign, digits (the rest of the word ignored, as stoi
// does); false where stoi threw (no digits, out of int range)
static bool LegacyStoi(const std::string &s, int *v)
{
    size_t i = 0;
    while ( i < s.size() && isspace((unsigned char)s[i]) )
        i++;
    bool neg = false;
    if ( i < s.size() && (s[i] == '+' || s[i] == '-') )
        neg = s[i++] == '-';
    long long n = 0;
    size_t d = 0;
    while ( i < s.size() && isdigit((unsigned char)s[i]) )
    {
        n = n * 10 + (s[i++] - '0');
        d++;
        if ( n > 2147483648LL )
            return false;
    }
    if ( !d )
        return false;
    n = neg ? -n : n;
    if ( n > 2147483647LL || n < -2147483648LL )
        return false;
    *v = (int)n;
    return true;
}

static int StriEq(const std::string &a, const std::string &b)
{
    if ( a.size() != b.size() )
        return 0;
    for (size_t i = 0; i < a.size(); i++)
        if ( tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]) )
            return 0;
    return 1;
}

std::string LegacyLineFor(const std::string &joyconf, const std::string &guid)
{
    size_t at = 0;
    while ( at < joyconf.size() )
    {
        size_t e = joyconf.find('\n', at);
        if ( e == std::string::npos )
            e = joyconf.size();
        const std::string line = joyconf.substr(at, e - at);
        at = e + 1;
        const std::vector<std::string> w = LegacySplit(line);
        if ( w.size() >= 3 && StriEq(w[0], guid) )
            return line;
    }
    return std::string();
}

void LegacyParse(const std::string &line, LegacyMap &m)
{
    const std::vector<std::string> splt = LegacySplit(line);
    if ( splt.size() < 3 )
        return;
    for (size_t i = 0; i < (splt.size() - 1) / 2; i++)
    {
        const std::string &tp = splt.at(1 + i * 2);
        const std::string &val = splt.at(1 + i * 2 + 1);
        const char t = (char)tolower((unsigned char)tp[0]);
        int n, real;
        if ( t != 'a' && t != 'b' && t != 'h' )
            continue;
        if ( !LegacyStoi(tp.substr(1), &n) || !LegacyStoi(val, &real) )
            continue;   // the old parser threw here
        if ( t == 'a' )
        {
            if ( n < 32 && n >= 0 && real > -32 && real < 32 )
            {
                if ( real < 0 )
                    m.inv[n] = true;
                m.axis[n] = real < 0 ? -real : real;
            }
        }
        else if ( t == 'b' )
        {
            const int r = real < 0 ? -real : real;
            if ( n < 32 && n >= 0 && r < 32 )
                m.btn[n] = r;
        }
        else
        {
            const int r = real < 0 ? -real : real;
            if ( n < 4 && n >= 0 && r < 4 )
                m.hat[n] = r;
        }
    }
}

int LegacyAxis(int tmp, bool inv)
{
    if ( inv )
        tmp = -tmp;
    if ( abs(tmp) <= 6553 ) // 20% deadzone
        return 0;
    tmp /= 109;
    if ( tmp > 300 )
        tmp = 300;
    else if ( tmp < -300 )
        tmp = -300;
    return tmp;
}

LegacyOut LegacyEvaluate(const LegacyMap &m, const DeviceState &s)
{
    LegacyOut o;
    const int naxes = (int)s.axes.size();
    auto axis = [&](int a) {
        const int real = m.axis[a];
        return LegacyAxis(real >= 0 && real < naxes ? s.axes[real] : 0, m.inv[a]);
    };
    o.x = axis(0);
    o.y = axis(1);
    o.zx = naxes > 2 ? axis(2) : -300;
    o.zy = naxes > 3 ? axis(3) : 0;
    for (int i = 0; i < 8; i++)
    {
        const int b = m.btn[i];
        if ( b >= 0 && b < (int)s.buttons.size() && s.buttons[b] )
            o.bits |= 1u << i;
    }
    if ( !s.hats.empty() )
    {
        const int h = m.hat[0];
        const int v = (h >= 0 && h < (int)s.hats.size()) ? s.hats[h] : 0;
        switch ( v )
        {
        case HAT_UP:              o.povx = 0;    o.povy = 300;  break;
        case HAT_UP | HAT_RIGHT:  o.povx = 212;  o.povy = 212;  break;
        case HAT_RIGHT:           o.povx = 300;  o.povy = 0;    break;
        case HAT_DOWN | HAT_RIGHT:o.povx = 212;  o.povy = -212; break;
        case HAT_DOWN:            o.povx = 0;    o.povy = -300; break;
        case HAT_DOWN | HAT_LEFT: o.povx = -212; o.povy = -212; break;
        case HAT_LEFT:            o.povx = -300; o.povy = 0;    break;
        case HAT_UP | HAT_LEFT:   o.povx = -212; o.povy = 212;  break;
        default:                  o.povx = 0;    o.povy = 0;    break;
        }
    }
    return o;
}

DeviceBinds FromLegacy(const LegacyMap &m, const std::string &name)
{
    DeviceBinds d;
    d.name = name;
    static const int engAxis[4] = { AX_STEER, AX_PITCH, AX_THROTTLE, AX_RUDDER };
    for (int i = 0; i < 4; i++)
    {
        AxisBind &b = d.axis[engAxis[i]];
        b.src = Source{SRC_AXIS, m.axis[i], 0};
        b.invert = m.inv[i];
        b.deadZone = 20;
        b.curve = CURVE_LINEAR;
        b.throttle = false;   // the 1998 throttle changes speed (centred)
    }
    static const char *const engBtn[8] = { "fire", "machinegun", "missilecam", "brake", "joyb4", "joyb5", "joyb6", "joyb7" };
    for (int i = 0; i < 8; i++)
    {
        const int act = PadRemap::FindAction(engBtn[i]);
        if ( act >= 0 )
            d.button[act] = Source{SRC_BUTTON, m.btn[i], 0};
    }
    static const struct { const char *k; int dir; } hat[] = { {"aimup", HAT_UP}, {"aimdown", HAT_DOWN}, {"aimleft", HAT_LEFT}, {"aimright", HAT_RIGHT} };
    for (const auto &h : hat)
    {
        const int act = PadRemap::FindAction(h.k);
        if ( act >= 0 )
            d.button[act] = Source{SRC_HAT, m.hat[0], h.dir};
    }
    return d;
}

}
