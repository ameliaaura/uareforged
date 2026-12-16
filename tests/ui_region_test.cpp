// Retained UI region of the tiled 2D layer (src/system/ui_region.h): the map window
// is redrawn at a capped rate and its untouched tiles are neither cleared nor
// uploaded again. No SDL, no GL:
//   c++ -std=c++14 -Wall -Isrc tests/ui_region_test.cpp -o /tmp/urt && /tmp/urt
//
// The simulation mirrors gfx.cpp frame by frame: BeginFrame clear (held tiles kept),
// writes before the map, the map's slot (draw + snapshot, or copy back), writes after
// it, the upload (marked | on-GPU tiles, minus kept tiles) and FrameEnd. After every
// frame the simulated GPU texture must equal the expected picture.
#include "system/ui_region.h"

#include <cstdio>
#include <cstdint>
#include <vector>
#include <algorithm>
#include <cstdlib>

using UiRegion::Rect;
using UiRegion::Tracker;

static long checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { if ( ++failures <= 20 ) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static uint32_t rng = 12345;
static uint32_t Rand() { rng = rng * 1103515245u + 12345u; return (rng >> 8) & 0xFFFFFF; }
static int RandIn(int a, int b) { return a + (int)(Rand() % (uint32_t)(b - a + 1)); }

struct Sim
{
    enum { TW = 8, TH = 4 };
    int W, H, TX, TY;
    std::vector<uint32_t> cpu, gpu, snap, layer;
    std::vector<uint8_t> now, onGpu;
    Tracker rg;
    int failEvery = 0;   // > 0: every n-th drawing's copy cannot be made (an allocation failure)
    long drawsSeen = 0, copiesFailed = 0;

    Sim(int w, int h, int hz) : W(w), H(h)
    {
        TX = (W + TW - 1) / TW;
        TY = (H + TH - 1) / TH;
        cpu.assign(W * H, 0);
        gpu.assign(W * H, 0);
        now.assign(TX * TY, 0);
        onGpu.assign(TX * TY, 0);
        rg.Setup(W, H, TW, TH, hz);
    }
    void Mark(int x, int y, int w, int h)
    {
        int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(W, x + w), y1 = std::min(H, y + h);
        if ( x1 <= x0 || y1 <= y0 )
            return;
        rg.OnMark(x0, y0, x1 - x0, y1 - y0, [this](int x, int y, int w, int h) { ClearTile(x, y, w, h); });
        for (int ty = y0 / TH; ty <= (y1 - 1) / TH; ty++)
            for (int tx = x0 / TW; tx <= (x1 - 1) / TW; tx++)
                now[ty * TX + tx] = 1;
    }
    // opaque write of v (0 = transparent pixel: left as is), like a colour-keyed blit
    void Write(int x, int y, int w, int h, uint32_t seed, bool holes)
    {
        Mark(x, y, w, h);
        for (int yy = std::max(0, y); yy < std::min(H, y + h); yy++)
            for (int xx = std::max(0, x); xx < std::min(W, x + w); xx++)
            {
                uint32_t v = (seed * 2654435761u + (uint32_t)(yy * 977 + xx * 31)) | 1;
                if ( holes && (((xx + yy + seed) % 3) == 0 || (xx / 10) % 3 == 1) )   // holes, and empty gaps (a tool bar's)
                    continue;
                cpu[yy * W + xx] = v;
            }
    }
    void ClearTile(int x, int y, int w, int h)
    {
        for (int yy = y; yy < y + h; yy++)
            for (int xx = x; xx < x + w; xx++)
                cpu[yy * W + xx] = 0;
    }
    void BeginFrameClear()
    {
        for (int t = 0; t < TX * TY; t++)
            if ( now[t] && !rg.Held(t) )
            {
                ClearTile((t % TX) * TW, (t / TX) * TH, std::min((int)TW, W - (t % TX) * TW), std::min((int)TH, H - (t / TX) * TH));
                now[t] = 0;
            }
    }
    void ClearHeld()
    {
        rg.ForEachHeld([this](int x, int y, int w, int h) { ClearTile(x, y, w, h); });
        rg.DropHeld();
    }
    void Copy(std::vector<uint32_t> &to, const Rect &R, int x, int y, int w, int h)
    {
        for (int yy = y; yy < y + h; yy++)
            for (int xx = x; xx < x + w; xx++)
                to[(size_t)(yy - R.y) * R.w + (xx - R.x)] = cpu[yy * W + xx];
    }
    // the map's unit layer: a few small icons whose places follow `content`
    void Units(const Rect &r, uint32_t content)
    {
        for (int i = 0; i < 3; i++)
        {
            uint32_t h = content * 2654435761u + (uint32_t)i * 40503u;
            int x = r.x + (int)(h % (uint32_t)std::max(1, r.w - 3)), y = r.y + (int)((h >> 12) % (uint32_t)std::max(1, r.h - 2));
            Write(x, y, std::min(3, r.x + r.w - x), std::min(2, r.y + r.h - y), content + i, false);
        }
    }
    // returns true when drawn fresh (DRAW or DRAW_UNITS)
    bool Slot(const Rect &r, uint64_t key, uint64_t keyA, double ms, uint32_t content, long *unitsOnly)
    {
        const Tracker::Action act = rg.Slot(r, key, keyA, ms, layer.size() == (size_t)r.w * r.h);
        if ( act == Tracker::DRAW )
        {
            ClearHeld();
            Write(r.x, r.y, r.w, r.h, (uint32_t)keyA, true);   // window + sectors: partly transparent
            layer.assign((size_t)r.w * r.h, 0);
            Copy(layer, r, r.x, r.y, r.w, r.h);
            rg.LayerDone();
            Units(r, content);
            if ( failEvery > 0 && ++drawsSeen % failEvery == 0 )
            {
                // no copy (as gfx.cpp RegionDrawn when RegionBuf fails): the copy is gone, not reused
                snap.clear();
                copiesFailed++;
                rg.Drawn(ms, false);
                return true;
            }
            snap.assign((size_t)r.w * r.h, 0);
            Copy(snap, r, r.x, r.y, r.w, r.h);
            rg.Drawn(ms);
            return true;
        }
        if ( act == Tracker::DRAW_UNITS )
        {
            const Rect R = rg.R();
            rg.ForEachRestore([this, &R](int x, int y, int w, int h) {
                Mark(x, y, w, h);
                for (int yy = y; yy < y + h; yy++)
                    for (int xx = x; xx < x + w; xx++)
                        cpu[yy * W + xx] = layer[(size_t)(yy - R.y) * R.w + (xx - R.x)];
            });
            Units(R, content);
            rg.ForEachSnapUpdate([this, &R](int x, int y, int w, int h) { Copy(snap, R, x, y, w, h); });
            rg.Drawn(ms);
            (*unitsOnly)++;
            return true;
        }
        const Rect R = rg.R();
        rg.ForEachCopyBack([this, &R](int x, int y, int w, int h) {
            for (int yy = y; yy < y + h; yy++)
                for (int xx = x; xx < x + w; xx++)
                    cpu[yy * W + xx] = snap[(size_t)(yy - R.y) * R.w + (xx - R.x)];
            Mark(x, y, w, h);
        });
        return false;
    }
    void Upload()
    {
        if ( rg.MustDropBeforeUpload() )
            ClearHeld();
        for (int t = 0; t < TX * TY; t++)
        {
            if ( !(now[t] || onGpu[t]) || (rg.AnyHeld() && rg.SkipUpload(t)) )
                continue;
            const int x0 = (t % TX) * TW, y0 = (t / TX) * TH;
            for (int y = y0; y < std::min(H, y0 + TH); y++)
                for (int x = x0; x < std::min(W, x0 + TW); x++)
                    gpu[y * W + x] = cpu[y * W + x];
        }
        onGpu = now;
        rg.FrameEnd();
    }
};

// Expected picture (current-frame compositing): the same writes on a plain surface
// cleared every frame; the map's own pixels (its last drawing, on a clear background:
// window + sectors with transparent holes, then the unit icons) are composited over
// whatever was drawn under it THIS frame. A redraw uses this frame's content; a reused
// frame shows the map's last drawing, but never a stale underlay.
struct Ref
{
    int W, H;
    std::vector<uint32_t> px, mapOnly;
    Rect mapR;
    Ref(int w, int h) : W(w), H(h), px(w * h, 0) {}
    void Clear() { std::fill(px.begin(), px.end(), 0u); }
    static void WriteTo(std::vector<uint32_t> &buf, int bw, int bx, int by, int bh, int x, int y, int w, int h, uint32_t seed, bool holes)
    {
        // buf covers [bx, bx+bw) x [by, by+bh) of the surface
        for (int yy = std::max(by, y); yy < std::min(by + bh, y + h); yy++)
            for (int xx = std::max(bx, x); xx < std::min(bx + bw, x + w); xx++)
            {
                uint32_t v = (seed * 2654435761u + (uint32_t)(yy * 977 + xx * 31)) | 1;
                if ( holes && (((xx + yy + seed) % 3) == 0 || (xx / 10) % 3 == 1) )   // holes, and empty gaps (a tool bar's)
                    continue;
                buf[(size_t)(yy - by) * bw + (xx - bx)] = v;
            }
    }
    void Write(int x, int y, int w, int h, uint32_t seed, bool holes) { WriteTo(px, W, 0, 0, H, x, y, w, h, seed, holes); }
    void Map(bool fresh, const Rect &r, uint64_t keyA, uint32_t content)
    {
        if ( fresh )
        {
            mapR = r;
            mapOnly.assign((size_t)r.w * r.h, 0);
            WriteTo(mapOnly, r.w, r.x, r.y, r.h, r.x, r.y, r.w, r.h, (uint32_t)keyA, true);
            for (int i = 0; i < 3; i++)
            {
                uint32_t h = content * 2654435761u + (uint32_t)i * 40503u;
                int x = r.x + (int)(h % (uint32_t)std::max(1, r.w - 3)), y = r.y + (int)((h >> 12) % (uint32_t)std::max(1, r.h - 2));
                WriteTo(mapOnly, r.w, r.x, r.y, r.h, x, y, std::min(3, r.x + r.w - x), std::min(2, r.y + r.h - y), content + i, false);
            }
        }
        for (int y = 0; y < mapR.h; y++)
            for (int x = 0; x < mapR.w; x++)
                if ( uint32_t v = mapOnly[(size_t)y * mapR.w + x] )
                    px[(mapR.y + y) * W + mapR.x + x] = v;
    }
};

static void TestInnerTiles()
{
    int a, b, c, d;
    UiRegion::InnerTiles(Rect(0, 0, 64, 32), 64, 32, 10, 10, &a, &b, &c, &d);
    CHECK(a == 0 && b == 0 && c == 1 && d == 1);
    UiRegion::InnerTiles(Rect(1, 1, 64, 32), 64, 32, 10, 10, &a, &b, &c, &d);
    CHECK(c == a || d == b);                          // no tile fully inside
    UiRegion::InnerTiles(Rect(10, 5, 300, 100), 64, 32, 10, 10, &a, &b, &c, &d);
    CHECK(a == 1 && b == 1 && c == 4 && d == 3);      // x 64..256, y 32..96
    UiRegion::InnerTiles(Rect(600, 300, 100, 100), 64, 32, 10, 10, &a, &b, &c, &d);
    CHECK(c <= 10 && d <= 10);
}

static void TestDueRules()
{
    Tracker t;
    t.Setup(640, 320, 64, 32, 30);
    Rect r(64, 32, 256, 128);
    CHECK(t.Slot(r, 1, 0.0) == Tracker::DRAW);       // first time
    t.Drawn(0.0);
    t.FrameEnd();
    CHECK(t.AnyHeld());
    CHECK(t.Slot(r, 1, 10.0) == Tracker::REPLAY);    // same key, within 1/30 s
    t.FrameEnd();
    CHECK(t.Slot(r, 2, 20.0) == Tracker::DRAW);      // key changed: at once
    t.Drawn(20.0);
    t.FrameEnd();
    CHECK(t.Slot(r, 2, 40.0) == Tracker::REPLAY);
    t.FrameEnd();
    CHECK(t.Slot(r, 2, 54.0) == Tracker::DRAW);      // 34 ms later: period elapsed
    t.Drawn(54.0);
    t.FrameEnd();
    CHECK(t.Slot(Rect(64, 32, 256, 160), 2, 60.0) == Tracker::DRAW);   // resized
    t.Drawn(60.0);
    t.FrameEnd();
    t.FrameEnd();                                     // a frame without the map (closed)
    CHECK(!t.AnyHeld());
    CHECK(t.Slot(Rect(64, 32, 256, 160), 2, 62.0) == Tracker::DRAW);   // back: drawn anew
    t.Drawn(62.0);
    t.FrameEnd();
    // clock going backwards never freezes the map
    CHECK(t.Slot(Rect(64, 32, 256, 160), 2, 1.0) == Tracker::DRAW);
    t.Drawn(1.0);
    t.FrameEnd();
    // text inside the region: drawn every frame while it lasts
    CHECK(t.Slot(Rect(64, 32, 256, 160), 2, 2.0) == Tracker::REPLAY);
    t.FrameEnd();
    CHECK(t.Slot(Rect(64, 32, 256, 160), 2, 40.0) == Tracker::DRAW);
    t.OnText();
    t.Drawn(40.0);
    t.FrameEnd();
    CHECK(!t.AnyHeld());
    CHECK(t.Slot(Rect(64, 32, 256, 160), 2, 41.0) == Tracker::DRAW);
    t.Drawn(41.0);
    // drawing outside its rect: never kept
    t.FrameEnd();
    CHECK(t.Slot(Rect(64, 32, 256, 160), 2, 80.0) == Tracker::DRAW);
    t.OnMark(0, 0, 10, 10);
    t.Drawn(80.0);
    t.FrameEnd();
    CHECK(!t.AnyHeld());
    // hz 0: inert, always draw
    Tracker off;
    off.Setup(640, 320, 64, 32, 0);
    CHECK(!off.On());
    CHECK(off.Slot(r, 1, 0.0) == Tracker::DRAW);
    off.Drawn(0.0);
    off.FrameEnd();
    CHECK(!off.AnyHeld());
    CHECK(off.Slot(r, 1, 1.0) == Tracker::DRAW);
}

// The capped rate follows slot start on a rolling deadline: a display at the rate redraws
// every frame, faster displays settle at the rate, slower ones redraw every frame.
static void TestCadence()
{
    struct Case { double dt, jitter; int lo, hi; };
    const Case cases[] = { {1000.0 / 30, 0, 29, 31}, {1000.0 / 30, 1.5, 28, 31}, {1000.0 / 60, 0, 29, 31},
                           {1000.0 / 60, 1.0, 28, 31}, {1000.0 / 144, 0, 28, 31}, {1000.0 / 240, 0.5, 28, 31},
                           {50.0, 0, 19, 21}, {1000.0 / 29, 0, 28, 30} };
    for (const Case &c : cases)
    {
        Tracker t;
        t.Setup(640, 320, 64, 32, 30);
        Rect r(64, 32, 256, 128);
        double ms = 1000.0;
        int draws = 0;
        rng = 99;
        while ( ms < 1000.0 + 10000.0 )
        {
            ms += c.dt + (c.jitter > 0 ? ((int)(Rand() % 2001) - 1000) / 1000.0 * c.jitter : 0.0);
            if ( t.Slot(r, 1, ms) != Tracker::REPLAY )
            {
                draws++;
                t.Drawn(ms + 1.0);   // drawing time does not matter (scheduled from slot start)
            }
            t.FrameEnd();
        }
        const int perSec = draws / 10;
        CHECK(perSec >= c.lo && perSec <= c.hi);
        if ( perSec < c.lo || perSec > c.hi )
            std::printf("cadence dt %.2f jitter %.1f: %d redraws/s\n", c.dt, c.jitter, perSec);
    }
}

// Random frames: map open/closed, moving/resizing, key changes, foreign writes
// before and after the map (inside, across and outside it), frame times from 2 to 50 ms.
static void TestSimulation(int seedBase, int frames, int failEvery = 0)
{
    rng = 777u + (uint32_t)seedBase;
    const int W = 200, H = 120;
    Sim s(W, H, 30);
    s.failEvery = failEvery;
    Ref ref(W, H);
    Rect r(20, 10, 120, 70);
    uint64_t key = 1, keyA = 77;
    long unitsOnly = 0;
    double ms = 0;
    uint32_t content = 1;
    bool open = true;
    long fresh = 0, replays = 0, skipped = 0;
    for (int f = 0; f < frames; f++)
    {
        ms += RandIn(2, 50) * (RandIn(0, 9) ? 0.2 : 1.0);
        content++;                                   // the map's units move every frame
        if ( RandIn(0, 60) == 0 ) open = !open;
        if ( RandIn(0, 80) == 0 ) r = Rect(RandIn(0, 60), RandIn(0, 30), RandIn(40, 140), RandIn(20, 90));
        if ( RandIn(0, 40) == 0 ) key++;
        if ( RandIn(0, 120) == 0 ) { keyA++; key++; }   // the sector layer changed (the full key covers it)

        s.BeginFrameClear();
        ref.Clear();
        // before the map: a window beneath it now and then, plus a fixed HUD strip
        s.Write(0, 0, W, 3, 9, false); ref.Write(0, 0, W, 3, 9, false);
        if ( RandIn(0, 30) == 0 )
        {
            int x = RandIn(0, W - 10), y = RandIn(0, H - 10), w = RandIn(4, 60), h = RandIn(2, 30);
            uint32_t v = (uint32_t)RandIn(100, 999);
            s.Write(x, y, w, h, v, false);
            ref.Write(x, y, w, h, v, false);
        }
        bool drawnNow = false;
        if ( open )
        {
            drawnNow = s.Slot(r, key, keyA, ms, content, &unitsOnly);
            ref.Map(drawnNow, r, keyA, content);
            (drawnNow ? fresh : replays)++;
        }
        // after the map: text lines over it (every frame), sometimes a tooltip
        uint32_t tv = (uint32_t)(f % 7 + 3);
        s.Write(25, 15, 60, 3, tv, true); ref.Write(25, 15, 60, 3, tv, true);
        if ( RandIn(0, 5) == 0 )
        {
            int x = RandIn(0, W - 10), y = RandIn(0, H - 10), w = RandIn(4, 50), h = RandIn(2, 12);
            uint32_t v = (uint32_t)RandIn(1000, 9999);
            s.Write(x, y, w, h, v, false);
            ref.Write(x, y, w, h, v, false);
        }
        long before = s.rg.GetStats().keptSkips;
        s.Upload();
        skipped += s.rg.GetStats().keptSkips - before;
        bool same = s.gpu == ref.px;
        CHECK(same);
        if ( !same )
            return;
    }
    CHECK(fresh > 0 && replays > 0 && skipped > 0 && unitsOnly > 0);  // the savings paths really ran
    if ( failEvery > 0 )
        CHECK(s.copiesFailed > 0);
}

// Upload rects: exact cover of the mask, no overlap; few rects for rings / crosses.
static void TestMaskRects()
{
    const int W = 45, H = 34;
    std::vector<uint8_t> m(W * H, 0);
    std::vector<Rect> out;
    // a ring (map edges) + a cross (crosshair)
    for (int x = 0; x < W; x++) m[0 * W + x] = m[(H - 1) * W + x] = 1;
    for (int y = 0; y < H; y++) m[y * W + 0] = m[y * W + W - 1] = m[y * W + 20] = 1;
    for (int x = 0; x < W; x++) m[12 * W + x] = 1;
    UiRegion::MaskRects(m, W, H, out);
    std::vector<int> cover(W * H, 0);
    for (const Rect &r : out)
        for (int y = r.y; y < r.y + r.h; y++)
            for (int x = r.x; x < r.x + r.w; x++) { cover[y * W + x]++; }
    bool exact = true;
    for (int i = 0; i < W * H; i++) exact = exact && cover[i] == (m[i] ? 1 : 0);
    CHECK(exact);
    CHECK(out.size() <= 9);                           // rows 0, 12, H-1 + 3 columns x 2 bands
    // a plain rectangle stays one rect
    std::fill(m.begin(), m.end(), 0);
    for (int y = 5; y < 9; y++) for (int x = 3; x < 17; x++) m[y * W + x] = 1;
    UiRegion::MaskRects(m, W, H, out);
    CHECK(out.size() == 1 && out[0] == Rect(3, 5, 14, 4));
    // random masks: always an exact, non-overlapping cover
    for (int k = 0; k < 300; k++)
    {
        for (auto &v : m) v = (Rand() % 3) == 0;
        UiRegion::MaskRects(m, W, H, out);
        std::fill(cover.begin(), cover.end(), 0);
        for (const Rect &r : out)
            for (int y = r.y; y < r.y + r.h; y++)
                for (int x = r.x; x < r.x + r.w; x++) cover[y * W + x]++;
        bool ok = true;
        for (int i = 0; i < W * H; i++) ok = ok && cover[i] == (m[i] ? 1 : 0);
        CHECK(ok);
    }
}

// Several retained regions at once, as gfx.cpp runs them: the map (timed, 30 Hz) and the
// in-mission windows (key-only: an unchanged key is an unchanged picture). Engine rules
// mirrored here: every write is announced to every tracker; a region whose rect overlaps a
// region already placed this frame gets no slot (drawn as before, its tracker drops what it
// holds); copy-backs announce before they write; a tile held or kept by any tracker is not
// cleared / not uploaded. Windows open, close, move, change z-order and content.
struct MultiSim
{
    enum { TW = 8, TH = 4, N = 4 };   // region 0 = the map, 1..3 = windows
    int W, H, TX, TY;
    std::vector<uint32_t> cpu, gpu;
    std::vector<uint8_t> now, onGpu;
    Tracker rg[N];
    std::vector<uint32_t> snap[N];
    std::vector<Rect> placed;
    int idle[N] = {0, 0, 0, 0};   // frames since the window's slot last ran (windows only, as gfx.cpp)
    // A draw clip (a caption's text box): writes land only inside it, but their marks cover the whole
    // destination (gfx.cpp marks a glyph's destination, then blits under the clip).
    bool clipOn = false;
    Rect clip;
    bool oldClear = false;      // the clear of a given-up tile obeys the clip (SDL_FillRect: the bug)
    bool honourFail = true;     // a drawing with a failed step is not kept (Drawn(ms, false): the fix)
    long emptySkipped = 0;      // all-empty tile parts a replay did not copy back

    MultiSim(int w, int h) : W(w), H(h)
    {
        TX = (W + TW - 1) / TW;
        TY = (H + TH - 1) / TH;
        cpu.assign(W * H, 0);
        gpu.assign(W * H, 0);
        now.assign(TX * TY, 0);
        onGpu.assign(TX * TY, 0);
        for (int i = 0; i < N; i++)
        {
            rg[i].SetKeyOnly(i > 0);
            rg[i].Setup(W, H, TW, TH, i > 0 ? 1 : 30);
        }
    }
    void ClearTile(int x, int y, int w, int h)
    {
        for (int yy = y; yy < y + h; yy++)
            for (int xx = x; xx < x + w; xx++)
                cpu[yy * W + xx] = 0;
    }
    // a retained tile given up: the engine's own clear (ui_region.h ClearPixels32), or the old clipped fill
    void GiveUpTile(int x, int y, int w, int h)
    {
        if ( oldClear && clipOn )
        {
            const int x0 = std::max(x, clip.x), y0 = std::max(y, clip.y);
            const int x1 = std::min(x + w, clip.x + clip.w), y1 = std::min(y + h, clip.y + clip.h);
            if ( x1 > x0 && y1 > y0 )
                ClearTile(x0, y0, x1 - x0, y1 - y0);
            return;
        }
        UiRegion::ClearPixels32((uint8_t *)cpu.data(), W * 4, W, H, x, y, w, h);
    }
    void Mark(int x, int y, int w, int h)
    {
        int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(W, x + w), y1 = std::min(H, y + h);
        if ( x1 <= x0 || y1 <= y0 )
            return;
        for (int i = 0; i < N; i++)
            if ( i == 0 || idle[i] <= 1 )   // an idle window's tracker is not told
                rg[i].OnMark(x0, y0, x1 - x0, y1 - y0, [this](int x, int y, int w, int h) { GiveUpTile(x, y, w, h); });
        for (int ty = y0 / TH; ty <= (y1 - 1) / TH; ty++)
            for (int tx = x0 / TW; tx <= (x1 - 1) / TW; tx++)
                now[ty * TX + tx] = 1;
    }
    void Write(int x, int y, int w, int h, uint32_t seed, bool holes, int skipBand = -1)
    {
        Mark(x, y, w, h);
        for (int yy = std::max(0, y); yy < std::min(H, y + h); yy++)
            for (int xx = std::max(0, x); xx < std::min(W, x + w); xx++)
            {
                if ( clipOn && (xx < clip.x || yy < clip.y || xx >= clip.x + clip.w || yy >= clip.y + clip.h) )
                    continue;
                if ( skipBand >= 0 && yy - y >= skipBand && yy - y < skipBand + 3 )
                    continue;   // a draw step that failed (a line of text missing)
                uint32_t v = (seed * 2654435761u + (uint32_t)(yy * 977 + xx * 31)) | 1;
                if ( holes && (((xx + yy + seed) % 3) == 0 || (xx / 10) % 3 == 1) )   // holes, and empty gaps (a tool bar's)
                    continue;
                cpu[yy * W + xx] = v;
            }
    }
    bool HeldAny(size_t t) const { for (int i = 0; i < N; i++) if ( rg[i].Held(t) ) return true; return false; }
    bool SkipAny(size_t t) { for (int i = 0; i < N; i++) if ( rg[i].AnyHeld() && rg[i].SkipUpload(t) ) return true; return false; }
    void ClearHeld(int i)
    {
        rg[i].ForEachHeld([this](int x, int y, int w, int h) { GiveUpTile(x, y, w, h); });
        rg[i].DropHeld();
    }
    void BeginFrameClear()
    {
        for (int t = 0; t < TX * TY; t++)
            if ( now[t] && !HeldAny(t) )
            {
                ClearTile((t % TX) * TW, (t / TX) * TH, std::min((int)TW, W - (t % TX) * TW), std::min((int)TH, H - (t / TX) * TH));
                now[t] = 0;
            }
        placed.clear();
    }
    bool Overlap(const Rect &r) const
    {
        for (const Rect &q : placed)
            if ( q.x < r.x + r.w && r.x < q.x + q.w && q.y < r.y + r.h && r.y < q.y + q.h )
                return true;
        return false;
    }
    // Draws region i (seed = its picture); returns 0 = reused, 1 = drawn with a slot, 2 = drawn without one
    int Region(int i, const Rect &r, uint64_t key, uint32_t seed, double ms, int failBand = -1)
    {
        if ( Overlap(r) || (i > 0 && idle[i] > 1) )
        {
            if ( i > 0 && !Overlap(r) )
                idle[i] = 0;   // back after a gap: drawn as before this frame, a slot from the next
            Write(r.x, r.y, r.w, r.h, seed, true, failBand);
            return 2;
        }
        placed.push_back(r);
        if ( i > 0 )
            idle[i] = 0;
        const Tracker::Action act = rg[i].Slot(r, key, ms);
        if ( act == Tracker::DRAW )
        {
            ClearHeld(i);
            Write(r.x, r.y, r.w, r.h, seed, true, failBand);
            const Rect R = rg[i].R();
            snap[i].assign((size_t)R.w * R.h, 0);
            for (int yy = R.y; yy < R.y + R.h; yy++)
                for (int xx = R.x; xx < R.x + R.w; xx++)
                    snap[i][(size_t)(yy - R.y) * R.w + (xx - R.x)] = cpu[yy * W + xx];
            rg[i].Drawn(ms, !(failBand >= 0 && honourFail));   // gfx.cpp WinDrawn: a failed step keeps nothing
            return 1;
        }
        const Rect R = rg[i].R();
        rg[i].ForEachCopyBack([this, i, &R](int x, int y, int w, int h) {
            // as gfx.cpp WinSlot: per tile, an all-empty part of the saved drawing is not copied or marked
            for (int sx = x; sx < x + w; )
            {
                const int ex = std::min(x + w, (sx / TW + 1) * TW);
                bool any = false;
                for (int yy = y; yy < y + h && !any; yy++)
                    for (int xx = sx; xx < ex && !any; xx++)
                        any = snap[i][(size_t)(yy - R.y) * R.w + (xx - R.x)] != 0;
                if ( !any )
                    emptySkipped++;
                if ( any )
                {
                    Mark(sx, y, ex - sx, h);
                    for (int yy = y; yy < y + h; yy++)
                        for (int xx = sx; xx < ex; xx++)
                            cpu[yy * W + xx] = snap[i][(size_t)(yy - R.y) * R.w + (xx - R.x)];
                }
                sx = ex;
            }
        });
        return 0;
    }
    void Upload()
    {
        for (int i = 0; i < N; i++)
            if ( rg[i].MustDropBeforeUpload() )
                ClearHeld(i);
        for (int t = 0; t < TX * TY; t++)
        {
            if ( !(now[t] || onGpu[t]) || SkipAny(t) )
                continue;
            const int x0 = (t % TX) * TW, y0 = (t / TX) * TH;
            for (int y = y0; y < std::min(H, y0 + TH); y++)
                for (int x = x0; x < std::min(W, x0 + TW); x++)
                    gpu[y * W + x] = cpu[y * W + x];
        }
        onGpu = now;
        for (int i = 0; i < N; i++)
        {
            rg[i].FrameEnd();
            idle[i]++;
        }
    }
};

// Returns true when every frame matched. oldClear / keepFailed put back the two faults found in review
// (a clipped clear of a given-up tile; a drawing with a failed step kept for reuse): with them a run must
// show a wrong frame somewhere (main checks that), without them never.
static bool TestWindows(int seedBase, int frames, bool oldClear = false, bool keepFailed = false)
{
    rng = 4242u + (uint32_t)seedBase;
    const int W = 240, H = 140;
    MultiSim s(W, H);
    s.oldClear = oldClear;
    s.honourFail = !keepFailed;
    const bool fault = oldClear || keepFailed;
    long captions = 0, fails = 0;
    Ref ref(W, H);
    struct Win { Rect r; uint64_t key; bool open; };
    Win win[MultiSim::N];
    // a rect inside the surface (the engine clips window rects to it)
    auto randRect = [&]() {
        const int x = RandIn(0, W - 24), y = RandIn(0, H - 14);
        return Rect(x, y, RandIn(20, std::min(110, W - x)), RandIn(12, std::min(60, H - y)));
    };
    for (int i = 0; i < MultiSim::N; i++)
        win[i] = { randRect(), (uint64_t)(100 * i + 1), RandIn(0, 1) == 1 };
    int order[MultiSim::N] = {0, 1, 2, 3};
    std::vector<uint32_t> mapOnly;   // the map's last drawing (it may be reused while its units move)
    Rect mapR;
    double ms = 0;
    uint32_t content = 1;
    long reused = 0, drawn = 0, noSlot = 0, skipped = 0;
    for (int f = 0; f < frames; f++)
    {
        ms += RandIn(2, 40) * 0.5;
        content++;
        for (int i = 0; i < MultiSim::N; i++)
        {
            if ( RandIn(0, 90) == 0 ) win[i].open = !win[i].open;
            if ( RandIn(0, 120) == 0 ) win[i].r = randRect();
            if ( i > 0 && RandIn(0, 25) == 0 ) win[i].key++;       // selection, scrolling, a number
        }
        if ( RandIn(0, 70) == 0 ) std::swap(order[RandIn(0, 3)], order[RandIn(0, 3)]);   // brought to front

        s.BeginFrameClear();
        ref.Clear();
        s.Write(0, 0, W, 3, 9, false); ref.Write(0, 0, W, 3, 9, false);   // a HUD strip
        if ( RandIn(0, 20) == 0 )
        {
            int x = RandIn(0, W - 10), y = RandIn(0, H - 10), w = RandIn(4, 60), h = RandIn(2, 30);
            uint32_t v = (uint32_t)RandIn(100, 999);
            s.Write(x, y, w, h, v, false); ref.Write(x, y, w, h, v, false);
        }
        if ( RandIn(0, 12) == 0 )
        {
            // a centred caption drawn through a text box clip, before the windows (the vehicle-destruction
            // caption); often the same frame closes the windows (death closes them)
            captions++;
            const int w = RandIn(40, 160), h = RandIn(6, 20), x = (W - w) / 2, y = RandIn(30, H - 30);
            s.clip = Rect(x + RandIn(0, 8), y + RandIn(0, 3), w - RandIn(8, 30), h - RandIn(2, 5));
            s.clipOn = true;
            const uint32_t v = (uint32_t)RandIn(10000, 19999);
            s.Write(x, y, w, h, v, false);
            for (int yy = std::max(y, s.clip.y); yy < std::min(y + h, s.clip.y + s.clip.h); yy++)
                for (int xx = std::max(x, s.clip.x); xx < std::min(x + w, s.clip.x + s.clip.w); xx++)
                    ref.px[yy * W + xx] = (v * 2654435761u + (uint32_t)(yy * 977 + xx * 31)) | 1;
            s.clipOn = false;
            if ( RandIn(0, 1) )
                for (int i = 1; i < MultiSim::N; i++)
                    win[i].open = false;
        }
        for (int k = 0; k < MultiSim::N; k++)
        {
            const int i = order[k];
            if ( !win[i].open )
                continue;
            const bool isMap = i == 0;
            // the map's picture follows its moving units; a reused map shows its last drawing
            const uint32_t seed = isMap ? content : (uint32_t)win[i].key;
            // now and then a window's drawing has a failed step (a glyph not rendered): a band is missing
            const int failBand = (!isMap && RandIn(0, 18) == 0) ? RandIn(0, std::max(0, win[i].r.h - 3)) : -1;
            const int res = s.Region(i, win[i].r, win[i].key, seed, ms, failBand);
            if ( res != 0 && failBand >= 0 )
                fails++;
            (res == 0 ? reused : (res == 1 ? drawn : noSlot))++;
            if ( isMap )
            {
                if ( res != 0 )
                {
                    mapR = win[i].r;
                    mapOnly.assign((size_t)mapR.w * mapR.h, 0);
                    Ref::WriteTo(mapOnly, mapR.w, mapR.x, mapR.y, mapR.h, mapR.x, mapR.y, mapR.w, mapR.h, seed, true);
                }
                for (int y = 0; y < mapR.h; y++)
                    for (int x = 0; x < mapR.w; x++)
                        if ( uint32_t v = mapOnly[(size_t)y * mapR.w + x] )
                            ref.px[(mapR.y + y) * W + mapR.x + x] = v;
            }
            else
            {
                // a window's picture is its key's: identical whether reused or drawn
                std::vector<uint32_t> only((size_t)win[i].r.w * win[i].r.h, 0);
                const Rect &r = win[i].r;
                Ref::WriteTo(only, r.w, r.x, r.y, r.h, r.x, r.y, r.w, r.h, seed, true);
                if ( res != 0 && failBand >= 0 )   // drawn this frame with the failed step: that frame shows the gap
                    for (int y = failBand; y < std::min(r.h, failBand + 3); y++)
                        for (int x = 0; x < r.w; x++)
                            only[(size_t)y * r.w + x] = 0;
                for (int y = 0; y < r.h; y++)
                    for (int x = 0; x < r.w; x++)
                        if ( uint32_t v = only[(size_t)y * r.w + x] )
                            ref.px[(r.y + y) * W + r.x + x] = v;
            }
        }
        // after the windows: a tooltip now and then
        if ( RandIn(0, 6) == 0 )
        {
            int x = RandIn(0, W - 10), y = RandIn(0, H - 10), w = RandIn(4, 50), h = RandIn(2, 12);
            uint32_t v = (uint32_t)RandIn(1000, 9999);
            s.Write(x, y, w, h, v, false); ref.Write(x, y, w, h, v, false);
        }
        long before = 0;
        for (int i = 0; i < MultiSim::N; i++) before += s.rg[i].GetStats().keptSkips;
        s.Upload();
        for (int i = 0; i < MultiSim::N; i++) skipped += s.rg[i].GetStats().keptSkips;
        skipped -= before;
        bool same = s.gpu == ref.px;
        if ( !fault )
            CHECK(same);
        if ( !same )
        {
            if ( !fault )
                std::printf("windows seed %d: frame %d differs\n", seedBase, f);
            return false;
        }
    }
    if ( !fault )
        CHECK(reused > 0 && drawn > 0 && noSlot > 0 && skipped > 0 && captions > 0 && fails > 0 && s.emptySkipped > 0);   // every path really ran
    return true;
}

// Key-only: never redrawn by time, at once on a key or rect change.
static void TestKeyOnly()
{
    Tracker t;
    t.SetKeyOnly(true);
    t.Setup(640, 320, 64, 32, 1);
    CHECK(t.On());
    Rect r(64, 32, 256, 128);
    CHECK(t.Slot(r, 5, 0.0) == Tracker::DRAW);
    t.Drawn(0.0);
    t.FrameEnd();
    for (int i = 1; i < 200; i++)
    {
        CHECK(t.Slot(r, 5, i * 50.0) == Tracker::REPLAY);   // 10 s, no timed redraw
        t.FrameEnd();
    }
    CHECK(t.Slot(r, 6, 10001.0) == Tracker::DRAW);          // new key: that frame
    t.Drawn(10001.0);
    t.FrameEnd();
    CHECK(t.Slot(Rect(64, 32, 256, 136), 6, 10002.0) == Tracker::DRAW);   // resized: that frame
    t.Drawn(10002.0);
    t.FrameEnd();
    CHECK(t.Slot(Rect(64, 32, 256, 136), 6, 10003.0) == Tracker::REPLAY);
    t.FrameEnd();
    // text drawn under it this frame (the hi-res text layer): drawn as before, nothing kept
    t.NoteBefore(70, 40, 20, 4);
    CHECK(t.Slot(Rect(64, 32, 256, 136), 6, 10004.0) == Tracker::DRAW);
    t.Drawn(10004.0);
    t.FrameEnd();
    CHECK(!t.AnyHeld());
    CHECK(t.Slot(Rect(64, 32, 256, 136), 6, 10005.0) == Tracker::DRAW);   // the next frame draws it anew
    t.Drawn(10005.0);
    t.FrameEnd();
    // text elsewhere: no effect
    t.NoteBefore(0, 0, 10, 4);
    CHECK(t.Slot(Rect(64, 32, 256, 136), 6, 10006.0) == Tracker::REPLAY);
    t.FrameEnd();
}

// A drawing whose copy could not be made (allocation failure) is never reused: the next slot draws
// anew (the map's RegionDrawn used to call Invalidate() before Drawn(), which marked it valid again).
static void TestCopyFailed()
{
    Tracker t;
    t.Setup(640, 320, 64, 32, 30);
    Rect r(64, 32, 256, 128);
    CHECK(t.Slot(r, 1, 0.0) == Tracker::DRAW);
    t.Drawn(0.0, false);
    CHECK(!t.Valid());
    t.FrameEnd();
    CHECK(!t.AnyHeld());                                   // nothing kept from it
    CHECK(t.Slot(r, 1, 1.0) == Tracker::DRAW);             // same key, 1 ms later: drawn anew, not copied
    t.Drawn(1.0);
    t.FrameEnd();
    CHECK(t.Slot(r, 1, 2.0) == Tracker::REPLAY);           // with its copy: reused again
    t.FrameEnd();
    // the old order: Invalidate() before Drawn() is undone by Drawn() (why Drawn takes the flag)
    Tracker u;
    u.Setup(640, 320, 64, 32, 30);
    CHECK(u.Slot(r, 1, 0.0) == Tracker::DRAW);
    u.Invalidate();
    u.Drawn(0.0);
    CHECK(u.Valid());
    // key-only windows the same way
    Tracker w;
    w.SetKeyOnly(true);
    w.Setup(640, 320, 64, 32, 1);
    CHECK(w.Slot(r, 7, 0.0) == Tracker::DRAW);
    w.Drawn(0.0, false);
    w.FrameEnd();
    CHECK(w.Slot(r, 7, 1.0) == Tracker::DRAW);
}


// A window (or, mapMode, the map with its timed redraws) reused over things drawn under it (a unit's marker or
// life bar under the mouse beside a big window; units' markers behind the map): gfx.cpp WinSlot / WinDrawn /
// RegionSlot / RegionDrawn / WinProbeBegin..End frame by frame, with the production Tracker, ProbeGate,
// ProbeClassifyTiles (and its blend mask) and ComposeOver. The window's pixels set a value (sometimes 0,
// sometimes exactly the probe colour), let the underlay through, or blend with it (a blended pixel's tile is
// marked by the drawing, as gfx.cpp NoteBlit marks a blended blit). After every frame the simulated GPU
// texture must equal a fresh drawing over the same underlay.
// mutate = 1: compose over any tile (blend mask and classification ignored); 2: plain copy instead of
// composing (the deliberate breaks; the fixed scenarios below show each one's wrong frame).
struct OverSim
{
    enum { TW = 8, TH = 4 };
    int W, H, TX, TY;
    std::vector<uint32_t> cpu, gpu, snap;
    std::vector<uint8_t> now, onGpu, pass, tileOk, blend;
    Tracker tr;
    UiRegion::ProbeGate gate;
    bool comp = false;
    int idle = 0, underRecent = 0;
    long long frame = 0;
    uint64_t lastKey = ~0ull;
    double emaMs = 16.0;
    int mutate = 0;
    bool mapMode = false;
    int forceBlendX = -1, forceBlendY = -1;   // a pixel that always blends (fixed scenarios)
    int forcePassX = -1, forcePassY = -1;     // a pixel that always lets the underlay through
    long over = 0, probed = 0, drawnUnder = 0, draws = 0, probeDraws = 0;
    Tracker::Action lastAct = Tracker::DRAW;
    static const uint32_t kProbe = 0x7F3B5D29u;
    OverSim(int w, int h, bool map = false) : W(w), H(h), mapMode(map)
    {
        TX = (W + TW - 1) / TW;
        TY = (H + TH - 1) / TH;
        cpu.assign(W * H, 0);
        gpu.assign(W * H, 0);
        now.assign(TX * TY, 0);
        onGpu.assign(TX * TY, 0);
        tr.SetKeyOnly(!mapMode);
        tr.Setup(W, H, TW, TH, mapMode ? 30 : 1);
    }
    void Mark(int x, int y, int w, int h)
    {
        int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(W, x + w), y1 = std::min(H, y + h);
        if ( x1 <= x0 || y1 <= y0 )
            return;
        if ( idle <= 1 )
            tr.OnMark(x0, y0, x1 - x0, y1 - y0, [this](int x, int y, int w, int h) { UiRegion::ClearPixels32((uint8_t *)cpu.data(), W * 4, W, H, x, y, w, h); });
        for (int ty = y0 / TH; ty <= (y1 - 1) / TH; ty++)
            for (int tx = x0 / TW; tx <= (x1 - 1) / TW; tx++)
                now[ty * TX + tx] = 1;
    }
    // the window's pixel op at (x, y) for key k: 0 set, 1 let through, 2 blend
    int Op(uint64_t k, int x, int y, bool blends) const
    {
        if ( x == forceBlendX && y == forceBlendY ) return 2;
        if ( x == forcePassX && y == forcePassY ) return 1;
        // unsigned arithmetic: the same bits as before, without signed overflow (x * 73856093 overflows int from x = 30)
        const uint32_t h = (uint32_t)(k * 2654435761u) ^ ((uint32_t)x * 73856093u) ^ ((uint32_t)y * 19349663u);
        if ( blends && (h % 97) == 0 )
            return 2;
        return ((x / 5 + y / 3 + (int)k) % 4 == 0) ? 1 : 0;
    }
    static uint32_t Val(uint64_t k, int x, int y)
    {
        const uint32_t h = (uint32_t)(k * 40503u) + ((uint32_t)x * 977u + (uint32_t)y * 31u);
        if ( h % 53 == 0 ) return 0;        // sets a pixel to 0
        if ( h % 59 == 0 ) return kProbe;   // sets exactly the probe colour
        return h | 1;
    }
    uint32_t Px(uint64_t k, int x, int y, bool blends, uint32_t under) const
    {
        switch ( Op(k, x, y, blends) )
        {
        case 1: return under;
        case 2: return ((under >> 1) & 0x7F7F7F7Fu) + ((Val(k, x, y) >> 1) & 0x7F7F7F7Fu);
        default: return Val(k, x, y);
        }
    }
    // the window's drawing over buf (surface-sized, or a rect buffer with its own origin); markBlend: record the
    // tiles a blended pixel touched (as gfx.cpp NoteBlit does for a blended blit)
    void DrawOn(std::vector<uint32_t> &buf, int bw, int ox, int oy, const Rect &r, uint64_t k, bool blends, bool markBlend = false)
    {
        if ( markBlend )
            blend.assign(TX * TY, 0);
        for (int y = r.y; y < r.y + r.h; y++)
            for (int x = r.x; x < r.x + r.w; x++)
            {
                uint32_t &d = buf[(size_t)(y - oy) * bw + (x - ox)];
                if ( markBlend && Op(k, x, y, blends) == 2 )
                    blend[(y / TH) * TX + x / TW] = 1;
                d = Px(k, x, y, blends, d);
            }
    }
    void Under(int x, int y, int w, int h, uint32_t v)
    {
        Mark(x, y, w, h);
        for (int yy = std::max(0, y); yy < std::min(H, y + h); yy++)
            for (int xx = std::max(0, x); xx < std::min(W, x + w); xx++)
                cpu[yy * W + xx] = (v * 2654435761u + (uint32_t)(yy * 977 + xx * 31)) | 1;
    }
    bool Composable(const Rect &r) const
    {
        if ( !comp || !tr.Valid() || r != tr.R() || pass.size() != (size_t)r.w * r.h )
            return false;
        if ( mutate == 1 )
            return true;
        for (int ty = r.y / TH; ty <= (r.y + r.h - 1) / TH; ty++)
            for (int tx = r.x / TW; tx <= (r.x + r.w - 1) / TW; tx++)
                if ( tr.BeforeTile((size_t)ty * TX + tx) && !tileOk[(size_t)ty * TX + tx] )
                    return false;
        return true;
    }
    // returns 0 reused (1 = over an underlay), 2 drawn, 3 drawn without a slot
    int Window(const Rect &r, uint64_t key, bool blends, double ms)
    {
        if ( idle > 1 )
        {
            idle = 0;
            Mark(r.x, r.y, r.w, r.h);
            DrawOn(cpu, W, 0, 0, r, key, blends);
            draws++;
            return 3;
        }
        idle = 0;
        const bool keyChanged = key != lastKey;
        lastKey = key;
        const Tracker::Action act = mapMode ? tr.SlotOver(r, key, 0, ms, false, [this](const Rect &rr) { return Composable(rr); })
                                            : tr.SlotOver(r, key, ms, [this](const Rect &rr) { return Composable(rr); });
        lastAct = act;
        gate.KeySeen(keyChanged);
        gate.Outcome(act != Tracker::REPLAY, frame);
        const bool timerOnly = mapMode && tr.LastWhy() == 32;
        if ( tr.UnderNow() )
            underRecent = 600;
        if ( act == Tracker::DRAW )
        {
            tr.ForEachHeld([this](int x, int y, int w, int h) { UiRegion::ClearPixels32((uint8_t *)cpu.data(), W * 4, W, H, x, y, w, h); });
            tr.DropHeld();
            comp = false;
            Mark(r.x, r.y, r.w, r.h);
            DrawOn(cpu, W, 0, 0, r, key, blends, true);
            draws++;
            const Rect R = tr.R();
            const bool under = tr.UnderNow();
            if ( under )
                drawnUnder++;
            // gfx.cpp WinDrawn / RegionDrawn: windows are probed while something was under them lately, the map only
            // while something is under it now; both only when the gate allows (gfx.cpp RgMayProbe)
            const double fpp = mapMode ? (1000.0 / 30.0) / std::max(0.5, emaMs) : -1.0;
            const bool probe = (mapMode ? under : underRecent > 0) && gate.MayProbe(timerOnly, frame, fpp);
            if ( under && !probe )
            {
                tr.Drawn(ms, false);
                return 2;
            }
            // the copy is this drawing; with something under it, its tiles with something under them come from the
            // drawing over an empty rect (WinProbeEnd bit 1)
            std::vector<uint32_t> s0((size_t)R.w * R.h, 0), sx((size_t)R.w * R.h, kProbe);
            snap.assign((size_t)R.w * R.h, 0);
            if ( probe && under )
                DrawOn(s0, R.w, R.x, R.y, R, key, blends);
            for (int y = 0; y < R.h; y++)
                for (int x = 0; x < R.w; x++)
                {
                    const size_t t = (size_t)((R.y + y) / TH) * TX + (R.x + x) / TW;
                    snap[(size_t)y * R.w + x] = (under && tr.BeforeTile(t)) ? s0[(size_t)y * R.w + x] : cpu[(R.y + y) * W + R.x + x];
                }
            if ( probe )
            {
                probed++;
                probeDraws += under ? 2 : 1;
                DrawOn(sx, R.w, R.x, R.y, R, key, blends);
                UiRegion::ProbeClassifyTiles(R, snap.data(), (size_t)R.w, sx.data(), (size_t)R.w, kProbe, TW, TH, TX, TY, pass, tileOk,
                    [&](size_t t) {
                        if ( !under )
                            return true;
                        const int tx = (int)(t % TX), ty = (int)(t / TX);
                        for (int dy = -1; dy <= 1; dy++)
                            for (int dx = -1; dx <= 1; dx++)
                                if ( tx + dx >= 0 && ty + dy >= 0 && tx + dx < TX && ty + dy < TY && tr.BeforeTile((size_t)(ty + dy) * TX + tx + dx) )
                                    return true;
                        return false;
                    }, blend.data());
                comp = true;
                gate.CopyInUse(true);
            }
            tr.Drawn(ms, true, under);
            return 2;
        }
        const Rect R = tr.R();
        const bool ov = tr.UnderNow();
        if ( ov )
            over++;
        tr.ForEachCopyBack([this, &R, ov](int x, int y, int w, int h) {
            for (int sx = x; sx < x + w; )
            {
                const int ex = std::min(x + w, (sx / TW + 1) * TW);
                if ( ov && tr.BeforeTile((size_t)(y / TH) * TX + sx / TW) )
                {
                    Mark(sx, y, ex - sx, h);
                    for (int yy = y; yy < y + h; yy++)
                    {
                        const size_t o = (size_t)(yy - R.y) * R.w + (sx - R.x);
                        if ( mutate == 2 )
                            std::copy(&snap[o], &snap[o] + (ex - sx), &cpu[yy * W + sx]);
                        else
                            UiRegion::ComposeOver(&cpu[yy * W + sx], &snap[o], &pass[o], ex - sx);
                    }
                    sx = ex;
                    continue;
                }
                bool any = false;
                for (int yy = y; yy < y + h && !any; yy++)
                    for (int xx = sx; xx < ex && !any; xx++)
                        any = snap[(size_t)(yy - R.y) * R.w + (xx - R.x)] != 0;
                if ( any )
                {
                    Mark(sx, y, ex - sx, h);
                    for (int yy = y; yy < y + h; yy++)
                        for (int xx = sx; xx < ex; xx++)
                            cpu[yy * W + xx] = snap[(size_t)(yy - R.y) * R.w + (xx - R.x)];
                }
                sx = ex;
            }
        });
        return ov ? 1 : 0;
    }
    void EndFrame(double frameMs)
    {
        if ( tr.MustDropBeforeUpload() )
        {
            tr.ForEachHeld([this](int x, int y, int w, int h) { UiRegion::ClearPixels32((uint8_t *)cpu.data(), W * 4, W, H, x, y, w, h); });
            tr.DropHeld();
        }
        for (int t = 0; t < TX * TY; t++)
        {
            if ( !(now[t] || onGpu[t]) || (tr.AnyHeld() && tr.SkipUpload(t)) )
                continue;
            const int x0 = (t % TX) * TW, y0 = (t / TX) * TH;
            for (int y = y0; y < std::min(H, y0 + TH); y++)
                for (int x = x0; x < std::min(W, x0 + TW); x++)
                    gpu[y * W + x] = cpu[y * W + x];
        }
        onGpu = now;
        tr.FrameEnd();
        idle++;
        frame++;
        emaMs = emaMs * 0.9 + std::min(200.0, frameMs) * 0.1;
        if ( underRecent > 0 )
            underRecent--;
        for (int t = 0; t < TX * TY; t++)
            if ( now[t] && !tr.Held(t) )
            {
                UiRegion::ClearPixels32((uint8_t *)cpu.data(), W * 4, W, H, (t % TX) * TW, (t / TX) * TH, TW, TH);
                now[t] = 0;
            }
    }
};

const uint32_t OverSim::kProbe;

// One frame: underlays (before), the window (when open), things after it (tooltips); the reference is a fresh
// drawing of everything. Returns whether the GPU texture equals the reference; *res = Window's result (-1 closed).
struct UnderItem { Rect r; uint32_t v; };
static bool OverStep(OverSim &s, std::vector<uint32_t> &ref, const Rect &r, uint64_t key, bool blends, bool open,
                     const std::vector<UnderItem> &before, const std::vector<UnderItem> &after, double ms, double frameMs, int *res = nullptr)
{
    const int W = s.W, H = s.H;
    std::fill(ref.begin(), ref.end(), 0);
    auto paint = [&](const UnderItem &u) {
        s.Under(u.r.x, u.r.y, u.r.w, u.r.h, u.v);
        for (int yy = std::max(0, u.r.y); yy < std::min(H, u.r.y + u.r.h); yy++)
            for (int xx = std::max(0, u.r.x); xx < std::min(W, u.r.x + u.r.w); xx++)
                ref[yy * W + xx] = (u.v * 2654435761u + (uint32_t)(yy * 977 + xx * 31)) | 1;
    };
    for (const UnderItem &u : before)
        paint(u);
    int rr = -1;
    if ( open )
    {
        rr = s.Window(r, key, blends, ms);
        s.DrawOn(ref, W, 0, 0, r, key, blends);
    }
    for (const UnderItem &u : after)
        paint(u);
    s.EndFrame(frameMs);
    if ( res )
        *res = rr;
    return s.gpu == ref;
}

static int g_overRuns[2] = {0, 0};   // runs (window, map) with at least one reuse composed over an underlay

// Random scenes (no deliberate break): many frames, every frame must match.
static void TestWindowOver(int seed, int frames, bool mapMode = false)
{
    rng = 777u + (uint32_t)seed;
    const int W = 200, H = 120;
    OverSim s(W, H, mapMode);
    std::vector<uint32_t> ref(W * H);
    Rect r(RandIn(0, 60), RandIn(0, 40), RandIn(30, 120), RandIn(20, 70));
    uint64_t key = 1;
    bool open = true, blends = RandIn(0, 2) != 0;
    Rect spot(r.x + r.w - RandIn(4, 20), r.y + RandIn(0, r.h - 6), RandIn(8, 40), RandIn(3, 9));
    bool resting = true;
    long reused = 0, reusedOver = 0, drawn = 0;
    double ms = 0;
    for (int f = 0; f < frames; f++)
    {
        const double dt = mapMode ? (f % 400 < 200 ? 3.0 : 9.0) : RandIn(2, 40) * 0.5;   // the map: fast and slow phases
        ms += dt;
        if ( RandIn(0, 40) == 0 ) key++;
        if ( RandIn(0, 300) == 0 ) open = !open;
        if ( RandIn(0, 250) == 0 ) { r = Rect(RandIn(0, 60), RandIn(0, 40), RandIn(30, 120), RandIn(20, 70)); blends = RandIn(0, 2) != 0; }
        if ( RandIn(0, 120) == 0 ) resting = !resting;
        if ( RandIn(0, 150) == 0 ) spot = Rect(r.x + RandIn(-10, r.w), r.y + RandIn(-4, r.h), RandIn(8, 40), RandIn(3, 9));
        std::vector<UnderItem> before, after;
        if ( resting )
            before.push_back({spot, 5 + (uint32_t)(f / 200)});
        if ( RandIn(0, 9) == 0 )
            before.push_back({Rect(RandIn(0, W - 10), RandIn(0, H - 6), RandIn(4, 60), RandIn(2, 20)), (uint32_t)RandIn(100, 999)});
        if ( RandIn(0, 7) == 0 )
            after.push_back({Rect(RandIn(0, W - 10), RandIn(0, H - 6), RandIn(4, 40), RandIn(2, 10)), (uint32_t)RandIn(1000, 9999)});
        int res = -1;
        const bool same = OverStep(s, ref, r, key, blends, open, before, after, ms, dt, &res);
        (res == 0 ? reused : res == 1 ? reusedOver : drawn)++;
        CHECK(same);
        if ( !same )
        {
            std::printf("window over seed %d%s: frame %d differs\n", seed, mapMode ? " (map)" : "", f);
            return;
        }
    }
    CHECK(reused > 0 && drawn > 0);
    g_overRuns[mapMode] += reusedOver > 0;
}

// Fixed scenes: a window at (16,8) 48x24 on a 96x48 surface, its key held, an underlay that rests under it from
// frame 10 at (40,12) 24x8 (tiles 5..7 x 3..4). Returns the first wrong frame (-1: none).
struct FixedOpts { int mutate = 0; bool blendPixel = false; bool passPixel = false; int underUntil = 1000; bool map = false;
                   int closeAt = -1, reopenAt = -1, keyEveryFrame = 0, openAt = 0; double frameMs = 4.0; std::vector<int> inputAt; };
static int FixedScene(const FixedOpts &o, int frames, OverSim **keep = nullptr, std::vector<int> *drawFrames = nullptr)
{
    static OverSim *last = nullptr;
    delete last;
    OverSim *s = new OverSim(96, 48, o.map);
    last = s;
    s->mutate = o.mutate;
    if ( o.blendPixel ) { s->forceBlendX = 44; s->forceBlendY = 14; }
    if ( o.passPixel ) { s->forcePassX = 45; s->forcePassY = 13; }
    std::vector<uint32_t> ref(96 * 48);
    const Rect r(16, 8, 48, 24);
    uint64_t key = 7;
    double ms = 0;
    int wrong = -1;
    for (int f = 0; f < frames; f++)
    {
        ms += o.frameMs;
        if ( o.keyEveryFrame ) key++;
        for (int a : o.inputAt) if ( a == f ) key += 1000;   // a steered change (mouse cell, order, view): in the key
        const bool open = f >= o.openAt && !(o.closeAt >= 0 && f >= o.closeAt && (o.reopenAt < 0 || f < o.reopenAt));
        std::vector<UnderItem> before;
        if ( f >= 10 && f < o.underUntil )
            before.push_back({Rect(40, 12, 24, 8), 3});
        if ( o.openAt > 0 )
            before.push_back({Rect(40, 12, 24, 8), 3});   // (the first-draw scene: under it from the start)
        int res = -1;
        const bool same = OverStep(*s, ref, r, key, false, open, before, {}, ms, o.frameMs, &res);
        if ( drawFrames && open && res != 0 && res != 1 )
            drawFrames->push_back(f);
        if ( !same && wrong < 0 )
            wrong = f;
    }
    if ( keep )
        *keep = s;
    return wrong;
}

// The SDL alpha blend two probe colours cannot see (black at alpha 253, both SDL formats the renderer uses):
// over 0 and over the probe word it gives the same word, so classification alone calls the tile composable,
// while a fresh drawing over opaque white gives 0xff020202. The drawing's blend mask (NoteBlit) keeps it out.
// ProbeGate pay-off by frame time: a window over a moving underlay whose key changes every 20 frames. Each cycle:
// the key-change frame draws it, the next frame draws it again with probes (when the gate allows), the copy is then
// reused until the next key change. Frame times as measured on a GPU-bound machine (reusing saves no frame time,
// the probe frame takes two), a CPU-bound one (reusing saves most of the frame) and a 30 fps cap (all frames equal).
static int GateCycles(double msDrawn, double msReused, double msProbed, int cycles)
{
    UiRegion::ProbeGate g;
    int probes = 0;
    long long frame = 0;
    for (int c = 0; c < cycles; c++)
    {
        bool copy = false;
        for (int f = 0; f < 20; f++, frame++)
        {
            g.KeySeen(f == 0);
            const bool drawn = f == 0 || !copy;
            g.Outcome(drawn, frame);
            int kind = drawn ? UiRegion::ProbeGate::FRAME_DRAWN : UiRegion::ProbeGate::FRAME_REUSED;
            if ( drawn && f > 0 && g.MayProbe(false, frame, -1.0) )
            {
                probes++;
                g.CopyInUse(true);
                copy = true;
                kind = UiRegion::ProbeGate::FRAME_PROBED;
            }
            else if ( f == 0 )
                copy = false;
            g.FrameTime(kind, kind == UiRegion::ProbeGate::FRAME_DRAWN ? msDrawn : kind == UiRegion::ProbeGate::FRAME_REUSED ? msReused : msProbed);
        }
    }
    return probes;
}

static void TestProbeGatePayoff()
{
    const int gpu = GateCycles(8.2, 8.0, 17.0, 200), cpu = GateCycles(6.4, 2.7, 13.0, 200), cap = GateCycles(33.3, 33.3, 33.3, 200);
    CHECK(gpu <= 7);     // probes stop: two at the start, then one after each back-off (120, 240, 480, 960, 1920 frames)
    CHECK(cpu >= 190);   // probes pay: every cycle once the gap estimate allows
    CHECK(cap <= 7);
    UiRegion::ProbeGate g;
    CHECK(g.Paid(0));    // no frame times yet: as before (the reuse count alone)
    std::printf("ui_region: probe pay-off by frame time over 200 cycles of 20 frames: GPU-bound %d probe frames, CPU-bound %d, capped %d\n", gpu, cpu, cap);
}

static void TestSdlAlphaCounterexample()
{
    // SDL_BLENDMODE_BLEND, ARGB8888 and ABGR8888 (black and grey are the same word in both): measured with
    // SDL 2 on the renderer's formats; dst = src*a + dst*(255-a) rounded per channel, alpha a + dstA*(255-a)
    const uint32_t overZero = 0xfd000000u, overProbe = 0xfd000000u, overWhiteFresh = 0xff020202u;
    const uint32_t probe = OverSim::kProbe;
    const Rect r(0, 0, 8, 4);   // one tile
    std::vector<uint32_t> s0(32, 0x11111111u), sx(32, 0x11111111u);
    s0[9] = overZero; sx[9] = overProbe;   // the blended pixel
    std::vector<uint8_t> pass, ok;
    UiRegion::ProbeClassifyTiles(r, s0.data(), 8, sx.data(), 8, probe, 8, 4, 1, 1, pass, ok, [](size_t) { return true; });
    CHECK(ok[0] == 1);   // the hazard: the probe colours alone miss this blend
    std::vector<uint32_t> composed(32, 0xffffffffu);
    UiRegion::ComposeOver(composed.data(), s0.data(), pass.data(), 32);
    CHECK(composed[9] == overZero && composed[9] != overWhiteFresh);   // composing would show the wrong pixel
    const uint8_t blended[1] = {1};    // the drawing's blend mask marks the tile (gfx.cpp NoteBlit: a BLEND blit)
    UiRegion::ProbeClassifyTiles(r, s0.data(), 8, sx.data(), 8, probe, 8, 4, 1, 1, pass, ok, [](size_t) { return true; }, blended);
    CHECK(ok[0] == 0);   // never composed: the engine draws it fresh (0xff020202 over white)
}

static void TestFixedScenes()
{
    // 1. a blended pixel under the resting underlay: composed (mutate 1) shows the wrong pixel at frame 11, the
    //    fix draws that tile fresh
    {
        FixedOpts o; o.blendPixel = true;
        CHECK(FixedScene(o, 40) == -1);
        o.mutate = 1;
        const int w = FixedScene(o, 40);
        CHECK(w == 11);
        std::printf("ui_region: fixed scene 1 (blended pixel under the underlay): fix correct; composed anyway: wrong at frame %d\n", w);
    }
    // 2. a let-through pixel under the underlay: copying instead of composing (mutate 2) is wrong at frame 11
    {
        FixedOpts o; o.passPixel = true;
        OverSim *s = nullptr;
        CHECK(FixedScene(o, 40, &s) == -1);
        CHECK(s->over > 0 && s->probed > 0);   // it really was composed over the underlay
        o.mutate = 2;
        const int w = FixedScene(o, 40);
        CHECK(w == 11);
        std::printf("ui_region: fixed scene 2 (let-through pixel): fix correct; copied instead: wrong at frame %d\n", w);
    }
    // 3. the underlay goes (frame 20): a tile composed over it must not be kept with the old underlay
    {
        FixedOpts o; o.passPixel = true; o.underUntil = 20;
        CHECK(FixedScene(o, 40) == -1);
    }
    // 4. the map, its key changing every frame (following / panning), an underlay always under it: correct, never a
    //    probe, one drawing a frame (as 0.8.6 drew it)
    {
        FixedOpts o; o.map = true; o.keyEveryFrame = 1; o.passPixel = true;
        OverSim *s = nullptr;
        CHECK(FixedScene(o, 120, &s) == -1);
        CHECK(s->probeDraws == 0 && s->draws == 120);
        std::printf("ui_region: fixed scene 4 (map key changing every frame over an underlay): %ld drawings in 120 frames, %ld probe drawings\n",
                    s->draws, s->probeDraws);
    }
    // 5. first drawing with the underlay already there (opens at frame 5), closed while composed (frame 30),
    //    reopened (frame 45)
    {
        FixedOpts o; o.passPixel = true; o.openAt = 5; o.closeAt = 30; o.reopenAt = 45;
        CHECK(FixedScene(o, 80) == -1);
    }
    // 6. the map at 8 ms a frame (fewer than 6 frames a 30 Hz period) with an underlay always under it: no probes,
    //    drawn every frame (as 0.8.6: 120 of 120); at 3 ms a frame (11 frames a period) it is reused over the
    //    underlay, and every steered change (frames 40, 77, 101: mouse cell, order, view; part of the key) is
    //    drawn in that same frame
    {
        FixedOpts o; o.map = true; o.passPixel = true; o.frameMs = 8.0;
        OverSim *s = nullptr;
        std::vector<int> d8f;
        CHECK(FixedScene(o, 130, &s, &d8f) == -1);
        const long p8 = s->probeDraws;
        const long d8 = (long)std::count_if(d8f.begin(), d8f.end(), [](int f) { return f >= 10; });
        CHECK(p8 == 0 && d8 == 120);   // every frame from the underlay's arrival (frame 10) on
        o.frameMs = 3.0; o.inputAt = {40, 77, 101};
        std::vector<int> drawFrames;
        CHECK(FixedScene(o, 130, &s, &drawFrames) == -1);
        for (int a : o.inputAt)
            CHECK(std::find(drawFrames.begin(), drawFrames.end(), a) != drawFrames.end());
        CHECK(s->over > 0 && s->draws + s->probeDraws < 130);
        std::printf("ui_region: fixed scene 6 (map over an underlay): 8 ms frames %ld drawings + %ld probe drawings in the 120 frames with the underlay; 3 ms frames %ld + %ld, reused over it %ld times, steered changes drawn at once\n",
                    d8, p8, s->draws, s->probeDraws, s->over);
    }
}

// ProbeClassify on known pixels.
static void TestProbeClassify()
{
    const uint32_t P = 0x11223344u;
    // 16 x 4 rect at x 4 (tiles of 8 x 4: the rect touches tiles 0, 1, 2 of row 0)
    Rect r(4, 0, 16, 4);
    std::vector<uint32_t> s0(64, 7), sx(64, 7);
    s0[1] = 0; sx[1] = P;            // let through (tile 0)
    s0[5] = 0; sx[5] = 0;            // sets 0 (tile 1)
    s0[6] = P; sx[6] = P;            // sets exactly the probe colour (tile 1)
    s0[14] = 3; sx[14] = 9;          // blends (tile 2)
    std::vector<uint8_t> pass, ok;
    UiRegion::ProbeClassify(r, s0.data(), sx.data(), P, 8, 4, 4, 2, pass, ok);
    CHECK(pass[1] == 1 && pass[5] == 0 && pass[6] == 0 && pass[14] == 0 && pass[0] == 0);
    CHECK(ok[0] == 1 && ok[1] == 1 && ok[2] == 0 && ok[3] == 0 && ok[4] == 0);
    std::vector<uint32_t> dst = {50, 51, 52};
    const uint32_t src[3] = {1, 2, 3};
    const uint8_t ps[3] = {0, 1, 0};
    UiRegion::ComposeOver(dst.data(), src, ps, 3);
    CHECK(dst[0] == 1 && dst[1] == 51 && dst[2] == 3);
}

int main()
{
    TestMaskRects();
    TestInnerTiles();
    TestDueRules();
    TestCadence();
    for (int i = 0; i < 40; i++)
        TestSimulation(i, 3000);
    TestKeyOnly();
    TestCopyFailed();
    for (int i = 0; i < 20; i++)
        TestSimulation(100 + i, 2000, 3 + i % 5);   // copies failing now and then
    for (int i = 0; i < 60; i++)
        TestWindows(i, 1500);
    // the two faults found in review, put back: each must show a wrong frame in these runs
    {
        int caughtClear = 0, caughtKeep = 0;
        for (int i = 0; i < 30; i++)
        {
            caughtClear += !TestWindows(i, 1500, true, false);
            caughtKeep += !TestWindows(i, 1500, false, true);
        }
        CHECK(caughtClear > 0);
        CHECK(caughtKeep > 0);
        std::printf("ui_region: clipped clear put back: wrong frames in %d of 30 runs; failed drawing kept: in %d of 30\n",
                    caughtClear, caughtKeep);
    }
    TestProbeClassify();
    TestSdlAlphaCounterexample();
    TestProbeGatePayoff();
    TestFixedScenes();
    for (int i = 0; i < 40; i++)
        TestWindowOver(i, 1500);
    for (int i = 0; i < 20; i++)
        TestWindowOver(100 + i, 1500, true);   // the map: timed redraws
    CHECK(g_overRuns[0] >= 25 && g_overRuns[1] >= 10);
    std::printf("ui_region: reused over an underlay in %d of 40 window runs and %d of 20 map runs\n", g_overRuns[0], g_overRuns[1]);
    std::printf("ui_region: %ld checks, %ld failed\n", checks, failures);
    return failures ? 1 : 0;
}
