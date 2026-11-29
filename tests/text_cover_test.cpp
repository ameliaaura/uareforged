// Draw order between the 2D bitmap layer and the hi-res text layer (src/system/text_cover.h):
// a tile drawn after a caption hides the caption under its opaque pixels, as in the single
// 1998 surface; text drawn after the tile, and text outside it, stays. No SDL, no GL:
//   c++ -std=c++14 -Wall -Isrc tests/text_cover_test.cpp -o /tmp/tct && /tmp/tct
#include "system/text_cover.h"

#include <cstdio>
#include <cstdint>
#include <vector>

using TextCover::Rect;
using TextCover::Drawn;

static long checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { if ( ++failures <= 20 ) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

struct Layer
{
    int w, h;
    std::vector<uint32_t> px;
    Layer(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * h_, 0) {}
    void Fill(const Rect &r, uint32_t c)
    {
        for ( int y = r.y; y < r.y + r.h; y++ )
            for ( int x = r.x; x < r.x + r.w; x++ )
                px[(size_t)y * w + x] = c;
    }
    uint32_t At(int x, int y) const { return px[(size_t)y * w + x]; }
    long Count() const { long n = 0; for ( uint32_t c : px ) n += c != 0; return n; }
};

static auto kOpaque = [](int, int) { return true; };

// a caption, then a box over half of it: the covered half is cleared, the rest kept
static void CaptionUnderBox()
{
    Layer t(200, 100);                 // text layer = 2x the bitmap layer (100 x 50)
    Drawn d;
    const Rect cap(20, 20, 120, 20);   // text pixels
    t.Fill(cap, 0xFFFFFFFF);
    d.Add(cap);
    // box at bitmap (40, 0) .. (100, 50) = text x >= 80
    const long n = TextCover::Cover(t.px.data(), t.w, t.w, t.h, 100, 50, Rect(40, 0, 60, 50), d, kOpaque);
    CHECK(n == 60 * 20);
    CHECK(t.At(79, 30) != 0);
    CHECK(t.At(80, 30) == 0);
    CHECK(t.At(139, 39) == 0);
    CHECK(t.At(20, 20) != 0);
    CHECK(t.Count() == 60 * 20);
}

// the box's own caption is drawn after the box: nothing to clear yet when the box is drawn
static void OwnCaptionKept()
{
    Layer t(200, 100);
    Drawn d;
    CHECK(TextCover::Cover(t.px.data(), t.w, t.w, t.h, 100, 50, Rect(0, 0, 100, 50), d, kOpaque) == 0);
    const Rect cap(10, 10, 50, 10);
    t.Fill(cap, 0xFF00FF00);
    d.Add(cap);
    CHECK(t.Count() == 500);
}

// transparent tile pixels (colour key) leave the glyphs under them
static void KeyedPixelsKeepText()
{
    Layer t(100, 100);                 // same size as the bitmap layer
    Drawn d;
    t.Fill(Rect(0, 0, 100, 100), 1);
    d.Add(Rect(0, 0, 100, 100));
    // a 4x4 tile repeated over (10,10)..(30,30); only its left column is opaque
    auto leftColumn = [](int u, int) { return (u % 4) == 0; };
    const long n = TextCover::Cover(t.px.data(), t.w, t.w, t.h, 100, 100, Rect(10, 10, 20, 20), d, leftColumn);
    CHECK(n == 5 * 20);
    CHECK(t.At(10, 10) == 0);
    CHECK(t.At(11, 10) == 1);
    CHECK(t.At(14, 29) == 0);
    CHECK(t.At(30, 10) == 1);
    CHECK(t.At(9, 10) == 1);
}

// only pixels inside text drawn this frame are visited; an empty list is a no-op
static void OnlyDrawnRects()
{
    Layer t(100, 100);
    t.Fill(Rect(0, 0, 100, 100), 7);   // stray pixels the list does not know of
    Drawn d;
    long visits = 0;
    auto count = [&](int, int) { visits++; return true; };
    CHECK(TextCover::Cover(t.px.data(), t.w, t.w, t.h, 100, 100, Rect(0, 0, 100, 100), d, count) == 0);
    CHECK(visits == 0);
    d.Add(Rect(50, 50, 10, 10));
    CHECK(TextCover::Cover(t.px.data(), t.w, t.w, t.h, 100, 100, Rect(0, 0, 100, 100), d, count) == 100);
    CHECK(visits == 100);
    CHECK(t.At(49, 49) == 7);
}

// non-integer ratio (a 2056 x 1329 window over a 640 x 480 layer x 3): the cleared area
// matches the box edges to within one text pixel
static void OddRatio()
{
    const int bw = 1920, bh = 1440, tw = 2056, th = 1329;
    Layer t(tw, th);
    Drawn d;
    t.Fill(Rect(0, 0, tw, th), 9);
    d.Add(Rect(0, 0, tw, th));
    const Rect box(600, 300, 600, 450);    // bitmap pixels
    TextCover::Cover(t.px.data(), t.w, t.w, t.h, bw, bh, box, d, kOpaque);
    for ( int ty = 0; ty < th; ty += 7 )
        for ( int tx = 0; tx < tw; tx += 5 )
        {
            const int bx = TextCover::ToBitmap(tx, tw, bw), by = TextCover::ToBitmap(ty, th, bh);
            const bool in = bx >= box.x && bx < box.x + box.w && by >= box.y && by < box.y + box.h;
            CHECK((t.At(tx, ty) == 0) == in);
        }
    // edges: the text pixels just inside / outside
    const int x0 = (int)((int64_t)box.x * tw / bw);
    CHECK(t.At(x0 - 2, 400) != 0);
    CHECK(t.At(x0 + 2, 400) == 0);
}

// a box partly off the layer, a degenerate box, and the overflow fold of the list
static void Edges()
{
    Layer t(64, 64);
    Drawn d;
    t.Fill(Rect(0, 0, 64, 64), 3);
    d.Add(Rect(0, 0, 64, 64));
    CHECK(TextCover::Cover(t.px.data(), t.w, t.w, t.h, 64, 64, Rect(-10, -10, 0, 30), d, kOpaque) == 0);
    CHECK(TextCover::Cover(t.px.data(), t.w, t.w, t.h, 64, 64, Rect(60, 60, 30, 30), d, kOpaque) == 16);
    CHECK(TextCover::Cover(nullptr, 0, 0, 0, 64, 64, Rect(0, 0, 8, 8), d, kOpaque) == 0);

    // the quick overlap test used before any pixel work
    Drawn one;
    one.Add(Rect(10, 10, 5, 5));
    CHECK(one.Touches(Rect(14, 14, 3, 3)));
    CHECK(!one.Touches(Rect(15, 10, 3, 3)));
    CHECK(TextCover::ToText(Rect(12, 12, 10, 10), 20, 20, 10, 10).Empty());   // wholly outside (the 1-pixel margin reaches the last column only)
    CHECK(TextCover::ToText(Rect(2, 2, 3, 3), 20, 20, 10, 10).x == 3);

    Drawn many;
    for ( size_t i = 0; i < Drawn::kMax + 10; i++ )
        many.Add(Rect((int)(i % 60), (int)(i % 50), 2, 2));
    CHECK(many.List().size() <= Drawn::kMax);
    many.Add(Rect(0, 0, 0, 5));            // empty: ignored
    many.Clear();
    CHECK(many.Empty());
}

// CoveredText (what a cached window or map must treat as "under" it) is exactly the set of text pixels Cover()
// can clear for a tile drawn inside a bitmap rect: brute force over several layer sizes and rects.
static void CoveredTextExact()
{
    const int sizes[][4] = {{1920, 1080, 3840, 2160}, {1920, 1080, 2880, 1620}, {1920, 1080, 2556, 1440},
                            {3840, 2160, 3840, 2160}, {1920, 1080, 5760, 3240}, {1600, 900, 2652, 1494}, {2560, 1440, 3840, 2160}};
    unsigned seed = 9;
    for ( const auto &sz : sizes )
    {
        const int tw = sz[0], th = sz[1], bw = sz[2], bh = sz[3];
        for ( int k = 0; k < 200; k++ )
        {
            seed = seed * 1103515245u + 12345u;
            const int x = (int)((seed >> 8) % (unsigned)bw), y = (int)((seed >> 4) % (unsigned)bh);
            seed = seed * 1103515245u + 12345u;
            const int w = 1 + (int)((seed >> 8) % (unsigned)(bw - x)), h = 1 + (int)((seed >> 3) % (unsigned)(bh - y));
            const Rect c = TextCover::CoveredText(Rect(x, y, w, h), tw, th, bw, bh);
            bool ok = true;
            for ( int tx = 0; tx < tw && ok; tx++ )
            {
                const int b = TextCover::ToBitmap(tx, tw, bw);
                ok = (b >= x && b < x + w) == (tx >= c.x && tx < c.x + c.w);
            }
            for ( int ty = 0; ty < th && ok; ty++ )
            {
                const int b = TextCover::ToBitmap(ty, th, bh);
                ok = (b >= y && b < y + h) == (ty >= c.y && ty < c.y + c.h);
            }
            CHECK(ok);
        }
    }
}

// Interface 1.5x at 1080p: logical 1280x720, bitmap layer 3840x2160, text layer 1920x1080. A window whose left
// edge is at logical x=101 starts at bitmap x=303; rounding the logical edge to text pixels (101 * 1.5 = 151.5)
// gives 152, but the text pixel 151 samples bitmap x=303: a fresh drawing of the window clears a glyph there
// (Cover), so text ending at x=152 is "under" the window. The same at logical y=101 (vertical twin).
static void FractionalEdge()
{
    const int tw = 1920, th = 1080, bw = 3840, bh = 2160;
    // horizontal
    {
        const Rect win(303, 300, 300, 300);              // logical (101, 100) 100x100 at 3x
        const Rect c = TextCover::CoveredText(win, tw, th, bw, bh);
        CHECK(c.x == 151);
        CHECK((int)(101 * 1.5 + 0.5) == 152);            // the rounded edge the old check used
        Layer t(tw, th);
        Drawn d;
        const Rect txt(140, 160, 12, 10);                // earlier text ending at x=152 (glyph at 151)
        t.Fill(txt, 0xFFFFFFFF);
        d.Add(txt);
        TextCover::Cover(t.px.data(), tw, tw, th, bw, bh, win, d, kOpaque);
        CHECK(t.At(151, 165) == 0);                      // a fresh drawing clears it
        CHECK(t.At(150, 165) != 0);
        CHECK(txt.x + txt.w > c.x);                      // and the under check now sees the overlap
    }
    // vertical
    {
        const Rect win(300, 303, 300, 300);              // logical (100, 101)
        const Rect c = TextCover::CoveredText(win, tw, th, bw, bh);
        CHECK(c.y == 151);
        Layer t(tw, th);
        Drawn d;
        const Rect txt(160, 140, 10, 12);                // ends at y=152
        t.Fill(txt, 0xFFFFFFFF);
        d.Add(txt);
        TextCover::Cover(t.px.data(), tw, tw, th, bw, bh, win, d, kOpaque);
        CHECK(t.At(165, 151) == 0);
        CHECK(t.At(165, 150) != 0);
        CHECK(txt.y + txt.h > c.y);
    }
}

int main()
{
    CaptionUnderBox();
    OwnCaptionKept();
    KeyedPixelsKeepText();
    OnlyDrawnRects();
    OddRatio();
    Edges();
    CoveredTextExact();
    FractionalEdge();
    std::printf("text_cover: %ld checks, %ld failures\n", checks, failures);
    return failures ? 1 : 0;
}
