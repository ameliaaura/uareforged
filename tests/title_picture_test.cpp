// The Reforged title picture and its button layout (src/title_picture.h). No SDL, no GL:
//   c++ -std=c++14 -Wall -Isrc tests/title_picture_test.cpp -o /tmp/tpt && /tmp/tpt
#include "title_picture.h"

#include <cstdio>
#include <cstdint>
#include <vector>

namespace TP = TitlePicture;

static long checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { if ( ++failures <= 20 ) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

struct Img
{
    int w, h;
    std::vector<uint8_t> px;
    Img(int w_, int h_, uint8_t v) : w(w_), h(h_), px((size_t)w_ * h_ * 4, v) { for ( size_t i = 3; i < px.size(); i += 4 ) px[i] = 255; }
    uint8_t *At(int x, int y) { return &px[((size_t)y * w + x) * 4]; }
    // fill picture-unit rect (640x480 units) with a grey
    void Fill(float x0, float y0, float x1, float y1, uint8_t v)
    {
        const float k = w / 640.f;
        for ( int y = (int)(y0 * k); y < (int)(y1 * k); y++ )
            for ( int x = (int)(x0 * k); x < (int)(x1 * k); x++ )
            {
                uint8_t *p = At(x, y);
                p[0] = p[1] = p[2] = v;
            }
    }
    int Grey(float ux, float uy) { const float k = w / 640.f; return At((int)(ux * k), (int)(uy * k))[1]; }
};

static void Layout()
{
    // eight buttons, the first and last on the 1998 places, evenly spaced
    CHECK(TP::kButtons == 8);
    CHECK(std::fabs(TP::ButtonY(0) - 0.2291666666666666) < 1e-9);
    CHECK(std::fabs(TP::ButtonY(7) - 0.7958333333333333) < 0.001);
    for ( int i = 1; i < TP::kButtons; i++ )
        CHECK(std::fabs((TP::ButtonY(i) - TP::ButtonY(i - 1)) - TP::kStepY) < 1e-9);

    // every button fits inside the panel and inside the band the Cinema page covers (18 % .. 90.5 %),
    // with a button up to 5 % of the screen tall (the tallest the title uses at any interface size)
    for ( int i = 0; i < TP::kButtons; i++ )
    {
        const double top = TP::ButtonY(i), bottom = top + 0.05;
        CHECK(top >= TP::kPanelY0 / 480.0);
        CHECK(bottom <= TP::kPanelY1 / 480.0);
        CHECK(top >= 0.18 && bottom <= 0.905);
        if ( i > 0 )
            CHECK(TP::ButtonY(i - 1) + 0.05 < top); // no overlap
    }

    // each button sits in its slot strip like the 1998 first button in the baked first slot
    for ( int i = 0; i < TP::kButtons; i++ )
    {
        const float top = (float)(TP::ButtonY(i) * 480.0);
        CHECK(TP::SlotTop(i) <= top && top < TP::SlotTop(i) + TP::kSlotH);
        CHECK(TP::SlotTop(i) >= TP::kPanelY0 && TP::SlotTop(i) + TP::kSlotH <= TP::kPanelY1);
        if ( i > 0 )
            CHECK(TP::SlotTop(i - 1) + TP::kSlotH <= TP::SlotTop(i)); // strips never overlap
    }
    CHECK(std::fabs(TP::SlotTop(0) - TP::kSlotSrcY) < 0.01f);

    // version label ends left of the language button; the language button stays on screen
    CHECK(TP::kVerX + TP::kVerW < TP::kLangX);
    CHECK(TP::kLangX + 0.1 <= 1.0);
}

static void Compose(int scale)
{
    const int W = 640 * scale, H = 480 * scale;
    // modern: dark picture with a bright baked slot (first slot) and a bright divider + a slot where the
    // sixth button now goes, and frame lines outside the panel; classic: a mid-grey painting
    Img modern(W, H, 20), classic(W, H, 90), out(W, H, 0);
    modern.Fill(TP::kSlotX0 + 8, 108, TP::kSlotX1 - 8, 110, 200);   // first slot's top edge
    modern.Fill(TP::kPanelX0 + 20, 320, TP::kPanelX1 - 20, 322, 200); // the 1998 second divider
    modern.Fill(20, 200, 24, 300, 230);                              // a frame line left of the panel
    TP::Compose(modern.px.data(), W * 4, classic.px.data(), W * 4, W, H, out.px.data(), W * 4);

    // opaque everywhere
    bool opaque = true;
    for ( size_t i = 3; i < out.px.size(); i += 4 ) opaque &= out.px[i] == 255;
    CHECK(opaque);

    // the baked divider is gone from the panel
    CHECK(out.Grey(320, 321) < 60);
    // the first slot's frame is under every button
    for ( int i = 0; i < TP::kButtons; i++ )
        CHECK(out.Grey(320, TP::SlotTop(i) + (108.5f - TP::kSlotSrcY)) > 150);
    // between slots the panel is calm: dark, close to the fill (+ a little painting)
    for ( int i = 0; i + 1 < TP::kButtons; i++ )
    {
        const float mid = TP::SlotTop(i) + TP::kSlotH + 4;
        const int g = out.Grey(320, mid);
        CHECK(g >= 20 && g < 40);
    }
    // the panel trace is even: same value across the panel between slots (uniform painting)
    CHECK(std::abs(out.Grey(230, 140) - out.Grey(410, 140)) <= 2);

    // round the panel the painting shows (brighter than the modern 20), frame lines stay on top
    CHECK(out.Grey(150, 250) > 40);
    CHECK(out.Grey(22, 250) > 140);
    // corners and the bottom edge darker than the middle-left
    CHECK(out.Grey(4, 4) < out.Grey(150, 250));
    CHECK(out.Grey(150, 478) < out.Grey(150, 250));
}

int main()
{
    Layout();
    Compose(3);
    Compose(4);
    std::printf("title_picture_test: %ld checks, %ld failures\n", checks, failures);
    return failures ? 1 : 0;
}
