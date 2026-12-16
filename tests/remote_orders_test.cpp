// Guest order records (src/remote_orders_codec.cpp): every action round trip, every malformed class, the host's
// checks, the rate limit, last-order-wins claims, and a fuzz pass of random and mutated records. No engine.
//   c++ -std=c++14 -Wall -Isrc tests/remote_orders_test.cpp src/remote_orders_codec.cpp -o remote_orders_test
//   ./remote_orders_test [fuzz iterations, default 300000]
#include "remote_orders.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

using namespace RemoteOrders;

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { g_checks++; if ( !(c) ) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while ( 0 )

static Order Base(uint8_t a)
{
    Order o;
    o.action = a;
    o.seq = 7;
    switch ( a )
    {
    case ACT_MOVE: case ACT_WP_BEGIN: case ACT_WP_ADD: case ACT_WP_AFTER: case ACT_WP_APPEND:
        o.squad = 4242; o.sx = 3; o.sy = 5; o.px = 3 * 1200 + 600; o.py = 150.5f; o.pz = -(5 * 1200 + 600); break;
    case ACT_ATTACK_UNIT:
        o.squad = 4242; o.unit = 0x06000123; break;
    case ACT_NEW_SQUAD:
        o.type = 12; o.px = 1000; o.py = -20; o.pz = -2000; break;
    case ACT_ADD_UNIT:
        o.squad = 4242; o.type = 3; o.px = 1000; o.py = -20; o.pz = -2000; break;
    case ACT_WP_CYCLE:
        o.squad = 4242; break;
    case ACT_AGGR:
        o.squad = 4242; o.value = 75; break;
    case ACT_BUILD:
        o.type = 9; o.sx = 2; o.sy = 2; o.px = 2 * 1200 + 10; o.pz = -(2 * 1200 + 10); break;
    case ACT_BEAM:
        o.sx = 8; o.sy = 9; o.px = 8 * 1200 + 600; o.pz = -(9 * 1200 + 600); break;
    case ACT_FILL:
        o.value = FILL_LIFE | FILL_ON; break;
    case ACT_REGROUP:
        o.squad = 4242; o.unit = 4343; o.value = RG_MERGE_ONE; break;
    }
    return o;
}

static bool Same(const Order &a, const Order &b)
{
    return a.action == b.action && a.value == b.value && a.seq == b.seq && a.squad == b.squad && a.unit == b.unit &&
           a.sx == b.sx && a.sy == b.sy && a.type == b.type && a.tag == b.tag && memcmp(&a.px, &b.px, 8) == 0 &&
           memcmp(&a.py, &b.py, 8) == 0 && memcmp(&a.pz, &b.pz, 8) == 0;
}

static std::vector<uint8_t> Enc(const Order &o)
{
    std::vector<uint8_t> b;
    EncodeOrder(o, &b);
    return b;
}

static DecodeError Dec(const std::vector<uint8_t> &b, Order *o = nullptr)
{
    Order tmp;
    return DecodeOrder(b.data(), b.size(), o ? o : &tmp);
}

static void PutD(std::vector<uint8_t> &b, size_t at, double d)
{
    uint64_t u;
    memcpy(&u, &d, 8);
    for ( int i = 0; i < 8; i++ )
        b[at + i] = (uint8_t)(u >> (8 * i));
}

static Facts Good()
{
    Facts f;
    f.station = f.squad = f.routeActive = f.sectorOnMap = f.targetAlive = f.targetSeen = f.targetPickable = true;
    f.typeEnabled = true;
    f.createSpot = SPOT_OPEN;
    f.cost = 500;
    f.battery = 2000;
    f.createDist = 300;
    f.createReach = CreateReach(40, 0);
    // a build next to the station on its own ground, a beam far enough onto level ground (Base: sector 8, 9)
    f.buildEnabled = f.cellSeen = true;
    f.cellOwner = 0;
    f.stationOwner = 1;
    f.dx = 1;
    f.dy = 0;
    f.purpose = 0;
    f.buildCost = 400;
    f.buildBattery = 2000;
    f.groundFound = true;
    f.beamDist = 3000.0f;
    f.beamCost = 3000;
    f.beamBattery = 50000;
    f.heightSpan = 100.0f;
    f.mapX = 64 * 1200.0f;
    f.mapY = 64 * 1200.0f;
    return f;
}

// the engine's position-to-sector rule (World::PositionToSectorID: float division, truncated toward zero), as the
// host applies it to a beam's landing point; kept here for the tests only
static void SectorOfPosition(double x, double z, int *sx, int *sy)
{
    *sx = (int)((float)x / 1200.0f);
    *sy = (int)(-(float)z / 1200.0f);
}

int main(int argc, char **argv)
{
    // ---- every action round trips, byte layout fixed ----
    for ( uint8_t a = ACT_MOVE; a < ACT_COUNT; a++ )
    {
        const Order o = Base(a);
        CHECK(CheckShape(o) == DEC_OK);
        std::vector<uint8_t> b;
        CHECK(EncodeOrder(o, &b));
        CHECK(b.size() == ORDER_BYTES);
        Order back;
        CHECK(Dec(b, &back) == DEC_OK);
        CHECK(Same(o, back));
        CHECK(std::string(ActionName(a)) != "?");
    }
    {
        // the route tag (bytes 22..23): carried by the waypoint clicks only, and read back
        for ( uint8_t a = ACT_WP_BEGIN; a <= ACT_WP_APPEND; a++ )
        {
            Order o = Base(a);
            o.tag = 0x8123;
            std::vector<uint8_t> b;
            CHECK(EncodeOrder(o, &b) && b[22] == 0x23 && b[23] == 0x81);
            Order back;
            CHECK(Dec(b, &back) == DEC_OK && back.tag == 0x8123);
        }
        Order mv = Base(ACT_MOVE);
        mv.tag = 5;
        std::vector<uint8_t> b;
        CHECK(CheckShape(mv) == DEC_FIELD && !EncodeOrder(mv, &b));
        CHECK(EncodeOrder(Base(ACT_MOVE), &b));
        b[22] = 1;
        Order back;
        CHECK(Dec(b, &back) == DEC_FIELD);   // a tag on any other action is refused
        CHECK(strcmp(WhyName(WHY_ROUTE), "route") == 0);
    }
    {
        // little-endian on the wire whatever the machine
        Order o = Base(ACT_ATTACK_UNIT);
        o.seq = 0x11223344;
        const std::vector<uint8_t> b = Enc(o);
        CHECK(b[0] == 1 && b[1] == KIND_ORDER && b[2] == ACT_ATTACK_UNIT && b[3] == 0);
        CHECK(b[4] == 0x44 && b[5] == 0x33 && b[6] == 0x22 && b[7] == 0x11);
        CHECK(b[8] == (4242 & 0xFF) && b[9] == (4242 >> 8) && b[10] == 0 && b[11] == 0);
        CHECK(b[12] == 0x23 && b[13] == 0x01 && b[14] == 0x00 && b[15] == 0x06);
        CHECK(b[16] == 0xFF && b[17] == 0xFF && b[18] == 0xFF && b[19] == 0xFF);
        CHECK(b[20] == 0xFF && b[21] == 0xFF && b[22] == 0 && b[23] == 0);
        for ( int i = 24; i < 48; i++ )
            CHECK(b[i] == 0);
        Order m = Base(ACT_MOVE);
        m.px = 4200.123456789012;   // a double's full precision survives
        const std::vector<uint8_t> c = Enc(m);
        uint64_t u = 0;
        for ( int i = 0; i < 8; i++ )
            u |= (uint64_t)c[24 + i] << (8 * i);
        double px;
        memcpy(&px, &u, 8);
        CHECK(px == 4200.123456789012);
        CHECK(c[16] == 3 && c[17] == 0 && c[18] == 5 && c[19] == 0);
        Order back;
        CHECK(Dec(c, &back) == DEC_OK && back.px == m.px);
    }
    // aggression: the five steps only
    for ( int v = 0; v <= 255; v++ )
    {
        Order o = Base(ACT_AGGR);
        o.value = (uint8_t)v;
        CHECK((CheckShape(o) == DEC_OK) == (v <= 100 && v % 25 == 0));
    }

    // ---- malformed: short, long, empty, null ----
    {
        const std::vector<uint8_t> b = Enc(Base(ACT_MOVE));
        for ( size_t n = 0; n < ORDER_BYTES; n++ )
            CHECK(DecodeOrder(b.data(), n, nullptr) == DEC_LENGTH);
        std::vector<uint8_t> l = b;
        l.push_back(0);
        CHECK(Dec(l) == DEC_LENGTH);
        l.resize(1000, 0);
        CHECK(Dec(l) == DEC_LENGTH);
        CHECK(DecodeOrder(nullptr, ORDER_BYTES, nullptr) == DEC_LENGTH);
        // bad version, kind
        for ( int v = 0; v < 256; v++ )
        {
            std::vector<uint8_t> x = b;
            x[0] = (uint8_t)v;
            CHECK((Dec(x) == DEC_OK) == (v == 1));
            if ( v != 1 )
                CHECK(Dec(x) == DEC_VERSION);
            x = b;
            x[1] = (uint8_t)v;
            CHECK((Dec(x) == DEC_OK) == (v == KIND_ORDER));
        }
        // bad action: none and everything past the list
        for ( int a = 0; a < 256; a++ )
        {
            if ( a >= ACT_MOVE && a < ACT_COUNT )
                continue;
            std::vector<uint8_t> x = b;
            x[2] = (uint8_t)a;
            CHECK(Dec(x) == DEC_ACTION);
        }
        // reserved bytes
        std::vector<uint8_t> r = b;
        r[22] = 1;
        CHECK(Dec(r) == DEC_FIELD);
        r = b;
        r[23] = 0x80;
        CHECK(Dec(r) == DEC_FIELD);
        // seq 0
        r = b;
        r[4] = r[5] = r[6] = r[7] = 0;
        CHECK(Dec(r) == DEC_FIELD);
    }
    // ---- fields against the shape: ids, sectors, points, types ----
    for ( uint8_t a = ACT_MOVE; a < ACT_COUNT; a++ )
    {
        const Order o = Base(a);
        Order x;
        x = o; x.squad = o.squad ? 0 : 99;          CHECK(CheckShape(x) == DEC_FIELD);   // squad missing / not used
        x = o; x.unit = o.unit ? 0 : 99;            CHECK(CheckShape(x) == DEC_FIELD);
        x = o; x.type = o.type != NONE16 ? NONE16 : 1;  CHECK(CheckShape(x) == DEC_FIELD);
        x = o;
        if ( o.sx != NONE16 )
        {
            x.sx = NONE16;                          CHECK(CheckShape(x) == DEC_FIELD);   // half a sector
            x = o; x.sy = NONE16;                   CHECK(CheckShape(x) == DEC_FIELD);
            x = o; x.sx = 256;                      CHECK(CheckShape(x) == DEC_FIELD);   // out of range
            x = o; x.sy = 60000;                    CHECK(CheckShape(x) == DEC_FIELD);
            x = o; x.sx = 255; x.sy = 255;          CHECK(CheckShape(x) == DEC_OK);
        }
        else
        {
            x.sx = 1; x.sy = 1;                     CHECK(CheckShape(x) == DEC_FIELD);
        }
        const bool point = o.px != 0.0 || o.pz != 0.0;
        const double bad[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                              -std::numeric_limits<double>::infinity(), 1.0e7, -2.0e6, 1.0e300};
        for ( double v : bad )
        {
            x = o; x.px = v; CHECK(CheckShape(x) == DEC_FIELD);
            x = o; x.py = v; CHECK(CheckShape(x) == DEC_FIELD);
            x = o; x.pz = v; CHECK(CheckShape(x) == DEC_FIELD);
        }
        if ( !point )
        {
            x = o; x.px = 1.0;  CHECK(CheckShape(x) == DEC_FIELD);   // a point an action does not use
            x = o; x.py = -0.0; CHECK(CheckShape(x) == DEC_FIELD);   // not even negative zero
            x = o; x.pz = std::numeric_limits<double>::denorm_min(); CHECK(CheckShape(x) == DEC_FIELD);
        }
        if ( a != ACT_AGGR )
        {
            x = o; x.value = 25; CHECK(CheckShape(x) == DEC_FIELD);
        }
        // the encoder refuses what the decoder would refuse
        x = o; x.seq = 0;
        std::vector<uint8_t> b;
        CHECK(!EncodeOrder(x, &b) && b.empty());
    }
    {
        // a NaN written straight into the bytes is refused too
        std::vector<uint8_t> b = Enc(Base(ACT_MOVE));
        PutD(b, 32, std::numeric_limits<double>::quiet_NaN());
        CHECK(Dec(b) == DEC_FIELD);
        b = Enc(Base(ACT_ATTACK_UNIT));
        PutD(b, 24, 5.0);
        CHECK(Dec(b) == DEC_FIELD);
        b = Enc(Base(ACT_MOVE));
        for ( int i = 40; i < 48; i++ )
            b[i] = 0xFF;   // a NaN pattern in z
        CHECK(Dec(b) == DEC_FIELD);
    }

    // ---- results ----
    {
        Result r;
        r.action = ACT_NEW_SQUAD;
        r.why = WHY_OK;
        r.seq = 99;
        r.made = 0x06001234;
        std::vector<uint8_t> b;
        CHECK(EncodeResult(r, &b) && b.size() == RESULT_BYTES);
        Result back;
        CHECK(DecodeResult(b.data(), b.size(), &back) == DEC_OK);
        CHECK(back.action == r.action && back.why == r.why && back.seq == r.seq && back.made == r.made);
        CHECK(b[0] == 1 && b[1] == KIND_RESULT && b[4] == 99 && b[8] == 0x34 && b[11] == 0x06);
        for ( uint8_t w = 0; w < WHY_COUNT; w++ )
        {
            Result x;
            x.action = ACT_MOVE;
            x.why = w;
            x.seq = 5;
            CHECK(EncodeResult(x, &b) && DecodeResult(b.data(), b.size(), &back) == DEC_OK && back.why == w);
            CHECK(std::string(WhyName(w)) != "?");
        }
        for ( int w = WHY_COUNT; w < 256; w++ )
        {
            b[3] = (uint8_t)w;
            CHECK(DecodeResult(b.data(), b.size(), &back) == DEC_WHY);
        }
        Result x;
        x.action = ACT_MOVE; x.why = WHY_OK; x.seq = 5; x.made = 1;   // a leader for no new squad
        CHECK(!EncodeResult(x, &b));
        x.action = ACT_NEW_SQUAD; x.why = WHY_ENERGY;                 // nor for a refused one
        CHECK(!EncodeResult(x, &b));
        x.made = 0; x.seq = 0;
        CHECK(!EncodeResult(x, &b));
        x.seq = 1; x.action = 0;
        CHECK(!EncodeResult(x, &b));
        x.action = ACT_COUNT;
        CHECK(!EncodeResult(x, &b));
        x.action = ACT_MOVE;
        CHECK(EncodeResult(x, &b));
        for ( size_t n = 0; n < 40; n++ )
            if ( n != RESULT_BYTES )
            {
                std::vector<uint8_t> y(n, 0);
                for ( size_t i = 0; i < n && i < b.size(); i++ )
                    y[i] = b[i];
                CHECK(DecodeResult(y.data(), y.size(), &back) == DEC_LENGTH);
            }
        std::vector<uint8_t> y = b;
        y[0] = 2;
        CHECK(DecodeResult(y.data(), y.size(), &back) == DEC_VERSION);
        y = b;
        y[1] = KIND_ORDER;
        CHECK(DecodeResult(y.data(), y.size(), &back) == DEC_KIND);
        // an order record is never taken for a result, nor the other way round
        const std::vector<uint8_t> ord = Enc(Base(ACT_MOVE));
        CHECK(DecodeResult(ord.data(), ord.size(), &back) != DEC_OK);
        CHECK(DecodeOrder(b.data(), b.size(), nullptr) != DEC_OK);
    }

    // ---- the host's checks ----
    {
        for ( uint8_t a = ACT_MOVE; a < ACT_COUNT; a++ )
        {
            const Order o = Base(a);
            const uint8_t w = Check(o, Good());
            CHECK(w == WHY_OK);   // every player may give every station order (four-seat control)
            Facts f = Good();
            f.station = false;
            CHECK(Check(o, f) == WHY_NO_STATION);
        }
        Facts f = Good();
        f.squad = false;
        CHECK(Check(Base(ACT_MOVE), f) == WHY_SQUAD);
        CHECK(Check(Base(ACT_AGGR), f) == WHY_SQUAD);
        CHECK(Check(Base(ACT_ADD_UNIT), f) == WHY_SQUAD);
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_OK);     // a new squad names none
        f = Good();
        f.sectorOnMap = false;
        CHECK(Check(Base(ACT_MOVE), f) == WHY_TARGET);
        CHECK(Check(Base(ACT_WP_ADD), f) == WHY_TARGET);
        CHECK(Check(Base(ACT_WP_CYCLE), f) == WHY_OK);
        Order p = Base(ACT_MOVE);
        p.px += 1200;                                       // the point in the next sector
        CHECK(Check(p, Good()) == WHY_TARGET);
        p = Base(ACT_MOVE);
        p.px = 3 * 1200 - 0.5;                             // on the border: allowed
        CHECK(Check(p, Good()) == WHY_OK);
        p.pz = 100;                                         // north of the map's first row
        CHECK(Check(p, Good()) == WHY_TARGET);
        f = Good();
        f.typeEnabled = false;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_TYPE);
        CHECK(Check(Base(ACT_ADD_UNIT), f) == WHY_TYPE);
        f = Good();
        f.unitLimit = true;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_UNIT_LIMIT);
        CHECK(Check(Base(ACT_MOVE), f) == WHY_OK);
        f = Good();
        f.cost = 2001;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_ENERGY);
        f.cost = 2000;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_OK);     // exactly the battery: as the click (energy <= battery)
        f.cost = -1;
        CHECK(Check(Base(ACT_ADD_UNIT), f) == WHY_ENERGY);
        f = Good();
        f.createDist = f.createReach + 0.5;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_BLOCKED);
        f.createDist = std::numeric_limits<double>::quiet_NaN();
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_BLOCKED);
        // the place: within the creation search's farthest reach from the station, and the spot itself free
        f = Good();
        f.createSpot = SPOT_ROOF;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_BLOCKED);
        CHECK(Check(Base(ACT_ADD_UNIT), f) == WHY_BLOCKED);
        f.createSpot = SPOT_DEEP;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_BLOCKED);
        f.cost = 99999;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_ENERGY);   // decided before any energy is spent either way
        f = Good();
        f.createSpot = SPOT_LIFT;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_OK);       // lifted onto the ground and made
        CHECK(Check(Base(ACT_ADD_UNIT), f) == WHY_OK);
        // the place in the host's world (y grows downwards): ground at -12400, vehicle radius 35
        {
            double y = 0.0;
            CHECK(LiftLimit(35) == 340.0 && LiftLimit(60) == 440.0 && LiftLimit(-1) == 0.0);
            CHECK(SpotPlan(-12500, -12400, -12400, 35, &y) == SPOT_OPEN && y == -12500);      // over the ground: as it is
            CHECK(SpotPlan(-12400.5, -12400, -12400, 35, &y) == SPOT_OPEN);
            CHECK(SpotPlan(-12360, -12400, -12400, 35, &y) == SPOT_LIFT && y == -12400 - 45);  // 40 under: onto the ground
            CHECK(SpotPlan(-12400, -12400, -12400, 35, &y) == SPOT_LIFT && y == -12445);       // on the surface: lifted too
            // the 1998 search's deepest spots seen (300 under for radius 60, 173 for 35) are lifted
            CHECK(SpotPlan(-12400 + 300, -12400, -12400, 60, &y) == SPOT_LIFT && y == -12470);
            CHECK(SpotPlan(-12400 + 173, -12400, -12400, 35, &y) == SPOT_LIFT);
            // the lift limit: lift = depth + radius + margin, at most radius * 4 + 200
            CHECK(SpotPlan(-12400 + 295, -12400, -12400, 35, &y) == SPOT_LIFT);   // 295 + 45 = 340
            CHECK(SpotPlan(-12400 + 296, -12400, -12400, 35, &y) == SPOT_DEEP && y == -12400 + 296);
            // slopes between sectors: the ground there between two floors; the highest floor is the reference
            CHECK(SpotPlan(-12300, -12380, -12400, 35, &y) == SPOT_LIFT);         // surface 20 under the high floor
            CHECK(SpotPlan(-12300, -12425, -12400, 35, &y) == SPOT_LIFT);         // surface 25 over it: still ground
            // a building: its top more than 30 over the ground; under it is refused, over it is fine
            CHECK(SpotPlan(-12450, -12470, -12400, 35, &y) == SPOT_ROOF && y == -12450);
            CHECK(SpotPlan(-12380, -12431, -12400, 35, &y) == SPOT_ROOF);
            CHECK(SpotPlan(-12480, -12470, -12400, 35, &y) == SPOT_OPEN);        // on the roof's top side: open
            // nothing odd gets through
            CHECK(SpotPlan(std::numeric_limits<double>::quiet_NaN(), -12400, -12400, 35, &y) == SPOT_DEEP);
            CHECK(SpotPlan(-12360, std::numeric_limits<double>::infinity(), -12400, 35, &y) == SPOT_DEEP);
            CHECK(SpotPlan(-12360, -12400, -12400, -1, &y) == SPOT_DEEP);
            CHECK(SpotPlan(-12360, -12400, -12400, 35, nullptr) == SPOT_LIFT);
        }
        // the farthest reach: the worst pointer and sideways step on the widest screen; at least the corner case with
        // the sideways step along the pointer's own offset on a 4:1 screen (cW = 1.4), never more than its bound
        {
            const double k = PickerReachFactor();
            const double n = 1.0 / std::sqrt(2.0);
            const double cw = 1.0 / ((double)(float)1.1429 * 0.5 * 1.25);
            const double edge = std::sqrt(cw * cw * (n + 1.0) * (n + 1.0) + n * n);   // pointer at the side edge
            CHECK(k >= edge);
            CHECK(k > std::sqrt(2.0));                         // more than the step at right angles alone
            CHECK(k < 1.75 * 2.0 + 1.0);                       // the bound of any screen
            const double nc = 1.0 / std::sqrt(3.0);            // pointer in a corner, step along its offset
            const double ch = 1.0 / ((double)(float)0.85715 * 0.5 * 5.0);   // cH on the same 4:1 screen
            const double corner = std::sqrt(cw * cw * (nc + n) * (nc + n) + ch * ch * (nc + n) * (nc + n) + nc * nc);
            CHECK(k >= corner);
            CHECK(PickerReachFactor() == k);                   // computed once
            CHECK(std::fabs(CreateReach(0, 0) - (k * 200 + 1)) < 1e-9);
            CHECK(std::fabs(CreateReach(50, 30) - (30 + k * 400 + 1)) < 1e-9);
            CHECK(CreateReach(-1, 0) == 0.0 && CreateReach(std::numeric_limits<double>::quiet_NaN(), 0) == 0.0);
            CHECK(CreateReach(0, -1) == 0.0);
            printf("creation reach factor %.4f (edge case %.4f)\n", k, edge);
        }
        f = Good();
        f.createReach = CreateReach(0, 0);
        f.createDist = f.createReach + 0.01;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_BLOCKED);
        f.createDist = f.createReach;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_OK);
        // add-a-stop and loop only to a route the squad still has
        f = Good();
        f.routeActive = false;
        CHECK(Check(Base(ACT_WP_ADD), f) == WHY_BLOCKED);
        CHECK(Check(Base(ACT_WP_CYCLE), f) == WHY_BLOCKED);
        CHECK(Check(Base(ACT_WP_BEGIN), f) == WHY_OK);        // a new route needs none
        CHECK(Check(Base(ACT_WP_AFTER), f) == WHY_OK);
        CHECK(Check(Base(ACT_WP_APPEND), f) == WHY_OK);       // the click itself begins a route then (as 1998)
        CHECK(Check(Base(ACT_MOVE), f) == WHY_OK);
        f.squad = false;
        CHECK(Check(Base(ACT_WP_CYCLE), f) == WHY_SQUAD);     // the squad first
        // the attack target as the interface's picker offers it (not being made, not beaming, no missile)
        f = Good();
        f.targetPickable = false;
        CHECK(Check(Base(ACT_ATTACK_UNIT), f) == WHY_TARGET);
        CHECK(Check(Base(ACT_MOVE), f) == WHY_OK);
        // the unit limit on a count made just before each order: with one slot left, the first of two
        // creations in the same frame passes, the second (counted after the first) is refused
        {
            const uint32_t limit = 20;
            uint32_t count = 19;
            Facts a = Good();
            a.unitLimit = UnitLimitReached(true, 0, limit, count);
            CHECK(Check(Base(ACT_NEW_SQUAD), a) == WHY_OK);
            count++;                                          // the first creation, counted again before the second
            Facts b = Good();
            b.unitLimit = UnitLimitReached(true, 0, limit, count);
            CHECK(Check(Base(ACT_NEW_SQUAD), b) == WHY_UNIT_LIMIT);
            CHECK(!UnitLimitReached(false, 0, limit, 99));   // not a network game: no limit
            CHECK(!UnitLimitReached(true, 1, limit, 99));    // limit types 1 and 2 cost more, they do not refuse
            CHECK(!UnitLimitReached(true, 2, limit, 99));
        }
        f = Good();
        f.targetAlive = false;
        CHECK(Check(Base(ACT_ATTACK_UNIT), f) == WHY_TARGET);
        f = Good();
        f.targetSeen = false;
        CHECK(Check(Base(ACT_ATTACK_UNIT), f) == WHY_TARGET);
        f = Good();
        f.targetFriendly = true;
        CHECK(Check(Base(ACT_ATTACK_UNIT), f) == WHY_TARGET);
        CHECK(Check(Base(ACT_MOVE), f) == WHY_OK);
        // order of the checks: the squad before energy, the type before energy
        f = Good();
        f.squad = false;
        f.cost = 99999;
        CHECK(Check(Base(ACT_ADD_UNIT), f) == WHY_SQUAD);
        f = Good();
        f.typeEnabled = false;
        f.cost = 99999;
        CHECK(Check(Base(ACT_NEW_SQUAD), f) == WHY_TYPE);
        // a hand-made order out of shape never passes
        Order bad = Base(ACT_MOVE);
        bad.seq = 0;
        CHECK(Check(bad, Good()) == WHY_NOT_ALLOWED);
    }

    // ---- rate limit ----
    {
        RateGate g;
        int ok = 0;
        for ( int i = 0; i < 50; i++ )
            ok += g.Take(1, 1000);
        CHECK(ok == RateGate::BURST);                       // a burst, then refused in the same moment
        CHECK(!g.Take(1, 1000 + RateGate::REFILL_MS - 1));
        CHECK(g.Take(1, 1000 + RateGate::REFILL_MS));       // one back per refill step
        CHECK(!g.Take(1, 1000 + RateGate::REFILL_MS));
        CHECK(g.Take(2, 1000));                             // seats are separate
        ok = 0;
        for ( int i = 0; i < 50; i++ )
            ok += g.Take(1, 100000);                        // a long pause fills the bucket, no more
        CHECK(ok == RateGate::BURST);
        // a steady stream at the refill rate passes forever; twice as fast passes half (after the burst)
        RateGate s;
        ok = 0;
        for ( int i = 0; i < 1000; i++ )
            ok += s.Take(3, 5000 + i * RateGate::REFILL_MS);
        CHECK(ok == 1000);
        RateGate d;
        ok = 0;
        for ( int i = 0; i < 1000; i++ )
            ok += d.Take(3, 5000 + i * (RateGate::REFILL_MS / 2));
        CHECK(ok >= 500 && ok <= 500 + RateGate::BURST + 1);
        // seats outside 1..MAX_SEAT never pass (seat 0 is the host's own interface)
        CHECK(!d.Take(0, 1));
        CHECK(!d.Take(MAX_SEAT + 1, 1));
        CHECK(!d.Take(-1, 1));
        // the clock going back (a new mission) starts a full bucket
        RateGate c;
        for ( int i = 0; i < 20; i++ )
            c.Take(1, 90000);
        CHECK(!c.Take(1, 90000));
        CHECK(c.Take(1, 10));
        // huge gaps do not overflow
        RateGate h;
        CHECK(h.Take(1, -2000000000));
        CHECK(h.Take(1, 2000000000));
    }

    // ---- diagnostics behind a fixed rate, bounded "too many" answers ----
    {
        LogGate g(10000);
        long held = -1;
        CHECK(g.Allow(5000, &held) && held == 0);
        int lines = 0;
        for ( int i = 0; i < 100000; i++ )             // a flood within 10 s: no line
            lines += g.Allow(5000 + i / 20, &held);
        CHECK(lines == 0);
        CHECK(g.Allow(15000, &held) && held == 100000); // the next line counts them
        CHECK(!g.Allow(15001, &held));
        CHECK(g.Allow(10, &held) && held == 1);         // the clock going back (a new mission) lets one through
        // a peer sending a bad record every frame for 10 minutes of game time: one line per 10 s at most
        LogGate m(10000);
        lines = 0;
        for ( int t = 0; t < 600000; t += 16 )
            lines += m.Allow(t, nullptr);
        CHECK(lines == 60);
        // "too many" answers: 2 at once, one more per 500 ms; a seat sending 1000 orders in one moment gets 2 answers
        RateGate budget(2, 500);
        int answers = 0;
        for ( int i = 0; i < 1000; i++ )
            answers += budget.Take(3, 7000);
        CHECK(answers == 2);
        answers = 0;
        for ( int t = 7000; t < 17000; t += 16 )        // 10 s of a flood every frame: about 20 more
            for ( int i = 0; i < 50; i++ )
                answers += budget.Take(3, t);
        CHECK(answers >= 19 && answers <= 21);
        CHECK(budget.Take(4, 7000));                    // seats are separate
    }

    // ---- a guest's New Squad in flight ----
    {
        NewSquadWait w;
        CHECK(!w.Holds() && w.Frame(false, false, 0) == NewSquadWait::NOTHING);
        w.Sent(5, 1000);
        CHECK(w.Holds());
        CHECK(w.Frame(false, false, 1016) == NewSquadWait::NOTHING && w.Holds());   // in flight: no pick
        w.Result(4, WHY_OK, 777);                       // another order's answer: ignored
        CHECK(w.leader == 0 && w.Holds());
        w.Result(5, WHY_OK, 900);
        CHECK(w.leader == 900 && w.Holds());
        CHECK(w.Frame(false, false, 1500) == NewSquadWait::NOTHING && w.Holds());   // accepted, not on the guest yet
        CHECK(w.Frame(true, false, 1516) == NewSquadWait::SELECT && !w.Holds());    // there: select it
        CHECK(w.Frame(true, false, 1532) == NewSquadWait::NOTHING);                 // once
        // the player picks a squad meanwhile: his pick stays, nothing is selected for him
        w.Sent(6, 2000);
        w.Result(6, WHY_OK, 901);
        CHECK(w.Frame(true, true, 2100) == NewSquadWait::RELEASE && !w.Holds());
        w.Sent(6, 2000);
        CHECK(w.Frame(false, true, 2100) == NewSquadWait::RELEASE && !w.Holds());   // also before the answer
        // a present leader is selected only after the host named it (another squad with that id cannot be meant)
        w.Sent(10, 3000);
        CHECK(w.Frame(true, false, 3016) == NewSquadWait::NOTHING && w.Holds());
        // refused: the wait ends at once (no squad will come)
        w.Result(10, WHY_ENERGY, 0);
        CHECK(!w.Holds());
        // no answer at all: ends after the time limit
        w.Sent(11, 4000);
        CHECK(w.Frame(false, false, 4000 + NewSquadWait::TIMEOUT_MS - 1) == NewSquadWait::NOTHING);
        CHECK(w.Frame(false, false, 4000 + NewSquadWait::TIMEOUT_MS) == NewSquadWait::RELEASE && !w.Holds());
        w.Sent(12, 90000);
        CHECK(w.Frame(false, false, 10) == NewSquadWait::RELEASE);                 // the clock went back
        // a second New Squad replaces the first wait
        w.Sent(8, 5000);
        w.Sent(9, 5001);
        w.Result(8, WHY_OK, 950);
        CHECK(w.leader == 0 && w.Holds());
        w.Result(9, WHY_OK, 951);
        CHECK(w.leader == 951);
        w.Clear();
        CHECK(!w.Holds());
    }

    // ---- last order wins ----
    {
        Claims c;
        CHECK(c.Note(10, 0) == -1);       // first order: nobody held it
        CHECK(c.Note(10, 0) == -1);       // the same seat again: no line
        CHECK(c.Note(10, 2) == 0);        // seat 2 took it from seat 0
        CHECK(c.Note(10, 1) == 2);
        CHECK(c.Note(11, 1) == -1);
        CHECK(c.Note(0, 1) == -1);        // no squad
        for ( uint32_t i = 100; i < 3000; i++ )
            c.Note(i, 1);
        CHECK(c.last.size() <= 1024);     // bounded
    }

    // ---- fuzz: random strings and mutated good records into both decoders ----
    long iters = argc > 1 ? atol(argv[1]) : 300000;
    if ( iters < 0 )
        iters = 0;
    uint64_t s = 0x9E3779B97F4A7C15ull;
    auto rnd = [&]() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    };
    long accepted = 0, acceptedMut = 0, badAccept = 0, results = 0;
    std::vector<uint8_t> buf;
    for ( long i = 0; i < iters; i++ )
    {
        const int mode = (int)(rnd() % 4);
        if ( mode == 0 )
        {
            buf.resize(rnd() % 80);   // random length, random bytes
            for ( uint8_t &c : buf )
                c = (uint8_t)rnd();
        }
        else if ( mode == 1 )
        {
            buf.resize(ORDER_BYTES);  // right length and header, random body
            for ( uint8_t &c : buf )
                c = (uint8_t)rnd();
            buf[0] = VERSION;
            buf[1] = KIND_ORDER;
            buf[2] = (uint8_t)(1 + rnd() % (ACT_COUNT - 1));
        }
        else if ( mode == 3 )
        {
            // a good result record with 1..2 random byte flips
            Result g;
            g.action = (uint8_t)(1 + rnd() % (ACT_COUNT - 1));
            g.why = (uint8_t)(rnd() % WHY_COUNT);
            g.seq = (uint32_t)(1 + rnd() % 1000);
            g.made = (g.action == ACT_NEW_SQUAD && g.why == WHY_OK) ? (uint32_t)rnd() : 0;
            EncodeResult(g, &buf);
            const int flips = 1 + (int)(rnd() % 2);
            for ( int k = 0; k < flips; k++ )
                buf[rnd() % buf.size()] ^= (uint8_t)(1 + rnd() % 255);
        }
        else
        {
            // a good order record with 1..4 random byte flips (and sometimes a length change)
            buf = Enc(Base((uint8_t)(1 + rnd() % (ACT_COUNT - 1))));
            const int flips = 1 + (int)(rnd() % 4);
            for ( int k = 0; k < flips; k++ )
                buf[rnd() % buf.size()] ^= (uint8_t)(1 + rnd() % 255);
            if ( rnd() % 16 == 0 )
                buf.resize(rnd() % 64);
        }
        Order o;
        if ( DecodeOrder(buf.data(), buf.size(), &o) == DEC_OK )
        {
            accepted++;
            if ( mode == 2 )
                acceptedMut++;
            // whatever it accepts is a well-formed order: it re-encodes to the very same bytes
            std::vector<uint8_t> again;
            if ( CheckShape(o) != DEC_OK || !EncodeOrder(o, &again) || again != buf )
                badAccept++;
            if ( !std::isfinite(o.px) || !std::isfinite(o.py) || !std::isfinite(o.pz) || o.seq == 0 || o.action == 0 ||
                 o.action >= ACT_COUNT || (o.sx != NONE16 && o.sx >= 256) )
                badAccept++;
        }
        Result r;
        if ( DecodeResult(buf.data(), buf.size(), &r) == DEC_OK )
        {
            results++;
            std::vector<uint8_t> again;
            if ( !EncodeResult(r, &again) || again != buf || r.seq == 0 || r.why >= WHY_COUNT || r.action == 0 ||
                 r.action >= ACT_COUNT || (r.made && !(r.action == ACT_NEW_SQUAD && r.why == WHY_OK)) )
                badAccept++;
        }
    }
    CHECK(badAccept == 0);
    printf("fuzz: %ld inputs, %ld order records accepted (%ld from mutated good records), %ld results accepted, "
           "%ld accepted that were not well-formed\n", iters, accepted, acceptedMut, results, badAccept);

    // ---- four-seat control: the host's own checks for a build and a beam (the 1998 clicks' rules, in their order) ----
    {
        const Order b = Base(ACT_BUILD);
        Facts f = Good();
        CHECK(Check(b, f) == WHY_OK);
        f = Good(); f.buildEnabled = false; CHECK(Check(b, f) == WHY_FORBIDDEN);          // the mission does not allow it
        f = Good(); f.cellSeen = false; CHECK(Check(b, f) == WHY_UNSEEN);
        f = Good(); f.buildCost = 2001; CHECK(Check(b, f) == WHY_ENERGY);                 // too little energy
        f = Good(); f.buildCost = -1; CHECK(Check(b, f) == WHY_ENERGY);
        f = Good(); f.buildCost = 2000; CHECK(Check(b, f) == WHY_OK);                     // exactly enough
        f = Good(); f.cellOwner = 3; CHECK(Check(b, f) == WHY_PLACE);                     // another side's sector
        f = Good(); f.cellOwner = 1; CHECK(Check(b, f) == WHY_OK);                        // its own
        f = Good(); f.dx = 0; f.dy = 0; CHECK(Check(b, f) == WHY_PLACE);                  // the station's own sector
        f = Good(); f.dx = 2; CHECK(Check(b, f) == WHY_PLACE);                            // too far
        f = Good(); f.dx = -1; f.dy = -1; CHECK(Check(b, f) == WHY_OK);                   // diagonal neighbour
        f = Good(); f.purpose = 1; CHECK(Check(b, f) == WHY_BUSY);                        // already under construction
        f = Good(); f.buildRunning = true; CHECK(Check(b, f) == WHY_BUSY);                // one at a time
        f = Good(); f.buildRunning = true; f.multiBuild = true; CHECK(Check(b, f) == WHY_OK);
        for ( int p : {4, 5, 6, 8} )
        {
            f = Good(); f.purpose = p; CHECK(Check(b, f) == WHY_PLACE);                   // tech, gates, Stoudson
        }
        f = Good(); f.purpose = 7; CHECK(Check(b, f) == WHY_PLACE);
        f.netGame = false; CHECK(Check(b, f) == WHY_OK);

        const Order m = Base(ACT_BEAM);
        f = Good(); CHECK(Check(m, f) == WHY_OK);
        f = Good(); f.stationMoving = true; CHECK(Check(m, f) == WHY_BUSY);              // already beaming
        f = Good(); f.cellSeen = false; CHECK(Check(m, f) == WHY_UNSEEN);
        f = Good(); f.purpose = 1; CHECK(Check(m, f) == WHY_PLACE);
        f = Good(); f.beamDist = 99.0f; CHECK(Check(m, f) == WHY_PLACE);                 // too close
        f = Good(); f.beamCost = 50001; CHECK(Check(m, f) == WHY_ENERGY);                // too little energy
        f = Good(); f.beamCost = 0; f.beamBattery = 0; CHECK(Check(m, f) == WHY_OK);     // free to an open gate
        f = Good(); f.otherStation = true; CHECK(Check(m, f) == WHY_PLACE);
        f = Good(); f.groundFound = false; CHECK(Check(m, f) == WHY_PLACE);
        f = Good(); f.heightSpan = 801.0f; CHECK(Check(m, f) == WHY_PLACE);              // not level
        Order edge = m;
        edge.sx = 1; edge.sy = 1; edge.px = 1400; edge.pz = -1400;
        f = Good(); CHECK(Check(edge, f) == WHY_PLACE);                                   // the map's edge
        Order wrong = m;
        wrong.px = 3 * 1200 + 5;                                                          // a point outside its sector
        CHECK(Check(wrong, Good()) == WHY_TARGET);

        // fill: one known bank, on or off
        Order fl = Base(ACT_FILL);
        CHECK(Check(fl, Good()) == WHY_OK);
        for ( int v = 0; v < 256; v++ )
        {
            fl.value = (uint8_t)v;
            const bool known = (v & 0x7F) == 1 || (v & 0x7F) == 4 || (v & 0x7F) == 8;
            CHECK((CheckShape(fl) == DEC_OK) == known);
        }
        // regroup: merges name a squad, the others none; never the unit itself; the host's verdict decides
        Order rg = Base(ACT_REGROUP);
        CHECK(CheckShape(rg) == DEC_OK);
        rg.unit = 0; CHECK(CheckShape(rg) == DEC_FIELD);
        rg.value = RG_SPLIT_ONE; CHECK(CheckShape(rg) == DEC_OK);
        rg.unit = 77; CHECK(CheckShape(rg) == DEC_FIELD);
        rg.value = RG_MERGE_TAIL; rg.unit = rg.squad; CHECK(CheckShape(rg) == DEC_FIELD);
        rg.value = RG_COUNT; rg.unit = 0; CHECK(CheckShape(rg) == DEC_FIELD);
        rg.value = RG_NONE; CHECK(CheckShape(rg) == DEC_FIELD);
        rg.value = RG_PROMOTE; CHECK(CheckShape(rg) == DEC_OK);
        f = Good(); f.squad = false; CHECK(Check(rg, f) == WHY_OK);                       // a unit, not only a leader
        f.regroup = WHY_SQUAD; CHECK(Check(rg, f) == WHY_SQUAD);
        f.regroup = WHY_BLOCKED; CHECK(Check(rg, f) == WHY_BLOCKED);
        // the new reasons have names and fit the result record
        for ( uint8_t w : {WHY_PLACE, WHY_BUSY, WHY_UNSEEN, WHY_FORBIDDEN, WHY_NO_LEADER} )
        {
            CHECK(strcmp(WhyName(w), "?") != 0);
            Result r;
            r.action = ACT_BUILD;
            r.why = w;
            r.seq = 9;
            std::vector<uint8_t> rb;
            CHECK(EncodeResult(r, &rb));
            Result back;
            CHECK(DecodeResult(rb.data(), rb.size(), &back) == DEC_OK && back.why == w);
        }
        CHECK(strcmp(ActionName(ACT_FILL), "fill") == 0 && strcmp(ActionName(ACT_REGROUP), "regroup") == 0);
    }

    // ---- four-seat control: a fair turn per frame ----
    {
        // seat 1 floods 30 orders, then seats 2 and 3 order once each: both get their turn in the same frame
        std::vector<int> q(30, 1);
        q.push_back(2);
        q.push_back(3);
        std::vector<size_t> p = FairPick(q, 6, 16);
        int of[4] = {0, 0, 0, 0};
        for ( size_t i : p )
            of[q[i]]++;
        CHECK(p.size() == 8 && of[1] == 6 && of[2] == 1 && of[3] == 1);
        for ( size_t i = 1; i < p.size(); i++ )
            CHECK(p[i] > p[i - 1]);   // arrival order kept
        // three busy seats, interleaved: 16 at most, at most 6 each, the earliest first
        q.clear();
        for ( int i = 0; i < 30; i++ )
            q.push_back(1 + i % 3);
        p = FairPick(q, 6, 16);
        int c[4] = {0, 0, 0, 0};
        for ( size_t i : p )
            c[q[i]]++;
        CHECK(p.size() == 16 && c[1] == 6 && c[2] == 5 && c[3] == 5 && p.front() == 0);
        // two orders arriving in one frame run in arrival order (the first build is decided before the second)
        q = {2, 3};
        p = FairPick(q, 6, 16);
        CHECK(p.size() == 2 && p[0] == 0 && p[1] == 1);
        // a seat out of range never runs
        q = {0, 8, -1, 2};
        p = FairPick(q, 6, 16);
        CHECK(p.size() == 2 && q[p[0]] == 0 && q[p[1]] == 2);
        CHECK(FairPick(std::vector<int>(), 6, 16).empty());
    }

    // ---- placement over a driver, the gate exit, the landing sector, a leader alone ----
    {
        // (1) nothing is built over a unit a player drives (the host's own or a guest's)
        Facts f = Good();
        f.drivenInCell = true;
        CHECK(Check(Base(ACT_BUILD), f) == WHY_PLACE);
        f.drivenInCell = false;
        CHECK(Check(Base(ACT_BUILD), f) == WHY_OK);
        // (2) no beam once the gate exit has begun, shared sessions only (the host's click obeys the same rule)
        f = Good();
        f.gateExit = true;
        CHECK(Check(Base(ACT_BEAM), f) == WHY_BUSY);
        // standing on an open gate blocks a shared beam at once (also before the first gate update set its countdown);
        // elsewhere (a closed gate, or an old countdown value away from an open gate) it does not; never outside shared
        CHECK(GateExitBlocksBeam(true, true) && !GateExitBlocksBeam(true, false) && !GateExitBlocksBeam(false, true));
        // (3) the landing sector by the engine's rule must be the claimed one, before anything else is judged
        int sx = -1, sy = -1;
        SectorOfPosition(2400.0, -1200.0, &sx, &sy);
        CHECK(sx == 2 && sy == 1);
        SectorOfPosition(2399.9, -1199.9, &sx, &sy);
        CHECK(sx == 1 && sy == 0);
        Order edge = Base(ACT_BEAM);   // sector 8, 9
        edge.px = 8 * 1200 - 0.5;      // half a unit into sector 7: inside the claim's one-unit slack, not in sector 8
        CHECK(PointInSector(edge, 1200.0));
        SectorOfPosition(edge.px, edge.pz, &sx, &sy);
        f = Good();
        f.landingSectorOk = sx == edge.sx && sy == edge.sy;
        CHECK(!f.landingSectorOk && Check(edge, f) == WHY_TARGET);
        f.stationMoving = true;   // the sector test comes before every other beam test
        f.cellSeen = false;
        f.beamCost = 0;
        CHECK(Check(edge, f) == WHY_TARGET);
        edge.px = 8 * 1200 + 0.5;
        SectorOfPosition(edge.px, edge.pz, &sx, &sy);
        f = Good();
        f.landingSectorOk = sx == edge.sx && sy == edge.sy;
        CHECK(f.landingSectorOk && Check(edge, f) == WHY_OK);
        // (4) a leader alone leaves its squad only when a member can take its place
        CHECK(LeaderReplaceable(false, 0, 0));    // no members
        CHECK(LeaderReplaceable(false, 3, 1));    // a ground member takes over
        CHECK(!LeaderReplaceable(false, 2, 0));   // only UFOs under a ground leader: refused
        CHECK(LeaderReplaceable(true, 2, 0));     // a UFO leader: a UFO may take over
        f = Good();
        f.regroup = WHY_NO_LEADER;   // the host's verdict for that refused merge: its own reason (text 826 on the guest)
        CHECK(Check(Base(ACT_REGROUP), f) == WHY_NO_LEADER);
        CHECK(strcmp(WhyName(WHY_NO_LEADER), "no_leader") == 0);
        // a regroup is numbered when it is sent: unnumbered it does not fit (its shape is checked after numbering)
        Order rg = Base(ACT_REGROUP);
        rg.seq = 0;
        CHECK(CheckShape(rg) == DEC_FIELD);
        rg.seq = 1;
        CHECK(CheckShape(rg) == DEC_OK);
    }

    // ---- the station's move order on Flies (src/station_flight.h): the flight's own checks, never the beam's ----
    {
        Facts f = Good();
        f.flies = true;
        f.beamCost = 999999;      // no beam price is judged: the flight is free
        f.cellSeen = false;       // nor whether the sector is seen
        f.groundFound = false;    // nor whether there is level ground
        CHECK(Check(Base(ACT_BEAM), f) == WHY_OK);
        f.fly = 3;                // too close: its own reason
        CHECK(Check(Base(ACT_BEAM), f) == WHY_FLY_CLOSE);
        f.fly = 4;                // a seen building site
        CHECK(Check(Base(ACT_BEAM), f) == WHY_FLY_SITE);
        f.fly = 5;                // another side's station in a seen sector
        CHECK(Check(Base(ACT_BEAM), f) == WHY_FLY_SITE);
        // the move order may carry the flight revision it was given on (bit 15 set, revision nonzero); nothing else
        Order fo = Base(ACT_BEAM);
        fo.tag = 0x8005;
        CHECK(CheckShape(fo) == DEC_OK);
        fo.tag = 0x8000;
        CHECK(CheckShape(fo) == DEC_FIELD);
        fo.tag = 0x0005;
        CHECK(CheckShape(fo) == DEC_FIELD);
        Order bo = Base(ACT_BUILD);
        bo.tag = 0x8005;
        CHECK(CheckShape(bo) == DEC_FIELD);
        CHECK(strcmp(WhyName(WHY_FLY_STALE), "fly_stale") == 0 && strcmp(WhyName(WHY_FLY_SITE), "fly_site") == 0);
        f.fly = 2;                // its gate exit has begun
        CHECK(Check(Base(ACT_BEAM), f) == WHY_BUSY);
        f.fly = 0;
        f.landingSectorOk = false;   // the point must still be in the sector it names, first
        CHECK(Check(Base(ACT_BEAM), f) == WHY_TARGET);
        f = Good();
        f.fly = 3;                // without Flies the verdict is not read: the beam's rules as before
        CHECK(Check(Base(ACT_BEAM), f) == WHY_OK);
    }

    printf("%s (%d checks, %d failed)\n", g_fail ? "remote_orders_test: FAIL" : "remote_orders_test: PASS", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
