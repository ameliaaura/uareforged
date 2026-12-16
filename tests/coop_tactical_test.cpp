// What every machine shows about the players in a shared-station mission (src/coop_tactical.h): the host's presence
// snapshot and the view model, label placement on the map, the station gauges, the station messages and the players'
// colours for colour-blind players. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_tactical_test.cpp -o coop_tactical_test
#include "coop_tactical.h"

#include <cmath>
#include <cstdio>
#include <cstring>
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

using namespace CoopTactical;

static PresenceEntry Entry(uint8_t seat, uint32_t gen, uint32_t driven, uint8_t flags = 0, uint32_t station = 0x500)
{
    PresenceEntry e;
    e.seat = seat;
    e.generation = gen;
    e.flags = flags;
    e.drivenGid = driven;
    e.viewGid = driven ? driven : ((flags & PRES_STATION) ? station : 0);
    return e;
}

static void Roster(RosterSeat r[kSeats], uint32_t g0, uint32_t g1, uint32_t g2, uint32_t g3)
{
    const uint32_t g[kSeats] = {g0, g1, g2, g3};
    const char *n[kSeats] = {"HOSTMINI", "GUESTONE", "GUESTTWO", "GUESTTHREE"};
    for ( int i = 0; i < kSeats; i++ )
    {
        r[i] = RosterSeat();
        r[i].present = g[i] != 0;
        r[i].generation = g[i];
        r[i].name = g[i] ? n[i] : "";
    }
}

static void Colours()
{
    Check(SeatColour(0).r == 110 && SeatColour(0).g == 214 && SeatColour(0).b == 255, "seat 0 (the host) is cyan");
    Check(SeatColour(1).r == 255 && SeatColour(2).g == 230 && SeatColour(3).b == 235, "seats 1..3 orange, green, magenta");
    bool differ = true;
    for ( int a = 0; a < kSeats; a++ )
        for ( int b = a + 1; b < kSeats; b++ )
            differ = differ && (SeatColour(a).r != SeatColour(b).r || SeatColour(a).g != SeatColour(b).g || SeatColour(a).b != SeatColour(b).b);
    Check(differ, "four different colours");
    Check(SeatColour(-1).r == 255 && SeatColour(4).g == 255, "no seat: white (never drawn)");
}

// colour blindness simulated as Machado, Oliveira & Fernandes (2009), severity 1.0, on linear sRGB; differences in
// CIEDE2000 (Sharma, Wu & Dalal 2005)
static const double kVision[4][3][3] = {
    {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
    {{0.367322, 0.860646, -0.227968}, {0.280085, 0.672501, 0.047413}, {-0.011820, 0.042940, 0.968881}},    // deuteranopia
    {{0.152286, 1.052583, -0.204868}, {0.114503, 0.786281, 0.099216}, {-0.003882, -0.048116, 1.051998}},   // protanopia
    {{1.255528, -0.076749, -0.178779}, {-0.078411, 0.930809, 0.147602}, {0.004733, 0.691367, 0.303900}},   // tritanopia
};

static double Lin(double c)
{
    c /= 255.0;
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

static void Lab(const Rgb &c, int vision, double out[3])
{
    const double l0[3] = {Lin(c.r), Lin(c.g), Lin(c.b)};
    double l[3];
    for ( int i = 0; i < 3; i++ )   // simulated, clipped and through 8-bit sRGB, as a screen shows it
    {
        double v = kVision[vision][i][0] * l0[0] + kVision[vision][i][1] * l0[1] + kVision[vision][i][2] * l0[2];
        v = v < 0 ? 0 : v > 1 ? 1 : v;
        v = v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055;
        l[i] = Lin(v * 255.0);
    }
    const double X = (0.4124564 * l[0] + 0.3575761 * l[1] + 0.1804375 * l[2]) / 0.95047;
    const double Y = 0.2126729 * l[0] + 0.7151522 * l[1] + 0.0721750 * l[2];
    const double Z = (0.0193339 * l[0] + 0.1191920 * l[1] + 0.9503041 * l[2]) / 1.08883;
    auto f = [](double t) { return t > 216.0 / 24389.0 ? std::cbrt(t) : t / (3 * (6.0 / 29) * (6.0 / 29)) + 4.0 / 29; };
    out[0] = 116 * f(Y) - 16;
    out[1] = 500 * (f(X) - f(Y));
    out[2] = 200 * (f(Y) - f(Z));
}

static double Deg(double r)
{
    return r * 180.0 / 3.14159265358979323846;
}

static double Rad(double d)
{
    return d * 3.14159265358979323846 / 180.0;
}

static double DeltaE2000(const Rgb &p, const Rgb &q, int vision)
{
    double a[3], b[3];
    Lab(p, vision, a);
    Lab(q, vision, b);
    const double C1 = std::hypot(a[1], a[2]), C2 = std::hypot(b[1], b[2]), Cb = (C1 + C2) / 2;
    const double G = 0.5 * (1 - std::sqrt(std::pow(Cb, 7) / (std::pow(Cb, 7) + std::pow(25.0, 7))));
    const double a1 = (1 + G) * a[1], a2 = (1 + G) * b[1];
    const double C1p = std::hypot(a1, a[2]), C2p = std::hypot(a2, b[2]);
    const double h1 = std::fmod(Deg(std::atan2(a[2], a1)) + 360, 360), h2 = std::fmod(Deg(std::atan2(b[2], a2)) + 360, 360);
    double dh = 0;
    if ( C1p * C2p != 0 )
        dh = std::fabs(h2 - h1) <= 180 ? h2 - h1 : h2 > h1 ? h2 - h1 - 360 : h2 - h1 + 360;
    const double dL = b[0] - a[0], dC = C2p - C1p, dH = 2 * std::sqrt(C1p * C2p) * std::sin(Rad(dh / 2));
    const double Lm = (a[0] + b[0]) / 2, Cm = (C1p + C2p) / 2;
    double hm = h1 + h2;
    if ( C1p * C2p != 0 )
        hm = std::fabs(h1 - h2) <= 180 ? (h1 + h2) / 2 : h1 + h2 < 360 ? (h1 + h2 + 360) / 2 : (h1 + h2 - 360) / 2;
    const double T = 1 - 0.17 * std::cos(Rad(hm - 30)) + 0.24 * std::cos(Rad(2 * hm)) + 0.32 * std::cos(Rad(3 * hm + 6)) -
                     0.20 * std::cos(Rad(4 * hm - 63));
    const double dth = 30 * std::exp(-std::pow((hm - 275) / 25, 2));
    const double Rc = 2 * std::sqrt(std::pow(Cm, 7) / (std::pow(Cm, 7) + std::pow(25.0, 7)));
    const double Sl = 1 + 0.015 * (Lm - 50) * (Lm - 50) / std::sqrt(20 + (Lm - 50) * (Lm - 50));
    const double Sc = 1 + 0.045 * Cm, Sh = 1 + 0.015 * Cm * T, Rt = -std::sin(Rad(2 * dth)) * Rc;
    return std::sqrt(std::pow(dL / Sl, 2) + std::pow(dC / Sc, 2) + std::pow(dH / Sh, 2) + Rt * (dC / Sc) * (dH / Sh));
}

static double ClosestPair(int vision)
{
    double least = 1e9;
    for ( int a = 0; a < kSeats; a++ )
        for ( int b = a + 1; b < kSeats; b++ )
            least = std::min(least, DeltaE2000(SeatColour(a), SeatColour(b), vision));
    return least;
}

static void ColourBlindSafe()
{
    // the reference pair of the method's paper-style checks: identical colours are 0 apart, white and black 100
    Rgb white, black;
    black.r = black.g = black.b = 0;
    Check(DeltaE2000(white, white, 0) < 1e-9, "the same colour: 0 apart");
    Check(std::fabs(DeltaE2000(white, black, 0) - 100.0) < 0.01, "white and black: 100 apart");

    CoopPrefs::Values &v = CoopPrefs::Current();
    const CoopPrefs::Values was = v;
    v.seatColours = CoopPrefs::COLOURS_STANDARD;
    Check(!SeatNumbers(), "standard colours: no seat numbers");
    Check(ClosestPair(0) > 20, "standard colours: apart for normal vision");
    // the reason for the choice: two standard pairs come within 10 for deuteranopia (cyan-magenta 5.6, orange-green
    // 7.0) and for tritanopia (cyan-green 8.7)
    Check(ClosestPair(1) < 10 && ClosestPair(3) < 10, "standard colours: pairs that merge for deuteranopia and tritanopia");

    v.seatColours = CoopPrefs::COLOURS_SAFE;
    Check(SeatNumbers(), "safe colours: seat numbers");
    for ( int vision = 0; vision < 4; vision++ )
    {
        char what[96];
        snprintf(what, sizeof(what), "safe colours: every pair at least 20 apart (vision %d: %.1f)", vision, ClosestPair(vision));
        Check(ClosestPair(vision) >= 20, what);
    }
    Rgb enemy;   // the enemy's red on the map, white text, the grey ground
    enemy.r = 230;
    enemy.g = 40;
    enemy.b = 40;
    Rgb grey;
    grey.r = grey.g = grey.b = 110;
    bool clear = true;
    for ( int vision = 0; vision < 4; vision++ )
        for ( int s = 0; s < kSeats; s++ )
            clear = clear && DeltaE2000(SeatColour(s), enemy, vision) >= 15 && DeltaE2000(SeatColour(s), white, vision) >= 15 &&
                    DeltaE2000(SeatColour(s), grey, vision) >= 15;
    Check(clear, "safe colours: at least 15 from the enemy's red, white and the grey ground for every vision");
    Check(CoopPrefs::FromColoursKey(CoopPrefs::ColoursKey(CoopPrefs::COLOURS_SAFE)) == CoopPrefs::COLOURS_SAFE &&
              CoopPrefs::FromColoursKey("standard") == CoopPrefs::COLOURS_STANDARD && CoopPrefs::FromColoursKey("") == CoopPrefs::COLOURS_STANDARD,
          "the profile's words read back");
    v = was;
}

static void PresenceCodec()
{
    Presence p;
    p.revision = 7;
    Check(p.Add(Entry(0, 1, 0, PRES_STATION)), "the host looking from the station");
    Check(p.Add(Entry(1, 2, 0x101)), "guest 1 drives a tank");
    Check(p.Add(Entry(2, 3, 0x202, PRES_GUN)), "guest 2 drives a station gun");
    Check(p.Add(Entry(3, 4, 0, PRES_STATION)), "guest 3 looks from the station too");
    Check(!p.Add(Entry(3, 5, 0x303)), "a fifth entry is refused");
    uint8_t b[kPresenceMax];
    const uint16_t n = EncodePresence(p, b);
    Check(n == kPresenceHead + 4 * kPresenceEntry && n == kPresenceMax, "72 bytes for four seats");
    Presence q;
    Check(DecodePresence(b, n, &q) && q.SameAs(p) && q.revision == 7, "read back");

    // bad lengths: every shorter or longer length is refused
    for ( size_t len = 0; len <= kPresenceMax + 1; len++ )
        if ( len != n )
            Check(!DecodePresence(b, len, &q) && q.count == 0, "a wrong length is refused and leaves nothing");
    Check(!DecodePresence(nullptr, n, &q), "no bytes");

    uint8_t c[kPresenceMax];
    memcpy(c, b, n); c[5] = 1;
    Check(!DecodePresence(c, n, &q), "a reserved head byte");
    memcpy(c, b, n); c[kPresenceHead + 2] = 1;
    Check(!DecodePresence(c, n, &q), "a reserved entry byte");
    memcpy(c, b, n); Put32(c, 0);
    Check(!DecodePresence(c, n, &q), "revision 0");
    memcpy(c, b, n); c[4] = 5;
    Check(!DecodePresence(c, n, &q), "count over four");
    memcpy(c, b, n); c[kPresenceHead + kPresenceEntry] = 4;
    Check(!DecodePresence(c, n, &q), "seat 4 does not exist");
    memcpy(c, b, n); c[kPresenceHead + kPresenceEntry] = 0;
    Check(!DecodePresence(c, n, &q), "a seat listed twice");
    memcpy(c, b, n); Put32(c + kPresenceHead + kPresenceEntry + 4, 1);
    Check(!DecodePresence(c, n, &q), "a generation listed twice");
    memcpy(c, b, n); Put32(c + kPresenceHead + kPresenceEntry + 4, 0);
    Check(!DecodePresence(c, n, &q), "generation 0");
    memcpy(c, b, n); c[kPresenceHead + 1] = 4;
    Check(!DecodePresence(c, n, &q), "an unknown flag");
    // the second entry drives 0x101: the third may not drive it too
    memcpy(c, b, n); Put32(c + kPresenceHead + 2 * kPresenceEntry + 8, 0x101); Put32(c + kPresenceHead + 2 * kPresenceEntry + 12, 0x101);
    Check(!DecodePresence(c, n, &q), "one unit, two drivers");
    memcpy(c, b, n); Put32(c + kPresenceHead + kPresenceEntry + 8, 0x999);
    Check(!DecodePresence(c, n, &q), "a driver must look through what it drives");
    memcpy(c, b, n); c[kPresenceHead + kPresenceEntry + 1] = PRES_STATION;
    Check(!DecodePresence(c, n, &q), "driving and at the station at once");
    memcpy(c, b, n); c[kPresenceHead + 1] = 0;
    Check(!DecodePresence(c, n, &q), "a view without driving and without the station flag (the view request is not this)");
    memcpy(c, b, n); c[kPresenceHead + 2 * kPresenceEntry + 1] = PRES_GUN; Put32(c + kPresenceHead + 2 * kPresenceEntry + 12, 0);
    Put32(c + kPresenceHead + 2 * kPresenceEntry + 8, 0);
    Check(!DecodePresence(c, n, &q), "a gun flag with nothing driven");

    Presence none;
    none.revision = 9;
    const uint16_t n0 = EncodePresence(none, b);
    Check(n0 == kPresenceHead && DecodePresence(b, n0, &q) && q.count == 0 && q.revision == 9, "an empty set (everyone left)");
}

static void ModelRules()
{
    RosterSeat r[kSeats];
    Roster(r, 1, 2, 3, 4);
    Model m;
    Presence p;
    p.revision = 10;
    p.Add(Entry(0, 1, 0, PRES_STATION));
    p.Add(Entry(1, 2, 0x101));
    p.Add(Entry(2, 3, 0x202, PRES_GUN));
    p.Add(Entry(3, 4, 0, PRES_STATION));
    Check(m.Apply(p, r, 1000) && m.shown == 4, "four players shown");
    Check(m.DriverOf(0x101) == 1 && m.DriverOf(0x202) == 2 && m.DriverOf(0x999) == -1 && m.DriverOf(0) == -1, "who drives what");
    int at[kSeats];
    Check(m.AtStation(at) == 2 && at[0] == 0 && at[1] == 3, "two look from the station, together");
    Check(m.seat[2].name == "GUESTTWO" && m.seat[2].colour.g == 230 && (m.seat[2].flags & PRES_GUN), "name, colour and gun of seat 2");

    // stale: an older or the same revision changes nothing
    Presence old;
    old.revision = 9;
    Check(!m.Apply(old, r, 1100) && m.shown == 4, "an older snapshot is ignored");
    Check(!m.Apply(p, r, 1100), "the same revision again is ignored");

    // departure: guest 2 left (the host lists three seats; the roster drops it)
    Presence d;
    d.revision = 11;
    d.Add(Entry(0, 1, 0, PRES_STATION));
    d.Add(Entry(1, 2, 0x101));
    d.Add(Entry(3, 4, 0, PRES_STATION));
    Check(m.Apply(d, r, 1200) && m.shown == 3 && !m.seat[2].on && m.DriverOf(0x202) == -1, "a leaver's mark goes with the host's next snapshot");
    Roster(r, 1, 2, 0, 4);
    m.Rebuild(r);
    Check(m.shown == 3 && !m.seat[2].on, "... and stays gone with the roster's removal");

    // a newcomer in seat 2 (new generation): nothing is shown for it until the roster names it, then seat 2's colour
    Presence nw;
    nw.revision = 12;
    nw.Add(Entry(0, 1, 0, PRES_STATION));
    nw.Add(Entry(2, 9, 0x222));
    Check(m.Apply(nw, r, 1300) && !m.seat[2].on && m.shown == 1, "the roster does not know generation 9 yet: not drawn");
    Roster(r, 1, 2, 9, 4);
    r[2].name = "NEWCOMER";
    m.Rebuild(r);
    Check(m.seat[2].on && m.seat[2].name == "NEWCOMER" && m.seat[2].colour.r == SeatColour(2).r && m.seat[2].colour.g == SeatColour(2).g,
          "the newcomer gets seat 2's colour and its own name");
    Roster(r, 1, 2, 3, 4);   // a roster that still has the leaver's generation (late)
    m.Rebuild(r);
    Check(!m.seat[2].on, "a roster with the old generation never shows the leaver's name on the newcomer's unit");

    // nothing is shown before the roster is known
    Model fresh;
    RosterSeat empty[kSeats];
    Check(fresh.Apply(p, empty, 0) && fresh.shown == 0, "no roster: nothing drawn");

    // expiry: nothing heard for longer than the limit
    Roster(r, 1, 2, 3, 4);
    Model e;
    e.Apply(p, r, 1000);
    Check(!e.Expire(1000 + kPresenceExpireMs, kPresenceExpireMs) && e.shown == 4, "within the limit: kept");
    Check(e.Expire(1001 + kPresenceExpireMs, kPresenceExpireMs) && e.shown == 0, "past the limit: nobody shown");
    Check(!e.Expire(9000, kPresenceExpireMs), "expired once only");
    Model fut;
    fut.Apply(p, r, 50000);
    Check(!fut.Expire(49000, kPresenceExpireMs) && fut.shown == 4, "a heard time ahead of now (set at a hold's end) is not a silence");
    Check(!e.Apply(old, r, 7000) && e.shown == 0, "... an older snapshot cannot come back");
    Check(e.Apply(p, r, 7000) && e.shown == 4, "the host's repeat of its current revision brings the set back");
    Check(!e.Apply(p, r, 11000) && !e.Expire(11000 + kPresenceExpireMs, kPresenceExpireMs) && e.shown == 4,
          "a repeat of the current revision keeps the set alive (it is not newer, but it is heard)");
    Presence later = p;
    later.revision = 11;
    Check(e.Apply(later, r, 12000) && e.shown == 4, "a newer snapshot is taken");

    // restart and mission end: everything goes
    e.Clear();
    Check(e.shown == 0 && e.last.revision == 0 && !e.seat[0].on, "cleared");
    Check(e.Apply(old, r, 0), "after clearing, the next mission's first snapshot is taken whatever its number");

    // revisions wrap
    Model w;
    Presence a;
    a.revision = 0xFFFFFFFFu;
    a.Add(Entry(0, 1, 0, PRES_STATION));
    Presence b2 = a;
    b2.revision = 1;
    Check(w.Apply(a, r, 0) && w.Apply(b2, r, 0), "revision 1 is newer than 0xFFFFFFFF");
}

static void Labels()
{
    const Box area = MakeBox(0, 0, 300, 200);
    Box taken[16];
    int n = 0;
    // two players close together: the second name may not cover the first name or either mark
    const Box m1 = MakeBox(100, 100, 10, 10), m2 = MakeBox(104, 104, 10, 10);
    taken[n++] = m1;
    taken[n++] = m2;
    Box l1, l2;
    Check(PlaceLabel(m1, 60, 12, area, taken, n, &l1), "first label placed");
    taken[n++] = l1;
    Check(PlaceLabel(m2, 60, 12, area, taken, n, &l2), "second label placed");
    taken[n++] = l2;
    Check(!l1.Hits(l2) && !l1.Hits(m1) && !l1.Hits(m2) && !l2.Hits(m1) && !l2.Hits(m2), "no label over another label or a mark");
    Check(l1.Inside(area) && l2.Inside(area), "inside the map");
    Check(l1.x0 >= m1.x1, "right of the mark first");

    // a unit at the map's right edge: the label goes left, still inside
    Box l3;
    const Box edge = MakeBox(290, 50, 10, 10);
    Check(PlaceLabel(edge, 60, 12, area, taken, n, &l3) && l3.Inside(area) && l3.x1 <= edge.x0, "at the right edge: on the left, inside");
    // at the top edge: a lower line
    Box l4;
    const Box top = MakeBox(20, 0, 10, 4);
    Check(PlaceLabel(top, 60, 12, area, taken, n, &l4) && l4.Inside(area) && l4.y0 >= 0, "at the top edge: inside");
    // four names at one place (everyone at the station): all placed, none overlapping
    Box st[8];
    int sn = 0;
    const Box station = MakeBox(150, 150, 16, 16);
    st[sn++] = station;
    bool all = true;
    for ( int i = 0; i < 4; i++ )
    {
        Box l;
        all = all && PlaceLabel(station, 70, 12, area, st, sn, &l);
        if ( all )
            st[sn++] = l;
    }
    bool overlap = false;
    for ( int i = 0; i < sn; i++ )
        for ( int j = i + 1; j < sn; j++ )
            overlap = overlap || st[i].Hits(st[j]);
    Check(all && !overlap, "four names at the station, stacked, none over another");
    // no room at all: not drawn rather than overlapping or outside
    Box tiny;
    Check(!PlaceLabel(MakeBox(5, 5, 4, 4), 400, 12, area, taken, 0, &tiny), "a label wider than the map is not drawn");
    Check(!PlaceLabel(m1, 0, 12, area, taken, 0, &tiny), "an empty label is not drawn");
}

static StationState Gauges(uint32_t seq)
{
    StationState s;
    s.seq = seq;
    s.stationGid = 0x500;
    s.hostTick = 1000 * seq;
    s.energy = 120000;
    s.maxEnergy = 300000;
    s.vehiclePool = 50000;
    s.beamPool = 30000;
    s.reloadPS = 450;
    s.hitSerial = 3;
    s.fill = 1 | 4;
    s.loadFlags = 4;
    s.lossFlags = 1;
    return s;
}

static void Station()
{
    uint8_t b[kStationBytes];
    EncodeStation(Gauges(5), b);
    StationState s;
    Check(DecodeStation(b, kStationBytes, &s) && s.seq == 5 && s.energy == 120000 && s.maxEnergy == 300000 && s.vehiclePool == 50000 &&
          s.beamPool == 30000 && s.reloadPS == 450 && s.hitSerial == 3 && s.fill == 5 && s.loadFlags == 4 && s.lossFlags == 1,
          "gauges read back");
    for ( size_t len = 0; len <= kStationBytes + 1; len++ )
        if ( len != kStationBytes )
            Check(!DecodeStation(b, len, &s), "a wrong length is refused");
    uint8_t c[kStationBytes];
    memcpy(c, b, sizeof(c)); c[39] = 1;
    Check(!DecodeStation(c, sizeof(c), &s), "the reserved byte");
    memcpy(c, b, sizeof(c)); Put32(c, 0);
    Check(!DecodeStation(c, sizeof(c), &s), "seq 0");
    memcpy(c, b, sizeof(c)); Put32(c + 4, 0);
    Check(!DecodeStation(c, sizeof(c), &s), "no station");
    memcpy(c, b, sizeof(c)); Put32(c + 16, 0);
    Check(!DecodeStation(c, sizeof(c), &s), "maximum 0");
    memcpy(c, b, sizeof(c)); Put32(c + 16, (uint32_t)-5);
    Check(!DecodeStation(c, sizeof(c), &s), "a negative maximum");
    memcpy(c, b, sizeof(c)); Put32(c + 16, (uint32_t)kMaxEnergy + 1);
    Check(!DecodeStation(c, sizeof(c), &s), "a maximum out of range");
    memcpy(c, b, sizeof(c)); c[36] = 16;
    Check(!DecodeStation(c, sizeof(c), &s), "an unknown fill bit");
    memcpy(c, b, sizeof(c)); c[36] = 15;
    Check(DecodeStation(c, sizeof(c), &s) && s.fill == 15, "the fill word's four bits (the station's own bit 2 too)");
    memcpy(c, b, sizeof(c)); c[38] = 2;
    Check(!DecodeStation(c, sizeof(c), &s), "an arrow on no bank");
    memcpy(c, b, sizeof(c)); c[37] = 1;
    Check(!DecodeStation(c, sizeof(c), &s), "load and loss on the same bank");
    // clamping
    StationState big = Gauges(6);
    big.energy = 999999999;
    big.vehiclePool = -7;
    big.beamPool = 400000;
    big.reloadPS = -1;
    EncodeStation(big, b);
    Check(DecodeStation(b, kStationBytes, &s) && s.energy == 300000 && s.vehiclePool == 0 && s.beamPool == 300000 && s.reloadPS == 0,
          "values clamped into 0..maximum (zero and full pools)");

    // sequencing and the flash
    StationInbox in;
    Check(in.Take(Gauges(5), 100) && !in.Flash(100), "the first state is taken; its hit serial only starts the count");
    Check(!in.Take(Gauges(4), 110) && in.held.seq == 5, "an older state is ignored (no rewind)");
    Check(!in.Take(Gauges(5), 110), "the same state again is ignored");
    StationState other = Gauges(9);
    other.stationGid = 0x777;
    Check(!in.Take(other, 110), "another station's state is ignored");
    StationState hit = Gauges(6);
    hit.hitSerial = 4;
    Check(in.Take(hit, 200) && in.Flash(200) && in.Flash(200 + kFlashMs - 1) && !in.Flash(200 + kFlashMs), "a new hit flashes for 450 ms");
    StationState same = Gauges(7);
    same.hitSerial = 4;
    Check(in.Take(same, 1000) && !in.Flash(1000), "the same hit serial again: no new flash");
    StationState late = Gauges(3);
    late.hitSerial = 99;
    Check(!in.Take(late, 1000) && !in.Flash(1000), "a late state with another hit serial neither rewinds nor flashes");
    in.Clear();
    Check(!in.have && in.Take(Gauges(1), 0), "after the mission: the next mission's first state is taken");
}

static StationEvent Ev(uint32_t seq, uint32_t tick, uint16_t id = 11)
{
    StationEvent e;
    e.seq = seq;
    e.hostTick = tick;
    e.stationGid = 0x500;
    e.unitGid = 0x101;
    e.id = id;
    e.priority = 80;
    e.arg[0] = 20000;
    return e;
}

static void Log()
{
    uint8_t b[kLogBytes];
    EncodeLog(Ev(3, 5000, 13), b);
    StationEvent e;
    Check(DecodeLog(b, kLogBytes, &e) && e.seq == 3 && e.hostTick == 5000 && e.id == 13 && e.priority == 80 && e.unitGid == 0x101 &&
          e.arg[0] == 20000, "message read back");
    for ( size_t len = 0; len <= kLogBytes + 1; len++ )
        if ( len != kLogBytes )
            Check(!DecodeLog(b, len, &e), "a wrong length is refused");
    uint8_t c[kLogBytes];
    memcpy(c, b, sizeof(c)); c[19] = 1;
    Check(!DecodeLog(c, sizeof(c), &e), "the reserved byte");
    memcpy(c, b, sizeof(c)); Put32(c, 0);
    Check(!DecodeLog(c, sizeof(c), &e), "seq 0");
    memcpy(c, b, sizeof(c)); Put32(c + 8, 0);
    Check(!DecodeLog(c, sizeof(c), &e), "no station");
    memcpy(c, b, sizeof(c)); c[18] = kMaxPriority + 1;
    Check(!DecodeLog(c, sizeof(c), &e), "a priority out of range");
    const uint16_t bad[] = {0, 20, 30, 36, 39, 41, 93, 65535};
    for ( uint16_t id : bad )
    {
        memcpy(c, b, sizeof(c));
        Put16(c + 16, id);
        Check(!DecodeLog(c, sizeof(c), &e), "a message id a station does not place");
    }
    const uint16_t good[] = {1, 6, 7, 11, 12, 13, 19, 31, 35, 40};
    for ( uint16_t id : good )
    {
        memcpy(c, b, sizeof(c));
        Put16(c + 16, id);
        Check(DecodeLog(c, sizeof(c), &e) && e.id == id, "a station's message id");
    }

    // the ordered stream
    LogStream st;
    StationEvent o;
    bool late = false;
    Check(st.Put(Ev(1, 1000), 0x500, 0) == LV_HELD && st.Take(0, &o, &late) && o.seq == 1 && !late, "in order: shown at once");
    Check(st.Put(Ev(1, 1000), 0x500, 10) == LV_REPEAT, "a repeat of a shown number is dropped");
    Check(st.Put(Ev(9, 1000), 0x777, 10) == LV_STATION, "another station's message is dropped");
    // out of order: 3 arrives before 2 (a retried 2 comes after it)
    Check(st.Put(Ev(3, 1200), 0x500, 100) == LV_HELD && !st.Take(100, &o, &late), "3 before 2: 3 waits");
    Check(st.Put(Ev(3, 1200), 0x500, 150) == LV_REPEAT, "a repeat of a waiting number is dropped");
    Check(st.Put(Ev(2, 1100), 0x500, 300) == LV_HELD, "2 arrives (its retry)");
    Check(st.Take(300, &o, &late) && o.seq == 2 && st.Take(300, &o, &late) && o.seq == 3 && !st.Take(300, &o, &late),
          "the gap is recovered: 2 then 3, nothing lost, nothing doubled");
    // a gap that never fills: passed after kGapMs, nothing after it is lost
    Check(st.Put(Ev(6, 1500), 0x500, 1000) == LV_HELD && st.Put(Ev(5, 1450), 0x500, 1000) == LV_HELD, "5 and 6 wait for 4");
    Check(!st.Take(1000 + kGapMs - 1, &o, &late), "4 is waited for");
    Check(st.Take(1000 + kGapMs, &o, &late) && o.seq == 5 && st.Take(1000 + kGapMs, &o, &late) && o.seq == 6 && st.passed == 1,
          "after the wait the gap is passed: 5, 6 shown in order, one number passed");
    Check(st.Put(Ev(4, 1400), 0x500, 5000) == LV_REPEAT, "the passed number arriving later is not shown out of order");
    // late: far behind the host's newest time -> text only
    st.NoteTick(30000);
    Check(st.Put(Ev(7, 30000 - kLogLateMs - 1), 0x500, 6000) == LV_HELD && st.Take(6000, &o, &late) && o.seq == 7 && late,
          "a late message is still shown, as text in the log only");
    Check(st.Put(Ev(8, 30000 - kLogLateMs), 0x500, 6000) == LV_HELD && st.Take(6000, &o, &late) && !late, "at the limit: spoken");
    // flood: far more than the store holds, in reverse order within blocks; bounded, every number shown once in order
    LogStream f;
    uint32_t want = 1, shown = 0;
    bool order = true;
    for ( uint32_t blk = 0; blk < 20; blk++ )
        for ( int k = 9; k >= 0; k-- )
        {
            while ( f.Over() && f.Take(0, &o, &late, true) )
            {
                order = order && o.seq == want;
                want = o.seq + 1;
                shown++;
            }
            f.Put(Ev(blk * 10 + k + 1, 100), 0x500, 0);
            while ( f.Over() && f.Take(0, &o, &late, true) )
            {
                order = order && o.seq == want;
                want = o.seq + 1;
                shown++;
            }
            Check(f.count <= LogStream::kHold, "the store stays bounded");
        }
    while ( f.Take(0, &o, &late, true) )
    {
        order = order && o.seq == want;
        want = o.seq + 1;
        shown++;
    }
    Check(order && shown == 200 && f.passed == 0, "a flood of 200 in scrambled blocks: all 200 shown once, in order");
    // a guest whose first numbers never came (dropped before it knew the mission): passed after the wait
    LogStream g;
    Check(g.Put(Ev(4, 100), 0x500, 0) == LV_HELD && !g.Take(10, &o, &late) && g.Take(kGapMs, &o, &late) && o.seq == 4 && g.passed == 3,
          "the first message being number 4: shown after the wait, 1..3 passed");
    g.Clear();
    Check(g.next == 1 && g.count == 0, "cleared at the mission's end and restart");
}

static void Gauges2()
{
    StationInbox in;
    Check(!in.Fresh(0), "nothing taken: the world's own values");
    in.Take(Gauges(5), 1000);
    Check(in.Fresh(1000 + kGaugeStaleMs) && !in.Fresh(1001 + kGaugeStaleMs), "fresh for 1.5 s, then the world's own values");
    in.Take(Gauges(6), 3000);
    in.Refresh(3000);
    Check(!in.Fresh(3000), "a world refresh: the world's own values until the next state");
    Check(!in.Take(Gauges(6), 3100) && !in.Take(Gauges(4), 3100) && !in.Fresh(3100),
          "... and the watermark stays: a delayed older state cannot bring old values back");
    // a newer number sampled before the refresh (host time 6000 + 0 ms since it came) is fenced off
    StationState pre = Gauges(7);
    pre.hostTick = 6000;
    Check(!in.Take(pre, 3200) && !in.Fresh(3200), "a state sampled before the refresh is not taken after it");
    StationState post = Gauges(8);
    post.hostTick = 6500;
    Check(in.Take(post, 3300) && in.Fresh(3300) && in.held.seq == 8, "a state sampled after the refresh is shown again");
    // the shared hold: an already stale state does not come back for the hold; a fresh one keeps only what it had left
    StationInbox h;
    h.Take(Gauges(1), 1000);
    h.Hold(1000 + kGaugeStaleMs + 200);
    Check(!h.Fresh(1000 + kGaugeStaleMs + 300) && !h.Fresh(99000), "stale at the hold's start: the world's values through the hold");
    h.Resume(100000);
    Check(!h.Fresh(100000), "... and still stale after it");
    StationInbox k;
    k.Take(Gauges(1), 1000);
    k.Hold(2000);   // 1000 of 1500 used, 500 left
    Check(k.Fresh(50000), "fresh at the hold's start: shown through the hold however long");
    k.Resume(60000);
    Check(k.Fresh(60499) && !k.Fresh(60501), "after the hold: only the 500 ms it had left");
    StationInbox m2;
    m2.Take(Gauges(1), 1000);
    m2.Hold(1100);
    Check(m2.Take(Gauges(2), 1200) && m2.Fresh(90000), "a state arriving during the hold is shown");
    in.heardMs = 9000;
    Check(in.Fresh(8000), "a heard time ahead of now counts as fresh");
}

static void Waiting()
{
    Presence p;
    PresenceEntry w;
    w.seat = 2;
    w.generation = 3;
    w.flags = PRES_WAITING;
    Check(p.Add(w), "a waiting seat: no unit, no place");
    PresenceEntry bad = w;
    bad.seat = 1;
    bad.generation = 4;
    bad.viewGid = 0x500;
    Check(!p.Add(bad), "waiting with a place is refused");
    bad.viewGid = 0;
    bad.flags = PRES_WAITING | PRES_STATION;
    Check(!p.Add(bad), "waiting and at the station at once is refused");
    RosterSeat r[kSeats];
    Roster(r, 1, 2, 3, 4);
    Model m;
    p.revision = 1;
    m.Apply(p, r, 0);
    int at[kSeats];
    Check(m.seat[2].on && m.AtStation(at) == 0 && m.DriverOf(0x500) == -1, "a waiting player is named but placed nowhere");
    uint8_t b[kPresenceMax];
    Presence q;
    Check(DecodePresence(b, EncodePresence(p, b), &q) && q.e[0].flags == PRES_WAITING, "waiting read back");
}

static void Layout()
{
    // 3D: two units at the same screen spot, the sight reserved
    const Box screen = MakeBox(0, 0, 1024, 768);
    Box taken[16];
    int n = 0;
    taken[n++] = MakeBox(512 - 143, 384 - 153, 286, 307);   // the sight
    taken[n++] = MakeBox(600, 100, 20, 40);                 // the arrows of both units (one spot)
    Box a, b;
    Check(PlaceNear(610, 100, 120, 80, 14, screen, taken, n, &a), "first name placed");
    taken[n++] = a;
    Check(PlaceNear(610, 100, 120, 80, 14, screen, taken, n, &b), "second name at the same spot placed");
    taken[n++] = b;
    Check(!a.Hits(b) && !a.Hits(taken[1]) && !b.Hits(taken[1]) && !a.Hits(taken[0]) && !b.Hits(taken[0]),
          "two units at one spot: the names neither overlap nor cover the arrows or the sight");
    // a unit right at the reticle: its name goes outside the sight or is left out, never over it
    Box c;
    const bool placed = PlaceNear(512, 380, 60, 90, 14, screen, taken, n, &c);
    Check(!placed || !c.Hits(taken[0]), "a name at the reticle never covers the sight");
    // a narrow map with the buttons: the label avoids them, a long name falls back to a shorter form
    const Box area = MakeBox(2, 2, 116, 96);
    Box mt[8];
    int mn = 0;
    mt[mn++] = MakeBox(2, 80, 70, 18);   // the buttons (bottom left)
    const Box mark = MakeBox(30, 70, 9, 9);
    mt[mn++] = mark;
    std::string forms[4];
    const int nf = ShortForms("ABCDEFGHIJKLMNOPQRST", forms);
    Check(nf == 4 && forms[0].size() == 20 && forms[1] == "ABCDEFGH." && forms[2] == "ABCD." && forms[3] == "A",
          "a 20-character callsign: whole, 8 + dot, 4 + dot, first letter");
    std::string f8[4];
    ShortForms("GUESTONE", f8);
    Check(f8[0] == "GUESTONE" && f8[1] == "GUESTONE" && f8[2] == "GUES." && f8[3] == "G", "an 8-letter name keeps itself at the 8-cut level");
    std::string f1[4];
    ShortForms("Q", f1);
    Check(f1[0] == "Q" && f1[3] == "Q", "a one-letter name at every level");
    int chosen = -1;
    Box lb;
    for ( int f = 0; f < nf && chosen < 0; f++ )
        if ( PlaceLabel(mark, 7 * (int)forms[f].size() + 6, 12, area, mt, mn, &lb) )
            chosen = f;
    Check(chosen > 0 && lb.Inside(area) && !lb.Hits(mt[0]), "narrow map: a shortened name is placed, inside, off the buttons");
    // UTF-8: cut at character boundaries only
    const std::string ru = "\xd0\x9f\xd0\xb8\xd0\xbb\xd0\xbe\xd1\x82\xd0\x90\xd0\x91\xd0\x92\xd0\x93\xd0\x94";   // 10 Cyrillic letters
    std::string rf[4];
    ShortForms(ru, rf);
    Check(rf[1].size() == 8 * 2 + 1 && rf[3].size() == 2, "Cyrillic: 8 letters (16 bytes) + dot, first letter whole");
    Check(Utf8Prefix("\xe3\x83\x86\xe3\x82\xb9", 1) == 3 && Utf8Prefix("ab\xe3\x83", 3) == 2, "Japanese: whole characters; a broken one ends it");
    // the station row: three occupants share the room, none is starved by the first
    const int w3[3][4] = {{180, 120, 80, 20}, {150, 100, 70, 18}, {160, 110, 75, 19}};
    const int f3[3] = {4, 4, 4};
    int ch[3];
    const int end = ShareRow(w3, f3, 3, 40, 300, 8, ch);
    Check(ch[0] >= 0 && ch[1] >= 0 && ch[2] >= 0 && end - 8 <= 300, "three in the station row: all three shown, within the row");
    // two guns: the first's equal share is too small for its middle form, the second uses little: the first grows
    const int g2[2][4] = {{140, 100, 30, 0}, {150, 95, 35, 0}};
    const int gf[2] = {3, 3};
    int gc[2];
    const int ge = ShareRow(g2, gf, 2, 0, 210, 10, gc);
    Check(gc[0] == 1 && gc[1] == 1 && ge - 10 <= 210, "two guns in a 210-wide row: both shortened the same way (not one initial, one long)");
    const int g3[2][4] = {{140, 100, 30, 0}, {60, 45, 35, 0}};
    ShareRow(g3, gf, 2, 0, 210, 10, gc);
    Check(gc[0] == 0 && gc[1] == 0, "a short second name: the first may then be whole");
    const int tight[3][4] = {{60, 50, 40, 12}, {60, 50, 40, 12}, {60, 50, 40, 12}};
    const int tf[3] = {4, 4, 4};
    int tc[3];
    const int te = ShareRow(tight, tf, 3, 0, 30, 4, tc);
    Check((tc[0] >= 0) + (tc[1] >= 0) + (tc[2] >= 0) == 2 && te - 4 <= 30, "no room for three first letters: two shown, nothing overflows");
    const int wide[3][4] = {{40, 30, 20, 10}, {40, 30, 20, 10}, {40, 30, 20, 10}};
    ShareRow(wide, f3, 3, 40, 300, 8, ch);
    Check(ch[0] == 0 && ch[1] == 0 && ch[2] == 0, "room enough: every name whole");
}


static void Stream2()
{
    StationEvent o;
    bool q = false;
    // the full store with 2..33 waiting, then 1 arrives: 1 is shown first, nothing is passed or lost
    LogStream f;
    for ( uint32_t n = 2; n <= 33; n++ )
        f.Put(Ev(n, 100), 0x500, 0);
    Check(!f.Over() && f.count == LogStream::kHold, "2..33 waiting: full, not over");
    uint32_t a = 0, b = 0, since = 0;
    Check(f.Missing(&a, &b, &since) && a == 1 && b == 1, "the stream misses number 1");
    Check(f.Put(Ev(1, 90), 0x500, 10) == LV_HELD && f.Over(), "1 goes in before anything is passed");
    Check(f.Take(10, &o, &q, true) && o.seq == 1 && f.passed == 0, "1 is shown first; nothing passed");
    uint32_t want = 2;
    bool ok = true;
    while ( f.Take(10, &o, &q) )
    {
        ok = ok && o.seq == want;
        want++;
    }
    Check(ok && want == 34 && f.passed == 0, "then 2..33 in order, none lost");
    // a gap: missing numbers asked for (at most 32)
    LogStream g;
    g.Put(Ev(1, 0), 0x500, 0);
    g.Take(0, &o, &q);
    g.Put(Ev(50, 0), 0x500, 100);
    Check(g.Missing(&a, &b, &since) && a == 2 && b == 33 && since == 100, "a gap of 48: asked 2..33 (32 at most), since it was seen");
    // quiet: tagged when it arrived during a hold; MarkQuiet at the hold's end
    LogStream h;
    h.Put(Ev(1, 0), 0x500, 0, true);
    Check(h.Take(0, &o, &q) && q, "a message that arrived during a hold is quiet");
    h.Put(Ev(3, 0), 0x500, 0);
    h.MarkQuiet();
    h.Put(Ev(2, 0), 0x500, 10);
    Check(h.Take(10, &o, &q) && o.seq == 2 && !q && h.Take(10, &o, &q) && o.seq == 3 && q,
          "pending at the hold's end: quiet; one arriving after it: spoken; still in order");
    // the host's history and the ask
    LogHistory hist;
    for ( uint32_t n = 1; n <= 80; n++ )
        hist.Add(Ev(n, n * 10));
    StationEvent e;
    Check(hist.Find(80, &e) && e.seq == 80 && hist.Find(17, &e) && !hist.Find(16, &e) && !hist.Find(81, &e) && !hist.Find(0, &e),
          "the history keeps the last 64 numbers");
    Check(hist.Oldest() == 17, "the oldest kept number");
    uint8_t ab[kLogAskBytes];
    EncodeLogAsk(20, 23, ab);
    uint32_t x = 0, y = 0;
    Check(DecodeLogAsk(ab, kLogAskBytes, &x, &y) && x == 20 && y == 23, "ask read back");
    Check(!DecodeLogAsk(ab, kLogAskBytes - 1, &x, &y), "an ask of the wrong length");
    EncodeLogAsk(20, 60, ab);
    Check(!DecodeLogAsk(ab, kLogAskBytes, &x, &y), "an ask for more than 32 numbers");
    EncodeLogAsk(0, 3, ab);
    Check(!DecodeLogAsk(ab, kLogAskBytes, &x, &y), "an ask from number 0");
    EncodeLogAsk(9, 5, ab);
    Check(!DecodeLogAsk(ab, kLogAskBytes, &x, &y), "an ask backwards");
    // one dropped datagram: the guest asks, the host's history answers inside the gap's wait
    LogStream s2;
    s2.Put(Ev(1, 0), 0x500, 0);
    s2.Take(0, &o, &q);
    s2.Put(Ev(3, 0), 0x500, 100);   // 2 was lost
    Check(s2.Missing(&a, &b, &since) && a == 2 && b == 2 && 100 + kAskFirstMs < 100 + kGapMs, "2 is asked for before the wait ends");
    s2.Put(Ev(2, 0), 0x500, 100 + kAskFirstMs + 40);   // the resend from the history
    Check(s2.Take(500, &o, &q) && o.seq == 2 && s2.Take(500, &o, &q) && o.seq == 3 && s2.passed == 0, "recovered: 2 then 3, none passed");
}

static void Fill()
{
    FillBanks f;
    // the host shows bank 4 on (another player turned it on); the guest's screen shows it on and clicks: off
    Check(f.Effective(1 | 4 | 8, true, 1 | 8) == 13, "the screen follows the host's fresh state");
    f.Click(4, false, 1000);
    Check(f.Effective(1 | 4 | 8, true, 13) == 9, "the clicked bank shows the clicked value at once");
    Check(f.Effective(1 | 4 | 8, true, 1 | 4 | 8) == 9, "an older update still showing the bank on does not undo the click");
    f.Reflect(1 | 4 | 8, 1500);
    Check((f.mask & 4) && f.Effective(13, true, 13) == 9, "the host has not taken it yet: still pending");
    f.Reflect(1 | 8, 1700);
    Check(!(f.mask & 4) && f.Effective(9, true, 13) == 9, "the host shows it: no longer pending, the host's value");
    f.Click(8, true, 2000);
    f.Reflect(1, 2000 + kFillPendingMs + 1);
    Check(!(f.mask & 8), "a click the host never shows gives up after its time");
    Check(f.Effective(5, false, 13) == 13, "no fresh host state: the station's own value");
}

static void Voice()
{
    VoiceTrack v;
    Check(!v.MustMove(true, false), "no relayed unit voice: nothing to move");
    v.gid = 0x101;
    Check(!v.MustMove(true, true) && v.gid == 0x101, "the unit still there and held: kept");
    Check(v.MustMove(true, false) && v.gid == 0, "the unit gone or replaced while speaking: moves to the station (and the VR pan with it)");
    v.gid = 0x102;
    Check(!v.MustMove(false, false) && v.gid == 0, "the voice ended: nothing to move, the track is cleared");
}

static void Names2()
{
    std::string names[kSeats] = {"HOSTMINI", "GUESTONE", "GUESTTWO", ""};
    bool on[kSeats] = {true, true, true, false};
    std::string forms[kSeats][4];
    for ( int i = 0; i < kSeats; i++ )
        ShortForms(names[i], forms[i]);
    Distinguish(forms, names, on);
    Check(forms[1][2] != forms[2][2] && forms[1][3] != forms[2][3], "GUESTONE and GUESTTWO stay apart when cut short");
    Check(forms[1][2] == "GUES.E" && forms[2][2] == "GUES.O" && forms[1][3] == "GE" && forms[2][3] == "GO", "by their last letters");
    Check(forms[0][2] == "HOST." && forms[0][3] == "H", "a name without a clash keeps its short forms");
    Check(forms[1][0] == "GUESTONE" && forms[1][1] == "GUESTONE", "whole names are left as they are");
    std::string twins[kSeats] = {"ALPHA1", "ALPHA1X1", "", ""};
    bool on2[kSeats] = {true, true, false, false};
    std::string f2[kSeats][4];
    ShortForms(twins[0], f2[0]);
    ShortForms(twins[1], f2[1]);
    Distinguish(f2, twins, on2);
    Check(f2[0][2] != f2[1][2] && f2[0][3] != f2[1][3], "names ending alike: the seat number tells them apart");
    // a wingmate straight ahead: the sight covers every nearby place; its name goes just outside it, within reach
    const Box screen = MakeBox(0, 0, 1024, 768);
    Box taken[4];
    taken[0] = MakeBox(512 - 154, 384 - 154, 308, 308);   // the sight around the middle
    taken[1] = MakeBox(504, 311, 16, 35);                 // the wingmate's arrow
    Box b;
    Check(!PlaceNear(512, 311, 90, 80, 16, screen, taken, 2, &b), "straight ahead: no place near the arrow (all inside the sight)");
    Check(PlaceAtEdge(512, 311, 80, 16, 192, screen, taken, 2, &b) && !b.Hits(taken[0]) && !b.Hits(taken[1]) && b.Inside(screen),
          "at the sight's nearest edge, clear of the sight and the arrow");
    Check(b.y1 <= 384 - 154, "above the sight (its nearest edge to the arrow)");
    Check(!PlaceAtEdge(512, 311, 80, 16, 10, screen, taken, 2, &b), "nothing within a short reach: the arrow stays alone");
}

// a joiner's tactical state (src/join_run_net.h extension kJoinExt): as encoded, and every malformed form refused
static void JoinState()
{
    JoinSnapshot j;
    j.startId = 0x00ABCD02u;
    j.nextLogSeq = 41;
    j.rosterRevision = 7;
    j.held = true;
    PresenceEntry e;
    e.seat = 0;
    e.generation = 1;
    e.viewGid = 0x01001234u;
    e.flags = PRES_STATION;
    j.presence.Add(e);
    j.presence.revision = 9;
    j.station.seq = 33;
    j.station.stationGid = 0x01001234u;
    j.station.hostTick = 600000;
    j.station.maxEnergy = 50000;
    j.station.energy = 40000;
    j.station.hitSerial = 5;
    for ( int i = 0; i < 3; i++ )
    {
        j.history[i].seq = 37 + (uint32_t)i;
        j.history[i].stationGid = 0x01001234u;
        j.history[i].hostTick = 500000 + 1000 * (uint32_t)i;
        j.history[i].id = 13;
        j.history[i].priority = 50;
    }
    j.historyCount = 3;
    const std::vector<uint8_t> b = EncodeJoin(j);
    JoinSnapshot o;
    Check(DecodeJoin(b.data(), b.size(), &o) && o.startId == j.startId && o.nextLogSeq == 41 && o.rosterRevision == 7 && o.held &&
          o.presence.revision == 9 && o.presence.count == 1 && o.station.seq == 33 && o.station.hitSerial == 5 && o.historyCount == 3 &&
          o.history[2].seq == 39, "join state: as encoded");
    std::vector<uint8_t> x = b;
    x.pop_back();
    Check(!DecodeJoin(x.data(), x.size(), &o), "join state: a length its parts do not fill refused");
    x = b;
    x[12] = 2;
    Check(!DecodeJoin(x.data(), x.size(), &o), "join state: a hold flag past 1 refused");
    JoinSnapshot k = j;
    k.history[1].seq = 37;
    x = EncodeJoin(k);
    Check(!DecodeJoin(x.data(), x.size(), &o), "join state: history out of order refused");
    k = j;
    k.nextLogSeq = 39;
    x = EncodeJoin(k);
    Check(!DecodeJoin(x.data(), x.size(), &o), "join state: history not below the next number refused");
    k = j;
    k.station = StationState();
    k.historyCount = 0;
    k.presence = Presence();
    x = EncodeJoin(k);
    Check(DecodeJoin(x.data(), x.size(), &o) && !o.station.stationGid && !o.presence.revision && o.historyCount == 0,
          "join state: nothing sent yet (no presence, no station state, no history) is valid");
    x = b;
    x[0] = x[1] = x[2] = x[3] = 0;
    Check(!DecodeJoin(x.data(), x.size(), &o), "join state: start id 0 refused");
}

int main()
{
    JoinState();
    Colours();
    ColourBlindSafe();
    PresenceCodec();
    ModelRules();
    Labels();
    Station();
    Log();
    Gauges2();
    Waiting();
    Layout();
    Stream2();
    Fill();
    Voice();
    Names2();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
