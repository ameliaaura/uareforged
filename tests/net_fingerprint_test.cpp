// Gameplay data fingerprint of a network level (src/net_fingerprint.h). No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/net_fingerprint_test.cpp -o net_fingerprint_test
#include "net_fingerprint.h"

#include <cstdio>
#include <map>
#include <string>

static int g_checks = 0, g_failed = 0;
static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok ) { g_failed++; printf("FAIL: %s\n", what); }
}

using namespace NetFingerprint;
typedef std::map<std::string, std::string> Files;   // lower-case name -> content (as a case-blind file system)

static uint32_t FP(const Files &f, const std::string &level = "levels:multi/L100100.ldf")
{
    const std::vector<std::string> rules = {"data:scripts/feinde.scr", "data:scripts/user.scr"};
    return Compute(level, rules, [&](const std::string &n, std::string *c) {
        auto it = f.find(Lower(n));
        if ( it == f.end() ) return false;
        *c = it->second;
        return true;
    });
}

int main()
{
    Files base = {
        {"levels:multi/l100100.ldf", "begin_level\n    set  = 6\n    sky  = objects/moda.base\ninclude data:scripts/net_ypa.scr   ; units\nbegin_maps\n  typ_map = 3 3\nend\n"},
        {"data:scripts/net_ypa.scr", "include data:scripts/user.scr\ninclude data:scripts/net_bldg.scr\n"},
        {"data:scripts/user.scr", "new_vehicle 1\n  energy = 1000\nend\n"},
        {"data:scripts/net_bldg.scr", "new_building 5\nend\n"},
        {"data:scripts/feinde.scr", "new_vehicle 9\nend\n"},
        {"data:set6/scripts/set.sdf", "sector 1 energy 100\n"},
    };
    const uint32_t a = FP(base);
    ::Check(a != 0, "never zero (zero means no checksum)");
    ::Check(FP(base) == a, "same data, same fingerprint");

    Files crlf = base;
    for (auto &kv : crlf) { std::string t; for (char c : kv.second) { if (c == '\n') t += "\r\n"; else t += c; } kv.second = t; }
    ::Check(FP(crlf) == a, "CRLF copies of the same files: same fingerprint");
    ::Check(FP(base, "LEVELS:MULTI/l100100.LDF") == a, "file-name case does not matter");

    Files lvl = base; lvl["levels:multi/l100100.ldf"] += "  own_map = 1\n";
    ::Check(FP(lvl) != a, "a different map in the level file");
    Files inc = base; inc["data:scripts/net_bldg.scr"] = "new_building 6\nend\n";
    ::Check(FP(inc) != a, "a file included two levels down differs");
    Files set = base; set["data:set6/scripts/set.sdf"] = "sector 1 energy 200\n";
    ::Check(FP(set) != a, "the level's set description differs");
    Files rule = base; rule["data:scripts/feinde.scr"] = "new_vehicle 10\nend\n";
    ::Check(FP(rule) != a, "a rules script differs");
    Files miss = base; miss.erase("data:scripts/net_bldg.scr");
    ::Check(FP(miss) != a, "a missing included file is a difference");
    ::Check(FP(miss) == FP(miss), "two installs missing the same file agree");
    Files sky = base; sky["objects/moda.base"] = "a sky picture";
    ::Check(FP(sky) == a, "pictures the level names (sky, palettes) are not read: the look does not matter");
    Files run = base; run["data:scripts/user.scr"] = "new_vehicle 1\n  energy = 100"; run["data:scripts/net_bldg.scr"] = "0\nnew_building 5\nend\n";
    ::Check(FP(run) != a, "framed: moving bytes from one file to the next is a difference");

    ::Check(Includes("include data:a.scr ; x\n  INCLUDE\tdata:b.scr\n;include data:c.scr\nincluded = 1\n").size() == 2,
            "include lines: case, tabs, comments; not 'included ='");
    ::Check(SetNumber("  sky = x\n  set  = 6\n") == 6 && SetNumber("setting = 3\n") == 0, "set number");

    Files loop = base; loop["data:scripts/user.scr"] = "include data:scripts/net_ypa.scr\n";
    ::Check(FP(loop) != 0, "an include loop ends");

    {
        // more included files than the limit: reported as incomplete, never silently
        Files many = base;
        std::string inc;
        for (int i = 0; i < 60; i++) { inc += "include data:scripts/x" + std::to_string(i) + ".scr\n"; many["data:scripts/x" + std::to_string(i) + ".scr"] = "x"; }
        many["levels:multi/l100100.ldf"] += inc;
        bool complete = true;
        Compute("levels:multi/L100100.ldf", {"data:scripts/feinde.scr"}, [&](const std::string &n, std::string *c) {
            auto it = many.find(Lower(n)); if ( it == many.end() ) return false; *c = it->second; return true; }, &complete);
        ::Check(!complete, "too many files: reported incomplete");
        bool c2 = false;
        Compute("levels:multi/L100100.ldf", {}, [&](const std::string &n, std::string *c) {
            auto it = base.find(Lower(n)); if ( it == base.end() ) return false; *c = it->second; return true; }, &c2);
        ::Check(c2, "a normal level: complete");
    }

    printf("net_fingerprint_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
