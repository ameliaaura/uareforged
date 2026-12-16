// Machine guns and scenery (src/mg_sight.h): the entry distance on a collision sphere from the shot line, the
// decision from the two scenery traces, the nearest entry of a station with several spheres, and the tile walk that
// must not skip a tile at a diagonal corner. No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/mg_sight_test.cpp -o mg_sight_test
#include "mg_sight.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <utility>
#include <vector>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

static bool Near(double a, double b, double e = 0.05) { return std::fabs(a - b) <= e; }

int main()
{
    using namespace MgSight;

    // the example: a sphere 300 down the line, radius 80, 75 off the line: entered at 300 - sqrt(80^2 - 75^2) = 272.2
    const float e = EntryDistance(300.0f, 75.0f, 80.0f);
    Check(Near(e, 272.16), "300 / 80 / 75: entry about 272");
    Check(Blocks(true, 250.0f, false, 0.0f, e), "a wall at 250 covers it (centre minus radius, 220, did not)");
    Check(!Blocks(true, 280.0f, false, 0.0f, e), "a wall at 280 is behind the entry: not covered");
    Check(Near(EntryDistance(300.0f, 0.0f, 80.0f), 220.0), "a centre shot: centre minus radius");
    Check(Near(EntryDistance(300.0f, 80.0f, 80.0f), 300.0), "grazing: the closest approach");
    Check(Near(EntryDistance(300.0f, 95.0f, 80.0f), 300.0), "beside the sphere (gun width): the closest approach");
    Check(EntryDistance(40.0f, 0.0f, 80.0f) == 0.0f, "a sphere over the muzzle: 0");

    // tolerance: only float rounding
    Check(!Blocks(true, e - 0.5f, false, 0.0f, e), "half a unit before the entry: rounding, not cover");
    Check(Blocks(true, e - 1.5f, false, 0.0f, e), "a unit and a half before the entry: cover");
    Check(!Blocks(true, 0.0f, true, 0.0f, 0.5f), "a unit at the muzzle: never covered");

    // the way back: a shooter inside a building, or against a wall (the forward trace sees nothing)
    Check(Blocks(false, 0.0f, true, 120.0f, 400.0f), "seen only from the target side: covered");
    Check(!Blocks(false, 0.0f, false, 0.0f, 400.0f), "nothing either way: open");

    // a station with several spheres, a wall at 250 on the shot line: exposed when the nearest entry is before it
    {
        struct S { float along, lateral, radius; };
        auto nearest = [](const std::vector<S> &v) {
            float m = 1e30f;
            for (const S &s : v) m = std::min(m, EntryDistance(s.along, s.lateral, s.radius));
            return m;
        };
        const std::vector<S> oneExposed = { {500.0f, 20.0f, 100.0f}, {200.0f, 30.0f, 60.0f}, {420.0f, 10.0f, 50.0f} };
        Check(!Blocks(true, 250.0f, false, 0.0f, nearest(oneExposed)), "one part in front of the wall: hit");
        const std::vector<S> allBehind = { {500.0f, 20.0f, 100.0f}, {420.0f, 10.0f, 50.0f} };
        Check(Blocks(true, 250.0f, false, 0.0f, nearest(allBehind)), "every part behind the wall: covered");
    }

    // the tile walk
    {
        std::vector< std::pair<int, int> > t;
        auto rec = [&](int x, int y) { t.push_back(std::make_pair(x, y)); };
        // exactly through a tile corner: tile edges are at 150 + 300k; from (0,0) to (600,-600) the line passes the corner
        // (150,-150) and (450,-450)
        ForEachTile(0.0, 0.0, 600.0, -600.0, rec);
        std::set< std::pair<int, int> > s(t.begin(), t.end());
        Check(s.count(std::make_pair(0, 0)) && s.count(std::make_pair(1, 1)) && s.count(std::make_pair(2, 2)), "the diagonal tiles");
        Check(s.count(std::make_pair(1, 0)) && s.count(std::make_pair(0, 1)), "both side tiles at the first corner");
        Check(s.count(std::make_pair(2, 1)) && s.count(std::make_pair(1, 2)), "both side tiles at the second corner");
        // near a corner (not exactly): the tile the line really crosses is visited
        t.clear();
        ForEachTile(0.0, 0.0, 600.0, -590.0, rec);
        std::set< std::pair<int, int> > s2(t.begin(), t.end());
        Check(s2.count(std::make_pair(1, 0)) == 1, "just below the corner: the right-hand tile is crossed and visited");
        // the old 75-unit sampling can step from tile (0,0) straight to (1,1) here: the walk visits each step's tile
        bool fourNeighbour = true;
        for (size_t i = 1; i < t.size(); i++)
            fourNeighbour = fourNeighbour && (std::abs(t[i].first - t[i-1].first) + std::abs(t[i].second - t[i-1].second) == 1);
        Check(fourNeighbour, "off a corner every step goes to a side neighbour (no tile skipped)");
        t.clear();
        ForEachTile(10.0, -10.0, 1300.0, -10.0, rec);
        Check(t.size() == 5 && t.front() == std::make_pair(0, 0) && t.back() == std::make_pair(4, 0), "a straight run: 5 tiles in order");
        t.clear();
        ForEachTile(-100.0, 0.0, -500.0, 0.0, rec);
        Check(t.size() == 3 && t.front() == std::make_pair(0, 0) && t[1] == std::make_pair(-1, 0) && t.back() == std::make_pair(-2, 0), "negative x: floor, not truncation (-100 is tile 0, -500 tile -2)");
        t.clear();
        ForEachTile(20.0, -20.0, 30.0, -25.0, rec);
        Check(t.size() == 1, "inside one tile");
    }

    printf("mg_sight: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
