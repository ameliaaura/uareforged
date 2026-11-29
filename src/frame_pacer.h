#ifndef FRAME_PACER_H_INCLUDED
#define FRAME_PACER_H_INCLUDED

// Waiting for the next frame under a frame cap (the desktop main loop, src/main.cpp). Header only,
// no game or SDL headers: the clock is a template parameter, so tests/frame_pacer_test.cpp drives
// every rule with a simulated clock (exact sleeps, sleeps that run late, sleeps stretched six times,
// a one-off long frame, a swap that takes time).
//
// The wait sleeps in short pieces until shortly before the frame's deadline, then yields to it:
//  - Each sleep asks for at most kChunkMs. That bounds the request, not when the system hands
//    control back: a timer can end late, and some systems let it slip by part of its length. With
//    one long sleep (31 ms at a 30 cap) such a slip could pass the old fixed 2 ms of yields;
//    short requests keep the slip of a single piece small where sleeps are otherwise exact.
//    Measured: on a machine with exact sleeps (a 120 Hz laptop), cap 30 gave p50 / p95 of
//    33.33 / 33.33 ms with about 0.5 ms of yields a frame; on a machine that stretches every
//    sleep (a busy Mac mini: a plain 1 ms sleep lasted up to about 9 ms), single pieces of the
//    wait lasted up to 36 ms, and the rate still held at 30.0 / 60.0 / ~119.5.
//  - The yield tail (the time left to yields before the deadline) follows how late the pieces
//    really end: about half a millisecond where sleeps are exact, at most 4 ms where they are not.
//  - Some systems stretch every sleep by a steady factor (about six times on that busy machine).
//    The plan keeps an average of that factor and asks for correspondingly less, so the frame
//    still starts on time; where sleeps are exact the factor stays 1.
//  - Deadlines advance by one period, read every frame (a changed cap counts from the next frame),
//    so short and long frames average out; a frame more than a period behind (a hitch, a load)
//    starts the schedule afresh once instead of running fast to catch up.
//  - Screen sync changes nothing here: with sync on and a cap below the screen's rate the same
//    deadlines pace the frames and the swap waits for the next refresh.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace FramePacer
{
static const double kChunkMs = 4.0;    // the longest single sleep asked
static const double kTailMinMs = 0.5;  // the yield tail where sleeps are exact
static const double kTailMaxMs = 4.0;  // and at most
static const double kTailPadMs = 0.25; // above the latest a piece has recently ended

// How the system sleeps, learnt from every sleep.
struct SleepModel
{
    double ratio = 1.0;   // how much longer a sleep lasts than asked, on average (1 = exact; at most 20)
    double over = 0.0;    // how much later than expected a piece ended, recently at most (ms, decays)
    double tail = 2.0;    // the yield tail now (ms)
    double gran = 1.0;    // the sleep's granularity (ms; 1 = whole ms, 0 = any length)

    // the sleep to ask for with leftMs to the deadline; 0 = only yield
    double AskMs(double leftMs) const
    {
        const double budget = leftMs - tail;
        if ( budget <= 0 )
            return 0;
        double a = budget / ratio;
        if ( a > kChunkMs )
            a = kChunkMs;
        if ( gran > 0 )
            a = std::floor(a / gran) * gran;
        return a < (gran > 0 ? gran : 0.1) ? 0 : a;
    }

    // a sleep of askedMs lasted gotMs
    void Observe(double askedMs, double gotMs)
    {
        if ( askedMs <= 0 )
            return;
        const double expected = askedMs * ratio;
        if ( askedMs >= 1.0 )
        {
            // one long hitch moves the average at most to twice itself plus one
            double r = gotMs / askedMs;
            const double most = 2.0 * ratio + 1.0;
            r = r < 1.0 ? 1.0 : (r > most ? most : r);
            ratio = 0.75 * ratio + 0.25 * r;
            if ( ratio > 20.0 )
                ratio = 20.0;
        }
        const double late = gotMs - expected;
        over = std::max(late, over * 0.99);
        if ( over < 0 )
            over = 0;
        tail = std::min(kTailMaxMs, std::max(kTailMinMs, over + kTailPadMs));
    }

    // a frame waited without asking for any sleep (the factor said the wait was too short to sleep): the factor
    // eases back toward 1, so sleeping is tried again and the factor learnt again (never stuck on yields after a hitch)
    void YieldedOnly()
    {
        ratio = ratio * 0.97 < 1.0 ? 1.0 : ratio * 0.97;
        over *= 0.97;
        tail = std::min(kTailMaxMs, std::max(kTailMinMs, over + kTailPadMs));
    }
};

// What the pacing did, for the summary line (UA_PACE_LOG): frame-to-frame times and where the wait went.
// Kept only while asked for (Pacer::collect: UA_PACE_LOG, test builds' frame log); the normal path keeps none.
struct Stats
{
    std::vector<float> iv;   // frame-to-frame times (ms; the first 4096 of a report)
    double sleepMs = 0, yieldMs = 0, lastStart = -1;
    unsigned frames = 0, sleeps = 0, yields = 0, late = 0;

    void Start(double now)
    {
        if ( lastStart >= 0 )
        {
            frames++;
            if ( iv.size() < 4096 )
                iv.push_back((float)(now - lastStart));
        }
        lastStart = now;
    }

    // q in 0..1 of the frame times (0 with none)
    double Quantile(double q) const
    {
        if ( iv.empty() )
            return 0;
        std::vector<float> s = iv;
        const size_t i = std::min(s.size() - 1, (size_t)(q * (s.size() - 1) + 0.5));
        std::nth_element(s.begin(), s.begin() + i, s.end());
        return s[i];
    }

    void Reset()
    {
        iv.clear();
        sleepMs = yieldMs = 0;
        frames = sleeps = yields = late = 0;
    }
};

// The wait itself. Clock: double Now() (ms), void SleepMs(double ms) (at its granularity), void GiveWay() (a yield;
// not named Sleep or Yield, which Windows headers define).
struct Pacer
{
    double next = 0;
    bool started = false;
    bool collect = false;   // keep Stats (diagnostics only)
    SleepModel sleep;
    Stats stats;

    // called right after a frame's work (its swap included); returns when the next frame should start
    template <class Clock>
    void Wait(Clock &c, double periodMs)
    {
        double now = c.Now();
        if ( !started )
        {
            started = true;
            next = now;
        }
        next += periodMs;
        if ( now >= next + periodMs || next > now + 2 * periodMs )
        {
            next = now;   // behind by a frame or more (or a stale deadline): start afresh
            if ( collect )
            {
                stats.late++;
                stats.Start(now);
            }
            return;
        }
        bool slept = false;
        while ( now < next )
        {
            const double ask = sleep.AskMs(next - now);
            const double t0 = now;
            if ( ask > 0 )
            {
                c.SleepMs(ask);
                now = c.Now();
                sleep.Observe(ask, now - t0);
                if ( collect )
                {
                    stats.sleepMs += now - t0;
                    stats.sleeps++;
                }
                slept = true;
            }
            else
            {
                c.GiveWay();
                now = c.Now();
                if ( collect )
                {
                    stats.yieldMs += now - t0;
                    stats.yields++;
                }
            }
        }
        if ( !slept )
            sleep.YieldedOnly();
        if ( collect )
            stats.Start(now);
    }

    // the summary line (no trailing newline); the yield share is wall time spent yielding, not measured CPU time
    std::string Summary(int cap, double periodMs) const
    {
        const unsigned f = stats.frames;
        char b[512];
        const double perF = f ? 1.0 / f : 0;
        std::snprintf(b, sizeof(b),
                      "cap %d: period %.2f ms, %u frames: p50 %.2f p95 %.2f max %.2f ms, %u late; per frame sleep %.2f ms "
                      "(%.1f sleeps), yield %.2f ms (%.1f%% of the period spent yielding); sleeps x%.2f, yield tail %.2f ms",
                      cap, periodMs, f, stats.Quantile(0.5), stats.Quantile(0.95), stats.Quantile(1.0), stats.late,
                      stats.sleepMs * perF, stats.sleeps * perF, stats.yieldMs * perF,
                      periodMs > 0 ? 100.0 * stats.yieldMs * perF / periodMs : 0.0, sleep.ratio, sleep.tail);
        return b;
    }
};
}

#endif
