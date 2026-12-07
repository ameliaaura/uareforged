#ifndef BACKDROP_H_INCLUDED
#define BACKDROP_H_INCLUDED

// The menus' side fill on a screen wider than their 4:3 box (Aspect AUTO on 21:9 / 32:9, KEEP 4:3, FILL):
// instead of black bars, the screen's own background picture behind the box, either
//   BLUR   - scaled to cover the whole screen (centre-cropped, proportions kept), blurred and shaded (SideFill
//            below: brightness, a gradient next to the box, a vignette towards the screen edges), or
//   MIRROR - each bar shows the picture's edge next to it mirrored outward, softened and darkened.
// No new art. Header only, no SDL / GL (tests/options_layout_test.cpp): the texture coordinates and the
// pixel work on plain RGBA buffers.

#include <algorithm>
#include <cstdint>
#include <vector>

namespace Backdrop
{
enum Mode { MODE_OFF = 0, MODE_BLUR = 1, MODE_MIRROR = 2 };

static const int kBlurW = 48;          // the blurred picture's width (its height follows the picture's shape)
static const int kDim256 = 102;        // brightness 40 % (102 / 256)

struct UV
{
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
};

// Cover: the part of a picture (pw x ph) that fills a screen (sw x sh) keeping its proportions, centred:
// a wider screen crops top and bottom, a taller one the sides.
inline UV Cover(int pw, int ph, int sw, int sh)
{
    UV r;
    if ( pw <= 0 || ph <= 0 || sw <= 0 || sh <= 0 )
        return r;
    const double pa = (double)pw / ph, sa = (double)sw / sh;
    if ( sa > pa )
    {
        const double f = pa / sa;   // the visible fraction of the height
        r.v0 = (float)((1.0 - f) * 0.5);
        r.v1 = (float)(1.0 - (1.0 - f) * 0.5);
    }
    else if ( sa < pa )
    {
        const double f = sa / pa;
        r.u0 = (float)((1.0 - f) * 0.5);
        r.u1 = (float)(1.0 - (1.0 - f) * 0.5);
    }
    return r;
}

// Mirror: the left bar (barW pixels wide, next to a box boxW wide) shows the picture's left edge mirrored:
// at the box edge u = 0, at the screen edge u = barW / boxW (capped at 1). Right bar: 1 at the box edge.
inline UV MirrorLeft(int barW, int boxW)
{
    UV r;
    r.u0 = boxW > 0 ? std::min(1.0f, (float)barW / boxW) : 0.0f;   // at the screen's left edge
    r.u1 = 0.0f;                                                     // at the box's left edge
    return r;
}

inline UV MirrorRight(int barW, int boxW)
{
    UV r;
    r.u0 = 1.0f;                                                            // at the box's right edge
    r.u1 = boxW > 0 ? 1.0f - std::min(1.0f, (float)barW / boxW) : 1.0f;     // at the screen's right edge
    return r;
}

// Box-average an RGBA picture (w x h, 4 bytes a pixel, rows of w * 4) down to ow x oh.
inline std::vector<uint8_t> Downscale(const uint8_t *px, int w, int h, int pitch, int ow, int oh)
{
    std::vector<uint8_t> out((size_t)std::max(0, ow) * std::max(0, oh) * 4, 0);
    if ( !px || w <= 0 || h <= 0 || ow <= 0 || oh <= 0 )
        return out;
    for (int y = 0; y < oh; y++)
    {
        const int y0 = y * h / oh, y1 = std::max(y0 + 1, (y + 1) * h / oh);
        for (int x = 0; x < ow; x++)
        {
            const int x0 = x * w / ow, x1 = std::max(x0 + 1, (x + 1) * w / ow);
            uint32_t s[4] = {0, 0, 0, 0}, n = 0;
            for (int yy = y0; yy < y1 && yy < h; yy++)
                for (int xx = x0; xx < x1 && xx < w; xx++)
                {
                    const uint8_t *p = px + (size_t)yy * pitch + (size_t)xx * 4;
                    for (int c = 0; c < 4; c++)
                        s[c] += p[c];
                    n++;
                }
            uint8_t *o = &out[((size_t)y * ow + x) * 4];
            for (int c = 0; c < 4; c++)
                o[c] = (uint8_t)(n ? s[c] / n : 0);
        }
    }
    return out;
}

// One 3x3 box blur pass (edges clamped) over an RGBA buffer w x h.
inline void Blur3(std::vector<uint8_t> &px, int w, int h)
{
    if ( w <= 0 || h <= 0 || px.size() < (size_t)w * h * 4 )
        return;
    std::vector<uint8_t> src = px;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            for (int c = 0; c < 3; c++)
            {
                int s = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        const int xx = std::min(w - 1, std::max(0, x + dx)), yy = std::min(h - 1, std::max(0, y + dy));
                        s += src[((size_t)yy * w + xx) * 4 + c];
                    }
                px[((size_t)y * w + x) * 4 + c] = (uint8_t)(s / 9);
            }
}

// Darken the colour channels to dim256 / 256 and make every pixel opaque (the fill is never see-through).
inline void Dim(std::vector<uint8_t> &px, int dim256 = kDim256)
{
    for (size_t i = 0; i + 3 < px.size(); i += 4)
    {
        for (int c = 0; c < 3; c++)
            px[i + c] = (uint8_t)(px[i + c] * dim256 / 256);
        px[i + 3] = 255;
    }
}

// The blurred, darkened picture (BLUR): kBlurW wide, its own shape, two smoothing passes.
inline std::vector<uint8_t> MakeBlur(const uint8_t *px, int w, int h, int pitch, int *ow, int *oh)
{
    *ow = kBlurW;
    *oh = std::max(1, (int)((long long)kBlurW * h / std::max(1, w)));
    std::vector<uint8_t> out = Downscale(px, w, h, pitch, *ow, *oh);
    Blur3(out, *ow, *oh);
    Blur3(out, *ow, *oh);
    Dim(out);
    return out;
}

// The softened, darkened picture (MIRROR): a quarter of its width (enough for the bars' soft edge), one pass.
inline std::vector<uint8_t> MakeMirror(const uint8_t *px, int w, int h, int pitch, int *ow, int *oh)
{
    *ow = std::max(1, w / 4);
    *oh = std::max(1, h / 4);
    std::vector<uint8_t> out = Downscale(px, w, h, pitch, *ow, *oh);
    Blur3(out, *ow, *oh);
    Dim(out);
    return out;
}


// ---------------------------------------------------------------------------------------------------------------
// The side fill's look: brightness, blur and shading, applied per screen column so the join with the box and the
// screen's outer edges can be shaped. The defaults are kSideFill (variant D below).
//   A  40 % brightness, heavy blur                    (0.8.6 rc first cut: too dark, reads as black bars)
//   B  65 %, lighter blur
//   C  85 %, light blur, a soft dark gradient in the last 8 % of each bar next to the box
//   D  brightness matched to the picture's own edge columns but never below 75 % (the paintings' edges are dark
//      frame art: matched alone gave 55 %, still close to black), lighter blur with two passes, a short soft
//      gradient next to the box (6 % of the bar, to 60 %) so the box edge reads, a gentle vignette outward
struct SideFill
{
    int bright = 0;      // brightness in % (0 = matched to the picture's edge columns, clamped to minMatch..100)
    int minMatch = 75;   // the matched brightness's floor, in %
    int blurW = 96;      // width the picture is averaged down to before smoothing (smaller = softer)
    int passes = 2;      // 3x3 smoothing passes at that size
    int shadePct = 0;    // dark gradient width next to the box, in % of the bar's width (0 = none)
    int shadeMin = 45;   // the gradient's brightness at the box edge, in %
    int vignette = 0;    // darkening towards the outer screen edge, in % at the edge (0 = none)
};

inline SideFill Variant(char v)
{
    SideFill f;
    switch ( v )
    {
    case 'a': f.bright = 40; f.blurW = 48;  f.passes = 2; break;
    case 'b': f.bright = 65; f.blurW = 96;  f.passes = 1; break;
    case 'c': f.bright = 85; f.blurW = 128; f.passes = 1; f.shadePct = 8; f.shadeMin = 45; break;
    default:  f.bright = 0;  f.blurW = 96;  f.passes = 2; f.shadePct = 6; f.shadeMin = 60; f.vignette = 25; break;   // d
    }
    return f;
}

static const char kSideFillVariant = 'd';   // the default look (tune with UA_SIDEFILL / UA_SIDEFILL_BLUR)
static const int kFillTexW = 512;           // the built texture's width (the shading needs that resolution)

inline int Luma(const uint8_t *p)
{
    return (p[0] * 54 + p[1] * 183 + p[2] * 19) >> 8;
}

// Mean luminance of the picture's outer columns (frac of its width at each side), full height.
inline int EdgeLuma(const uint8_t *px, int w, int h, int pitch, double frac = 0.015)
{
    const int cols = std::max(1, (int)(w * frac));
    long long s = 0, n = 0;
    for (int y = 0; y < h; y++)
        for (int k = 0; k < cols; k++)
            for (int x : {k, w - 1 - k})
            {
                s += Luma(px + (size_t)y * pitch + (size_t)x * 4);
                n++;
            }
    return n ? (int)(s / n) : 0;
}

// Bilinear resample of an RGBA buffer (sw x sh) to dw x dh.
inline std::vector<uint8_t> Resample(const std::vector<uint8_t> &src, int sw, int sh, int dw, int dh)
{
    std::vector<uint8_t> out((size_t)std::max(0, dw) * std::max(0, dh) * 4, 0);
    if ( sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 )
        return out;
    for (int y = 0; y < dh; y++)
    {
        const double fy = std::max(0.0, (y + 0.5) * sh / dh - 0.5);
        const int y0 = std::min(sh - 1, (int)fy), y1 = std::min(sh - 1, y0 + 1);
        const double ty = fy - y0;
        for (int x = 0; x < dw; x++)
        {
            const double fx = std::max(0.0, (x + 0.5) * sw / dw - 0.5);
            const int x0 = std::min(sw - 1, (int)fx), x1 = std::min(sw - 1, x0 + 1);
            const double tx = fx - x0;
            for (int c = 0; c < 4; c++)
            {
                const double a = src[((size_t)y0 * sw + x0) * 4 + c] * (1 - tx) + src[((size_t)y0 * sw + x1) * 4 + c] * tx;
                const double b = src[((size_t)y1 * sw + x0) * 4 + c] * (1 - tx) + src[((size_t)y1 * sw + x1) * 4 + c] * tx;
                out[((size_t)y * dw + x) * 4 + c] = (uint8_t)(a * (1 - ty) + b * ty + 0.5);
            }
        }
    }
    return out;
}

// The gain (0..1) of screen column sx: brightness, the gradient next to the box, the outer vignette. bright = the
// brightness in % in force (already matched for D). box = the menu box's x and width, sw = the screen width.
inline double ColumnGain(int sx, int boxX, int boxW, int sw, int bright, const SideFill &f)
{
    double g = bright / 100.0;
    const bool left = sx < boxX, right = sx >= boxX + boxW;
    if ( !left && !right )
        return g;   // under the box (never seen)
    const int barW = left ? boxX : sw - (boxX + boxW);
    const double d = left ? (boxX - 1 - sx) : (sx - (boxX + boxW));   // pixels from the box edge
    const double t = barW > 0 ? std::min(1.0, d / barW) : 0.0;        // 0 at the box, 1 at the screen edge
    if ( f.shadePct > 0 )
    {
        const double gw = barW * f.shadePct / 100.0;
        if ( d < gw && gw > 0 )
        {
            const double u = d / gw, s = u * u * (3 - 2 * u);              // smooth step
            g *= (f.shadeMin + (100 - f.shadeMin) * s) / 100.0;
        }
    }
    if ( f.vignette > 0 )
        g *= 1.0 - f.vignette / 100.0 * t * t;
    return std::max(0.0, std::min(1.0, g));
}

// The side-fill texture: the picture (RGBA, w x h) averaged down to f.blurW, smoothed, resampled to kFillTexW wide
// and shaded per screen column (the texture covers the screen with Cover() coordinates). *brightOut = the
// brightness used (the matched one for D).
inline std::vector<uint8_t> MakeSideFill(const uint8_t *px, int w, int h, int pitch, int sw, int sh, int boxX, int boxW,
                                         const SideFill &f, int *ow, int *oh, int *brightOut)
{
    const int bw = std::max(8, std::min(512, f.blurW));
    const int bh = std::max(1, (int)((long long)bw * h / std::max(1, w)));
    std::vector<uint8_t> small = Downscale(px, w, h, pitch, bw, bh);
    for (int i = 0; i < f.passes; i++)
        Blur3(small, bw, bh);
    *ow = kFillTexW;
    *oh = std::max(1, (int)((long long)kFillTexW * h / std::max(1, w)));
    std::vector<uint8_t> out = Resample(small, bw, bh, *ow, *oh);
    const UV uv = Cover(w, h, sw, sh);
    // texture column of a screen column (the quad spans the screen with u0..u1)
    auto texCol = [&](int sx) {
        const double u = uv.u0 + (uv.u1 - uv.u0) * (sx + 0.5) / std::max(1, sw);
        return std::max(0, std::min(*ow - 1, (int)(u * *ow)));
    };
    int bright = f.bright;
    if ( bright <= 0 )
    {
        // D: the fill's columns at the box edges as bright as the picture's own edge columns: a seamless join
        const int edge = EdgeLuma(px, w, h, pitch);
        long long s = 0, n = 0;
        const int v0 = (int)(uv.v0 * *oh), v1 = std::max(v0 + 1, (int)(uv.v1 * *oh));
        for (int sx : {boxX - 1, boxX + boxW})
        {
            const int c = texCol(std::max(0, std::min(sw - 1, sx)));
            for (int y = v0; y < v1 && y < *oh; y++)
            {
                s += Luma(&out[((size_t)y * *ow + c) * 4]);
                n++;
            }
        }
        const int fill = n ? (int)(s / n) : 0;
        bright = fill > 0 ? edge * 100 / fill : 100;
        bright = std::max(f.minMatch, std::min(100, bright));
    }
    *brightOut = bright;
    // per texture column: the gain of the screen column it lands on
    std::vector<int> gain(*ow, 256);
    for (int c = 0; c < *ow; c++)
    {
        const double u = (c + 0.5) / *ow;
        const double sxF = (uv.u1 > uv.u0) ? (u - uv.u0) / (uv.u1 - uv.u0) * sw : u * sw;
        const int sx = std::max(0, std::min(sw - 1, (int)sxF));
        gain[c] = (int)(ColumnGain(sx, boxX, boxW, sw, bright, f) * 256 + 0.5);
    }
    for (int y = 0; y < *oh; y++)
        for (int c = 0; c < *ow; c++)
        {
            uint8_t *p = &out[((size_t)y * *ow + c) * 4];
            for (int k = 0; k < 3; k++)
                p[k] = (uint8_t)std::min(255, p[k] * gain[c] / 256);
            p[3] = 255;
        }
    return out;
}

// The picture the fill is made from: the first full-screen picture of the latest menu frame. A frame that keeps
// the picture's tiles from the last one does not draw it again, so it stays in use for kHoldMs after it was last
// drawn. It is not owned here: the screen that loaded it frees it, and a briefing or debriefing that ends frees
// its map in the middle of a frame. Forget() runs before a picture is freed; from then on Picture() is null and
// only the fill already built from it may be shown, until the hold ends.
template <class T>
struct Source
{
    static const uint32_t kHoldMs = 1000;

    void BeginFrame() { frameSet = false; }

    void Note(T *p, uint32_t nowMs)
    {
        if ( frameSet || !p )
            return;
        frameSet = true;
        pic = p;
        gone = false;
        seenMs = nowMs;
    }

    // true when p was the picture in use (the caller then knows its fill came from a freed picture)
    bool Forget(const T *p)
    {
        if ( !p || p != pic )
            return false;
        pic = nullptr;
        gone = true;
        return true;
    }

    // a picture noted this frame, or within the hold (also when it was freed since)
    bool Active(uint32_t nowMs) const
    {
        if ( !pic && !gone )
            return false;
        return frameSet || nowMs - seenMs <= kHoldMs;
    }

    T *Picture() const { return pic; }

private:
    T *pic = nullptr;
    bool frameSet = false;
    bool gone = false;
    uint32_t seenMs = 0;
};
}

#endif
