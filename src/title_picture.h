#ifndef TITLE_PICTURE_H_INCLUDED
#define TITLE_PICTURE_H_INCLUDED

// The Reforged title uses the pack's high-density twin of the original
// painting (ui-art{,4}/art_640x480_9782a39a.png). Desktop draws live controls
// on the painting. The headset layout also needs the panel and button
// frames from the modern twin (ui-modern/art{,4}/art_640x480_9782a39a.png).
// No SDL, no GL: tests/title_picture_test.cpp.
// UA_TITLELOOK=0 keeps the baked modern picture and the 1998 button places (troubleshooting).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace TitlePicture
{

// ---- layout: fractions of the logical screen height (the picture is drawn over the whole screen) ----
// SKIRMISH (src/skirmish_page.h) is a desktop button: the Quest and the VR builds have no page for it, and their title
// keeps the eight buttons and places it had before
#if defined(__ANDROID__) || defined(UA_VR_ENABLED)
static const bool   kSkirmishButton = false;
#else
static const bool   kSkirmishButton = true;
#endif
static const int    kSkirm      = kSkirmishButton ? 1 : 0;
// CO-OP CAMPAIGN (src/coop_page.h) right after SKIRMISH; in every build: the Quest and the VR builds have it too (a VR
// player joins a friend's co-op game from it), right after NETWORK there, so their title has nine buttons
static const bool   kCoopButton = true;
static const int    kCoop       = kCoopButton ? 1 : 0;
static const int    kButtons    = 8 + kSkirm + kCoop; // single, multi, [skirmish], co-op, input, options, save/load, cinema,
                                                      // help, quit
static const double kFirstY     = 0.2291666666666666; // the 1998 first button
// even; the last button on the 1998 last one (eight buttons: the step they always had)
static const double kStepY      = kButtons > 8 ? (0.7958333333333333 - kFirstY) / (kButtons - 1) : 0.081;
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

// ---- CONTINUE (src/continue_logic.h): when the profile has a game to continue, CONTINUE is the first button and a
// caption line under it says what it loads; otherwise the title is exactly as above. Eleven buttons then (desktop): continue,
// single, multi, skirmish, co-op, input, options, save/load, cinema, help, quit. The panel version has a slot under each.
static const int    kButtonsC  = kButtons + 1;
static const double kContY     = kFirstY;  // CONTINUE: in GAME's place (the baked slot; clear of the wordmark's edge)
static const double kContCapY  = 0.2792;   // the caption line under it
static const double kContNextY = 0.3333;   // GAME (room for a 5 % caption line); the others evenly down to QUIT
static const double kContLastY = 0.81;     // QUIT: a 5 % button still ends inside the panel
inline double ButtonYC(int i)
{
    return i <= 0 ? kContY : kContNextY + (i - 1) * (kContLastY - kContNextY) / (kButtonsC - 2);
}
// on whole picture units, so every slot's thin lines come out as sharp as the baked one
inline float SlotTopC(int i) { return std::round((float)(ButtonYC(i) * 480.0) - kSlotOffY); }
// the height of each slot strip in picture units: the baked slot's rows, squeezed as a whole (both edges kept) when the
// buttons stand closer than the strip plus a 3-unit gap (the eleven buttons with CONTINUE); otherwise the baked height
inline float SlotStripH(bool continueRows)
{
    const float step = (float)((continueRows ? (kContLastY - kContNextY) / (kButtonsC - 2) : kStepY) * 480.0);
    return std::min(kSlotH, step - 3.f);
}
// The 1998 look: the 1998 painting has a button slab under each of the seven 1998 places. SKIRMISH and CO-OP CAMPAIGN
// go into the 1998 gap between NETWORK and INPUT (port buttons without a slab, as CINEMA); one of them alone (CO-OP in
// the Quest and the VR builds, which have no SKIRMISH) sits in the middle of that gap, the two share it evenly from
// NETWORK's slab to INPUT's. One alone with CONTINUE takes the places SKIRMISH alone had before CO-OP came.
// With CONTINUE: CONTINUE, its caption, GAME, NETWORK, SKIRMISH (and CO-OP) above INPUT, which keeps its place; the
// builds with CO-OP start CONTINUE a little higher (still clear of the wordmark) so six buttons fit, spaced evenly from
// GAME to INPUT. INPUT and below keep their 1998 places; CINEMA keeps its place in the gap before HELP.
// A title button is 3.3 % of the screen tall at every interface size (kClassicBtnH: with room to spare).
static const bool   kBothExtra = kSkirmishButton && kCoopButton;   // SKIRMISH and CO-OP (desktop)
static const bool   kOneExtra = kSkirmishButton != kCoopButton;    // one of them (CO-OP alone: the Quest and the VR builds)
static const double kClassicSkirmY = kBothExtra ? 0.35 : 0.3708;
static const double kClassicCoopY = kBothExtra ? 0.3917 : 0.3708;
static const double kClassicCinemaY = 0.6541666666666667;
static const double kClassicContY = kBothExtra ? 0.18 : 0.2291666666666666,
                    kClassicContCapY = kBothExtra ? 0.22 : 0.2708,
                    kClassicGameY = kBothExtra ? 0.2583 : 0.3083333333333334,
                    kClassicNetY = kBothExtra ? 0.3021 : (kOneExtra ? 0.35 : 0.3708),
                    kClassicSkirmYC = kBothExtra ? 0.3458 : 0.3917,
                    kClassicCoopYC = kBothExtra ? 0.3896 : 0.3917;
static const double kClassicBtnH = 0.04;
static const double kClassicBtnDrawnH = 0.033;

// Only the headset picture needs the panel and a new background when
// the CONTINUE layout changes. Desktop buttons draw their own faces.
#if defined(UA_VR_ENABLED) || defined(__ANDROID__)
static const bool kUsesPanel = true;
#else
static const bool kUsesPanel = false;
#endif
static const float kPaint = 0.80f, kLines = 0.70f;
static const float kVig    = 0.55f;   // corner darkening
static const float kBottom = 0.45f;   // darkening toward the bottom edge (version label, language button)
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

// The desktop controls float on the painting. Keep the wordmark, cable
// runs and metalwork at the original scale. The seven old button faces are
// part of the painting. Bridge those strips with the closest clean rows so
// the gaps in either live layout show a continuous background.
// The two expansion titles (Ghorkov Ghorbg.iff, Taerkasten TAERBG.IFF) carry their seven faces, with captions, in the
// same places: baseLights = false composes them the same way (strips bridged, control area and footer darkened, the
// same contrast) without the base painting's own lights (blue on its coils, amber and the lamp at its mast, the lens),
// which belong to places only that painting has.
inline void Desktop(const uint8_t *classic, int pitch, int W, int H, uint8_t *out, int oPitch, bool baseLights = true)
{
    const float k = W / 640.f;
    auto row = [&](float y) {
        return classic + size_t(std::max(0,std::min(H-1,int(y*k))))*pitch;
    };
    // A soft horizontal average of just the fourteen clean rows keeps
    // individual flecks of chrome from becoming vertical streaks.
    const int centers[] = {118,156,216,254,292,352,390};
    const int count = sizeof(centers)/sizeof(*centers);
    std::vector<uint8_t> fill(size_t(W)*8*count);
    for ( int j=0; j<2*count; ++j )
    {
        const auto *sample = row(centers[j/2]+(j%2 ? 18 : -13));
        auto *blur = fill.data()+size_t(W)*4*j;
        const int radius = int(7*k);
        for ( int q=0; q<3; ++q )
        {
            int sum = 0;
            for ( int i=-radius; i<W; ++i )
            {
                if ( i+radius < W ) sum += sample[4*(i+radius)+q];
                if ( i>radius ) sum -= sample[4*(i-radius-1)+q];
                if ( i>=0 ) blur[4*i+q] = sum/(1+std::min(i,radius)+std::min(W-1-i,radius));
            }
        }
    }
    for ( int y=0; y<H; ++y )
    {
        const float v = (y+0.5f)/k;
        const uint8_t *p = classic + size_t(y)*pitch;
        uint8_t *dst = out + size_t(y)*oPitch;
        const uint8_t *top = nullptr, *bottom = nullptr;
        float t = 0.f;
        for ( int i=0; i<count; ++i )
        {
            const int center = centers[i];
            if ( v >= center-13 && v < center+18 )
            {
                top = fill.data()+size_t(W)*8*i;
                bottom = top+size_t(W)*4;
                t = Smooth(center-13,center+18,v);
                break;
            }
        }
        // The help line crosses the lower chrome fittings on hover.
        const float foot = 1.f - 0.57f*Smooth(413,438,v);
        for ( int x=0; x<W; ++x, p+=4, dst+=4 )
        {
            const float u = (x+0.5f)/k;
            const float strip = top ? Smooth(202,208,u)*(1.f-Smooth(428,434,u)) : 0.f;
            const float shade = BoxMask(u,v,212,109,425,405,27);
            float c[3];
            for ( int q=0; q<3; ++q )
            {
                c[q] = p[q];
                if ( strip > 0 )
                {
                    const int i = x*4+q;
                    c[q] += strip*((1-t)*top[i]+t*bottom[i]-c[q]);
                }
            }

            // Cool reflected light on the left-hand coils and warm light
            // around the mast. Preserve black recesses and bright chrome.
            auto light = [u,v](float cx, float cy, float w, float h) {
                const float dx = (u-cx)/w, dy = (v-cy)/h;
                const float f = 1.f/(1.f+dx*dx+dy*dy);
                return f*f;
            };
            const float blue = light(83,202,140,178)+0.65f*light(584,317,85,169);
            const float warm = light(477,295,80,103)+0.55f*light(462,138,65,63);
            const float lamp = 175*light(460,132,2,2) + 95*light(460,132,9,8) + 48*light(460,132,36,1);
            const float lens = 39*light(69,248,8,12) + 13*light(68,247,27,16);
            const float lum = Lum(c);
            const float gain = (1.58f-0.58f*Smooth(28,188,lum))*(1.f-0.67f*shade)*foot;
            const float falloff = (1.f-shade)*std::min(1.f,lum/60.f);
            const float cool = blue*falloff, amber = warm*falloff;
            float lift[] = {-6*cool+55*amber+lamp, 23*cool+20*amber+0.55f*lamp+lens, 38*cool+0.23f*lamp+1.2f*lens};
            if ( !baseLights )
                lift[0] = lift[1] = lift[2] = 0.f;
            for ( int q=0; q<3; ++q )
            {
                float value = (c[q]+(c[q]-lum)*0.14f-2.f)*gain+lift[q];
                dst[q] = uint8_t(std::max(0.f,std::min(255.f,value+0.5f)));
            }
            dst[3] = 255;
        }
    }
}

// Compose into `out` (RGBA, 8 bit each, alpha 255). `modern` and `classic` are RGBA of the same size W x H
// (W = 640 k). Rows may be padded (pitches in bytes).
// Desktop only reads classic. On the panel layout continueRows chooses
// the CONTINUE slots (ButtonYC) or the standard ones (ButtonY).
inline void Compose(const uint8_t *modern, int mPitch, const uint8_t *classic, int cPitch, int W, int H,
                    uint8_t *out, int oPitch, bool continueRows = false)
{
    if ( !kUsesPanel )
        return Desktop(classic,cPitch,W,H,out,oPitch);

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
        const float stripH = SlotStripH(continueRows);
        for ( int i = 0; i < (continueRows ? kButtonsC : kButtons); i++ )
        {
            const float t = continueRows ? SlotTopC(i) : SlotTop(i);
            if ( uy >= t && uy < t + stripH )
            {
                const float off = stripH < kSlotH ? (uy - t) * (kSlotH / stripH) : (uy - t);
                srcRow = std::min(H - 1, std::max(0, (int)((kSlotSrcY + off) * k)));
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
                // The desktop controls draw their own accent strip. Keep the
                // baked cyan end cap from peeking out beside the live strip.
                const bool inSlotX = ux >= (kSkirmishButton ? 213.f : kSlotX0) && ux < kSlotX1;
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

// ---- Desktop: which title paintings are composed, and from which file (src/system/gfx.cpp uiTitleDesktop) ----
// The three title paintings the desktop composes (the base title and the expansion titles Ghorkov Ghorbg.iff and
// Taerkasten TAERBG.IFF), by the content key of the original 640x480 painting (bitmap.cpp UiFileName: FNV-1a over the
// converted pixel bytes); `canonical` gets the name of its pack files.
// The key depends on the byte order of the converted pixels. A display that reports ARGB8888/RGB888 (macOS, and the
// usual Windows and Linux desktops) stores B,G,R,A in memory: those are the pack names. A display that reports
// ABGR8888/BGR888 (GLES, some X11 setups) stores R,G,B,A, which gives the second key of each painting; both name the
// same pack files. Measured from the paintings the game dumps (UA_UI_DUMP=1), hashed in both orders.
enum { TITLE_NONE = 0, TITLE_BASE, TITLE_EXPANSION };
struct TitleKey { const char *key; const char *canonical; int kind; };
static const TitleKey kTitleKeys[] = {
    {"art_640x480_9782a39a.png", "art_640x480_9782a39a.png", TITLE_BASE},
    {"art_640x480_5fa99291.png", "art_640x480_5fa99291.png", TITLE_EXPANSION},   // Ghorkov
    {"art_640x480_ce3ff6e8.png", "art_640x480_ce3ff6e8.png", TITLE_EXPANSION},   // Taerkasten
    {"art_640x480_14b79ebe.png", "art_640x480_9782a39a.png", TITLE_BASE},        // the same three, R,G,B,A order
    {"art_640x480_2c673b8d.png", "art_640x480_5fa99291.png", TITLE_EXPANSION},
    {"art_640x480_15f08ba8.png", "art_640x480_ce3ff6e8.png", TITLE_EXPANSION},
};

inline int TitleKind(const std::string &key, std::string *canonical = nullptr)
{
    for ( const TitleKey &t : kTitleKeys )
        if ( key == t.key )
        {
            if ( canonical )
                *canonical = t.canonical;
            return t.kind;
        }
    return TITLE_NONE;
}

// The pack files a desktop title is composed from, best first, for a UI surface n times 640x480: the 4x painting
// (ui-art4/) when the surface is 4x or more, then the 3x one (ui-art/). Each folder holds one density only. n = 1: none
// (the original itself is composed, at 1x).
struct Source { const char *dir; int density; };
inline std::vector<Source> DesktopSources(int n)
{
    std::vector<Source> v;
    if ( n >= 4 )
        v.push_back(Source{"ui-art4/", 4});
    if ( n >= 2 )
        v.push_back(Source{"ui-art/", 3});
    return v;
}

// A decoded painting (w x h) is usable from that folder: exactly its density times 640x480.
inline bool SourceFits(const Source &s, int w, int h)
{
    return w == 640 * s.density && h == 480 * s.density;
}

// The source to compose from: the first of DesktopSources(n) that `decode` reads (decode(source, &w, &h): false = the
// file is missing or does not decode) at its folder's density; -1 = none (then the original painting, enlarged to the
// surface's density). A broken or wrong-sized 4x file never hides a good 3x one.
template <class Decode>
inline int PickSource(int n, Decode decode)
{
    const std::vector<Source> v = DesktopSources(n);
    for ( size_t i = 0; i < v.size(); i++ )
    {
        int w = 0, h = 0;
        if ( decode(v[i], &w, &h) && SourceFits(v[i], w, h) )
            return (int)i;
    }
    return -1;
}

// The density the original is enlarged to when no pack painting is usable: the surface's, at most 6x.
inline int OriginalDensity(int n)
{
    return std::max(1, std::min(n, 6));
}

} // namespace TitlePicture

#endif
