// The screen's real pixel size for the resolution list's native entry (System::NativeSize).
// One function per platform; false = the platform cannot tell (the list then uses the
// desktop's pixel size).
#include <SDL2/SDL.h>
#include <cstdio>
#include <string>
#include "../display_modes.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#endif

namespace System
{

#if defined(__APPLE__)
bool AppleScreenName(unsigned int did, std::string *name);                       // system/display_apple.mm

// the CoreGraphics display under the centre of SDL's display `display`
static bool AppleDisplayId(int display, CGDirectDisplayID *id)
{
    SDL_Rect b;
    if ( SDL_GetDisplayBounds(display, &b) != 0 )
        return false;
    uint32_t count = 0;
    return CGGetDisplaysWithPoint(CGPointMake(b.x + b.w / 2.0, b.y + b.h / 2.0), 1, id, &count) == kCGErrorSuccess &&
           count >= 1;
}
#endif

// The display's name as the system shows it. macOS: NSScreen's name (SDL 2 has only the display's number there on
// Apple silicon). Elsewhere false: SDL's own name is the one.
bool PlatformDisplayName(int display, std::string *name)
{
#if defined(__APPLE__)
    CGDirectDisplayID id = 0;
    return AppleDisplayId(display, &id) && AppleScreenName(id, name);
#else
    (void)display; (void)name;
    return false;
#endif
}

#if defined(_WIN32)
// The panel's preferred mode (Windows display configuration: the target's preferred mode),
// for the GDI display name dev (DISPLAY1 and so on); false when Windows does not say.
static bool WinPreferredMode(const wchar_t *dev, int *w, int *h)
{
    typedef LONG (WINAPI *PfnSizes)(UINT32, UINT32 *, UINT32 *);
    typedef LONG (WINAPI *PfnQuery)(UINT32, UINT32 *, DISPLAYCONFIG_PATH_INFO *, UINT32 *, DISPLAYCONFIG_MODE_INFO *,
                                     DISPLAYCONFIG_TOPOLOGY_ID *);
    typedef LONG (WINAPI *PfnInfo)(DISPLAYCONFIG_DEVICE_INFO_HEADER *);
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if ( !u )
        return false;
    PfnSizes sizes = (PfnSizes)(void *)GetProcAddress(u, "GetDisplayConfigBufferSizes");
    PfnQuery query = (PfnQuery)(void *)GetProcAddress(u, "QueryDisplayConfig");
    PfnInfo info = (PfnInfo)(void *)GetProcAddress(u, "DisplayConfigGetDeviceInfo");
    if ( !sizes || !query || !info )
        return false;   // before Windows 7
    UINT32 np = 0, nm = 0;
    if ( sizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS || !np )
        return false;
    DISPLAYCONFIG_PATH_INFO *paths = new DISPLAYCONFIG_PATH_INFO[np];
    DISPLAYCONFIG_MODE_INFO *modes = new DISPLAYCONFIG_MODE_INFO[nm ? nm : 1];
    bool found = false;
    if ( query(QDC_ONLY_ACTIVE_PATHS, &np, paths, &nm, modes, NULL) == ERROR_SUCCESS )
        for (UINT32 i = 0; i < np && !found; i++)
        {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME src;
            ZeroMemory(&src, sizeof(src));
            src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            src.header.size = sizeof(src);
            src.header.adapterId = paths[i].sourceInfo.adapterId;
            src.header.id = paths[i].sourceInfo.id;
            if ( info(&src.header) != ERROR_SUCCESS || wcscmp(src.viewGdiDeviceName, dev) )
                continue;
            DISPLAYCONFIG_TARGET_PREFERRED_MODE pm;
            ZeroMemory(&pm, sizeof(pm));
            pm.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_PREFERRED_MODE;
            pm.header.size = sizeof(pm);
            pm.header.adapterId = paths[i].targetInfo.adapterId;
            pm.header.id = paths[i].targetInfo.id;
            if ( info(&pm.header) == ERROR_SUCCESS && pm.width > 0 && pm.height > 0 )
            {
                *w = (int)pm.width;
                *h = (int)pm.height;
                found = true;
            }
        }
    delete[] paths;
    delete[] modes;
    return found;
}

// The native entry for display dev (DisplayModes::WindowsNative): the panel's preferred mode,
// else its largest listed mode, else the current one, but never more than the current desktop
// mode: the game draws full screen borderless at the desktop mode, so a panel whose desktop is
// set lower (a 4K panel at 2560x1440) can only be drawn at that. Physical pixels throughout
// (the display settings are never scaled for a game that is not DPI aware).
static bool WinNative(const wchar_t *dev, int *w, int *h, bool log)
{
    DEVMODEW dm;
    ZeroMemory(&dm, sizeof(dm));
    dm.dmSize = sizeof(dm);
    DisplayModes::Size cur, largest, pref;
    if ( EnumDisplaySettingsW(dev, ENUM_CURRENT_SETTINGS, &dm) )
        cur = DisplayModes::Size((int)dm.dmPelsWidth, (int)dm.dmPelsHeight);
    for (DWORD i = 0; ; i++)
    {
        ZeroMemory(&dm, sizeof(dm));
        dm.dmSize = sizeof(dm);
        if ( !EnumDisplaySettingsW(dev, i, &dm) )
            break;
        if ( (int)dm.dmPelsWidth * (int)dm.dmPelsHeight > largest.w * largest.h )
            largest = DisplayModes::Size((int)dm.dmPelsWidth, (int)dm.dmPelsHeight);
    }
    int pw = 0, ph = 0;
    if ( WinPreferredMode(dev, &pw, &ph) )
        pref = DisplayModes::Size(pw, ph);
    const DisplayModes::Size n = DisplayModes::WindowsNative(pref, largest, cur);
    if ( log )
        printf("display: panel preferred %dx%d, largest mode %dx%d, desktop %dx%d -> native entry %dx%d\n", pref.w, pref.h,
               largest.w, largest.h, cur.w, cur.h, n.w, n.h);
    if ( !n.Valid() )
        return false;
    *w = n.w;
    *h = n.h;
    return true;
}
#endif

// Windows, before SDL starts: display `display` in SDL's order (the primary display first,
// then the others as Windows lists them), its native entry and the number of displays.
bool PlatformNativeSizeEarly(int display, int *w, int *h, int *count)
{
#if defined(_WIN32)
    *count = 0;
    bool got = false;
    for (int pass = 0; pass < 2; pass++)
        for (DWORD a = 0; ; a++)
        {
            DISPLAY_DEVICEW dd;
            ZeroMemory(&dd, sizeof(dd));
            dd.cb = sizeof(dd);
            if ( !EnumDisplayDevicesW(NULL, a, &dd, 0) )
                break;
            if ( !(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) )
                continue;
            const bool primary = (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0;
            if ( primary != (pass == 0) )
                continue;
            if ( *count == display )
                got = WinNative(dd.DeviceName, w, h, false);
            (*count)++;
        }
    return got;
#else
    (void)display; (void)w; (void)h; (void)count;
    return false;
#endif
}

// Windows: the DPI awareness this process has now.
const char *PlatformDpiAwareness()
{
#if defined(_WIN32)
    typedef void *(WINAPI *PfnGetCtx)(void);
    typedef int (WINAPI *PfnAw)(void *);
    HMODULE u = GetModuleHandleW(L"user32.dll");
    PfnGetCtx getCtx = u ? (PfnGetCtx)(void *)GetProcAddress(u, "GetThreadDpiAwarenessContext") : NULL;
    PfnAw aw = u ? (PfnAw)(void *)GetProcAddress(u, "GetAwarenessFromDpiAwarenessContext") : NULL;
    typedef BOOL (WINAPI *PfnEq)(void *, void *);
    PfnEq eq = u ? (PfnEq)(void *)GetProcAddress(u, "AreDpiAwarenessContextsEqual") : NULL;
    if ( !getCtx || !aw )
        return "unknown (before Windows 10)";
    void *ctx = getCtx();
    if ( eq && eq(ctx, (void *)(INT_PTR)-4) )   // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        return "per-monitor v2";
    switch ( aw(ctx) )
    {
    case 0: return "not DPI aware";
    case 1: return "system aware";
    case 2: return "per-monitor";
    default: return "unknown";
    }
#else
    return "n/a";
#endif
}

// Windows: the display runs above 96 dpi (a scaled desktop). Only meaningful once the game is
// DPI aware (a game that is not reports 96 everywhere; its scaled desktop shows as a desktop
// smaller than the native size instead, see NativeNeedsPixels).
bool PlatformDisplayScaled(int display)
{
#if defined(_WIN32)
    float ddpi = 0, hdpi = 0, vdpi = 0;
    return SDL_GetDisplayDPI(display, &ddpi, &hdpi, &vdpi) == 0 && hdpi > 96.5f;
#else
    (void)display;
    return false;
#endif
}

bool PlatformNativeSize(int display, int *w, int *h)
{
#if defined(__ANDROID__)
    (void)display; (void)w; (void)h;
    return false;
#elif defined(_WIN32)
    // See WinNative: the monitor under the display's centre.
    SDL_Rect b;
    if ( SDL_GetDisplayBounds(display, &b) != 0 )
        return false;
    POINT pt;
    pt.x = b.x + b.w / 2;
    pt.y = b.y + b.h / 2;
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONULL);
    if ( !mon )
        return false;
    MONITORINFOEXW mi;
    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if ( !GetMonitorInfoW(mon, (MONITORINFO *)&mi) )
        return false;
    return WinNative(mi.szDevice, w, h, true);
#elif defined(__APPLE__)
    // The panel's own mode: of the display's modes at one pixel per point (the list that
    // also shows the duplicate low-resolution ones), the one flagged native, else the
    // largest. A Retina desktop "looks like" a smaller size in window units; this is the
    // panel itself (3456x2234 on a 16-inch Mac laptop whatever its scaling).
    CGDirectDisplayID id = 0;
    if ( !AppleDisplayId(display, &id) )
        return false;
    const void *keys[1] = {kCGDisplayShowDuplicateLowResolutionModes};
    const void *vals[1] = {kCFBooleanTrue};
    CFDictionaryRef opts = CFDictionaryCreate(kCFAllocatorDefault, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks,
                                              &kCFTypeDictionaryValueCallBacks);
    CFArrayRef modes = CGDisplayCopyAllDisplayModes(id, opts);
    if ( opts )
        CFRelease(opts);
    if ( !modes )
        return false;
    const uint32_t kNativeFlag = 0x02000000; // kDisplayModeNativeFlag (IOKit/graphics/IOGraphicsTypes.h)
    int bw = 0, bh = 0;
    bool flagged = false;
    for (CFIndex i = 0, n = CFArrayGetCount(modes); i < n; i++)
    {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
        const int pw = (int)CGDisplayModeGetPixelWidth(m), ph = (int)CGDisplayModeGetPixelHeight(m);
        if ( pw != (int)CGDisplayModeGetWidth(m) || pw < ph )
            continue;   // only one pixel per point, landscape
        if ( CGDisplayModeGetIOFlags(m) & kNativeFlag )
        {
            if ( !flagged || pw > bw )
            {
                bw = pw;
                bh = ph;
            }
            flagged = true;
        }
        else if ( !flagged && pw > bw )
        {
            bw = pw;
            bh = ph;
        }
    }
    CFRelease(modes);
    if ( bw <= 0 || bh <= 0 )
        return false;
    *w = bw;
    *h = bh;
    return true;
#else
    // Linux / BSD: the display's largest mode (SDL lists them largest first); X11 desktops
    // are in pixels already, Wayland lists the output's own mode.
    SDL_DisplayMode dm;
    if ( SDL_GetNumDisplayModes(display) < 1 || SDL_GetDisplayMode(display, 0, &dm) != 0 || dm.w <= 0 || dm.h <= 0 )
        return false;
    *w = dm.w;
    *h = dm.h;
    return true;
#endif
}

}
