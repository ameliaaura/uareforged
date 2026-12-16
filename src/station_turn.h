#ifndef UA_STATION_TURN_H
#define UA_STATION_TURN_H

// Turning the Host Station: the player who looks from the station (not from one of its guns) turns it with steer left
// and right (keys, mouse steering, controller), at up to twice the station's own turn rate (_maxrot) at full steer, as
// fast as that player can turn the station's view. Its guns and everything mounted on it turn with it. Off, the 1998
// station: steer turns the view only.
//
// A co-op session option (the host's, "Station turning: Off / On", Off by default), carried in the campaign manifest
// (src/coop_manifest.h header byte 62, manifest version 6) and fixed for a mission once it starts; in single player an
// Options switch (Off by default) takes the same path. Never in versus.
//
// In a shared mission only the host turns the station. A guest in the station sends its steer (CK_TURN_INPUT); the host
// takes it from one seat at a time: the first seat that steers holds the helm until it has let go for kHelmGraceMs,
// another seat's steer meanwhile is not used (that player is told who turns it). A seat's input counts for kInputHoldMs
// after its last message (a lost message does not stop the turn, a lost release stops it soon), steers closer than
// kInputGapMs are dropped (a release is always used). The host sends the station's exact heading (CK_TURN_STATE) to every player in the mission:
// every kStateTurningMs while it turns, every kStateRestMs at rest, at once when it stops and to a player who joins; a
// guest eases its station to it, so all agree on the heading to a hundredth of a degree and nobody sees it jump.
//
//   CK_TURN_INPUT (30)  guest -> host   kInputBytes  u32 sequence (nonzero, newer only), i8 steer -100..100 (left
//                                                    negative), u8[3] 0
//   CK_TURN_STATE (31)  host -> guests  kStateBytes  u32 sequence (nonzero, newer only), u16 heading (65536 = a full
//                                                    turn), i16 turn rate (milliradians per second), u8 helm seat
//                                                    (0..3, kNoSeat none), u8[3] 0, u32 host mission time (ms)
//
// No engine headers: tests/station_turn_test.cpp checks it on its own.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace StationTurn
{

// ---- the option ----------------------------------------------------------------------------------------------------
enum Mode : uint8_t
{
    OFF = 0,
    ON = 1,
    MODE_COUNT
};

inline bool ValidMode(int m) { return m >= OFF && m < MODE_COUNT; }
inline const char *Name(int m) { return m == ON ? "On" : m == OFF ? "Off" : "?"; }
inline uint8_t Other(uint8_t m) { return m == ON ? OFF : ON; }
inline bool Decode(int byte, uint8_t *out)
{
    if ( !ValidMode(byte) )
        return false;
    *out = (uint8_t)byte;
    return true;
}

// ---- the numbers ---------------------------------------------------------------------------------------------------
constexpr uint8_t kInputKind = 30, kStateKind = 31;
constexpr uint16_t kInputBytes = 8, kStateBytes = 16;
constexpr int kSeats = 4;
constexpr uint8_t kNoSeat = 255;
constexpr float kRateFactor = 2.0f;        // full steer: this many times the station's _maxrot (radians per second)
constexpr float kRampS = 0.25f;            // from rest to the full rate (and back) in this long
constexpr uint32_t kInputHoldMs = 350;     // a guest's steer counts this long after its last message
constexpr uint32_t kInputGapMs = 40;       // a seat's steers closer than this are dropped (25 a second; a release never is)
constexpr uint32_t kInputSendMs = 100;     // a steering guest sends its steer this often (and at once on a change)
constexpr uint32_t kHelmGraceMs = 500;     // the helm stays with a seat this long after it let go
constexpr uint32_t kStateTurningMs = 100, kStateRestMs = 1000;
constexpr float kEaseRate = 12.0f;         // a guest closes this share of the gap to the host's heading per second
constexpr float kPi = 3.14159265358979f, kTwoPi = 6.28318530717959f;

inline uint32_t Get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void Put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline bool Newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

// a heading in -pi..pi
inline float Wrap(float a)
{
    if ( !(a == a) || a > 1e6f || a < -1e6f )
        return 0.0f;
    a = std::fmod(a, kTwoPi);
    if ( a > kPi )
        a -= kTwoPi;
    else if ( a < -kPi )
        a += kTwoPi;
    return a;
}
// the short way from a to b
inline float Delta(float a, float b) { return Wrap(b - a); }

inline uint16_t PackHeading(float a)
{
    float t = Wrap(a);
    if ( t < 0.0f )
        t += kTwoPi;
    return (uint16_t)((uint32_t)std::lround(t * 65536.0f / kTwoPi) & 0xffff);
}
inline float UnpackHeading(uint16_t v) { return Wrap(v * kTwoPi / 65536.0f); }

// ---- CK_TURN_INPUT -----------------------------------------------------------------------------------------------------
struct Input
{
    uint32_t seq = 0;
    int8_t steer = 0;   // -100 (full left) .. 100 (full right)
};

inline int8_t SteerByte(float s)
{
    const float c = s < -1.0f ? -1.0f : s > 1.0f ? 1.0f : (s == s ? s : 0.0f);
    return (int8_t)std::lround(c * 100.0f);
}

inline void EncodeInput(const Input &in, uint8_t *b)
{
    Put32(b, in.seq);
    b[4] = (uint8_t)in.steer;
    b[5] = b[6] = b[7] = 0;
}

inline bool DecodeInput(const uint8_t *b, size_t n, Input *out)
{
    if ( !b || n != kInputBytes )
        return false;
    Input in;
    in.seq = Get32(b);
    in.steer = (int8_t)b[4];
    if ( in.seq == 0 || in.steer < -100 || in.steer > 100 || b[5] || b[6] || b[7] )
        return false;
    *out = in;
    return true;
}

// ---- CK_TURN_STATE -----------------------------------------------------------------------------------------------------
struct State
{
    uint32_t seq = 0;
    float heading = 0.0f;     // radians, -pi..pi (as the engine's atan2(-m20, m22))
    float rate = 0.0f;        // radians per second
    uint8_t helm = kNoSeat;
    uint32_t hostMs = 0;
};

inline void EncodeState(const State &s, uint8_t *b)
{
    Put32(b, s.seq);
    const uint16_t h = PackHeading(s.heading);
    b[4] = (uint8_t)h;
    b[5] = (uint8_t)(h >> 8);
    const float mr = s.rate * 1000.0f;
    const long r = std::lround(mr < -32767.0f ? -32767.0f : mr > 32767.0f ? 32767.0f : (mr == mr ? mr : 0.0f));
    const uint16_t ru = (uint16_t)(int16_t)r;
    b[6] = (uint8_t)ru;
    b[7] = (uint8_t)(ru >> 8);
    b[8] = s.helm;
    b[9] = b[10] = b[11] = 0;
    Put32(b + 12, s.hostMs);
}

inline bool DecodeState(const uint8_t *b, size_t n, State *out)
{
    if ( !b || n != kStateBytes )
        return false;
    State s;
    s.seq = Get32(b);
    s.heading = UnpackHeading((uint16_t)(b[4] | (b[5] << 8)));
    const int16_t r = (int16_t)(uint16_t)(b[6] | (b[7] << 8));
    s.rate = r / 1000.0f;
    s.helm = b[8];
    s.hostMs = Get32(b + 12);
    if ( s.seq == 0 || r == -32768 || (s.helm >= kSeats && s.helm != kNoSeat) || b[9] || b[10] || b[11] )
        return false;
    *out = s;
    return true;
}

// ---- the host: whose steer turns the station ---------------------------------------------------------------------------
// One seat at a time. Offer: a seat's steer now (nonzero or zero); Steer: the steer in force and the helm seat.
struct Helm
{
    int seat = -1;                 // who holds it (-1 nobody)
    float steer[kSeats] = {0, 0, 0, 0};
    uint32_t heardMs[kSeats] = {0, 0, 0, 0};    // the seat's last input (0 never)
    uint32_t lastActiveMs = 0;     // the holder's last nonzero steer
    uint32_t seq[kSeats] = {0, 0, 0, 0};

    void Clear() { *this = Helm(); }
    void Forget(int s)
    {
        if ( s < 0 || s >= kSeats )
            return;
        steer[s] = 0.0f;
        heardMs[s] = 0;
        seq[s] = 0;
        if ( seat == s )
            seat = -1;
    }

    enum Take
    {
        TAKEN = 0,        // used (the seat holds the helm, or took it)
        HELD_BY_OTHER,    // another seat holds the helm: not used
        STALE,            // an older or repeated sequence
        TOO_FAST,         // a steer closer than kInputGapMs to the seat's last message
        NO_SEAT           // not a seat
    };

    // a seat's steer at `now`; seq 0 = the host's own input (no sequence, no gap rule)
    Take Offer(int s, uint32_t sequence, float value, uint32_t now)
    {
        if ( s < 0 || s >= kSeats )
            return NO_SEAT;
        if ( sequence )
        {
            if ( seq[s] && !Newer(sequence, seq[s]) )
                return STALE;
            // a release is used however soon it comes: dropped, the station would turn on until kInputHoldMs
            if ( value != 0.0f && heardMs[s] && now - heardMs[s] < kInputGapMs )
                return TOO_FAST;
            seq[s] = sequence;
        }
        Expire(now);
        steer[s] = value;
        heardMs[s] = now ? now : 1;
        if ( value != 0.0f && seat < 0 )
            seat = s;
        if ( seat != s )
            return value != 0.0f ? HELD_BY_OTHER : TAKEN;
        if ( value != 0.0f )
            lastActiveMs = now;
        return TAKEN;
    }

    // a held helm let go for kHelmGraceMs, or its seat silent past kInputHoldMs, is free again
    void Expire(uint32_t now)
    {
        if ( seat < 0 )
            return;
        const bool silent = heardMs[seat] == 0 || now - heardMs[seat] >= kInputHoldMs;
        if ( silent )
            steer[seat] = 0.0f;
        if ( steer[seat] == 0.0f && now - lastActiveMs >= kHelmGraceMs )
            seat = -1;
    }

    // the steer in force now (0 when nobody holds the helm)
    float Steer(uint32_t now)
    {
        Expire(now);
        if ( seat < 0 )
            return 0.0f;
        return steer[seat];
    }
};

// The turn rate toward the steer's: full steer is kRateFactor * maxrot, reached within kRampS (and back to rest as
// fast). Left steer turns left; the engine's sub_4A1014 takes the opposite sign (as the 1998 view turn does).
inline float NextRate(float rate, float steer, float maxrot, float dt)
{
    if ( !(dt > 0.0f) || !(maxrot > 0.0f) )
        return 0.0f;
    const float full = kRateFactor * maxrot;
    const float want = -steer * full;
    const float step = full / kRampS * dt;
    const float d = want - rate;
    if ( d > step )
        return rate + step;
    if ( d < -step )
        return rate - step;
    return want;
}

// ---- the host: when the state goes out -------------------------------------------------------------------------------
struct Sender
{
    uint32_t lastMs = 0;
    bool turning = false;
    bool ever = false;
    uint8_t helm = kNoSeat;

    void Clear() { *this = Sender(); }
    // due now: the first, a start or stop of the turn, a new helm, then every kStateTurningMs / kStateRestMs
    bool Due(bool nowTurning, uint8_t nowHelm, uint32_t now) const
    {
        if ( !ever || nowTurning != turning || nowHelm != helm )
            return true;
        return now - lastMs >= (nowTurning ? kStateTurningMs : kStateRestMs);
    }
    void Sent(bool nowTurning, uint8_t nowHelm, uint32_t now)
    {
        ever = true;
        turning = nowTurning;
        helm = nowHelm;
        lastMs = now;
    }
};

// ---- a guest: its station's heading ------------------------------------------------------------------------------------
struct Follow
{
    bool have = false;
    State last;
    uint32_t heardMs = 0;    // this computer's clock when it arrived
    float shown = 0.0f;      // the heading shown now
    bool seeded = false;

    void Clear() { *this = Follow(); }
    bool Take(const State &s, uint32_t now)
    {
        if ( have && !Newer(s.seq, last.seq) )
            return false;
        last = s;
        have = true;
        heardMs = now;
        return true;
    }
    // where the host's station is now: its heading, carried on at its rate for at most 200 ms after the message
    float Target(uint32_t now) const
    {
        const uint32_t age = now - heardMs;
        const float t = (age > 200 ? 200 : age) / 1000.0f;
        return Wrap(last.heading + last.rate * t);
    }
    // the heading to show this frame from the one shown (`current`: the station's heading as this computer has it)
    float Step(float current, uint32_t now, float dt)
    {
        if ( !have )
            return current;
        if ( !seeded )
        {
            shown = current;
            seeded = true;
        }
        const float target = Target(now);
        const float d = Delta(shown, target);
        // far off (a join, a load): at once; otherwise eased
        if ( std::fabs(d) > 0.5f )
            shown = target;
        else
        {
            const float k = dt * kEaseRate;
            shown = Wrap(shown + d * (k > 1.0f ? 1.0f : k));
        }
        return shown;
    }
};

// ---- the heading in a save --------------------------------------------------------------------------------------------
// A station's heading from its rotation matrix as the engine reads it (atan2(-m20, m22)), and the matrix of a heading.
inline float HeadingOf(float m20, float m22) { return std::atan2(-m20, m22); }
inline void MatrixOf(float heading, float m[9])
{
    // RotateY(heading) applied to the identity, as sub_4A1014 builds it from rest
    const float c = std::cos(heading), s = std::sin(heading);
    m[0] = c;  m[1] = 0.0f; m[2] = s;
    m[3] = 0.0f; m[4] = 1.0f; m[5] = 0.0f;
    m[6] = -s; m[7] = 0.0f; m[8] = c;
}
// a save's "matrix = ..." line as src/yw_save.cpp writes it (nine numbers, "%6.5f", "_" between them), and a strict
// reader of it for tests/station_turn_test.cpp: false when the line does not hold nine numbers. The game itself reads
// the line with its own tokenizer in src/world/saveparsers.cpp (which takes the numbers a damaged line has and keeps the
// rest); the test proves that the written precision gives the heading back, not that reader.
inline int FormatMatrix(const float m[9], char *out, size_t cap)
{
    return snprintf(out, cap, "%6.5f_%6.5f_%6.5f_%6.5f_%6.5f_%6.5f_%6.5f_%6.5f_%6.5f", m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8]);
}
inline bool ParseMatrix(const char *s, float m[9])
{
    for ( int i = 0; i < 9; i++ )
    {
        char *end = nullptr;
        m[i] = std::strtof(s, &end);
        if ( end == s )
            return false;
        s = end;
        if ( i < 8 )
        {
            if ( *s != '_' )
                return false;
            s++;
        }
    }
    return *s == '\0' || *s == ' ' || *s == '\n' || *s == '\r' || *s == '\t';
}

} // namespace StationTurn

#endif
