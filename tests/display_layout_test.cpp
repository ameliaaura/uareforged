// Screen-fit settings (src/display_layout.h): profile values, logical size, frame box,
// the start-up resolution choice and the message lines' place (src/display_fit.h)
// and mouse mapping; the invert helpers (src/input_aim.h) and the new input profile
// keys through the in-mission profile patch (src/profile_patch.cpp). No game data, no SDL:
//   c++ -std=c++14 -Isrc tests/display_layout_test.cpp src/profile_patch.cpp -o /tmp/dlt && /tmp/dlt
#include "display_layout.h"
#include "display_fit.h"
#include "input_aim.h"
#include "profile_patch.h"

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <sstream>
#include <string>
#include <vector>

using namespace DisplayLayout;

static int failures = 0;

#define CHECK(cond) do { if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static void TestKeys()
{
    // every value round-trips through its profile text
    for (int a = 0; a < ASPECT_COUNT; a++)
        CHECK(ParseAspect(AspectKey(a)) == a);
    for (int s = 0; s < UISIZE_COUNT; s++)
        CHECK(ParseUiSize(UiSizeKey(s)) == s);

    // unknown, empty or missing text = the default (AUTO: not chosen); "stretch" is a choice
    CHECK(ParseAspect("") == ASPECT_AUTO);
    CHECK(ParseAspect(nullptr) == ASPECT_AUTO);
    CHECK(ParseAspect("wide") == ASPECT_AUTO);
    CHECK(ParseAspect("auto") == ASPECT_AUTO);
    CHECK(ParseAspect("stretch") == ASPECT_STRETCH);
    CHECK(ParseAspect("Stretch") == ASPECT_STRETCH);
    CHECK(ParseUiSize("") == UISIZE_AUTO);
    CHECK(ParseUiSize("7") == UISIZE_AUTO);
    CHECK(ParseUiSize(nullptr) == UISIZE_AUTO);

    // case and the short forms people type into a profile
    CHECK(ParseAspect("KEEP43") == ASPECT_KEEP43);
    CHECK(ParseAspect("4:3") == ASPECT_KEEP43);
    CHECK(ParseAspect("Fill") == ASPECT_FILL);
    CHECK(ParseUiSize("2X") == UISIZE_2X);
    CHECK(ParseUiSize("1.5x") == UISIZE_1_5X);

    // the Options buttons cycle through every value and come back
    int a = ASPECT_STRETCH, s = UISIZE_AUTO;
    for (int i = 0; i < ASPECT_COUNT; i++) a = NextAspect(a);
    for (int i = 0; i < UISIZE_COUNT; i++) s = NextUiSize(s);
    CHECK(a == ASPECT_STRETCH && s == UISIZE_AUTO);
    CHECK(UiSizeTenths(UISIZE_AUTO) == 0 && UiSizeTenths(UISIZE_1_5X) == 15 && UiSizeTenths(UISIZE_3X) == 30);
}

// AUTO: STRETCH everywhere up to 16:9; wider, the menus keep their 4:3 shape (a centred box), missions stretch
static void TestAuto()
{
    const Size m(640, 480);
    for (Size d : {Size(640, 480), Size(1024, 768), Size(1280, 720), Size(1366, 768), Size(1920, 1080), Size(2560, 1440),
                   Size(3840, 2160), Size(2056, 1329), Size(1280, 1024), Size(1920, 1200), Size(1600, 900)})
    {
        CHECK(!WiderThan16x9(d));
        CHECK(EffectiveAspect(ASPECT_AUTO, d, false) == ASPECT_STRETCH);
        CHECK(FrameBox(m, d, ASPECT_AUTO) == FrameBox(m, d, ASPECT_STRETCH));
    }
    for (Size d : {Size(3440, 1440), Size(5120, 1440), Size(2560, 1080), Size(3840, 1600), Size(2880, 1200)})
    {
        CHECK(WiderThan16x9(d));
        CHECK(EffectiveAspect(ASPECT_AUTO, d, false) == ASPECT_KEEP43);
        CHECK(EffectiveAspect(ASPECT_AUTO, d, true) == ASPECT_STRETCH);
        // the menus: a centred 4:3 box the full height of the screen
        const Box b = FrameBox(m, d, ASPECT_AUTO);
        CHECK(b.h == d.h && b.y == 0);
        CHECK(b.w == (int)(d.h * 4.0 / 3.0 + 0.5));
        CHECK(b.x == (d.w - b.w) / 2);
        CHECK(b == FrameBox(m, d, ASPECT_KEEP43));
        // a mission: exactly the old STRETCH logical size and the whole screen
        for (Size mode : {Size(640, 480), Size(1280, 720), d})
            for (int ui = 0; ui < UISIZE_COUNT; ui++)
                CHECK(Logical(mode, d, ASPECT_AUTO, ui, true) == Logical(mode, d, ASPECT_STRETCH, ui, true));
        CHECK(FrameBox(m, d, ASPECT_AUTO, true) == Box(0, 0, d.w, d.h));
    }
    // the cutoff is 1.8:1 exactly: 1800x1000 stretches, 1802x1000 boxes; 1790x1000 (a hair over 16:9) stretches
    CHECK(!WiderThan16x9(Size(1800, 1000)));
    CHECK(WiderThan16x9(Size(1802, 1000)));
    CHECK(!WiderThan16x9(Size(1790, 1000)));
    // a pointer in a bar is outside the box; the box's own pixels are inside, its far edge is not
    {
        const Box ub = FrameBox(m, Size(3440, 1440), ASPECT_AUTO);
        CHECK(!InBox(0, 700, ub) && !InBox(ub.x - 1, 700, ub) && !InBox(ub.x + ub.w, 700, ub) && !InBox(3439, 1439, ub));
        CHECK(InBox(ub.x, 0, ub) && InBox(ub.x + ub.w - 1, 1439, ub) && InBox(1720, 720, ub));
        const Box full = FrameBox(m, Size(1920, 1080), ASPECT_AUTO);
        CHECK(InBox(0, 0, full) && InBox(1919, 1079, full));   // 16:9: no bars, every pixel is the frame
        const Box k = FrameBox(m, Size(1920, 1080), ASPECT_KEEP43);
        CHECK(!InBox(100, 500, k) && InBox(960, 540, k));     // KEEP 4:3 on 16:9 has bars too
    }
    // a player's own choice is never changed
    for (int a : {ASPECT_STRETCH, ASPECT_KEEP43, ASPECT_FILL})
        for (bool mission : {false, true})
            CHECK(EffectiveAspect(a, Size(5120, 1440), mission) == a);
    CHECK(FrameBox(m, Size(3440, 1440), ASPECT_STRETCH) == Box(0, 0, 3440, 1440));
    // the menu box of the logical 640x480: a click in the box maps back onto the 4:3 page
    const Box b = FrameBox(m, Size(3440, 1440), ASPECT_AUTO);
    int lx, ly;
    ToLogical(b.x + b.w / 2, b.y + b.h / 2, b, m, &lx, &ly);
    CHECK(lx == 320 && ly == 240);
    ToLogical(10, 10, b, m, &lx, &ly);   // in the bar: clamped to the page edge
    CHECK(lx == 0);
}

// AUTO with the Reforged interface (AutoMenus43): the menus keep 4:3 on every screen wider than 4:3 (16:10, 16:9 too),
// a mission is exactly what it was; the 1998 interface and TV mode keep the older rule; a player's choice never changes
static void TestAutoMenus43()
{
    // menus43 = the Reforged look loaded at start (GfxSettings::StartLookReforged; tests/gfx_look_test.cpp crosses it
    // with the interface sharpness rows): TV mode included
    const Size m(640, 480);
    for (Size d : {Size(1920, 1080), Size(2560, 1440), Size(3840, 2160), Size(1366, 768), Size(1280, 720), Size(1920, 1200),
                   Size(1680, 1050), Size(2056, 1329), Size(3456, 2234), Size(3440, 1440), Size(5120, 1440), Size(2560, 1080)})
    {
        CHECK(WiderThan4x3(d));
        CHECK(EffectiveAspect(ASPECT_AUTO, d, false, true) == ASPECT_KEEP43);
        CHECK(EffectiveAspect(ASPECT_AUTO, d, true, true) == ASPECT_STRETCH);   // a mission: as before
        CHECK(EffectiveAspect(ASPECT_AUTO, d, true, true) == EffectiveAspect(ASPECT_AUTO, d, true, false));
        // the menus: the full-height centred 4:3 box KEEP 4:3 draws
        const Box b = FrameBox(m, d, EffectiveAspect(ASPECT_AUTO, d, false, true));
        CHECK(b == FrameBox(m, d, ASPECT_KEEP43));
        CHECK(b == FrameBox(m, d, ASPECT_FILL));
        CHECK(b.y == 0 && b.h == d.h && b.w == (int)(d.h * 4.0 / 3.0 + 0.5) && b.x == (d.w - b.w) / 2);
        // a mission: the same logical size and the whole screen, whatever the flag
        for (Size mode : {Size(640, 480), Size(1280, 720), d})
            for (int ui = 0; ui < UISIZE_COUNT; ui++)
                CHECK(Logical(mode, d, EffectiveAspect(ASPECT_AUTO, d, true, true), ui, true) ==
                      Logical(mode, d, ASPECT_AUTO, ui, true));
        CHECK(FrameBox(m, d, EffectiveAspect(ASPECT_AUTO, d, true, true), true) == Box(0, 0, d.w, d.h));
        // TV mode: the same 4:3 box, the largest that fits inside the safe area, centred in it (the side fill covers
        // the rest of the screen); a mission keeps the whole safe area
        {
            const Box a = TvSafeArea(d);
            const Box t = FrameBox(m, d, EffectiveAspect(ASPECT_AUTO, d, false, true), false, true);
            CHECK(t == FrameBox(m, d, ASPECT_KEEP43, false, true));
            CHECK(t.x >= a.x && t.y >= a.y && t.x + t.w <= a.x + a.w && t.y + t.h <= a.y + a.h);
            CHECK(std::abs(t.w * 3 - t.h * 4) <= 4 && (t.w == a.w || t.h == a.h));
            CHECK(std::abs((t.x - a.x) - (a.x + a.w - t.x - t.w)) <= 1);
            CHECK(t.w < d.w);   // bars beside it: the side fill shows there
            CHECK(FrameBox(m, d, EffectiveAspect(ASPECT_AUTO, d, true, true), true, true) == a);
        }
        // the 1998 look: as before (STRETCH up to 1.8:1, boxed only wider), TV mode too
        CHECK(EffectiveAspect(ASPECT_AUTO, d, false, false) == (WiderThan16x9(d) ? ASPECT_KEEP43 : ASPECT_STRETCH));
        // a player's own choice is never changed
        for (int a : {ASPECT_STRETCH, ASPECT_KEEP43, ASPECT_FILL})
            for (bool mission : {false, true})
                CHECK(EffectiveAspect(a, d, mission, true) == a);
        // the pointer: the bars are outside the box, the box's edge pixels inside; a press in the box maps onto the
        // 640x480 page and nothing in a bar is inside
        CHECK(!InBox(b.x - 1, d.h / 2, b) && !InBox(b.x + b.w, d.h / 2, b) && !InBox(0, 0, b) && !InBox(d.w - 1, d.h - 1, b));
        CHECK(InBox(b.x, 0, b) && InBox(b.x + b.w - 1, d.h - 1, b));
        int lx, ly;
        ToLogical(b.x, b.y, b, m, &lx, &ly);
        CHECK(lx == 0 && ly == 0);
        ToLogical(b.x + b.w - 1, b.y + b.h - 1, b, m, &lx, &ly);
        CHECK(lx == 639 && ly == 479);
    }
    // 4:3 and narrower (5:4) keep the frame as it was: no bars at the sides
    for (Size d : {Size(640, 480), Size(1024, 768), Size(1600, 1200), Size(1280, 1024), Size(1281, 960)})
    {
        CHECK(!WiderThan4x3(d));
        CHECK(EffectiveAspect(ASPECT_AUTO, d, false, true) == ASPECT_STRETCH);
    }
    CHECK(WiderThan4x3(Size(1282, 960)));   // two pixels over 4:3: a 1 px bar each side
}

static void TestLogical()
{
    const Size p1080(1920, 1080), p1440(2560, 1440), uw(2560, 1080), k4(3840, 2160), sxga(1280, 1024);

    // defaults: exactly the chosen mode for the classic sizes (up to 800 high), whatever the screen
    CHECK(Logical(Size(1024, 768), uw, ASPECT_STRETCH, UISIZE_AUTO, true) == Size(1024, 768));
    CHECK(Logical(Size(640, 480), k4, ASPECT_STRETCH, UISIZE_AUTO, true) == Size(640, 480));
    CHECK(Logical(Size(1280, 720), k4, ASPECT_STRETCH, UISIZE_AUTO, true) == Size(1280, 720));
    // a larger mode: AUTO picks the factor from the drawable (2160 / 3 = 720)
    CHECK(Logical(p1080, k4, ASPECT_STRETCH, UISIZE_AUTO, true) == Size(1280, 720));
    // menus: never resized (their layout and art are 640x480)
    CHECK(Logical(Size(640, 480), k4, ASPECT_FILL, UISIZE_3X, false) == Size(640, 480));
    CHECK(Logical(Size(640, 480), k4, ASPECT_KEEP43, UISIZE_2X, false) == Size(640, 480));

    // interface size = drawable height / N, any chosen mode
    CHECK(Logical(k4, k4, ASPECT_STRETCH, UISIZE_1X, true) == k4);
    CHECK(Logical(k4, k4, ASPECT_STRETCH, UISIZE_2X, true) == p1080);
    CHECK(Logical(k4, k4, ASPECT_STRETCH, UISIZE_3X, true) == Size(1280, 720));
    CHECK(Logical(p1440, p1440, ASPECT_STRETCH, UISIZE_1_5X, true) == Size(1706, 960));
    CHECK(Logical(p1440, p1440, ASPECT_STRETCH, UISIZE_2X, true) == Size(1280, 720));
    CHECK(Logical(p1080, p1080, ASPECT_STRETCH, UISIZE_1_5X, true) == Size(1280, 720));
    // stretch keeps the CHOSEN mode's shape (as before: a 4:3 mode on 16:9 stays stretched)
    CHECK(Logical(Size(1024, 768), k4, ASPECT_STRETCH, UISIZE_2X, true) == Size(1440, 1080));

    // never below 640x480: the largest size a small screen takes is used
    CHECK(Logical(p1080, p1080, ASPECT_STRETCH, UISIZE_3X, true) == Size(852, 480));
    CHECK(Logical(p1080, p1080, ASPECT_STRETCH, UISIZE_2X, true) == Size(960, 540));
    CHECK(Logical(Size(640, 480), Size(640, 480), ASPECT_KEEP43, UISIZE_3X, true) == Size(640, 480));

    // keep 4:3: 4:3 logical at the size's height
    CHECK(Logical(p1080, p1080, ASPECT_KEEP43, UISIZE_AUTO, true) == Size(960, 720));
    CHECK(Logical(p1080, p1080, ASPECT_KEEP43, UISIZE_1X, true) == Size(1440, 1080));
    CHECK(Logical(uw, uw, ASPECT_KEEP43, UISIZE_2X, true) == Size(720, 540));
    CHECK(Logical(k4, k4, ASPECT_KEEP43, UISIZE_2X, true) == Size(1440, 1080));

    // fill: the drawable's shape (ultrawide, 4K, a 5:4 panel)
    CHECK(Logical(p1080, uw, ASPECT_FILL, UISIZE_AUTO, true) == Size(1706, 720));
    CHECK(Logical(p1080, uw, ASPECT_FILL, UISIZE_1X, true) == uw);
    CHECK(Logical(Size(1024, 768), p1080, ASPECT_FILL, UISIZE_AUTO, true) == Size(1364, 768));
    CHECK(Logical(k4, k4, ASPECT_FILL, UISIZE_2X, true) == p1080);
    CHECK(Logical(sxga, sxga, ASPECT_FILL, UISIZE_AUTO, true) == Size(852, 682));
    CHECK(Logical(sxga, sxga, ASPECT_FILL, UISIZE_1X, true) == sxga);
    CHECK(Logical(uw, uw, ASPECT_FILL, UISIZE_2X, true) == Size(1280, 540));
    // fill keeps the screen's shape when the 640x480 floor applies (no bars on a 5:4 panel)
    CHECK(Logical(sxga, sxga, ASPECT_FILL, UISIZE_3X, true) == Size(640, 512));
    CHECK(FrameBox(Logical(sxga, sxga, ASPECT_FILL, UISIZE_3X, true), sxga, ASPECT_FILL) == Box(0, 0, 1280, 1024));
    for (const Size &d : { Size(1280, 1024), Size(1024, 768), Size(1920, 1200), Size(2560, 1080), Size(3840, 1600) })
        for (int s = 0; s < UISIZE_COUNT; s++)
        {
            Size l = Logical(Size(1024, 768), d, ASPECT_FILL, s, true);
            CHECK(std::fabs((double)l.w / l.h - (double)d.w / d.h) < 0.01);  // same shape as the screen
            CHECK(FrameBox(l, d, ASPECT_FILL, true) == Box(0, 0, d.w, d.h));    // a mission: no bars
            CHECK(FrameBox(l, d, ASPECT_FILL) .w >= d.w - 4);                   // and within a few px anyway
        }

    // even sizes everywhere (the tiled UI surface and the text layer halve cleanly)
    const Size draws[] = { p1080, p1440, uw, k4, Size(3456, 2234), Size(3440, 1440), Size(5120, 1440) };
    for (const Size &d : draws)
        for (int a = 0; a < ASPECT_COUNT; a++)
            for (int s = 1; s < UISIZE_COUNT; s++)
            {
                Size l = Logical(d, d, a, s, true);
                CHECK(l.w % 2 == 0 && l.h % 2 == 0);
                CHECK(l.w >= kMinW && l.h >= kMinH);
            }
}

static void TestBox()
{
    const Size p1080(1920, 1080), uw(2560, 1080), k4(3840, 2160);

    // stretch: always the whole drawable
    CHECK(FrameBox(Size(640, 480), p1080, ASPECT_STRETCH) == Box(0, 0, 1920, 1080));
    // keep 4:3 / menus under fill: centred pillarbox
    CHECK(FrameBox(Size(1440, 1080), p1080, ASPECT_KEEP43) == Box(240, 0, 1440, 1080));
    CHECK(FrameBox(Size(640, 480), uw, ASPECT_FILL) == Box(560, 0, 1440, 1080));
    CHECK(FrameBox(Size(640, 480), k4, ASPECT_KEEP43) == Box(480, 0, 2880, 2160));
    // fill in a mission: the logical has the drawable's shape -> no bars
    CHECK(FrameBox(Logical(p1080, uw, ASPECT_FILL, UISIZE_AUTO, true), uw, ASPECT_FILL) == Box(0, 0, 2560, 1080));
    CHECK(FrameBox(Logical(p1080, k4, ASPECT_FILL, UISIZE_2X, true), k4, ASPECT_FILL) == Box(0, 0, 3840, 2160));
    // rounding of the logical width never makes a 1px bar
    CHECK(FrameBox(Logical(Size(1024, 768), Size(3456, 2234), ASPECT_FILL, UISIZE_AUTO, true),
                   Size(3456, 2234), ASPECT_FILL) == Box(0, 0, 3456, 2234));
    // a 4:3 frame on a 5:4 panel: bars at top and bottom
    CHECK(FrameBox(Size(640, 480), Size(1280, 1024), ASPECT_KEEP43) == Box(0, 32, 1280, 960));

    float ex, ey;
    BoxExtent(Box(240, 0, 1440, 1080), p1080, &ex, &ey);
    CHECK(std::fabs(ex - 0.75f) < 1e-6f && ey == 1.0f);
    BoxExtent(Box(0, 0, 1920, 1080), p1080, &ex, &ey);
    CHECK(ex == 1.0f && ey == 1.0f);

    // fill in a mission is the whole drawable, even when a window resize changed its shape
    CHECK(FrameBox(Size(1920, 1080), Size(1024, 768), ASPECT_FILL, true) == Box(0, 0, 1024, 768));
    CHECK(FrameBox(Size(640, 480), uw, ASPECT_FILL, false) == Box(560, 0, 1440, 1080));  // menus keep 4:3

    // odd padding: the quads use the same integer origin as the 3D viewport
    {
        const Size d(1283, 723);
        const Box ob = FrameBox(Size(640, 480), d, ASPECT_KEEP43);
        CHECK(ob == Box(159, 0, 964, 723));
        float l, r, t, b;
        BoxNdc(ob, d, &l, &r, &t, &b);
        CHECK(std::fabs((l + 1.0f) * d.w / 2.0f - 159.0f) < 1e-3f);
        CHECK(std::fabs((r + 1.0f) * d.w / 2.0f - 1123.0f) < 1e-3f);
        CHECK(t == 1.0f && b == -1.0f);
        int lx, ly;
        ToLogical(161, 0, ob, Size(640, 480), &lx, &ly);
        CHECK(lx == 1);                                   // one division, from the box origin
        ToLogical(159, 0, ob, Size(640, 480), &lx, &ly);
        CHECK(lx == 0);
    }

    // mouse: box corners -> logical corners, bars clamp to the edge
    int lx, ly;
    const Box b(240, 0, 1440, 1080);
    const Size l(640, 480);
    ToLogical(240, 0, b, l, &lx, &ly);        CHECK(lx == 0 && ly == 0);
    ToLogical(960, 540, b, l, &lx, &ly);      CHECK(lx == 320 && ly == 240);
    ToLogical(1679, 1079, b, l, &lx, &ly);    CHECK(lx == 639 && ly == 479);
    ToLogical(10, 500, b, l, &lx, &ly);       CHECK(lx == 0);
    ToLogical(1900, 500, b, l, &lx, &ly);     CHECK(lx == 639);
}

static void TestHighDpiPointer()
{
    // a Retina window: 960x540 window units, 1920x1080 drawable pixels
    const Size win(960, 540), drw(1920, 1080);
    int dx, dy;
    WindowToDrawable(480, 270, win, drw, &dx, &dy);
    CHECK(dx == 960 && dy == 540);
    WindowToDrawable(959, 539, win, drw, &dx, &dy);
    CHECK(dx == 1918 && dy == 1078);
    // 1x window: unchanged
    WindowToDrawable(123, 45, drw, drw, &dx, &dy);
    CHECK(dx == 123 && dy == 45);
    // different ratios per axis are kept apart
    WindowToDrawable(100, 100, Size(1000, 500), Size(2000, 1500), &dx, &dy);
    CHECK(dx == 200 && dy == 300);

    // the whole path, Stretch (full box) and Keep 4:3, to a known menu element: the title's
    // "Options" button spans about logical x 211..424, y 244..260 on the 640x480 shell
    // (measured on a title screenshot)
    int lx, ly;
    WindowToDrawable(480, 284, win, drw, &dx, &dy);          // window point over that button
    ToLogical(dx, dy, Box(0, 0, 1920, 1080), Size(640, 480), &lx, &ly);
    CHECK(lx == 320 && ly >= 244 && ly <= 260);
    const Box k = FrameBox(Size(640, 480), drw, ASPECT_KEEP43);   // 240..1680
    WindowToDrawable(480, 284, win, drw, &dx, &dy);
    ToLogical(dx, dy, k, Size(640, 480), &lx, &ly);
    CHECK(lx == 320 && ly >= 244 && ly <= 260);
    // without the conversion (the earlier bug) the same click would land at a quarter
    ToLogical(480, 284, Box(0, 0, 1920, 1080), Size(640, 480), &lx, &ly);
    CHECK(lx == 160 && ly < 244);
}

static void TestBacking()
{
    const int tex = 16384;
    const long long budget = 512LL << 20;
    // 0.8.5 cases unchanged: 1080p / 1440p / 4K with the 3x pack
    CHECK(BackingScale(3, Size(1920, 1080), tex, budget) == 3);
    CHECK(BackingScale(3, Size(2560, 1440), tex, budget) == 3);
    CHECK(BackingScale(3, Size(3840, 2160), tex, budget) == 3);
    CHECK(CapLogicalForBacking(Size(3840, 2160), 3, tex, budget) == Size(3840, 2160));
    // 7680x2160 with the 3x pack: 23040 px wide does not fit -> 2x (15360, dirty tiles kept)
    CHECK(BackingScale(3, Size(7680, 2160), tex, budget) == 2);
    CHECK(CapLogicalForBacking(Size(7680, 2160), 3, tex, budget) == Size(7680, 2160));
    // 8K (7680x4320) still fits at 2x (506 MiB); 8192x4608 would be 576 MiB -> the logical
    // size shrinks (same shape) so 2x fits the budget
    CHECK(CapLogicalForBacking(Size(7680, 4320), 3, tex, budget) == Size(7680, 4320));
    Size c = CapLogicalForBacking(Size(8192, 4608), 3, tex, budget);
    CHECK(c.w < 8192 && c.h < 4608 && std::fabs((double)c.w / c.h - 16.0 / 9.0) < 0.01);
    CHECK((long long)c.w * c.h * 16 <= budget);
    CHECK(BackingScale(3, c, tex, budget) == 2);
    // a small texture limit (8192) and the classic 1x (no pack) path
    CHECK(BackingScale(3, Size(3840, 2160), 8192, budget) == 2);
    CHECK(BackingScale(1, Size(7680, 4320), tex, budget) == 1);
    CHECK(CapLogicalForBacking(Size(7680, 4320), 1, tex, budget) == Size(7680, 4320));
    // 1x (no UI pack) is clamped too: a 1x surface wider than the texture limit is invalid
    {
        Size w1 = CapLogicalForBacking(Size(20480, 4320), 1, tex, budget);
        CHECK(w1.w <= tex && w1.h <= tex && w1.w < 20480);
        CHECK(std::fabs((double)w1.w / w1.h - 20480.0 / 4320.0) < 0.01);
        CHECK(BackingScale(1, w1, tex, budget) == 1);
        Size w2 = CapLogicalForBacking(Size(9000, 2000), 1, 8192, budget);   // an 8192 limit
        CHECK(w2.w <= 8192 && w2.h <= 8192);
        CHECK(CapLogicalForBacking(Size(1920, 1080), 1, tex, budget) == Size(1920, 1080));
    }
    // the budget and the limit always hold after the cap at 2x
    for (const Size &m : { Size(5120, 1440), Size(5120, 2160), Size(7680, 2160), Size(7680, 4320), Size(10240, 4320) })
    {
        Size l = CapLogicalForBacking(m, 3, tex, budget);
        int s = BackingScale(3, l, tex, budget);
        CHECK(s >= 2);
        CHECK((long long)l.w * s <= tex && (long long)l.h * s <= tex);
        CHECK((long long)l.w * l.h * s * s * 4 <= budget);
    }
}

// The 0.8.5 (b3a7261) profile reader for the video section's resolution, as it is there:
// def_parser strips ";#!", key = first word (separators "= \t"), value up to ';' or the
// line end; VideoParser "gfxmode": "W_H_WIN" split on " _", applied (size AND windowed
// flag) only when W x H is in its own mode list; any other key is skipped.
struct OldResult { bool found = false; int w = 0, h = 0, win = -1; };
static std::vector<Size> OldModeList(Size desk)
{
    std::vector<Size> l;
    for (const auto &m : kLegacyModes)
        if ( m[0] <= desk.w && m[1] <= desk.h )
            l.push_back(Size(m[0], m[1]));
    l.push_back(desk);
    return l;
}
static OldResult OldParse085(const std::string &profile, const std::vector<Size> &modes)
{
    OldResult r;
    std::istringstream in(profile);
    std::string buf;
    bool video = false;
    while ( std::getline(in, buf) )
    {
        size_t ls = buf.find(";#!");
        if ( ls != std::string::npos )
            buf = buf.substr(ls + 3);
        size_t le = buf.find_first_of(";\n\r");
        if ( le != std::string::npos )
            buf.erase(le);
        std::istringstream ws(buf);
        std::string k, eq, v;
        // "key = value" / "key value"
        size_t a = buf.find_first_not_of(" \t");
        if ( a == std::string::npos )
            continue;
        size_t e = buf.find_first_of("= \t", a);
        k = buf.substr(a, e == std::string::npos ? std::string::npos : e - a);
        if ( e != std::string::npos )
        {
            size_t vb = buf.find_first_not_of("= \t", e);
            if ( vb != std::string::npos )
            {
                size_t ve = buf.find_first_of("= \t", vb);
                v = buf.substr(vb, ve == std::string::npos ? std::string::npos : ve - vb);
            }
        }
        if ( k == "new_video" ) { video = true; continue; }
        if ( k == "end" ) { video = false; continue; }
        if ( !video || !KeyEq(k.c_str(), "gfxmode") )
            continue;
        int w = 0, h = 0, win = 0;
        if ( sscanf(v.c_str(), "%d_%d_%d", &w, &h, &win) != 3 )
            continue;
        for (const Size &m : modes)
            if ( m.w == w && m.h == h )
            {
                r.found = true; r.w = w; r.h = h; r.win = win;
                break;
            }
    }
    return r;
}

static std::string Profile086(Size mode, bool windowed, Size desk)
{
    char legacy[96], exact[96];
    ModeLines(mode, windowed, desk, legacy, exact, sizeof(legacy));
    return std::string("new_video\n    videomode = 2621920\n    ") + legacy + "\n    " + exact +
           "\n    ;#!aspect = fill\n    ;#!uisize = 2\nend\n";
}

static void TestDowngrade()
{
    const Size desk(1920, 1080);
    // review case: 1680x1050 windowed (new in 0.8.6) on a 1080p desktop
    std::string p = Profile086(Size(1680, 1050), true, desk);
    CHECK(p.find(";#!gfxmode = 1440_1050_1") != std::string::npos);
    CHECK(p.find(";#!gfxmode2 = 1680_1050_1") != std::string::npos);
    OldResult r = OldParse085(p, OldModeList(desk));
    CHECK(r.found && r.w == 1440 && r.h == 1050 && r.win == 1);   // 0.8.5: a known size, windowed kept

    // every size the 0.8.6 list can hold on common desktops gives 0.8.5 a size it has
    const Size desks[] = { Size(1920, 1080), Size(2560, 1440), Size(3840, 2160), Size(1440, 900), Size(3440, 1440),
                           Size(1728, 1117), Size(5120, 1440) };
    const Size modes[] = { Size(640, 480), Size(1680, 1050), Size(2560, 1600), Size(3840, 1600), Size(5120, 1440),
                           Size(5120, 2160), Size(1920, 1080), Size(3456, 2234), Size(1728, 1116), Size(852, 480) };
    for (const Size &d : desks)
        for (const Size &m : modes)
            for (int win = 0; win < 2; win++)
            {
                OldResult o = OldParse085(Profile086(m, win != 0, d), OldModeList(d));
                CHECK(o.found);
                CHECK(o.win == win);
                CHECK(o.w <= std::max(m.w, 640) && o.h <= std::max(m.h, 480));
            }
    // dual displays: the game on a 2560x1440 secondary, primary 1920x1080. 0.8.5 reads its
    // list from the primary only, so the legacy line is chosen against the primary.
    {
        std::string d2 = Profile086(Size(2560, 1440), true, Size(1920, 1080));
        CHECK(d2.find(";#!gfxmode = 1920_1080_1") != std::string::npos);
        CHECK(d2.find(";#!gfxmode2 = 2560_1440_1") != std::string::npos);
        OldResult o = OldParse085(d2, OldModeList(Size(1920, 1080)));
        CHECK(o.found && o.w == 1920 && o.h == 1080 && o.win == 1);
    }
    // a size 0.8.5 already had is written unchanged in both lines
    std::string q = Profile086(Size(2560, 1440), false, Size(2560, 1440));
    CHECK(q.find(";#!gfxmode = 2560_1440_0") != std::string::npos && q.find(";#!gfxmode2 = 2560_1440_0") != std::string::npos);
    CHECK(LegacyMode(Size(1728, 1117), Size(1728, 1117)) == Size(1728, 1117));    // the desktop itself is known
}

static void TestInvert()
{
    // off = untouched, on = mirrored; idle stays idle
    CHECK(InputAim::Axis(0.4f, false) == 0.4f);
    CHECK(InputAim::Axis(-3.0f, false) == -3.0f);
    CHECK(InputAim::Axis(0.4f, true) == -0.4f);
    CHECK(InputAim::Axis(-3.0f, true) == 3.0f);
    CHECK(InputAim::Axis(0.0f, true) == 0.0f);
}

static const char *kProfile =
    "new_input\n"
    "    joystick = yes\n"
    "    invertaim_tank = no\n"
    "    invertaim_air = no\n"
    "    input.slider[5] = ~#$z_#$a         ; Ground Unit Gun Down/Up\n"
    "end\n"
    "\n"
    "new_video\n"
    "    ;#!gfxmode = 1920_1080_0\n"
    "end\n";

static void TestProfileKeys()
{
    // a profile from 0.8.5 gets the new invert lines added, every other byte kept
    std::string t = kProfile;
    std::vector<std::string> fresh = { "invertaim_tank = no", "invertaim_air = no", "invert_pad_x = yes",
                                       "invert_mouse_y = yes", "invert_mouse_x = no" };
    CHECK(ProfilePatch::PatchInputSection(t, fresh));
    CHECK(t.find("    invert_pad_x = yes\n") != std::string::npos);
    CHECK(t.find("    invert_mouse_y = yes\n") != std::string::npos);
    CHECK(t.find("    invert_mouse_x = no\n") != std::string::npos);
    CHECK(t.find("input.slider[5] = ~#$z_#$a         ; Ground Unit Gun Down/Up") != std::string::npos);
    CHECK(t.find(";#!gfxmode = 1920_1080_0") != std::string::npos);
    CHECK(t.find("invert_mouse_x = no\nend\n") != std::string::npos); // inside the section, before its end

    // turned off again: rewritten in place, no duplicate
    std::vector<std::string> off = { "invert_mouse_y = no" };
    CHECK(ProfilePatch::PatchInputSection(t, off));
    CHECK(t.find("invert_mouse_y = yes") == std::string::npos);
    size_t first = t.find("invert_mouse_y = no");
    CHECK(first != std::string::npos && t.find("invert_mouse_y = no", first + 1) == std::string::npos);
}

// Interface size AUTO: logical height near 720..800 at every common screen; 1x stays selectable
static void TestAutoSize()
{
    CHECK(AutoUiTenths(480, 480) == 0);
    CHECK(AutoUiTenths(768, 2160) == 0);       // classic modes keep their own size
    CHECK(AutoUiTenths(800, 1600) == 0);
    CHECK(AutoUiTenths(900, 900) == 10);
    CHECK(AutoUiTenths(1024, 1024) == 15);
    CHECK(AutoUiTenths(1050, 1050) == 15);
    CHECK(AutoUiTenths(1080, 1080) == 15);
    CHECK(AutoUiTenths(1117, 1117) == 15);     // 1728x1117 (a common laptop default)
    CHECK(AutoUiTenths(1200, 1200) == 15);
    CHECK(AutoUiTenths(1329, 1329) == 20);     // 2056x1329 ("more space")
    CHECK(AutoUiTenths(1440, 1440) == 20);
    CHECK(AutoUiTenths(1600, 1600) == 20);
    CHECK(AutoUiTenths(2160, 2160) == 30);
    CHECK(AutoUiTenths(1117, 2234) == 30);     // the same screen with a high-DPI drawable
    CHECK(AutoUiTenths(2880, 2880) == 40);     // 5K: 4x (AUTO only), 720
    CHECK(AutoUiTenths(1329, 2658) == 40);     // 2056x1329 with a high-DPI drawable: 664, as without

    // the size table (mode = drawable, Stretch, AUTO), as in the evidence
    struct Row { Size mode, logical; } rows[] = {
        { Size(1024, 768),  Size(1024, 768) },
        { Size(1280, 720),  Size(1280, 720) },
        { Size(1366, 768),  Size(1366, 768) },
        { Size(1920, 1080), Size(1280, 720) },
        { Size(1728, 1117), Size(1150, 744) },
        { Size(2056, 1329), Size(1026, 664) },
        { Size(2560, 1440), Size(1280, 720) },
        { Size(3440, 1440), Size(1720, 720) },
        { Size(3840, 2160), Size(1280, 720) },
    };
    for (const Row &r : rows)
    {
        const Size l = Logical(r.mode, r.mode, ASPECT_STRETCH, UISIZE_AUTO, true);
        if ( l != r.logical )
            std::printf("  %dx%d -> %dx%d (want %dx%d)\n", r.mode.w, r.mode.h, l.w, l.h, r.logical.w, r.logical.h);
        CHECK(l == r.logical);
        CHECK(l.h >= 640 && l.h <= 800);                                            // readable everywhere
        // 1X = one interface pixel per drawable pixel; with mode = drawable that is the old AUTO size
        const Size one = Logical(r.mode, r.mode, ASPECT_STRETCH, UISIZE_1X, true);
        CHECK(std::abs(one.w - r.mode.w) <= 2 && std::abs(one.h - r.mode.h) <= 1);  // (even sizes: 1329 -> 1328)
    }
    // high-DPI: the same interface size as without it (mode in window units, drawable in pixels)
    CHECK(Logical(Size(1728, 1117), Size(3456, 2234), ASPECT_STRETCH, UISIZE_AUTO, true) == Size(1150, 744));
    CHECK(Logical(Size(3456, 2234), Size(3456, 2234), ASPECT_STRETCH, UISIZE_AUTO, true) == Size(1150, 744));
    CHECK(Logical(Size(2056, 1329), Size(4112, 2658), ASPECT_STRETCH, UISIZE_AUTO, true) == Size(1026, 664));
    // menus never change
    CHECK(Logical(Size(640, 480), Size(2056, 1329), ASPECT_STRETCH, UISIZE_AUTO, false) == Size(640, 480));
    // mode smaller than the drawable: 1X follows the drawable, not the mode (old AUTO kept the mode)
    CHECK(Logical(Size(1920, 1080), Size(3840, 2160), ASPECT_STRETCH, UISIZE_1X, true) == Size(3840, 2160));
    CHECK(Logical(Size(1920, 1080), Size(3840, 2160), ASPECT_STRETCH, UISIZE_AUTO, true) == Size(1280, 720));
    // 1600x900: AUTO picks 1x (900 is nearer 800 than 600), i.e. the mode's own 900 lines
    CHECK(AutoUiTenths(900, 900) == 10);
    CHECK(Logical(Size(1600, 900), Size(1600, 900), ASPECT_STRETCH, UISIZE_AUTO, true) == Size(1600, 900));
    // the legacy 12-bit videomode field stays readable (5120 would read back as 1024)
    CHECK(LegacyVideomode(Size(2056, 1329), Size(2056, 1329)) == ((2056 << 12) | 1329));
    {
        const int v = LegacyVideomode(Size(5120, 2880), Size(5120, 2880));
        CHECK((v >> 12) <= 4095 && (v >> 12) == 3840 && (v & 0xFFF) == 2160);
    }
}

// Sizes wider than 4095 (5K): the profile writer of 0.8.6 and later (ModeLines: ";#!gfxmode" legacy +
// ";#!gfxmode2" exact, videomode from LegacyVideomode) keeps the exact size and the windowed flag; read back
// as the profile parser reads the line (src/world/parsers.cpp: the value split at spaces and '_').
static void TestWideSizes()
{
    const Size desk(5120, 2880);
    const Size wide[] = { Size(5120, 1440), Size(5120, 2160), Size(5120, 2880) };
    for (const Size &m : wide)
        for (int win = 0; win < 2; win++)
        {
            char legacy[96], exact[96];
            ModeLines(m, win != 0, desk, legacy, exact, sizeof(legacy));
            char want[96];
            snprintf(want, sizeof(want), ";#!gfxmode2 = %d_%d_%d", m.w, m.h, win);
            CHECK(std::string(exact) == want);
            int w = 0, h = 0, f = -1;
            CHECK(sscanf(exact, ";#!gfxmode2 = %d_%d_%d", &w, &h, &f) == 3 && w == m.w && h == m.h && f == win);
            // the legacy line carries the flag too; the 1998 field stays within its 12 bits per side
            int lw = 0, lh = 0, lf = -1;
            CHECK(sscanf(legacy, ";#!gfxmode = %d_%d_%d", &lw, &lh, &lf) == 3 && lw > 0 && lh > 0 && lf == win);
            const int v = LegacyVideomode(m, desk);
            CHECK((v >> 12) <= 4095 && (v >> 12) > 0 && (v & 0xFFF) > 0);
        }
}

static void TestFitDecision()
{
    using namespace DisplayFit;
    const Size desk(2056, 1329);
    Profile fresh;                       // a brand-new profile: nothing saved, no progress
    CHECK(Decide(fresh, desk, true, true) == FIT_APPLY);
    fresh.saved = Size(640, 480);        // a new profile saved at the default
    CHECK(Decide(fresh, desk, true, true) == FIT_APPLY);
    // a profile with progress at 640x480 (stock SDU7 of the download, a 1998 / imported profile with only
    // "videomode = 2621920"): asked once, never changed silently
    Profile played = fresh;
    played.hasProgress = true;
    CHECK(Decide(played, desk, true, true) == FIT_ASK);
    played.asked = true;
    CHECK(Decide(played, desk, true, true) == FIT_NONE);
    // a saved non-640 size, even one this display does not offer (1920x1080 saved on an external screen,
    // opened on a 1280x720 laptop): never asked the 640x480 question
    Profile other = played;
    other.asked = false;
    other.saved = Size(1920, 1080);
    CHECK(Decide(other, Size(1280, 720), true, true) == FIT_NONE);
    other.hasProgress = false;
    CHECK(Decide(other, Size(1280, 720), true, true) == FIT_NONE);
    // a window, harness / VR, desktop size not offered or unknown, a 640x480 desktop
    Profile win = played;
    win.asked = false;
    win.windowed = true;
    CHECK(Decide(win, desk, true, true) == FIT_NONE);
    CHECK(Decide(fresh, desk, true, false) == FIT_NONE);
    CHECK(Decide(fresh, desk, false, true) == FIT_NONE);
    CHECK(Decide(fresh, Size(), true, true) == FIT_NONE);
    CHECK(Decide(fresh, Size(640, 480), true, true) == FIT_NONE);
    CHECK(Decide(fresh, Size(800, 600), true, true) == FIT_APPLY);

    // a new player's first start: the package profile has progress but is never asked; a recorded answer (KEEP)
    // is never overridden; a window, another saved size or a harness still stay as they are
    Profile pkg = played;                // asked == true from above
    pkg.firstSetup = true;
    CHECK(Decide(pkg, desk, true, true) == FIT_NONE);   // recorded KEEP wins
    pkg.asked = false;
    CHECK(Decide(pkg, desk, true, true) == FIT_APPLY);
    Profile reinstall = pkg;             // the same profile, not a new player's start (gfx.txt kept): asked once
    reinstall.firstSetup = false;
    CHECK(Decide(reinstall, desk, true, true) == FIT_ASK);
    Profile pkgWin = pkg;
    pkgWin.windowed = true;
    CHECK(Decide(pkgWin, desk, true, true) == FIT_NONE);
    Profile pkgOther = pkg;
    pkgOther.saved = Size(1920, 1080);
    CHECK(Decide(pkgOther, desk, true, true) == FIT_NONE);
    CHECK(Decide(pkg, desk, true, false) == FIT_NONE);
    CHECK(Decide(pkg, desk, false, true) == FIT_NONE);
}

static void TestPlace()
{
    using namespace DisplayFit;
    Box out;
    const Box area(0, 15, 640, 450);
    // a crowded 640x480 arrangement: big map top-left, squadron below and right of it, 384x40 hint at (128,50)
    {
        const Box w[2] = { Box(0, 20, 540, 260), Box(280, 230, 290, 170) };
        CHECK(PlaceBox(Box(128, 50, 384, 40), area, w, 2, 4, &out));
        CHECK(!Overlaps(out, w[0]) && !Overlaps(out, w[1]) && Inside(out, area));
    }
    // ticker: a 250 px line at (16,24) and a window at (245,15,165,228): moved clear (below it)
    {
        const Box w(245, 15, 165, 228);
        CHECK(PlaceBox(Box(16, 24, 250, 12), area, &w, 1, 4, &out));
        CHECK(!Overlaps(out, w) && Inside(out, area));
    }
    // a near-full-screen map: the only clear spot is under it, or none at all (the hint is skipped)
    {
        const Box w(0, 15, 640, 400);
        CHECK(PlaceBox(Box(128, 50, 384, 40), area, &w, 1, 4, &out) && out.y >= 415);
        const Box full(0, 15, 640, 450);
        CHECK(!PlaceBox(Box(128, 50, 384, 40), area, &full, 1, 4, &out));
    }
    // nothing open: its own place
    CHECK(PlaceBox(Box(128, 50, 384, 40), area, nullptr, 0, 4, &out) && out == Box(128, 50, 384, 40));
    // the same arrangements at AUTO sizes: whatever is returned never overlaps
    for (int sh : {480, 664, 720, 1080})
    {
        const int sw = sh * 16 / 9;
        const Box a(0, sh / 32, sw, sh - sh / 16);
        const Box w[3] = { Box(0, sh / 24, sw * 85 / 100, sh * 55 / 100), Box(sw * 44 / 100, sh / 2, sw / 2, sh / 3),
                           Box(0, sh / 2, sw / 3, sh / 3) };
        for (int n = 1; n <= 3; n++)
            if ( PlaceBox(Box(sw / 5, sh / 10, sw * 6 / 10, sh / 12), a, w, n, 4, &out) )
                for (int i = 0; i < n; i++)
                    CHECK(!Overlaps(out, w[i]) && Inside(out, a));
    }
    // saved windows wider / lower than a smaller canvas are kept, clamped inside it
    {
        Box map(1500, 400, 400, 300);    // saved at 1920x1080, right edge beyond 1280
        CHECK(ClampBox(&map, Box(0, 30, 1280, 650), 100, 80));
        CHECK(map == Box(880, 380, 400, 300));
        Box sq(100, 600, 300, 400);      // bottom below 720
        CHECK(ClampBox(&sq, Box(0, 30, 1280, 650), 100, 80));
        CHECK(sq.y + sq.h <= 680 && sq.h == 400 && sq.x == 100);
        Box huge(0, 0, 3000, 2000);
        CHECK(ClampBox(&huge, Box(0, 30, 1280, 650)) && huge == Box(0, 30, 1280, 650));
        Box fits(10, 40, 200, 100);
        CHECK(ClampBox(&fits, Box(0, 30, 1280, 650)) && fits == Box(10, 40, 200, 100)); // unchanged when it fits
        CHECK(!ClampBox(&fits, Box(0, 30, 50, 50), 100, 80));
    }
}

// TV mode: the safe area, the interface factor, and Off = exactly the old results.
static void TestTvMode()
{
    // profile values
    CHECK(ParseTvMode(TvModeKey(true)) && !ParseTvMode(TvModeKey(false)));
    CHECK(ParseTvMode("ON") && ParseTvMode("1") && ParseTvMode("yes"));
    CHECK(!ParseTvMode("") && !ParseTvMode(nullptr) && !ParseTvMode("tv") && !ParseTvMode("0"));

    // safe area: 4 % of each side kept free (even pixels), centred
    const Size p720(1280, 720), p1080(1920, 1080), p1440(2560, 1440), k4(3840, 2160), w1200(1920, 1200);
    CHECK(TvSafeArea(p1080) == Box(76, 42, 1768, 996));
    CHECK(TvSafeArea(k4) == Box(152, 86, 3536, 1988));
    CHECK(TvSafeArea(p720) == Box(50, 28, 1180, 664));
    for (const Size &d : {p720, p1080, p1440, k4, w1200, Size(3440, 1440), Size(1366, 768), Size(1024, 768)})
    {
        const Box a = TvSafeArea(d);
        // the margin on each side is 3.5 .. 4 % of that side, the same left / right and top / bottom
        CHECK(a.x * 1000 >= d.w * 35 && a.x * 1000 <= d.w * 40);
        CHECK(a.y * 1000 >= d.h * 35 && a.y * 1000 <= d.h * 40);
        CHECK(a.x + a.w + a.x == d.w && a.y + a.h + a.y == d.h);
    }
    // a window that small keeps 640x480 (margins shrink, never the 1998 minimum)
    CHECK(TvSafeArea(Size(660, 490)) == Box(10, 5, 640, 480));
    CHECK(TvSafeArea(Size(640, 480)) == Box(0, 0, 640, 480));
    CHECK(TvSafeArea(Size(0, 0)) == Box(0, 0, 0, 0));

    // the factor: the largest step whose logical height stays at least 480
    CHECK(TvUiHundredths(996) == 200);   // 1080p -> 498 lines
    CHECK(TvUiHundredths(1988) == 400);  // 4K -> 496
    CHECK(TvUiHundredths(664) == 125);   // 720p -> 530
    CHECK(TvUiHundredths(1328) == 250);  // 1440p -> 530
    CHECK(TvUiHundredths(1104) == 200);  // 1920x1200 -> 552
    CHECK(TvUiHundredths(480) == 100 && TvUiHundredths(300) == 100);
    for (int h = 480; h <= 4400; h += 2)
    {
        const int f = TvUiHundredths(h);
        const int lines = RoundEven(h * 100.0 / f);
        CHECK(lines >= kMinH);
        // the next larger step would go below 480
        for (int g : kTvHundredths)
            if ( g > f )
            {
                CHECK(RoundEven(h * 100.0 / g) < kMinH);
                break;
            }
    }

    // logical size: TV mode on, AUTO, Stretch (the game resolution = the TV's own)
    CHECK(Logical(p1080, p1080, ASPECT_STRETCH, UISIZE_AUTO, true, true) == Size(884, 498));
    CHECK(Logical(k4, k4, ASPECT_STRETCH, UISIZE_AUTO, true, true) == Size(882, 496));
    CHECK(Logical(p720, p720, ASPECT_STRETCH, UISIZE_AUTO, true, true) == Size(942, 530));
    CHECK(Logical(p1440, p1440, ASPECT_STRETCH, UISIZE_AUTO, true, true) == Size(942, 530));
    // larger than the desk AUTO (1080p: 720 lines) in every case
    for (const Size &d : {p720, p1080, p1440, k4, w1200})
    {
        const Size tv = Logical(d, d, ASPECT_STRETCH, UISIZE_AUTO, true, true);
        const Size desk = Logical(d, d, ASPECT_STRETCH, UISIZE_AUTO, true, false);
        CHECK(tv.h >= kMinH && tv.w >= kMinW);
        CHECK(tv.h < desk.h);
    }
    // a size picked by hand is kept, measured on the safe area (1080p 3x: 332 -> the 480 floor)
    CHECK(Logical(p1080, p1080, ASPECT_STRETCH, UISIZE_1X, true, true) == Size(1770, 996));
    CHECK(Logical(p1080, p1080, ASPECT_STRETCH, UISIZE_1_5X, true, true) == Size(1180, 664));
    CHECK(Logical(p1080, p1080, ASPECT_STRETCH, UISIZE_3X, true, true) == Size(852, 480));
    // Keep 4:3 / Fill inside the area
    CHECK(Logical(p1080, p1080, ASPECT_KEEP43, UISIZE_AUTO, true, true) == Size(664, 498));
    CHECK(Logical(p1080, p1080, ASPECT_FILL, UISIZE_AUTO, true, true) == Size(884, 498));
    // the menus are never resized (640x480), TV mode or not
    CHECK(Logical(Size(640, 480), k4, ASPECT_STRETCH, UISIZE_AUTO, false, true) == Size(640, 480));

    // frame box: inside the safe area; Keep 4:3 centres a 4:3 box in it
    CHECK(FrameBox(Size(884, 498), p1080, ASPECT_STRETCH, true, true) == Box(76, 42, 1768, 996));
    CHECK(FrameBox(Size(640, 480), p1080, ASPECT_STRETCH, false, true) == Box(76, 42, 1768, 996));
    CHECK(FrameBox(Size(640, 480), p1080, ASPECT_KEEP43, false, true) == Box(296, 42, 1328, 996));
    CHECK(FrameBox(Size(884, 498), p1080, ASPECT_FILL, true, true) == Box(76, 42, 1768, 996));
    // a click on the area's corners maps to the logical corners; outside the area it clamps
    int lx = -1, ly = -1;
    const Box b = FrameBox(Size(884, 498), p1080, ASPECT_STRETCH, true, true);
    ToLogical(76, 42, b, Size(884, 498), &lx, &ly);
    CHECK(lx == 0 && ly == 0);
    ToLogical(76 + 1768 - 1, 42 + 996 - 1, b, Size(884, 498), &lx, &ly);
    CHECK(lx == 883 && ly == 497);
    ToLogical(5, 5, b, Size(884, 498), &lx, &ly);
    CHECK(lx == 0 && ly == 0);
    ToLogical(1919, 1079, b, Size(884, 498), &lx, &ly);
    CHECK(lx == 883 && ly == 497);

    // Off = exactly the results without the argument (the old behaviour), many shapes and settings
    const Size modes[] = {Size(640, 480), Size(1024, 768), p720, Size(1366, 768), p1080, p1440, k4, w1200,
                          Size(3440, 1440), Size(2056, 1329)};
    for (const Size &m : modes)
        for (const Size &d : modes)
            for (int a = 0; a < ASPECT_COUNT; a++)
                for (int u = 0; u < UISIZE_COUNT; u++)
                    for (int mission = 0; mission < 2; mission++)
                    {
                        const Size l = Logical(m, d, a, u, mission != 0);
                        CHECK(Logical(m, d, a, u, mission != 0, false) == l);
                        CHECK(FrameBox(l, d, a, mission != 0, false) == FrameBox(l, d, a, mission != 0));
                        // TV mode on: the frame always lies inside the safe area
                        const Size lt = Logical(m, d, a, u, mission != 0, true);
                        const Box ft = FrameBox(lt, d, a, mission != 0, true);
                        const Box sa = TvSafeArea(d);
                        CHECK(ft.x >= sa.x && ft.y >= sa.y && ft.x + ft.w <= sa.x + sa.w && ft.y + ft.h <= sa.y + sa.h);
                        CHECK(lt.w >= kMinW && lt.h >= kMinH);
                    }
}

// the F10 card while the saving-failed notice is up: no spot above the notice's last row, windows as before
static void TestNoticePlace()
{
    using DisplayLayout::Box;
    using namespace DisplayFit;
    // the notice: two text rows below the top border, two (three with the quit-again line) rows of its own font
    CHECK(NoticeBox(40, 4, 16, 2, 1024) == Box(0, 48, 1024, 32));   // y 48..79
    CHECK(NoticeBox(40, 4, 16, 3, 1024) == Box(0, 48, 1024, 48));   // y 48..95
    CHECK(NoticeBox(40, 4, 16, 0, 1024) == Box());                  // no notice
    CHECK(NoticeBox(40, 4, 0, 2, 1024) == Box(0, 48, 1024, 8));     // no tile height: never an empty notice
    const Box area(0, 40, 1024, 600);
    const Box want(201, 82, 686, 44);
    const Box wins[2] = {Box(0, 92, 682, 512), Box(0, 48, 216, 80)};   // a wide Map below, Messages on the left
    const int gap = 6;
    Box out;
    // the windows alone put the card beside Messages at the window's own Y: on the notice rows
    CHECK(PlaceBox(want, area, wins, 2, gap, &out) && out == Box(222, 48, 686, 44));
    for (int rows = 2; rows <= 3; rows++)
    {
        const Box notice = NoticeBox(40, 4, 16, rows, 1024);
        const int below = notice.y + notice.h + gap;
        if ( PlaceClearOfNotice(want, area, notice, wins, 2, gap, &out) )
        {
            CHECK(out.y >= below);
            CHECK(!Overlaps(out, notice));
            CHECK(!Overlaps(out, wins[0]) && !Overlaps(out, wins[1]));
            CHECK(Inside(out, area));
        }
        // no window: the card's own place moves down below the notice
        CHECK(PlaceClearOfNotice(Box(201, 60, 686, 44), area, notice, nullptr, 0, gap, &out) && out == Box(201, below, 686, 44));
        // a card already below the notice keeps its place
        CHECK(PlaceClearOfNotice(Box(201, 300, 686, 44), area, notice, nullptr, 0, gap, &out) && out == Box(201, 300, 686, 44));
    }
    // the counterexample with two rows: the spot beside Messages (on the notice rows) is refused and nothing else is
    // clear, so no card this frame
    CHECK(!PlaceClearOfNotice(want, area, NoticeBox(40, 4, 16, 2, 1024), wins, 2, gap, &out));
    // a shorter Map: the upward candidate is still refused, the card goes below the Map
    const Box wins2[2] = {Box(0, 92, 682, 300), Box(0, 48, 216, 80)};
    CHECK(PlaceBox(want, area, wins2, 2, gap, &out) && out.y == 48);
    CHECK(PlaceClearOfNotice(want, area, NoticeBox(40, 4, 16, 2, 1024), wins2, 2, gap, &out) && out == Box(201, 398, 686, 44));
    CHECK(PlaceClearOfNotice(want, area, NoticeBox(40, 4, 16, 3, 1024), wins2, 2, gap, &out) && out == Box(201, 398, 686, 44));
    // no room below the notice: no card (the caller skips it this frame)
    const Box small(0, 40, 1024, 100);                                   // ends at 140
    const Box block(0, 86, 1024, 54);                                    // fills everything below the notice
    CHECK(!PlaceClearOfNotice(want, small, NoticeBox(40, 4, 16, 2, 1024), &block, 1, gap, &out));
    CHECK(!PlaceClearOfNotice(want, small, NoticeBox(40, 4, 16, 3, 1024), nullptr, 0, gap, &out));   // 102 + 44 > 140
    CHECK(!PlaceClearOfNotice(want, Box(0, 40, 1024, 40), NoticeBox(40, 4, 16, 2, 1024), nullptr, 0, gap, &out));
    // no notice: exactly the old behaviour (windows: PlaceBox; none: its own place, unchecked)
    CHECK(PlaceClearOfNotice(want, area, Box(), wins, 2, gap, &out) && out == Box(222, 48, 686, 44));
    CHECK(PlaceClearOfNotice(Box(5, 5, 10, 10), area, Box(), nullptr, 0, gap, &out) && out == Box(5, 5, 10, 10));
}

// A card (F10 hint, beginner tip) among the other playfield texts: one obstacle list, moves or waits, never flickers
static void TestCardPlace()
{
    using DisplayLayout::Box;
    using namespace DisplayFit;
    const Box area(0, 40, 1024, 600);                  // y 40..639
    const Box want(169, 52, 686, 44);                  // three text rows down, centred
    const int gap = 6;
    const uint32_t settle = 1500;
    Box out;
    // nothing on the playfield: its own place, unchecked, as before
    {
        CardSpot st;
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1000, settle, &out) && out == want && st.shown);
        CHECK(PlaceCard(&st, Box(-5, -5, 10, 10), area, Box(), nullptr, 0, gap, 1016, settle, &out) && out == Box(-5, -5, 10, 10));
    }
    // each kind of obstacle on the card's own place moves it clear: message lines (left, under the top bar), the frame
    // rate (top right), the destruction caption (middle), the tooltip (bottom), and all of them at once
    const Box lines(16, 50, 520, 48), fps(940, 46, 78, 16), caption(380, 332, 264, 16), tip(300, 600, 424, 32);
    const Box kinds[4] = {lines, fps, caption, tip};
    for (int k = 0; k < 4; k++)
    {
        CardSpot st;
        const bool ok = PlaceCard(&st, want, area, Box(), &kinds[k], 1, gap, 1000, settle, &out);
        CHECK(ok);
        CHECK(!Overlaps(out, kinds[k]) && Inside(out, area));
        if ( k >= 1 )
            CHECK(out == want || !Overlaps(want, kinds[k]));   // fps (corner), caption, tooltip: not on the default place
    }
    {
        CardSpot st;
        CHECK(PlaceCard(&st, want, area, Box(), kinds, 4, gap, 1000, settle, &out));
        for (const Box &b : kinds)
            CHECK(!Overlaps(out, b));
        CHECK(Inside(out, area));
    }
    // with the saving-failed notice too: below it and clear of every obstacle
    {
        CardSpot st;
        const Box notice = NoticeBox(40, 4, 16, 3, 1024);
        CHECK(PlaceCard(&st, want, area, notice, kinds, 4, gap, 1000, settle, &out));
        CHECK(!Overlaps(out, notice) && out.y >= notice.y + notice.h + gap);
        for (const Box &b : kinds)
            CHECK(!Overlaps(out, b));
    }
    // no flicker: the same obstacles every frame give the same spot every frame
    {
        CardSpot st;
        Box first;
        int changes = 0;
        for (uint32_t t = 0; t < 5000; t += 16)
        {
            CHECK(PlaceCard(&st, want, area, Box(), kinds, 4, gap, 1000 + t, settle, &out));
            if ( t == 0 ) first = out;
            changes += !(out == first);
        }
        CHECK(changes == 0);
    }
    // an obstacle that comes and goes every half second (a tooltip under the pointer): the card moves away once and
    // stays there; it does not jump back each time the place is free for a moment
    {
        CardSpot st;
        const Box blocker(100, 50, 800, 40);           // on the card's own place
        int moves = 0, hidden = 0;
        Box last;
        bool have = false;
        // the obstacle gone: as the game passes it, no box at all (count 0; empty boxes are dropped)
        for (uint32_t t = 0; t < 6000; t += 16)
        {
            const bool on = (t / 500) % 2 == 0;
            const bool ok = PlaceCard(&st, want, area, Box(), on ? &blocker : nullptr, on ? 1 : 0, gap, 1000 + t, settle, &out);
            if ( !ok ) { hidden++; continue; }
            if ( on ) CHECK(!Overlaps(out, blocker));
            if ( have && !(out == last) ) moves++;
            last = out;
            have = true;
        }
        CHECK(hidden == 0);
        CHECK(moves == 0);   // placed clear of it at once, then kept: never back on the blinking spot
    }
    // its own place clear for good: back there after the settle time, in one move
    {
        CardSpot st;
        const Box blocker(100, 50, 800, 40);
        CHECK(PlaceCard(&st, want, area, Box(), &blocker, 1, gap, 1000, settle, &out) && !(out == want));
        const Box away = out;
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1016, settle, &out) && out == away);           // just cleared
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1016 + settle - 1, settle, &out) && out == away);
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1016 + settle, settle, &out) && out == want);  // home
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 9000, settle, &out) && out == want);
    }
    // where it sits gets blocked while its own place is still blocked: the nearest clear spot, at once
    {
        CardSpot st;
        const Box a(100, 50, 800, 40);
        CHECK(PlaceCard(&st, want, area, Box(), &a, 1, gap, 1000, settle, &out));
        const Box away = out;
        const Box ab[2] = {a, away};
        CHECK(PlaceCard(&st, want, area, Box(), ab, 2, gap, 1016, settle, &out) && !Overlaps(out, a) && !Overlaps(out, away));
    }
    // no clear spot anywhere: not drawn (it waits), then shown as soon as there is room
    {
        CardSpot st;
        const Box all(0, 40, 1024, 600);
        CHECK(!PlaceCard(&st, want, area, Box(), &all, 1, gap, 1000, settle, &out) && !st.shown);
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1016, settle, &out) && out == want && st.shown);
    }
    // another card (another size): placed afresh at its own place
    {
        CardSpot st;
        const Box a(100, 50, 800, 40);
        CHECK(PlaceCard(&st, want, area, Box(), &a, 1, gap, 1000, settle, &out) && !(out == want));
        const Box want2(200, 52, 600, 28);
        CHECK(PlaceCard(&st, want2, area, Box(), nullptr, 0, gap, 1016, settle, &out) && out == want2);
    }
    // the notice ends: the card goes back up after the settle time, never hidden in between
    {
        CardSpot st;
        const Box notice = NoticeBox(40, 4, 16, 2, 1024);
        CHECK(PlaceCard(&st, want, area, notice, nullptr, 0, gap, 1000, settle, &out) && out.y > want.y);
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1016, settle, &out) && out.y > want.y);
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1016 + settle, settle, &out) && out == want);
    }
}

// The free-space search: a card-sized clear rectangle anywhere in the playfield is found (above a window, between two
// overlays), the notice boundary holds, and where 0.8.6 would have drawn the card it is still drawn
static bool Clear(const DisplayLayout::Box &b, const DisplayLayout::Box &area, const DisplayLayout::Box *obs, int n)
{
    if ( !DisplayFit::Inside(b, area) )
        return false;
    for (int i = 0; i < n; i++)
        if ( DisplayFit::Overlaps(b, obs[i]) )
            return false;
    return true;
}

static void TestCardSearch()
{
    using DisplayLayout::Box;
    using namespace DisplayFit;
    const int gap = 6;
    const uint32_t settle = 1500;
    Box out;
    // 640x480: a map on the left below the message lines; the card fits between them, to the right of the lines' end
    {
        const Box area(0, 18, 640, 462 - 18);
        const Box obs[2] = {Box(0, 112, 280, 320), Box(16, 18, 260, 50)};
        const Box want(92, 54, 456, 44);
        CHECK(Clear(Box(92, 68, 456, 44), area, obs, 2));   // the slot exists
        CardSpot st;
        CHECK(PlaceCard(&st, want, area, Box(), obs, 2, gap, 1000, settle, &out));
        CHECK(Clear(out, area, obs, 2));
        // and in a band above a window: a window low on the screen, the lines at the top; nothing below or beside fits
        const Box obs2[2] = {Box(0, 120, 640, 342), Box(0, 18, 640, 40)};
        CardSpot st2;
        CHECK(PlaceCard(&st2, want, area, Box(), obs2, 2, gap, 1000, settle, &out) && Clear(out, area, obs2, 2));
        CHECK(out.y >= 58 && out.y + out.h <= 120);
    }
    // the sweep: random layouts in a small playfield, checked against every position: a card is placed exactly when a
    // clear spot exists, it is clear, and with a notice it stays below the notice
    {
        unsigned seed = 12345;
        auto rnd = [&seed](int n) { seed = seed * 1103515245u + 12345u; return (int)((seed >> 16) % (unsigned)n); };
        int withRoom = 0, without = 0;
        for (int iter = 0; iter < 3000; iter++)
        {
            const Box area(0, 10, 160, 110);
            const int n = rnd(11);
            Box obs[10];
            for (int i = 0; i < n; i++)
                obs[i] = Box(rnd(170) - 10, rnd(130), 5 + rnd(100), 3 + rnd(55));
            const Box want(rnd(100), 10 + rnd(60), 50 + rnd(90), 10 + rnd(30));
            const bool withNotice = rnd(4) == 0;
            const Box notice = withNotice ? Box(0, 14, 160, 8 + rnd(10)) : Box();
            Box usable = area;
            if ( withNotice )
            {
                const int top = notice.y + notice.h + gap;
                usable.h -= top - usable.y;
                usable.y = top;
            }
            bool exists = false;
            if ( n > 0 || withNotice )
                for (int y = usable.y; !exists && y + want.h <= usable.y + usable.h; y++)
                    for (int x = usable.x; !exists && x + want.w <= usable.x + usable.w; x++)
                        exists = Clear(Box(x, y, want.w, want.h), usable, obs, n);
            else
                exists = true;
            CardSpot st;
            const bool ok = PlaceCard(&st, want, area, notice, obs, n, gap, 1000, settle, &out);
            CHECK(ok == exists);
            if ( ok && (n > 0 || withNotice) )
            {
                CHECK(Clear(out, usable, obs, n));
                if ( withNotice )
                    CHECK(!Overlaps(out, notice));
            }
            (exists ? withRoom : without)++;
        }
        std::printf("card sweep: %d layouts with room, %d without\n", withRoom, without);
        CHECK(withRoom > 500 && without > 100);   // both kinds of layout were tried
    }
    // never drawn less often than 0.8.6: no clear spot, but the 0.8.6 rule would have drawn it there -> there
    {
        const Box area(0, 40, 640, 400);
        const Box all(0, 40, 640, 400);
        const Box legacy(100, 52, 400, 44);
        CardSpot st;
        CHECK(PlaceCard(&st, Box(100, 52, 400, 44), area, Box(), &all, 1, gap, 1000, settle, &out, &legacy) && out == legacy);
        CHECK(PlaceCard(&st, Box(100, 52, 400, 44), area, Box(), &all, 1, gap, 1016, settle, &out, &legacy) && out == legacy);
        CardSpot st2;
        CHECK(!PlaceCard(&st2, Box(100, 52, 400, 44), area, Box(), &all, 1, gap, 1000, settle, &out, nullptr));
    }
    // the last obstacle goes away (count 0, as the game passes it) while the card sits elsewhere: no jump on that
    // frame, home after the settle time
    {
        CardSpot st;
        const Box area(0, 40, 1024, 600), want(169, 52, 686, 44), blocker(100, 50, 800, 40);
        CHECK(PlaceCard(&st, want, area, Box(), &blocker, 1, gap, 1000, settle, &out) && !(out == want));
        const Box away = out;
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1016, settle, &out) && out == away);
        CHECK(PlaceCard(&st, want, area, Box(), &blocker, 1, gap, 1500, settle, &out) && out == away);   // back again
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1516, settle, &out) && out == away);
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1516 + settle - 1, settle, &out) && out == away);
        CHECK(PlaceCard(&st, want, area, Box(), nullptr, 0, gap, 1516 + settle, settle, &out) && out == want);
    }
}

// As CardPlace does it in the game: windows first, then this frame's texts; the fallback only through LegacyFallback
static bool PlaceAsGame(DisplayFit::CardSpot *st, const DisplayLayout::Box &want, int panelW, const DisplayLayout::Box &area,
                        const DisplayLayout::Box &notice, const std::vector<DisplayLayout::Box> &wins,
                        const std::vector<DisplayLayout::Box> &texts, uint32_t now, DisplayLayout::Box *out)
{
    std::vector<DisplayLayout::Box> all(wins);
    for (const DisplayLayout::Box &t : texts)
        if ( t.w > 0 && t.h > 0 )
            all.push_back(t);
    const int gap = 6;
    DisplayLayout::Box legacy;
    const bool fb = DisplayFit::LegacyFallback(DisplayLayout::Box(want.x, want.y, panelW, want.h), want.w, want.h, area, notice,
                                               all.data(), (int)wins.size(), all.data() + wins.size(),
                                               (int)(all.size() - wins.size()), gap, &legacy);
    return DisplayFit::PlaceCard(st, want, area, notice, all.data(), (int)all.size(), gap, now, 1500, out, fb ? &legacy : nullptr);
}

// The fallback never puts a card over text or the saving-failed notice: the three 640x480 probes
static void TestCardFallbackText()
{
    using DisplayLayout::Box;
    using namespace DisplayFit;
    const Box area(0, 16, 640, 446);                 // playfield y 16..461
    const Box want(124, 52, 392, 44);                // the card as seen; its panel texture is 64 px wider
    const int pw = 392 + 64;
    Box out;
    // 1. a 500x360 map at (0,104) and the notice (0,40,640,24): no clear spot below the notice; 0.8.6's tip rule would
    //    have drawn over the notice -> no card
    {
        CardSpot st;
        const Box notice(0, 40, 640, 24);
        const bool ok = PlaceAsGame(&st, want, pw, area, notice, {Box(0, 104, 500, 360)}, {}, 1000, &out);
        CHECK(!ok || (!Overlaps(out, notice) && out.y >= notice.y + notice.h));
        CHECK(!ok);
    }
    // 2. the map leaves a band below it, where 0.8.6's place was; four new message rows fill that band -> the card waits,
    //    never over the rows; frame after frame
    {
        CardSpot st;
        const Box map(0, 16, 640, 380), rows(16, 400, 300, 48);
        Box legacy;
        CHECK(LegacyFallback(Box(want.x, want.y, pw, want.h), want.w, want.h, area, Box(), &map, 1, nullptr, 0, 6, &legacy));
        CHECK(Overlaps(legacy, rows));                 // 0.8.6's place is on the rows
        for (uint32_t t = 0; t < 3000; t += 16)
        {
            const bool ok = PlaceAsGame(&st, want, pw, area, Box(), {map}, {rows}, 1000 + t, &out);
            CHECK(!ok || !Overlaps(out, rows));
            CHECK(!ok);
        }
    }
    // 3. a 500x396 map at (0,16) and a two-row tooltip (212,437,216,24) in the bottom band -> no card over the tooltip
    {
        CardSpot st;
        const Box tip(212, 437, 216, 24);
        const bool ok = PlaceAsGame(&st, want, pw, area, Box(), {Box(0, 16, 500, 396)}, {tip}, 1000, &out);
        CHECK(!ok || !Overlaps(out, tip));
        CHECK(!ok);
        // the tooltip gone: the 0.8.6 place below the map (clear) is used again
        CardSpot st2;
        CHECK(PlaceAsGame(&st2, want, pw, area, Box(), {Box(0, 16, 500, 396)}, {}, 1000, &out));
    }
    // the fallback itself: accepted where it crosses no text and not the notice, refused on each
    {
        Box fb;
        const Box map(0, 16, 640, 380);
        CHECK(LegacyFallback(Box(want.x, want.y, pw, want.h), want.w, want.h, area, Box(), &map, 1, nullptr, 0, 6, &fb) &&
              fb.w == want.w && fb.h == want.h && !Overlaps(fb, map));
        const Box texts[5] = {Box(fb.x, fb.y, 10, 10), Box(fb.x + fb.w - 1, fb.y + 5, 60, 12), Box(200, fb.y + fb.h - 1, 50, 12),
                              Box(fb.x + 100, fb.y + 10, 20, 12), Box(0, 0, 640, 470)};
        for (const Box &t : texts)
        {
            Box f2;
            CHECK(!LegacyFallback(Box(want.x, want.y, pw, want.h), want.w, want.h, area, Box(), &map, 1, &t, 1, 6, &f2));
        }
        const Box beside(fb.x + fb.w, fb.y, 40, 12);   // touching, not crossing
        Box f3;
        CHECK(LegacyFallback(Box(want.x, want.y, pw, want.h), want.w, want.h, area, Box(), &map, 1, &beside, 1, 6, &f3));
    }
}

// Changing Interface size or TV mode in Options (title menus) applies without a restart: the menus keep the chosen
// mode whatever the size (so nothing on the Options page changes; the row's hint says so), and the next mission
// start lays out from the settings alone, so any order of changes gives the size a fresh start would.
static void TestSwitchBetweenMissions()
{
    const Size menuMode(640, 480);
    const Size screens[2] = {Size(1920, 1080), Size(2056, 1329)};
    // the mission's logical size per size (AUTO, 1x, 1.5x, 2x, 3x), aspect AUTO, TV mode off / on
    const Size want[2][2][UISIZE_COUNT] = {
        {{Size(1280, 720), Size(1920, 1080), Size(1280, 720), Size(960, 540), Size(852, 480)},
         {Size(884, 498), Size(1770, 996), Size(1180, 664), Size(884, 498), Size(852, 480)}},
        {{Size(1026, 664), Size(2054, 1328), Size(1370, 886), Size(1026, 664), Size(742, 480)},
         {Size(758, 490), Size(1894, 1224), Size(1262, 816), Size(946, 612), Size(742, 480)}}};
    for (int i = 0; i < 2; i++)
    {
        const Size d = screens[i];
        for (int tv = 0; tv < 2; tv++)
        {
            const Box menuBox = FrameBox(menuMode, d, ASPECT_AUTO, false, tv != 0);
            for (int s = 0; s < UISIZE_COUNT; s++)
            {
                // the menus: the chosen mode and the same box at every size
                CHECK(Logical(menuMode, d, ASPECT_AUTO, s, false, tv != 0) == menuMode);
                CHECK(FrameBox(menuMode, d, ASPECT_AUTO, false, tv != 0) == menuBox);
                // a mission: the size's own layout
                CHECK(Logical(d, d, ASPECT_AUTO, s, true, tv != 0) == want[i][tv][s]);
            }
            // the four sizes picked by hand are four different layouts (each switch shows)
            for (int a = UISIZE_1X; a < UISIZE_COUNT; a++)
                for (int b = a + 1; b < UISIZE_COUNT; b++)
                    CHECK(want[i][tv][a] != want[i][tv][b]);
        }
        // TV mode moves the menus' box into the safe area (the one change the title menus show at once)
        CHECK(!(FrameBox(menuMode, d, ASPECT_AUTO, false, true) == FrameBox(menuMode, d, ASPECT_AUTO, false, false)));

        // 20 rounds through every size (Options' order: AUTO -> 1x -> 1.5x -> 2x -> 3x -> AUTO), TV mode toggled
        // every round: each step's layout equals a fresh start's with the same settings
        int s = UISIZE_AUTO;
        bool tv = false;
        for (int r = 0; r < 20; r++)
        {
            for (int k = 0; k < UISIZE_COUNT; k++)
            {
                s = NextUiSize(s);
                CHECK(Logical(d, d, ASPECT_AUTO, s, true, tv) == want[i][tv ? 1 : 0][s]);
            }
            tv = !tv;
        }
        CHECK(s == UISIZE_AUTO && !tv);
    }
}

int main()
{
    TestKeys();
    TestAuto();
    TestAutoMenus43();
    TestLogical();
    TestAutoSize();
    TestFitDecision();
    TestPlace();
    TestNoticePlace();
    TestCardPlace();
    TestCardSearch();
    TestCardFallbackText();
    TestBox();
    TestHighDpiPointer();
    TestBacking();
    TestDowngrade();
    TestWideSizes();
    TestInvert();
    TestProfileKeys();
    TestTvMode();
    TestSwitchBetweenMissions();
    if ( failures )
    {
        std::printf("display_layout_test: %d FAILED\n", failures);
        return 1;
    }
    std::printf("display_layout_test: all passed\n");
    return 0;
}
