// Where in-mission windows may sit (src/gui_place.h, used by GuiList::SetRect and by dragging a window by its
// title) and how many rows fit between the bars (the in-mission menu's controller page). No engine:
//   c++ -std=c++14 -Wall -Isrc tests/gui_place_test.cpp -o /tmp/gpt && /tmp/gpt
#include "gui_place.h"

#include <cstdio>

static long checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { if ( ++failures <= 30 ) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static unsigned rng = 20261130;
static int RandIn(int a, int b) { rng = rng * 1103515245u + 12345u; return a + (int)(((rng >> 8) & 0xFFFFFF) % (unsigned)(b - a + 1)); }

// The stock interface: a 15-row energy bar at the top, a 32-row toolbar at the bottom; the in-mission menu has a
// 16-row title, 2 + 2 border rows and 24-row entries (title + borders = 20).
static const int kUp = 15, kDown = 32, kFixed = 20, kRow = 24;
static int MenuH(int rows) { return kFixed + rows * kRow; }

// The 1998 SetRect clamp, as it was before the windows were kept on the screen.
static void Old1998(int W, int H, int up, int down, int w, int h, int &x, int &y)
{
    if ( x < 0 ) x = 0;
    if ( y < up ) y = up;
    if ( w + x >= W ) x = W - w;
    if ( h + y >= H - down ) y = H - down - h;
}

// The 0.8.8 title drag clamp.
static void Old088Drag(int W, int H, int up, int down, int w, int h, int &x, int &y)
{
    if ( x >= 0 ) { if ( w + x > W ) x = W - w; } else x = 0;
    if ( y >= up ) { if ( h + y > H - down ) y = H - down - h; } else y = up;
}

static void TestStock480()
{
    // 0.8.8: the 18-row controller page (452 rows) at a 480-row interface went to y = -4 (SetRect) and, dragged
    // above the top, to y = 15 with its lower edge at 467 (over the toolbar)
    int x = 130, y = -1;
    Old1998(640, 480, kUp, kDown, 380, MenuH(18), x, y);
    CHECK(y == -4);
    x = 130; y = -30;
    Old088Drag(640, 480, kUp, kDown, 380, MenuH(18), x, y);
    CHECK(y == 15 && y + MenuH(18) == 467);
    // now: whatever is asked, a window taller than the room never starts above the screen
    for (int ask = -500; ask <= 500; ask += 7)
    {
        x = 130; y = ask;
        GuiPlace::Clamp(640, 480, kUp, kDown, 380, MenuH(18), x, y);
        CHECK(y == 0 && x == 130);
    }
    // the page as it is laid out now at 480 rows: 17 rows fit between the bars (3 hint rows instead of 4)
    CHECK(GuiPlace::RowsThatFit(480, kUp, kDown, kFixed, kRow) == 17);
    for (int ask = -500; ask <= 500; ask += 3)
    {
        x = 130; y = ask;
        GuiPlace::Clamp(640, 480, kUp, kDown, 380, MenuH(17), x, y);
        CHECK(y >= kUp && y + MenuH(17) <= 480 - kDown);   // clear of the energy bar and the toolbar
    }
    // a window wider than the screen starts at its left edge
    x = 50; y = 100;
    GuiPlace::Clamp(640, 480, kUp, kDown, 700, 100, x, y);
    CHECK(x == 0 && y == 100);
    x = -80; y = 100;
    GuiPlace::Clamp(640, 480, kUp, kDown, 700, 100, x, y);
    CHECK(x == 0);
}

static void TestRows()
{
    // 18 rows (the whole controller page) need 499 interface rows; 484..498 hold 17
    CHECK(GuiPlace::RowsThatFit(499, kUp, kDown, kFixed, kRow) == 18);
    CHECK(GuiPlace::RowsThatFit(498, kUp, kDown, kFixed, kRow) == 17);
    CHECK(GuiPlace::RowsThatFit(484, kUp, kDown, kFixed, kRow) == 17);
    CHECK(GuiPlace::RowsThatFit(482, kUp, kDown, kFixed, kRow) == 17);
    CHECK(GuiPlace::RowsThatFit(720, kUp, kDown, kFixed, kRow) == 27);
    CHECK(GuiPlace::RowsThatFit(320, kUp, kDown, kFixed, kRow) == 10);   // a custom 320-row canvas
    CHECK(GuiPlace::RowsThatFit(90, kUp, kDown, kFixed, kRow) == 0);
    CHECK(GuiPlace::RowsThatFit(0, kUp, kDown, kFixed, kRow) == 0);
    CHECK(GuiPlace::RowsThatFit(480, kUp, kDown, kFixed, 0) == 0);
    // the controller page's hint rows (yw_game_ui.cpp DskHintRoom): 14 setting rows + up to 4 hints
    for (int H = 240; H <= 2200; H += 2)
    {
        const int fit = GuiPlace::RowsThatFit(H, kUp, kDown, kFixed, kRow);
        int hints = fit - 14;
        hints = hints < 0 ? 0 : (hints > 4 ? 4 : hints);
        if ( H >= 499 )
            CHECK(hints == 4);   // the page as in 0.8.8
        if ( H >= 403 )
            CHECK(kUp + MenuH(14 + hints) <= H - kDown);   // the reduced page fits between the bars
        else
            CHECK(hints == 0);
    }
}

// For every window that fits between the bars the rule is the 1998 one, for SetRect and for dragging alike; for
// every window it never starts above or left of the screen.
static void TestRandom()
{
    int fitting = 0, larger = 0;
    for (int r = 0; r < 200000; r++)
    {
        const int W = RandIn(320, 3840), H = RandIn(200, 2160);
        const int up = RandIn(0, 20), down = RandIn(0, 40);
        const int w = RandIn(16, W + 200), h = RandIn(16, H + 200);
        const int ax = RandIn(-3000, 4000), ay = RandIn(-3000, 3000);
        int x = ax, y = ay;
        GuiPlace::Clamp(W, H, up, down, w, h, x, y);
        CHECK(x >= 0 && y >= 0);
        const bool fitsW = w <= W, fitsH = h <= H - up - down;
        if ( fitsW )
            CHECK(x + w <= W);
        if ( fitsH )
            CHECK(y >= up && y + h <= H - down);
        if ( fitsW && fitsH )
        {
            fitting++;
            int ox = ax, oy = ay, dx = ax, dy = ay;
            Old1998(W, H, up, down, w, h, ox, oy);
            Old088Drag(W, H, up, down, w, h, dx, dy);
            CHECK(x == ox && y == oy);
            CHECK(x == dx && y == dy);
        }
        else
        {
            larger++;
            if ( !fitsH )
                CHECK(y == (H - down - h > 0 ? H - down - h : 0));   // the same place wherever it is asked for
        }
    }
    CHECK(fitting > 10000 && larger > 10000);
}

int main()
{
    TestStock480();
    TestRows();
    TestRandom();
    std::printf("gui_place: %ld checks, %ld failed\n", checks, failures);
    return failures ? 1 : 0;
}
