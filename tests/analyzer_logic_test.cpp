// Situation analyzer decisions (src/world/analyzer_logic.h): the strongest own power station
// is the real map entry with the highest power among the owned ones, and "conquer and
// stabilize land" is advised while the player owns less than 75 % of what they see.
// No game data:
//   c++ -std=c++14 -Wall -Isrc tests/analyzer_logic_test.cpp -o /tmp/alt && /tmp/alt
#include "world/analyzer_logic.h"

#include <cstdint>
#include <cstdio>
#include <map>

using namespace World::AnalyzerLogic;

static int checks = 0, failures = 0;

#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

struct Cell { int owner; };
struct Station { Cell *pCell; int32_t EffectivePower; };

// The 1998 ratio as it was in the code before the fix (seen / owned), for comparison
static bool OldFewOwnSectors(int32_t owned, int32_t seen)
{
    if (owned <= 0)
        return true;
    return ((float)seen) / ((float)owned) < 0.75;
}

int main()
{
    Cell mine{1}, theirs{2};

    // strongest own station: picks the owned one with the most power, not the last entry
    {
        std::map<int32_t, Station> m;
        m[10] = {&mine, 300};
        m[20] = {&mine, 900};   // strongest own
        m[30] = {&mine, 500};
        m[40] = {&theirs, 5000}; // stronger, but not ours, and the last entry of the map
        auto own = [](const Station &s) { return s.pCell->owner == 1; };
        const Station *best = StrongestOwnStation(m, own);
        CHECK(best == &m.at(20));          // points at the real entry, not a copy
        CHECK(best && best->EffectivePower == 900);
        CHECK(best != &m.at(40));

        m[20].EffectivePower = 100;        // the pointer stays valid and the choice moves
        CHECK(StrongestOwnStation(m, own) == &m.at(30));
    }
    // ties: the first (lowest key) wins; stations without a sector are skipped; none owned = null
    {
        std::map<int32_t, Station> m;
        m[1] = {nullptr, 9999};
        m[2] = {&mine, 400};
        m[3] = {&mine, 400};
        auto own = [](const Station &s) { return s.pCell->owner == 1; };
        CHECK(StrongestOwnStation(m, own) == &m.at(2));
        auto nobody = [](const Station &s) { return s.pCell->owner == 7; };
        CHECK(StrongestOwnStation(m, nobody) == nullptr);
        std::map<int32_t, Station> empty;
        CHECK(StrongestOwnStation(empty, own) == nullptr);
    }
    // few own sectors: owned compared with seen
    {
        CHECK(FewOwnSectors(0, 50));      // owns nothing
        CHECK(FewOwnSectors(5, 0));       // no division by zero
        CHECK(FewOwnSectors(0, 0));
        CHECK(FewOwnSectors(10, 64));     // start of a mission: a few own sectors in a big seen area
        CHECK(FewOwnSectors(47, 64));     // 73 %
        CHECK(!FewOwnSectors(48, 64));    // exactly 75 %: no longer few
        CHECK(!FewOwnSectors(60, 64));
        CHECK(!FewOwnSectors(64, 64));
    }
    // the old ratio could never advise it while the owned sectors are among the seen ones
    {
        int combos = 0, oldTrue = 0, newTrue = 0;
        for (int32_t owned = 1; owned <= 200; owned++)
            for (int32_t seen = owned; seen <= 400; seen++)
            {
                combos++;
                if (OldFewOwnSectors(owned, seen)) oldTrue++;
                if (FewOwnSectors(owned, seen)) newTrue++;
                if (FewOwnSectors(owned, seen) != (owned * 4 < seen * 3)) { failures++; }
            }
        checks++;
        CHECK(oldTrue == 0);
        CHECK(newTrue > 0);
        std::printf("ratio sweep: %d states, old rule true in %d, new rule true in %d\n", combos, oldTrue, newTrue);
    }

    std::printf("analyzer_logic_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
