// Friend or foe (src/relations.h). No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/relations_test.cpp src/relations.cpp -o relations_test
//   ./relations_test src
// Part 1: the rule. With no alliance it must be exactly "same owner" (the 1998 rule) for every pair of
// values, in range or not; an alliance is both ways, never with owner 0, and Reset() undoes it.
// Part 2 (needs the source folder): the simulation and interface files may compare owners directly only at
// the places classified as ownership (my squads, my energy, the machine that owns a unit). A new direct
// comparison in one of these files fails here until it is routed through Relations or added to the table
// below as ownership, with its reason in the alliance evidence.
#include "relations.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <regex>
#include <string>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        if ( g_failed < 30 )
            printf("FAIL: %s\n", what);
    }
}

static void DefaultIsSameOwner(const char *when)
{
    char buf[160];
    for ( int a = -3; a < 12; a++ )
        for ( int b = -3; b < 12; b++ )
        {
            snprintf(buf, sizeof(buf), "%s: Friendly(%d,%d) == (a == b)", when, a, b);
            Check(Relations::Friendly(a, b) == (a == b), buf);
            snprintf(buf, sizeof(buf), "%s: Allied(%d,%d) false", when, a, b);
            Check(!Relations::Allied(a, b), buf);
            snprintf(buf, sizeof(buf), "%s: Stance(%d,%d) is +1 / -1", when, a, b);
            Check(Relations::Stance(a, b) == (a == b ? 1 : -1), buf);
        }
    for ( int o = 0; o < 8; o++ )
    {
        snprintf(buf, sizeof(buf), "%s: SightMask(%d) is the own view bit", when, o);
        Check(Relations::SightMask(o) == (1 << o), buf);
    }
    Check(!Relations::AnyAlliance(), "no alliance by default");
    Check(!Relations::Any(), "cached flag: no alliance by default");
}

// direct owner comparisons left in a file (the same pattern the site review used)
static int CountDirect(const std::string &path, bool *found)
{
    std::ifstream f(path);
    *found = f.good();
    static const std::regex re("_owner\\s*(==|!=)|(==|!=)\\s*[a-zA-Z_>.\\-()]*_owner\\b|owner\\s*(==|!=)|GetOwner\\(\\)\\s*(==|!=)");
    int n = 0;
    std::string line;
    while ( std::getline(f, line) )
    {
        const size_t c = line.find("//");   // comments do not count
        if ( c != std::string::npos )
            line.erase(c);
        if ( std::regex_search(line, re) )
            n++;
    }
    return n;
}

int main(int argc, char **argv)
{
    DefaultIsSameOwner("start");

    Check(!Relations::SetAllied(0, 1), "owner 0 (neutral) cannot be allied");
    Check(!Relations::SetAllied(1, 1), "an owner is not its own ally");
    Check(!Relations::SetAllied(1, 8), "out of range refused");
    Check(!Relations::SetAllied(-1, 2), "negative refused");
    DefaultIsSameOwner("after refused calls");

    Check(Relations::SetAllied(1, 6), "1 and 6 allied");
    Check(Relations::Friendly(1, 6) && Relations::Friendly(6, 1), "alliance is both ways");
    Check(Relations::Allied(1, 6) && Relations::Allied(6, 1), "Allied both ways");
    Check(Relations::Friendly(1, 1) && !Relations::Allied(1, 1), "own owner friendly, not an ally");
    Check(!Relations::Friendly(1, 3) && !Relations::Friendly(6, 3), "3 stays an enemy of both");
    Check(!Relations::Friendly(1, 0) && !Relations::Friendly(0, 6), "neutral stays apart");
    Check(Relations::Stance(1, 1) == 1 && Relations::Stance(1, 6) == 0 && Relations::Stance(1, 3) == -1 &&
          Relations::Stance(1, 0) == -1, "stance own / ally / enemy / neutral");
    Check(Relations::SightMask(1) == ((1 << 1) | (1 << 6)), "1 sees what 6 sees");
    Check(Relations::SightMask(6) == ((1 << 1) | (1 << 6)), "6 sees what 1 sees");
    Check(Relations::SightMask(3) == (1 << 3), "3 sees only its own");
    Check(Relations::AnyAlliance(), "an alliance is set");
    Check(Relations::Any(), "cached flag follows SetAllied");
    Check(!Relations::Friendly(1, 9) && !Relations::Friendly(9, 1), "out of range never friendly");
    Check(Relations::SightMask(9) == (1 << 9), "out of range sight as the old view bit");

    Relations::SetAllied(3, 4);
    Check(Relations::Friendly(3, 4) && !Relations::Friendly(1, 4) && !Relations::Friendly(6, 3), "two separate alliances");

    Relations::Reset();
    DefaultIsSameOwner("after Reset");

    if ( argc > 1 )
    {
        // file -> direct owner comparisons that are ownership, not friendship (alliance evidence, table A)
        struct Site { const char *file; int ownership; };
        static const Site kSites[] = {
            {"ypabact.cpp", 7},  {"yparobo.cpp", 20},  {"ypamissile.cpp", 2}, {"ypagun.cpp", 1},
            {"ypatank.cpp", 2},  {"aiinfluence.cpp", 0}, {"yw_game.cpp", 27}, {"yw_game_ui.cpp", 21},
            {"yw.cpp", 9},       {"world/analyzer.cpp", 7},   // (yw.cpp: the hand-over's same-owner test is in handover_rule.h)
        };
        for ( const Site &s : kSites )
        {
            bool found = false;
            const int n = CountDirect(std::string(argv[1]) + "/" + s.file, &found);
            char buf[200];
            snprintf(buf, sizeof(buf), "%s readable", s.file);
            Check(found, buf);
            if ( !found )
                continue;
            snprintf(buf, sizeof(buf), "%s: %d direct owner comparisons, %d classified as ownership (route new ones "
                     "through Relations, or classify them)", s.file, n, s.ownership);
            Check(n == s.ownership, buf);
        }
    }
    else
        printf("note: no source folder given, site check skipped\n");

    printf("%s: %d checks, %d failed\n", g_failed ? "FAIL" : "PASS", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
