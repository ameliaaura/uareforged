#ifndef FPS_METER_H_INCLUDED
#define FPS_METER_H_INCLUDED

// Options > "Show frame rate": the number shown in a mission's corner. Frames are counted over a short window
// and the shown value changes only when a window ends (about twice a second), so it reads steadily instead of
// flickering frame to frame. Pure logic, no SDL (tests/options_layout_test.cpp).

#include <cstdint>
#include <cstdio>
#include <string>

namespace FpsMeter
{

static const uint32_t kWindowMs = 500;   // one shown value per half second
static const uint32_t kGapMs = 2000;     // a pause longer than this (menu, load) starts a fresh window

struct Meter
{
    uint32_t start = 0;   // ms of the window's first frame (0 = no window yet)
    uint32_t last = 0;    // ms of the previous frame
    int frames = 0;       // frames since start
    int shown = -1;       // the value on screen (-1 = none yet)

    // one drawn frame at time nowMs; true when the shown value changed
    bool Frame(uint32_t nowMs)
    {
        if ( start == 0 || nowMs < last || nowMs - last > kGapMs )
        {
            start = nowMs ? nowMs : 1;
            last = start;
            frames = 0;
            return false;
        }
        last = nowMs;
        frames++;
        const uint32_t span = nowMs - start;
        if ( span < kWindowMs )
            return false;
        const int v = (int)((frames * 1000u + span / 2) / span);
        start = nowMs;
        frames = 0;
        const bool changed = v != shown;
        shown = v;
        return changed;
    }

    void Reset()
    {
        *this = Meter();
    }
};

// "142 fps" (a short, language-neutral unit, as the 1998 HUD's numbers)
inline std::string Label(int fps)
{
    char b[32];
    std::snprintf(b, sizeof(b), "%d fps", fps < 0 ? 0 : (fps > 9999 ? 9999 : fps));
    return b;
}

}

#endif
