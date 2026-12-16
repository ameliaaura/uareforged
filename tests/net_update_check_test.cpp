// Full update checked as a whole before the old copy is removed (src/net_update_check.h). No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/net_update_check_test.cpp -o net_update_check_test
#include "net_update_check.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

static int g_checks = 0, g_failed = 0;
static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok ) { g_failed++; printf("FAIL: %s\n", what); }
}

using namespace NetUpdateCheck;

static Record R(uint8_t type, uint32_t proto, uint32_t gid, double x = 6000, double z = -6000)
{
    Record r; r.type = type; r.proto = proto; r.gid = gid; r.x = x; r.y = -300; r.z = z; return r;
}

int main()
{
    Limits l; l.owner = 6; l.vehicleProtos = 120; l.weaponProtos = 80; l.sizeX = 64 * 1200.0; l.sizeZ = 64 * 1200.0;
    const uint32_t o = 6u << 24;
    // station, its missile, station gun, commander + missile, two units, end
    std::vector<Record> good = { R(1, 56, o | 0x10005), R(4, 10, 0x777), R(5, 90, o | 0x10006), R(2, 20, o | 0x10010),
                                 R(4, 11, 0x778), R(3, 21, o | 0x10011), R(3, 21, o | 0x10012), R(0, 0, 0) };
    auto chk = [&](const std::vector<Record> &v) { return Check(v.data(), (uint32_t)v.size(), l).result; };
    ::Check(chk(good) == OK, "a well-formed update");

    std::vector<Record> v = good;
    ::Check(Check(v.data(), 1, l).result == BAD_COUNT, "only one record (no end)");
    ::Check(Check(v.data(), 0, l).result == BAD_COUNT, "zero records");
    ::Check(Check(v.data(), 2000, l).result == BAD_COUNT, "more records than the message holds");
    ::Check(Check(v.data(), 5, l).result == BAD_END, "declared count ends before the end record");
    v[3].type = 0;
    ::Check(chk(v) == BAD_END, "end record in the middle");
    v = good; v.pop_back(); v.push_back(R(3, 21, o | 0x10013));
    ::Check(chk(v) == BAD_END, "no end record at all");
    v = good; v[0] = R(2, 20, o | 0x10005);
    ::Check(chk(v) == NO_STATION, "first record not the station");
    v = good; v[2] = R(1, 56, o | 0x10006);
    ::Check(chk(v) == NO_STATION, "a second station");
    v = good; v[2].type = 9;
    ::Check(chk(v) == BAD_TYPE, "unknown record kind");
    v = good; v.insert(v.begin() + 1, R(3, 21, o | 0x10020));
    ::Check(chk(v) == NO_PARENT, "a unit before any commander");
    v = good; v.insert(v.begin() + 3, R(3, 21, o | 0x10020));
    ::Check(chk(v) == NO_PARENT, "a unit after a station gun, not a commander");
    v = good; v[3].proto = 120;
    ::Check(chk(v) == BAD_PROTO, "vehicle prototype = table size");
    v = good; v[1].proto = 80;
    ::Check(chk(v) == BAD_PROTO, "weapon prototype = table size (the missile factory's .at() would throw)");
    v = good; v[5].gid = (1u << 24) | 0x10011;
    ::Check(chk(v) == BAD_ID, "unit id of another owner");
    v = good; v[6].gid = v[5].gid;
    ::Check(chk(v) == BAD_ID, "unit id used twice");
    v = good; v[5].x = std::numeric_limits<double>::quiet_NaN();
    ::Check(chk(v) == BAD_POSITION, "NaN position");
    v = good; v[5].x = std::numeric_limits<double>::infinity();
    ::Check(chk(v) == BAD_POSITION, "infinite position");
    v = good; v[5].x = 64 * 1200.0 + 5000;
    { Verdict vv = Check(v.data(), (uint32_t)v.size(), l); ::Check(vv.result == OK && vv.offMap == 1, "x beyond the map: counted, not refused"); }
    v = good; v[5].z = 5000; v[6].y = 200000;
    { Verdict vv = Check(v.data(), (uint32_t)v.size(), l); ::Check(vv.result == OK && vv.offMap == 2, "wrong side and too high: counted"); }
    v = good; v[5].y = 1e9;
    ::Check(chk(v) == BAD_POSITION, "too large to convert");
    v = good; v[5].x = -1000;
    ::Check(chk(v) == OK, "inside the one-sector margin");
    ::Check(Check(nullptr, 5, l).result == BAD_COUNT, "no data");

    printf("net_update_check_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
