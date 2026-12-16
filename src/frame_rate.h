#ifndef FRAME_RATE_H_INCLUDED
#define FRAME_RATE_H_INCLUDED

#include <cmath>
#include <algorithm>
#include <cstdint>
#include <vector>

// Frame-rate independent versions of the 1998 code that counted frames instead of time.
//
// Since 0.8.5 the desktop game clock runs at a fixed 1084 game ticks per real second at any
// frame rate (game_clock.h) and the frame cap follows the display (120/144/240 Hz). Code that
// did something "once per frame" (multiply a speed by 0.8, add 37 to a steering slider, scan
// 7 map cells) did it 2.4x as often per second at 144 fps as at the 60 fps the game was tuned
// for. The helpers below scale that per-frame step by the frame's length, so a second of play
// gives the same result at 20, 30, 60, 144 or 240 fps as at 60 fps.
//
// The Quest keeps its own display-clock timing (main.cpp), so there every helper is the
// 1998 per-frame step, unchanged.
//
// Pure logic, no SDL: unit-tested in tests/frame_rate_test.cpp.
namespace FrameRate
{

// Game ticks of one frame at the 60 fps cap (1084 ticks per real second / 60).
static const float kRefTicks = 1084.0f / 60.0f;
// Measured time (1/1024 s, the engine timer's unit) of one frame at 60 fps.
static const float kRefMeasured = 1024.0f / 60.0f;

#ifdef __ANDROID__
static const bool kPerFrame = true;
#else
static const bool kPerFrame = false;
#endif

// The rules the frame-rate fixes below follow, chosen by the world once per frame (RateMode)
// and passed to each helper as `high`:
//   false = the 1998 rules: every frame worked out exactly as before. Always on the Quest, and
//           at once while the frame cap or the screen that paces the frames holds the game to
//           60 fps or below (`pacedHz`, 1..62: a 60 Hz screen's cap is 61);
//   true  = the high-rate rules: the 1998 per-frame steps handed out per 60 fps frame of time.
// Without a cap that decides it (no cap, or a cap above 62 on a machine that may not reach it)
// the rate is measured: a running estimate of the frame length, each frame counting as at most
// two 60 fps frames (one hitch does not drop a 144 fps game into the 1998 rules), with
// hysteresis (high rules below ~16.1 ticks a frame, ~67 fps; back to the 1998 rules above ~17.3,
// ~63 fps), so a game hovering near the line does not flip every frame. Leaving the high-rate
// rules also needs slow frames in a row: 6 frames of 17.3 ticks or more (a single hitch near the
// line changes nothing), or 2 frames of 30 ticks or more (a drop to 20-30 fps leaves at once). The estimate starts
// at a 60 fps frame (1998 rules) at mission start, after a hold (menu, pause), and whenever the
// paced rate changes (a settings change, the benchmark's end). Owned by the world (yw.h),
// reset with the mission; no state in this header.
struct RateMode
{
    bool high = false;
    bool started = false;
    float est = kRefTicks;  // estimated game ticks a frame
    uint32_t paced = 0;     // the paced rate the estimate was made under
    int slowRun = 0;        // slow frames in a row (17.3 ticks or more)
    int crawlRun = 0;       // very slow frames in a row (30 ticks or more, ~36 fps or less)
};

static const uint32_t kPacedSixtyMax = 62;

inline void RateRestart(RateMode &m)
{
    m.started = false;
}

inline bool RateUpdate(RateMode &m, int ticks, uint32_t pacedHz, bool perFrame = kPerFrame)
{
    if ( perFrame )
    {
        m.high = false;
        return false;
    }
    if ( !m.started || pacedHz != m.paced )
    {
        m.started = true;
        m.paced = pacedHz;
        m.est = kRefTicks;
        m.high = false;
        m.slowRun = m.crawlRun = 0;
    }
    if ( pacedHz > 0 && pacedHz <= kPacedSixtyMax )
    {
        m.high = false;
        return false;
    }
    if ( ticks > 0 )
    {
        const float t = std::min((float)ticks, 2.0f * kRefTicks);
        m.est += 0.05f * (t - m.est);
        m.slowRun = (float)ticks >= kRefTicks - 0.8f ? m.slowRun + 1 : 0;
        m.crawlRun = ticks >= 30 ? m.crawlRun + 1 : 0;
    }
    if ( !m.high && m.est < kRefTicks - 2.0f )
        m.high = true;
    else if ( m.high && ((m.est > kRefTicks - 0.8f && m.slowRun >= 6) || m.crawlRun >= 2) )
    {
        m.high = false;
        m.est = std::max(m.est, kRefTicks);   // measured again from a 60 fps frame: no quick flip back
    }
    return m.high;
}

// How many 60 fps frames a frame of `seconds` (game time, ticks / 1000) is worth: for per-frame
// thresholds (1 on the Quest).
inline float FrameScale(float seconds, bool perFrame = kPerFrame)
{
    if ( perFrame )
        return 1.0f;
    return seconds * 1000.0f / kRefTicks;
}

// A tank turns towards the ground under it by at most maxrot * 2 * frame time a frame, and the
// 1998 code then drops a turn below a fixed minimum (`deadzone`: no jitter on nearly flat
// ground). At the 60 fps cap the most a frame may turn is above that minimum, so the minimum
// only acts on the angle that is left. At high frame rates the most a frame may turn falls
// below the minimum (maxrot 0.5: above ~108 fps for 0.01, ~155 fps for 0.007), every turn is
// dropped and the tank no longer tilts on slopes. True when the capped turn is to be kept all
// the same: the 60 fps frame could turn more than the minimum and the angle left is above it,
// which is exactly when the 60 fps code turned. Only under the high-rate rules (`high`,
// RateMode): never under the 1998 rules or on the Quest, where the 1998 comparison runs alone.
//
// CappedTurnKept is the same rule for any turn capped at `maxPerSecond` x frame time and then
// dropped below `deadzone` (station and pedestal guns aiming at a target, ypagun).
inline bool CappedTurnKept(float angleLeft, float maxPerSecond, float deadzone, bool high)
{
    if ( !high )
        return false;
    return maxPerSecond * (kRefTicks / 1000.0f) > deadzone && std::fabs(angleLeft) > deadzone;
}

inline bool SlopeTurnKept(float angleLeft, float maxrot, float deadzone, bool high)
{
    return CappedTurnKept(angleLeft, maxrot * 2.0f, deadzone, high);
}

// A turn worked out as a rate x frame time (a gun the player aims: slider x maxrot x frame time)
// that the 1998 code dropped below a fixed `deadzone` per frame. The same minimum per frame
// is a larger minimum RATE the shorter the frame: at 240 fps a quarter of the stick or mouse
// travel that moved the gun at 60 fps did nothing. True when the turn is kept. Under the 1998
// rules: the 1998 test, unchanged; under the high-rate rules the turn is judged as if the frame
// were a 60 fps frame, so the same rate moves the gun at any frame rate.
// (`deadzone` is a double, as the 1998 literals were: the same comparison bit for bit.)
inline bool RateTurnKept(float turn, float seconds, double deadzone, bool high)
{
    const float ref = kRefTicks / 1000.0f;
    if ( !high || seconds <= 0.0f )
        return std::fabs(turn) > deadzone;
    return std::fabs(turn) * (ref / seconds) > deadzone;
}

// A tank that is blocked shoves the unit in its way by frame time x (speed term + thrust term),
// and the 1998 thrust term is itself thrust x frame time, so the shove per second fell with the
// square of the frame time (a quarter at 240 fps) and then dropped below the 0.05 minimum
// altogether (judged with RateTurnKept). The time step to use for such a term that the 1998 code
// multiplied by the frame time a second time: the frame's own under the 1998 rules (unchanged),
// one 60 fps frame under the high-rate rules.
inline float RefStep(float seconds, bool high)
{
    if ( !high )
        return seconds;
    return kRefTicks / 1000.0f;
}

// The factor `f` that the 1998 code applied to a speed once per frame (brakes, drift), for a
// frame of `ticks` game ticks. The unit then moves speed x frame time, so at the 60 fps cap a
// braking unit covers v0 * T * f / (1 - f) (T = one 60 fps frame) before it stops. f^(ticks/T)
// would keep the speed-over-time curve but not that distance (more, smaller steps cover up to
// 20 % (f 0.7) / 75 % (f 0.35) more ground at high frame rates); 1 / (1 + (ticks/T)(1-f)/f)
// gives exactly f at 60 fps and the SAME braking distance at any frame rate (the speed then
// falls a little faster at high rates: the stop comes up to ~15 % sooner over the same ground).
inline float Damp(float f, int ticks, bool perFrame = kPerFrame)
{
    if ( perFrame )
        return f;
    if ( ticks <= 0 || f <= 0.0f )
        return ticks <= 0 ? 1.0f : f;
    return 1.0f / (1.0f + ((float)ticks / kRefTicks) * (1.0f - f) / f);
}

// A car's handbrake (ypacar User_layer): above speed 4 the 1998 code multiplied the speed by
// (1 - 4 x frame time, at least 0.1) x 0.1 once per frame, and stopped the car once it was below 4,
// so at 240 fps the car lost nine tenths of its speed four times as often and covered about a
// quarter of the ground it covered at 60 fps before it stopped. The factor for a frame shorter
// than a 60 fps frame: the 60 fps factor through Damp, which gives the same braking distance.
// 0 = use the 1998 factor unchanged (the 1998 rules).
inline float HandbrakeDamp(float seconds, int ticks, bool high)
{
    const float ref = kRefTicks / 1000.0f;
    (void)seconds;
    if ( !high || ticks <= 0 )
        return 0.0f;
    float f = 1.0f - ref * 4.0f;
    if ( f < 0.1f )
        f = 0.1f;
    return Damp(f * 0.1f, ticks, false);
}

// Work that the 1998 code did `perFrame` items per frame (e.g. map cells an AI host station
// scans): the items for a frame of `ticks` game ticks, the fraction carried in `acc`.
inline int Steps(float &acc, int perFrame, int ticks, bool perFrame1998 = kPerFrame)
{
    if ( perFrame1998 )
        return perFrame;
    if ( ticks > 0 )
        acc += (float)perFrame * ((float)ticks / kRefTicks);
    int n = (int)acc;
    if ( n < 0 )
        n = 0;
    acc -= (float)n;
    return n;
}

// An amount the 1998 code took off once per frame while a condition held (a unit scraping the
// ground loses energy every frame it touches): the share for this frame. A single touch after
// a gap of at least one 60 fps frame counts in full, as before; touching on every frame costs
// the same per second as touching every frame at 60 fps. `now` and `last` are game ticks.
inline float RepeatShare(int32_t now, int32_t &last, bool perFrame = kPerFrame)
{
    if ( perFrame )
        return 1.0f;
    const int32_t gap = now - last;
    last = now;
    if ( gap < 0 || (float)gap >= kRefTicks )
        return 1.0f;
    return (float)gap / kRefTicks;
}

// Sector power (yw DoSectorsEnergyRecalc): the 1998 code did one step of its sweep over the
// power stations per rendered frame (one station, or publishing the sums to the map), so the
// sweep took 2.4x less time at 144 fps than at 60 fps. Under the 1998 rules: one step every
// frame, as before (`acc` is left alone). Under the high-rate rules: one step per 60 fps frame of
// game time (Steps), the fraction carried in `acc`, at most kMaxSweepSteps a frame (a long hitch
// does not sweep the map several times over; the rest is dropped).
static const int kMaxSweepSteps = 8;
inline int SweepSteps(float &acc, int ticks, bool high)
{
    if ( !high )
        return 1;
    const int n = Steps(acc, 1, ticks, false);
    return n > kMaxSweepSteps ? kMaxSweepSteps : n;
}

// Miniguns (ypabact FireMinigun): every frame the gun fires, each unit in the beam loses
// trunc(gun power x frame time x (100 - shield) x k) energy, and a shooter that is not a gun
// pays gun power x frame time / 300 from its whole-number energy, which costs at least one whole
// point a frame. At 240 fps a frame is a quarter of a 60 fps frame, so small hits truncate to 0
// while the shooter still pays a full point a frame (up to 4x the cost, none of the damage).
// Under the 1998 rules both run as before, per frame. Under the high-rate rules:
//
// The shooter's cost (MinigunGate): firing time is counted per shooter and charged in 60 fps
// frames of 18 or 19 whole ticks (as the clock splits a second at 60 fps), each with the 1998
// expression, so the cost per second and its rounding are those of 60 fps. A burst starts with
// one 60 fps frame charged at once, as a single 60 fps frame of fire cost; a burst ends when the
// gun did not fire on the previous world frame (a release, the Pause key, the menu: paused and held
// frames count, yw.cpp _fireFrame).
//
// The damage (MinigunHits): each unit the beam really hits on a frame earns that frame's share
// of the 60 fps damage per tick ((56 x d18 + 4 x d19) / 1084, d18 / d19 = the 1998 damage of an
// 18 / 19-tick frame on that unit: the 60 fps rounding), and whole points (to the nearest) are
// delivered to that unit. Its remainder (under half a point) is dropped as soon as a frame passes without a hit (contact ended), so
// nothing is ever owed to a unit the beam has left, and time spent firing at nothing or at
// another unit never adds to a hit. A unit in the beam for 2 frames of 10 at 240 fps gets the
// share of those 2 frames' time.
struct MinigunGate
{
    float pending = 0.0f;  // seconds fired, not yet charged
    float tickFrac = 0.0f; // the part of a tick not yet handed out
    uint32_t frame = 0;    // the world frame of the last shot
    bool live = false;
};

// The gun fired on world frame `frame` for `seconds` (ticks / 1000).
inline void MinigunFire(MinigunGate &g, uint32_t frame, float seconds)
{
    const bool fresh = !g.live || (frame != g.frame && frame != g.frame + 1);
    g.live = true;
    g.frame = frame;
    if ( seconds <= 0.0f )
        return;
    if ( fresh )
    {
        g.pending = kRefTicks / 1000.0f;   // the burst's first 60 fps frame, at once
        g.tickFrac = 0.0f;
    }
    else
        g.pending += seconds;
}

// The next 60 fps frame of firing to charge (seconds of 18 or 19 whole ticks), 0 = none left.
inline float MinigunCostChunk(MinigunGate &g)
{
    const float ref = kRefTicks / 1000.0f;
    if ( g.pending < ref - 0.0001f )
        return 0.0f;
    const float ticks = std::floor(g.tickFrac + kRefTicks);
    g.tickFrac += kRefTicks - ticks;
    const float d = ticks / 1000.0f;
    g.pending -= d;
    return d;
}

struct MinigunHits
{
    struct Contact
    {
        uint32_t unit = 0;   // the unit's id
        uint32_t frame = 0;  // the world frame of its last hit
        float share = 0.0f;  // damage earned, not yet delivered (-0.5 .. 0.5 of a point)
    };
    // one entry for every unit hit this frame or the frame before; an entry whose contact ended is used again, so the
    // list holds as many units as the beam hits at once and stops allocating once it has grown to that
    std::vector<Contact> c;
};

// Unit `unit` is hit on world frame `frame`, `ticks` long; `d18` / `d19`: the 1998 damage of an 18 / 19-tick frame on
// it. The whole points to deliver now.
inline int MinigunHitPoints(MinigunHits &h, uint32_t unit, uint32_t frame, int ticks, int d18, int d19)
{
    MinigunHits::Contact *c = nullptr, *ended = nullptr;
    for ( MinigunHits::Contact &k : h.c )
    {
        const bool live = k.frame == frame || k.frame + 1 == frame;
        if ( k.unit == unit )
            c = &k;
        else if ( !live && !ended )
            ended = &k;
    }
    if ( c && c->frame != frame && c->frame + 1 != frame )
        c->share = 0.0f;   // contact ended since its last hit: the remainder is gone
    if ( !c )
    {
        if ( ended )
            c = ended;
        else
        {
            h.c.push_back(MinigunHits::Contact());
            c = &h.c.back();
        }
        c->unit = unit;
        c->share = 0.0f;
    }
    c->frame = frame;
    if ( ticks > 0 )
        c->share += (float)ticks * (56.0f * d18 + 4.0f * d19) / 1084.0f;
    const int n = (int)std::floor(c->share + 0.5f);   // to the nearest point: a short contact is not cut short
    c->share -= (float)n;
    return n;
}

// Steering sliders (winp GetSlider): a key, a stick axis, a hat or the mouse moves a value in
// -300..300. 1998, once per frame: a held key adds 37; a stick/hat moves 37 toward its
// position; the mouse adds 8 per pixel moved; with no key held / no mouse motion the value
// decays to 8/10 (integer). Here the same per 60 fps frame, scaled by the frame's measured time
// (1/1024 s), so the ramp-up and release take the same real time at any frame rate.
//
// The mouse: at high frame rates many frames see no motion event although the mouse is moving
// (a 125 Hz mouse reports every 8 ms, a 240 fps frame lasts 4 ms). The decay starts only once
// the mouse has been still for kMouseStill (at 60 fps: the first frame without motion, as
// before), and then covers all the still time.
struct Slider
{
    float pos = 0.0f;     // -300..300
    float still = 0.0f;   // mouse: measured time since the last motion
};

static const float kSliderMax = 300.0f;
static const float kSliderStep = 37.0f;
static const float kSliderDecay = 0.8f;
static const float kMouseStill = 0.7f * kRefMeasured;
static const float kMaxFrameMeasured = 1024.0f; // a frame counts as at most 1 s

inline float ClampSlider(float v)
{
    if ( v > kSliderMax )
        return kSliderMax;
    if ( v < -kSliderMax )
        return -kSliderMax;
    return v;
}

inline void SliderDecay(Slider &s, float measured)
{
    // 8/10 per 60 fps frame; the 1998 integer division also dropped the fraction (on average
    // ~0.45 a frame), which is what brought small values to 0: kept, scaled the same way
    const float r = measured / kRefMeasured;
    const float mag = fabsf(s.pos) * powf(kSliderDecay, r) - 0.45f * r;
    s.pos = mag < 1.0f ? 0.0f : (s.pos < 0.0f ? -mag : mag); // 1998: 8 * 1 / 10 = 0
}

inline float FrameMeasured(float measured)
{
    if ( measured < 0.0f )
        return 0.0f;
    return measured > kMaxFrameMeasured ? kMaxFrameMeasured : measured;
}

// A key bound to the slider, held or not.
inline float SliderKey(Slider &s, bool down, float measured)
{
    measured = FrameMeasured(measured);
    if ( down )
        s.pos += kSliderStep * (measured / kRefMeasured);
    else
        SliderDecay(s, measured);
    s.pos = ClampSlider(s.pos);
    return s.pos / kSliderMax;
}

// A stick axis / hat / throttle, at `target` (-300..300): slews toward it, never decays.
inline float SliderSlew(Slider &s, float target, float measured)
{
    measured = FrameMeasured(measured);
    const float step = kSliderStep * (measured / kRefMeasured);
    if ( s.pos > target )
    {
        s.pos -= step;
        if ( s.pos < target )
            s.pos = target;
    }
    else if ( s.pos < target )
    {
        s.pos += step;
        if ( s.pos > target )
            s.pos = target;
    }
    s.pos = ClampSlider(s.pos);
    return s.pos / kSliderMax;
}

// The mouse moved `move` pixels on this axis this frame (0 = no motion event).
inline float SliderMouse(Slider &s, int move, float measured)
{
    measured = FrameMeasured(measured);
    if ( move )
    {
        s.pos += (float)move * 8.0f;
        s.still = 0.0f;
    }
    else
    {
        const float before = s.still;
        s.still += measured;
        if ( s.still > 1.0e6f )
            s.still = 1.0e6f;
        if ( s.still >= kMouseStill )
            SliderDecay(s, before >= kMouseStill ? measured : s.still);
    }
    s.pos = ClampSlider(s.pos);
    return s.pos / kSliderMax;
}

}

#endif
