// Bounds of the repeating tile fill (src/system/fill_clip.h, used by GFXEngine::DrawFill and the
// deferred fills): a destination rect partly off its surface draws only the pixels on the surface,
// with the pattern phase of the whole fill; one wholly off it, a source rect off its surface or an
// empty rect draws nothing; a rect on its surface is left to the fast workers. No SDL:
//   c++ -std=c++14 -Wall -Isrc tests/fill_clip_test.cpp -o /tmp/fct && /tmp/fct
//
// The pixel checks draw into a surface placed inside a larger buffer (guard rows above and below,
// guard columns right of each row via a wider pitch) and require every guard byte to stay as it was.
#include "system/fill_clip.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

using FillClip::Rect;
using FillClip::Classify;

static long checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { if ( ++failures <= 30 ) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static uint32_t rng = 20261130;
static uint32_t Rand() { rng = rng * 1103515245u + 12345u; return (rng >> 8) & 0xFFFFFF; }
static int RandIn(int a, int b) { return a + (int)(Rand() % (uint32_t)(b - a + 1)); }

static bool Same(const Rect &a, const Rect &b) { return a.l == b.l && a.t == b.t && a.r == b.r && a.b == b.b; }

static void TestClassify()
{
    const int W = 2560, H = 1920, SW = 800, SH = 16;
    Rect v;
    // inside, edges included
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(0, 0, 2560, 1920), W, H, &v) == FillClip::INSIDE);
    CHECK(Classify(Rect(792, 0, 800, 16), SW, SH, Rect(2552, 1904, 2560, 1920), W, H) == FillClip::INSIDE);
    // the in-mission menu's title row of the 0.8.7/0.8.8 crash: logical (130,-4)-(132,12) at 4x
    CHECK(Classify(Rect(2224, 0, 2232, 64), 3200, 64, Rect(520, -16, 528, 48), W, H, &v) == FillClip::CLIPPED);
    CHECK(Same(v, Rect(520, 0, 528, 48)));
    // partly out on each side, and on all sides at once
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(-5, 10, 20, 30), W, H, &v) == FillClip::CLIPPED && Same(v, Rect(0, 10, 20, 30)));
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(2550, 10, 2570, 30), W, H, &v) == FillClip::CLIPPED && Same(v, Rect(2550, 10, 2560, 30)));
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(10, 1900, 30, 1940), W, H, &v) == FillClip::CLIPPED && Same(v, Rect(10, 1900, 30, 1920)));
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(-1, -1, 2561, 1921), W, H, &v) == FillClip::CLIPPED && Same(v, Rect(0, 0, 2560, 1920)));
    // wholly out: above, below, left, right, and touching an edge from outside
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(10, -40, 30, -20), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(10, -20, 30, 0), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(10, 1920, 30, 1940), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(-30, 10, 0, 30), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(2560, 10, 2600, 30), W, H) == FillClip::NONE);
    // zero or negative size
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(10, 10, 10, 30), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(10, 10, 30, 10), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(30, 10, 10, 30), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(4, 0, 4, 16), SW, SH, Rect(10, 10, 30, 30), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 8, 8, 8), SW, SH, Rect(10, 10, 30, 30), W, H) == FillClip::NONE);
    // source rect off its surface: nothing (the pattern would be read from outside)
    CHECK(Classify(Rect(-1, 0, 8, 16), SW, SH, Rect(10, 10, 30, 30), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, -1, 8, 16), SW, SH, Rect(10, 10, 30, 30), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(796, 0, 801, 16), SW, SH, Rect(10, 10, 30, 30), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, 8, 17), SW, SH, Rect(10, 10, 30, 30), W, H) == FillClip::NONE);
    CHECK(Classify(Rect(-1, 0, 8, 16), SW, SH, Rect(-10, 10, 30, 30), W, H) == FillClip::NONE);
    // empty surfaces
    CHECK(Classify(Rect(0, 0, 8, 16), SW, SH, Rect(0, 0, 8, 8), 0, H) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, 8, 16), 0, 0, Rect(0, 0, 8, 8), W, H) == FillClip::NONE);
    // vis untouched unless CLIPPED
    Rect keep(1, 2, 3, 4);
    Classify(Rect(0, 0, 8, 16), SW, SH, Rect(10, 10, 30, 30), W, H, &keep);
    CHECK(Same(keep, Rect(1, 2, 3, 4)));
}

// The fast colour-keyed worker's stepping (gfx.cpp DrawFillIntCKey: per row nit runs of sw, then a
// partial run of nit2, source rows wrapping after sh), for rects on the surface.
template <typename T>
static void FastModel(const uint8_t *sp, int spitch, const Rect &s, uint8_t *dp, int dpitch, const Rect &d, T key)
{
    const int sw = s.W(), sh = s.H(), dw = d.W(), dh = d.H();
    const int nit = dw > sw ? dw / sw : 0, nit2 = dw > sw ? dw % sw : dw;
    int ln = 0;
    for (int y = 0; y < dh; y++)
    {
        const T *ls = (const T *)(sp + (size_t)(s.t + ln) * spitch) + s.l;
        T *o = (T *)(dp + (size_t)(d.t + y) * dpitch) + d.l;
        for (int n = 0; n < nit; n++, o += sw)
            for (int i = 0; i < sw; i++)
                if ( ls[i] != key ) o[i] = ls[i];
        for (int i = 0; i < nit2; i++)
            if ( ls[i] != key ) o[i] = ls[i];
        if ( ++ln >= sh ) ln = 0;
    }
}

// A surface of W x H T-pixels inside a buffer with G guard rows above and below and G guard pixels
// right of every row (pitch = (W + G) pixels).
template <typename T>
struct Guarded
{
    enum { G = 24 };
    int W, H, pitch;
    std::vector<uint8_t> buf;
    Guarded(int w, int h, uint8_t fill) : W(w), H(h), pitch((w + G) * (int)sizeof(T)), buf((size_t)pitch * (h + 2 * G), fill) {}
    uint8_t *Pixels() { return buf.data() + (size_t)G * pitch; }
    T &At(int x, int y) { return ((T *)(Pixels() + (size_t)y * pitch))[x]; }
    bool GuardsAre(uint8_t fill) const
    {
        for (size_t i = 0; i < (size_t)G * pitch; i++)
            if ( buf[i] != fill || buf[buf.size() - 1 - i] != fill )
                return false;
        for (int y = 0; y < H; y++)
        {
            const uint8_t *row = buf.data() + (size_t)(G + y) * pitch;
            for (size_t i = (size_t)W * sizeof(T); i < (size_t)pitch; i++)
                if ( row[i] != fill )
                    return false;
        }
        return true;
    }
};

// Random rects around and across a small surface: the clipped drawing equals the whole fill drawn
// into a big canvas and cut to the surface, never writes outside the surface, and for rects on the
// surface equals the fast worker's stepping.
template <typename T>
static void TestPixels(int rounds, uint32_t keyBits)
{
    const int W = 37, H = 23;
    const T key = (T)keyBits;
    Guarded<T> src(19, 11, 0x5A);
    for (int y = 0; y < src.H; y++)
        for (int x = 0; x < src.W; x++)
            src.At(x, y) = (Rand() % 5 == 0) ? key : (T)(Rand() | 1);
    int clipped = 0, inside = 0, none = 0;
    for (int r = 0; r < rounds; r++)
    {
        Rect s;   // mostly a valid source rect; one in eight anywhere around the source surface
        if ( Rand() % 8 == 0 )
        {
            s.l = RandIn(-2, src.W); s.t = RandIn(-2, src.H);
            s.r = s.l + RandIn(0, 8); s.b = s.t + RandIn(0, 6);
        }
        else
        {
            s.l = RandIn(0, src.W - 1); s.t = RandIn(0, src.H - 1);
            s.r = RandIn(s.l + 1, src.W); s.b = RandIn(s.t + 1, src.H);
        }
        if ( Rand() % 4 == 0 ) s.r = s.l + 1;   // a 1-pixel column, as FillColumn and the interpreter's v11 = 0
        Rect d;
        d.l = RandIn(-30, W + 5); d.t = RandIn(-20, H + 4);
        d.r = d.l + RandIn(0, 45); d.b = d.t + RandIn(0, 28);

        Guarded<T> dst(W, H, 0xC3);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                dst.At(x, y) = (T)(0x1000 + x + 64 * y);
        Guarded<T> before = dst;

        Rect vis;
        const FillClip::Kind k = Classify(s, src.W, src.H, d, W, H, &vis);
        if ( k == FillClip::CLIPPED )
            FillClip::FillPixels<T>(src.Pixels(), src.pitch, s, dst.Pixels(), dst.pitch, d, vis,
                                    [key](const T &a, T &b) { if ( a != key ) b = a; });
        else if ( k == FillClip::INSIDE )
            FastModel<T>(src.Pixels(), src.pitch, s, dst.Pixels(), dst.pitch, d, key);
        CHECK(dst.GuardsAre(0xC3));
        CHECK(src.GuardsAre(0x5A));

        // reference: the whole fill on a canvas large enough for every rect, then cut to the surface
        const bool srcOk = !s.Empty() && s.l >= 0 && s.t >= 0 && s.r <= src.W && s.b <= src.H;
        const bool drawn = srcOk && !d.Empty() && d.l < W && d.r > 0 && d.t < H && d.b > 0;
        CHECK(drawn == (k != FillClip::NONE));
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
                T want = before.At(x, y);
                if ( drawn && x >= d.l && x < d.r && y >= d.t && y < d.b )
                {
                    const T v = src.At(s.l + (x - d.l) % s.W(), s.t + (y - d.t) % s.H());
                    if ( v != key )
                        want = v;
                }
                CHECK(dst.At(x, y) == want);
            }
        if ( k == FillClip::INSIDE )
        {
            // the clipped drawing over the whole rect gives the fast worker's pixels too
            Guarded<T> alt = before;
            FillClip::FillPixels<T>(src.Pixels(), src.pitch, s, alt.Pixels(), alt.pitch, d, d,
                                    [key](const T &a, T &b) { if ( a != key ) b = a; });
            CHECK(alt.buf == dst.buf);
        }
        (k == FillClip::CLIPPED ? clipped : k == FillClip::INSIDE ? inside : none)++;
    }
    CHECK(clipped > rounds / 10 && inside > rounds / 50 && none > rounds / 10);
    std::printf("fill_clip: %d-byte pixels: %d clipped, %d inside, %d not drawn\n", (int)sizeof(T), clipped, inside, none);
}

// The plain copy and the alpha test on a destination rect that starts above and left of the surface.
static void TestRules()
{
    Guarded<uint32_t> src(4, 3, 0);
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 4; x++)
            src.At(x, y) = (x == 1 ? 0x00FFFFFFu : 0xFF000000u) | (uint32_t)(10 * y + x);
    const Rect s(0, 0, 4, 3), d(-3, -2, 7, 5);
    Rect vis;
    CHECK(Classify(s, 4, 3, d, 5, 4, &vis) == FillClip::CLIPPED && Same(vis, Rect(0, 0, 5, 4)));
    Guarded<uint32_t> cpy(5, 4, 0xEE), alpha(5, 4, 0xEE);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 5; x++)
            cpy.At(x, y) = alpha.At(x, y) = 7;
    FillClip::FillPixels<uint32_t>(src.Pixels(), src.pitch, s, cpy.Pixels(), cpy.pitch, d, vis, [](const uint32_t &a, uint32_t &b) { b = a; });
    FillClip::FillPixels<uint32_t>(src.Pixels(), src.pitch, s, alpha.Pixels(), alpha.pitch, d, vis,
                                   [](const uint32_t &a, uint32_t &b) { if ( a & 0xFF000000u ) b = a; });
    CHECK(cpy.GuardsAre(0xEE) && alpha.GuardsAre(0xEE));
    // surface (0,0) is fill (3,2): source (3 % 4, 2 % 3) = (3,2)
    CHECK(cpy.At(0, 0) == (0xFF000000u | 23));
    CHECK(cpy.At(1, 0) == (0xFF000000u | 20));   // fill (4,2): source (0,2)
    CHECK(cpy.At(2, 1) == 0x00FFFFFFu);          // fill (5,3): source (1,0): copied by the plain rule
    CHECK(alpha.At(2, 1) == 7);                  // ... kept by the alpha test (no alpha bits)
    CHECK(alpha.At(1, 1) == (0xFF000000u | 0));  // fill (4,3): source (0,0)
}

// Coordinates far from the surface: outside the checked domain nothing is drawn (no int arithmetic on them at all);
// inside it, at its very edges, the clipped drawing keeps the whole fill's phase (64-bit reference) and stays on the
// surface. Built with -fsanitize=undefined too, so a signed overflow fails the run.
static void TestExtremes()
{
    const int M = FillClip::kMaxCoord;
    const Rect s0(0, 0, 8, 16);
    Rect v;
    // outside the domain: NONE whatever else holds
    CHECK(Classify(s0, 800, 16, Rect(INT_MIN, 10, INT_MAX, 30), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(s0, 800, 16, Rect(INT_MIN, INT_MIN, 5, 5), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(s0, 800, 16, Rect(-M - 1, 0, 10, 10), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(s0, 800, 16, Rect(0, -M - 1, 10, 10), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(s0, 800, 16, Rect(0, 0, M + 1, 10), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(s0, 800, 16, Rect(0, 0, 10, M + 1), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(s0, 800, 16, Rect(10, 10, INT_MAX, INT_MAX), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(Rect(INT_MIN, 0, 8, 16), 800, 16, Rect(0, 0, 10, 10), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(Rect(0, 0, INT_MAX, 16), 800, 16, Rect(0, 0, 10, 10), 2560, 1920) == FillClip::NONE);
    CHECK(Classify(s0, 800, 16, Rect(0, 0, 10, 10), M + 1, 1920) == FillClip::NONE);
    CHECK(Classify(s0, M + 1, 16, Rect(0, 0, 10, 10), 2560, 1920) == FillClip::NONE);
    // the domain's edges themselves are accepted
    CHECK(Classify(s0, 800, 16, Rect(-M, -M, M, M), 2560, 1920, &v) == FillClip::CLIPPED && Same(v, Rect(0, 0, 2560, 1920)));
    CHECK(Classify(s0, 800, 16, Rect(-M, 5, 3, 9), 2560, 1920, &v) == FillClip::CLIPPED && Same(v, Rect(0, 5, 3, 9)));

    // pixels: random rects that reach to the domain's edges, on a small guarded surface
    const int W = 29, H = 17;
    Guarded<uint32_t> src(11, 7, 0x5A);
    for (int y = 0; y < src.H; y++)
        for (int x = 0; x < src.W; x++)
            src.At(x, y) = (Rand() % 4 == 0) ? 0u : (Rand() | 1u);
    int clipped = 0;
    for (int r = 0; r < 600; r++)
    {
        Rect sr(RandIn(0, src.W - 1), RandIn(0, src.H - 1), 0, 0);
        sr.r = RandIn(sr.l + 1, src.W);
        sr.b = RandIn(sr.t + 1, src.H);
        Rect d;
        d.l = (Rand() % 2) ? -M + RandIn(0, 1000) : -RandIn(0, 1 << 20) * 13 - RandIn(0, 12);
        d.t = (Rand() % 2) ? -M + RandIn(0, 1000) : -RandIn(0, 1 << 20) * 7 - RandIn(0, 6);
        d.r = (Rand() % 2) ? M - RandIn(0, 1000) : RandIn(1, W + 3);
        d.b = (Rand() % 2) ? M - RandIn(0, 1000) : RandIn(1, H + 3);
        Guarded<uint32_t> dst(W, H, 0xC3);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                dst.At(x, y) = 0x77u;
        Rect vis;
        const FillClip::Kind k = Classify(sr, src.W, src.H, d, W, H, &vis);
        CHECK(k == FillClip::CLIPPED);
        if ( k != FillClip::CLIPPED )
            continue;
        clipped++;
        FillClip::FillPixels<uint32_t>(src.Pixels(), src.pitch, sr, dst.Pixels(), dst.pitch, d, vis,
                                       [](const uint32_t &a, uint32_t &b) { if ( a != 0u ) b = a; });
        CHECK(dst.GuardsAre(0xC3));
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
                uint32_t want = 0x77u;
                if ( x < d.r && y < d.b )
                {
                    const int64_t sx = sr.l + ((int64_t)x - d.l) % (sr.r - sr.l);
                    const int64_t sy = sr.t + ((int64_t)y - d.t) % (sr.b - sr.t);
                    const uint32_t c = src.At((int)sx, (int)sy);
                    if ( c != 0u )
                        want = c;
                }
                CHECK(dst.At(x, y) == want);
            }
    }
    std::printf("fill_clip: domain-edge rects: %d clipped\n", clipped);
}

// The mixed-format DrawFill: one copy per repeat of the source rect, from FirstRepeat, each copy clipped to the
// surface (as SDL_BlitSurface does). Over random rects, the copies cover exactly the fill's pixels on the surface
// with its phase, copy no source pixel from outside the source rect, and start within one repeat of the surface.
static void TestRepeats()
{
    CHECK(FillClip::FirstRepeat(-16, 0, 8) == 0);
    CHECK(FillClip::FirstRepeat(-17, 0, 8) == -1);
    CHECK(FillClip::FirstRepeat(5, 5, 8) == 5);
    CHECK(FillClip::FirstRepeat(-FillClip::kMaxCoord, 0, 3) == -1);   // 2^24 = 3 * 5592405 + 1
    CHECK(FillClip::FirstRepeat(-FillClip::kMaxCoord, 100, 7) == 100 - (int)((100 + (int64_t)FillClip::kMaxCoord) % 7));
    const int W = 31, H = 19;
    for (int r = 0; r < 3000; r++)
    {
        const int sw = RandIn(1, 9), sh = RandIn(1, 7), sl = RandIn(0, 4), st = RandIn(0, 3);
        Rect d;
        d.l = (Rand() % 3 == 0) ? -FillClip::kMaxCoord + RandIn(0, 50) : RandIn(-40, W + 2);
        d.t = (Rand() % 3 == 0) ? -FillClip::kMaxCoord + RandIn(0, 50) : RandIn(-30, H + 2);
        d.r = (Rand() % 3 == 0) ? FillClip::kMaxCoord - RandIn(0, 50) : d.l + RandIn(1, 60);
        d.b = (Rand() % 3 == 0) ? FillClip::kMaxCoord - RandIn(0, 50) : d.t + RandIn(1, 40);
        if ( d.r <= d.l ) d.r = d.l + 1;
        if ( d.b <= d.t ) d.b = d.t + 1;
        const Rect s(sl, st, sl + sw, st + sh);
        Rect vis;
        const FillClip::Kind k = Classify(s, 16, 12, d, W, H, &vis);
        if ( k == FillClip::NONE )
            continue;
        if ( k == FillClip::INSIDE )
            vis = d;
        // which source pixel each surface pixel got (-1 = none); each copy writes its own rectangle, clipped
        std::vector<int64_t> got((size_t)W * H, -1);
        int copies = 0;
        bool srcOk = true;
        const int y0 = FillClip::FirstRepeat(d.t, vis.t, sh), x0 = FillClip::FirstRepeat(d.l, vis.l, sw);
        CHECK(y0 <= vis.t && vis.t - y0 < sh && x0 <= vis.l && vis.l - x0 < sw);
        for (int y = y0; y < vis.b; y += sh)
            for (int x = x0; x < vis.r; x += sw)
            {
                const int cw = std::min(sw, d.r - x), ch = std::min(sh, d.b - y);
                copies++;
                srcOk = srcOk && cw >= 1 && ch >= 1 && cw <= sw && ch <= sh;
                for (int yy = 0; yy < ch; yy++)
                    for (int xx = 0; xx < cw; xx++)
                    {
                        const int px = x + xx, py = y + yy;
                        if ( px >= 0 && px < W && py >= 0 && py < H )
                            got[(size_t)py * W + px] = (int64_t)(st + yy) * 1000 + (sl + xx);
                    }
            }
        CHECK(srcOk);
        CHECK(copies <= ((W + sw - 1) / sw + 1) * ((H + sh - 1) / sh + 1));
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
            {
                int64_t want = -1;
                if ( x >= d.l && x < d.r && y >= d.t && y < d.b )
                    want = (st + ((int64_t)y - d.t) % sh) * 1000 + (sl + ((int64_t)x - d.l) % sw);
                CHECK(got[(size_t)y * W + x] == want);
            }
    }
}

int main()
{
    TestClassify();
    TestRules();
    TestExtremes();
    TestRepeats();
    TestPixels<uint32_t>(4000, 0x00FF00FFu);
    TestPixels<uint16_t>(4000, 0xF81Fu);
    TestPixels<uint8_t>(2000, 0x00u);
    std::printf("fill_clip: %ld checks, %ld failed\n", checks, failures);
    return failures ? 1 : 0;
}
