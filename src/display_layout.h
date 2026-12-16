#ifndef DISPLAY_LAYOUT_H_INCLUDED
#define DISPLAY_LAYOUT_H_INCLUDED

#include <algorithm>
#include <cmath>
#include <cstdio>

// Screen-fit settings: Aspect (Stretch / Keep 4:3 / Fill) and Interface size
// (Auto / 1x / 1.5x / 2x / 3x). Header only, no game or SDL headers, so
// tests/display_layout_test.cpp can check the maths and the profile keys.
//
// How the engine draws (system/gfx.cpp): the 3D world renders into the real
// drawable, the 2D layer (HUD, map, squad manager, shell menus) is a LOGICAL
// surface (the chosen resolution) stretched over the drawable. So the size of
// every UI element on screen is drawable / logical, and its shape is the ratio
// of the two aspects. Both settings work only on that logical size and on the
// box (part of the drawable) the frame is drawn into:
//
//   Interface size  AUTO = the chosen resolution while its height is at most 800
//                          (the classic sizes, as before); above that the factor
//                          (1 / 1.5 / 2 / 3, 4 on high-DPI) whose logical height is nearest to
//                          720..800 (AutoUiTenths), so the 1998 fixed-pixel HUD keeps
//                          about the size it has at 1280x720 whatever the screen.
//                   N    = the logical height is drawable height / N, i.e. one
//                          UI pixel is N real pixels whatever the resolution
//                          says. Never below the 1998 minimum of 640x480 (the
//                          largest size a small screen can take is used).
//   Aspect          STRETCH = as before: the logical surface covers the whole
//                             drawable whatever its shape.
//                   KEEP43  = the whole frame (3D + 2D) in a centred 4:3 box,
//                             black bars at the sides; logical size 4:3.
//                   FILL    = no bars and no stretch in a mission: the logical
//                             width follows the drawable's shape. The menus
//                             (always 4:3) stay a centred, undistorted 4:3 box.
//                   AUTO    = the player has not chosen (the default): missions as STRETCH.
//                             The menus: with the Reforged interface (HD menu paintings, TV mode
//                             off) on any screen wider than 4:3 (16:10, 16:9, 21:9 ...) they keep
//                             their 4:3 shape: a centred box the full height of the screen with the
//                             soft side fill, exactly as KEEP43 / FILL draw them. Otherwise (the
//                             1998 interface, TV mode) as before: STRETCH, except that on a screen
//                             wider than 1.8:1 (21:9, 32:9) the menus keep their 4:3 shape.
//   TV mode         (a separate switch, off by default; Off = all of the above exactly)
//                   The whole frame (3D + 2D) is drawn inside a centred safe area that keeps
//                   kTvSafePermille of the screen free on every side (TVs that crop their
//                   edges, "overscan", then still show the whole interface), and Interface
//                   size AUTO becomes the largest of kTvHundredths whose logical height stays
//                   at least 480 (the 1998 game's own screen height, which every window of
//                   the game is laid out for): a 1080p or 4K TV gets about 500 lines, 1.45x
//                   the desk size. A size picked by hand (1x .. 3x) is kept, inside the area.
// Defaults (AUTO + AUTO, TV mode off) give exactly the old logical size and box for every mode up
// to 800 high (640x480 .. 1280x720, 1366x768, 1024x768) on screens up to 16:9.
// Options shows HIGH-DPI where SDL's high-DPI drawable exists and is not already the
// default (macOS, Linux/Wayland; Windows is handled by DPI awareness, the Quest has no window).
#if !defined(_WIN32) && !defined(__ANDROID__)
#define UA_HIGHDPI_ROW 1
#else
#define UA_HIGHDPI_ROW 0
#endif
// Options shows TV MODE on every desktop build (not on Android: phones and the Quest).
#if !defined(__ANDROID__)
#define UA_TV_ROW 1
#else
#define UA_TV_ROW 0
#endif

namespace DisplayLayout
{
enum Aspect { ASPECT_STRETCH = 0, ASPECT_KEEP43 = 1, ASPECT_FILL = 2, ASPECT_AUTO = 3, ASPECT_COUNT = 4 };
enum UiSize { UISIZE_AUTO = 0, UISIZE_1X, UISIZE_1_5X, UISIZE_2X, UISIZE_3X, UISIZE_COUNT };

static const int kMinW = 640;
static const int kMinH = 480;

struct Size
{
    int w = 0, h = 0;
    Size() {}
    Size(int w_, int h_) : w(w_), h(h_) {}
    bool operator==(const Size &o) const { return w == o.w && h == o.h; }
    bool operator!=(const Size &o) const { return !(*this == o); }
};

struct Box
{
    int x = 0, y = 0, w = 0, h = 0;
    Box() {}
    Box(int x_, int y_, int w_, int h_) : x(x_), y(y_), w(w_), h(h_) {}
    bool operator==(const Box &o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};

// The UI size factor in tenths (AUTO = 0).
inline int UiSizeTenths(int s)
{
    switch ( s )
    {
    case UISIZE_1X:   return 10;
    case UISIZE_1_5X: return 15;
    case UISIZE_2X:   return 20;
    case UISIZE_3X:   return 30;
    default:          return 0;
    }
}

// Profile values (video section): "aspect = auto|stretch|keep43|fill", "uisize = auto|1|1.5|2|3".
inline const char *AspectKey(int a)
{
    return a == ASPECT_KEEP43 ? "keep43" : (a == ASPECT_FILL ? "fill" : (a == ASPECT_STRETCH ? "stretch" : "auto"));
}

inline const char *UiSizeKey(int s)
{
    switch ( s )
    {
    case UISIZE_1X:   return "1";
    case UISIZE_1_5X: return "1.5";
    case UISIZE_2X:   return "2";
    case UISIZE_3X:   return "3";
    default:          return "auto";
    }
}

inline bool KeyEq(const char *a, const char *b)
{
    if ( !a || !b )
        return false;
    for ( ; *a && *b; a++, b++ )
    {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if ( ca != cb )
            return false;
    }
    return *a == *b;
}

// Unknown or empty text = the default (AUTO: not chosen by the player).
inline int ParseAspect(const char *v)
{
    if ( KeyEq(v, "keep43") || KeyEq(v, "4:3") || KeyEq(v, "1") )
        return ASPECT_KEEP43;
    if ( KeyEq(v, "fill") || KeyEq(v, "2") )
        return ASPECT_FILL;
    if ( KeyEq(v, "stretch") || KeyEq(v, "0") )
        return ASPECT_STRETCH;
    return ASPECT_AUTO;
}

// AUTO's rule, in terms a player can predict: a screen more than 1.8 times as wide as it is high (21:9 = 2.33,
// 32:9 = 3.56) is wide; 16:9 (1.78, also 1366x768) and anything narrower stretch as before.
static const int kWideW = 9, kWideH = 5;   // 1.8
inline bool WiderThan16x9(Size drawable)
{
    return drawable.w > 0 && drawable.h > 0 && (long long)drawable.w * kWideH > (long long)drawable.h * kWideW;
}

// Wider than 4:3 by more than the one pixel FrameBox ignores (16:10, 16:9 and wider; 5:4 and 4:3 are not).
inline bool WiderThan4x3(Size drawable)
{
    return drawable.w > 0 && drawable.h > 0 && drawable.w > (int)(drawable.h * 4.0 / 3.0 + 0.5) + 1;
}

// The aspect in force: AUTO becomes STRETCH, or KEEP43 for the menus on a screen wider than 16:9
// (their layout and art are 4:3; KEEP43 and FILL draw the menus the same way). menus43 (the Reforged look
// this run started with, GfxSettings::StartLookReforged, whatever the interface sharpness rows say; in TV mode
// too, where FrameBox fits the box inside the safe area): the menus keep 4:3 on any screen wider than 4:3.
// Missions never change. Any other choice as it is.
inline int EffectiveAspect(int aspect, Size drawable, bool mission, bool menus43 = false)
{
    if ( aspect != ASPECT_AUTO )
        return aspect;
    if ( mission )
        return ASPECT_STRETCH;
    return (WiderThan16x9(drawable) || (menus43 && WiderThan4x3(drawable))) ? ASPECT_KEEP43 : ASPECT_STRETCH;
}

inline int ParseUiSize(const char *v)
{
    if ( KeyEq(v, "1") || KeyEq(v, "1x") )
        return UISIZE_1X;
    if ( KeyEq(v, "1.5") || KeyEq(v, "1.5x") )
        return UISIZE_1_5X;
    if ( KeyEq(v, "2") || KeyEq(v, "2x") )
        return UISIZE_2X;
    if ( KeyEq(v, "3") || KeyEq(v, "3x") )
        return UISIZE_3X;
    return UISIZE_AUTO;
}

// Interface size AUTO: the factor (tenths) for a mission at mode (the chosen resolution)
// on a drawable of drawableH pixels. 0 = the mode itself (modes up to kAutoKeepH high:
// the classic sizes, unchanged). Above it: of 1x / 1.5x / 2x / 3x / 4x the one whose
// logical height (drawableH / factor) is nearest to kAutoLowH..kAutoHighH; a tie takes the
// smaller factor (more room). 1080 -> 1.5x (720), 1329 -> 2x (664), 1440 -> 2x (720),
// 2160 -> 3x (720), 1200 -> 1.5x (800), 900 -> 1x. 4x is AUTO's only (Options offers up
// to 3x): a high-DPI drawable of a large desktop (2658 = 2 x 1329, 5K 2880) gets the same
// interface size as without high-DPI.
static const int kAutoKeepH = 800;
static const int kAutoLowH = 720;
static const int kAutoHighH = 800;

inline int AutoUiTenths(int modeH, int drawableH)
{
    if ( modeH <= kAutoKeepH || drawableH <= 0 )
        return 0;
    static const int kTenths[5] = {10, 15, 20, 30, 40};
    int best = 10;
    double bestD = 1e9;
    for (int t : kTenths)
    {
        const double h = drawableH * 10.0 / t;
        const double d = h < kAutoLowH ? kAutoLowH - h : (h > kAutoHighH ? h - kAutoHighH : 0.0);
        if ( d < bestD - 1e-9 )
        {
            best = t;
            bestD = d;
        }
    }
    return best;
}

// TV mode. The safe area: kTvSafePermille (per mille of each side's length) kept free on
// every edge, in whole even pixels; never smaller than 640x480 (a tiny window keeps all of it).
static const int kTvSafePermille = 40;

inline Box TvSafeArea(Size drawable)
{
    if ( drawable.w <= 0 || drawable.h <= 0 )
        return Box(0, 0, drawable.w, drawable.h);
    int mx = (drawable.w * kTvSafePermille / 1000) & ~1;
    int my = (drawable.h * kTvSafePermille / 1000) & ~1;
    if ( drawable.w - 2 * mx < kMinW )
        mx = std::max(0, (drawable.w - kMinW) / 2);
    if ( drawable.h - 2 * my < kMinH )
        my = std::max(0, (drawable.h - kMinH) / 2);
    return Box(mx, my, drawable.w - 2 * mx, drawable.h - 2 * my);
}

// TV mode's interface factor (hundredths) for an area areaH pixels high: the largest of
// kTvHundredths whose logical height (rounded down to even, as Logical does) is at least
// kMinH; 1x when even that does not fit. 1080p: area 996 -> 2x (498 lines); 4K: 1988 ->
// 4x (496); 720p: 664 -> 1.25x (530); 1440p: 1328 -> 2.5x (530); 1200: 1104 -> 2x (552).
// Steps of whole or half pixels (1.25 only where 1.5 does not fit), so the 1998 art keeps
// even pixel rows where it can.
static const int kTvHundredths[10] = {100, 125, 150, 200, 250, 300, 400, 500, 600, 800};

inline int TvUiHundredths(int areaH)
{
    int best = 100;
    for (int f : kTvHundredths)
    {
        const int h = (int)(areaH * 100.0 / f + 0.5) & ~1;
        if ( h >= kMinH )
            best = f;
    }
    return best;
}

// Profile value (video section): "tvmode = on|off"; unknown or empty = off.
inline const char *TvModeKey(bool on) { return on ? "on" : "off"; }

inline bool ParseTvMode(const char *v)
{
    return KeyEq(v, "on") || KeyEq(v, "1") || KeyEq(v, "yes");
}

inline int NextAspect(int a) { return (a + 1) % ASPECT_COUNT; }
inline int NextUiSize(int s) { return (s + 1) % UISIZE_COUNT; }

inline int RoundEven(double v)
{
    int i = (int)(v + 0.5);
    return i & ~1;
}

// The logical 2D size. mode = the chosen resolution, drawable = the real pixels.
// mission = false for the menus (they keep the chosen mode, 640x480 by default:
// their layout and art are 4:3; only the box changes). tv = TV mode (see the top):
// the size comes from the safe area, and AUTO uses TvUiHundredths.
inline Size Logical(Size mode, Size drawable, int aspect, int uiSize, bool mission, bool tv = false)
{
    if ( !mission || mode.w <= 0 || mode.h <= 0 )
        return mode;
    aspect = EffectiveAspect(aspect, drawable, mission);

    if ( drawable.w <= 0 || drawable.h <= 0 )
        drawable = mode;
    if ( tv )
    {
        const Box a = TvSafeArea(drawable);
        drawable = Size(a.w, a.h);
    }

    int hundredths = UiSizeTenths(uiSize) * 10;
    if ( hundredths == 0 )
        hundredths = tv ? TvUiHundredths(drawable.h)
                        : AutoUiTenths(mode.h, drawable.h) * 10;     // AUTO: 0 = the mode itself
    if ( aspect == ASPECT_STRETCH && hundredths == 0 )
        return mode;                                   // the old behaviour, exactly

    int h = hundredths ? RoundEven(drawable.h * 100.0 / hundredths) : mode.h;
    if ( h < kMinH )
        h = kMinH;

    double ar;
    if ( aspect == ASPECT_KEEP43 )
        ar = 4.0 / 3.0;
    else if ( aspect == ASPECT_FILL )
        ar = (double)drawable.w / (double)drawable.h;
    else
        ar = (double)mode.w / (double)mode.h;

    // Both minima, keeping the shape: a narrow screen (5:4) that would go below 640
    // wide grows the height instead of getting a squashed 640x480 (Fill = no bars).
    int w = RoundEven(h * ar);
    if ( w < kMinW )
    {
        w = kMinW;
        h = RoundEven(kMinW / ar);
        if ( h < kMinH )
            h = kMinH;
    }
    return Size(w, h);
}

// The largest logical size whose UI backing surface (logical x backing scale) fits the
// GPU's texture limit and a memory budget at scale 2 with a UI pack (the dirty-tile path
// needs scale >= 2) or at 1x without one: a size above it is shrunk, keeping its shape,
// so a huge mode gets a slightly larger interface instead of no interface.
// maxTex <= 0 or budget == 0: no limit.
inline Size CapLogicalForBacking(Size logical, int wantScale, int maxTex, long long budget)
{
    if ( logical.w <= 0 || logical.h <= 0 )
        return logical;
    // 2x with a UI pack (the dirty-tile path needs it), else the classic 1x surface; the
    // 1x case is clamped too (a 1x surface wider than the texture limit is just as invalid)
    const int s = wantScale >= 2 ? 2 : 1;
    double f = 1.0;
    if ( maxTex > 0 )
    {
        f = std::min(f, (double)maxTex / ((double)logical.w * s));
        f = std::min(f, (double)maxTex / ((double)logical.h * s));
    }
    if ( budget > 0 )
    {
        const double bytes = (double)logical.w * logical.h * s * s * 4.0;
        if ( bytes > (double)budget )
            f = std::min(f, std::sqrt((double)budget / bytes));
    }
    if ( f >= 1.0 )
        return logical;
    Size c((int)(logical.w * f) & ~1, (int)(logical.h * f) & ~1);
    if ( c.w < kMinW ) c.w = kMinW;
    if ( c.h < kMinH ) c.h = kMinH;
    return c;
}

// The UI backing scale used for a logical size: the wanted one (the UI pack's), lowered
// until the surface fits the texture limit and the memory budget; never below 1.
inline int BackingScale(int want, Size logical, int maxTex, long long budget)
{
    int s = want < 1 ? 1 : want;
    while ( s > 1 )
    {
        const bool texOk = maxTex <= 0 || ((long long)logical.w * s <= maxTex && (long long)logical.h * s <= maxTex);
        const bool memOk = budget <= 0 || (long long)logical.w * logical.h * s * s * 4 <= budget;
        if ( texOk && memOk )
            break;
        s--;
    }
    return s;
}

// The part of the drawable the frame (3D view, 2D layer and text) is drawn into.
// STRETCH: everything (the legacy letterbox flag still boxes the 2D layer, see
// gfx.cpp UiQuadExtent; it never moved the 3D view, so it is not part of this).
// KEEP43 / FILL: the largest centred box of the logical aspect.
// tv: the same, inside TvSafeArea instead of the whole drawable.
inline Box FrameBox(Size logical, Size drawable, int aspect, bool mission = false, bool tv = false)
{
    const Box area = tv ? TvSafeArea(drawable) : Box(0, 0, drawable.w, drawable.h);
    aspect = EffectiveAspect(aspect, drawable, mission);
    // Fill in a mission is the whole area by definition (its logical size has the
    // area's shape; after a window resize it stretches until the next mission start
    // rather than gaining bars).
    if ( aspect == ASPECT_FILL && mission )
        return area;
    if ( aspect == ASPECT_STRETCH || logical.w <= 0 || logical.h <= 0 || area.w <= 0 || area.h <= 0 )
        return area;

    const double want = (double)logical.w / (double)logical.h;
    const double have = (double)area.w / (double)area.h;
    // within half a pixel of the area's shape: no bars (a 1px bar is noise)
    if ( have > want )
    {
        int w = (int)(area.h * want + 0.5);
        if ( area.w - w <= 1 )
            return area;
        return Box(area.x + (area.w - w) / 2, area.y, w, area.h);
    }
    if ( have < want )
    {
        int h = (int)(area.w / want + 0.5);
        if ( area.h - h <= 1 )
            return area;
        return Box(area.x, area.y + (area.h - h) / 2, area.w, h);
    }
    return area;
}

// A drawable pixel inside the box (not in a bar). The pointer in a bar is outside the game's frame: a press that
// starts there, and hover there, must reach nothing (ToLogical would clamp it onto the page's edge).
inline bool InBox(int px, int py, const Box &b)
{
    return px >= b.x && py >= b.y && px < b.x + b.w && py < b.y + b.h;
}

// The box as the fraction of the drawable it covers on each axis (1 = no bars).
inline void BoxExtent(const Box &b, Size drawable, float *ex, float *ey)
{
    *ex = (drawable.w > 0 && b.w > 0) ? (float)b.w / (float)drawable.w : 1.0f;
    *ey = (drawable.h > 0 && b.h > 0) ? (float)b.h / (float)drawable.h : 1.0f;
}

// The box as GL normalised device coordinates (x right, y up), from the same integer
// origin and extent as the 3D viewport, so the 2D quads sit exactly on it.
inline void BoxNdc(const Box &b, Size drawable, float *l, float *r, float *t, float *bt)
{
    if ( drawable.w <= 0 || drawable.h <= 0 || b.w <= 0 || b.h <= 0 )
    {
        *l = -1.0f; *r = 1.0f; *t = 1.0f; *bt = -1.0f;
        return;
    }
    *l = -1.0f + 2.0f * b.x / drawable.w;
    *r = -1.0f + 2.0f * (b.x + b.w) / drawable.w;
    *t = 1.0f - 2.0f * b.y / drawable.h;
    *bt = 1.0f - 2.0f * (b.y + b.h) / drawable.h;
}

// SDL pointer position (window units) -> drawable pixel. They differ on a high-DPI
// window (2 drawable pixels per window unit on Retina); each axis on its own.
inline void WindowToDrawable(int wx, int wy, Size window, Size drawable, int *dx, int *dy)
{
    *dx = (window.w > 0 && drawable.w > 0) ? (int)((long long)wx * drawable.w / window.w) : wx;
    *dy = (window.h > 0 && drawable.h > 0) ? (int)((long long)wy * drawable.h / window.h) : wy;
}

// Drawable pixel -> logical pixel (mouse), clamped into the logical surface.
inline void ToLogical(int px, int py, const Box &b, Size logical, int *lx, int *ly)
{
    int x = b.w > 0 ? (int)((long long)(px - b.x) * logical.w / b.w) : px;
    int y = b.h > 0 ? (int)((long long)(py - b.y) * logical.h / b.h) : py;
    if ( x < 0 ) x = 0;
    if ( y < 0 ) y = 0;
    if ( x >= logical.w ) x = logical.w - 1;
    if ( y >= logical.h ) y = logical.h - 1;
    *lx = x;
    *ly = y;
}

// Downgrade safety. 0.8.5 and older only accept a ";#!gfxmode" that is in THEIR mode
// list (the 17 classic sizes up to the desktop, plus the desktop) and drop the windowed
// flag with an unknown size. So the profile keeps a size they know in ";#!gfxmode" and
// the exact one in ";#!gfxmode2", a key they skip.
static const int kLegacyModes[17][2] = {
    {640, 480}, {800, 600}, {1024, 768}, {1280, 1024}, {1440, 1050}, {1600, 1200}, {720, 480}, {852, 480},
    {1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {1920, 1200}, {2560, 1080}, {2560, 1440}, {3440, 1440},
    {3840, 2160} };

// The size an older build would accept for mode (w x h) on a desktop of desk (window
// units): the mode itself if it is one of theirs, else the largest of theirs that fits
// inside it, else 640x480.
inline Size LegacyMode(Size mode, Size desk)
{
    auto known = [&](int w, int h) {
        if ( desk.w > 0 && w == desk.w && h == desk.h )
            return true;
        for (const auto &m : kLegacyModes)
            if ( m[0] == w && m[1] == h && (desk.w <= 0 || (w <= desk.w && h <= desk.h)) )
                return true;
        return false;
    };
    if ( known(mode.w, mode.h) )
        return mode;
    Size best(640, 480);
    long long bestA = 0;
    auto consider = [&](int w, int h) {
        if ( w <= mode.w && h <= mode.h && known(w, h) && (long long)w * h > bestA )
        {
            best = Size(w, h);
            bestA = (long long)w * h;
        }
    };
    for (const auto &m : kLegacyModes)
        consider(m[0], m[1]);
    if ( desk.w > 0 )
        consider(desk.w, desk.h);
    return best;
}

// The legacy "videomode" value ((w << 12) | h: 12 bits each, 1998 and every older build): a size that does not
// fit (5120 wide reads back as 1024) is written as the legacy size older builds would use instead.
inline int LegacyVideomode(Size mode, Size desk)
{
    Size m = mode;
    if ( m.w <= 0 || m.h <= 0 || m.w > 4095 || m.h > 4095 )
        m = LegacyMode(mode, desk);
    if ( m.w > 4095 || m.h > 4095 )
        m = LegacyMode(mode, Size());  // the desktop itself is too wide: the largest classic size inside it
    if ( m.w > 4095 || m.h > 4095 )
        m = Size(kMinW, kMinH);
    return (m.w << 12) | m.h;
}

// The profile's resolution lines (video section): legacy + exact.
inline void ModeLines(Size mode, bool windowed, Size desk, char *legacy, char *exact, size_t n)
{
    const Size l = LegacyMode(mode, desk);
    snprintf(legacy, n, ";#!gfxmode = %d_%d_%d", l.w, l.h, windowed ? 1 : 0);
    snprintf(exact, n, ";#!gfxmode2 = %d_%d_%d", mode.w, mode.h, windowed ? 1 : 0);
}
}

#endif
