#ifndef UA_UI_REGION_H
#define UA_UI_REGION_H

// Retained region of the tiled 2D layer (see gfx.h RegionSlot). Pure bookkeeping,
// no SDL/GL: the engine does the pixel work the tracker asks for, which keeps
// the rules unit-testable (tests/ui_region_test.cpp).
//
// Frame model (tiled path): every writer marks its tiles; at the end of a frame the
// marked tiles are uploaded and then cleared. A region (the map window) instead:
//  - draws when Slot() says DRAW (key changed, rect changed, period elapsed, or it
//    has never been drawn); Drawn() then records the drawing (the engine snapshots it);
//  - otherwise REPLAY: tiles fully inside the rect that were kept from the last frame
//    and that nothing touched stay as they are (no copy, no upload); every other tile
//    the rect overlaps gets the snapshot copied back (CopyBack).
//  - FrameEnd(): inner tiles nothing else wrote into this frame are kept (Held)
//    instead of cleared, for the next frame.
//  - OnMark(): something else marking a held tile before the slot clears it at once
//    (marks come before their writes), so its drawing lands on a clear tile.
//  - MustDropBeforeUpload(): a frame whose slot never ran (map closed, menu, mission
//    end) zeroes the held tiles first, so no stale map survives.
// Pixel result: the map shows its last drawing (with what was under it then); all
// other UI is exactly as on the classic tiled path (tests/ui_region_test.cpp).

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <vector>
#include <algorithm>

namespace UiRegion
{

struct Rect
{
    int x = 0, y = 0, w = 0, h = 0;
    Rect() {}
    Rect(int x_, int y_, int w_, int h_) : x(x_), y(y_), w(w_), h(h_) {}
    bool operator==(const Rect &o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
    bool operator!=(const Rect &o) const { return !(*this == o); }
    bool Empty() const { return w <= 0 || h <= 0; }
};

inline uint64_t Fnv(uint64_t h, const void *p, size_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    for (size_t i = 0; i < n; i++)
    {
        h ^= b[i];
        h *= 1099511628211ULL;
    }
    return h;
}
template <class T> inline uint64_t FnvV(uint64_t h, const T &v) { return Fnv(h, &v, sizeof(v)); }

// The same idea eight bytes at a time (a window's draw streams are a few KB every frame).
inline uint64_t HashBytes(uint64_t h, const void *p, size_t n)
{
    const uint8_t *b = (const uint8_t *)p;
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
    {
        uint64_t w;
        memcpy(&w, b + i, 8);
        h = (h ^ w) * 1099511628211ULL;
        h ^= h >> 29;
    }
    for (; i < n; i++)
        h = (h ^ b[i]) * 1099511628211ULL;
    return FnvV(h, n);
}
const uint64_t kFnvSeed = 14695981039346656037ULL;

// Zero r (clipped to the surface) of a 32-bit surface, row by row: whatever drawing clip the
// surface has installed at that moment. A retained tile that is given up must be cleared whole: a
// clipped fill (SDL_FillRect obeys the surface's clip, e.g. a caption's text box) would leave the
// old drawing around the clip, and nothing else clears a tile that is no longer held.
inline void ClearPixels32(uint8_t *pixels, int pitchBytes, int sw, int sh, int x, int y, int w, int h)
{
    const int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(sw, x + w), y1 = std::min(sh, y + h);
    if ( !pixels || x1 <= x0 || y1 <= y0 )
        return;
    for (int yy = y0; yy < y1; yy++)
        memset(pixels + (size_t)yy * pitchBytes + (size_t)x0 * 4, 0, (size_t)(x1 - x0) * 4);
}

// Tiles that lie entirely inside r: [tx0,tx1) x [ty0,ty1) (empty when none).
inline void InnerTiles(const Rect &r, int tw, int th, int tilesX, int tilesY, int *tx0, int *ty0, int *tx1, int *ty1)
{
    *tx0 = (r.x + tw - 1) / tw;
    *ty0 = (r.y + th - 1) / th;
    *tx1 = std::min(tilesX, (r.x + r.w) / tw);
    *ty1 = std::min(tilesY, (r.y + r.h) / th);
    if ( *tx1 < *tx0 ) *tx1 = *tx0;
    if ( *ty1 < *ty0 ) *ty1 = *ty0;
}

// Upload rects for a tile mask (W x H tiles): runs of set tiles per row, merged with the
// run directly above when it spans the same columns. Unlike the bounding box of each
// connected group, a ring or a cross (the map's edges and crosshair) costs only its own
// tiles: a rectangle is still one rect, a cross three.
inline void MaskRects(const std::vector<uint8_t> &mask, int W, int H, std::vector<Rect> &out)
{
    out.clear();
    std::vector<int> open;   // indices into out of rects ending on the previous row
    std::vector<int> next;
    for (int y = 0; y < H; y++)
    {
        next.clear();
        for (int x = 0; x < W; )
        {
            if ( !mask[(size_t)y * W + x] ) { x++; continue; }
            const int x0 = x;
            while ( x < W && mask[(size_t)y * W + x] )
                x++;
            int hit = -1;
            for (int i : open)
                if ( out[i].x == x0 && out[i].w == x - x0 ) { hit = i; break; }
            if ( hit >= 0 )
                out[hit].h++;
            else
            {
                hit = (int)out.size();
                out.push_back(Rect(x0, y, x - x0, 1));
            }
            next.push_back(hit);
        }
        open.swap(next);
    }
}

// A drawing made twice for its copy: s0 over an empty rect, sx over a rect filled with probe. Per pixel of r:
//  s0 == sx                 the drawing sets it, whatever lies under it          (pass 0: copy s0)
//  s0 == 0 and sx == probe  the drawing leaves it alone: what is under shows   (pass 1: keep what is there)
//  anything else            the drawing mixes with what is under it (a blend)  (the tile is not composable)
// Every drawing operation of the 2D layer works on each pixel by itself (copies with a colour key, fills,
// lines, glyphs blended over the destination), so a pixel that gives the same result over two different
// underlays, or gives the underlay itself back, does so over any underlay. tileOk (surface tile grid,
// tilesX x tilesY) = 1 for each tile r touches whose pixels in r are all "sets" or "leaves alone": there the
// copy can be composed with anything drawn under it exactly (ComposeOver).
// pick(t) chooses the tiles to classify (the others get tileOk 0: never composed); s0 / sx rows are s0Stride /
// sxStride pixels apart (sx may be the surface itself).
// blended (surface tile grid, may be null): tiles any destination-dependent operation of the drawing touched (an
// alpha blend, a blended glyph or shadow). Two probe colours cannot always see such an operation (an alpha of 253
// over black and over the probe colour can round to the same word), so those tiles are never classified
// composable: only tiles drawn purely by replacement (or left alone) may be composed.
template <class Pick>
inline void ProbeClassifyTiles(const Rect &r, const uint32_t *s0, size_t s0Stride, const uint32_t *sx, size_t sxStride, uint32_t probe,
                               int tw, int th, int tilesX, int tilesY, std::vector<uint8_t> &pass, std::vector<uint8_t> &tileOk, Pick pick,
                               const uint8_t *blended = nullptr)
{
    pass.assign((size_t)r.w * r.h, 0);
    tileOk.assign((size_t)tilesX * tilesY, 0);
    if ( r.Empty() )
        return;
    const int a0 = r.x / tw, a1 = std::min(tilesX - 1, (r.x + r.w - 1) / tw);
    const int b0 = r.y / th, b1 = std::min(tilesY - 1, (r.y + r.h - 1) / th);
    for (int ty = b0; ty <= b1; ty++)
        for (int tx = a0; tx <= a1; tx++)
        {
            const size_t t = (size_t)ty * tilesX + tx;
            if ( !pick(t) || (blended && blended[t]) )
                continue;
            const int x0 = std::max(r.x, tx * tw), x1 = std::min(r.x + r.w, (tx + 1) * tw);
            const int y0 = std::max(r.y, ty * th), y1 = std::min(r.y + r.h, (ty + 1) * th);
            bool ok = true;
            for (int y = y0; y < y1 && ok; y++)
            {
                const uint32_t *a = s0 + (size_t)(y - r.y) * s0Stride + (x0 - r.x);
                const uint32_t *b = sx + (size_t)(y - r.y) * sxStride + (x0 - r.x);
                uint8_t *ps = &pass[(size_t)(y - r.y) * r.w + (x0 - r.x)];
                for (int x = 0; x < x1 - x0; x++)
                {
                    if ( a[x] == b[x] )
                        continue;
                    if ( a[x] == 0 && b[x] == probe )
                        ps[x] = 1;
                    else
                    {
                        ok = false;   // it blends here: the tile is never composed (no need to look further)
                        break;
                    }
                }
            }
            tileOk[t] = ok ? 1 : 0;
        }
}

inline void ProbeClassify(const Rect &r, const uint32_t *s0, const uint32_t *sx, uint32_t probe, int tw, int th, int tilesX,
                          int tilesY, std::vector<uint8_t> &pass, std::vector<uint8_t> &tileOk)
{
    ProbeClassifyTiles(r, s0, (size_t)r.w, sx, (size_t)r.w, probe, tw, th, tilesX, tilesY, pass, tileOk, [](size_t) { return true; });
}

// One row of a saved drawing over what is already there: set pixels copied, let-through pixels kept.
inline void ComposeOver(uint32_t *dst, const uint32_t *src, const uint8_t *pass, int n)
{
    for (int i = 0; i < n; i++)
        if ( !pass[i] )
            dst[i] = src[i];
}

// When a region's probe drawings may be made (the engine makes them right after the region's own drawing).
// They cost two more drawings of the region, so only for a drawing that holds still and has paid off before:
//  - the key unchanged since the region's last slot (no probes while the key keeps changing: a following or
//    panning map, a busy list), and key changes seldom (a running estimate of slots between changes >= 6);
//  - never for a drawing due to the timed redraw alone (the map's rate), and for a timed region only when at
//    least 6 frames fall in one of its periods (else drawing it each frame is cheaper);
//  - backed off (120 frames, doubling up to 1920) after two probed copies in a row that did not pay: reused fewer
//    than two times before being replaced, or (by the frame times measured) the frames they saved weighed less
//    than the frame their probes cost. Where the frame rate is set by something else (the GPU, a cap), reusing a
//    drawing saves no frame time, and probing stops.
struct ProbeGate
{
    int stable = 0, since = 0, fails = 0, replays = 0;
    float gap = 0.0f;
    long long backoffUntil = 0;
    bool live = false;   // the copy in use came from probes (its reuses are counted)
    // running frame times (ms) of frames in which the region was drawn (no probes), reused, or probed; < 0: none yet
    double ms[3] = {-1.0, -1.0, -1.0};
    enum { FRAME_DRAWN = 0, FRAME_REUSED = 1, FRAME_PROBED = 2 };

    void Reset() { *this = ProbeGate(); }
    // once a frame for a region that had a slot: what it did and how long that frame took
    void FrameTime(int kind, double frameMs)
    {
        if ( kind < 0 || kind > 2 || !(frameMs > 0.0) )
            return;
        frameMs = std::min(frameMs, 250.0);
        ms[kind] = ms[kind] < 0.0 ? frameMs : ms[kind] + (frameMs - ms[kind]) * (kind == FRAME_PROBED ? 0.25 : 0.125);
    }
    // a probed copy that was reused n times: did the frames it saved outweigh its probe frame? (no data yet: yes)
    bool Paid(int n) const
    {
        if ( ms[FRAME_DRAWN] < 0.0 || ms[FRAME_REUSED] < 0.0 || ms[FRAME_PROBED] < 0.0 )
            return true;
        return (double)n * (ms[FRAME_DRAWN] - ms[FRAME_REUSED]) > ms[FRAME_PROBED] - ms[FRAME_DRAWN];
    }
    // every slot of the region
    void KeySeen(bool changed)
    {
        if ( changed )
        {
            gap = gap * 0.75f + (float)since * 0.25f;
            since = 0;
            stable = 0;
        }
        else
        {
            since++;
            stable++;
            if ( (float)since > gap )
                gap = (float)since;   // holding still for longer than the estimate: it is calmer now
        }
    }
    // every slot: reused (drawn = false) or drawn again (the probed copy is replaced: did it pay off?)
    void Outcome(bool drawn, long long frame)
    {
        if ( !live )
            return;
        if ( !drawn )
        {
            replays++;
            return;
        }
        live = false;
        if ( replays >= 2 && Paid(replays) )
            fails = 0;
        else if ( ++fails >= 2 )
            backoffUntil = frame + (120LL << std::min(fails - 2, 4));
    }
    // after the probes: the copy in use is probed (classified) or not
    void CopyInUse(bool probed) { live = probed; replays = 0; }
    // framesPerPeriod < 0: not a timed region
    bool MayProbe(bool timerOnly, long long frame, double framesPerPeriod) const
    {
        if ( timerOnly || stable < 1 || gap < 6.0f || frame < backoffUntil )
            return false;
        return framesPerPeriod < 0.0 || framesPerPeriod >= 6.0;
    }
};

class Tracker
{
public:
    // DRAW: everything drawn anew (zero ForEachHeld first; LayerDone() between the
    //   window/sector layer and the unit layer; Drawn() after).
    // DRAW_UNITS: the window/sector layer is unchanged: copy ForEachRestore back from
    //   the layer copy, draw the unit layer only, then Drawn() (+ ForEachSnapUpdate).
    // REPLAY: copy back ForEachCopyBack; nothing is drawn.
    enum Action { DRAW = 0, REPLAY = 1, DRAW_UNITS = 2 };

    struct Stats { long long fresh = 0, replay = 0, copied = 0, keptSkips = 0, dropped = 0, unitsOnly = 0, restored = 0; };

    // hz <= 0: the region is drawn every frame (tracker inert, = the old path).
    void Setup(int surfW, int surfH, int tileW, int tileH, int hz)
    {
        _sw = surfW; _sh = surfH; _tw = tileW; _th = tileH; _hz = hz;
        _tx = (surfW + tileW - 1) / tileW;
        _ty = (surfH + tileH - 1) / tileH;
        _held.assign((size_t)_tx * _ty, 0);
        _keep.assign((size_t)_tx * _ty, 0);
        _touched.assign((size_t)_tx * _ty, 0);
        _unitNow.assign((size_t)_tx * _ty, 0);
        _unitLast.assign((size_t)_tx * _ty, 0);
        _restored.assign((size_t)_tx * _ty, 0);
        _beforeT.assign((size_t)_tx * _ty, 0);
        _anyBeforeT = false;
        _aValid = _under = _units = _unitsPath = false;
        _aKey = _aKeyPending = 0;
        _before = Rect();
        _valid = _inside = _slotRan = _foreign = _spill = _text = _anyHeld = false;
        _r = Rect();
        _key = 0;
        _deadline = 0;
        _snapUnder = false;
        _tx0 = _ty0 = _tx1 = _ty1 = 0;
    }

    // Key-only: drawn again only when its key or rect changes (no timed redraw). For a
    // region whose key is its whole drawing description (an in-mission window's draw
    // streams), so an unchanged key means an unchanged picture.
    void SetKeyOnly(bool on) { _keyOnly = on; }
    bool KeyOnly() const { return _keyOnly; }

    bool On() const { return _hz > 0 && _tx > 0; }
    bool Inside() const { return _inside; }
    bool Valid() const { return _valid; }
    const Rect &R() const { return _r; }
    int TilesX() const { return _tx; }
    int TilesY() const { return _ty; }
    bool Held(size_t t) const { return _anyHeld && _held[t]; }
    void OnMark(int x, int y, int w, int h) { OnMark(x, y, w, h, [](int, int, int, int) {}); }
    bool Keep(size_t t) const { return _anyHeld && _keep[t]; }
    bool AnyHeld() const { return _anyHeld; }
    bool Spilled() const { return _spill; }
    bool UnderNow() const { return _under; }
    // The saved drawing can't be used (no memory for it): draw anew next frame, keep nothing.
    void Invalidate() { _valid = false; _aValid = false; }
    Rect LastForeign() const { return _lastForeign; }
    const Rect &BeforeBox() const { return _before; }   // box of what was drawn before the slot this frame
    bool TextSeen() const { return _text; }
    const Stats &GetStats() const { return _st; }
    int LastWhy() const { return _why; }   // reasons of the last Slot (see Slot)

    // Every MarkScreen (surface px rect, already clipped to the surface, w/h > 0),
    // BEFORE the write it announces. A kept tile something else marks before the
    // region's slot this frame is handed to clearTile(x, y, w, h) at once (the old
    // drawing goes; the write then lands on a clear tile, as it would on the classic
    // path) and the slot copies the region back into it.
    template <class F> void OnMark(int x, int y, int w, int h, F clearTile)
    {
        if ( !On() )
            return;
        const int a0 = x / _tw, a1 = (x + w - 1) / _tw, b0 = y / _th, b1 = (y + h - 1) / _th;
        if ( _inside )
        {
            if ( x < _r.x || y < _r.y || x + w > _r.x + _r.w || y + h > _r.y + _r.h )
                _spill = true;
            // the region's own write: these tiles change (upload); the unit layer's are remembered
            for (int ty = std::max(b0, 0); ty <= std::min(b1, _ty - 1); ty++)
                for (int tx = std::max(a0, 0); tx <= std::min(a1, _tx - 1); tx++)
                {
                    const size_t t = (size_t)ty * _tx + tx;
                    _keep[t] = 0;
                    if ( _units )
                        _unitNow[t] = 1;
                }
            return;
        }
        if ( !_slotRan )
            NoteBefore(x, y, w, h);
        if ( !_valid )
            return;
        if ( a1 < _tx0 || a0 >= _tx1 || b1 < _ty0 || b0 >= _ty1 )
            return;
        _foreign = true;
        _lastForeign = Rect(x, y, w, h);
        for (int ty = std::max(b0, _ty0); ty <= std::min(b1, _ty1 - 1); ty++)
            for (int tx = std::max(a0, _tx0); tx <= std::min(a1, _tx1 - 1); tx++)
            {
                const size_t t = (size_t)ty * _tx + tx;
                _touched[t] = 1;
                _keep[t] = 0;
                if ( _anyHeld && _held[t] && !_slotRan )
                {
                    _held[t] = 0;
                    clearTile(tx * _tw, ty * _th, std::min(_tw, _sw - tx * _tw), std::min(_th, _sh - ty * _th));
                }
            }
    }

    // Something drawn this frame, before the slot, that is not a bitmap-layer write (text in
    // the separate hi-res text layer, in surface px): counts as drawn under the region.
    // Kept as their bounding box AND the tiles they touched: the slot's rect is "under" only
    // when both overlap it (each holds every drawn pixel), so two windows side by side with
    // something between them are not under each other.
    void NoteBefore(int x, int y, int w, int h)
    {
        if ( !On() || _slotRan || w <= 0 || h <= 0 )
            return;
        if ( _before.Empty() )
            _before = Rect(x, y, w, h);
        else
        {
            const int nx = std::min(_before.x, x), ny = std::min(_before.y, y);
            _before = Rect(nx, ny, std::max(_before.x + _before.w, x + w) - nx, std::max(_before.y + _before.h, y + h) - ny);
        }
        const int a0 = std::max(0, x / _tw), a1 = std::min(_tx - 1, (x + w - 1) / _tw);
        const int b0 = std::max(0, y / _th), b1 = std::min(_ty - 1, (y + h - 1) / _th);
        for (int ty = b0; ty <= b1; ty++)
            for (int tx = a0; tx <= a1; tx++)
                _beforeT[(size_t)ty * _tx + tx] = 1;
        _anyBeforeT = true;
    }

    // A text-layer write (the separate hi-res text surface is not retained).
    void OnText() { if ( _inside ) _text = true; }

    // At the region's draw slot. r = surface px (clipped), nowMs = a monotonic clock.
    // DRAW: the engine first zeroes the tiles ForEachHeld lists (old drawing), then
    // draws, then calls Drawn(). REPLAY: the engine copies back ForEachCopyBack.
    Action Slot(const Rect &r, uint64_t key, double nowMs) { return Slot(r, key, 0, nowMs, false); }
    // Key-only regions whose drawing is known per tile (the engine's probe drawings): underOk(r) tells
    // whether what was drawn under r this frame can be composed with the saved drawing exactly (only tiles
    // where the saved drawing overwrites or lets through every pixel); then it is reused over it.
    template <class U> Action SlotOver(const Rect &r, uint64_t key, double nowMs, U underOk)
    {
        _underOkFn = true;
        _underOk = UnderIn(r) && underOk(r);
        const Action a = Slot(r, key, 0, nowMs, false);
        _underOkFn = false;
        return a;
    }
    // The same for a timed region with a window/sector layer (the map): reused over an underlay on REPLAY frames
    // only (its layer copy still needs nothing under it).
    template <class U> Action SlotOver(const Rect &r, uint64_t key, uint64_t keyA, double nowMs, bool canReuse, U underOk)
    {
        _underOkFn = true;
        _underOk = UnderIn(r) && underOk(r);
        const Action a = Slot(r, key, keyA, nowMs, canReuse);
        _underOkFn = false;
        return a;
    }
    // tiles drawn into before the slot this frame (surface tile index)
    bool BeforeTile(size_t t) const { return _anyBeforeT && _beforeT[t]; }
    // keyA: the window/sector layer alone (canReuse false = never reuse it).
    Action Slot(const Rect &r, uint64_t key, uint64_t keyA, double nowMs, bool canReuse)
    {
        _slotRan = true;
        if ( !On() )
            return DRAW;
        // something under the region this frame: its window/sector layer is not reused
        // (nor captured for reuse), so a reused layer never carries anything stale
        _under = UnderIn(r);
        // drawn under, and that composes exactly with the saved drawing (SlotOver): not a reason to redraw
        const bool underBlocks = _under && !(_underOkFn && _underOk);
        // Capped rate on a rolling deadline from slot start, with a little tolerance so a
        // display running at (or just under) the rate redraws every frame instead of every
        // second one (30 fps stays 30 Hz, 60 fps gives 30 Hz).
        const double period = 1000.0 / _hz;
        const double tol = std::min(4.0, period * 0.25);
        const bool timer = !_keyOnly && (nowMs >= _deadline - tol || nowMs < _deadline - 2.0 * period);
        // Something drawn under the map this frame, or under it in the saved drawing: the
        // saved pixels would show a stale underlay through the map's transparent pixels.
        const bool due = !_valid || _spill || _text || r != _r || key != _key || r.Empty() || timer ||
                         underBlocks || _snapUnder;
        // why (statistics): 1 no valid drawing, 2 drew outside, 4 text, 8 rect, 16 key, 32 timer, 64 drawn under now,
        // 128 drawn under in the saved drawing
        _why = (!_valid ? 1 : 0) | (_spill ? 2 : 0) | (_text ? 4 : 0) | (r != _r ? 8 : 0) | (key != _key ? 16 : 0) | (timer ? 32 : 0) |
               (underBlocks ? 64 : 0) | (_snapUnder ? 128 : 0);
        if ( due )
        {
            if ( timer && nowMs >= _deadline - 2.0 * period )
            {
                _deadline += period;
                if ( _deadline <= nowMs )
                    _deadline = nowMs + period;   // fell behind: no burst of catch-up redraws
            }
            else
                _deadline = nowMs + period;
        }
        if ( due && canReuse && _aValid && _valid && keyA == _aKey && r == _r && !_under && !_spill && !_text )
        {
            _key = key;
            _inside = true;
            _unitsPath = true;
            _snapUnder = false;
            _st.fresh++;
            _st.unitsOnly++;
            return DRAW_UNITS;
        }
        if ( due )
        {
            _aValid = false;
            _aKeyPending = keyA;
            _aClean = canReuse && !_under;
            _snapUnder = _under;
            _unitsPath = false;
            _r = r;
            _key = key;
            _spill = _text = false;
            InnerTiles(_r, _tw, _th, _tx, _ty, &_tx0, &_ty0, &_tx1, &_ty1);
            _inside = true;
            _st.fresh++;
            return DRAW;
        }
        _st.replay++;
        return REPLAY;
    }

    // Tiles the engine must zero before a DRAW / when the held drawing is dropped.
    template <class F> void ForEachHeld(F fn) const
    {
        if ( !_anyHeld )
            return;
        for (int ty = 0; ty < _ty; ty++)
            for (int tx = 0; tx < _tx; tx++)
                if ( _held[(size_t)ty * _tx + tx] )
                    fn(tx * _tw, ty * _th, std::min(_tw, _sw - tx * _tw), std::min(_th, _sh - ty * _th));
    }

    // After the engine zeroed ForEachHeld (DRAW, or BeforeUpload).
    void DropHeld()
    {
        if ( !_anyHeld )
            return;
        std::fill(_held.begin(), _held.end(), 0);
        std::fill(_keep.begin(), _keep.end(), 0);
        _anyHeld = false;
        _st.dropped++;
    }

    // DRAW: the window/sector layer is complete (the engine copied it); the unit layer follows.
    void LayerDone()
    {
        _aKey = _aKeyPending;
        _aValid = _aClean && !_spill && !_text;
        std::fill(_unitNow.begin(), _unitNow.end(), 0);
        _units = true;
    }

    // DRAW_UNITS: rects (inside _r) to copy back from the layer copy: every tile that
    // is not kept, and every tile the last unit layer drew into. Starts the unit layer.
    template <class F> void ForEachRestore(F fn)
    {
        std::fill(_restored.begin(), _restored.end(), 0);
        ForEachRun([this](size_t t) { return !Keep(t) || _unitLast[t]; }, [this, &fn](int x, int y, int w, int h, int t0, int t1, int ty) {
            for (int t = t0; t < t1; t++)
            {
                _restored[(size_t)ty * _tx + t] = 1;
                _keep[(size_t)ty * _tx + t] = 0;
            }
            _st.restored += t1 - t0;
            fn(x, y, w, h);
        });
        std::fill(_unitNow.begin(), _unitNow.end(), 0);
        _units = true;
    }

    // After a DRAW_UNITS' unit layer and BEFORE Drawn(): rects (inside _r) whose pixels changed, for the snapshot.
    template <class F> void ForEachSnapUpdate(F fn)
    {
        ForEachRun([this](size_t t) { return _restored[t] || _unitNow[t]; }, [&fn](int x, int y, int w, int h, int, int, int) { fn(x, y, w, h); });
    }

    bool UnitsPath() const { return _unitsPath; }

    // copied = false: the engine could not keep a copy of this drawing (no memory, or it chose not
    // to): it is not reused, the next frame draws it anew.
    // clean = the saved copy holds the drawing alone even though something was drawn under it this frame
    // (the engine drew it again over an empty rect for the copy): it may be reused.
    void Drawn(double, bool copied = true, bool clean = false)
    {
        _inside = false;
        _valid = copied && !_r.Empty() && (!_under || clean);   // with something under it nothing is saved or kept
        if ( clean )
            _snapUnder = false;
        if ( !copied )
            _aValid = false;
        if ( _units )
            _unitLast.swap(_unitNow);
        else
            _aValid = false;
        _units = false;
    }

    // REPLAY: surface rects (inside _r) to copy back from the snapshot, one per
    // run of tiles in a tile row that is not kept. Calls BeginCopy/EndCopy itself
    // around fn so the copies count as the region's own writes.
    template <class F> void ForEachCopyBack(F fn)
    {
        _inside = true;
        const int a0 = _r.x / _tw, a1 = (_r.x + _r.w - 1) / _tw;
        const int b0 = _r.y / _th, b1 = (_r.y + _r.h - 1) / _th;
        for (int ty = b0; ty <= b1 && ty < _ty; ty++)
        {
            const int y0 = std::max(_r.y, ty * _th), y1 = std::min(_r.y + _r.h, (ty + 1) * _th);
            for (int tx = a0; tx <= a1 && tx < _tx; )
            {
                if ( Keep((size_t)ty * _tx + tx) )
                {
                    tx++;
                    continue;
                }
                int t0 = tx;
                while ( tx <= a1 && tx < _tx && !Keep((size_t)ty * _tx + tx) )
                    tx++;
                const int x0 = std::max(_r.x, t0 * _tw), x1 = std::min(_r.x + _r.w, tx * _tw);
                _st.copied += tx - t0;
                fn(x0, y0, x1 - x0, y1 - y0);
            }
        }
        _inside = false;
    }

    // Before the frame's upload. true = the slot never ran and held tiles exist:
    // the engine zeroes ForEachHeld and calls DropHeld().
    bool MustDropBeforeUpload() const { return _anyHeld && !_slotRan; }

    // Upload: a kept tile is already on the GPU unchanged.
    bool SkipUpload(size_t t)
    {
        if ( Keep(t) ) { _st.keptSkips++; return true; }
        return false;
    }

    // After the upload, before the end-of-frame clear: choose the tiles to keep
    // (inner tiles nothing else wrote into this frame).
    void FrameEnd()
    {
        const bool keep = On() && _slotRan && _valid && !_spill && !_text && !_inside &&
                          _tx1 > _tx0 && _ty1 > _ty0;
        if ( _anyHeld || keep )
        {
            std::fill(_held.begin(), _held.end(), 0);
            std::fill(_keep.begin(), _keep.end(), 0);
        }
        _anyHeld = false;
        if ( keep )
        {
            for (int ty = _ty0; ty < _ty1; ty++)
                for (int tx = _tx0; tx < _tx1; tx++)
                {
                    const size_t t = (size_t)ty * _tx + tx;
                    // a tile something was drawn under this frame holds that too (a drawing reused over it,
                    // SlotOver): never kept (without SlotOver such a frame keeps nothing anyway)
                    if ( !_touched[t] && !(_anyBeforeT && _beforeT[t]) )
                    {
                        _held[t] = _keep[t] = 1;
                        _anyHeld = true;
                    }
                }
        }
        if ( _foreign )
            std::fill(_touched.begin(), _touched.end(), 0);
        if ( !_slotRan )
            _valid = false;   // closed for a frame: draw anew when it comes back
        _slotRan = _foreign = false;
        _inside = false;
        _under = false;
        _before = Rect();
        if ( _anyBeforeT )
        {
            std::fill(_beforeT.begin(), _beforeT.end(), 0);
            _anyBeforeT = false;
        }
    }

private:
    bool UnderIn(const Rect &r) const
    {
        return !_before.Empty() && _before.x < r.x + r.w && r.x < _before.x + _before.w &&
               _before.y < r.y + r.h && r.y < _before.y + _before.h && BeforeTilesIn(r);
    }
    bool BeforeTilesIn(const Rect &r) const
    {
        if ( !_anyBeforeT || r.Empty() )
            return false;
        const int a0 = std::max(0, r.x / _tw), a1 = std::min(_tx - 1, (r.x + r.w - 1) / _tw);
        const int b0 = std::max(0, r.y / _th), b1 = std::min(_ty - 1, (r.y + r.h - 1) / _th);
        for (int ty = b0; ty <= b1; ty++)
            for (int tx = a0; tx <= a1; tx++)
                if ( _beforeT[(size_t)ty * _tx + tx] )
                    return true;
        return false;
    }

    // Runs of tiles (in tile rows over _r) where pick(t) holds: fn(rect inside _r, t0, t1, ty).
    template <class P, class F> void ForEachRun(P pick, F fn)
    {
        if ( _r.Empty() )
            return;
        const int a0 = _r.x / _tw, a1 = std::min(_tx - 1, (_r.x + _r.w - 1) / _tw);
        const int b0 = _r.y / _th, b1 = std::min(_ty - 1, (_r.y + _r.h - 1) / _th);
        for (int ty = b0; ty <= b1; ty++)
        {
            const int y0 = std::max(_r.y, ty * _th), y1 = std::min(_r.y + _r.h, (ty + 1) * _th);
            for (int tx = a0; tx <= a1; )
            {
                if ( !pick((size_t)ty * _tx + tx) ) { tx++; continue; }
                const int t0 = tx;
                while ( tx <= a1 && pick((size_t)ty * _tx + tx) )
                    tx++;
                const int x0 = std::max(_r.x, t0 * _tw), x1 = std::min(_r.x + _r.w, tx * _tw);
                fn(x0, y0, x1 - x0, y1 - y0, t0, tx, ty);
            }
        }
    }

    int _sw = 0, _sh = 0, _tw = 1, _th = 1, _tx = 0, _ty = 0, _hz = 0;
    std::vector<uint8_t> _held, _keep, _touched;
    std::vector<uint8_t> _unitNow, _unitLast, _restored;
    std::vector<uint8_t> _beforeT;                          // tiles drawn into before the slot this frame
    bool _anyBeforeT = false;   // unit-layer tiles (this / last drawing), restored tiles
    bool _aValid = false, _aClean = false, _under = false, _units = false, _unitsPath = false;
    uint64_t _aKey = 0, _aKeyPending = 0;
    bool _valid = false, _inside = false, _slotRan = false, _foreign = false, _spill = false, _text = false, _anyHeld = false;
    Rect _r, _lastForeign, _before;
    uint64_t _key = 0;
    double _deadline = 0;
    bool _snapUnder = false;
    bool _keyOnly = false;
    bool _underOkFn = false, _underOk = false;
    int _why = 0;
    int _tx0 = 0, _ty0 = 0, _tx1 = 0, _ty1 = 0;
    Stats _st;
};

}

#endif
