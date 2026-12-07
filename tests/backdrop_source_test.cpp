// The menus' side fill: which picture it may read (src/backdrop.h Backdrop::Source). The picture is owned by the
// screen that loaded it; a briefing or debriefing that ends frees its map in the middle of a frame, and the fill
// must never read it after that. No engine:
//   c++ -std=c++14 -Wall -Isrc tests/backdrop_source_test.cpp -o /tmp/bst && /tmp/bst
#include "backdrop.h"

#include <cstdio>

static long checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { if ( ++failures <= 30 ) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

struct Pic { int id; };
typedef Backdrop::Source<Pic> Src;

int main()
{
    Pic map = {1}, menu = {2}, other = {3};

    // nothing noted: inactive
    {
        Src s;
        s.BeginFrame();
        CHECK(!s.Active(0));
        CHECK(s.Picture() == nullptr);
        s.Note(nullptr, 10);
        CHECK(!s.Active(10));
    }

    // the first full-screen picture of a frame wins; it stays in use for the hold, then not
    {
        Src s;
        s.BeginFrame();
        s.Note(&map, 1000);
        s.Note(&menu, 1001);
        CHECK(s.Picture() == &map);
        CHECK(s.Active(1001));
        s.BeginFrame();                       // a frame that kept the tiles: nothing noted
        CHECK(s.Active(1000 + Src::kHoldMs));
        CHECK(s.Picture() == &map);
        CHECK(!s.Active(1001 + Src::kHoldMs));
        s.Note(&menu, 1500);                  // the next frame's picture replaces it
        CHECK(s.Picture() == &menu);
        CHECK(s.Active(1500 + Src::kHoldMs));
    }

    // the 0.8.8 failure: the briefing's map was noted last frame; this frame the briefing ends and frees it before
    // the fill is drawn. The fill may still be shown (from its own texture) but the picture is never handed out.
    {
        Src s;
        s.BeginFrame();
        s.Note(&map, 5000);
        s.BeginFrame();
        CHECK(s.Forget(&map));
        CHECK(s.Picture() == nullptr);
        CHECK(s.Active(5016));                // within the hold: the built fill, as before the picture was freed
        CHECK(!s.Active(5001 + Src::kHoldMs));
        CHECK(!s.Forget(&map));               // a second free of the same address is not the picture in use
        s.BeginFrame();
        s.Note(&menu, 5100);                  // the next screen's picture
        CHECK(s.Picture() == &menu);
        CHECK(s.Active(5100 + Src::kHoldMs));
    }

    // freeing another picture leaves the one in use alone
    {
        Src s;
        s.BeginFrame();
        s.Note(&menu, 100);
        CHECK(!s.Forget(&other));
        CHECK(!s.Forget(nullptr));
        CHECK(s.Picture() == &menu);
        CHECK(s.Active(100));
    }

    // the picture noted this frame is freed later in the same frame: never handed out, the frame stays active
    {
        Src s;
        s.BeginFrame();
        s.Note(&map, 200);
        CHECK(s.Forget(&map));
        CHECK(s.Picture() == nullptr);
        CHECK(s.Active(200 + 5 * Src::kHoldMs));  // this frame (frame set): the built fill
        s.BeginFrame();
        CHECK(!s.Active(201 + Src::kHoldMs));
    }

    // a picture freed after its hold ended: inactive, nothing to read
    {
        Src s;
        s.BeginFrame();
        s.Note(&map, 0);
        s.BeginFrame();
        CHECK(!s.Active(Src::kHoldMs + 1));
        CHECK(s.Forget(&map));
        CHECK(!s.Active(Src::kHoldMs + 2));
        CHECK(s.Picture() == nullptr);
    }

    // the tick counter wraps (49.7 days): the hold is measured as unsigned difference, as in the engine
    {
        Src s;
        s.BeginFrame();
        s.Note(&menu, 0xFFFFFF00u);
        s.BeginFrame();
        CHECK(s.Active(0x00000010u));
        CHECK(!s.Active(0xFFFFFF00u + Src::kHoldMs + 1));
    }

    std::printf("backdrop_source_test: %ld checks, %ld failures\n", checks, failures);
    return failures ? 1 : 0;
}
