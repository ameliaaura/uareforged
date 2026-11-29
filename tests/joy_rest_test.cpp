// Every default binding of a device seen for the first time is neutral with all its controls at
// rest (an idle wheel, pedals, a throttle at either end): nothing moves until the player moves it.
// Builds against src/joy_bind.h of any version (the lever field is newer), so the same test can
// be run on the version before this rule.
//   c++ -std=c++14 -Wall -Isrc tests/joy_rest_test.cpp src/joy_bind.cpp src/pad_remap.cpp -o joy_rest_test
#include <math.h>
#include <stdio.h>
#include <vector>

#include "joy_bind.h"

using namespace JoyBind;

struct Case { const char *name; int type; int axes, buttons, hats; std::vector<int> rest; };

int main()
{
    const Case cases[] = {
        { "Virtual USB Racing Wheel", 2, 3, 8, 1, { 32767, 0, 0 } },
        { "Virtual USB Racing Wheel", 2, 3, 8, 1, { 32767, 0, 32767 } },
        { "Virtual USB Racing Wheel", 2, 3, 8, 1, { 0, 0, -32768 } },
        { "Virtual Throttle", 9, 2, 0, 0, { -32768, 0 } },
        { "Virtual Flight Stick", 4, 4, 12, 1, { 0, 0, 0, -32768 } },
        { "Stick", 0, 4, 12, 1, { 32767, -32768, 0, 0 } },
    };
    int fails = 0;
    for (const Case &c : cases)
    {
        DeviceShape s;
        s.name = c.name;
#ifdef JOY_BIND_HAS_LEVER
        s.type = c.type;
#endif
        s.axes = c.axes;
        s.buttons = c.buttons;
        s.hats = c.hats;
        s.axisInit = c.rest;
        const DeviceBinds d = Defaults(s);
        DeviceState st;
        st.axes = c.rest;
        st.buttons.assign(c.buttons, false);
        st.hats.assign(c.hats, 0);
        Output o;
        Evaluate(d, st, o);
        float most = 0;
        for (int ax = 0; ax < AX_COUNT; ax++)
            most = fmaxf(most, fabsf(o.axis[ax]));
#ifdef JOY_BIND_HAS_LEVER
        if ( o.leverBound )
            most = fmaxf(most, o.lever);
#endif
        const bool ok = most == 0.0f;
        printf("%s %-26s rest", ok ? "ok  " : "FAIL", c.name);
        for (int v : c.rest)
            printf(" %d", v);
        printf(" -> largest command at rest %.2f\n", most);
        fails += !ok;
    }
    printf("joy_rest_test: %d cases, %d failed\n", (int)(sizeof(cases) / sizeof(cases[0])), fails);
    return fails ? 1 : 0;
}
