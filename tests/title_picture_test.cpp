// The Reforged title picture and its button layout (src/title_picture.h). No SDL, no GL:
//   c++ -std=c++14 -Wall -Isrc tests/title_picture_test.cpp -o /tmp/tpt && /tmp/tpt
#include "title_picture.h"

#include <cstdio>
#include <cstdint>
#include <string>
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
    // ten buttons (nine in the Quest and VR builds: no SKIRMISH; CO-OP CAMPAIGN in every build), the first and last on
    // the 1998 places, evenly spaced (CI builds this test once more with UA_VR_ENABLED for the VR title)
    CHECK(TP::kButtons == 8 + TP::kSkirm + TP::kCoop);
    CHECK(TP::kCoopButton);
#if defined(__ANDROID__) || defined(UA_VR_ENABLED)
    CHECK(!TP::kSkirmishButton && TP::kButtons == 9);
#else
    CHECK(TP::kSkirmishButton && TP::kButtons == 10);
    // the desktop places are the ones they were before the VR title got CO-OP CAMPAIGN
    CHECK(std::fabs(TP::kClassicSkirmY - 0.35) < 1e-12 && std::fabs(TP::kClassicCoopY - 0.3917) < 1e-12);
    CHECK(std::fabs(TP::kClassicContY - 0.18) < 1e-12 && std::fabs(TP::kClassicContCapY - 0.22) < 1e-12);
    CHECK(std::fabs(TP::kClassicGameY - 0.2583) < 1e-12 && std::fabs(TP::kClassicNetY - 0.3021) < 1e-12);
    CHECK(std::fabs(TP::kClassicSkirmYC - 0.3458) < 1e-12 && std::fabs(TP::kClassicCoopYC - 0.3896) < 1e-12);
#endif
    // the slot strips: the baked height, squeezed only for the eleven buttons with CONTINUE (a 3-unit gap kept)
    CHECK(TP::SlotStripH(false) == TP::kSlotH);
    CHECK(TP::SlotStripH(true) <= TP::kSlotH && TP::SlotStripH(true) > 20.f);
    CHECK(TP::kCoopButton || TP::SlotStripH(true) == TP::kSlotH);
    CHECK(std::fabs(TP::ButtonY(0) - 0.2291666666666666) < 1e-9);
    CHECK(std::fabs(TP::ButtonY(TP::kButtons - 1) - 0.7958333333333333) < 0.001);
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

static void LayoutContinue()
{
    // ten buttons: CONTINUE, its caption line, then the nine in order; all in the panel and the Cinema band, a 5 %
    // button never touching the next; CONTINUE's slot from the panel's top edge, the caption between it and GAME
    CHECK(TP::kButtonsC == TP::kButtons + 1);
    for ( int i = 0; i < TP::kButtonsC; i++ )
    {
        const double top = TP::ButtonYC(i), bottom = top + 0.05;
        CHECK(top >= TP::kPanelY0 / 480.0 - 1e-9);
        CHECK(bottom <= TP::kPanelY1 / 480.0);
        CHECK(top >= 0.18 && bottom <= 0.905);
        if ( i > 1 )
            CHECK(TP::ButtonYC(i - 1) + 0.05 < top);
        CHECK(TP::SlotTopC(i) >= TP::kPanelY0 - 0.01f && TP::SlotTopC(i) + TP::kSlotH <= TP::kPanelY1);
        if ( i > 0 )
            CHECK(TP::SlotTopC(i - 1) + TP::kSlotH <= TP::SlotTopC(i));
    }
    CHECK(TP::ButtonYC(0) + 0.05 <= TP::kContCapY);          // the caption below a 5 % CONTINUE
    CHECK(TP::kContCapY + 0.05 <= TP::ButtonYC(1));          // a 5 % caption line before GAME
    CHECK(TP::SlotTopC(0) + TP::kSlotH <= TP::kContCapY * 480.0);
    CHECK(std::fabs(TP::ButtonYC(TP::kButtonsC - 1) - TP::kContLastY) < 1e-9);
    CHECK(TP::SlotTopC(0) >= TP::kSlotSrcY - 0.01f);           // clear of the wordmark's soft lower edge

    // the 1998 look with CONTINUE: CONTINUE, its caption, GAME, NETWORK, SKIRMISH (and CO-OP) above INPUT (0.4333), which
    // keeps its place; the buttons after the caption evenly spaced, a drawn button (3.3 %) never touching the next
    const double kInputY = 0.4333333333333334, drawn = TP::kClassicBtnDrawnH;
    CHECK(TP::kClassicContY >= 0.18);
    CHECK(TP::kClassicContY + TP::kClassicBtnH <= TP::kClassicContCapY + 1e-9);
    CHECK(TP::kClassicContCapY + 0.03 <= TP::kClassicGameY + 1e-9);
    CHECK(TP::kClassicGameY + drawn < TP::kClassicNetY);
    if ( TP::kCoopButton && !TP::kSkirmishButton )
    {
        // the Quest and the VR builds: CO-OP alone, in the places SKIRMISH alone had (middle of the 1998 gap; with
        // CONTINUE: CONTINUE, caption, GAME, NETWORK and CO-OP above INPUT, evenly)
        CHECK(std::fabs(TP::kClassicCoopY - 0.3708) < 1e-9);
        CHECK(std::fabs(TP::kClassicContY - 0.2291666666666666) < 1e-9 && std::fabs(TP::kClassicNetY - 0.35) < 1e-9);
        const double ys[] = {TP::kClassicGameY, TP::kClassicNetY, TP::kClassicCoopYC, kInputY};
        for ( int i = 1; i < 4; i++ )
        {
            CHECK(ys[i - 1] + drawn + 0.005 < ys[i]);
            CHECK(std::fabs((ys[i] - ys[i - 1]) - (ys[1] - ys[0])) < 0.002);
        }
        const double net = 0.3083333333333334;
        CHECK(net + drawn < TP::kClassicCoopY && TP::kClassicCoopY + drawn < kInputY);
        CHECK(std::fabs((TP::kClassicCoopY - net) - (kInputY - TP::kClassicCoopY)) < 0.002);
        CHECK(std::fabs(TP::kClassicCinemaY - 0.6541666666666667) < 1e-12);
    }
    else if ( TP::kCoopButton )
    {
        const double ys[] = {TP::kClassicGameY, TP::kClassicNetY, TP::kClassicSkirmYC, TP::kClassicCoopYC, kInputY};
        for ( int i = 1; i < 5; i++ )
        {
            CHECK(ys[i - 1] + drawn + 0.005 < ys[i]);                                   // a visible gap
            CHECK(std::fabs((ys[i] - ys[i - 1]) - (ys[1] - ys[0])) < 0.002);           // evenly spaced
        }
        // without CONTINUE: SKIRMISH and CO-OP in the gap between NETWORK's slab (0.3083) and INPUT's, evenly
        const double net = 0.3083333333333334;
        CHECK(net + drawn < TP::kClassicSkirmY && TP::kClassicSkirmY + drawn < TP::kClassicCoopY && TP::kClassicCoopY + drawn < kInputY);
        CHECK(std::fabs((TP::kClassicSkirmY - net) - (TP::kClassicCoopY - TP::kClassicSkirmY)) < 0.002);
        CHECK(std::fabs((TP::kClassicCoopY - TP::kClassicSkirmY) - (kInputY - TP::kClassicCoopY)) < 0.002);
        // CINEMA keeps its 1998 place
        CHECK(std::fabs(TP::kClassicCinemaY - 0.6541666666666667) < 1e-12);
    }
    else
    {
        // the builds without CO-OP keep the places they had
        CHECK(std::fabs(TP::kClassicContY - 0.2291666666666666) < 1e-9);
        CHECK(std::fabs(TP::kClassicGameY - 0.3083333333333334) < 1e-9);
        CHECK(std::fabs(TP::kClassicCinemaY - 0.6541666666666667) < 1e-12);
        if ( TP::kSkirmishButton )
        {
            CHECK(TP::kClassicNetY + drawn < TP::kClassicSkirmYC);
            CHECK(TP::kClassicSkirmYC + drawn < kInputY);
            CHECK(TP::kClassicGameY + TP::kClassicBtnH < TP::kClassicSkirmY);
            CHECK(TP::kClassicSkirmY + TP::kClassicBtnH < kInputY);
        }
        else
        {
            CHECK(std::fabs(TP::kClassicNetY - 0.3708) < 1e-9 && std::fabs(TP::kStepY - 0.081) < 1e-9);
            CHECK(TP::kClassicNetY + 0.05 < kInputY);
        }
    }
}

static void ComposeContinue(int scale)
{
    const int W = 640 * scale, H = 480 * scale;
    Img modern(W, H, 20), classic(W, H, 90), out(W, H, 0), eight(W, H, 0);
    modern.Fill(TP::kSlotX0 + 8, 108, TP::kSlotX1 - 8, 110, 200);   // first slot's top edge
    TP::Compose(modern.px.data(), W * 4, classic.px.data(), W * 4, W, H, out.px.data(), W * 4, true);
    TP::Compose(modern.px.data(), W * 4, classic.px.data(), W * 4, W, H, eight.px.data(), W * 4);
    // a slot frame under each of the nine buttons, calm panel between them
    for ( int i = 0; i < TP::kButtonsC; i++ )
        { const int g = out.Grey(320, TP::SlotTopC(i) + (108.5f - TP::kSlotSrcY)); if ( g <= 150 ) std::printf("slot %d top %.1f grey %d\n", i, TP::SlotTopC(i), g); CHECK(g > 150); }
    for ( int i = 0; i + 1 < TP::kButtonsC; i++ )
    {
        const float mid = TP::SlotTopC(i) + TP::SlotStripH(true) + 1.5f;
        const int g = out.Grey(320, mid);
        CHECK(g >= 20 && g < 40);
    }
    // the default (no CONTINUE) is the eight-slot picture, byte for byte as before the parameter existed
    Img again(W, H, 0);
    TP::Compose(modern.px.data(), W * 4, classic.px.data(), W * 4, W, H, again.px.data(), W * 4, false);
    CHECK(again.px == eight.px);
    // outside the panel both are the same picture
    CHECK(out.Grey(150, 250) == eight.Grey(150, 250) && out.Grey(22, 250) == eight.Grey(22, 250));
}

static void Compose(int scale)
{
    const int W = 640 * scale, H = 480 * scale;
    // modern: dark picture with a bright baked slot (first slot) and a bright divider + a slot where the
    // sixth button now goes, and frame lines outside the panel; classic: a mid-grey painting
    Img modern(W, H, 20), classic(W, H, 90), out(W, H, 0);
    modern.Fill(TP::kSlotX0 + 8, 108, TP::kSlotX1 - 8, 110, 200);   // first slot's top edge
    const float div = TP::SlotTop(6) + TP::kSlotH + 1;              // a baked divider between two slots
    modern.Fill(TP::kPanelX0 + 20, div, TP::kPanelX1 - 20, div + 2, 200);
    modern.Fill(20, 200, 24, 300, 230);                              // a frame line left of the panel
    TP::Compose(modern.px.data(), W * 4, classic.px.data(), W * 4, W, H, out.px.data(), W * 4);

    // opaque everywhere
    bool opaque = true;
    for ( size_t i = 3; i < out.px.size(); i += 4 ) opaque &= out.px[i] == 255;
    CHECK(opaque);

    // the baked divider is gone from the panel
    CHECK(out.Grey(320, div + 1) < 60);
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

// The same painting sits under both live button layouts. Changes to the
// seven old faces must not show through at the new button positions.
static void Desktop(int scale)
{
    const int W = 640*scale, H = 480*scale;
    const int pitch = W*4+12;
    Img painting(W,H,70), alternate(W,H,70);
    for ( int y : {118,156,216,254,292,352,390} )
        alternate.Fill(211,y-10,425,y+10,240);
    std::vector<uint8_t> normal(size_t(pitch)*H,23), cont = normal;
    TP::Compose(nullptr,0,painting.px.data(),W*4,W,H,normal.data(),pitch);
    TP::Compose(nullptr,0,alternate.px.data(),W*4,W,H,cont.data(),pitch,true);
    CHECK(normal == cont);
    bool opaque = true, padded = true;
    for ( int y=0; y<H; ++y )
    {
        const auto *row = normal.data()+size_t(y)*pitch;
        for ( int x=0; x<W; ++x ) opaque &= row[x*4+3] == 255;
        for ( int i=W*4; i<pitch; ++i ) padded &= row[i] == 23;
    }
    CHECK(opaque && padded);
    auto rgb = [&](int x, int y) { return normal.data()+size_t(y)*scale*pitch+4*x*scale; };
    const auto *coil = rgb(80,200), *mast = rgb(475,293);
    CHECK(coil[2] > coil[0] && mast[0] > mast[2]);
    CHECK(rgb(320,250)[1] < coil[1]);
    CHECK(rgb(320,250)[1] < rgb(320,60)[1]);
    CHECK(rgb(320,478)[1] < rgb(320,60)[1]);
}

// The expansion titles: the same seven strips bridged (their faces and captions gone), no base lights (1x too: the
// Reforged look on a 1x interface surface).
static void DesktopExpansion(int scale)
{
    const int W = 640*scale, H = 480*scale;
    Img painting(W,H,70), faces(W,H,70);
    // the Ghorkov faces: 14 rows tall with a dark frame, captions in a bright grey
    for ( int y : {118,156,216,254,292,352,390} )
    {
        faces.Fill(211,y-9,425,y+9,20);
        faces.Fill(214,y-7,422,y+7,150);
        faces.Fill(300,y-3,340,y+3,250);
    }
    std::vector<uint8_t> plain(size_t(W)*4*H), withFaces = plain, base = plain, baseDefault = plain;
    TP::Desktop(painting.px.data(),W*4,W,H,plain.data(),W*4,false);
    TP::Desktop(faces.px.data(),W*4,W,H,withFaces.data(),W*4,false);
    // the faces and captions do not show: inside the strips the result is the plain painting's
    auto at = [&](std::vector<uint8_t> &v, float ux, float uy) { return &v[(size_t)(uy*scale)*W*4+(size_t)(ux*scale)*4]; };
    for ( int y : {118,156,216,254,292,352,390} )
        for ( float ux : {216.f,260.f,320.f,380.f,420.f} )
            for ( float dy : {-6.f,0.f,2.f,6.f} )
                for ( int q=0; q<3; ++q )
                    CHECK(std::abs(at(withFaces,ux,y+dy)[q]-at(plain,ux,y+dy)[q]) <= 1);
    // no base lights: a flat grey stays grey (the base adds blue at the coils and amber at the mast)
    const uint8_t *coil = at(plain,80,200), *mast = at(plain,475,293);
    CHECK(coil[0] == coil[1] && coil[1] == coil[2]);
    CHECK(mast[0] == mast[1] && mast[1] == mast[2]);
    // the base lights change the result (DesktopBaseline pins the base title's to rc-093's)
    TP::Desktop(painting.px.data(),W*4,W,H,base.data(),W*4,true);
    TP::Desktop(painting.px.data(),W*4,W,H,baseDefault.data(),W*4);
    CHECK(base == baseDefault);
    CHECK(base != plain);
    // the same control-area darkening and footer as the base title
    CHECK(at(plain,320,250)[1] < at(plain,320,60)[1]);
    CHECK(at(plain,320,478)[1] < at(plain,320,60)[1]);
}

// Fixed results on a fixed coloured painting (FNV-1a of the output): the base title's are the values rc-093's
// title_picture.h gives (its Desktop had no baseLights), so the base composition is unchanged at 1x and 3x; the
// expansions' are this version's. Two exact sets: the compiler may fuse a multiply and an add into one rounding
// (clang on arm64 does by default) or not (x86-64 without FMA, -ffp-contract=off); both sets were taken from rc-093's
// header and this one under each mode.
static uint32_t Fnv(const std::vector<uint8_t> &v)
{
    uint32_t h = 2166136261u;
    for ( uint8_t b : v ) { h ^= b; h *= 16777619u; }
    return h;
}

static void DesktopBaseline()
{
    struct { int scale; uint32_t base, expansion, baseUnfused, expansionUnfused; } want[] = {
        {1, 0x76d105d7u, 0xbe034336u, 0x73be3458u, 0xbe034336u},
        {3, 0xb1e2d036u, 0xe217214bu, 0xf184b487u, 0x2336b621u}};
    for ( const auto &w : want )
    {
        const int W = 640*w.scale, H = 480*w.scale;
        std::vector<uint8_t> in(size_t(W)*H*4), out(in.size());
        for ( int y=0; y<H; ++y )
            for ( int x=0; x<W; ++x )
            {
                uint8_t *q = &in[(size_t(y)*W+x)*4];
                q[0] = uint8_t((x*7+y*3)&255); q[1] = uint8_t((x*3+y*11)&255); q[2] = uint8_t((x+y)&255); q[3] = 255;
            }
        TP::Desktop(in.data(),W*4,W,H,out.data(),W*4,true);
        const uint32_t b = Fnv(out);
        TP::Desktop(in.data(),W*4,W,H,out.data(),W*4,false);
        const uint32_t e = Fnv(out);
        // one mode for both results (a run never mixes them)
        CHECK((b == w.base && e == w.expansion) || (b == w.baseUnfused && e == w.expansionUnfused));
    }
}

// Which paintings are title paintings (by their content key), and the pack file name they use.
static void Recognizer()
{
    std::string c;
    CHECK(TP::TitleKind("art_640x480_9782a39a.png", &c) == TP::TITLE_BASE && c == "art_640x480_9782a39a.png");
    CHECK(TP::TitleKind("art_640x480_5fa99291.png", &c) == TP::TITLE_EXPANSION && c == "art_640x480_5fa99291.png");
    CHECK(TP::TitleKind("art_640x480_ce3ff6e8.png", &c) == TP::TITLE_EXPANSION && c == "art_640x480_ce3ff6e8.png");
    // the same paintings converted in the other byte order (GLES, BGR displays) reach the same pack files
    CHECK(TP::TitleKind("art_640x480_14b79ebe.png", &c) == TP::TITLE_BASE && c == "art_640x480_9782a39a.png");
    CHECK(TP::TitleKind("art_640x480_2c673b8d.png", &c) == TP::TITLE_EXPANSION && c == "art_640x480_5fa99291.png");
    CHECK(TP::TitleKind("art_640x480_15f08ba8.png", &c) == TP::TITLE_EXPANSION && c == "art_640x480_ce3ff6e8.png");
    int kinds[3] = {0, 0, 0};
    for ( const TP::TitleKey &t : TP::kTitleKeys )
    {
        CHECK(TP::TitleKind(t.key, &c) == t.kind && c == t.canonical);
        CHECK(TP::TitleKind(t.canonical) == t.kind);   // every alias names a known painting of the same kind
        kinds[t.kind]++;
    }
    CHECK(kinds[TP::TITLE_BASE] == 2 && kinds[TP::TITLE_EXPANSION] == 4);
    // anything else is no title (a campaign map, a briefing, another size of the same name)
    for ( const char *k : {"art_640x480_00000000.png", "art_640x480_9782a39b.png", "art_1280x960_9782a39a.png", "", "art"} )
        CHECK(TP::TitleKind(k, &c) == TP::TITLE_NONE);
}

// The desktop title's source: the pack painting at the surface's density first, a broken or wrong-sized one never
// hides a good one, the original when none is usable.
static void Sources()
{
    // what a pack folder holds: 0 = missing, -1 = does not decode, else that density's (or another) size
    struct Pack { int art4w, art4h, artw, arth; };
    auto pick = [](int n, const Pack &p, std::vector<std::string> *tried) {
        return TP::PickSource(n, [&](const TP::Source &s, int *w, int *h) {
            tried->push_back(s.dir);
            const bool four = std::string(s.dir) == "ui-art4/";
            const int fw = four ? p.art4w : p.artw, fh = four ? p.art4h : p.arth;
            if ( fw <= 0 )
                return false;   // missing, or does not decode
            *w = fw;
            *h = fh;
            return true;
        });
    };
    const Pack full{2560, 1920, 1920, 1440}, corrupt4{-1, 0, 1920, 1440}, missing4{0, 0, 1920, 1440},
               wrong4{1920, 1440, 1920, 1440}, wrongBoth{3200, 2400, 2560, 1920}, only4{2560, 1920, 0, 0},
               none{0, 0, 0, 0}, odd4{2560, 1440, 1920, 1440};
    std::vector<std::string> t;
    CHECK(pick(4, full, &t) == 0 && t.size() == 1);                          // 4x surface: the 4x painting
    t.clear(); CHECK(pick(5, full, &t) == 0);                               // larger: still 4x (the next is enlarged)
    t.clear(); CHECK(pick(3, full, &t) == 0 && t.size() == 1 && t[0] == "ui-art/");   // 3x surface: never the 4x file
    t.clear(); CHECK(pick(2, full, &t) == 0 && t[0] == "ui-art/");          // 2x: the 3x painting, reduced
    t.clear(); CHECK(pick(1, full, &t) == -1 && t.empty());                 // 1x: the original, nothing read
    t.clear(); CHECK(pick(4, corrupt4, &t) == 1 && t.size() == 2);          // a broken 4x file: the 3x one
    t.clear(); CHECK(pick(4, missing4, &t) == 1);                           // no 4x file: the 3x one
    t.clear(); CHECK(pick(4, wrong4, &t) == 1);                             // a 3x painting in the 4x folder: skipped
    t.clear(); CHECK(pick(4, odd4, &t) == 1);                               // not 4:3: skipped
    t.clear(); CHECK(pick(4, wrongBoth, &t) == -1 && t.size() == 2);        // both the wrong density: the original
    t.clear(); CHECK(pick(4, only4, &t) == 0);                              // a 4x-only pack at 4x: its painting
    t.clear(); CHECK(pick(3, only4, &t) == -1);                             // ... at 3x: the original, enlarged 3x
    t.clear(); CHECK(pick(4, none, &t) == -1);
    CHECK(TP::OriginalDensity(1) == 1 && TP::OriginalDensity(3) == 3 && TP::OriginalDensity(4) == 4 && TP::OriginalDensity(8) == 6);
    CHECK(TP::OriginalDensity(0) == 1);
}

int main()
{
    Layout();
    LayoutContinue();
    if ( TP::kUsesPanel )
    {
        Compose(3);
        Compose(4);
        ComposeContinue(3);
        ComposeContinue(4);
    }
    else
    {
        Desktop(2);
        Desktop(3);
        Desktop(4);
        DesktopExpansion(1);
        DesktopExpansion(2);
        DesktopExpansion(3);
        DesktopExpansion(4);
        DesktopBaseline();
    }
    Recognizer();
    Sources();
    std::printf("title_picture_test: %ld checks, %ld failures\n", checks, failures);
    return failures ? 1 : 0;
}
