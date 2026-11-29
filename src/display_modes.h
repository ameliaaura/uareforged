#ifndef DISPLAY_MODES_H_INCLUDED
#define DISPLAY_MODES_H_INCLUDED

#include <algorithm>
#include <cstdio>
#include <vector>

// The resolution list (Options > Display and compatibility) as plain sizes: header only, no
// game or SDL headers, so tests/display_modes_test.cpp can drive it with any screen. The
// engine (GFXEngine::RebuildModeList) fills Input from SDL and the platform, and turns each
// entry into a GfxMode.
//
// Sizes:
//   desktop     the desktop in window units (SDL's desktop mode; UA_DESKTOP_SIZE in tests)
//   pixelRatio  drawable pixels per window unit of this window (2 on a Retina display with
//               high-DPI on, 1 elsewhere and on Windows)
//   native      the screen's real pixel size when the platform can tell it (the panel's own
//               mode on macOS, the desktop in physical pixels on Windows), 0 x 0 when not
//   the limit   no entry is larger than the screen: the native size when known (or the
//               desktop when it is larger still), else the desktop in pixels
//               (desktop x pixelRatio). With a high-DPI drawable the desktop in pixels
//               always counts too (a scaled Mac desktop's backing, 4112x2658 on a 3456x2234
//               panel, as earlier versions offered), so no size offered before disappears.
//
// The list: the fixed sizes below that fit the limit, the desktop size (always), its pixel
// size on a high-DPI drawable (when it fits), the native size, the display's own modes that
// fit (no tiny or portrait ones), then the additional modes from the settings (never
// limited). Each size once (the first wins), largest first. The entry equal to the native
// size (or, when the platform cannot tell it, the desktop's pixel size) is marked native.
namespace DisplayModes
{

struct Size
{
    int w = 0, h = 0;
    Size() {}
    Size(int w_, int h_) : w(w_), h(h_) {}
    bool Valid() const { return w > 0 && h > 0; }
    bool operator==(const Size &o) const { return w == o.w && h == o.h; }
    bool operator!=(const Size &o) const { return !(*this == o); }
    bool FitsIn(const Size &l) const { return w <= l.w && h <= l.h; }
};

enum Source { SRC_FIXED = 0, SRC_DESKTOP, SRC_DESKTOP_PX, SRC_NATIVE, SRC_DISPLAY, SRC_EXTRA };

struct Entry
{
    Size size;
    int source = SRC_FIXED;
    bool native = false;
};

struct Input
{
    bool hasDesktop = false;
    Size desktop;
    float pixelRatio = 1.0f;
    Size native;
    std::vector<Size> displayModes;
    std::vector<Size> extra;
};

// The classic list plus the common 16:10, ultrawide and super-ultrawide sizes.
static const int kFixedCount = 22;
static const int kFixed[kFixedCount][2] =
{
    {640, 480},     {800, 600},     {1024, 768},    {1280, 1024},
    {1440, 1050},   {1600, 1200},   {720, 480},     {852, 480},
    {1280, 720},    {1366, 768},    {1600, 900},    {1920, 1080},
    {1920, 1200},   {2560, 1080},   {2560, 1440},   {3440, 1440},
    {3840, 2160},   {1680, 1050},   {2560, 1600},   {3840, 1600},
    {5120, 1440},   {5120, 2160}
};

// The desktop in drawable pixels (the desktop itself unless the drawable is high-DPI).
inline Size DesktopPixels(const Input &in)
{
    if ( !in.hasDesktop )
        return Size();
    if ( in.pixelRatio > 1.0f )
        return Size((int)(in.desktop.w * in.pixelRatio + 0.5f), (int)(in.desktop.h * in.pixelRatio + 0.5f));
    return in.desktop;
}

// The size marked native: the platform's answer, else the desktop's pixel size (even, as
// that entry is listed). 0 x 0 without a desktop.
inline Size NativeSize(const Input &in)
{
    if ( !in.hasDesktop )
        return Size();
    if ( in.native.Valid() )
        return in.native;
    const Size px = DesktopPixels(in);
    if ( px != in.desktop )
        return Size(px.w & ~1, px.h & ~1);
    return px;
}

// The largest size the list offers (0 x 0 = no limit: no desktop known).
inline Size Limit(const Input &in)
{
    if ( !in.hasDesktop )
        return Size();
    const Size px = DesktopPixels(in);
    if ( in.native.Valid() )
        return Size(std::max(std::max(in.native.w, in.desktop.w), px.w), std::max(std::max(in.native.h, in.desktop.h), px.h));
    return px;
}

// Largest first (width, then height), as the list always was.
inline bool LargerFirst(const Entry &a, const Entry &b)
{
    return a.size.w > b.size.w || (a.size.w == b.size.w && a.size.h > b.size.h);
}

inline std::vector<Entry> Build(const Input &in)
{
    std::vector<Entry> out;
    const Size limit = Limit(in);
    const Size native = NativeSize(in);
    auto add = [&](Size s, int src) {
        if ( !s.Valid() )
            return;
        for (const Entry &e : out)
            if ( e.size == s )
                return;
        Entry e;
        e.size = s;
        e.source = src;
        e.native = in.hasDesktop && s == native;
        out.push_back(e);
    };
    auto fits = [&](Size s) { return !limit.Valid() || s.FitsIn(limit); };

    for (int i = 0; i < kFixedCount; i++)
    {
        const Size s(kFixed[i][0], kFixed[i][1]);
        if ( fits(s) )
            add(s, SRC_FIXED);
    }
    if ( in.hasDesktop )
    {
        add(in.desktop, SRC_DESKTOP);   // always a valid logical mode
        const Size px = DesktopPixels(in);
        if ( px != in.desktop )
        {
            const Size even(px.w & ~1, px.h & ~1);
            if ( fits(even) )
                add(even, SRC_DESKTOP_PX);
        }
        if ( native.Valid() && fits(native) )
            add(native, SRC_NATIVE);
    }
    for (const Size &m : in.displayModes)
    {
        if ( m.w < 640 || m.h < 480 || m.w < m.h )
            continue;
        if ( fits(m) )
            add(m, SRC_DISPLAY);
    }
    for (const Size &m : in.extra)
        add(m, SRC_EXTRA);

    std::stable_sort(out.begin(), out.end(), LargerFirst);
    return out;
}

// Choosing the native entry wants the screen's real pixels in the drawable, which on a
// scaled desktop (Retina, Windows at 125 % or more) takes a high-DPI drawable (macOS, Linux)
// or a DPI-aware game (Windows) from the next start: true when the native size is larger
// than the desktop in window units.
inline bool NativeNeedsPixels(const Input &in)
{
    const Size n = NativeSize(in);
    return in.hasDesktop && n.Valid() && (n.w > in.desktop.w || n.h > in.desktop.h);
}

// Windows: what the native entry is. The game draws full screen borderless at the desktop
// mode, so it can never draw more pixels than the current desktop mode has: the panel's
// preferred mode (or, unknown, its largest listed mode) is the native entry only while the
// desktop is set to it; a 4K panel whose desktop is set to 2560x1440 gets 2560x1440 marked.
inline Size WindowsNative(Size preferred, Size largest, Size current)
{
    const Size panel = preferred.Valid() ? preferred : (largest.Valid() ? largest : current);
    if ( !current.Valid() )
        return panel;
    return panel == current ? panel : current;
}

// The native choice ("nativepixels" in the display settings: the size and the display it
// was chosen on). At start, before the window opens, it applies only when that display
// still exists and its native size is still that size (an undocked laptop, another
// monitor: no effect).
inline bool NativeStartApplies(Size stored, int storedDisplay, int displays, Size nativeOfThatDisplay)
{
    return stored.Valid() && storedDisplay >= 0 && storedDisplay < displays && stored == nativeOfThatDisplay;
}

enum NativeAction { NATIVE_KEEP = 0, NATIVE_SET, NATIVE_CLEAR };

// The resolution list: a row the player chose, as opposed to opening and closing the list.
// A click on a row is a choice (also the row already in use); Enter is one only when the
// highlight was moved since the list opened (Enter on the default highlight changes nothing).
inline bool RowChosen(bool clickedRow, int highlightAtOpen, int highlightNow)
{
    return clickedRow || highlightNow != highlightAtOpen;
}

// Options OK. Only a row the player chose counts (RowChosen, or a changed size). The native
// row is stored when the screen is scaled (its pixels need the switch: needsPixels, or
// Windows reports a DPI above 100 % for that display); any other row, or a native row of an
// unscaled screen, clears it.
inline int NativeAfterOk(bool chosen, bool pickedNative, bool needsPixels, bool displayScaled)
{
    if ( !chosen )
        return NATIVE_KEEP;
    return (pickedNative && (needsPixels || displayScaled)) ? NATIVE_SET : NATIVE_CLEAR;
}

// The HIGH-DPI row (macOS, Linux): it shows ON while the drawable is high-DPI, whichever
// switch asked for it; the player turning it OFF clears the native choice too.
inline int NativeAfterHighDpiRow(bool shownOn, bool nowOn)
{
    return (shownOn && !nowOn) ? NATIVE_CLEAR : NATIVE_KEEP;
}

// A profile save: a choice that did not apply at this start, or whose size is not the
// profile's resolution (another profile, a fallback), is cleared; one made in this session
// is kept (it applies from the next start).
// A choice that is dormant only because the MONITOR row opened the game on another display (monitor_choice.h
// NativeDormant) is kept: it applies again when the game opens on its display.
inline bool NativeClearOnSave(bool stored, bool setThisSession, bool appliedAtStart, Size storedSize, Size profileMode,
                              bool dormantForMonitor = false)
{
    if ( !stored || setThisSession || dormantForMonitor )
        return false;
    return !appliedAtStart || storedSize != profileMode;
}

// The size the frame is drawn at (0 x 0 = the drawable itself). The native entry on a
// drawable larger than it (a scaled Mac desktop's backing: 4112x2658 for a 3456x2234
// panel) is drawn at the native size and shown scaled to the drawable, so the cost is the
// panel's. A high-DPI drawable that only the native choice asked for, with another size in
// use (a stale choice), is drawn at window-unit size: no extra cost.
inline Size RenderSize(Size drawable, Size mode, bool modeIsNative, bool pixelsOnlyForNative, float ratio)
{
    if ( !drawable.Valid() )
        return Size();
    if ( modeIsNative && mode.Valid() && (drawable.w > mode.w || drawable.h > mode.h) )
        return Size(std::min(mode.w, drawable.w), std::min(mode.h, drawable.h));
    if ( pixelsOnlyForNative && !modeIsNative && ratio > 1.0f )
        return Size((int)(drawable.w / ratio + 0.5f), (int)(drawable.h / ratio + 0.5f));
    return Size();
}

// A window (outer frame at x,y, w x h) kept inside a display's usable area: its position
// unchanged when it fits, else moved the least so it does, never left of or above the area's
// origin. True when it moves.
inline bool PlaceInArea(int x, int y, int w, int h, int ax, int ay, int aw, int ah, int *nx, int *ny)
{
    int px = x, py = y;
    if ( px + w > ax + aw )
        px = ax + aw - w;
    if ( py + h > ay + ah )
        py = ay + ah - h;
    if ( px < ax )
        px = ax;
    if ( py < ay )
        py = ay;
    *nx = px;
    *ny = py;
    return px != x || py != y;
}

// "WxH@D" (the display settings' nativepixels value); false for "0", empty or anything else.
inline bool ParseNativeChoice(const char *v, Size *size, int *display)
{
    int w = 0, h = 0, d = -1;
    if ( !v || sscanf(v, "%dx%d@%d", &w, &h, &d) != 3 || w <= 0 || h <= 0 || d < 0 )
        return false;
    *size = Size(w, h);
    *display = d;
    return true;
}

}

#endif
