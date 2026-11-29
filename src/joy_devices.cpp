#include "joy_devices.h"

#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "includes.h"
#include "utils.h"
#include "winp.h"
#include "usage_stats.h"
#include "profile_patch.h"
#include "system/inpt.h"

namespace JoyDevices
{

static const size_t kMaxFileBytes = 256 * 1024;

static std::vector<Device> s_dev;
static std::map<std::string, JoyBind::DeviceBinds> s_binds;    // saved / default bindings (role BINDINGS)
static std::map<std::string, JoyBind::DeviceBinds> s_view;     // legacy devices as bindings (not saved)
static JoyBind::DeviceBinds s_none;                            // a device not settled yet: nothing bound
static std::string s_savedText;
static std::string s_chosenGuid;                               // env/sdlJoy.txt
static std::string s_joyconf;                                  // joyconf.txt as read at start
static bool s_inited = false;
static std::vector<std::vector<int>> s_capAxes;                // capture: axes at CaptureStart
static std::vector<std::vector<bool>> s_capBtn;                // capture: buttons last seen
static std::vector<std::vector<int>> s_capHat;                 // capture: hats last seen

std::string FilePath()
{
    const char *d = getenv("UA_SETTINGS_DIR");
    std::string dir = (d && d[0]) ? std::string(d) : UsageStats::DefaultSettingsDir();
    return dir.empty() ? std::string() : dir + "/joystick.txt";
}

// a regular file of at most kMaxFileBytes, else nothing
static std::string ReadSmallFile(const std::string &path)
{
    std::string text;
    struct stat st;
    if ( path.empty() || stat(path.c_str(), &st) != 0 )
        return text;
    if ( !S_ISREG(st.st_mode) || (size_t)st.st_size > kMaxFileBytes )
    {
        sdlInputLog("%s: not a regular file or larger than %u bytes, ignored\n", path.c_str(), (unsigned)kMaxFileBytes);
        return text;
    }
    if ( FILE *f = fopen(path.c_str(), "rb") )
    {
        char buf[4096];
        size_t n;
        while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 && text.size() <= kMaxFileBytes )
            text.append(buf, n);
        fclose(f);
    }
    return text;
}

static std::string ReadJoyconf()
{
    std::string text;
    FSMgr::FileHandle *f = uaOpenFileAlloc("joyconf.txt", "r");
    if ( f )
    {
        std::string buf;
        while ( f->ReadLine(&buf) && text.size() < kMaxFileBytes )
        {
            text += buf;
            if ( text.empty() || text.back() != '\n' )
                text += '\n';
        }
        delete f;
    }
    return text;
}

void Init(const std::string &chosenGuid)
{
    if ( s_inited )
        return;
    s_inited = true;
    s_chosenGuid = chosenGuid;
    s_joyconf = ReadJoyconf();
    s_savedText = ReadSmallFile(FilePath());
    std::vector<std::string> warn;
    s_binds = JoyBind::Parse(s_savedText, &warn);
    for (const std::string &w : warn)
        sdlInputLog("%s (ignored)\n", w.c_str());
    if ( !s_binds.empty() )
        sdlInputLog("Stick and throttle bindings: %d device(s) in joystick.txt\n", (int)s_binds.size());

    for (int i = 0; i < SDL_NumJoysticks(); i++)
        if ( !SDL_IsGameController(i) )
            Added(i);
}

static std::string MakeKey(const std::string &guid)
{
    // two identical devices share a GUID: the first one connected is #1, the next #2 ...
    for (int n = 1; ; n++)
    {
        const std::string k = guid + "#" + std::to_string(n);
        bool used = false;
        for (const Device &d : s_dev)
            if ( d.key == k )
                used = true;
        if ( !used )
            return k;
    }
}

static void LogBinds(const char *what, const JoyBind::DeviceBinds &b)
{
    sdlInputLog("\t%s bindings:", what);
    for (int ax = 0; ax < JoyBind::AX_COUNT; ax++)
        if ( b.axis[ax].src.type != JoyBind::SRC_NONE )
            sdlInputLog(" %s=%s%s%s", JoyBind::AxisKey(ax), JoyBind::SourceName(b.axis[ax].src).c_str(),
                        b.axis[ax].invert ? "(inv)" : "", b.axis[ax].throttle ? "(rest=min)" : "");
    for (size_t a = 0; a < b.button.size(); a++)
        if ( b.button[a].type != JoyBind::SRC_NONE )
            sdlInputLog(" %s=%s", PadRemap::GetAction((int)a).key, JoyBind::SourceName(b.button[a]).c_str());
    sdlInputLog("\n");
}

void Added(int deviceIndex)
{
    if ( !s_inited )
        return; // Init opens what is there
    const SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(deviceIndex);
    for (const Device &d : s_dev)
        if ( d.inst == inst )
            return;
    const char *nmIdx = SDL_JoystickNameForIndex(deviceIndex);
    const std::string name = nmIdx ? nmIdx : "Joystick";
    SDL_Joystick *j = SDL_JoystickOpen(deviceIndex);
    if ( !j )
    {
        sdlInputLog("Joystick #%d open failed: %s\n", deviceIndex, SDL_GetError());
        return;
    }
    Device d;
    d.joy = j;
    d.inst = SDL_JoystickInstanceID(j);
    d.name = name;
    d.type = (int)SDL_JoystickGetType(j);
    d.axes = SDL_JoystickNumAxes(j);
    d.buttons = SDL_JoystickNumButtons(j);
    d.hats = SDL_JoystickNumHats(j);
    if ( const char *why = JoyBind::Ignored(d.name, d.type, d.axes, d.buttons, d.hats) )
    {
        sdlInputLog("Ignored device: %s (type %d, axes %d, buttons %d, hats %d): %s\n", d.name.c_str(), d.type, d.axes, d.buttons, d.hats, why);
        SDL_JoystickClose(j);
        return;
    }
    char guid[64];
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(j), guid, sizeof(guid));
    d.guid = guid;
    d.key = MakeKey(d.guid);
    d.haptic = SDL_HapticOpenFromJoystick(j);
    d.connectMs = SDL_GetTicks();

    const char *role = "bindings";
    if ( !s_binds.count(d.key) )
    {
        const std::string line = JoyBind::LegacyLineFor(s_joyconf, d.guid);
        const bool chosen = !s_chosenGuid.empty() && StriCmp(s_chosenGuid, d.guid) == 0;
        if ( chosen || !line.empty() )
        {
            JoyBind::LegacyParse(line, d.legacy);
            // the chosen stick is used alone, as before, unless a game controller is already in use
            d.role = (chosen && !Exclusive() && !NC_STACK_winp::PadConnected()) ? ROLE_CHOSEN : ROLE_LEGACY;
            role = d.role == ROLE_CHOSEN ? "1998 mapping, chosen in sdlJoy.txt: used alone" : "1998 mapping (joyconf.txt)";
            s_view[d.key] = JoyBind::FromLegacy(d.legacy, d.name);
        }
    }
    s_dev.push_back(d);
    sdlInputLog("Stick connected: %s (instance %d, key %s, SDL type %d)\n\tAxes:%d\tHats:%d\tButtons:%d\tForce feedback:%s\n\tUses: %s%s\n",
                d.name.c_str(), (int)d.inst, d.key.c_str(), d.type, d.axes, d.hats, d.buttons, d.haptic ? "yes" : "no", role,
                (d.role == ROLE_BINDINGS) ? "; nothing counts until it settles and you move it" : "");
    if ( d.role != ROLE_BINDINGS )
        LogBinds("1998", s_view[d.key]);
}

// after kSettleMs: note the rest positions and held controls; a new device gets its defaults
static void Settle(Device &d)
{
    d.settled = true;
    d.rest.assign(d.axes, 0);
    d.awake.assign(d.axes, false);
    d.supBtn.assign(d.buttons, false);
    d.supHat.assign(d.hats, 0);
    for (int a = 0; a < d.axes; a++)
        d.rest[a] = SDL_JoystickGetAxis(d.joy, a);
    int held = 0;
    for (int b = 0; b < d.buttons; b++)
        if ( SDL_JoystickGetButton(d.joy, b) )
        {
            d.supBtn[b] = true;
            held++;
        }
    for (int h = 0; h < d.hats; h++)
        if ( (d.supHat[h] = SDL_JoystickGetHat(d.joy, h)) != 0 )
            held++;
    if ( d.role != ROLE_BINDINGS )
        return;
    const bool known = s_binds.count(d.key) != 0;
    if ( !known )
    {
        JoyBind::DeviceShape sh;
        sh.name = d.name;
        sh.type = d.type;
        sh.axes = d.axes;
        sh.buttons = d.buttons;
        sh.hats = d.hats;
        sh.axisInit = d.rest;
        s_binds[d.key] = JoyBind::Defaults(sh);
    }
    s_binds[d.key].name = d.name;
    std::string rests;
    for (int a = 0; a < d.axes && a < 16; a++)
        rests += " " + std::to_string(d.rest[a]);
    sdlInputLog("Stick settled: %s (key %s), axes rest at%s; %d control(s) held (ignored until released)\n",
                d.name.c_str(), d.key.c_str(), rests.c_str(), held);
    LogBinds(known ? "saved" : "default", s_binds[d.key]);
}

static void Close(Device &d)
{
    if ( d.haptic )
    {
        // effects bound to this handle stop and are destroyed before SDL closes it
        Input::Engine.ReleaseHaptic(d.haptic);
        SDL_HapticClose(d.haptic);
    }
    if ( d.joy )
        SDL_JoystickClose(d.joy);
    d.haptic = NULL;
    d.joy = NULL;
}

bool Removed(SDL_JoystickID inst)
{
    for (size_t i = 0; i < s_dev.size(); i++)
    {
        if ( s_dev[i].inst == inst )
        {
            sdlInputLog("Stick disconnected: %s (instance %d, key %s); its bindings are kept\n",
                        s_dev[i].name.c_str(), (int)inst, s_dev[i].key.c_str());
            Close(s_dev[i]);
            s_dev.erase(s_dev.begin() + i);
            s_capAxes.clear();
            s_capBtn.clear();
            s_capHat.clear();
            return true;
        }
    }
    return false;
}

void CloseAll()
{
    for (Device &d : s_dev)
        Close(d);
    s_dev.clear();
}

int Count()
{
    return (int)s_dev.size();
}

const Device &Get(int i)
{
    return s_dev.at(i);
}

bool Exclusive()
{
    for (const Device &d : s_dev)
        if ( d.role == ROLE_CHOSEN )
            return true;
    return false;
}

JoyBind::DeviceBinds &Binds(const std::string &key)
{
    for (const Device &d : s_dev)
    {
        if ( d.key != key )
            continue;
        if ( d.role != ROLE_BINDINGS )
            return s_view[key];
        if ( !d.settled && !s_binds.count(key) )
        {
            s_none = JoyBind::DeviceBinds();
            for (int ax = 0; ax < JoyBind::AX_COUNT; ax++)
                s_none.axis[ax] = JoyBind::AxisBind();
            return s_none;
        }
    }
    return s_binds[key];
}

void Changed(const std::string &key)
{
    for (Device &d : s_dev)
    {
        if ( d.key != key || d.role == ROLE_BINDINGS )
            continue;
        const bool wasChosen = d.role == ROLE_CHOSEN;
        s_binds[key] = s_view[key];
        s_view.erase(key);
        d.role = ROLE_BINDINGS;
        // the player is using it: what it does now keeps working without waking it again
        d.settled = true;
        d.rest.assign(d.axes, 0);
        d.awake.assign(d.axes, true);
        d.supBtn.assign(d.buttons, false);
        d.supHat.assign(d.hats, 0);
        sdlInputLog("Stick %s: the 1998 mapping is now its STICK AND THROTTLE bindings%s\n", d.key.c_str(),
                    wasChosen ? " (no longer used alone)" : "");
        if ( wasChosen )
            NC_STACK_winp::ReopenPad();
    }
}

static void ReadState(Device &d)
{
    JoyBind::DeviceState &s = d.state;
    s.axes.resize(d.axes);
    s.buttons.resize(d.buttons);
    s.hats.resize(d.hats);
    for (int a = 0; a < d.axes; a++)
        s.axes[a] = SDL_JoystickGetAxis(d.joy, a);
    for (int b = 0; b < d.buttons; b++)
        s.buttons[b] = SDL_JoystickGetButton(d.joy, b) != 0;
    for (int h = 0; h < d.hats; h++)
        s.hats[h] = SDL_JoystickGetHat(d.joy, h);
}

void Poll(JoyBind::Output &out, JoyBind::LegacyOut &legacy, bool &anyLegacy)
{
    const uint32_t now = SDL_GetTicks();
    const bool exclusive = Exclusive();
    anyLegacy = false;
    for (Device &d : s_dev)
    {
        ReadState(d);
        if ( exclusive && d.role != ROLE_CHOSEN )
            continue;   // the chosen stick is used alone
        if ( d.role != ROLE_BINDINGS )
        {
            const JoyBind::LegacyOut l = JoyBind::LegacyEvaluate(d.legacy, d.state);
            auto merge = [](int &dst, int v) { if ( abs(v) > abs(dst) ) dst = v; };
            if ( !anyLegacy )
                legacy = l;
            else
            {
                merge(legacy.x, l.x); merge(legacy.y, l.y); merge(legacy.zx, l.zx); merge(legacy.zy, l.zy);
                merge(legacy.povx, l.povx); merge(legacy.povy, l.povy);
                legacy.bits |= l.bits;
            }
            anyLegacy = true;
            continue;
        }
        if ( !d.settled )
        {
            if ( now - d.connectMs < kSettleMs )
                continue;
            Settle(d);
        }
        // wake axes that moved; release held controls that were let go
        JoyBind::DeviceState m = d.state;
        m.axisAwake.resize(d.axes);
        for (int a = 0; a < d.axes; a++)
        {
            if ( !d.awake[a] && abs(m.axes[a] - d.rest[a]) > kWakeTravel )
            {
                d.awake[a] = true;
                sdlInputLog("Stick %s: axis %d moved, now in use\n", d.key.c_str(), a + 1);
            }
            m.axisAwake[a] = d.awake[a];
        }
        for (int b = 0; b < d.buttons; b++)
        {
            if ( d.supBtn[b] && !m.buttons[b] )
                d.supBtn[b] = false;
            if ( d.supBtn[b] )
                m.buttons[b] = false;
        }
        for (int h = 0; h < d.hats; h++)
        {
            d.supHat[h] &= m.hats[h];
            m.hats[h] &= ~d.supHat[h];
        }
        auto it = s_binds.find(d.key);
        if ( it != s_binds.end() )
            JoyBind::Evaluate(it->second, m, out);
    }
}

void MissionStarted()
{
    for (Device &d : s_dev)
    {
        if ( d.role != ROLE_BINDINGS || !d.settled )
            continue;
        const JoyBind::AxisBind &t = s_binds[d.key].axis[JoyBind::AX_THROTTLE];
        const int a = t.src.index;
        if ( t.src.type == JoyBind::SRC_AXIS && t.throttle && a >= 0 && a < d.axes && d.awake[a] )
        {
            d.awake[a] = false;
            d.rest[a] = SDL_JoystickGetAxis(d.joy, a);
            sdlInputLog("Stick %s: mission start, throttle lever (axis %d) waits until it is moved\n", d.key.c_str(), a + 1);
        }
    }
}

void SuppressHeld()
{
    for (Device &d : s_dev)
    {
        if ( !d.settled )
            continue;
        for (int b = 0; b < d.buttons; b++)
            if ( SDL_JoystickGetButton(d.joy, b) )
                d.supBtn[b] = true;
        for (int h = 0; h < d.hats; h++)
            d.supHat[h] |= SDL_JoystickGetHat(d.joy, h);
    }
}

bool Save()
{
    const std::string text = JoyBind::Serialize(s_binds);
    if ( text == s_savedText )
        return true;
    const std::string path = FilePath();
    if ( path.empty() )
        return false;
    if ( !ProfilePatch::WriteFileAtomic(path, text) )
        return false;
    s_savedText = text;
    return true;
}

void ResetToDefaults(const std::string &key)
{
    for (Device &d : s_dev)
    {
        if ( d.key != key || !d.settled || d.role != ROLE_BINDINGS )
            continue;
        JoyBind::DeviceShape sh;
        sh.name = d.name;
        sh.type = d.type;
        sh.axes = d.axes;
        sh.buttons = d.buttons;
        sh.hats = d.hats;
        sh.axisInit = d.rest;
        s_binds[key] = JoyBind::Defaults(sh);
        s_binds[key].name = d.name;
        // the defaults count only once moved again
        for (int a = 0; a < d.axes; a++)
        {
            d.awake[a] = false;
            d.rest[a] = SDL_JoystickGetAxis(d.joy, a);
        }
    }
}

SDL_Haptic *Haptic()
{
    for (const Device &d : s_dev)
        if ( d.haptic )
            return d.haptic;
    return NULL;
}

void CaptureStart()
{
    s_capAxes.clear();
    s_capBtn.clear();
    s_capHat.clear();
    for (const Device &d : s_dev)
    {
        std::vector<int> v(d.axes);
        std::vector<bool> b(d.buttons);
        std::vector<int> h(d.hats);
        for (int a = 0; a < d.axes; a++)
            v[a] = SDL_JoystickGetAxis(d.joy, a);
        for (int i = 0; i < d.buttons; i++)
            b[i] = SDL_JoystickGetButton(d.joy, i) != 0;
        for (int i = 0; i < d.hats; i++)
            h[i] = SDL_JoystickGetHat(d.joy, i);
        s_capAxes.push_back(v);
        s_capBtn.push_back(b);
        s_capHat.push_back(h);
    }
}

bool CaptureAxis(int *dev, int *axis)
{
    if ( s_capAxes.size() != s_dev.size() )
        CaptureStart(); // a device came or went: start over
    int best = 16384, bd = -1, ba = -1;
    for (size_t i = 0; i < s_dev.size(); i++)
    {
        for (int a = 0; a < s_dev[i].axes && a < (int)s_capAxes[i].size() && a < 256; a++)
        {
            const int t = abs(SDL_JoystickGetAxis(s_dev[i].joy, a) - s_capAxes[i][a]);
            if ( t > best )
            {
                best = t;
                bd = (int)i;
                ba = a;
            }
        }
    }
    if ( bd < 0 )
        return false;
    *dev = bd;
    *axis = ba;
    Device &d = s_dev[bd];
    if ( d.settled && ba < (int)d.awake.size() )
        d.awake[ba] = true;   // the player moved it to bind it
    return true;
}

bool CaptureControl(int *dev, JoyBind::Source *src)
{
    if ( s_capBtn.size() != s_dev.size() )
        CaptureStart();
    bool found = false;
    for (size_t i = 0; i < s_dev.size(); i++)
    {
        for (int b = 0; b < s_dev[i].buttons && b < (int)s_capBtn[i].size(); b++)
        {
            const bool on = SDL_JoystickGetButton(s_dev[i].joy, b) != 0;
            if ( on && !s_capBtn[i][b] && !found && b < 256 )
            {
                *dev = (int)i;
                *src = JoyBind::Source{JoyBind::SRC_BUTTON, b, 0};
                found = true;
            }
            s_capBtn[i][b] = on;
        }
        for (int h = 0; h < s_dev[i].hats && h < (int)s_capHat[i].size(); h++)
        {
            const int v = SDL_JoystickGetHat(s_dev[i].joy, h);
            const int rising = v & ~s_capHat[i][h];
            static const int order[4] = { JoyBind::HAT_UP, JoyBind::HAT_RIGHT, JoyBind::HAT_DOWN, JoyBind::HAT_LEFT };
            for (int o : order)
            {
                if ( (rising & o) && !found && h < 256 )
                {
                    *dev = (int)i;
                    *src = JoyBind::Source{JoyBind::SRC_HAT, h, o};
                    found = true;
                }
            }
            s_capHat[i][h] = v;
        }
    }
    return found;
}

}
