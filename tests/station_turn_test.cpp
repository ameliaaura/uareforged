// The Host Station's turning: the option, the two messages, the helm, the rate, the state's timing, a guest's easing and
// the heading in a save (src/station_turn.h).
#include "station_turn.h"

#include <cstdio>
#include <cstring>

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                                     \
    do                                                                               \
    {                                                                                \
        g_checks++;                                                                  \
        if ( !(c) )                                                                  \
        {                                                                            \
            g_failed++;                                                              \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                     \
        }                                                                            \
    } while ( 0 )

using namespace StationTurn;

static bool Near(float a, float b, float eps) { return std::fabs(Delta(a, b)) <= eps; }

static void Option()
{
    uint8_t m = 9;
    CHECK(Decode(0, &m) && m == OFF);
    CHECK(Decode(1, &m) && m == ON);
    m = 7;
    CHECK(!Decode(2, &m) && m == 7);
    CHECK(!Decode(-1, &m) && !Decode(255, &m));
    CHECK(Other(OFF) == ON && Other(ON) == OFF);
    CHECK(!strcmp(Name(OFF), "Off") && !strcmp(Name(ON), "On"));
}

static void Headings()
{
    CHECK(Near(Wrap(kTwoPi + 0.5f), 0.5f, 1e-5f));
    CHECK(Near(Wrap(-kTwoPi - 0.5f), -0.5f, 1e-5f));
    CHECK(Wrap(3.5f) < 0.0f && Wrap(-3.5f) > 0.0f);
    CHECK(Wrap(0.0f / 0.0f) == 0.0f && Wrap(1e30f) == 0.0f);
    CHECK(Near(Delta(3.0f, -3.0f), kTwoPi - 6.0f, 1e-5f));   // the short way across pi
    CHECK(Near(Delta(-3.0f, 3.0f), 6.0f - kTwoPi, 1e-5f));
    // packing: every 0.1 degree comes back within half a step (0.0055 degrees)
    float worst = 0.0f;
    for ( int i = -1800; i <= 1800; i++ )
    {
        const float a = i * kPi / 1800.0f;
        worst = std::fmax(worst, std::fabs(Delta(a, UnpackHeading(PackHeading(a)))));
    }
    CHECK(worst <= kTwoPi / 65536.0f);
    CHECK(PackHeading(0.0f) == 0 && PackHeading(kPi) == 32768);
}

static void InputCodec()
{
    uint8_t b[kInputBytes];
    Input in;
    in.seq = 77;
    in.steer = -100;
    EncodeInput(in, b);
    Input out;
    CHECK(DecodeInput(b, kInputBytes, &out) && out.seq == 77 && out.steer == -100);
    in.steer = 100;
    EncodeInput(in, b);
    CHECK(DecodeInput(b, kInputBytes, &out) && out.steer == 100);
    CHECK(SteerByte(-2.0f) == -100 && SteerByte(0.5f) == 50 && SteerByte(0.0f / 0.0f) == 0);
    // refused: the wrong length, sequence 0, a steer past 100, the reserved bytes
    CHECK(!DecodeInput(b, kInputBytes - 1, &out) && !DecodeInput(b, kInputBytes + 1, &out) && !DecodeInput(nullptr, kInputBytes, &out));
    uint8_t bad[kInputBytes];
    memcpy(bad, b, sizeof(b));
    Put32(bad, 0);
    CHECK(!DecodeInput(bad, kInputBytes, &out));
    memcpy(bad, b, sizeof(b));
    bad[4] = (uint8_t)(int8_t)101;
    CHECK(!DecodeInput(bad, kInputBytes, &out));
    bad[4] = (uint8_t)(int8_t)-101;
    CHECK(!DecodeInput(bad, kInputBytes, &out));
    for ( int i = 5; i < 8; i++ )
    {
        memcpy(bad, b, sizeof(b));
        bad[i] = 1;
        CHECK(!DecodeInput(bad, kInputBytes, &out));
    }
}

static void StateCodec()
{
    uint8_t b[kStateBytes];
    State s;
    s.seq = 5;
    s.heading = -2.25f;
    s.rate = -0.875f;
    s.helm = 2;
    s.hostMs = 123456;
    EncodeState(s, b);
    State o;
    CHECK(DecodeState(b, kStateBytes, &o) && o.seq == 5 && o.helm == 2 && o.hostMs == 123456);
    CHECK(Near(o.heading, -2.25f, 1e-4f) && std::fabs(o.rate + 0.875f) < 1e-3f);
    s.helm = kNoSeat;
    s.rate = 100.0f;   // clamped to the field
    EncodeState(s, b);
    CHECK(DecodeState(b, kStateBytes, &o) && o.helm == kNoSeat && std::fabs(o.rate - 32.767f) < 1e-3f);
    // refused: length, sequence 0, a helm that is no seat, reserved bytes, the rate's unused value
    CHECK(!DecodeState(b, kStateBytes - 1, &o) && !DecodeState(b, kStateBytes + 4, &o));
    uint8_t bad[kStateBytes];
    memcpy(bad, b, sizeof(b));
    Put32(bad, 0);
    CHECK(!DecodeState(bad, kStateBytes, &o));
    memcpy(bad, b, sizeof(b));
    bad[8] = 4;
    CHECK(!DecodeState(bad, kStateBytes, &o));
    for ( int i = 9; i < 12; i++ )
    {
        memcpy(bad, b, sizeof(b));
        bad[i] = 1;
        CHECK(!DecodeState(bad, kStateBytes, &o));
    }
    memcpy(bad, b, sizeof(b));
    bad[6] = 0x00;
    bad[7] = 0x80;
    CHECK(!DecodeState(bad, kStateBytes, &o));
}

static void HelmRules()
{
    Helm h;
    uint32_t t = 1000;
    // the first seat that steers takes it; another seat's steer is not used meanwhile
    CHECK(h.Offer(2, 1, 0.8f, t) == Helm::TAKEN && h.seat == 2);
    CHECK(h.Offer(1, 1, -1.0f, t + 50) == Helm::HELD_BY_OTHER && h.seat == 2);
    CHECK(h.Steer(t + 60) == 0.8f);
    // the same seat: an older or repeated sequence, and a message too soon, are dropped
    CHECK(h.Offer(2, 1, 0.1f, t + 100) == Helm::STALE);
    CHECK(h.Offer(2, 3, 0.5f, t + 200) == Helm::TAKEN && h.Steer(t + 200) == 0.5f);
    CHECK(h.Offer(2, 4, 0.9f, t + 200 + kInputGapMs - 1) == Helm::TOO_FAST && h.Steer(t + 201) == 0.5f);
    // a lost release: the steer stops kInputHoldMs after the seat's last message, the helm frees after the grace
    CHECK(h.Steer(t + 200 + kInputHoldMs - 1) == 0.5f);
    CHECK(h.Steer(t + 200 + kInputHoldMs) == 0.0f);
    CHECK(h.seat == 2);
    CHECK(h.Steer(t + 200 + kHelmGraceMs) == 0.0f && h.seat == -1);
    // released properly: the helm stays for the grace, then the other seat can take it
    t = 5000;
    CHECK(h.Offer(1, 2, -0.6f, t) == Helm::TAKEN && h.seat == 1);
    CHECK(h.Offer(1, 3, 0.0f, t + 100) == Helm::TAKEN && h.seat == 1);
    CHECK(h.Offer(3, 1, 1.0f, t + 200) == Helm::HELD_BY_OTHER);
    CHECK(h.Offer(3, 2, 1.0f, t + 100 + kHelmGraceMs + 10) == Helm::TAKEN && h.seat == 3);
    // the host's own input (no sequence): no gap rule, the same helm
    CHECK(h.Offer(0, 0, 1.0f, t + 900) == Helm::HELD_BY_OTHER);
    // a seat that leaves gives the helm up at once
    h.Forget(3);
    CHECK(h.seat == -1 && h.Offer(0, 0, 1.0f, t + 901) == Helm::TAKEN && h.seat == 0);
    CHECK(h.Offer(0, 0, 1.0f, t + 902) == Helm::TAKEN);   // the host's input may come every frame
    // not a seat
    CHECK(h.Offer(4, 1, 1.0f, t) == Helm::NO_SEAT && h.Offer(-1, 1, 1.0f, t) == Helm::NO_SEAT);
    // a release right behind a steer (the two bunched up on the way) is used, not dropped as too fast: dropped, the
    // station would turn on for kInputHoldMs after the player let go
    Helm r;
    CHECK(r.Offer(1, 1, 1.0f, 2000) == Helm::TAKEN && r.Steer(2000) == 1.0f);
    CHECK(r.Offer(1, 2, 0.0f, 2000) == Helm::TAKEN && r.Steer(2000) == 0.0f);
    CHECK(r.Steer(2000 + kInputHoldMs - 1) == 0.0f && r.seat == 1);
    // ... a repeated release is still old, and a steer right behind the release still waits out the gap
    CHECK(r.Offer(1, 2, 0.0f, 2001) == Helm::STALE);
    CHECK(r.Offer(1, 3, 1.0f, 2001) == Helm::TOO_FAST && r.Steer(2001) == 0.0f);
    CHECK(r.Offer(1, 4, 1.0f, 2000 + kInputGapMs) == Helm::TAKEN && r.Steer(2000 + kInputGapMs) == 1.0f);
    // ... and a release behind a dropped steer stops the turn the earlier steer started
    CHECK(r.Offer(1, 5, -1.0f, 2000 + kInputGapMs + 1) == Helm::TOO_FAST);
    CHECK(r.Offer(1, 6, 0.0f, 2000 + kInputGapMs + 2) == Helm::TAKEN && r.Steer(2000 + kInputGapMs + 2) == 0.0f);
}

static void Rates()
{
    const float maxrot = 0.5f, full = kRateFactor * maxrot;
    float r = 0.0f;
    // full right steer: negative rate, the full rate after kRampS and not before
    int frames = 0;
    while ( r > -full && frames < 1000 )
    {
        r = NextRate(r, 1.0f, maxrot, 1.0f / 60.0f);
        frames++;
    }
    CHECK(std::fabs(r + full) < 1e-5f);
    CHECK(frames >= (int)(kRampS * 60.0f) - 1 && frames <= (int)(kRampS * 60.0f) + 1);
    // let go: back to rest as fast
    frames = 0;
    while ( r != 0.0f && frames < 1000 )
    {
        r = NextRate(r, 0.0f, maxrot, 1.0f / 60.0f);
        frames++;
    }
    CHECK(r == 0.0f && frames <= (int)(kRampS * 60.0f) + 1);
    // half left steer: half the rate, positive
    for ( int i = 0; i < 60; i++ )
        r = NextRate(r, -0.5f, maxrot, 1.0f / 60.0f);
    CHECK(std::fabs(r - 0.5f * full) < 1e-5f);
    // no time or no turn rate: no turn
    CHECK(NextRate(0.3f, 1.0f, maxrot, 0.0f) == 0.0f && NextRate(0.3f, 1.0f, 0.0f, 0.016f) == 0.0f);
    // the rate does not depend on the frame rate: one second at 30 or 144 frames
    float a30 = 0.0f, r30 = 0.0f, a144 = 0.0f, r144 = 0.0f;
    for ( int i = 0; i < 30; i++ )
    {
        r30 = NextRate(r30, 1.0f, maxrot, 1.0f / 30.0f);
        a30 += r30 / 30.0f;
    }
    for ( int i = 0; i < 144; i++ )
    {
        r144 = NextRate(r144, 1.0f, maxrot, 1.0f / 144.0f);
        a144 += r144 / 144.0f;
    }
    CHECK(std::fabs(a30 - a144) < 0.03f);
}

static void Sending()
{
    Sender s;
    CHECK(s.Due(false, kNoSeat, 0));
    s.Sent(false, kNoSeat, 1000);
    CHECK(!s.Due(false, kNoSeat, 1000 + kStateRestMs - 1) && s.Due(false, kNoSeat, 1000 + kStateRestMs));
    CHECK(s.Due(true, 1, 1001));   // a turn starts: at once
    s.Sent(true, 1, 1001);
    CHECK(!s.Due(true, 1, 1001 + kStateTurningMs - 1) && s.Due(true, 1, 1001 + kStateTurningMs));
    CHECK(s.Due(true, 2, 1002));   // the helm changes hands: at once
    CHECK(s.Due(false, 1, 1002));  // it stops: at once
}

static void Following()
{
    Follow f;
    // nothing heard: the station's own heading stays
    CHECK(f.Step(0.7f, 0, 0.016f) == 0.7f);
    State s;
    s.seq = 1;
    s.heading = 1.0f;
    CHECK(f.Take(s, 1000));
    CHECK(!f.Take(s, 1001));   // the same again
    State older = s;
    older.seq = 0xffffffffu;   // older than 1 (wrap)
    CHECK(!f.Take(older, 1002));
    // eased from where it was, never past the target, no step bigger than the gap
    float h = 0.9f, prev = 0.9f;
    bool monotone = true;
    for ( int i = 0; i < 120; i++ )
    {
        h = f.Step(h, 1000 + i * 16, 0.016f);
        monotone = monotone && h >= prev - 1e-6f && h <= 1.0f + 1e-6f;
        prev = h;
    }
    CHECK(monotone && Near(h, 1.0f, 1e-3f));
    // a turning state: carried on at its rate for at most 200 ms
    s.seq = 2;
    s.heading = 1.0f;
    s.rate = 1.0f;
    f.Take(s, 5000);
    CHECK(Near(f.Target(5100), 1.1f, 1e-4f) && Near(f.Target(9000), 1.2f, 1e-4f));
    // far off (a join): at once
    Follow g;
    s.seq = 3;
    s.heading = -2.0f;
    s.rate = 0.0f;
    g.Take(s, 100);
    CHECK(Near(g.Step(2.0f, 100, 0.016f), -2.0f, 1e-5f));
    // across pi the short way: 3.1 -> -3.1 goes up through pi
    Follow k;
    s.seq = 4;
    s.heading = -3.1f;
    k.Take(s, 0);
    const float step = k.Step(3.1f, 0, 0.016f);
    CHECK(step > 3.1f || step < -3.1f);
}

static void Saves()
{
    // every heading in 0.25 degree steps: written as the save writes it and read back, within 0.002 degrees
    char line[256];
    float worst = 0.0f;
    bool allRead = true;
    for ( int i = -720; i <= 720; i++ )
    {
        const float h = i * kPi / 720.0f;
        float m[9], r[9];
        MatrixOf(h, m);
        FormatMatrix(m, line, sizeof(line));
        // a line that does not read back stops the loop: r is not used unless every number was read
        if ( !ParseMatrix(line, r) )
        {
            allRead = false;
            printf("  heading %d of 0.25 degrees: the written matrix does not read back: %s\n", i, line);
            break;
        }
        worst = std::fmax(worst, std::fabs(Delta(h, HeadingOf(r[6], r[8]))));
    }
    CHECK(allRead);
    CHECK(worst < 4e-5f);   // about 0.002 degrees
    // the matrix's heading is the engine's: RotateY(h)
    float m[9];
    MatrixOf(0.6f, m);
    CHECK(Near(HeadingOf(m[6], m[8]), 0.6f, 1e-6f));
    // a line without nine numbers is refused
    float r[9];
    CHECK(!ParseMatrix("1.0_0.0_0.0", r));
    CHECK(!ParseMatrix("1.0_0.0_0.0_0.0_1.0_0.0_0.0_0.0_x", r));
    CHECK(!ParseMatrix("1.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,1.0", r));
    CHECK(ParseMatrix("1.00000_0.00000_0.00000_0.00000_1.00000_0.00000_0.00000_0.00000_1.00000", r) && r[8] == 1.0f);
}

int main()
{
    Option();
    Headings();
    InputCodec();
    StateCodec();
    HelmRules();
    Rates();
    Sending();
    Following();
    Saves();
    printf("station_turn_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
