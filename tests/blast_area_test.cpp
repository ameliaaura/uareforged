// The rock sled's blast on units (src/blast_area.h): every sector within its reach in all directions, each once,
// and a true distance cut-off. No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/blast_area_test.cpp -o blast_area_test
#include "blast_area.h"

#include <cstdio>
#include <set>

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

int main()
{
    const double S = 1200.0; // a sector's side

    // the rock sled's own blast (1 500 000): radius 428.57 * ln(150) = 2147 -> two sectors out
    const double sled = -428.5714285714286 * std::log(10000.0 / 1500000.0);
    Check(sled > 2140.0 && sled < 2150.0, "the sled's radius is about 2147");
    Check(BlastArea::SectorReach(sled, S) == 2, "the sled reaches two sectors out");

    Check(BlastArea::SectorReach(1.0, S) == 1, "a tiny blast still looks at the neighbours (it can sit on a sector edge)");
    Check(BlastArea::SectorReach(1200.0, S) == 1, "exactly one sector");
    Check(BlastArea::SectorReach(1200.5, S) == 2, "just over one sector");
    Check(BlastArea::SectorReach(0.0, S) == 0, "no radius: only its own sector");
    Check(BlastArea::SectorReach(-5.0, S) == 0, "a negative radius: only its own sector");

    // the enumeration: all directions, each sector once
    const auto offs = BlastArea::Offsets(2);
    std::set< std::pair<int, int> > seen(offs.begin(), offs.end());
    Check(offs.size() == 25 && seen.size() == 25, "reach 2: 25 sectors, none twice");
    Check(seen.count(std::make_pair(0, 0)) == 1, "its own sector");
    Check(seen.count(std::make_pair(-1, 0)) == 1, "left");
    Check(seen.count(std::make_pair(1, 0)) == 1, "right");
    Check(seen.count(std::make_pair(0, -1)) == 1, "one way along the other axis");
    Check(seen.count(std::make_pair(0, 1)) == 1, "the other way");
    Check(seen.count(std::make_pair(-2, -2)) == 1, "the far diagonal behind and to the left");
    Check(seen.count(std::make_pair(2, -2)) == 1 && seen.count(std::make_pair(-2, 2)) == 1, "the other diagonals");
    Check(seen.count(std::make_pair(3, 0)) == 0 && seen.count(std::make_pair(0, -3)) == 0, "nothing past the reach");
    Check(BlastArea::Offsets(0).size() == 1, "reach 0: its own sector only");

    // the true distance cut-off
    Check(BlastArea::InRange(0.0, sled), "on the spot");
    Check(BlastArea::InRange(sled, sled), "exactly at the radius");
    Check(!BlastArea::InRange(sled + 0.01, sled), "just past the radius");
    Check(!BlastArea::InRange(2.0 * S * 1.4142, sled), "a far corner of the reach");

    printf("blast_area: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
