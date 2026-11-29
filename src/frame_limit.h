#ifndef FRAME_LIMIT_H_INCLUDED
#define FRAME_LIMIT_H_INCLUDED

// Frame rate limit: NUCLEUS.INI's gfx.maxfps and the FRAME RATE LIMIT row of Options > Display
// and compatibility. Header only, no game or SDL headers, so tests/frame_limit_test.cpp can
// check every rule.
//
// gfx.maxfps: 60 (the game package's value) or any negative number = follow the display's
// refresh rate (SCREEN, the default), 0 = no limit (UNLIMITED; the main loop still runs at most
// GameClock::kMaxFps), any other number = that many frames a second (at most 1000).
//
// The row: SCREEN, 30, 60, 120, UNLIMITED. On the row, 60 is a real 60 frames a second (the INI's
// 60 has always meant SCREEN). A gfx.maxfps the row does not list (75, 144 ...) shows as its own
// number and joins the row's cycle at its place, so the player can step back to it.
//
// Storage follows SCREEN SYNC (src/screen_sync.h): the game never writes NUCLEUS.INI. The row's
// choice is kept in the settings folder's display.txt together with the gfx.maxfps value it was
// made against (the raw number, so a hand edit from 60 to -1 counts as an edit although both mean
// SCREEN); while NUCLEUS.INI still says exactly that, the choice applies; once gfx.maxfps was edited
// by hand since, the edit wins and the choice is dropped. A choice equal to what NUCLEUS.INI gives
// is not stored, so a player who never touches the row runs exactly as before.
//
// With SCREEN SYNC on, the screen paces the frames: the rate in effect never exceeds the screen's
// refresh rate, whatever the row says (the row still shows the player's choice).
//
// Desktop flat builds only: the VR runtime paces the Quest app and the desktop VR build, which
// keep gfx.maxfps alone. UA_MAXFPS (tests) still wins over both.

#include <string>
#include <vector>
#include <cstdlib>
#include <cstdio>
#include <climits>
#include <cerrno>
#include <cstdint>

#if !defined(__ANDROID__) && !defined(UA_VR_ENABLED)
#define UA_FPSLIMIT_ROW 1
#else
#define UA_FPSLIMIT_ROW 0
#endif

namespace FrameLimit
{
enum { SCREEN = -1, UNLIMITED = 0 };
// "nothing stored / not shown": outside every number a stored value or gfx.maxfps can hold (-2 is a real INI value)
static const int NONE = INT_MIN;
static const int kMax = 1000;   // GameClock::kMaxFps

// a row value as the engine applies it: SCREEN, UNLIMITED or 1..kMax frames a second
inline int Normalize(int v)
{
    if ( v < 0 )
        return SCREEN;
    return v > kMax ? kMax : v;
}

// what a gfx.maxfps number means on the row (60 = SCREEN, as the engine always read it)
inline int FromIni(int ini)
{
    if ( ini < 0 || ini == 60 )
        return SCREEN;
    return Normalize(ini);
}

// a stored display.txt value (the row's choice "-1", "0", "30" ..., or the raw gfx.maxfps it was made against,
// any int); anything else (absent, empty, cleared, not a number, out of range) = NONE
inline int ParseStored(const std::string &s)
{
    if ( s.empty() || s.size() > 11 )
        return NONE;
    size_t i = s[0] == '-' ? 1 : 0;
    if ( i == s.size() )
        return NONE;
    for (size_t k = i; k < s.size(); k++)
        if ( s[k] < '0' || s[k] > '9' )
            return NONE;
    errno = 0;
    const long v = std::strtol(s.c_str(), nullptr, 10);
    if ( errno == ERANGE || v <= (long)INT_MIN || v > (long)INT_MAX )
        return NONE;
    return (int)v;
}

// a stored choice still applies: one was stored, and NUCLEUS.INI's gfx.maxfps is exactly the number it was made against
inline bool StoredApplies(int ini, int stored, int storedIni)
{
    return stored != NONE && storedIni != NONE && storedIni == ini;
}

// the row value in force: the stored choice where it applies, else NUCLEUS.INI's
inline int Effective(int ini, int stored, int storedIni)
{
    return StoredApplies(ini, stored, storedIni) ? Normalize(stored) : FromIni(ini);
}

// a value has to be stored (it differs from what NUCLEUS.INI gives); else the stored choice is cleared
inline bool NeedsStore(int ini, int value)
{
    return Normalize(value) != FromIni(ini);
}

// the row's own steps
inline bool Listed(int v)
{
    v = Normalize(v);
    return v == SCREEN || v == 30 || v == 60 || v == 120 || v == UNLIMITED;
}

// the row's cycle: SCREEN, the numbers in order (30, 60, 120 and NUCLEUS.INI's own or the current
// unlisted value), UNLIMITED
inline std::vector<int> Cycle(int current, int ini)
{
    std::vector<int> nums = {30, 60, 120};
    for (int extra : {FromIni(ini), Normalize(current)})
        if ( extra > 0 && !Listed(extra) )
        {
            bool have = false;
            for (int n : nums)
                have = have || n == extra;
            if ( !have )
            {
                size_t at = 0;
                while ( at < nums.size() && nums[at] < extra )
                    at++;
                nums.insert(nums.begin() + at, extra);
            }
        }
    std::vector<int> c;
    c.push_back(SCREEN);
    c.insert(c.end(), nums.begin(), nums.end());
    c.push_back(UNLIMITED);
    return c;
}

// one click: the next step of the cycle
inline int Next(int current, int ini)
{
    const std::vector<int> c = Cycle(current, ini);
    const int cur = Normalize(current);
    for (size_t i = 0; i < c.size(); i++)
        if ( c[i] == cur )
            return c[(i + 1) % c.size()];
    return c[0];
}

// the value for GFXEngine::fpsLimitter (taken exactly: -1 the display's refresh, 0 none, n)
inline int Cap(int v)
{
    return Normalize(v);
}

// the most frames a second in effect: the cap, and with screen sync on never above the refresh rate.
// 0 = no limit at all (no sync, UNLIMITED: the main loop's own kMax still applies)
inline int RateInEffect(int v, bool syncOn, int refresh)
{
    v = Normalize(v);
    int cap = v == SCREEN ? (refresh > 0 ? refresh : 60) : v;
    if ( syncOn && refresh > 0 && (cap == UNLIMITED || cap > refresh) )
        cap = refresh;
    return cap;
}

// --- Options OK ---
// The row as Options showed it and as it is at OK. Untouched: NONE, nothing is asked or stored, whatever
// happened to NUCLEUS.INI meanwhile. Changed: the value to apply.
inline int OkRequest(int shown, int row)
{
    if ( shown == NONE || Normalize(shown) == Normalize(row) )
        return NONE;
    return Normalize(row);
}

// Waiting for the next frame under the cap (the desktop main loop): src/frame_pacer.h.

// --- Movies ---
// A chosen number (30, 60, 120 or a hand-set gfx.maxfps) also limits how often a video presents a frame; SCREEN and
// UNLIMITED present every frame, as videos always did. 0 = no limit.
inline int MovieCap(int v)
{
    v = Normalize(v);
    return v > 0 ? v : 0;
}

// Decides per decoded video frame, by its own time stamp (ms), whether it is presented. A frame is skipped only
// when it comes before the next presentation slot (one cap period after the last presented one; 1 ms of slack
// for time stamps rounded to whole ms). The video and audio clock are not touched: skipped frames are dropped, the
// next due frame shows at its own time. A gap of more than a period (a jump in the stream) starts the slots afresh.
struct MoviePacer
{
    double next = 0;      // the next slot (ms of stream time)
    bool any = false;     // a frame was presented
    int shown = 0, skipped = 0;

    bool Present(uint32_t frameMs, int cap)
    {
        if ( cap <= 0 )
        {
            shown++;
            return true;
        }
        const double p = 1000.0 / cap;
        if ( any && (double)frameMs + 1.0 < next )
        {
            skipped++;
            return false;
        }
        next = any ? next + p : (double)frameMs + p;
        if ( next <= (double)frameMs )
            next = (double)frameMs + p;
        any = true;
        shown++;
        return true;
    }
};

// a log key: "screen", "unlimited", "120"
inline std::string Key(int v)
{
    v = Normalize(v);
    if ( v == SCREEN )
        return "screen";
    if ( v == UNLIMITED )
        return "unlimited";
    char b[16];
    std::snprintf(b, sizeof(b), "%d", v);
    return b;
}
}

#endif
