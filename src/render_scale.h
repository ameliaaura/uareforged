#ifndef RENDER_SCALE_H_INCLUDED
#define RENDER_SCALE_H_INCLUDED

// Render scale (Options > Graphics > ADVANCED, row "Render scale"; gfx.txt "RSCALE = n").
//
// The 3D world of a mission is drawn at a fraction of the frame's size and scaled up to it (linear
// filter) before the interface is drawn on top at full size: HUD, map, windows, menus, text and the
// cursor stay sharp. The main frame-rate lever for weak laptops, handheld PCs and 4K screens.
//
// Level 0 = 100 % = the original path (no extra target, no extra draw); every preset says 0. Levels
// 1..4 = 85, 75, 67, 50 %. The world target's size is the frame's size times the percentage, rounded
// to the nearest pixel and then down to an even number (a clean 2:1 at 50 %), never smaller than
// kMinW x kMinH and never larger than the frame. A size that comes out as the frame's own (a tiny
// window) means no target either. Desktop flat builds only: the VR runtime owns its render sizes.
//
// No SDL, no GL: tests/render_scale_test.cpp checks the table and the rounding.

#if !defined(__ANDROID__) && !defined(UA_GLES) && !defined(UA_VR_ENABLED)
#define UA_RSCALE_ROW 1
#else
#define UA_RSCALE_ROW 0
#endif

namespace RenderScale
{

enum { LEVEL_FULL = 0, LEVEL_MAX = 4 };
static const int kMinW = 320, kMinH = 180;

// the percentage of a level (out-of-range levels clamp to the table's ends)
inline int Percent(int level)
{
    static const int kPct[LEVEL_MAX + 1] = {100, 85, 75, 67, 50};
    if ( level <= 0 )
        return kPct[0];
    if ( level >= LEVEL_MAX )
        return kPct[LEVEL_MAX];
    return kPct[level];
}

// one side: round(side * pct / 100), down to even, at least min (never above the side itself)
inline int Side(int side, int pct, int minSide)
{
    if ( side <= 0 )
        return 0;
    if ( pct >= 100 )
        return side;
    long v = ((long)side * pct + 50) / 100;
    v &= ~1L;
    if ( v < minSide )
        v = minSide;
    if ( v > side )
        v = side;
    return (int)v;
}

struct Size
{
    int w, h;
    Size(int w_ = 0, int h_ = 0) : w(w_), h(h_) {}
    bool operator==(const Size &o) const { return w == o.w && h == o.h; }
    bool operator!=(const Size &o) const { return !(*this == o); }
};

// the world target's size for a frame of out at a level; == out means "no target" (draw as today)
inline Size WorldSize(Size out, int level)
{
    const int pct = Percent(level);
    if ( pct >= 100 || out.w <= 0 || out.h <= 0 )
        return out;
    return Size(Side(out.w, pct, kMinW), Side(out.h, pct, kMinH));
}

// a rectangle of the frame (x, y from the bottom-left, as glViewport) in world-target pixels
inline void ScaleRect(Size out, Size world, int x, int y, int w, int h, int *rx, int *ry, int *rw, int *rh)
{
    if ( out.w <= 0 || out.h <= 0 )
    {
        *rx = x; *ry = y; *rw = w; *rh = h;
        return;
    }
    const long x0 = ((long)x * world.w + out.w / 2) / out.w, x1 = ((long)(x + w) * world.w + out.w / 2) / out.w;
    const long y0 = ((long)y * world.h + out.h / 2) / out.h, y1 = ((long)(y + h) * world.h + out.h / 2) / out.h;
    *rx = (int)x0;
    *ry = (int)y0;
    *rw = (int)(x1 - x0);
    *rh = (int)(y1 - y0);
}

}

#endif
