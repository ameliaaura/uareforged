// Render scale (src/render_scale.h): the level -> percentage table, the world target's size (rounded to the
// nearest pixel, then down to an even number, at least 320 x 180, never above the frame), "no target" at 100 %
// and for frames too small to scale, and the Aspect box mapped into the target. Expected values are written out
// here, never taken from the code under test. No SDL, no GL:
//   c++ -std=c++14 -Wall -Isrc tests/render_scale_test.cpp -o render_scale_test && ./render_scale_test
#include "render_scale.h"

#include <cstdio>
#include <string>

using namespace RenderScale;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, std::string(what).c_str(), #cond); failures++; } } while (0)

static void Expect(int w, int h, int level, int ew, int eh)
{
    const Size s = WorldSize(Size(w, h), level);
    char b[96];
    std::snprintf(b, sizeof(b), "%dx%d level %d -> %dx%d (want %dx%d)", w, h, level, s.w, s.h, ew, eh);
    CHECK(s.w == ew && s.h == eh, b);
}

int main()
{
    // the table: 100 85 75 67 50, ends clamped
    CHECK(Percent(0) == 100 && Percent(1) == 85 && Percent(2) == 75 && Percent(3) == 67 && Percent(4) == 50, "table");
    CHECK(Percent(-1) == 100 && Percent(5) == 50 && Percent(99) == 50, "clamped levels");
    CHECK(LEVEL_FULL == 0 && LEVEL_MAX == 4, "level range");

    // 100 %: the frame itself (= no target), whatever the size
    Expect(1920, 1080, 0, 1920, 1080);
    Expect(3840, 2160, 0, 3840, 2160);
    Expect(641, 479, 0, 641, 479);
    Expect(0, 0, 3, 0, 0);

    // 1080p
    Expect(1920, 1080, 1, 1632, 918);   // 1632 x 918
    Expect(1920, 1080, 2, 1440, 810);   // 810 is even
    Expect(1920, 1080, 3, 1286, 724);   // 1286.4 -> 1286, 723.6 -> 724
    Expect(1920, 1080, 4, 960, 540);
    // 4K
    Expect(3840, 2160, 2, 2880, 1620);
    Expect(3840, 2160, 3, 2572, 1446);  // 2572.8 -> 2573 -> 2572, 1447.2 -> 1447 -> 1446
    // odd results go down to even
    Expect(1366, 768, 2, 1024, 576);    // 1024.5 -> 1025 -> 1024
    Expect(1366, 768, 3, 914, 514);     // 915.22 -> 915 -> 914, 514.56 -> 515 -> 514
    Expect(2560, 1440, 1, 2176, 1224);
    Expect(3456, 2234, 4, 1728, 1116);  // 1117 -> 1116
    // the minimum: 320 x 180, never above the frame
    Expect(640, 480, 4, 320, 240);
    Expect(640, 360, 4, 320, 180);
    Expect(600, 300, 4, 320, 180);      // 300 -> 150 -> at least 180
    Expect(400, 200, 4, 320, 180);
    Expect(320, 200, 4, 320, 180);      // the width cannot go lower: the frame's own
    Expect(300, 170, 4, 300, 170);      // smaller than the minimum: the frame itself (= no target)
    // every scaled size is even and inside the frame
    bool allEven = true, inside = true;
    for (int w = 320; w <= 4096; w += 37)
        for (int h = 180; h <= 2304; h += 41)
            for (int lv = 1; lv <= LEVEL_MAX; lv++)
            {
                const Size s = WorldSize(Size(w, h), lv);
                if ( s.w > w || s.h > h || s.w < (w < kMinW ? w : kMinW) || s.h < (h < kMinH ? h : kMinH) )
                    inside = false;
                if ( (s.w != w && (s.w & 1)) || (s.h != h && (s.h & 1)) )
                    allEven = false;
            }
    CHECK(allEven, "scaled sides are even");
    CHECK(inside, "scaled sizes inside [min, frame]");

    // the Aspect box (GL: from the bottom-left) into the target
    int x, y, w, h;
    ScaleRect(Size(1920, 1080), Size(960, 540), 240, 0, 1440, 1080, &x, &y, &w, &h);   // KEEP 4:3 at 50 %
    CHECK(x == 120 && y == 0 && w == 720 && h == 540, "4:3 box at 50 %");
    ScaleRect(Size(1920, 1080), Size(1920, 1080), 240, 0, 1440, 1080, &x, &y, &w, &h);
    CHECK(x == 240 && y == 0 && w == 1440 && h == 1080, "same size: unchanged");
    ScaleRect(Size(1920, 1080), Size(1440, 810), 0, 0, 1920, 1080, &x, &y, &w, &h);
    CHECK(x == 0 && y == 0 && w == 1440 && h == 810, "whole frame -> whole target");
    ScaleRect(Size(1366, 768), Size(914, 514), 171, 0, 1024, 768, &x, &y, &w, &h);       // 4:3 box at 67 %
    CHECK(x == 114 && y == 0 && w == 686 && h == 514, "edges rounded (114.4 -> 114, 799.6 -> 800)");

    std::printf("render_scale_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
