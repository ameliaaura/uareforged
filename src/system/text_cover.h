#ifndef SYSTEM_TEXT_COVER_H
#define SYSTEM_TEXT_COVER_H

// Draw order between the 2D bitmap layer and the hi-res text layer.
//
// With the modern menu font the glyphs are not drawn into the 2D bitmap layer but into
// a separate text layer at the display's resolution, which is laid over the bitmap layer
// once per frame. The 1998 path drew both into ONE surface in draw order, so a list,
// message box or menu drawn after a page simply painted over that page's captions. With
// two layers the page's captions stayed on top of anything drawn later (a list opened over
// the title menu, the confirm box over the Options page, ...).
//
// The fix keeps the 1998 order: every text rectangle drawn this frame is remembered, and
// when a tile is drawn later, the text-layer pixels under the tile's opaque pixels are
// cleared, exactly what the later tile would have done to the glyphs in a single surface.
// Text drawn after the tile (the box's own captions) is untouched.
//
// Header only, no SDL, so tests/text_cover_test.cpp runs without the game.

#include <cstddef>
#include <cstdint>
#include <vector>
#include <algorithm>

namespace TextCover {

struct Rect
{
    int x = 0, y = 0, w = 0, h = 0;
    Rect() {}
    Rect(int x_, int y_, int w_, int h_) : x(x_), y(y_), w(w_), h(h_) {}
    bool Empty() const { return w <= 0 || h <= 0; }
};

inline Rect Intersect(const Rect &a, const Rect &b)
{
    const int x0 = a.x > b.x ? a.x : b.x;
    const int y0 = a.y > b.y ? a.y : b.y;
    const int x1 = (a.x + a.w) < (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    const int y1 = (a.y + a.h) < (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    return Rect(x0, y0, x1 - x0, y1 - y0);
}

// Text rectangles drawn this frame, in text-layer pixels. Exact rectangles (no merging):
// a merged bounding box would also cover the gaps between captions and cost scanning
// time. Past kMax entries the oldest are folded into one box (still correct, only slower).
class Drawn
{
public:
    static const size_t kMax = 1024;

    void Add(const Rect &r)
    {
        if ( r.Empty() )
            return;
        if ( _r.size() >= kMax )
        {
            Rect u = _r[0];
            for ( const Rect &e : _r )
                u = Union(u, e);
            _r.clear();
            _r.push_back(u);
        }
        _r.push_back(r);
    }
    void Clear() { _r.clear(); }
    void Reserve(size_t n) { _r.reserve(std::min(kMax + 1, _r.size() + n)); }   // (may throw std::bad_alloc)
    // does any rectangle overlap r?
    bool Touches(const Rect &r) const
    {
        for ( const Rect &e : _r )
            if ( !Intersect(e, r).Empty() )
                return true;
        return false;
    }
    bool Empty() const { return _r.empty(); }
    const std::vector<Rect> &List() const { return _r; }
    void Swap(Drawn &o) { _r.swap(o._r); }

private:
    static Rect Union(const Rect &a, const Rect &b)
    {
        const int x0 = a.x < b.x ? a.x : b.x;
        const int y0 = a.y < b.y ? a.y : b.y;
        const int x1 = (a.x + a.w) > (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
        const int y1 = (a.y + a.h) > (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
        return Rect(x0, y0, x1 - x0, y1 - y0);
    }
    std::vector<Rect> _r;
};

// The bitmap-layer pixel a text-layer pixel samples (the two layers cover the same
// screen rectangle; pixel centres are mapped).
inline int ToBitmap(int t, int textSize, int bitmapSize)
{
    return (int)(((int64_t)t * 2 + 1) * bitmapSize / ((int64_t)textSize * 2));
}

// dst (bitmap pixels) in text pixels, one pixel wider on each side (exact membership is
// checked per pixel), clipped to the text layer
inline Rect ToText(const Rect &dst, int tw, int th, int bw, int bh)
{
    Rect td((int)((int64_t)dst.x * tw / bw) - 1, (int)((int64_t)dst.y * th / bh) - 1, 0, 0);
    td.w = (int)(((int64_t)(dst.x + dst.w) * tw + bw - 1) / bw) + 1 - td.x;
    td.h = (int)(((int64_t)(dst.y + dst.h) * th + bh - 1) / bh) + 1 - td.y;
    return Intersect(td, Rect(0, 0, tw, th));
}

// The text-layer pixels Cover() can clear for a tile drawn anywhere inside `dst` (bitmap pixels): exactly the
// pixels whose centre maps into dst (ToBitmap, ties included), as a rectangle (the mapping is monotonic).
// Empty when none. A cached drawing that is put back instead of drawn must treat text already drawn here as
// "under" it, since a fresh drawing would clear it.
inline Rect CoveredText(const Rect &dst, int tw, int th, int bw, int bh)
{
    if ( dst.Empty() || tw <= 0 || th <= 0 || bw <= 0 || bh <= 0 )
        return Rect();
    const Rect td = ToText(dst, tw, th, bw, bh);   // a superset (one pixel wider each side)
    int x0 = td.x, x1 = td.x + td.w, y0 = td.y, y1 = td.y + td.h;
    while ( x0 < x1 && ToBitmap(x0, tw, bw) < dst.x ) x0++;
    while ( x1 > x0 && ToBitmap(x1 - 1, tw, bw) >= dst.x + dst.w ) x1--;
    while ( y0 < y1 && ToBitmap(y0, th, bh) < dst.y ) y0++;
    while ( y1 > y0 && ToBitmap(y1 - 1, th, bh) >= dst.y + dst.h ) y1--;
    return Rect(x0, y0, x1 - x0, y1 - y0);
}

// Clears the text-layer pixels under a tile drawn into the bitmap layer at `dst` (bitmap
// pixels). `text` is the 32-bit text layer (tw x th, pitch in pixels; 0 = no glyph),
// bw x bh the bitmap layer's size. opaque(u, v) says whether the tile covers its pixel
// (u, v), counted from dst's top-left corner (the caller applies its own repeat maths).
// Only pixels inside `drawn` are visited: everywhere else the layer is already empty.
// Returns the number of glyph pixels cleared.
template <class Opaque>
long Cover(uint32_t *text, int pitchPx, int tw, int th, int bw, int bh,
           const Rect &dst, const Drawn &drawn, Opaque opaque)
{
    if ( !text || tw <= 0 || th <= 0 || bw <= 0 || bh <= 0 || dst.Empty() || drawn.Empty() )
        return 0;

    const Rect td = ToText(dst, tw, th, bw, bh);
    if ( td.Empty() )
        return 0;

    long cleared = 0;
    for ( const Rect &r : drawn.List() )
    {
        const Rect a = Intersect(td, r);
        if ( a.Empty() )
            continue;
        for ( int ty = a.y; ty < a.y + a.h; ty++ )
        {
            const int by = ToBitmap(ty, th, bh) - dst.y;
            if ( by < 0 || by >= dst.h )
                continue;
            uint32_t *row = text + (size_t)ty * pitchPx;
            for ( int tx = a.x; tx < a.x + a.w; tx++ )
            {
                if ( !row[tx] )
                    continue;
                const int bx = ToBitmap(tx, tw, bw) - dst.x;
                if ( bx < 0 || bx >= dst.w )
                    continue;
                if ( opaque(bx, by) )
                {
                    row[tx] = 0;
                    cleared++;
                }
            }
        }
    }
    return cleared;
}

}

#endif
