// Stick / throttle bindings (src/joy_bind.h): axis maths, defaults, admission, binding rules,
// throttle arbitration, joystick.txt, and the exact port of the 1998 joyconf.txt mapping.
//   c++ -std=c++14 -Wall -Isrc tests/joy_bind_test.cpp src/joy_bind.cpp src/pad_remap.cpp -o joy_bind_test
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdexcept>
#include <string>
#include <vector>

#include "joy_bind.h"

using namespace JoyBind;

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
static bool Near(float a, float b, float e = 0.002f) { return fabsf(a - b) <= e; }

static int Act(const char *k) { return PadRemap::FindAction(k); }

static DeviceShape Shape(const char *name, int type, int axes, int buttons, int hats, std::vector<int> rest)
{
    DeviceShape s;
    s.name = name;
    s.type = type;
    s.axes = axes;
    s.buttons = buttons;
    s.hats = hats;
    s.axisInit = rest;
    return s;
}

static DeviceState RestState(const DeviceShape &s)
{
    DeviceState st;
    st.axes = s.axisInit;
    st.axes.resize(s.axes, 0);
    st.buttons.assign(s.buttons, false);
    st.hats.assign(s.hats, 0);
    return st;
}

static void TestCentred()
{
    AxisBind b;
    b.deadZone = 10;
    CHECK(CenteredValue(0, b) == 0.0f);
    CHECK(CenteredValue(3000, b) == 0.0f);
    CHECK(Near(CenteredValue(32767, b), 1.0f));
    CHECK(Near(CenteredValue(-32768, b), -1.0f));
    CHECK(Near(CenteredValue(16384, b), (0.5f - 0.1f) / 0.9f));
    b.invert = true;
    CHECK(Near(CenteredValue(32767, b), -1.0f));
    b.invert = false;
    b.deadZone = 0;
    b.curve = CURVE_GENTLE;
    CHECK(Near(CenteredValue(16384, b), 0.5f * 0.5f + 0.5f * 0.125f));
    b.curve = CURVE_SOFT;
    CHECK(Near(CenteredValue(16384, b), 0.125f));
    CHECK(Near(CenteredValue(32767, b), 1.0f));
    float last = -2;
    for (int r = -32768; r <= 32767; r += 512)
    {
        const float v = CenteredValue(r, b);
        CHECK(v >= last);
        last = v;
    }
}

static void TestThrottle()
{
    AxisBind b;
    b.throttle = true;
    b.deadZone = 5;
    CHECK(ThrottleValue(32767, b) == 0.0f);
    CHECK(Near(ThrottleValue(-32768, b), 1.0f));
    b.invert = true;
    CHECK(ThrottleValue(-32768, b) == 0.0f);
    CHECK(Near(ThrottleValue(32767, b), 1.0f));
    for (int r = -32768; r <= 32767; r += 1000)
    {
        const float v = ThrottleValue(r, b);
        CHECK(v >= 0.0f && v <= 1.0f);
    }
}

// finding 1 / 2: no default binding commands anything with every control at rest
static void TestDefaultsAtRestAreNeutral()
{
    const DeviceShape shapes[] = {
        Shape("Virtual USB Racing Wheel", TYPE_WHEEL, 3, 8, 1, { 32767, 0, 0 }),     // wheel parked at an end
        Shape("Virtual USB Racing Wheel", TYPE_WHEEL, 3, 8, 1, { 0, 0, -32768 }),    // pedal at the low end
        Shape("Racing Wheel", 0, 3, 8, 1, { 0, -32768, -32768 }),                    // named wheel, unknown type
        Shape("Virtual Throttle", TYPE_THROTTLE, 2, 0, 0, { -32768, 0 }),            // throttle, minimum at -32768
        Shape("Virtual Throttle", 0, 2, 0, 0, { 32767, 0 }),                         // throttle, minimum at +32767
        Shape("Virtual Flight Stick", TYPE_FLIGHT_STICK, 4, 12, 1, { 0, 0, 0, -32768 }),
        Shape("Virtual Flight Stick", TYPE_FLIGHT_STICK, 4, 12, 1, { 0, 0, 0, 32767 }),
        Shape("Stick", 0, 4, 12, 1, { 32767, -32768, 0, 0 }),                        // X / Y at ends: not steering
        Shape("Pro Flight Rudder Pedals", TYPE_FLIGHT_STICK, 3, 0, 0, { -32768, -32768, 0 }),
        Shape("Eight Axis", 0, 8, 32, 2, { 0, 0, 0, 0, 32767, -32768, 0, 0 }),
        Shape("Button Box", 0, 0, 24, 0, {}),
    };
    for (const DeviceShape &s : shapes)
    {
        const DeviceBinds d = Defaults(s);
        Output o;
        Evaluate(d, RestState(s), o);
        float most = 0;
        for (int ax = 0; ax < AX_COUNT; ax++)
            most = fmaxf(most, fabsf(o.axis[ax]));
        CHECK(most == 0.0f);
        CHECK(!o.leverBound || o.lever == 0.0f);
        bool any = false;
        for (int a = 0; a < 64; a++)
            any = any || o.pressed[a];
        CHECK(!any);
    }
    // the wheel parked at +32767 gets no steering; the pedal at -32768 is no throttle
    CHECK(Defaults(shapes[0]).axis[AX_STEER].src.type == SRC_NONE);
    CHECK(Defaults(shapes[1]).axis[AX_THROTTLE].src.type == SRC_NONE);
    CHECK(Defaults(shapes[1]).axis[AX_STEER].src.index == 0);
    CHECK(Defaults(shapes[1]).button[Act("fire")].type == SRC_NONE);
    // throttle polarity from the rest end
    CHECK(Defaults(shapes[3]).axis[AX_THROTTLE].throttle && Defaults(shapes[3]).axis[AX_THROTTLE].invert);
    CHECK(Defaults(shapes[4]).axis[AX_THROTTLE].throttle && !Defaults(shapes[4]).axis[AX_THROTTLE].invert);
    CHECK(Defaults(shapes[5]).axis[AX_THROTTLE].invert && Defaults(shapes[5]).axis[AX_THROTTLE].src.index == 3);
    // moved to the other end the lever is full
    {
        const DeviceBinds d = Defaults(shapes[5]);
        DeviceState st = RestState(shapes[5]);
        st.axes[3] = 32767;
        Output o;
        Evaluate(d, st, o);
        CHECK(o.leverBound && Near(o.lever, 1.0f));
    }
    // X / Y resting at ends are not steering / pitch
    CHECK(Defaults(shapes[7]).axis[AX_STEER].src.type == SRC_NONE && Defaults(shapes[7]).axis[AX_PITCH].src.type == SRC_NONE);
    // unknown rest (no value): no rudder / throttle guess
    const DeviceBinds u = Defaults(Shape("Stick", 0, 4, 12, 1, {}));
    CHECK(u.axis[AX_RUDDER].src.type == SRC_NONE && u.axis[AX_THROTTLE].src.type == SRC_NONE);
    // a button-only interface gets no fire
    CHECK(Defaults(shapes[10]).button[Act("fire")].type == SRC_NONE);
    // a plain stick still gets the usual layout
    const DeviceBinds st = Defaults(shapes[6]);
    CHECK(st.axis[AX_STEER].src.index == 0 && st.axis[AX_PITCH].src.index == 1 && st.axis[AX_RUDDER].src.index == 2);
    CHECK(st.button[Act("fire")] == (Source{SRC_BUTTON, 0, 0}) && st.button[Act("aimup")] == (Source{SRC_HAT, 0, HAT_UP}));
}

static void TestAwakeMask()
{
    const DeviceShape s = Shape("Stick", TYPE_FLIGHT_STICK, 4, 12, 1, { 0, 0, 0, 32767 });
    const DeviceBinds d = Defaults(s);
    DeviceState st = RestState(s);
    st.axes[0] = 30000;     // pushed
    st.axes[3] = -32768;    // lever full
    st.axisAwake.assign(4, false);
    Output o;
    Evaluate(d, st, o);
    CHECK(!o.axisBound[AX_STEER] && o.axis[AX_STEER] == 0.0f && !o.leverBound);
    st.axisAwake[0] = true;
    Output o2;
    Evaluate(d, st, o2);
    CHECK(o2.axisBound[AX_STEER] && o2.axis[AX_STEER] > 0.8f && !o2.leverBound);
    st.axisAwake[3] = true;
    Output o3;
    Evaluate(d, st, o3);
    CHECK(o3.leverBound && Near(o3.lever, 1.0f) && Near(o3.leverMid, 1.0f));
    // a lever at its physical middle: leverMid 0 (hover craft hold), lever about 0.47
    st.axes[3] = 0;
    Output o4;
    Evaluate(d, st, o4);
    CHECK(Near(o4.leverMid, 0.0f) && o4.lever > 0.4f && o4.lever < 0.5f);
}

static void TestIgnored()
{
    CHECK(Ignored("Virtual Flight Stick", TYPE_FLIGHT_STICK, 4, 12, 1) == NULL);
    CHECK(Ignored("Thrustmaster T.16000M", 0, 4, 16, 1) == NULL);
    CHECK(Ignored("Saitek Pro Flight Rudder Pedals", 0, 3, 0, 0) == NULL);
    CHECK(Ignored("Apple Internal Keyboard / Trackpad", 0, 2, 3, 0) != NULL);
    CHECK(Ignored("Logitech USB Receiver Mouse", 0, 2, 5, 0) != NULL);
    CHECK(Ignored("Motion Sensors", 0, 6, 0, 0) != NULL);
    CHECK(Ignored("Corsair RGB Controller", 0, 0, 4, 0) != NULL);
    CHECK(Ignored("Virtual HID Device", 0, 2, 2, 0) != NULL);
    CHECK(Ignored("Guitar", 6, 5, 10, 1) != NULL);
    CHECK(Ignored("Nothing", 0, 0, 0, 0) != NULL);
    CHECK(Ignored("Big", 0, 40, 10, 0) != NULL);
    CHECK(Ignored("Keys", 0, 0, 200, 0) != NULL);
}

static void TestBindRules()
{
    const DeviceShape s = Shape("Stick", TYPE_FLIGHT_STICK, 4, 12, 1, { 0, 0, 0, 32767 });
    DeviceBinds d = Defaults(s);
    BindResult r = BindAxis(d, AX_STEER, Source{SRC_AXIS, 2, 0});
    CHECK(r.changed && r.other == AX_RUDDER);
    CHECK(d.axis[AX_RUDDER].src.type == SRC_NONE);
    CHECK(!BindAxis(d, AX_PITCH, Source{SRC_BUTTON, 1, 0}).changed);
    CHECK(!BindButton(d, Act("map"), Source{SRC_AXIS, 1, 0}).changed);
    r = BindButton(d, Act("map"), Source{SRC_BUTTON, 0, 0});
    CHECK(r.changed && r.other == Act("fire") && d.button[Act("fire")].type == SRC_NONE);
    r = BindButton(d, Act("map"), Source());
    CHECK(r.changed && d.button[Act("map")].type == SRC_NONE);
    // negative / huge indices never match anything
    DeviceBinds n = d;
    n.button[Act("fire")] = Source{SRC_BUTTON, -3, 0};
    n.axis[AX_GUNY].src = Source{SRC_AXIS, -1, 0};
    DeviceState st = RestState(s);
    st.buttons.assign(12, true);
    Output o;
    Evaluate(n, st, o);
    CHECK(!o.pressed[Act("fire")] && !o.axisBound[AX_GUNY]);
}

static void TestEvaluateAndMerge()
{
    const DeviceShape s = Shape("Stick", TYPE_FLIGHT_STICK, 4, 12, 1, { 0, 0, 0, 32767 });
    DeviceBinds a = Defaults(s), b = Defaults(s);
    DeviceState sa = RestState(s), sb = RestState(s);
    sa.axes = { 16000, 0, 0, 32767 };
    sb.axes = { -30000, 0, 0, -32768 };
    sb.hats = { HAT_UP };
    sa.buttons[0] = true;
    Output o;
    Evaluate(a, sa, o);
    Evaluate(b, sb, o);
    CHECK(o.axis[AX_STEER] < -0.8f);
    CHECK(o.leverBound && Near(o.lever, 1.0f));
    CHECK(o.pressed[Act("fire")] && o.pressed[Act("aimup")]);
    const PadRemap::Output p = ButtonActions(o);
    CHECK(p.joyBits == 1u && p.hatY == 300 && p.hatX == 0);
    // a centred throttle axis and a lever stay apart (no mode swap by magnitude)
    DeviceBinds c = Defaults(s);
    c.axis[AX_THROTTLE].throttle = false;
    c.axis[AX_THROTTLE].invert = false;
    DeviceState sc = RestState(s);
    sc.axes[3] = 32767;
    Output o2;
    Evaluate(a, RestState(s), o2);      // lever at rest = 0
    Evaluate(c, sc, o2);                // centred axis full
    CHECK(o2.leverBound && o2.lever == 0.0f && o2.axisBound[AX_THROTTLE] && Near(o2.axis[AX_THROTTLE], 1.0f));
    // aim diagonal = the 1998 212 / 212
    Output o3;
    o3.pressed[Act("aimup")] = true;
    o3.pressed[Act("aimright")] = true;
    const PadRemap::Output d3 = ButtonActions(o3);
    CHECK(d3.hatX == 212 && d3.hatY == 212);
    // steer + rudder stay in range
    CHECK(ClampRudder(300, 300) == 0 && ClampRudder(200, 300) == 100 && ClampRudder(-300, -300) == 0 && ClampRudder(0, 250) == 250);
    CHECK(ClampRudder(-100, -300) == -200);
}

// finding 3: last-moved-wins, the untouched lever never blocks the pad, a lost lever parks at 0
static void TestArbitrate()
{
    ThrottleArb t;
    // lever bound but asleep (not bound in the output): pad R1 works
    CHECK(Arbitrate(t, false, 0.0f, -300) < 0.0f);
    CHECK(Arbitrate(t, false, 0.0f, 0) < 0.0f);
    // the lever wakes at 40 %: in charge
    CHECK(Near(Arbitrate(t, true, 0.4f, 0), 0.4f));
    CHECK(Near(Arbitrate(t, true, 0.41f, 0), 0.41f));
    // pad R1 pressed: the pad is in charge although the lever is still there
    CHECK(Arbitrate(t, true, 0.41f, -300) < 0.0f);
    CHECK(Arbitrate(t, true, 0.41f, -300) < 0.0f);    // held
    CHECK(Arbitrate(t, true, 0.41f, 0) < 0.0f);       // released: still the pad's (speed held)
    // the lever moves again: back in charge
    CHECK(Near(Arbitrate(t, true, 0.6f, 0), 0.6f));
    // tiny lever noise does not take over from a relative input
    CHECK(Arbitrate(t, true, 0.6f, 120) < 0.0f);
    CHECK(Arbitrate(t, true, 0.61f, 120) < 0.0f);
    CHECK(Near(Arbitrate(t, true, 0.7f, 120), 0.7f));
    // lever unplugged / cleared while in charge: parked at 0 (no thrust), never its last value
    CHECK(Arbitrate(t, false, 0.0f, 120) == 0.0f);
    CHECK(Arbitrate(t, false, 0.0f, 120) == 0.0f);
    // until a relative input is used
    CHECK(Arbitrate(t, false, 0.0f, 300) < 0.0f);
    // same poll: the relative input wins
    ThrottleArb u;
    CHECK(Arbitrate(u, true, 0.5f, -300) < 0.0f);
}

static void TestFile()
{
    std::map<std::string, DeviceBinds> all;
    const DeviceShape s = Shape("Stick", TYPE_FLIGHT_STICK, 4, 12, 1, { 0, 0, 0, 32767 });
    all["0300aaaa#1"] = Defaults(s);
    all["0300aaaa#2"] = Defaults(s);
    all["0300aaaa#2"].axis[AX_PITCH].invert = true;
    all["0300aaaa#2"].axis[AX_PITCH].deadZone = 20;
    all["0300aaaa#2"].axis[AX_PITCH].curve = CURVE_SOFT;
    BindButton(all["0300aaaa#2"], Act("map"), Source{SRC_BUTTON, 11, 0});
    all["0300bbbb#1"] = Defaults(Shape("Throttle", TYPE_THROTTLE, 2, 0, 0, { -32768, 0 }));
    // an alias (two actions on one control, as a migrated joyconf.txt line can have)
    all["0300cccc#1"] = FromLegacy(LegacyMap(), "Legacy");
    all["0300cccc#1"].button[Act("brake")] = Source{SRC_BUTTON, 0, 0};
    const std::string text = Serialize(all);
    std::vector<std::string> warn;
    std::map<std::string, DeviceBinds> back = Parse(text, &warn);
    CHECK(warn.empty());
    CHECK(back.size() == 4);
    for (const auto &kv : all)
        CHECK(back.count(kv.first) && back[kv.first] == kv.second && back[kv.first].name == kv.second.name);
    CHECK(back["0300cccc#1"].button[Act("fire")].index == 0 && back["0300cccc#1"].button[Act("brake")].index == 0);
    // broken / hostile input
    const std::string bad = "garbage\n[device x#1]\nname = X\naxis_steer = a1 invert dz=999 wobble\naxis_nope = a2\n"
                            "btn_fire = b3\nbtn_unknown = b1\nbtn_map = a2\nbtn_brake = b999\n[other]\nbtn_fire = b9\n"
                            "[device y#1]\n" + std::string(2000, 'z') + "\nbtn_fire = b1x\nbtn_map = b-1\n";
    warn.clear();
    back = Parse(bad, &warn);
    CHECK(back.size() == 2 && back["x#1"].axis[AX_STEER].src.index == 1 && back["x#1"].axis[AX_STEER].invert);
    CHECK(back["x#1"].axis[AX_STEER].deadZone == 10);
    CHECK(back["x#1"].button[Act("fire")].index == 3);
    CHECK(back["x#1"].button[Act("brake")].type == SRC_NONE);    // b999 refused
    CHECK(back["y#1"].button[Act("fire")].type == SRC_NONE && back["y#1"].button[Act("map")].type == SRC_NONE);
    CHECK(warn.size() >= 5 && warn.size() <= 50);
    // no more than 64 device sections
    std::string many;
    for (int i = 0; i < 80; i++)
        many += "[device d" + std::to_string(i) + "#1]\nbtn_fire = b0\n";
    CHECK(Parse(many).size() == 64);
    Source h;
    CHECK(SourceFromName("h1left", &h) && h.type == SRC_HAT && h.index == 1 && h.dir == HAT_LEFT);
    CHECK(!SourceFromName("q7", &h) && !SourceFromName("bx", &h) && !SourceFromName("h0sideways", &h) && !SourceFromName("b256", &h));
}

// ---- reference: the joystick code of the 1998 path, copied from winp.cpp at 2c5de28 ----
namespace Ref
{
struct Joy { std::vector<int> axes; std::vector<bool> buttons; std::vector<int> hats; };
static int GetAxis(const Joy &j, int a) { return a >= 0 && a < (int)j.axes.size() ? j.axes[a] : 0; }
static bool GetButton(const Joy &j, int b) { return b >= 0 && b < (int)j.buttons.size() && j.buttons[b]; }
static int GetHat(const Joy &j, int h) { return h >= 0 && h < (int)j.hats.size() ? j.hats[h] : 0; }
static int _joyAxisMap[32]; static bool _joyAxisMapInv[32]; static int _joyButtonMap[32]; static int _joyHatMap[4];
static std::vector<std::string> Split(const std::string &str, const std::string &chars)
{
    std::vector<std::string> result;
    size_t pos = str.find_first_not_of(chars);
    while ( pos != std::string::npos )
    {
        size_t next = str.find_first_of(chars, pos);
        result.push_back(next != std::string::npos ? str.substr(pos, next - pos) : str.substr(pos));
        if ( next == std::string::npos )
            break;
        pos = str.find_first_not_of(chars, next);
    }
    return result;
}
static int sdlJoyAxis(const Joy &joystick, int axis)
{
    int tmp = GetAxis(joystick, _joyAxisMap[axis]);
    if ( _joyAxisMapInv[axis] )
        tmp = -tmp;
    if (abs(tmp) <= 6553) // 20% deadzone
        return 0;
    tmp /= 109; //-32768/32767  to -300/300
    if (tmp > 300)
        tmp = 300;
    else if (tmp < -300)
        tmp = -300;
    return tmp;
}
// returns false where the old code threw (std::stoi)
static bool sdlJoyReadMapping(const std::string &guidStr, const std::string &file)
{
    for (size_t i = 0; i < 4; i++)
        _joyHatMap[i] = i;
    for (size_t i = 0; i < 32; i++)
    {
        _joyAxisMap[i] = i;
        _joyAxisMapInv[i] = false;
        _joyButtonMap[i] = i;
    }
    try
    {
        for (const std::string &buf : Split(file, "\n"))
        {
            std::vector<std::string> splt = Split(buf, " :\t\n\r");
            if (splt.size() >= 3 && !strcasecmp(splt[0].c_str(), guidStr.c_str()))
            {
                for(size_t i = 0; i < ((splt.size() - 1) / 2); i++)
                {
                    std::string &tp = splt.at(1 + i * 2);
                    std::string &val = splt.at(1 + i * 2 + 1);
                    if(tolower(tp[0]) == 'a')
                    {
                        int axis = std::stoi( tp.substr(1) );
                        int realaxis = std::stoi( val );
                        if ( axis < 32 && axis >= 0 && abs(realaxis) < 32)
                        {
                            if ( realaxis < 0 )
                                _joyAxisMapInv[ axis ] = true;
                            realaxis = abs(realaxis);
                            _joyAxisMap[ axis ] = realaxis;
                        }
                    }
                    else if (tolower(tp[0]) == 'b')
                    {
                        int btn = std::stoi( tp.substr(1) );
                        int realbtn = abs(  std::stoi( val )  );
                        if ( btn < 32 && btn >= 0 && realbtn < 32)
                            _joyButtonMap[ btn ] = realbtn;
                    }
                    else if (tolower(tp[0]) == 'h')
                    {
                        int hat = std::stoi( tp.substr(1) );
                        int realhat = abs(  std::stoi( val )  );
                        if ( hat < 4 && hat >= 0 && realhat < 4)
                            _joyHatMap[ hat ] = realhat;
                    }
                }
                break;
            }
        }
    }
    catch ( std::exception & )
    {
        return false;
    }
    return true;
}
static LegacyOut CheckJoy(const Joy &j)
{
    LegacyOut o;
    o.x = sdlJoyAxis(j, 0);
    o.y = sdlJoyAxis(j, 1);
    int joyaxs = (int)j.axes.size();
    o.zx = joyaxs > 2 ? sdlJoyAxis(j, 2) : -300;
    o.zy = joyaxs > 3 ? sdlJoyAxis(j, 3) : 0;
    for (int i = 0; i < 8; i++ )
        if ( GetButton(j, _joyButtonMap[i]) )
            o.bits |= 1 << i;
    if ( !j.hats.empty() )
    {
        switch( GetHat(j, _joyHatMap[0]) )
        {
        case 1: o.povx = 0; o.povy = 300; break;
        case 3: o.povx = 212; o.povy = 212; break;
        case 2: o.povx = 300; o.povy = 0; break;
        case 6: o.povx = 212; o.povy = -212; break;
        case 4: o.povx = 0; o.povy = -300; break;
        case 12: o.povx = -212; o.povy = -212; break;
        case 8: o.povx = -300; o.povy = 0; break;
        case 9: o.povx = -212; o.povy = 212; break;
        default: o.povx = 0; o.povy = 0; break;
        }
    }
    return o;
}
}

// finding 8: the port gives exactly what the 1998 path gave, for every line form the old parser took
static void TestLegacyPort()
{
    const std::string g = "03000000aaaa0000bbbb000011110000";
    const char *const lines[] = {
        "a0:1 a1:-0 a2:3 b0:5 h0:0",          // colon form, "-0" (not inverted by the old code)
        "a0 0 a2 2",                          // space form (a valid line from a player)
        "A1:-1 B3:7 H0:1",                    // capitals
        "a0:-1 a0:2",                         // invert stays on a later remap of the same slot
        "a0:1 a1:1",                          // alias: two slots on one axis
        "b0:2 b1:2 b2:2",                     // button aliases
        "a40:1 a2:40 b9:1 b40:1 h5:0 h0:9",  // out of range: skipped
        "a3:2 x1:5 a1",                       // unknown kind, odd word count
        "a0:-31 a1:31 b7:-3",                 // edges; negative button = its absolute value
        "a0:1junk b1:2x",                     // stoi reads the leading digits
        "\ta0\t3\t:\tb0 1 ",                  // mixed separators
    };
    int compared = 0;
    for (const char *ln : lines)
    {
        const std::string file = "ffff0000 a0:3\n" + g + " " + ln + "\n" + g + " a0:2\n";   // first matching line only
        CHECK(Ref::sdlJoyReadMapping(g, file));
        LegacyMap m;
        LegacyParse(LegacyLineFor(file, g), m);
        for (int i = 0; i < 32; i++)
        {
            CHECK(m.axis[i] == Ref::_joyAxisMap[i] && m.inv[i] == Ref::_joyAxisMapInv[i] && m.btn[i] == Ref::_joyButtonMap[i]);
        }
        for (int i = 0; i < 4; i++)
            CHECK(m.hat[i] == Ref::_joyHatMap[i]);
        // the evaluation on many device states and shapes
        srand(1234);
        for (int k = 0; k < 400; k++)
        {
            Ref::Joy j;
            const int na = rand() % 6, nb = rand() % 12, nh = rand() % 3;
            for (int a = 0; a < na; a++)
                j.axes.push_back((rand() % 65536) - 32768);
            for (int b = 0; b < nb; b++)
                j.buttons.push_back(rand() % 2);
            static const int hv[] = { 0, 1, 2, 3, 4, 6, 8, 9, 12 };
            for (int h = 0; h < nh; h++)
                j.hats.push_back(hv[rand() % 9]);
            DeviceState s;
            s.axes = j.axes;
            s.buttons = j.buttons;
            s.hats = j.hats;
            const LegacyOut r = Ref::CheckJoy(j), p = LegacyEvaluate(m, s);
            const bool same = r.x == p.x && r.y == p.y && r.zx == p.zx && r.zy == p.zy && r.povx == p.povx && r.povy == p.povy && r.bits == p.bits;
            CHECK(same);
            compared++;
        }
    }
    // "a0 0 a2 2" on a four-axis stick: axis 2 = speed, axis 3 stays the rudder
    LegacyMap m;
    LegacyParse(g + " a0 0 a2 2", m);
    DeviceState s;
    s.axes = { 0, 0, 0, 30000 };
    const LegacyOut o = LegacyEvaluate(m, s);
    CHECK(o.zy == 30000 / 109 && o.zx == 0);
    // what the old parser threw on is skipped, not fatal
    const std::string thrower = g + " a:1 b0:x a1:2";
    CHECK(!Ref::sdlJoyReadMapping(g, thrower));
    LegacyMap t;
    LegacyParse(thrower, t);
    CHECK(t.axis[1] == 2);
    // FromLegacy keeps the slots, aliases included
    LegacyMap al;
    LegacyParse(g + " b0:2 b1:2", al);
    const DeviceBinds fb = FromLegacy(al, "Old Stick");
    CHECK(fb.button[Act("fire")].index == 2 && fb.button[Act("machinegun")].index == 2);
    CHECK(fb.axis[AX_THROTTLE].src.index == 2 && !fb.axis[AX_THROTTLE].throttle && fb.axis[AX_RUDDER].src.index == 3);
    printf("legacy port: %d device states compared with the 1998 code\n", compared);
}

int main()
{
    TestCentred();
    TestThrottle();
    TestDefaultsAtRestAreNeutral();
    TestAwakeMask();
    TestIgnored();
    TestBindRules();
    TestEvaluateAndMerge();
    TestArbitrate();
    TestFile();
    TestLegacyPort();
    printf("joy_bind_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
