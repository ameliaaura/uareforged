// Pings in a shared-station mission (src/coop_ping.h): both codecs and every refusal, the smart kind, the host's checks
// (outside the map, a dead or unseen target, no seat, a flood), the board and the edge arrow. No engine.
//   c++ -std=c++14 -Wall -Isrc tests/coop_ping_test.cpp -o coop_ping_test
#include "coop_ping.h"

#include <cmath>
#include <cstdio>
#include <string>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

using namespace CoopPing;

static void Kinds()
{
    Check(Classify(SIDE_ENEMY, SIDE_NONE) == PK_ATTACK, "enemy unit: attack");
    Check(Classify(SIDE_OURS, SIDE_NONE) == PK_HELP, "own unit: help");
    Check(Classify(SIDE_NONE, SIDE_NONE) == PK_LOOK, "nothing: look");
    Check(Classify(SIDE_NONE, SIDE_ENEMY) == PK_ATTACK, "enemy building: attack");
    Check(Classify(SIDE_NONE, SIDE_OURS) == PK_HELP, "own building: help");
    Check(Classify(SIDE_OURS, SIDE_ENEMY) == PK_HELP, "own unit on an enemy building: the unit wins");
    Check(Classify(SIDE_ENEMY, SIDE_OURS) == PK_ATTACK, "enemy unit in our sector: the unit wins");
    Check(std::string(KindName(PK_ATTACK)) == "attack" && std::string(KindName(9)) == "?", "kind names");
}

static void AskCodec()
{
    Ask a;
    a.number = 7;
    a.source = SRC_VIEW;
    a.x = 1234.5f;
    a.z = -6000.25f;
    a.unit = 0x1234;
    uint8_t b[kAskBytes];
    EncodeAsk(a, b);
    Ask o;
    Check(DecodeAsk(b, kAskBytes, &o) && o.number == 7 && o.source == SRC_VIEW && o.x == 1234.5f && o.z == -6000.25f && o.unit == 0x1234,
          "ask round trip");
    Check(!DecodeAsk(b, kAskBytes - 1, &o), "ask: short");
    Check(!DecodeAsk(b, kAskBytes + 1, &o), "ask: long");
    Check(!DecodeAsk(nullptr, kAskBytes, &o), "ask: no bytes");
    uint8_t c[kAskBytes];
    memcpy(c, b, kAskBytes); Put32(c, 0);
    Check(!DecodeAsk(c, kAskBytes, &o), "ask: number 0");
    memcpy(c, b, kAskBytes); c[4] = SRC_COUNT;
    Check(!DecodeAsk(c, kAskBytes, &o), "ask: unknown source");
    for ( int i = 5; i < 8; i++ )
    {
        memcpy(c, b, kAskBytes); c[i] = 1;
        Check(!DecodeAsk(c, kAskBytes, &o), "ask: reserved byte " + std::to_string(i));
    }
    memcpy(c, b, kAskBytes); PutF(c + 8, NAN);
    Check(!DecodeAsk(c, kAskBytes, &o), "ask: x not a number");
    memcpy(c, b, kAskBytes); PutF(c + 12, INFINITY);
    Check(!DecodeAsk(c, kAskBytes, &o), "ask: z infinite");
    memcpy(c, b, kAskBytes); PutF(c + 8, 3e9f);
    Check(!DecodeAsk(c, kAskBytes, &o), "ask: x huge");
    o.number = 99;
    memcpy(c, b, kAskBytes); Put32(c, 0);
    DecodeAsk(c, kAskBytes, &o);
    Check(o.number == 99, "ask: a refused one leaves the output alone");
}

static void PingCodec()
{
    Ping p;
    p.serial = 5;
    p.seat = 3;
    p.kind = PK_ATTACK;
    p.source = SRC_MAP;
    p.generation = 11;
    p.x = 2400.0f;
    p.z = -3600.0f;
    p.unit = 0x55;
    p.hostMs = 123456;
    uint8_t b[kPingBytes];
    EncodePing(p, b);
    Ping o;
    Check(DecodePing(b, kPingBytes, &o) && o.serial == 5 && o.seat == 3 && o.kind == PK_ATTACK && o.source == SRC_MAP &&
          o.generation == 11 && o.x == 2400.0f && o.z == -3600.0f && o.unit == 0x55 && o.hostMs == 123456, "ping round trip");
    Check(!DecodePing(b, kPingBytes - 1, &o), "ping: short");
    Check(!DecodePing(b, kPingBytes + 4, &o), "ping: long");
    uint8_t c[kPingBytes];
    memcpy(c, b, kPingBytes); Put32(c, 0);
    Check(!DecodePing(c, kPingBytes, &o), "ping: serial 0");
    memcpy(c, b, kPingBytes); c[4] = 4;
    Check(!DecodePing(c, kPingBytes, &o), "ping: seat 4 (wrong seat)");
    memcpy(c, b, kPingBytes); c[5] = PK_COUNT;
    Check(!DecodePing(c, kPingBytes, &o), "ping: unknown kind");
    memcpy(c, b, kPingBytes); c[6] = SRC_COUNT;
    Check(!DecodePing(c, kPingBytes, &o), "ping: unknown source");
    memcpy(c, b, kPingBytes); c[7] = 1;
    Check(!DecodePing(c, kPingBytes, &o), "ping: reserved byte");
    memcpy(c, b, kPingBytes); Put32(c + 8, 0);
    Check(!DecodePing(c, kPingBytes, &o), "ping: generation 0");
    memcpy(c, b, kPingBytes); PutF(c + 16, NAN);
    Check(!DecodePing(c, kPingBytes, &o), "ping: z not a number");
    memcpy(c, b, kPingBytes); c[5] = PK_LOOK;
    Check(!DecodePing(c, kPingBytes, &o), "ping: a look ping that names a unit");
    memcpy(c, b, kPingBytes); c[5] = PK_LOOK; Put32(c + 20, 0);
    Check(DecodePing(c, kPingBytes, &o) && o.kind == PK_LOOK && o.unit == 0, "ping: a look ping without a unit");
    memcpy(c, b, kPingBytes); c[5] = PK_HELP; Put32(c + 20, 0);
    Check(DecodePing(c, kPingBytes, &o) && o.kind == PK_HELP, "ping: help at a building (no unit)");
}

static Facts Good()
{
    Facts f;
    f.seated = true;
    f.x = 6000.0f;
    f.z = -6000.0f;
    f.width = 12000.0f;
    f.height = 12000.0f;
    return f;
}

static void HostChecks()
{
    RateWindow r;
    Check(Check(Good(), r, 1000) == V_OK, "a good look ping");
    Facts f = Good();
    f.seated = false;
    Check(Check(f, r, 1000) == V_NO_SEAT, "no seat (wrong seat)");
    f = Good(); f.x = -1.0f;
    Check(Check(f, r, 1000) == V_NOT_IN_MAP, "left of the map");
    f = Good(); f.x = 12000.5f;
    Check(Check(f, r, 1000) == V_NOT_IN_MAP, "right of the map");
    f = Good(); f.z = 0.5f;
    Check(Check(f, r, 1000) == V_NOT_IN_MAP, "above the map");
    f = Good(); f.z = -12001.0f;
    Check(Check(f, r, 1000) == V_NOT_IN_MAP, "below the map");
    f = Good(); f.x = 0.0f; f.z = 0.0f;
    Check(Check(f, r, 1000) == V_OK, "the corner is inside");
    f = Good(); f.width = 0.0f;
    Check(Check(f, r, 1000) == V_NOT_IN_MAP, "no map loaded");
    f = Good(); f.unit = 9; f.unitAlive = false; f.unitSeen = true;
    Check(Check(f, r, 1000) == V_TARGET_GONE, "a dead target");
    f = Good(); f.unit = 9; f.unitAlive = true; f.unitSeen = false;
    Check(Check(f, r, 1000) == V_TARGET_UNSEEN, "an unseen target");
    f = Good(); f.unit = 9; f.unitAlive = true; f.unitSeen = true;
    Check(Check(f, r, 1000) == V_OK, "a live, seen target");
    // the host sends the unit's own place: it is checked against the map too, before the rate is used
    RateWindow r2;
    f = Good(); f.unit = 9; f.unitAlive = true; f.unitSeen = true; f.unitX = 900000000.0f; f.unitZ = -100.0f;
    Check(Check(f, r2, 1000) == V_NOT_IN_MAP, "a target whose own place is outside the map");
    f = Good(); f.unit = 9; f.unitAlive = true; f.unitSeen = true; f.unitX = 100.0f; f.unitZ = 50.0f;
    Check(Check(f, r2, 1000) == V_NOT_IN_MAP, "a target just above the map");
    f = Good(); f.unit = 9; f.unitAlive = true; f.unitSeen = true; f.unitX = 11000.0f; f.unitZ = -11000.0f;
    Check(Check(f, r2, 1000) == V_OK && r2.n == 1, "a target inside the map, the requested place elsewhere inside: ok, one use");
    Check(r2.n == 1, "the refusals above used none of the seat's allowance");
    Check(std::string(VerdictName(V_TOO_FAST)) == "too fast", "verdict names");
}

static void GuestChecks()
{
    const float W = 12000.0f, H = 12000.0f;
    Ping p;
    p.serial = 5;
    p.seat = 0;
    p.generation = 3;
    p.x = 6000.0f;
    p.z = -6000.0f;
    Check(GuestCheck(p, 3, W, H) == G_OK, "guest: a ping inside the map from the seat's player");
    Ping o = p;
    o.x = 900000000.0f;
    o.z = -100.0f;
    Check(GuestCheck(o, 3, W, H) == G_NOT_IN_MAP, "guest: a place far right of the map is not shown");
    o = p; o.x = -1.0f;
    Check(GuestCheck(o, 3, W, H) == G_NOT_IN_MAP, "guest: left of the map");
    o = p; o.z = 10.0f;
    Check(GuestCheck(o, 3, W, H) == G_NOT_IN_MAP, "guest: above the map");
    o = p; o.z = -12000.5f;
    Check(GuestCheck(o, 3, W, H) == G_NOT_IN_MAP, "guest: below the map");
    Check(GuestCheck(p, 3, 0.0f, 0.0f) == G_NOT_IN_MAP, "guest: no map loaded");
    o = p; o.x = W; o.z = -H;
    Check(GuestCheck(o, 3, W, H) == G_OK, "guest: the far corner is inside");
    Check(GuestCheck(p, 4, W, H) == G_OTHER_PLAYER, "guest: the seat changed hands");
    Check(GuestCheck(p, 0, W, H) == G_OTHER_PLAYER, "guest: the seat is free");
}

static void Flood()
{
    RateWindow r;
    for ( int i = 0; i < kRateCount; i++ )
        Check(Check(Good(), r, 1000 + i * 100) == V_OK, "flood: ping " + std::to_string(i + 1) + " taken");
    Check(Check(Good(), r, 1500) == V_TOO_FAST, "flood: the fifth in 10 s is dropped");
    Check(Check(Good(), r, 9000) == V_TOO_FAST, "flood: still within the window");
    Check(Check(Good(), r, 1000 + kRateWindowMs) == V_OK, "flood: the first one left the window");
    Check(Check(Good(), r, 1000 + kRateWindowMs + 1) == V_TOO_FAST, "flood: only one slot came free");
    // a refused ping does not use the allowance
    RateWindow q;
    Facts bad = Good();
    bad.x = -5.0f;
    for ( int i = 0; i < 10; i++ )
        Check(Check(bad, q, 100) == V_NOT_IN_MAP, "refused pings");
    Check(Check(Good(), q, 100) == V_OK, "refused pings did not count against the seat");
    // ... but every ask, refused or not, counts against what the host will read of a seat in a window
    Check(kAskBudget >= kRateCount, "the budget is not below what a player's own game may send");
    AskBudget b;
    for ( int i = 0; i < kAskBudget; i++ )
        Check(b.Allow(1000 + i), "budget: ask " + std::to_string(i + 1) + " read");
    Check(!b.Allow(1100) && b.dropped == 1, "budget: the next one in the window is dropped unread");
    Check(!b.Allow(1000 + kRateWindowMs - 1) && b.dropped == 2, "budget: still the same window");
    Check(b.Allow(1000 + kRateWindowMs) && b.dropped == 0 && b.n == 1, "budget: a new window starts");
    // the clock wraps: the window goes on across it
    AskBudget wrap;
    for ( int i = 0; i < kAskBudget; i++ )
        Check(wrap.Allow(0xfffffff0u + (uint32_t)i), "budget at the wrap");
    Check(!wrap.Allow(5), "budget: no fresh window just because the clock wrapped");
    Check(wrap.Allow(0xfffffff0u + kRateWindowMs), "budget: a new window after the wrap");
    // each seat has its own window
    RateWindow s[2];
    for ( int i = 0; i < kRateCount; i++ )
        s[0].Allow(0);
    Check(!s[0].Allow(1) && s[1].Allow(1), "one seat's flood does not stop another seat");
    // the clock wrapping
    RateWindow w;
    for ( int i = 0; i < kRateCount; i++ )
        w.Allow(0xFFFFFF00u + i);
    Check(!w.Allow(0x10u), "window across the clock's wrap: still full");
    Check(w.Allow(0xFFFFFF00u + kRateWindowMs + 10), "window across the clock's wrap: frees after 10 s");
}

static Ping P(uint32_t serial, uint8_t seat)
{
    Ping p;
    p.serial = serial;
    p.seat = seat;
    p.generation = 1;
    return p;
}

static void Boards()
{
    Board b;
    Check(b.Add(P(1, 0), 0) && b.n == 1, "board: first");
    Check(!b.Add(P(1, 1), 10), "board: a repeated serial is ignored");
    Check(b.Add(P(2, 1), 10) && b.n == 2, "board: second seat");
    Check(!b.Add(P(0, 2), 10), "board: serial 0");
    Check(b.Add(P(3, 0), 20) && b.n == 2 && b.item[1].ping.serial == 3, "board: a seat's new ping replaces its old one");
    Check(!b.Add(P(2, 3), 30), "board: an older serial is ignored");
    b.Expire(0 + kShowMs + 9);
    Check(b.n == 2, "board: nothing expired yet");
    b.Expire(10 + kShowMs);
    Check(b.n == 1 && b.item[0].ping.serial == 3, "board: seat 1's ping expired after 4 s");
    b.Expire(20 + kShowMs);
    Check(b.n == 0, "board: all gone");
    Board f;
    for ( uint32_t i = 1; i <= (uint32_t)kBoardMax + 2; i++ )
    {
        Ping p = P(i, (uint8_t)(i % 4));
        p.unit = i;   // (seat repeats replace, so fill with seats in turn)
        f.Add(p, i);
    }
    Check(f.n <= kBoardMax, "board: never more than its size");
    f.Clear();
    Check(f.n == 0 && f.last == 0 && f.Add(P(1, 0), 0), "board: cleared for a new mission takes serial 1 again");
    Board w;
    w.Add(P(0xFFFFFFFFu, 0), 0);
    Check(w.Add(P(1, 1), 1), "board: serial wraps");
    // a seat given up or taken by the next player: its ping comes off at once, the others stay
    Board g;
    Ping a = P(1, 1), c = P(2, 2), h = P(3, 0);
    a.generation = 7;
    c.generation = 8;
    h.generation = 1;
    g.Add(a, 0);
    g.Add(c, 0);
    g.Add(h, 0);
    uint32_t gen[kSeats] = {1, 7, 8, 0};
    Check(g.Forget(gen) == 0 && g.n == 3, "board: every seat still held by its pinger: nothing taken off");
    gen[1] = 9;   // seat 1 changed hands (a new generation)
    Check(g.Forget(gen) == 1 && g.n == 2 && g.item[0].ping.seat == 2 && g.item[1].ping.seat == 0,
          "board: seat 1 changed hands: its ping is taken off, the others stay in order");
    gen[2] = 0;   // seat 2 given up
    Check(g.Forget(gen) == 1 && g.n == 1 && g.item[0].ping.seat == 0, "board: seat 2 given up: its ping is taken off");
    Ping bad = P(4, 3);
    bad.seat = 7;   // (DecodePing refuses this; the board still never reads past its seats)
    g.Add(bad, 0);
    Check(g.Forget(gen) == 1 && g.n == 1, "board: a seat out of range is taken off");
    Check(g.Add(P(5, 1), 0) && g.n == 2, "board: the seat's new player can ping after");
    Check(Pulse(0) == 0.25f && std::fabs(Pulse(kPulseMs / 2) - 0.625f) < 1e-5f && Pulse(kPulseMs) == 0.25f, "pulse");
}

static void Edge()
{
    float sx, sy, a;
    Check(OnScreen(0.0f, 0.0f, 1000.0f, 0.05f, &sx, &sy, &a) && sx == 0.0f && sy == 0.0f, "ahead: on the screen, centre");
    Check(OnScreen(500.0f, -250.0f, 1000.0f, 0.05f, &sx, &sy, &a) && std::fabs(sx - 0.5f) < 1e-6f && std::fabs(sy + 0.25f) < 1e-6f,
          "ahead: on the screen, placed");
    Check(!OnScreen(3000.0f, 0.0f, 1000.0f, 0.05f, &sx, &sy, &a) && std::fabs(sx - 0.95f) < 1e-5f && std::fabs(sy) < 1e-5f &&
          std::fabs(a) < 1e-5f, "off to the right: arrow on the right edge pointing right");
    Check(!OnScreen(-100.0f, 0.0f, -1000.0f, 0.05f, &sx, &sy, &a) && sx < -0.9f, "behind and to the left: left edge");
    Check(!OnScreen(100.0f, 0.0f, -1000.0f, 0.05f, &sx, &sy, &a) && sx > 0.9f, "behind and to the right: right edge");
    Check(!OnScreen(0.0f, 0.0f, -1000.0f, 0.05f, &sx, &sy, &a) && std::fabs(sy - 0.95f) < 1e-5f, "straight behind: bottom edge");
    Check(!OnScreen(0.0f, -5000.0f, 1000.0f, 0.05f, &sx, &sy, &a) && std::fabs(sy + 0.95f) < 1e-5f, "far above: top edge");
    Check(!OnScreen(2000.0f, 2000.0f, 1000.0f, 0.1f, &sx, &sy, &a) && std::fabs(sx - 0.9f) < 1e-5f && std::fabs(sy - 0.9f) < 1e-5f,
          "corner: inside by the margin");
    Check(!OnScreen(10.0f, 10.0f, 20.0f, 0.05f, &sx, &sy, &a), "too close to the camera: an arrow, no marker");
}

int main()
{
    Kinds();
    AskCodec();
    PingCodec();
    HostChecks();
    GuestChecks();
    Flood();
    Boards();
    Edge();
    printf("coop_ping_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
