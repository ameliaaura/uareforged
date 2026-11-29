// Frame pacing (src/frame_pacer.h) on a simulated clock: exact sleeps, sleeps that end late by a share of
// their length now and then, sleeps stretched about six times, a one-off 120 ms frame, a swap that takes
// 0.6 ms without waiting for the screen, a cap changed between frames, and no statistics unless asked for. Expected values are written out here, never taken from the code under test.
// No SDL:
//   c++ -std=c++14 -Wall -Isrc tests/frame_pacer_test.cpp -o frame_pacer_test && ./frame_pacer_test
#include "frame_pacer.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace FramePacer;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, std::string(what).c_str(), #cond); failures++; } } while (0)

// a small fixed pseudo-random sequence (the same on every platform)
struct Rng
{
    unsigned s = 12345;
    double Next() { s = s * 1103515245u + 12345u; return ((s >> 8) & 0xFFFF) / 65536.0; }
};

// How the simulated system sleeps.
enum Model { EXACT, SLIP, STRETCH6 };

struct SimClock
{
    double t = 0;
    Model model = EXACT;
    Rng rng;
    double gran = 0;        // 0: any length (nanosleep); 1: whole ms
    unsigned sleepsDone = 0;
    double Now() { return t; }
    void SleepMs(double ms)
    {
        if ( gran > 0 )
            ms = std::floor(ms / gran) * gran;
        double got = ms + 0.03;   // a wake-up takes a little
        if ( model == SLIP && ++sleepsDone % 11 == 0 )
            got += ms * 0.25 * (0.6 + 0.4 * rng.Next());    // the timer slips by up to a quarter of its length now and then
        if ( model == STRETCH6 )
            got = ms * (4.0 + 4.0 * rng.Next()) + 0.5;      // every sleep stretched 4-8 times
        t += got;
    }
    void GiveWay() { t += 0.02; }
};

// The wait of the version before (a fixed 2 ms yield tail, one long sleep), for comparison under the same models.
struct OldPlan
{
    double ratio = 1.0;
    int AskMs(double left) const { if ( left <= 0 ) return 0; const double a = left / ratio; return a < 1 ? 0 : (int)a; }
    void Observe(int asked, double got)
    {
        double r = got / asked; const double most = 2 * ratio + 1;
        r = r < 1 ? 1 : (r > most ? most : r); ratio = 0.75 * ratio + 0.25 * r; if ( ratio > 20 ) ratio = 20;
    }
};

struct Result
{
    double fps = 0, p50 = 0, p95 = 0, yieldPerFrame = 0;
    unsigned late = 0;
};

static double Quant(std::vector<double> v, double q)
{
    std::sort(v.begin(), v.end());
    return v.empty() ? 0 : v[std::min(v.size() - 1, (size_t)(q * (v.size() - 1) + 0.5))];
}

// runs `seconds` of frames with work workMs each (one frame of hitchMs at frame hitchAt) at the cap
static Result Run(Model m, int cap, double workMs, bool oldPlan, double seconds = 20, int hitchAt = -1, double hitchMs = 0,
                  double startRatio = 0)
{
    SimClock c;
    c.model = m;
    const double period = 1000.0 / cap;
    Pacer p;
    p.collect = true;
    p.sleep.gran = 0;
    if ( startRatio > 0 )
        p.sleep.ratio = startRatio;
    OldPlan op;
    double next = 0, yields = 0, last = -1;
    std::vector<double> iv;
    unsigned late = 0;
    int frame = 0;
    while ( c.t < seconds * 1000 )
    {
        if ( last >= 0 && frame > cap )   // the first second learns
            iv.push_back(c.t - last);
        last = c.t;
        c.t += (frame == hitchAt) ? hitchMs : workMs;
        if ( !oldPlan )
            p.Wait(c, period);
        else
        {
            double now = c.t;
            next += period;
            if ( now >= next + period || next > now + 2 * period )
            {
                next = now;
                late++;
            }
            else
                while ( now < next )
                {
                    const double left = next - now;
                    const int ask = left > 2 ? op.AskMs(left - 2) : 0;
                    if ( ask > 0 )
                    {
                        const double t0 = c.t;
                        c.SleepMs(ask);
                        op.Observe(ask, c.t - t0);
                    }
                    else
                    {
                        c.GiveWay();
                        yields += 0.02;
                    }
                    now = c.t;
                }
        }
        frame++;
    }
    Result r;
    r.fps = frame / seconds;
    r.p50 = Quant(iv, 0.5);
    r.p95 = Quant(iv, 0.95);
    r.late = oldPlan ? late : p.stats.late;
    r.yieldPerFrame = (oldPlan ? yields : p.stats.yieldMs) / frame;
    return r;
}

static void Print(const char *what, const Result &r)
{
    std::printf("  %-44s %6.2f fps  p50 %6.2f  p95 %6.2f ms  yield %.2f ms/frame  late %u\n", what, r.fps, r.p50, r.p95,
                r.yieldPerFrame, r.late);
}

// Frame-to-frame times on an exact clock: frame work (with a swap of swapMs that does not wait for the screen),
// one frame of hitchMs at frame hitchAt, the cap changed to cap2 from frame changeAt. Returns the times (ms)
// from frame 1 on.
static std::vector<double> Intervals(int cap, double workMs, double swapMs, int frames, int hitchAt = -1, double hitchMs = 0,
                                     int changeAt = -1, int cap2 = 0)
{
    SimClock c;
    Pacer p;
    p.sleep.gran = 0;
    std::vector<double> iv;
    double last = -1;
    for (int f = 0; f < frames; f++)
    {
        if ( last >= 0 )
            iv.push_back(c.t - last);
        last = c.t;
        c.t += (f == hitchAt ? hitchMs : workMs) + swapMs;
        p.Wait(c, 1000.0 / ((changeAt >= 0 && f >= changeAt) ? cap2 : cap));
    }
    return iv;
}

static bool AllNear(const std::vector<double> &v, size_t from, size_t to, double want, double tol)
{
    for (size_t i = from; i < to && i < v.size(); i++)
        if ( std::fabs(v[i] - want) > tol )
            return false;
    return true;
}

int main()
{
    // --- the sleep model ---
    {
        SleepModel sm;
        sm.gran = 0;
        sm.tail = kTailMinMs;
        CHECK(std::fabs(sm.AskMs(30) - kChunkMs) < 1e-9, "a long wait sleeps in pieces of at most 4 ms");
        CHECK(std::fabs(sm.AskMs(2.5) - 2.0) < 1e-9, "the last piece stops half a millisecond before the deadline");
        CHECK(sm.AskMs(0.55) == 0 && sm.AskMs(-1) == 0, "too close: only yield");
        SleepModel ms;
        ms.tail = kTailMinMs;
        CHECK(ms.AskMs(2.9) == 2.0 && ms.AskMs(1.4) == 0, "whole-ms sleeps (Windows): whole ms, never past the tail");
        SleepModel st;
        for (int i = 0; i < 40; i++)
            st.Observe(4, 24);
        CHECK(st.ratio > 5.5 && st.ratio <= 6.0, "learns a 6x stretch");
        CHECK(st.tail <= kTailMaxMs && st.tail >= kTailMinMs, "the tail stays within its bounds");
        st.Observe(4, 1000000);
        CHECK(st.ratio <= 20.0 && st.tail <= kTailMaxMs, "bounded");
        SleepModel one;
        one.gran = 0;
        one.Observe(4, 800);
        CHECK(one.ratio <= 1.75 + 1e-9, "one 200x hitch on an exact system moves the factor at most from 1 to 1.75");
        SleepModel ex;
        ex.gran = 0;
        for (int i = 0; i < 2000; i++)
            ex.Observe(3.0, 3.04);
        CHECK(ex.tail <= 0.6 && ex.ratio < 1.02, "exact sleeps: a yield tail of about half a millisecond");
    }

    // --- exact sleeps: even at 30, 60 and 120, and cheap ---
    std::printf("simulated pacing, 20 s each (frame work 6 ms):\n");
    for (int cap : {30, 60, 120})
    {
        const double period = 1000.0 / cap;
        const Result r = Run(EXACT, cap, 6, false);
        char what[64];
        std::snprintf(what, sizeof(what), "exact sleeps, cap %d", cap);
        Print(what, r);
        CHECK(std::fabs(r.fps - cap) < 0.2, std::string("exact: the cap's rate at ") + what);
        CHECK(r.p95 <= period + 1.5, std::string("exact: p95 within 1.5 ms of the period at ") + what);
        CHECK(r.yieldPerFrame < 1.0, std::string("exact: under 1 ms of yields a frame at ") + what);
    }

    // --- sleeps that slip by a share of their length now and then: the old wait runs late, this one does not ---
    for (int cap : {30, 60})
    {
        const double period = 1000.0 / cap;
        const Result o = Run(SLIP, cap, 6, true), n = Run(SLIP, cap, 6, false);
        char a[64], b[64];
        std::snprintf(a, sizeof(a), "slipping sleeps, cap %d, the old wait", cap);
        std::snprintf(b, sizeof(b), "slipping sleeps, cap %d, this wait", cap);
        Print(a, o);
        Print(b, n);
        CHECK(std::fabs(n.fps - cap) < 0.2, std::string("slipping: the cap's rate at ") + b);
        CHECK(n.p95 <= period + 1.5, std::string("slipping: p95 within 1.5 ms of the period at ") + b);
        CHECK(n.yieldPerFrame < 1.5, std::string("slipping: yields stay short at ") + b);
        if ( cap == 30 )
            CHECK(o.p95 > period + 1.5, "the model reproduces the old wait missing the 1.5 ms target at 30 (one long sleep slips past its 2 ms tail)");
    }

    // --- sleeps stretched about six times (a busy machine): the rate still holds ---
    for (int cap : {30, 60, 120})
    {
        const Result r = Run(STRETCH6, cap, 6, false);
        char what[64];
        std::snprintf(what, sizeof(what), "sleeps stretched 4-8x, cap %d", cap);
        Print(what, r);
        CHECK(r.fps >= cap * 0.97 && r.fps <= cap + 0.2, std::string("stretched: the cap's rate (within 3 %) at ") + what);
    }

    // --- a one-off hitch: one late frame, then on time again, never a burst to catch up ---
    {
        const Result r = Run(EXACT, 30, 6, false, 20, 300, 120);
        Print("exact sleeps, cap 30, one 120 ms frame", r);
        CHECK(r.late == 1, "a hitch: one frame starts afresh");
        CHECK(std::fabs(r.fps - 30) < 0.3 && r.p95 <= 1000.0 / 30 + 1.5, "and the rest stay on time");
        const Result back = Run(EXACT, 30, 6, false, 20, -1, 0, 20.0);
        Print("exact sleeps, cap 30, factor left at 20", back);
        CHECK(std::fabs(back.fps - 30) < 0.2 && back.yieldPerFrame < 1.0, "a factor left high by a hitch: back to sleeping, not stuck on yields");
    }

    // --- a swap that takes 0.6 ms without waiting for the screen (queued): the counter alone paces, even 33.33 ms ---
    {
        const std::vector<double> q = Intervals(30, 3.0, 0.6, 600);
        CHECK(AllNear(q, 100, q.size(), 1000.0 / 30, 0.05), "a queued 0.6 ms swap: every interval 33.33 ms");
        std::printf("  queued 0.6 ms swap, cap 30: intervals 100..%u all within 0.05 ms of 33.33\n", (unsigned)q.size());
    }

    // --- a 120 ms frame, then normal frames: one rebase, then even 33.33 ms, no burst to catch up ---
    {
        const std::vector<double> h = Intervals(30, 3.0, 0.6, 600, 300, 120);
        // interval 299 runs from frame 299 to 300 (normal); 300 spans the long frame; from 301 on the schedule starts afresh
        CHECK(h[300] > 120, "the long frame itself");
        CHECK(AllNear(h, 301, h.size(), 1000.0 / 30, 0.05), "after it: every interval 33.33 ms again");
        int fast = 0;
        for (size_t i = 301; i < h.size(); i++)
            fast += h[i] < 33.0;
        CHECK(fast == 0, "no frame comes early to make up for it");
        std::printf("  120 ms frame at 300, cap 30: interval 300 = %.2f ms, then %u intervals all within 0.05 ms of 33.33\n", h[300],
                    (unsigned)(h.size() - 301));
    }

    // --- a cap changed between frames counts from the next frame ---
    {
        const std::vector<double> c = Intervals(30, 3.0, 0.0, 400, -1, 0, 200, 60);
        CHECK(AllNear(c, 100, 199, 1000.0 / 30, 0.05), "before: 33.33");
        CHECK(AllNear(c, 200, c.size(), 1000.0 / 60, 0.05), "from the next frame on: 16.67");
        const std::vector<double> d = Intervals(120, 3.0, 0.0, 400, -1, 0, 200, 30);
        CHECK(AllNear(d, 201, d.size(), 1000.0 / 30, 0.05), "120 -> 30: 33.33 from the next frame on");
    }

    // --- no statistics unless asked for ---
    {
        Pacer p;
        SimClock c;
        for (int i = 0; i < 200; i++)
        {
            c.t += 5;
            p.Wait(c, 1000.0 / 60);
        }
        CHECK(p.stats.iv.empty() && p.stats.frames == 0 && p.stats.sleeps == 0 && p.stats.yields == 0 && p.stats.sleepMs == 0,
              "collect off: nothing kept");
    }

    // --- the summary line ---
    {
        Pacer p;
        p.collect = true;
        SimClock c;
        for (int i = 0; i < 100; i++)
        {
            c.t += 5;
            p.Wait(c, 1000.0 / 60);
        }
        const std::string s = p.Summary(60, 1000.0 / 60);
        CHECK(s.find("cap 60: period 16.67 ms, 99 frames") == 0 && s.find("p95 16.6") != std::string::npos &&
              s.find("of the period spent yielding") != std::string::npos, "summary: " + s);
    }

    std::printf("frame_pacer_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
