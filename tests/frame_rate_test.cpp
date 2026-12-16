// Frame-rate independence of the 1998 per-frame code (src/frame_rate.h): steering sliders,
// braking / drift factors, AI scan steps, repeated contact damage. Each behaviour is run at
// 20 / 30 / 60 / 120 / 144 / 240 / 500 / 1000 fps on the 0.8.5 clock and compared with the 1998 code at the
// 60 fps cap (the 0.8.4 behaviour). No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/frame_rate_test.cpp src/game_clock.cpp -o frame_rate_test
//   frame_rate_test -v   prints the measured table
#include "frame_rate.h"
#include "game_clock.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace FrameRate;

static int g_checks = 0, g_failed = 0;
static bool g_verbose = false;

static void Check(bool ok, const char *what, double fps, double a, double b)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s at %.0f fps (%.4f vs 1998 %.4f)\n", what, fps, a, b);
    }
}

struct Frame
{
    uint32_t measured;  // 1/1024 s, what the timer reports
    uint32_t ticks;     // game ticks the frame advances (frameTime)
};

// Frames of a steady `fps` for `seconds`: measured as the 1/1024 s timer does, ticks from the
// game clock (mode 1998 = the 0.8.4 clock: measured + 1).
static std::vector<Frame> Frames(double fps, double seconds, GameClock::Mode mode)
{
    std::vector<Frame> out;
    GameClock::State st;
    const uint64_t n = (uint64_t)(fps * seconds + 0.5);
    for ( uint64_t i = 0; i < n; i++ )
    {
        const uint64_t a = (uint64_t)(i * 1024.0 / fps), b = (uint64_t)((i + 1) * 1024.0 / fps);
        Frame f;
        f.measured = (uint32_t)(b - a);
        f.ticks = GameClock::FrameTicks(st, f.measured, mode);
        out.push_back(f);
    }
    return out;
}

// ---- 1998 slider code (winp.cpp GetSlider, per frame) ------------------------------------
struct Slider1998 { int pos = 0; };
static float Key1998(Slider1998 &s, bool down)
{
    if ( down ) s.pos += 37; else s.pos = 8 * s.pos / 10;
    if ( s.pos > 300 ) s.pos = 300; else if ( s.pos < -300 ) s.pos = -300;
    return s.pos / 300.0f;
}
static float Slew1998(Slider1998 &s, int target)
{
    if ( s.pos > target ) { s.pos -= 37; if ( s.pos < target ) s.pos = target; }
    else if ( s.pos < target ) { s.pos += 37; if ( s.pos > target ) s.pos = target; }
    return s.pos / 300.0f;
}

// Real time (s) at which the value first reaches >= hi (rising) or <= lo (falling).
struct Curve
{
    double t50 = -1, tFull = -1, tRel50 = -1, tRel10 = -1, tZero = -1;
};

// Hold a key for 0.5 s, then let go for 1 s.
static Curve KeyCurve(double fps, bool old)
{
    Curve c;
    std::vector<Frame> fr = Frames(fps, 1.5, old ? GameClock::MODE_1998 : GameClock::MODE_FIXED_RATE);
    Slider1998 o;
    Slider n;
    uint64_t meas = 0;
    for ( const Frame &f : fr )
    {
        const bool down = meas < 512;         // decided at the frame's start
        meas += f.measured;
        const double t = meas / 1024.0;
        const float v = old ? Key1998(o, down) : SliderKey(n, down, (float)f.measured);
        if ( down )
        {
            if ( c.t50 < 0 && v >= 0.5f ) c.t50 = t;
            if ( c.tFull < 0 && v >= 1.0f ) c.tFull = t;
        }
        else
        {
            const double tr = t - 0.5;
            if ( c.tRel50 < 0 && v <= 0.5f ) c.tRel50 = tr;
            if ( c.tRel10 < 0 && v <= 0.1f ) c.tRel10 = tr;
            if ( c.tZero < 0 && v <= 0.0f ) c.tZero = tr;
        }
    }
    return c;
}

// A stick pushed from centre to full (300) at t=0, back to centre at 0.5 s.
static Curve StickCurve(double fps, bool old)
{
    Curve c;
    std::vector<Frame> fr = Frames(fps, 1.0, old ? GameClock::MODE_1998 : GameClock::MODE_FIXED_RATE);
    Slider1998 o;
    Slider n;
    uint64_t meas = 0;
    for ( const Frame &f : fr )
    {
        const int target = meas < 512 ? 300 : 0;
        meas += f.measured;
        const double t = meas / 1024.0;
        const float v = old ? Slew1998(o, target) : SliderSlew(n, (float)target, (float)f.measured);
        if ( target )
        {
            if ( c.t50 < 0 && v >= 0.5f ) c.t50 = t;
            if ( c.tFull < 0 && v >= 1.0f ) c.tFull = t;
        }
        else
        {
            if ( c.tRel50 < 0 && v <= 0.5f ) c.tRel50 = t - 0.5;
            if ( c.tZero < 0 && v <= 0.0f ) c.tZero = t - 0.5;
        }
    }
    return c;
}

// Mouse: a 125 Hz mouse moving 2 px per report for 0.3 s, then still. Returns the slider
// at 0.3 s and the time after the last motion until it reaches <= 10 %; `dip` = the largest
// drop from one frame to the next while the mouse moves (decay between reports).
static void MouseRun(double fps, bool old, float &atStop, double &tRel10, float &dip)
{
    std::vector<Frame> fr = Frames(fps, 1.5, old ? GameClock::MODE_1998 : GameClock::MODE_FIXED_RATE);
    Slider1998 o;
    Slider n;
    uint64_t meas = 0;
    double nextReport = 0.008;
    atStop = 0; tRel10 = -1; dip = 0;
    float last = 0;
    for ( const Frame &f : fr )
    {
        const double t0 = meas / 1024.0;
        meas += f.measured;
        const double t1 = meas / 1024.0;
        int move = 0;
        while ( nextReport <= t1 && nextReport <= 0.3 + 1e-9 ) { move += 2; nextReport += 0.008; }
        float v;
        if ( old )
        {   // 1998: += move * 8, decay only on frames without motion
            o.pos += move * 8;
            if ( !move ) o.pos = 8 * o.pos / 10;
            if ( o.pos > 300 ) o.pos = 300;
            v = o.pos / 300.0f;
        }
        else
            v = SliderMouse(n, move, (float)f.measured);
        (void)t0;
        if ( t1 <= 0.3 && last - v > dip ) dip = last - v;
        if ( t1 <= 0.3 ) atStop = v;
        if ( t1 > 0.3 && tRel10 < 0 && v <= 0.1f * atStop ) tRel10 = t1 - 0.3;
        last = v;
    }
    (void)last;
}

// A speed damped by `factor` once per (60 fps) frame from v0 until < 0.1; position advances
// speed * frame seconds (game ticks / 1000) every frame. Distance and real time to stop.
static void DampRun(double fps, bool old, float factor, double &dist, double &tStop)
{
    std::vector<Frame> fr = Frames(fps, 5.0, old ? GameClock::MODE_1998 : GameClock::MODE_FIXED_RATE);
    double v = 100.0;
    dist = 0; tStop = -1;
    uint64_t meas = 0;
    for ( const Frame &f : fr )
    {
        meas += f.measured;
        v *= old ? factor : Damp(factor, (int)f.ticks, false);
        dist += v * (f.ticks / 1000.0);
        if ( v < 0.1 ) { tStop = meas / 1024.0; break; }
    }
}

// AI scan: cells per real second for `perFrame` cells per frame.
static double ScanRate(double fps, bool old, int perFrame)
{
    std::vector<Frame> fr = Frames(fps, 10.0, old ? GameClock::MODE_1998 : GameClock::MODE_FIXED_RATE);
    float acc = 0;
    uint64_t cells = 0, meas = 0;
    for ( const Frame &f : fr )
    {
        cells += old ? perFrame : Steps(acc, perFrame, (int)f.ticks, false);
        meas += f.measured;
    }
    return cells / (meas / 1024.0);
}

// Ground contact on every frame for 1 s: energy lost per second (1 per touch in 1998).
static double TouchRate(double fps, bool old)
{
    std::vector<Frame> fr = Frames(fps, 1.0, old ? GameClock::MODE_1998 : GameClock::MODE_FIXED_RATE);
    int32_t clock = 0, last = -100000;
    double lost = 0;
    for ( const Frame &f : fr )
    {
        clock += f.ticks;
        lost += old ? 1.0 : RepeatShare(clock, last, false);
    }
    return lost;
}

// ---- the frame-rate rules (RateMode) and the fixes that follow them ------------------------------------------------
// A run: frames of `fps` (or a pattern of ticks), each frame choosing its rules with RateUpdate under `paced` (the cap:
// = fps for a UA_MAXFPS run, 61 for a 60 Hz synced screen, 0 = uncapped, measured). `fix` false = today's code.
struct Run
{
    std::vector<int> ticks;
    std::vector<bool> high;
};

// `warm`: the rules as they stand after a while at this rate (the first frames of a mission, after a hold or a cap
// change are tested on their own)
static Run MakeRun(const std::vector<int> &ticks, uint32_t paced, bool perFrame = false, bool warm = true)
{
    Run r;
    r.ticks = ticks;
    RateMode m;
    if ( warm )
        for ( size_t i = 0; i < 200; i++ )
            RateUpdate(m, ticks[i % std::min<size_t>(ticks.size(), 60)], paced, perFrame);
    for ( int t : ticks )
        r.high.push_back(RateUpdate(m, t, paced, perFrame));
    return r;
}

static std::vector<int> TicksAt(double fps, double seconds)
{
    std::vector<int> t;
    for ( const Frame &f : Frames(fps, seconds, GameClock::MODE_FIXED_RATE) )
        t.push_back((int)f.ticks);
    return t;
}

static Run RunAt(double fps, double seconds, bool perFrame = false)
{
    return MakeRun(TicksAt(fps, seconds), fps <= 1000 ? (uint32_t)fps : 0, perFrame);
}

// The 1998 minigun damage on one unit (ypabact FireMinigun) for t seconds.
static int Hit1998(float gp, int shield, bool viewer, float t)
{
    if ( viewer )
    {
        float v39 = (gp * t) * (100.0 - (float)shield);
        return (int)(v39 * 0.004);
    }
    float v41 = (gp * t) * (100.0 - (float)shield);
    return (int)(v41 / 100);
}

// Minigun fire on every frame of `r`; the unit (id 7) is in the beam on the frames `contact` says. Damage to it and the
// shooter's cost (from a whole-number energy). `fix` false = today's code (per frame).
struct MgRun { double dmg = 0, cost = 0; };
static MgRun Minigun(const Run &r, float gp, int shield, bool viewer, bool fix, const std::vector<bool> *contact = nullptr)
{
    MinigunGate g;
    MinigunHits h;
    int energy = 1000000;
    MgRun out;
    for ( size_t i = 0; i < r.ticks.size(); i++ )
    {
        const float dt = r.ticks[i] / 1000.0f;
        const bool hit = !contact || (*contact)[i];
        const uint32_t frame = (uint32_t)i + 1;
        if ( !fix || !r.high[i] )
        {
            energy -= gp * dt / 300.0;
            if ( hit )
                out.dmg += Hit1998(gp, shield, viewer, dt);
            continue;
        }
        MinigunFire(g, frame, dt);
        float t;
        for ( int k = 0; k < 8 && (t = MinigunCostChunk(g)) > 0.0f; k++ )
            energy -= gp * t / 300.0;
        if ( hit )
            out.dmg += MinigunHitPoints(h, 7, frame, r.ticks[i], Hit1998(gp, shield, viewer, 0.018f), Hit1998(gp, shield, viewer, 0.019f));
    }
    out.cost = 1000000 - energy;
    return out;
}

// Power sweep steps over a run.
static long SweepRun(const Run &r, bool fix)
{
    float acc = 0;
    long n = 0;
    for ( size_t i = 0; i < r.ticks.size(); i++ )
        n += fix ? SweepSteps(acc, r.ticks[i], r.high[i]) : 1;
    return n;
}

static double Secs(const Run &r)
{
    double t = 0;
    for ( int k : r.ticks )
        t += k;
    return t / 1084.0;
}

int main(int argc, char **argv)
{
    g_verbose = argc > 1 && !strcmp(argv[1], "-v");
    const double rates[] = {20, 30, 60, 144, 240, 1000};
    const double frame60 = 1.0 / 60.0;

    // the 0.8.4 baseline: 1998 code, 60 fps
    const Curve k0 = KeyCurve(60, true), s0 = StickCurve(60, true);
    double ufo0, ufoT0, host0, hostT0, park0, parkT0;
    DampRun(60, true, 0.7f, ufo0, ufoT0);
    DampRun(60, true, 0.8f, host0, hostT0);
    DampRun(60, true, 0.35f, park0, parkT0);
    float mStop0, mDip0; double mRel0;
    MouseRun(60, true, mStop0, mRel0, mDip0);
    const double scan0 = ScanRate(60, true, 7), touch0 = TouchRate(60, true);

    if ( g_verbose )
    {
        printf("fps   | key 50%%  full  rel50%% rel10%% zero | stick full zero | mouse@stop dip rel10%% | ufo brake dist/t | host drift dist/t | host 0.35 dist | scan cells/s | touch/s\n");
        printf("0.8.4 60 | %.3f %.3f %.3f %.3f %.3f | %.3f %.3f | %.2f %.2f %.3f | %.1f %.3f | %.1f %.3f | %.2f | %.0f | %.1f\n",
               k0.t50, k0.tFull, k0.tRel50, k0.tRel10, k0.tZero, s0.tFull, s0.tZero, mStop0, mDip0, mRel0,
               ufo0, ufoT0, host0, hostT0, park0, scan0, touch0);
    }

    for ( double fps : rates )
    {
        const Curve k = KeyCurve(fps, false), s = StickCurve(fps, false);
        double ufo, ufoT, host, hostT, park, parkT;
        DampRun(fps, false, 0.7f, ufo, ufoT);
        DampRun(fps, false, 0.8f, host, hostT);
        DampRun(fps, false, 0.35f, park, parkT);
        float mStop, mDip; double mRel;
        MouseRun(fps, false, mStop, mRel, mDip);
        const double scan = ScanRate(fps, false, 7), touch = TouchRate(fps, false);
        if ( g_verbose )
            printf("%5.0f  | %.3f %.3f %.3f %.3f %.3f | %.3f %.3f | %.2f %.2f %.3f | %.1f %.3f | %.1f %.3f | %.2f | %.0f | %.1f\n",
                   fps, k.t50, k.tFull, k.tRel50, k.tRel10, k.tZero, s.tFull, s.tZero, mStop, mDip, mRel,
                   ufo, ufoT, host, hostT, park, scan, touch);

        // timing: within one frame at this rate or at 60 fps, whichever is longer (+ the
        // timer's 1/1024 s steps); low rates can only hit a threshold on a frame boundary
        const double tol = std::max(1.0 / fps, frame60) + 2.0 / 1024.0;
        Check(fabs(k.t50 - k0.t50) <= tol, "key ramp to 50 %", fps, k.t50, k0.t50);
        Check(fabs(k.tFull - k0.tFull) <= tol, "key ramp to full", fps, k.tFull, k0.tFull);
        Check(fabs(k.tRel50 - k0.tRel50) <= tol, "key release to 50 %", fps, k.tRel50, k0.tRel50);
        Check(fabs(k.tRel10 - k0.tRel10) <= tol, "key release to 10 %", fps, k.tRel10, k0.tRel10);
        Check(fabs(k.tZero - k0.tZero) <= tol + frame60, "key release to 0", fps, k.tZero, k0.tZero);
        Check(fabs(s.tFull - s0.tFull) <= tol, "stick slew to full", fps, s.tFull, s0.tFull);
        Check(fabs(s.tZero - s0.tZero) <= tol, "stick slew back to centre", fps, s.tZero, s0.tZero);
        Check(fabs(mStop - mStop0) <= 0.02, "mouse: slider at the end of a steady motion", fps, mStop, mStop0);
        Check(mDip <= mDip0 + 0.005, "mouse: no extra decay between 125 Hz reports", fps, mDip, mDip0);
        Check(fabs(mRel - mRel0) <= tol + frame60, "mouse release to 10 %", fps, mRel, mRel0);
        // distances: the 1998 run integrates in 18-tick steps, so allow 6 % (low rates: coarse)
        const double dtol = fps >= 60 ? 0.06 : 0.25;
        Check(fabs(ufo - ufo0) <= dtol * ufo0, "UFO brake distance", fps, ufo, ufo0);
        Check(fabs(ufoT - ufoT0) <= 0.2 * ufoT0 + tol, "UFO brake time", fps, ufoT, ufoT0);
        Check(fabs(host - host0) <= dtol * host0, "host station drift distance", fps, host, host0);
        Check(fabs(hostT - hostT0) <= 0.2 * hostT0 + tol, "host station drift time", fps, hostT, hostT0);
        Check(fabs(park - park0) <= (fps >= 60 ? 0.10 : 0.6) * park0, "host station stop (0.35) distance", fps, park, park0);
        Check(fabs(scan - scan0) <= 0.01 * scan0, "AI scan cells per second", fps, scan, scan0);
        Check(fps < 60 || fabs(touch - touch0) <= 0.03 * touch0, "repeated contact damage per second", fps, touch, touch0);
    }

    // single touch after a pause counts in full; same-frame repeat counts nothing
    {
        int32_t last = -100000;
        // (each value is taken before Check: argument order is unspecified, and gcc evaluates the last one first)
        float first = RepeatShare(1000, last, false);
        RepeatShare(5000, last, false);
        float again = RepeatShare(5000, last, false);
        Check(first == 1.0f, "single touch", 0, first, 1);
        Check(again == 0.0f, "repeat in the same tick", 0, again, 0);
    }
    // the Quest (per-frame) path is the 1998 code
    {
        Check(Damp(0.7f, 5, true) == 0.7f, "per-frame damp", 0, Damp(0.7f, 5, true), 0.7);
        float acc = 0;
        Check(Steps(acc, 7, 3, true) == 7, "per-frame steps", 0, 0, 7);
        Check(FrameScale(0.005f, true) == 1.0f, "per-frame scale", 0, 0, 1);
    }

    const double kRates[] = {20, 30, 60, 120, 144, 240, 500, 1000};

    // ---- the rules (RateMode) --------------------------------------------------------------------------------------
    {
        // the 60 fps cap (UA_MAXFPS 60, the Options row's 60) or a 60 Hz synced screen (61): the 1998 rules on every
        // frame at once, whatever the frames' own length (jittered 12..24 ticks, 18 on average)
        const int jit[] = {17, 24, 12, 18, 23, 13, 20, 19, 16, 21, 15, 18};
        std::vector<int> j60;
        for ( int i = 0; i < 2400; i++ )
            j60.push_back(jit[(i * 7) % 12]);
        for ( uint32_t paced : {60u, 61u, 30u} )
        {
            const Run r = MakeRun(j60, paced);
            int highs = 0;
            for ( bool h : r.high )
                highs += h;
            Check(highs == 0, "jittered 60 fps under a cap: the 1998 rules on every frame", paced, highs, 0);
        }
        // the same jitter measured (no cap known): still the 1998 rules on every frame
        {
            const Run r = MakeRun(j60, 0);
            int highs = 0;
            for ( bool h : r.high )
                highs += h;
            Check(highs == 0, "jittered 60 fps measured: the 1998 rules on every frame", 60, highs, 0);
        }
        // 144 fps, measured and capped: the high-rate rules after at most 5 frames, and a 100-tick hitch every second does
        // not drop the game into the 1998 rules
        for ( uint32_t paced : {0u, 144u} )
        {
            std::vector<int> t = TicksAt(144, 10);
            for ( size_t i = 72; i < t.size(); i += 144 )
                t[i] = 100;
            const Run r = MakeRun(t, paced);
            int lows = 0;
            for ( size_t i = 5; i < r.high.size(); i++ )
                lows += !r.high[i];
            Check(lows == 0, "144 fps with hitches: the high-rate rules throughout", 144, lows, 0);
            // and the work per second stays at 60 fps's: 60 sweep steps a second (+ what the hitches' time is worth)
            const double steps = SweepRun(r, true) / Secs(r);
            if ( g_verbose )
                printf("144 fps + a 100-tick hitch a second (paced %u): %.1f sweep steps a second\n", paced, steps);
            Check(fabs(steps - 60.0) <= 1.5, "144 fps with hitches: sweep steps a second", 144, steps, 60);
        }
        // frames alternating 14 / 17 ticks (~70 fps, uncapped): one set of rules held (no flipping),
        // and the work per second is 60 fps's (sweep steps 60 a second; minigun cost 60 a second at gun power 4000)
        {
            std::vector<int> t;
            for ( int i = 0; i < 1400; i++ )
                t.push_back(i % 2 ? 17 : 14);
            const Run r = MakeRun(t, 0);
            int flips = 0;
            for ( size_t i = 6; i < r.high.size(); i++ )
                flips += r.high[i] != r.high[i - 1];
            const double steps = SweepRun(r, true) / Secs(r);
            const MgRun mg = Minigun(r, 4000, 96, false, true);
            if ( g_verbose )
                printf("14/17 ticks: high=%d flips=%d, %.1f sweep steps/s, minigun cost %.1f/s dmg %.1f/s\n", (int)r.high.back(), flips,
                       steps, mg.cost / Secs(r), mg.dmg / Secs(r));
            Check(flips == 0 && r.high.back(), "14/17 ticks: the high-rate rules, held", 70, flips, 0);
            Check(steps >= 59.0 && steps <= 70.5, "14/17 ticks: sweep steps a second", 70, steps, 60);
            Check(fabs(mg.cost / Secs(r) - 60.0) <= 1.5, "14/17 ticks: minigun cost a second", 70, mg.cost / Secs(r), 60);
        }
        // the cap changed from 144 to 60 mid-mission (in-mission menu or Options): the 1998 rules from the very next frame
        {
            RateMode m;
            for ( int i = 0; i < 300; i++ )
                RateUpdate(m, i % 2 ? 8 : 7, 144);
            const bool before = m.high;
            const bool after = RateUpdate(m, 7, 60);   // the first frame under the new cap, still a short one
            Check(before && !after, "cap 144 -> 60: the 1998 rules at once", 60, after, 0);
            // and back to 144: measured again from a 60 fps frame, high-rate rules within 5 frames
            int n = 0;
            while ( !RateUpdate(m, 7, 144) && n < 50 )
                n++;
            Check(n <= 5, "cap 60 -> 144: the high-rate rules within 5 frames", 144, n, 5);
        }
        // a hold (menu, pause) starts the choice over: not carried across it
        {
            RateMode m;
            for ( int i = 0; i < 300; i++ )
                RateUpdate(m, 7, 0);
            RateRestart(m);
            Check(!RateUpdate(m, 7, 0), "after a hold: the 1998 rules until the rate is measured again", 144, 1, 0);
        }
        // leaving the high-rate rules: a single hitch near the line changes nothing; a drop to 20-30 fps
        // leaves within 2 frames; a sustained drop to 55 fps leaves (measured)
        {
            RateMode m;
            for ( int i = 0; i < 300; i++ )   // 144 fps, then slowing to ~66 fps (16 / 17 ticks): still high
                RateUpdate(m, i % 2 ? 8 : 7, 0);
            for ( int i = 0; i < 400; i++ )
                RateUpdate(m, i % 5 < 2 ? 17 : 16, 0);
            const bool before = m.high;
            bool kept = RateUpdate(m, 100, 0);
            for ( int i = 0; i < 100; i++ )
                kept = kept && RateUpdate(m, i % 5 < 2 ? 17 : 16, 0);
            Check(before && kept, "66 fps + one hitch: the high-rate rules stay", 66, kept, 1);
            RateMode a;
            for ( int i = 0; i < 400; i++ )
                RateUpdate(a, i % 2 ? 5 : 4, 0);
            const bool one = RateUpdate(a, 43, 0);   // one 25 fps frame: a hitch, stays
            const bool two = RateUpdate(a, 43, 0);   // two in a row: 25 fps, leaves
            Check(a.high == two && one && !two, "240 -> 25 fps: the 1998 rules after 2 slow frames", 25, two, 0);
            RateMode b;
            for ( int i = 0; i < 400; i++ )
                RateUpdate(b, i % 2 ? 5 : 4, 0);
            int n = 0;
            while ( RateUpdate(b, 20, 0) && n < 500 )   // ~55 fps
                n++;
            if ( g_verbose )
                printf("240 -> 55 fps: the 1998 rules after %d frames\n", n + 1);
            Check(n < 60, "240 -> 55 fps: the 1998 rules within a second", 55, n, 60);
        }
        // the Pause key / background pause: the world counts the paused frames (_fireFrame) and restarts
        // the choice; a burst and a contact do not run across them
        {
            RateMode m;
            for ( int i = 0; i < 300; i++ )
                RateUpdate(m, 4, 240);
            RateRestart(m);    // a paused frame
            Check(!RateUpdate(m, 4, 240), "after the Pause key: the 1998 rules until measured again", 240, 1, 0);
            MinigunGate g;
            MinigunHits h;
            float t, cost1 = 0, cost2 = 0;
            MinigunFire(g, 10, 0.0045f);
            while ( (t = MinigunCostChunk(g)) > 0.0f ) cost1 += t;
            MinigunHitPoints(h, 9, 10, 4, 1, 1);
            MinigunFire(g, 11, 0.0045f);
            while ( (t = MinigunCostChunk(g)) > 0.0f ) cost1 += t;
            MinigunHitPoints(h, 9, 11, 4, 1, 1);           // 8/18 of a point earned
            // frames 12..40 paused (counted, no shot); fire again on 41
            MinigunFire(g, 41, 0.0045f);
            while ( (t = MinigunCostChunk(g)) > 0.0f ) cost2 += t;
            const int after = MinigunHitPoints(h, 9, 41, 4, 1, 1);  // 4/18: the 8/18 from before the pause is gone
            Check(fabs(cost1 - 0.018f) < 1e-6f && fabs(cost2 - 0.018f) < 1e-6f && after == 0, "after a pause: a new burst and a new contact", 240, cost2, 0.018);
        }
        // a new mission's world starts with the 1998 rules (yw_game LevelCommonLoader: RateMode())
        {
            RateMode m;
            Check(!m.high, "mission start: the 1998 rules", 0, m.high, 0);
        }
        // a cap of 72 (near the line): the high-rate rules, held, and 60 fps's work per second
        {
            const Run r = RunAt(72, 10);
            int lows = 0;
            for ( size_t i = 5; i < r.high.size(); i++ )
                lows += !r.high[i];
            const double steps = SweepRun(r, true) / Secs(r);
            const MgRun mg = Minigun(r, 4000, 96, false, true);
            Check(lows == 0, "72 fps: the high-rate rules throughout", 72, lows, 0);
            Check(fabs(steps - 60.0) <= 1.0, "72 fps: sweep steps a second", 72, steps, 60);
            Check(fabs(mg.cost / Secs(r) - 60.0) <= 1.0, "72 fps: minigun cost a second", 72, mg.cost / Secs(r), 60);
        }
        // the Quest: always the 1998 rules
        {
            const Run r = RunAt(240, 2, true);
            int highs = 0;
            for ( bool h : r.high )
                highs += h;
            Check(highs == 0, "Quest: the 1998 rules", 240, highs, 0);
        }
    }

    // ---- a tank or car on a slope (ypatank / ypacar AlignVehicleAI / AlignVehicleUser): cap the turn by maxrot * 2 *
    // frame time, drop it below the minimum; SlopeTurnKept under the high-rate rules only. Flat to a 0.5 rad slope, 1 s.
    {
        struct Case { float maxrot, dead; bool strict; };
        const Case cases[] = { {0.5f, 0.01f, false}, {0.5f, 0.007f, true}, {0.5f, 0.01f, true}, {0.8f, 0.01f, false},
                               {0.8f, 0.007f, true}, {1.0f, 0.01f, false}, {0.2f, 0.01f, false}, {0.25f, 0.007f, true} };
        for (const Case &c : cases)
        {
            auto run = [&](const Run &r, bool fix) {
                float left = 0.5f;
                for ( size_t i = 0; i < r.ticks.size(); i++ )
                {
                    const float dt = r.ticks[i] / 1000.0f;
                    float v = left;
                    if ( v > c.maxrot * 2.0f * dt )
                        v = c.maxrot * 2.0f * dt;
                    const bool kept = c.strict ? fabs(v) > c.dead : !(fabs(v) < c.dead);
                    if ( kept || (fix && SlopeTurnKept(left, c.maxrot, c.dead, r.high[i])) )
                        left -= v;
                }
                return 0.5f - left;
            };
            const float ref = run(RunAt(60, 1), false);
            for ( double fps : kRates )
            {
                const Run r = RunAt(fps, 1), q = RunAt(fps, 1, true);
                const float got = run(r, true), old = run(r, false);
                if ( fps <= 60 )
                    Check(got == old, "slope turn unchanged", fps, got, old);
                else if ( c.maxrot != 0.25f )
                    Check(fabs(got - ref) <= 0.03f * ref + 0.012f, "slope turn in one second", fps, got, ref);
                Check(run(q, true) == run(q, false), "slope turn, Quest", fps, run(q, true), run(q, false));
            }
            // under the 60 fps cap with jittered frames (a 12-tick frame caps maxrot 0.25 at 0.006 < 0.007): untouched
            {
                const int jit[] = {12, 24, 13, 23, 18, 18};
                std::vector<int> t;
                for ( int i = 0; i < 60; i++ )
                    t.push_back(jit[i % 6]);
                const Run r = MakeRun(t, 61);
                Check(run(r, true) == run(r, false), "slope turn, jittered 60 fps cap: the 1998 comparison alone", 60, run(r, true), run(r, false));
            }
            if ( c.maxrot == 0.5f )
                Check(run(RunAt(240, 1), false) == 0.0f && run(RunAt(240, 1), true) > 0.4f, "slope turn at 240 fps was lost", 240, run(RunAt(240, 1), true), ref);
            if ( c.maxrot == 0.2f ) // a unit that never tilted at 60 fps still does not
                Check(ref == 0.0f && run(RunAt(240, 1), true) == 0.0f, "slow turner stays as at 60 fps", 240, run(RunAt(240, 1), true), ref);
        }
    }

    // ---- miniguns (ypabact FireMinigun): continuous fire on one unit for 10 s, damage and the shooter's cost a second
    {
        struct Case { float gp; int shield; bool viewer; };
        const Case cases[] = { {4000, 96, true}, {4000, 96, false}, {4000, 50, true}, {4000, 50, false},
                               {1000, 90, false}, {2000, 80, true}, {8000, 0, true}, {12000, 75, false}, {6000, 97, false} };
        for ( const Case &c : cases )
        {
            const MgRun ref = Minigun(RunAt(60, 10), c.gp, c.shield, c.viewer, false);
            // 60 fps's own rounding depends on how the clock splits a second (17/18/20 ticks here; 56 x 18 + 4 x 19 clean)
            const double clean = 10.0 * (56 * Hit1998(c.gp, c.shield, c.viewer, 0.018f) + 4 * Hit1998(c.gp, c.shield, c.viewer, 0.019f));
            const double split = fabs(clean - ref.dmg);
            if ( g_verbose )
                printf("minigun gp %.0f shield %d %s: 60 fps today %.1f dmg/s %.1f cost/s (clean split %.1f) |", c.gp, c.shield,
                       c.viewer ? "viewer" : "ai", ref.dmg / 10, ref.cost / 10, clean / 10);
            for ( double fps : kRates )
            {
                const Run r = RunAt(fps, 10);
                const MgRun now = Minigun(r, c.gp, c.shield, c.viewer, true), old = Minigun(r, c.gp, c.shield, c.viewer, false);
                if ( g_verbose )
                    printf(" %.0f: %.1f/%.1f (was %.1f/%.1f)", fps, now.dmg / 10, now.cost / 10, old.dmg / 10, old.cost / 10);
                if ( fps <= 60 )
                {
                    Check(now.dmg == old.dmg, "minigun damage unchanged", fps, now.dmg, old.dmg);
                    Check(now.cost == old.cost, "minigun cost unchanged", fps, now.cost, old.cost);
                }
                else
                {
                    Check(fabs(now.dmg - ref.dmg) <= std::max(0.03 * ref.dmg, split) + 10, "minigun damage a second", fps, now.dmg / 10, ref.dmg / 10);
                    Check(fabs(now.cost - ref.cost) <= 0.03 * ref.cost + 10, "minigun cost a second", fps, now.cost / 10, ref.cost / 10);
                }
                const Run q = RunAt(fps, 10, true);
                const MgRun quest = Minigun(q, c.gp, c.shield, c.viewer, true), qold = Minigun(q, c.gp, c.shield, c.viewer, false);
                Check(quest.dmg == qold.dmg && quest.cost == qold.cost, "minigun, Quest", fps, quest.dmg, qold.dmg);
            }
            if ( g_verbose )
                printf("\n");
        }
        // jittered 60 fps cap: exactly today's numbers
        {
            const int jit[] = {17, 24, 12, 18, 23, 13, 20, 19, 16, 21, 15, 18};
            std::vector<int> t;
            for ( int i = 0; i < 1200; i++ )
                t.push_back(jit[(i * 5) % 12]);
            const Run r = MakeRun(t, 61);
            const MgRun now = Minigun(r, 4000, 96, false, true), old = Minigun(r, 4000, 96, false, false);
            Check(now.dmg == old.dmg && now.cost == old.cost, "minigun, jittered 60 fps cap: the 1998 numbers", 60, now.cost, old.cost);
        }
        // the bug: at 240 fps a gun that wears a shielded unit down at 60 fps did nothing, at 4x the cost
        {
            const MgRun ref = Minigun(RunAt(60, 10), 4000, 96, false, false), old240 = Minigun(RunAt(240, 10), 4000, 96, false, false);
            Check(ref.dmg > 0 && old240.dmg < 0.6 * ref.dmg && old240.cost > 2 * ref.cost, "minigun at 240 fps was broken", 240, old240.dmg, ref.dmg);
        }
        // a sweep across a moving unit: the beam is on it for 2 frames of every 10 at 240 fps (9 of every 45 ticks).
        // The same sweep at 60 fps (today's code: hit when a frame ends inside the window; averaged over the sweep's
        // phase, as a 60 fps frame samples a 45-tick sweep at changing places). Gun power 4000 at a player's unit with
        // shield 50 (today at 240 fps: 3-4 points a frame).
        {
            const double period = 1084.0 * 10 / 240, window = 1084.0 * 2 / 240;
            auto sweep = [&](const Run &r, double phase) {
                std::vector<bool> on;
                double t = phase;
                for ( int k : r.ticks )
                {
                    t += k;
                    on.push_back(fmod(t, period) < window);
                }
                return on;
            };
            const Run r60 = RunAt(60, 10), r240 = RunAt(240, 10);
            double at60 = 0;
            for ( int ph = 0; ph < 45; ph++ )
            {
                const std::vector<bool> c = sweep(r60, ph);
                at60 += Minigun(r60, 4000, 50, true, false, &c).dmg / 45.0;
            }
            const std::vector<bool> c240 = sweep(r240, 0);
            int on = 0;
            for ( bool b : c240 )
                on += b;
            const MgRun now = Minigun(r240, 4000, 50, true, true, &c240), old = Minigun(r240, 4000, 50, true, false, &c240);
            if ( g_verbose )
                printf("minigun sweep (%d of %d frames on the unit at 240 fps): 60 fps today %.1f dmg/s, 240 fps fixed %.1f (today %.1f)\n",
                       on, (int)c240.size(), at60 / 10, now.dmg / 10, old.dmg / 10);
            Check(now.dmg > 0 && fabs(now.dmg - at60) <= 0.10 * at60, "minigun sweep across a unit at 240 fps", 240, now.dmg, at60);
        }
        // fire at nothing, then at a unit: its first hit is a fresh contact's, nothing carried from the empty fire; and a
        // unit the beam left loses its remainder
        {
            const Run r = RunAt(240, 2);
            std::vector<bool> lateHit(r.ticks.size(), false), freshHit(r.ticks.size(), false);
            for ( size_t i = 200; i < 205; i++ )
                lateHit[i] = true;
            const MgRun late = Minigun(r, 4000, 50, true, true, &lateHit);
            MinigunHits h;
            int fresh = 0;
            for ( uint32_t f = 1; f <= 5; f++ )
                fresh += MinigunHitPoints(h, 9, 500 + f, r.ticks[199 + f], Hit1998(4000, 50, true, 0.018f), Hit1998(4000, 50, true, 0.019f));
            Check(late.dmg == fresh, "minigun: firing at nothing adds nothing to the next hit", 240, late.dmg, fresh);
            MinigunHits k;   // 1 point a 60 fps frame: 1/18 of a point a tick (rounded to the nearest point)
            const int a1 = MinigunHitPoints(k, 9, 10, 4, 1, 1);        // 4/18: none yet
            const int a2 = MinigunHitPoints(k, 9, 11, 4, 1, 1);        // 8/18: none yet
            const int afterGap = MinigunHitPoints(k, 9, 13, 4, 1, 1);  // contact broke on frame 12: back to 4/18, none
            const int cont = MinigunHitPoints(k, 9, 14, 4, 1, 1);      // 8/18: none (with the old 8/18 kept it would be 1)
            Check(a1 + a2 + afterGap + cont == 0, "minigun: the remainder ends with the contact", 240, a1 + a2 + afterGap + cont, 0);
        }
        // five and eight units in the beam at once: each takes the 60 fps damage a second
        for ( int units : {5, 8} )
            for ( int k = 0; k < 2; k++ )
            {
                const float gp = k ? 1000.0f : 4000.0f;
                const int shield = k ? 90 : 96;
                const Run r = RunAt(240, 10);
                MinigunHits h;
                std::vector<double> dmg(units, 0.0);
                const int d18 = Hit1998(gp, shield, false, 0.018f), d19 = Hit1998(gp, shield, false, 0.019f);
                for ( size_t i = 0; i < r.ticks.size(); i++ )
                    for ( int u = 0; u < units; u++ )
                        dmg[u] += MinigunHitPoints(h, 100 + u, (uint32_t)i + 1, r.ticks[i], d18, d19);
                const double ref = Minigun(RunAt(60, 10), gp, shield, false, false).dmg;
                const double clean = 10.0 * (56 * d18 + 4 * d19);
                double worst = 0;
                for ( double d : dmg )
                    worst = std::max(worst, fabs(d - ref));
                if ( g_verbose )
                    printf("minigun, %d units in the beam at 240 fps, gun power %.0f shield %d: each %.1f..%.1f dmg/s (60 fps today %.1f, clean %.1f), %d entries\n",
                           units, gp, shield, *std::min_element(dmg.begin(), dmg.end()) / 10, *std::max_element(dmg.begin(), dmg.end()) / 10, ref / 10, clean / 10, (int)h.c.size());
                Check(worst <= std::max(0.03 * ref, fabs(clean - ref)) + 10 && (int)h.c.size() == units, "minigun, many units in the beam: each its damage", 240, worst, 0);
            }
        // contacts that ended make room: 3 units, then 3 others, the list stays at 3 entries
        {
            MinigunHits h;
            for ( uint32_t f = 1; f <= 5; f++ )
                for ( uint32_t u = 1; u <= 3; u++ )
                    MinigunHitPoints(h, u, f, 4, 1, 1);
            for ( uint32_t f = 8; f <= 12; f++ )
                for ( uint32_t u = 11; u <= 13; u++ )
                    MinigunHitPoints(h, u, f, 4, 1, 1);
            Check(h.c.size() == 3, "minigun: ended contacts are used again", 240, h.c.size(), 3);
        }
        // the shooter's cost: a one-frame tap at 240 fps costs what one at 60 fps does; a release for one frame, a pause or
        // the menu (the simulation frame moved on) starts a new burst
        {
            MinigunGate g;
            float t, cost = 0;
            MinigunFire(g, 10, 0.0045f);
            while ( (t = MinigunCostChunk(g)) > 0.0f )
                cost += t;
            Check(fabs(cost - 0.018f) < 1e-6f, "minigun: a tap at 240 fps costs a 60 fps frame", 240, cost, 0.018);
            MinigunFire(g, 11, 0.0045f);
            const float next = MinigunCostChunk(g);
            MinigunFire(g, 13, 0.0045f);     // released on frame 12
            const float again = MinigunCostChunk(g);
            Check(next == 0.0f && again > 0.0f, "minigun: a release for one frame starts a new burst", 240, again, 0.018);
        }
    }

    // ---- sector power (yw DoSectorsEnergyRecalc): sweeps over 30 stations (31 steps each) a second, 20 s
    {
        const double ref = 1.0 * SweepRun(RunAt(60, 20), false) / 31.0 / Secs(RunAt(60, 20));
        for ( double fps : kRates )
        {
            const Run r = RunAt(fps, 20);
            const double now = SweepRun(r, true) / 31.0 / Secs(r), old = SweepRun(r, false) / 31.0 / Secs(r);
            if ( g_verbose )
                printf("power sweep (30 stations) at %.0f fps: %.3f sweeps/s (today %.3f; 60 fps today %.3f)\n", fps, now, old, ref);
            if ( fps <= 60 )
                Check(now == old, "power sweep unchanged (one step a frame)", fps, now, old);
            else
                Check(fabs(now - ref) <= 0.01 * ref, "power sweeps a second", fps, now, ref);
            const Run q = RunAt(fps, 20, true);
            Check(SweepRun(q, true) == SweepRun(q, false), "power sweep, Quest", fps, SweepRun(q, true), SweepRun(q, false));
        }
        float acc = 0;
        Check(SweepSteps(acc, 1084, true) == kMaxSweepSteps, "power sweep after a 1 s hitch", 1, 0, kMaxSweepSteps);
    }

    // ---- station and pedestal guns (ypagun), 1 s. AI: toward a target 0.4 rad away, capped at maxrot x frame time,
    // dropped below 0.001; player: slider x maxrot x frame time, dropped below 0.001
    {
        auto ai = [](const Run &r, float maxrot, bool fix) {
            float left = 0.4f;
            for ( size_t i = 0; i < r.ticks.size(); i++ )
            {
                const float fTime = r.ticks[i] / 1000.0f, cap = maxrot * fTime;
                float d = left > cap ? cap : left;
                if ( fabs(d) > 0.001 || (fix && CappedTurnKept(left, maxrot, 0.001f, r.high[i])) )
                    left -= d;
            }
            return 0.4f - left;
        };
        auto user = [](const Run &r, float slider, float maxrot, bool fix) {
            float turned = 0;
            for ( size_t i = 0; i < r.ticks.size(); i++ )
            {
                const float fTime = r.ticks[i] / 1000.0f, v = slider * maxrot * fTime;
                if ( fix ? RateTurnKept(v, fTime, 0.001, r.high[i]) : fabs(v) > 0.001 )
                    turned += v;
            }
            return turned;
        };
        for ( float maxrot : {0.06f, 0.1f, 0.2f, 0.3f, 0.8f, 1.5f} )
        {
            const float ref = ai(RunAt(60, 1), maxrot, false);
            for ( double fps : kRates )
            {
                const Run r = RunAt(fps, 1), q = RunAt(fps, 1, true);
                const float now = ai(r, maxrot, true), old = ai(r, maxrot, false);
                if ( fps <= 60 )
                    Check(now == old, "gun AI turn unchanged", fps, now, old);
                else
                    Check(fabs(now - ref) <= 0.01f * ref + 1e-4f, "gun AI turn in one second", fps, now, ref);
                Check(ai(q, maxrot, true) == ai(q, maxrot, false), "gun AI, Quest", fps, 0, 0);
                if ( g_verbose && (fps == 60 || fps == 144 || fps == 240) )
                    printf("gun AI maxrot %.2f at %.0f fps: turned %.4f in 1 s (today %.4f)\n", maxrot, fps, now, old);
            }
        }
        for ( float maxrot : {0.3f, 0.8f} )
            for ( float slider : {0.03f, 0.05f, 0.1f, 0.2f, 0.5f, 1.0f} )
            {
                const float ref = user(RunAt(60, 1), slider, maxrot, false);
                for ( double fps : kRates )
                {
                    const Run r = RunAt(fps, 1), q = RunAt(fps, 1, true);
                    const float now = user(r, slider, maxrot, true), old = user(r, slider, maxrot, false);
                    if ( fps <= 60 )
                        Check(now == old, "gun player turn unchanged", fps, now, old);
                    else
                        Check(fabs(now - ref) <= 0.01f * ref + 1e-4f, "gun player turn in one second", fps, now, ref);
                    Check(user(q, slider, maxrot, true) == user(q, slider, maxrot, false), "gun player, Quest", fps, 0, 0);
                    if ( g_verbose && (fps == 60 || fps == 144 || fps == 240) )
                        printf("gun player maxrot %.1f slider %.2f at %.0f fps: turned %.4f in 1 s (today %.4f)\n", maxrot, slider, fps, now, old);
                }
            }
        // jittered 60 fps cap: a gun with maxrot 0.06 on a 12-tick frame (0.00072 rad) still skips it, as today
        {
            const int jit[] = {12, 24, 13, 23, 18, 18};
            std::vector<int> t;
            for ( int i = 0; i < 60; i++ )
                t.push_back(jit[i % 6]);
            const Run r = MakeRun(t, 61);
            Check(ai(r, 0.06f, true) == ai(r, 0.06f, false), "gun AI, jittered 60 fps cap: the 1998 comparison alone", 60, ai(r, 0.06f, true), ai(r, 0.06f, false));
            Check(user(r, 0.1f, 0.8f, true) == user(r, 0.1f, 0.8f, false), "gun player, jittered 60 fps cap", 60, 0, 0);
        }
        Check(ai(RunAt(240, 1), 0.1f, false) == 0.0f && ai(RunAt(240, 1), 0.1f, true) > 0.1f, "slow gun AI at 240 fps was frozen", 240, 0, 0);
        Check(user(RunAt(240, 1), 0.2f, 0.8f, false) == 0.0f && user(RunAt(240, 1), 0.2f, 0.8f, true) > 0.15f, "small gun nudge at 240 fps was lost", 240, 0, 0);
        Check(ai(RunAt(240, 1), 0.05f, true) <= ai(RunAt(60, 1), 0.05f, false), "very slow gun not sped up", 240, 0, 0);
    }

    // ---- a blocked tank shoving a friendly unit (ypatank CollisionWithBact), 1 s: dt x (mass x 8 x speed + thrust x dt x
    // 100) / unit mass, dropped below 0.05 a frame (game script values: force 2000..26000, masses 40..1550)
    {
        struct Case { float mass, speed, thrust, other; };
        const Case cases[] = { {400, 0, 5000, 400}, {400, 0, 2000, 400}, {1550, 0, 26000, 400}, {400, 0, 4000, 1550},
                               {400, 3, 5000, 400}, {400, 0, 1000, 1550}, {400, 10, 5000, 1550} };
        for ( const Case &c : cases )
        {
            auto shove = [&](const Run &r, bool fix) {
                double moved = 0;
                for ( size_t i = 0; i < r.ticks.size(); i++ )
                {
                    const float dt = r.ticks[i] / 1000.0f;
                    const float v40 = c.mass * 8.0 * fabs(c.speed);
                    const float v41 = c.thrust * (fix ? RefStep(dt, r.high[i]) : dt) * 100.0;
                    const float v127 = dt * ((v40 + v41) / c.other);
                    if ( fix ? (v127 > 0.0f && RateTurnKept(v127, dt, 0.05, r.high[i])) : v127 > 0.05 )
                        moved += v127;
                }
                return moved;
            };
            const double ref = shove(RunAt(60, 1), false);
            for ( double fps : kRates )
            {
                const Run r = RunAt(fps, 1), q = RunAt(fps, 1, true);
                const double now = shove(r, true), old = shove(r, false);
                if ( g_verbose && (fps == 30 || fps == 60 || fps == 144 || fps == 240) )
                    printf("tank shove (mass %.0f speed %.0f thrust %.0f, unit %.0f) at %.0f fps: %.3f in 1 s (today %.3f)\n", c.mass, c.speed, c.thrust, c.other, fps, now, old);
                if ( fps <= 60 )
                    Check(now == old, "tank shove unchanged", fps, now, old);
                else
                    Check(fabs(now - ref) <= 0.02 * ref + 1e-6, "tank shove in one second", fps, now, ref);
                Check(shove(q, true) == shove(q, false), "tank shove, Quest", fps, 0, 0);
            }
        }
        Check(RefStep(0.0045f, false) == 0.0045f && RefStep(0.0045f, true) > 0.018f, "tank shove: the 60 fps thrust step only under the high-rate rules", 240, 0, 0);
    }

    // ---- a car's handbrake (ypacar User_layer): from speed v0, brake every frame (above 4: x (1 - 4 dt, >= 0.1) x 0.1;
    // below 4: stop), then move speed x dt. Ground covered until the car stops
    {
        auto brake = [](const Run &r, float v0, bool fix) {
            float v = v0;
            double dist = 0;
            for ( size_t i = 0; i < r.ticks.size(); i++ )
            {
                const float v78 = r.ticks[i] / 1000.0;
                const float shortBrake = fix ? HandbrakeDamp(v78, r.ticks[i], r.high[i]) : 0.0f;
                if ( fabs(v) >= 4.0 && shortBrake > 0.0f )
                    v *= shortBrake;
                else if ( fabs(v) >= 4.0 )
                {
                    float v75 = 1.0 - v78 * 4.0;
                    if ( v75 < 0.1 )
                        v75 = 0.1;
                    v *= v75 * 0.1;
                }
                else
                    break;
                dist += v * v78;
            }
            return dist;
        };
        for ( float v0 : {8.0f, 20.0f, 50.0f, 100.0f, 300.0f} )
        {
            const double ref = brake(RunAt(60, 2), v0, false);
            for ( double fps : kRates )
            {
                const Run r = RunAt(fps, 2), q = RunAt(fps, 2, true);
                const double now = brake(r, v0, true), old = brake(r, v0, false);
                if ( g_verbose && (fps == 60 || fps == 144 || fps == 240) )
                    printf("car handbrake from %.0f at %.0f fps: %.4f ground (today %.4f)\n", v0, fps, now, old);
                if ( fps <= 60 )
                    Check(now == old, "car handbrake unchanged", fps, now, old);
                else
                    Check(fabs(now - ref) <= (v0 >= 20 ? 0.12 * ref : 0.006), "car handbrake ground covered", fps, now, ref);
                Check(brake(q, v0, true) == brake(q, v0, false), "car handbrake, Quest", fps, 0, 0);
            }
        }
        Check(brake(RunAt(240, 2), 50, false) < 0.4 * brake(RunAt(60, 2), 50, false), "car handbrake at 240 fps stopped short", 240, 0, 0);
    }

    printf("frame_rate_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
