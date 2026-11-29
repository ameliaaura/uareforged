#include "joy_script.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "yw.h"
#include "winp.h"

namespace JoyScript
{

struct Dev
{
    std::string id, name;
    int axes = 2, buttons = 0, hats = 0;
    int type = SDL_JOYSTICK_TYPE_FLIGHT_STICK;
    std::vector<int> rest, low;
    bool later = false;
    SDL_Joystick *joy = NULL;   // our own reference while plugged in
    SDL_JoystickID inst = -1;
};

struct Step
{
    char base = 't';
    uint32_t ms = 0;
    std::string dev, what, text;   // what: a<n> / b<n> / h<n> / plug / unplug / key
    int index = 0;
    int value = 0;
    SDL_Scancode key = SDL_SCANCODE_UNKNOWN;
};

static bool s_active = false;
static std::vector<Dev> s_devs;
static std::vector<Step> s_steps;
static size_t s_next = 0;
static uint32_t s_t0 = 0, s_m0 = 0, s_p0 = 0, s_lastReport = 0;

bool Active()
{
    return s_active;
}

static std::string Trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if ( a == std::string::npos )
        return std::string();
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(a, e - a + 1);
}

static std::vector<std::string> Words(const std::string &s)
{
    std::vector<std::string> w;
    size_t p = 0;
    while ( p < s.size() )
    {
        size_t q = s.find_first_of(" \t", p);
        if ( q == std::string::npos )
            q = s.size();
        if ( q > p )
            w.push_back(s.substr(p, q - p));
        p = q + 1;
    }
    return w;
}

static Dev *Find(const std::string &id)
{
    for (Dev &d : s_devs)
        if ( d.id == id )
            return &d;
    return NULL;
}

static void Plug(Dev &d)
{
#if SDL_VERSION_ATLEAST(2, 24, 0)
    if ( d.joy )
        return;
    SDL_VirtualJoystickDesc desc;
    memset(&desc, 0, sizeof(desc));
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = (Uint16)d.type;
    desc.naxes = (Uint16)d.axes;
    desc.nbuttons = (Uint16)d.buttons;
    desc.nhats = (Uint16)d.hats;
    desc.name = d.name.c_str();
    const int idx = SDL_JoystickAttachVirtualEx(&desc);
    if ( idx < 0 )
    {
        fprintf(stderr, "joy script: attach %s failed: %s\n", d.id.c_str(), SDL_GetError());
        return;
    }
    d.joy = SDL_JoystickOpen(idx);
    if ( !d.joy )
    {
        fprintf(stderr, "joy script: open %s failed: %s\n", d.id.c_str(), SDL_GetError());
        return;
    }
    d.inst = SDL_JoystickInstanceID(d.joy);
    for (int a = 0; a < d.axes; a++)
    {
        bool r = false, l = false;
        for (int x : d.rest)
            r = r || x == a;
        for (int x : d.low)
            l = l || x == a;
        SDL_JoystickSetVirtualAxis(d.joy, a, r ? 32767 : (l ? -32768 : 0));
    }
    SDL_JoystickUpdate();
    char guid[64];
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(d.joy), guid, sizeof(guid));
    fprintf(stderr, "joy script: plugged %s \"%s\" (device %d, instance %d, game controller %s, GUID %s) axes %d buttons %d hats %d\n",
            d.id.c_str(), d.name.c_str(), idx, (int)d.inst, SDL_IsGameController(idx) ? "yes" : "no", guid, d.axes, d.buttons, d.hats);
#else
    (void)d;
    fprintf(stderr, "joy script: needs SDL 2.24 or newer\n");
#endif
}

static void Unplug(Dev &d)
{
#if SDL_VERSION_ATLEAST(2, 24, 0)
    if ( !d.joy )
        return;
    int idx = -1;
    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if ( SDL_JoystickGetDeviceInstanceID(i) == d.inst )
            idx = i;
    SDL_JoystickClose(d.joy);
    d.joy = NULL;
    if ( idx >= 0 )
        SDL_JoystickDetachVirtual(idx);
    fprintf(stderr, "joy script: unplugged %s (instance %d)\n", d.id.c_str(), (int)d.inst);
    d.inst = -1;
#else
    (void)d;
#endif
}

static void Parse(const char *src)
{
    const std::string all(src);
    size_t at = 0;
    while ( at <= all.size() )
    {
        size_t e = all.find(';', at);
        if ( e == std::string::npos )
            e = all.size();
        const std::string item = Trim(all.substr(at, e - at));
        at = e + 1;
        if ( item.empty() )
            continue;
        std::vector<std::string> w = Words(item);
        if ( w[0] == "dev" && w.size() >= 2 )
        {
            Dev d;
            d.id = w[1];
            d.name = "Virtual " + w[1];
            std::string nm;
            bool inName = false;
            for (size_t i = 2; i < w.size(); i++)
            {
                const std::string &x = w[i];
                const size_t eq = x.find('=');
                if ( eq == std::string::npos && inName )
                {
                    nm += " " + x;
                    continue;
                }
                inName = false;
                const std::string k = eq == std::string::npos ? x : x.substr(0, eq), v = eq == std::string::npos ? "" : x.substr(eq + 1);
                if ( k == "name" ) { nm = v; inName = true; }
                else if ( k == "axes" ) d.axes = atoi(v.c_str());
                else if ( k == "buttons" ) d.buttons = atoi(v.c_str());
                else if ( k == "hats" ) d.hats = atoi(v.c_str());
                else if ( k == "later" ) d.later = true;
                else if ( k == "type" )
                    d.type = v == "throttle" ? SDL_JOYSTICK_TYPE_THROTTLE : v == "wheel" ? SDL_JOYSTICK_TYPE_WHEEL : SDL_JOYSTICK_TYPE_FLIGHT_STICK;
                else if ( k == "rest" || k == "low" )
                {
                    std::vector<int> &into = k == "rest" ? d.rest : d.low;
                    size_t p = 0;
                    while ( p < v.size() )
                    {
                        into.push_back(atoi(v.c_str() + p));
                        const size_t c = v.find(',', p);
                        if ( c == std::string::npos )
                            break;
                        p = c + 1;
                    }
                }
            }
            if ( !nm.empty() )
                d.name = nm;
            s_devs.push_back(d);
            continue;
        }
        Step st;
        st.text = item;
        if ( w.size() < 2 || w[0].size() < 3 || w[0][1] != '=' || (w[0][0] != 't' && w[0][0] != 'm' && w[0][0] != 'p') )
        {
            fprintf(stderr, "joy script: cannot read \"%s\"\n", item.c_str());
            continue;
        }
        st.base = w[0][0];
        st.ms = (uint32_t)(atof(w[0].c_str() + 2) * 1000.0);
        if ( (w[1] == "plug" || w[1] == "unplug") && w.size() >= 3 )
        {
            st.what = w[1];
            st.dev = w[2];
        }
        else if ( w[1] == "key" && w.size() >= 3 )
        {
            st.what = "key";
            static const struct { const char *n; SDL_Scancode s; } keys[] = {
                {"esc", SDL_SCANCODE_ESCAPE}, {"return", SDL_SCANCODE_RETURN}, {"up", SDL_SCANCODE_UP}, {"down", SDL_SCANCODE_DOWN},
                {"left", SDL_SCANCODE_LEFT}, {"right", SDL_SCANCODE_RIGHT}, {"backspace", SDL_SCANCODE_BACKSPACE}, {"space", SDL_SCANCODE_SPACE},
                {"pgdown", SDL_SCANCODE_PAGEDOWN}, {"pgup", SDL_SCANCODE_PAGEUP} };
            for (const auto &k : keys)
                if ( w[2] == k.n )
                    st.key = k.s;
            if ( st.key == SDL_SCANCODE_UNKNOWN )
            {
                fprintf(stderr, "joy script: unknown key in \"%s\"\n", item.c_str());
                continue;
            }
        }
        else if ( w.size() >= 4 && (w[2][0] == 'a' || w[2][0] == 'b' || w[2][0] == 'h') )
        {
            st.dev = w[1];
            st.what = w[2].substr(0, 1);
            st.index = atoi(w[2].c_str() + 1);
            const std::string &v = w[3];
            if ( st.what == "a" )
                st.value = atoi(v.c_str());
            else if ( st.what == "b" )
                st.value = v == "down" ? 1 : 0;
            else
                st.value = v == "up" ? SDL_HAT_UP : v == "down" ? SDL_HAT_DOWN : v == "left" ? SDL_HAT_LEFT : v == "right" ? SDL_HAT_RIGHT : SDL_HAT_CENTERED;
        }
        else
        {
            fprintf(stderr, "joy script: cannot read \"%s\"\n", item.c_str());
            continue;
        }
        s_steps.push_back(st);
    }
}

void Init()
{
    const char *src = getenv("UA_JOY_SCRIPT");
    if ( !src || !src[0] )
        return;
    // a hidden window never has the focus; let the sticks through anyway
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    Parse(src);
    s_active = true;
    s_t0 = SDL_GetTicks();
    for (Dev &d : s_devs)
        if ( !d.later )
            Plug(d);
    fprintf(stderr, "joy script: %d device(s), %d steps\n", (int)s_devs.size(), (int)s_steps.size());
}

void MissionStarted()
{
    if ( s_active && !s_m0 )
    {
        s_m0 = SDL_GetTicks();
        fprintf(stderr, "joy script: mission started at t=%.2f\n", (s_m0 - s_t0) / 1000.0f);
    }
}

void PageOpened()
{
    if ( s_active && !s_p0 )
    {
        s_p0 = SDL_GetTicks();
        fprintf(stderr, "joy script: page opened at t=%.2f\n", (s_p0 - s_t0) / 1000.0f);
    }
}

void Tick()
{
    if ( !s_active )
        return;
    const uint32_t now = SDL_GetTicks();
    while ( s_next < s_steps.size() )
    {
        const Step &st = s_steps[s_next];
        if ( (st.base == 'm' && !s_m0) || (st.base == 'p' && !s_p0) )
            return;
        const uint32_t base = st.base == 'm' ? s_m0 : (st.base == 'p' ? s_p0 : s_t0);
        if ( now - base < st.ms )
            return;
        s_next++;
        fprintf(stderr, "joy script: t=%.2f %s\n", (now - s_t0) / 1000.0f, st.text.c_str());
        if ( st.what == "key" )
        {
            SDL_Event ev;
            memset(&ev, 0, sizeof(ev));
            ev.type = SDL_KEYDOWN;
            ev.key.state = SDL_PRESSED;
            ev.key.keysym.scancode = st.key;
            ev.key.keysym.sym = SDL_GetKeyFromScancode(st.key);
            SDL_PushEvent(&ev);
            ev.type = SDL_KEYUP;
            ev.key.state = SDL_RELEASED;
            SDL_PushEvent(&ev);
            continue;
        }
        Dev *d = Find(st.dev);
        if ( !d )
        {
            fprintf(stderr, "joy script: no device \"%s\"\n", st.dev.c_str());
            continue;
        }
        if ( st.what == "plug" )
            Plug(*d);
        else if ( st.what == "unplug" )
            Unplug(*d);
        else if ( !d->joy )
            fprintf(stderr, "joy script: %s is unplugged\n", d->id.c_str());
#if SDL_VERSION_ATLEAST(2, 24, 0)
        else if ( st.what == "a" )
            SDL_JoystickSetVirtualAxis(d->joy, st.index, (Sint16)st.value);
        else if ( st.what == "b" )
            SDL_JoystickSetVirtualButton(d->joy, st.index, st.value ? SDL_PRESSED : SDL_RELEASED);
        else if ( st.what == "h" )
            SDL_JoystickSetVirtualHat(d->joy, st.index, (Uint8)st.value);
#endif
    }
}

void Report(const JoyBind::Output &o, int x, int y, int thr, int rud, int povx, int povy, uint32_t bits,
            float lever, bool leverOn, bool off)
{
    const uint32_t now = SDL_GetTicks();
    if ( now - s_lastReport < 500 )
        return;
    s_lastReport = now;
    fprintf(stderr, "joy script: out steer=%+.2f pitch=%+.2f thraxis=%+.2f lever=%s%.2f rudder=%+.2f guny=%+.2f gunx=%+.2f -> joy x=%d y=%d thr=%d rud=%d pov=%d,%d bits=%02x lever-in-charge=%s%s\n",
            o.axis[JoyBind::AX_STEER], o.axis[JoyBind::AX_PITCH], o.axis[JoyBind::AX_THROTTLE], o.leverBound ? "" : "(none)", o.lever,
            o.axis[JoyBind::AX_RUDDER], o.axis[JoyBind::AX_GUNY], o.axis[JoyBind::AX_GUNX], x, y, thr, rud, povx, povy,
            (unsigned)bits, leverOn ? "yes" : "no", off ? " (Enable Joystick off)" : "");
    (void)lever;
}

void GameInput(const TInputState *in)
{
    static uint32_t last = 0;
    if ( !s_active )
        return;
    const uint32_t now = SDL_GetTicks();
    if ( now - last < 500 )
        return;
    last = now;
#ifdef UA_TEST_HOOKS
    // test builds: also the gun's sideways slider and the hat's up / down
    fprintf(stderr, "joy script: game gets turn %+.2f pitch %+.2f speed %+.2f | tank steer %+.2f drive %+.2f gun %+.2f | fire %d brake %d stickdrive %d"
            " | gun sideways %+.2f hat y %+.2f\n",
            in->Sliders[0], in->Sliders[1], in->Sliders[2], in->Sliders[3], in->Sliders[4], in->Sliders[5],
            in->Buttons.Is(0) ? 1 : 0, in->Buttons.Is(3) ? 1 : 0, in->Buttons.Is(31) ? 1 : 0, in->Sliders[15], in->Sliders[16]);
#else
    fprintf(stderr, "joy script: game gets turn %+.2f pitch %+.2f speed %+.2f | tank steer %+.2f drive %+.2f gun %+.2f | fire %d brake %d stickdrive %d\n",
            in->Sliders[0], in->Sliders[1], in->Sliders[2], in->Sliders[3], in->Sliders[4], in->Sliders[5],
            in->Buttons.Is(0) ? 1 : 0, in->Buttons.Is(3) ? 1 : 0, in->Buttons.Is(31) ? 1 : 0);
#endif
}

void GameFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_active )
        return;
    static int want = -2, at = 100, frames = 0;
    static uint32_t lastLog = 0;
    frames++;
    if ( want == -2 )
    {
        want = -1;
        if ( const char *v = getenv("UA_JOY_TAKE") )
        {
            char name[16] = {0};
            int n = 100;
            if ( sscanf(v, "%15[a-z],%d", name, &n) >= 1 )
            {
                const std::string s(name);
                want = s == "heli" ? BACT_TYPES_BACT : s == "jet" ? BACT_TYPES_FLYER : s == "car" ? BACT_TYPES_CAR : s == "tank" ? BACT_TYPES_TANK : -1;
                at = n;
            }
        }
    }
    if ( want >= 0 && frames >= at && yw->_userRobo && yw->_viewerBact )
    {
        NC_STACK_ypabact *pick = NULL;
        std::string seen;
        for (NC_STACK_ypabact *cmd : yw->_userRobo->_kidList)
        {
            auto consider = [&](NC_STACK_ypabact *u) {
                if ( u->_status == BACT_STATUS_DEAD )
                    return;
                seen += " " + std::to_string(u->_bact_type);
                if ( !pick && (u->_bact_type == want || (want == BACT_TYPES_FLYER && u->_bact_type == BACT_TYPES_UFO)) )
                    pick = u;
            };
            consider(cmd);
            for (NC_STACK_ypabact *u : cmd->_kidList)
                consider(u);
        }
        if ( pick )
        {
            NC_STACK_ypabact *old = yw->_viewerBact;
            old->setBACT_viewer(false);
            old->setBACT_inputting(false);
            pick->setBACT_viewer(true);
            pick->setBACT_inputting(true);
            fprintf(stderr, "joy script: took unit gid %d type %d at mission frame %d\n", (int)pick->_gid, (int)pick->_bact_type, frames);
            want = -1;
        }
        else if ( frames == at || frames % 300 == 0 )
            fprintf(stderr, "joy script: no player unit of type %d yet (frame %d; types:%s)\n", want, frames, seen.c_str());
    }
    const uint32_t now = SDL_GetTicks();
    if ( yw->_viewerBact && now - lastLog >= 500 )
    {
        lastLog = now;
        NC_STACK_ypabact *u = yw->_viewerBact;
        const vec3d z = u->_rotation.AxisZ();
        const double heading = atan2(z.x, z.z) * 180.0 / M_PI;
        const double pitch = asin(z.y < -1 ? -1 : (z.y > 1 ? 1 : z.y)) * 180.0 / M_PI;
        fprintf(stderr, "joy script: unit gid %d type %d pos %.0f %.0f %.0f heading %.1f pitch %.1f speed %.1f thrust %.2f\n",
                (int)u->_gid, (int)u->_bact_type, u->_position.x, u->_position.y, u->_position.z, heading, pitch,
                u->_fly_dir_length, u->_force > 0 ? u->_thraction / u->_force : 0.0);
    }
}

}
