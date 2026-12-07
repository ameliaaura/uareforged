#ifndef UA_FILL_CLIP_H
#define UA_FILL_CLIP_H

// Bounds for GFXEngine::DrawFill (and the deferred fills that share its rule).
//
// DrawFill REPEATS a source rect over a destination rect, it does not scale:
//   dest (x, y) <- source (sl + (x - dl) % sw, st + (y - dt) % sh)
// for every (x, y) of the destination rect. Its fast workers step whole rows from the
// rects' corners and trust both rects to lie inside their surfaces. Classify() says
// whether they may: INSIDE = both rects inside their surfaces (the fast workers, as
// before); CLIPPED = the source is inside its surface but the destination is partly
// outside, so only the part on the surface is drawn, with the same pattern phase
// (FillPixels); NONE = nothing may be drawn (empty rects, a source rect outside its
// surface, or a destination rect wholly off the surface).
//
// Checked domain: every coordinate of both rects lies in [-kMaxCoord, kMaxCoord] (a rect outside it is NONE, as is
// a surface larger than that), so no difference, phase or index below can overflow an int; the phase sums are
// done in 64 bits as well.
//
// No SDL here: the unit test (tests/fill_clip_test.cpp) checks it on plain buffers.

#include <stdint.h>
#include <stddef.h>

namespace FillClip
{

enum Kind { NONE = 0, INSIDE = 1, CLIPPED = 2 };

static const int kMaxCoord = 1 << 24;   // far beyond any surface, small enough that r - l and its sums fit an int

struct Rect
{
    int l = 0, t = 0, r = 0, b = 0;   // [l, r) x [t, b)
    Rect() {}
    Rect(int l_, int t_, int r_, int b_) : l(l_), t(t_), r(r_), b(b_) {}
    int W() const { return r - l; }
    int H() const { return b - t; }
    bool Empty() const { return r <= l || b <= t; }
};

inline bool Inside(const Rect &a, int w, int h)
{
    return a.l >= 0 && a.t >= 0 && a.r <= w && a.b <= h;
}

inline bool InDomain(const Rect &a)
{
    return a.l >= -kMaxCoord && a.l <= kMaxCoord && a.t >= -kMaxCoord && a.t <= kMaxCoord &&
           a.r >= -kMaxCoord && a.r <= kMaxCoord && a.b >= -kMaxCoord && a.b <= kMaxCoord;
}

// s: source rect on a srcW x srcH surface; d: destination rect on a dstW x dstH surface.
// CLIPPED fills *vis with the part of d that lies on the destination surface.
inline Kind Classify(const Rect &s, int srcW, int srcH, const Rect &d, int dstW, int dstH, Rect *vis = nullptr)
{
    if ( s.Empty() || d.Empty() || srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0 )
        return NONE;
    if ( !InDomain(s) || !InDomain(d) || srcW > kMaxCoord || srcH > kMaxCoord || dstW > kMaxCoord || dstH > kMaxCoord )
        return NONE;   // outside the checked domain: drawn nowhere
    if ( !Inside(s, srcW, srcH) )
        return NONE;   // the pattern itself would be read from outside the source
    if ( Inside(d, dstW, dstH) )
        return INSIDE;
    Rect v(d.l < 0 ? 0 : d.l, d.t < 0 ? 0 : d.t, d.r > dstW ? dstW : d.r, d.b > dstH ? dstH : d.b);
    if ( v.Empty() )
        return NONE;
    if ( vis )
        *vis = v;
    return CLIPPED;
}

// Where the repeats of a step-long pattern that starts at `start` reach `from` (>= start): the start of the repeat
// that holds `from` (the mixed-format DrawFill copies one repeat at a time from there; both inside the domain).
inline int FirstRepeat(int start, int from, int step)
{
    return start + (int)(((int64_t)from - start) / step) * step;
}

// The CLIPPED drawing: every pixel of vis (inside the destination surface) from the
// source pixel the unclipped fill would have used there. op(const T &src, T &dst) writes
// one pixel (plain copy, colour key, alpha test: DrawFill's three rules). A slow loop on
// purpose: it only runs for a rect that crossed a surface edge.
template <typename T, typename Op>
inline void FillPixels(const uint8_t *srcPixels, int srcPitch, const Rect &s,
                       uint8_t *dstPixels, int dstPitch, const Rect &d, const Rect &vis, Op op)
{
    const int64_t sw = s.W(), sh = s.H();
    for (int y = vis.t; y < vis.b; y++)
    {
        const T *srow = (const T *)(srcPixels + (size_t)(s.t + ((int64_t)y - d.t) % sh) * srcPitch) + s.l;
        T *drow = (T *)(dstPixels + (size_t)y * dstPitch);
        for (int x = vis.l; x < vis.r; x++)
            op(srow[((int64_t)x - d.l) % sw], drow[x]);
    }
}

} // namespace FillClip

#endif
