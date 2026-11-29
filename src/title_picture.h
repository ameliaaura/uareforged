#ifndef TITLE_PICTURE_H_INCLUDED
#define TITLE_PICTURE_H_INCLUDED

// The title picture of the Reforged menu style (UI >= 2, STYLE MODERN), composed once when it loads from the
// two hi-density twins the UI pack already has for the 1998 title painting:
//   modern  ui-modern/art{,4}/art_640x480_9782a39a.png  frame lines, panel, 7 baked button slots
//   classic ui-art{,4}/art_640x480_9782a39a.png          the 1998 painting and its worn chrome wordmark, upscaled
// Nothing is painted: every output pixel is a mix of those two pictures (tone, masks, a vignette).
//   - the painting shows round the panel, toned to the modern steel blue, corners and bottom edge darker;
//   - the modern frame lines stay on top, a little softer;
//   - the 1998 wordmark replaces the modern box, slightly larger;
//   - the panel's baked slots and dividers are cleared, a very soft (blurred) trace of the painting shows
//     through evenly, and the modern picture's own slot frame is placed under each of the eight buttons.
// The eight title buttons are spaced evenly to match (ButtonY). No SDL, no GL: tests/title_picture_test.cpp.
// UA_TITLELOOK=0 keeps the baked modern picture and the 1998 button places (troubleshooting).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace TitlePicture
{

// ---- layout: fractions of the logical screen height (the picture is drawn over the whole screen) ----
static const int    kButtons    = 8;              // single, multi, input, options, save/load, cinema, help, quit
static const double kFirstY     = 0.2291666666666666; // the 1998 first button
static const double kStepY      = 0.081;           // even step; the last button lands on the 1998 last one
static const double kLangX      = 0.872;           // language button, clear of the screen edge
static const double kCornerY    = 0.948;           // language button and version label baseline
static const double kVerX       = 0.43;
static const double kVerW       = 0.43;            // ends at 0.86, left of the language button
// title button captions: a lighter steel than the shell's usual caption grey, for contrast on the slabs
static const int    kCaptionR = 235, kCaptionG = 242, kCaptionB = 245;

inline double ButtonY(int i) { return kFirstY + i * kStepY; }

// ---- picture geometry, in 640x480 picture units ----
static const float kPanelX0 = 197.f, kPanelX1 = 439.f, kPanelY0 = 97.f, kPanelY1 = 413.f; // inside its border
static const float kCleanRowA = 101.f, kCleanRowB = 408.f;   // slot-free rows the panel fill comes from
static const float kSlotX0 = 208.f, kSlotX1 = 428.f;         // the baked first slot
static const float kSlotSrcY = 105.f, kSlotH = 25.f;         // rows 105..130 hold the first slot
static const float kSlotOffY = (float)(kFirstY * 480.0) - kSlotSrcY; // button top sits this far below the strip top
static const float kBoxX0 = 128.f, kBoxY0 = 8.f, kBoxX1 = 514.f, kBoxY1 = 90.f; // modern wordmark box
static const float kMarkCX = 320.f, kMarkCY = 49.f;          // the 1998 wordmark's centre in the painting

inline float SlotTop(int i) { return (float)(ButtonY(i) * 480.0) - kSlotOffY; }

// ---- look ----
static const float kPaint  = 0.80f;   // painting strength round the panel
static const float kVig    = 0.55f;   // corner darkening
static const float kBottom = 0.45f;   // darkening toward the bottom edge (version label, language button)
static const float kLines  = 0.70f;   // modern frame lines
static const float kPanelP = 0.10f;   // painting trace in the panel (blurred)
static const float kMarkScale = 1.12f;

inline float Smooth(float e0, float e1, float x)
{
    float t = (x - e0) / (e1 - e0);
    t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    return t * t * (3.f - 2.f * t);
}

// 1 inside [x0,x1]x[y0,y1], easing to 0 over `f` outside it
inline float BoxMask(float ux, float uy, float x0, float y0, float x1, float y1, float f)
{
    return Smooth(x0 - f, x0, ux) * (1.f - Smooth(x1, x1 + f, ux)) * Smooth(y0 - f, y0, uy) * (1.f - Smooth(y1, y1 + f, uy));
}

inline float Lum(const float *c) { return 0.30f * c[0] + 0.55f * c[1] + 0.15f * c[2]; }

// the painting toned toward the modern palette
inline void Tone(const float *c, float k, float *o)
{
    static const float tone[3] = {0.80f, 0.95f, 1.10f};
    const float l = Lum(c);
    for ( int q = 0; q < 3; q++ )
        o[q] = (0.55f * c[q] + 0.45f * l * tone[q]) * k;
}

// Compose into `out` (RGBA, 8 bit each, alpha 255). `modern` and `classic` are RGBA of the same size W x H
// (W = 640 k). Rows may be padded (pitches in bytes).
inline void Compose(const uint8_t *modern, int mPitch, const uint8_t *classic, int cPitch, int W, int H,
                    uint8_t *out, int oPitch)
{
    const float k = (float)W / 640.f;
    auto M = [&](int x, int y) { return modern + (size_t)y * mPitch + (size_t)x * 4; };
    auto C = [&](int x, int y) { return classic + (size_t)y * cPitch + (size_t)x * 4; };
    auto CS = [&](float ux, float uy, float *rgb) {           // classic, bilinear, at picture units
        const float fx = ux * k - 0.5f, fy = uy * k - 0.5f;
        const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
        const float ax = fx - x0, ay = fy - y0;
        rgb[0] = rgb[1] = rgb[2] = 0.f;
        for ( int j = 0; j < 2; j++ )
            for ( int i = 0; i < 2; i++ )
            {
                const int xx = std::min(std::max(x0 + i, 0), W - 1), yy = std::min(std::max(y0 + j, 0), H - 1);
                const float w = (i ? ax : 1.f - ax) * (j ? ay : 1.f - ay);
                const uint8_t *p = C(xx, yy);
                for ( int q = 0; q < 3; q++ ) rgb[q] += w * p[q];
            }
    };

    // a coarse average of the toned painting (one cell per 8x8 picture units) for the panel trace: even,
    // no detail behind the buttons
    const int gw = 80, gh = 60;
    std::vector<float> grid((size_t)gw * gh * 3, 0.f);
    {
        const int cs = std::max(1, (int)(8 * k));
        for ( int gy = 0; gy < gh; gy++ )
            for ( int gx = 0; gx < gw; gx++ )
            {
                double s[3] = {0, 0, 0};
                int n = 0;
                for ( int y = gy * cs; y < std::min(H, (gy + 1) * cs); y += 2 )
                    for ( int x = gx * cs; x < std::min(W, (gx + 1) * cs); x += 2, n++ )
                    {
                        const uint8_t *p = C(x, y);
                        float c[3] = {(float)p[0], (float)p[1], (float)p[2]}, t[3];
                        Tone(c, 1.f, t);
                        for ( int q = 0; q < 3; q++ ) s[q] += t[q];
                    }
                for ( int q = 0; q < 3; q++ )
                    grid[((size_t)gy * gw + gx) * 3 + q] = n ? (float)(s[q] / n) : 0.f;
            }
        // two box passes more over the grid
        std::vector<float> tmp(grid.size());
        for ( int pass = 0; pass < 2; pass++ )
        {
            for ( int gy = 0; gy < gh; gy++ )
                for ( int gx = 0; gx < gw; gx++ )
                    for ( int q = 0; q < 3; q++ )
                    {
                        float s = 0.f; int n = 0;
                        for ( int dy = -2; dy <= 2; dy++ )
                            for ( int dx = -2; dx <= 2; dx++ )
                            {
                                const int xx = gx + dx, yy = gy + dy;
                                if ( xx < 0 || yy < 0 || xx >= gw || yy >= gh ) continue;
                                s += grid[((size_t)yy * gw + xx) * 3 + q]; n++;
                            }
                        tmp[((size_t)gy * gw + gx) * 3 + q] = s / n;
                    }
            grid.swap(tmp);
        }
    }
    auto G = [&](float ux, float uy, float *rgb) {
        const float fx = ux / 8.f - 0.5f, fy = uy / 8.f - 0.5f;
        const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
        const float ax = fx - x0, ay = fy - y0;
        rgb[0] = rgb[1] = rgb[2] = 0.f;
        for ( int j = 0; j < 2; j++ )
            for ( int i = 0; i < 2; i++ )
            {
                const int xx = std::min(std::max(x0 + i, 0), gw - 1), yy = std::min(std::max(y0 + j, 0), gh - 1);
                const float w = (i ? ax : 1.f - ax) * (j ? ay : 1.f - ay);
                for ( int q = 0; q < 3; q++ ) rgb[q] += w * grid[((size_t)yy * gw + xx) * 3 + q];
            }
    };

    const int rowA = std::min(H - 1, (int)(kCleanRowA * k)), rowB = std::min(H - 1, (int)(kCleanRowB * k));
    const float ex = (kBoxX1 - kBoxX0) * 0.5f * kMarkScale, ey = (kBoxY1 - kBoxY0) * 0.5f * kMarkScale;
    const float rx0 = std::min(kBoxX0, kMarkCX - ex), rx1 = std::max(kBoxX1, kMarkCX + ex);
    const float ry0 = std::max(0.f, std::min(kBoxY0, kMarkCY - ey)), ry1 = std::max(kBoxY1, kMarkCY + ey);

    for ( int y = 0; y < H; y++ )
    {
        const float uy = (y + 0.5f) / k;
        // which slot strip (if any) this row is in, and the matching source row
        int srcRow = -1;
        for ( int i = 0; i < kButtons; i++ )
        {
            const float t = SlotTop(i);
            if ( uy >= t && uy < t + kSlotH )
            {
                srcRow = std::min(H - 1, std::max(0, (int)((kSlotSrcY + (uy - t)) * k)));
                break;
            }
        }
        uint8_t *dp = out + (size_t)y * oPitch;
        for ( int x = 0; x < W; x++, dp += 4 )
        {
            const float ux = (x + 0.5f) / k;
            const uint8_t *mp = M(x, y), *cp = C(x, y);
            const float mm[3] = {(float)mp[0], (float)mp[1], (float)mp[2]};
            const float cc[3] = {(float)cp[0], (float)cp[1], (float)cp[2]};

            const float dx = (ux - 320.f) / 320.f, dy = (uy - 250.f) / 260.f;
            const float v = (1.f - kVig * Smooth(0.55f, 1.35f, std::sqrt(dx * dx + dy * dy))) *
                            (1.f - kBottom * Smooth(420.f, 480.f, uy));
            float pp[3], o[3];
            Tone(cc, kPaint * v, pp);
            for ( int q = 0; q < 3; q++ )
                o[q] = std::max(mm[q] * kLines, pp[q]);

            // panel: slot-free fill per column + an even, blurred trace of the painting + the slot frames
            const float pm = BoxMask(ux, uy, kPanelX0, kPanelY0, kPanelX1, kPanelY1, 1.f);
            if ( pm > 0.f )
            {
                const float t = std::min(std::max((y - rowA) / (float)(rowB - rowA), 0.f), 1.f);
                const uint8_t *a = M(x, rowA), *b = M(x, rowB);
                float g[3];
                G(ux, uy, g);
                const bool inSlotX = ux >= kSlotX0 && ux < kSlotX1;
                const uint8_t *sp = (srcRow >= 0 && inSlotX) ? M(x, srcRow) : nullptr;
                for ( int q = 0; q < 3; q++ )
                {
                    float f = a[q] + (b[q] - a[q]) * t;
                    f = f * (1.f - kPanelP) + g[q] * kPanelP;
                    if ( sp )
                    {
                        // only the slot's own lines and face, not the faint glow round it
                        const float d = (float)sp[q] - f;
                        f += d > 0.f ? d * Smooth(4.f, 14.f, d) : 0.f;
                    }
                    o[q] = o[q] * (1.f - pm) + f * pm;
                }
            }

            // the 1998 wordmark, slightly larger, in place of the modern box
            const float bm = BoxMask(ux, uy, rx0, ry0, rx1, ry1, 10.f);
            if ( bm > 0.f )
            {
                float w[3], bg[3];
                CS(kMarkCX + (ux - kMarkCX) / kMarkScale, kMarkCY + (uy - kMarkCY) / kMarkScale, w);
                const float lm = Smooth(70.f, 150.f, Lum(w));
                Tone(w, kPaint * v, bg);
                for ( int q = 0; q < 3; q++ )
                {
                    const float f = std::min(w[q] * 1.06f, 255.f) * lm + bg[q] * (1.f - lm);
                    o[q] = o[q] * (1.f - bm) + f * bm;
                }
            }

            for ( int q = 0; q < 3; q++ )
                dp[q] = (uint8_t)std::min(std::max(o[q] + 0.5f, 0.f), 255.f);
            dp[3] = 255;
        }
    }
}

} // namespace TitlePicture

#endif
