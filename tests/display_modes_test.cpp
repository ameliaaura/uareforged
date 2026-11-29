// The resolution list (src/display_modes.h): which sizes a screen is offered, which one is
// marked native, for 1080p, 1440p, 4K, 3440x1440 and a 16-inch Mac laptop panel at desktop
// scaling 100 %, 125 %, 150 % and 200 %, as macOS, Windows and Linux report them; the native
// choice's rules (start, Options OK, the HIGH-DPI row, profile saves) and the size a frame is
// drawn at. Expected values are written out or worked out here, never taken from the code
// under test. No SDL:
//   c++ -std=c++14 -Wall -Isrc tests/display_modes_test.cpp -o display_modes_test && ./display_modes_test
#include "display_modes.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace DisplayModes;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, (what).c_str(), #cond); failures++; } } while (0)

static std::string Str(Size s)
{
    return std::to_string(s.w) + "x" + std::to_string(s.h);
}

static int Count(const std::vector<Entry> &l, Size s)
{
    int n = 0;
    for (const Entry &e : l)
        n += e.size == s;
    return n;
}

static const Entry *Find(const std::vector<Entry> &l, Size s)
{
    for (const Entry &e : l)
        if ( e.size == s )
            return &e;
    return nullptr;
}

static bool Fits(Size s, Size l)
{
    return s.w <= l.w && s.h <= l.h;
}

// What a physical display lists (SDL's display modes in pixels on Windows / X11): the panel
// and the usual smaller modes, plus a portrait and a tiny one that the list leaves out.
static std::vector<Size> PhysicalModes(Size panel)
{
    std::vector<Size> all = {panel, {3840, 2160}, {3440, 1440}, {2560, 1440}, {2560, 1080}, {1920, 1080},
                             {1680, 1050}, {1600, 900}, {1280, 1024}, {1280, 720}, {1024, 768},
                             {800, 600}, {640, 480}, {1080, 1920}, {320, 200}};
    std::vector<Size> out;
    for (Size s : all)
        if ( Fits(s, panel) || s.w < s.h || s.w < 640 )
            out.push_back(s);
    return out;
}

// How each platform describes a screen with `panel` real pixels at desktop scaling `scale`.
enum Kind
{
    WIN_UNAWARE,   // Windows, the game not DPI aware (as it starts by default): desktop in scaled units, ratio 1,
                   // native = the desktop mode in physical pixels (the panel: the desktop is set to it)
    WIN_AWARE,     // Windows after the native entry was chosen: everything in pixels
    HIDPI_ON,      // macOS / Wayland with a high-DPI drawable: units + pixel ratio, native known
    HIDPI_OFF,     // macOS without a high-DPI drawable: units, ratio 1, native known
    UNKNOWN_ON,    // a platform that cannot tell the native size, high-DPI drawable
    UNKNOWN_OFF    // ... and without one (the list can only know the desktop units)
};

static const char *KindName(int k)
{
    static const char *n[] = {"win-unaware", "win-aware", "hidpi-on", "hidpi-off", "unknown-on", "unknown-off"};
    return n[k];
}

struct Expect
{
    Size native;   // the entry that must be marked
    Size limit;    // nothing larger is offered
};

static Input Screen(Size panel, double scale, int kind, Expect *ex)
{
    Input in;
    in.hasDesktop = true;
    const Size units((int)std::lround(panel.w / scale), (int)std::lround(panel.h / scale));
    in.displayModes = PhysicalModes(panel);
    Size px;   // the desktop in drawable pixels, worked out here
    switch ( kind )
    {
    case WIN_UNAWARE:
        in.desktop = units;
        in.native = panel;
        px = units;
        break;
    case WIN_AWARE:
        in.desktop = panel;
        in.native = panel;
        px = panel;
        break;
    case HIDPI_ON:
    case UNKNOWN_ON:
        in.desktop = units;
        in.pixelRatio = (float)panel.w / (float)units.w;   // drawable / window, as System::PixelRatio
        in.native = kind == HIDPI_ON ? panel : Size();
        px = Size((int)(units.w * in.pixelRatio + 0.5f), (int)(units.h * in.pixelRatio + 0.5f));
        break;
    case HIDPI_OFF:
    case UNKNOWN_OFF:
        in.desktop = units;
        in.native = kind == HIDPI_OFF ? panel : Size();
        px = units;
        break;
    }
    const bool known = kind == WIN_UNAWARE || kind == WIN_AWARE || kind == HIDPI_ON || kind == HIDPI_OFF;
    ex->native = known ? panel : (px == in.desktop ? px : Size(px.w & ~1, px.h & ~1));
    ex->limit = known ? Size(std::max(std::max(panel.w, in.desktop.w), px.w), std::max(std::max(panel.h, in.desktop.h), px.h)) : px;
    return in;
}

// The list before the native entry existed (gfx.cpp up to 0.8.6), for the platforms that
// cannot tell the native size: nothing may change for them.
static std::vector<Size> OldList(const Input &in)
{
    std::vector<Size> out;
    auto add = [&](Size s) { for (Size o : out) if ( o == s ) return; out.push_back(s); };
    Size px = in.desktop;
    if ( in.pixelRatio > 1.0f )
        px = Size((int)(in.desktop.w * in.pixelRatio + 0.5f), (int)(in.desktop.h * in.pixelRatio + 0.5f));
    for (int i = 0; i < kFixedCount; i++)
        if ( kFixed[i][0] <= px.w && kFixed[i][1] <= px.h )
            add(Size(kFixed[i][0], kFixed[i][1]));
    add(in.desktop);
    if ( px != in.desktop )
        add(Size(px.w & ~1, px.h & ~1));
    for (Size m : in.displayModes)
        if ( !(m.w < 640 || m.h < 480 || m.w < m.h) && Fits(m, px) )
            add(m);
    for (Size m : in.extra)
        add(m);
    return out;
}

// Every list: native once and marked, nothing else marked, the 1440p and 4K sizes exactly when
// the screen has the pixels, the desktop always there, no duplicates, nothing above the screen,
// largest first, and every size the old list offered still offered.
static void CheckList(const std::string &name, const Input &in, const Expect &ex)
{
    const std::vector<Entry> l = Build(in);
    int marked = 0;
    for (const Entry &e : l)
        marked += e.native;
    CHECK(marked == 1, name + " one native entry, got " + std::to_string(marked));
    const Entry *n = Find(l, ex.native);
    CHECK(n && n->native, name + " native " + Str(ex.native) + " present and marked");
    CHECK(Count(l, ex.native) == 1, name + " native once");
    for (Size s : {Size(2560, 1440), Size(3840, 2160)})
    {
        const bool has = Fits(s, ex.limit);
        CHECK((Find(l, s) != nullptr) == has, name + " " + Str(s) + (has ? " offered" : " not offered"));
    }
    CHECK(Find(l, in.desktop) != nullptr, name + " desktop " + Str(in.desktop) + " offered");
    for (size_t i = 0; i < l.size(); i++)
    {
        CHECK(Count(l, l[i].size) == 1, name + " " + Str(l[i].size) + " once");
        if ( l[i].source != SRC_EXTRA )
            CHECK(Fits(l[i].size, ex.limit), name + " " + Str(l[i].size) + " within " + Str(ex.limit));
        if ( i > 0 )
            CHECK(l[i - 1].size.w > l[i].size.w || (l[i - 1].size.w == l[i].size.w && l[i - 1].size.h > l[i].size.h),
                  name + " order at " + Str(l[i].size));
        CHECK(l[i].size.w >= 640 && l[i].size.h >= 480 && l[i].size.w >= l[i].size.h, name + " no tiny or portrait");
    }
    for (Size s : OldList(in))
        CHECK(Find(l, s) != nullptr, name + " " + Str(s) + " (offered before) still offered");
    if ( !in.native.Valid() )
        CHECK(OldList(in).size() == l.size(), name + " same sizes as before");
}

static void TestMatrix()
{
    const Size panels[] = {{1920, 1080}, {2560, 1440}, {3840, 2160}, {3440, 1440}};
    const double scales[] = {1.0, 1.25, 1.5, 2.0};
    int lists = 0;
    for (Size p : panels)
        for (double sc : scales)
            for (int k = WIN_UNAWARE; k <= UNKNOWN_OFF; k++)
            {
                if ( sc == 2.0 && p.h <= 1080 )
                    continue;   // 960x540 desktops: not a real setup
                Expect ex;
                const Input in = Screen(p, sc, k, &ex);
                char name[96];
                std::snprintf(name, sizeof(name), "%s @%d%% %s", Str(p).c_str(), (int)std::lround(sc * 100), KindName(k));
                CheckList(name, in, ex);
                lists++;
            }
    std::printf("matrix: %d lists\n", lists);
}

// A 16-inch Mac laptop (3456x2234 panel) at the default "looks like 1728x1117" and the scaled
// 2056x1329, high-DPI drawable off and on.
static const std::vector<Size> kMacSdlModes = {{2056, 1329}, {1728, 1117}, {1496, 967}, {1352, 874}, {1147, 741},
                                               {3456, 2234}, {1920, 1200}, {1280, 800}, {1024, 640}};

// The lists 0.8.6 (cf5a3e9) offered on that Mac with the high-DPI drawable on, written out from its
// RebuildModeList rules: every one must still be offered.
static const std::vector<Size> kBase2056HiDpi = {
    {4112, 2658}, {3840, 2160}, {3840, 1600}, {3456, 2234}, {3440, 1440}, {2560, 1600}, {2560, 1440}, {2560, 1080},
    {2056, 1329}, {1920, 1200}, {1920, 1080}, {1728, 1117}, {1680, 1050}, {1600, 1200}, {1600, 900}, {1496, 967},
    {1440, 1050}, {1366, 768}, {1352, 874}, {1280, 1024}, {1280, 800}, {1280, 720}, {1147, 741}, {1024, 768},
    {1024, 640}, {852, 480}, {800, 600}, {720, 480}, {640, 480}};
static const std::vector<Size> kBase1728HiDpi = {
    {3456, 2234}, {3440, 1440}, {2560, 1600}, {2560, 1440}, {2560, 1080}, {2056, 1329}, {1920, 1200}, {1920, 1080},
    {1728, 1117}, {1680, 1050}, {1600, 1200}, {1600, 900}, {1496, 967}, {1440, 1050}, {1366, 768}, {1352, 874},
    {1280, 1024}, {1280, 800}, {1280, 720}, {1147, 741}, {1024, 768}, {1024, 640}, {852, 480}, {800, 600},
    {720, 480}, {640, 480}};

static void TestMacLaptop()
{
    const Size panel(3456, 2234);
    for (Size desk : {Size(2056, 1329), Size(1728, 1117)})
        for (int hidpi = 0; hidpi < 2; hidpi++)
        {
            Input in;
            in.hasDesktop = true;
            in.desktop = desk;
            in.native = panel;
            in.displayModes = kMacSdlModes;
            in.pixelRatio = hidpi ? 2.0f : 1.0f;     // a Retina backing is 2x the units, scaled or not
            const std::string name = "Mac laptop " + Str(desk) + (hidpi ? " high-DPI" : "");
            const Size backing(desk.w * 2, desk.h * 2);
            Expect ex;
            ex.native = panel;
            ex.limit = hidpi ? Size(std::max(panel.w, backing.w), std::max(panel.h, backing.h)) : panel;
            CheckList(name, in, ex);
            const std::vector<Entry> l = Build(in);
            CHECK(Find(l, panel) && Find(l, panel)->native, name + " 3456x2234 marked native");
            CHECK(Find(l, Size(2560, 1440)) && Find(l, Size(2560, 1600)), name + " 1440p and 2560x1600 offered");
            const bool bigBacking = hidpi && desk == Size(2056, 1329);
            // with the high-DPI drawable on a scaled desktop, the 4112x2658 backing and 4K stay (0.8.6 offered them)
            CHECK((Find(l, Size(3840, 2160)) != nullptr) == bigBacking, name + (bigBacking ? " 4K kept" : " no 4K"));
            CHECK((Find(l, Size(4112, 2658)) != nullptr) == bigBacking, name + (bigBacking ? " backing kept" : " no backing"));
            CHECK(Find(l, desk) && !Find(l, desk)->native, name + " desktop offered, not marked");
            CHECK(NativeNeedsPixels(in), name + " native needs the pixels");
            if ( hidpi )
            {
                const std::vector<Size> &base = desk == Size(2056, 1329) ? kBase2056HiDpi : kBase1728HiDpi;
                for (Size s : base)
                    CHECK(Find(l, s) != nullptr, name + " " + Str(s) + " from 0.8.6 still offered");
                CHECK(l.size() == base.size(), name + " no size added beyond 0.8.6, got " + std::to_string(l.size()));
            }
        }
}

static void TestWindows()
{
    // which size is native on Windows: written-out expectations
    CHECK(WindowsNative(Size(3840, 2160), Size(3840, 2160), Size(3840, 2160)) == Size(3840, 2160), std::string("4K panel at 4K"));
    // a 4K panel whose desktop is set to 2560x1440: the game draws at most 2560x1440 (borderless full screen)
    CHECK(WindowsNative(Size(3840, 2160), Size(3840, 2160), Size(2560, 1440)) == Size(2560, 1440), std::string("4K panel set lower"));
    CHECK(WindowsNative(Size(), Size(3840, 2160), Size(3840, 2160)) == Size(3840, 2160), std::string("no preferred mode"));
    CHECK(WindowsNative(Size(), Size(), Size(1920, 1080)) == Size(1920, 1080), std::string("only the current mode"));
    CHECK(WindowsNative(Size(2560, 1440), Size(5120, 2880), Size(2560, 1440)) == Size(2560, 1440),
          std::string("a scaling mode above the panel is not native"));
    CHECK(WindowsNative(Size(3840, 2160), Size(), Size()) == Size(3840, 2160), std::string("no current mode"));

    // 4K at 150 %, desktop at 3840x2160: SDL in a game that is not DPI aware says 2560x1440
    Input in;
    in.hasDesktop = true;
    in.desktop = Size(2560, 1440);
    in.native = Size(3840, 2160);
    in.displayModes = PhysicalModes(Size(3840, 2160));
    std::vector<Entry> l = Build(in);
    CHECK(Find(l, Size(3840, 2160)) && Find(l, Size(3840, 2160))->native, std::string("4K@150 3840x2160 native"));
    CHECK(Find(l, Size(2560, 1440)) && !Find(l, Size(2560, 1440))->native, std::string("4K@150 2560x1440 not native"));
    CHECK(NativeNeedsPixels(in), std::string("4K@150 needs DPI awareness"));
    // after it: the desktop is 3840x2160, nothing more needed; the choice stays because the display is scaled
    in.desktop = Size(3840, 2160);
    l = Build(in);
    CHECK(Find(l, Size(3840, 2160)) && Find(l, Size(3840, 2160))->native, std::string("aware: 3840x2160 native"));
    CHECK(!NativeNeedsPixels(in), std::string("aware: no extra pixels needed"));
    CHECK(NativeAfterOk(true, true, false, true) == NATIVE_SET, std::string("aware, scaled display: native kept"));
    // the 4K panel set to 2560x1440 at 150 %: the desktop units are 1707x960, native 2560x1440, no 4K offered
    Input low;
    low.hasDesktop = true;
    low.desktop = Size(1707, 960);
    low.native = WindowsNative(Size(3840, 2160), Size(3840, 2160), Size(2560, 1440));
    low.displayModes = {Size(3840, 2160), Size(2560, 1440), Size(1920, 1080)};
    l = Build(low);
    CHECK(Find(l, Size(2560, 1440)) && Find(l, Size(2560, 1440))->native, std::string("set lower: 2560x1440 native"));
    CHECK(!Find(l, Size(3840, 2160)), std::string("set lower: 3840x2160 not offered"));
    // 100 %: the desktop is the panel; nothing to switch
    Input hd;
    hd.hasDesktop = true;
    hd.desktop = Size(1920, 1080);
    hd.native = Size(1920, 1080);
    CHECK(!NativeNeedsPixels(hd), std::string("1080p@100 needs nothing"));
    CHECK(Build(hd).front().size == Size(1920, 1080) && Build(hd).front().native, std::string("1080p@100 top native"));
}

static void TestNativeChoice()
{
    Size s;
    int d = -1;
    CHECK(ParseNativeChoice("3456x2234@0", &s, &d) && s == Size(3456, 2234) && d == 0, std::string("parse"));
    CHECK(ParseNativeChoice("3840x2160@1", &s, &d) && d == 1, std::string("parse display 1"));
    CHECK(!ParseNativeChoice("0", &s, &d) && !ParseNativeChoice("", &s, &d) && !ParseNativeChoice("1", &s, &d) &&
          !ParseNativeChoice(nullptr, &s, &d) && !ParseNativeChoice("3840x2160@-1", &s, &d), std::string("parse off"));

    // start: the chosen display with that native size only
    CHECK(NativeStartApplies(Size(3840, 2160), 0, 1, Size(3840, 2160)), std::string("start: same screen"));
    CHECK(!NativeStartApplies(Size(3840, 2160), 0, 1, Size(3456, 2234)), std::string("start: undocked to the laptop panel"));
    CHECK(!NativeStartApplies(Size(3840, 2160), 1, 1, Size(3840, 2160)), std::string("start: the second monitor is gone"));
    CHECK(NativeStartApplies(Size(3840, 2160), 1, 2, Size(3840, 2160)), std::string("start: the second monitor"));
    CHECK(!NativeStartApplies(Size(3840, 2160), 0, 1, Size()), std::string("start: native unknown"));
    CHECK(!NativeStartApplies(Size(), 0, 1, Size(3840, 2160)), std::string("start: nothing chosen"));

    // Options OK
    CHECK(NativeAfterOk(false, true, true, false) == NATIVE_KEEP, std::string("ok: list opened and closed, native row"));
    CHECK(NativeAfterOk(false, false, false, false) == NATIVE_KEEP, std::string("ok: list opened and closed, other row"));
    CHECK(NativeAfterOk(true, true, true, false) == NATIVE_SET, std::string("ok: native row of a scaled Mac desktop"));
    CHECK(NativeAfterOk(true, false, true, false) == NATIVE_CLEAR, std::string("ok: another row"));
    // Windows, DPI aware on a 4K@150 screen, the player moves to a 1080p@100 second screen and picks its native row
    CHECK(NativeAfterOk(true, true, false, false) == NATIVE_CLEAR, std::string("ok: smaller unscaled screen's native row"));

    // an explicit row choice against just closing the list
    CHECK(RowChosen(true, 4, 4), std::string("pick: clicking the row already in use is a choice"));
    CHECK(!RowChosen(false, 0, 0), std::string("pick: Enter on the default highlight (old size absent) is not"));
    CHECK(!RowChosen(false, 4, 4), std::string("pick: Enter on the unmoved highlight is not"));
    CHECK(RowChosen(false, 4, 3), std::string("pick: Enter after moving the highlight is"));
    // after HIGH-DPI was turned off (choice cleared, saved size still 3456x2234): clicking the native row again
    // is a choice and stores native again (no size change)
    CHECK(NativeAfterOk(RowChosen(true, 4, 4), true, true, false) == NATIVE_SET, std::string("pick: native row again restores native"));
    CHECK(NativeAfterOk(RowChosen(false, 0, 0), false, true, false) == NATIVE_KEEP, std::string("pick: default highlight keeps everything"));

    // the HIGH-DPI row
    CHECK(NativeAfterHighDpiRow(true, false) == NATIVE_CLEAR, std::string("row: turned off clears native"));
    CHECK(NativeAfterHighDpiRow(true, true) == NATIVE_KEEP, std::string("row: left on"));
    CHECK(NativeAfterHighDpiRow(false, true) == NATIVE_KEEP, std::string("row: turned on"));
    CHECK(NativeAfterHighDpiRow(false, false) == NATIVE_KEEP, std::string("row: left off"));

    // profile saves
    CHECK(!NativeClearOnSave(true, false, true, Size(3456, 2234), Size(3456, 2234)), std::string("save: applied, same size"));
    CHECK(NativeClearOnSave(true, false, true, Size(3456, 2234), Size(1920, 1080)), std::string("save: another profile's size"));
    CHECK(NativeClearOnSave(true, false, false, Size(3840, 2160), Size(3840, 2160)), std::string("save: undocked, did not apply"));
    CHECK(!NativeClearOnSave(true, true, false, Size(3456, 2234), Size(3456, 2234)), std::string("save: chosen in this session"));
    CHECK(!NativeClearOnSave(false, false, false, Size(), Size(1920, 1080)), std::string("save: nothing stored"));
    CHECK(!NativeClearOnSave(true, false, false, Size(3840, 2160), Size(1920, 1080), true),
          std::string("save: dormant because MONITOR opened the game on another display: kept"));
    CHECK(NativeClearOnSave(true, false, false, Size(3840, 2160), Size(1920, 1080), false),
          std::string("save: the same choice, not dormant (its display gone): cleared as before"));
    // profile A chose native (restart later), then profile B is loaded: B's load ends "chosen this session", so B's
    // save drops A's choice (it did not apply at this start)
    CHECK(NativeClearOnSave(true, false, false, Size(3456, 2234), Size(1920, 1080)), std::string("save: pending choice, other profile"));
    CHECK(NativeClearOnSave(true, false, false, Size(3456, 2234), Size(3456, 2234)), std::string("save: pending choice, other profile, same size"));
    // HIGH-DPI off then restart: the row cleared the choice, so the next start has nothing to apply
    CHECK(!NativeStartApplies(Size(), 0, 1, Size(3456, 2234)), std::string("row off, restart: no pixels"));
}

static void TestRenderSize()
{
    // the scaled Mac desktop: 4112x2658 backing, native 3456x2234 drawn offscreen at its own size
    CHECK(RenderSize(Size(4112, 2658), Size(3456, 2234), true, false, 2.0f) == Size(3456, 2234), std::string("scaled Mac"));
    // default scaling: the backing is the panel, no target
    CHECK(!RenderSize(Size(3456, 2234), Size(3456, 2234), true, false, 2.0f).Valid(), std::string("default Mac"));
    // a scaled 4K external monitor (looks like 2560x1440: 5120x2880 backing)
    CHECK(RenderSize(Size(5120, 2880), Size(3840, 2160), true, false, 2.0f) == Size(3840, 2160), std::string("scaled 4K monitor"));
    // windowed at the native size (window = native / 2 units): the drawable is the native size, no target
    CHECK(!RenderSize(Size(3456, 2234), Size(3456, 2234), true, false, 2.0f).Valid(), std::string("native window"));
    // a drawable smaller than the native size (before the restart): drawn into it, never larger
    CHECK(!RenderSize(Size(2056, 1329), Size(3456, 2234), true, false, 1.0f).Valid(), std::string("before the restart"));
    // a non-native size on a high-DPI drawable only the native choice asked for: window-unit size
    CHECK(RenderSize(Size(4112, 2658), Size(1920, 1080), false, true, 2.0f) == Size(2056, 1329), std::string("stale choice"));
    // the HIGH-DPI row's own drawable with another size: unchanged (as before)
    CHECK(!RenderSize(Size(4112, 2658), Size(1920, 1080), false, false, 2.0f).Valid(), std::string("HIGH-DPI row"));
    // Windows DPI aware: drawable = desktop = native, no target
    CHECK(!RenderSize(Size(3840, 2160), Size(3840, 2160), true, false, 1.0f).Valid(), std::string("Windows aware"));
}

// A profile's saved size, remembered by the engine (GFXEngine::KeepMode) and passed back as an extra size on
// every rebuild: still offered after the window moves from a 4K display to a 1080p one, never marked there.
static void TestSavedSizeSurvivesRebuild()
{
    Input k4;
    k4.hasDesktop = true;
    k4.desktop = Size(3840, 2160);
    k4.native = Size(3840, 2160);
    k4.extra = {Size(3840, 2160)};          // the profile's gfxmode2, remembered while it was listed anyway
    std::vector<Entry> l = Build(k4);
    CHECK(Count(l, Size(3840, 2160)) == 1 && Find(l, Size(3840, 2160))->native, std::string("saved 4K on the 4K display"));
    Input hd = k4;                          // the window moved to a 1080p display: the list is rebuilt
    hd.desktop = Size(1920, 1080);
    hd.native = Size(1920, 1080);
    l = Build(hd);
    CHECK(Find(l, Size(3840, 2160)) != nullptr, std::string("saved 4K still offered on the 1080p display"));
    CHECK(!Find(l, Size(3840, 2160))->native && Find(l, Size(1920, 1080))->native, std::string("only the 1080p native marked"));
    Input none = hd;                        // without the remembered size (0.8.6 behaviour) it is gone
    none.extra.clear();
    CHECK(Find(Build(none), Size(3840, 2160)) == nullptr, std::string("not offered when not remembered"));
}

static void TestPlaceInArea()
{
    int x = 0, y = 0;
    // usable area of a 3840x2160 desktop with a 48-pixel taskbar at the bottom
    CHECK(!PlaceInArea(100, 100, 1920, 1080, 0, 0, 3840, 2112, &x, &y) && x == 100 && y == 100, std::string("fits: unchanged"));
    // a centred small window grown to nearly the whole area: moved up and left, inside
    CHECK(PlaceInArea(1600, 900, 3800, 2100, 0, 0, 3840, 2112, &x, &y) && x == 40 && y == 12, std::string("grown: moved inside"));
    // larger than the area: at the area's origin
    CHECK(PlaceInArea(500, 500, 4000, 2200, 0, 0, 3840, 2112, &x, &y) && x == 0 && y == 0, std::string("too big: area origin"));
    // a Mac menu bar (area starts at y = 25) and a second display to the right (x from 3840)
    CHECK(PlaceInArea(3840, 0, 1500, 900, 3840, 25, 2056, 1290, &x, &y) && x == 3840 && y == 25, std::string("menu bar: below it"));
    CHECK(PlaceInArea(5000, 600, 1500, 900, 3840, 25, 2056, 1290, &x, &y) && x == 4396 && y == 415, std::string("second display: inside it"));
    // left of / above the area
    CHECK(PlaceInArea(-50, -20, 800, 600, 0, 0, 1920, 1040, &x, &y) && x == 0 && y == 0, std::string("off the top left: origin"));
}

static void TestEdges()
{
    // additional modes from the settings: offered even above the screen, as before, never twice
    Input in;
    in.hasDesktop = true;
    in.desktop = Size(1920, 1080);
    in.native = Size(1920, 1080);
    in.extra = {Size(7680, 4320), Size(1920, 1080), Size(1000, 700)};
    std::vector<Entry> l = Build(in);
    CHECK(Find(l, Size(7680, 4320)) && !Find(l, Size(7680, 4320))->native, std::string("extra above the screen kept"));
    CHECK(Count(l, Size(1920, 1080)) == 1 && Find(l, Size(1920, 1080))->source == SRC_FIXED, std::string("extra duplicate once"));
    CHECK(Find(l, Size(1000, 700)) != nullptr, std::string("odd extra kept"));
    // no desktop known: every fixed size, nothing marked (as before: no limit)
    Input none;
    l = Build(none);
    int marked = 0;
    for (const Entry &e : l)
        marked += e.native;
    CHECK(marked == 0 && (int)l.size() == kFixedCount, std::string("no desktop: fixed list, unmarked"));
    CHECK(!NativeNeedsPixels(none), std::string("no desktop: nothing needed"));
    // a desktop in units larger than the native size (a scaled-up desktop): the desktop stays offered
    Input big;
    big.hasDesktop = true;
    big.desktop = Size(2560, 1440);
    big.native = Size(1920, 1080);
    l = Build(big);
    CHECK(Find(l, Size(2560, 1440)) && Find(l, Size(1920, 1080))->native, std::string("desktop above native kept, native marked"));
    // an odd native size is listed as it is
    Input odd;
    odd.hasDesktop = true;
    odd.desktop = Size(1366, 768);
    odd.native = Size(1366, 768);
    CHECK(Find(Build(odd), Size(1366, 768))->native, std::string("1366x768 native"));
    // UA_DESKTOP_SIZE runs (native unknown, ratio 1): the desktop itself is native
    Input hid;
    hid.hasDesktop = true;
    hid.desktop = Size(2560, 1440);
    l = Build(hid);
    CHECK(l.front().size == Size(2560, 1440) && l.front().native, std::string("1440p desktop alone: top, native"));
    CHECK(!Find(l, Size(3840, 2160)), std::string("1440p desktop alone: no 4K"));
}

int main()
{
    TestMatrix();
    TestMacLaptop();
    TestWindows();
    TestNativeChoice();
    TestRenderSize();
    TestSavedSizeSurvivesRebuild();
    TestPlaceInArea();
    TestEdges();
    if ( failures )
    {
        std::printf("display_modes_test: %d of %d checks FAILED\n", failures, checks);
        return 1;
    }
    std::printf("display_modes_test: all %d checks passed\n", checks);
    return 0;
}
