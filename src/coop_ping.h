#ifndef UA_COOP_PING_H
#define UA_COOP_PING_H

// 2026-12-14: the idea of a middle click on the tactical map that marks a place for the other players, drawn for a few
// seconds in the player's colour as a square that keeps opening out, is adapted from UA-Coop-Edition by Lukimator
// (commit 948dc17, GPL-2; their CoopPing / CoopPingAdd and the map drawing in sb_0x4f8f64__sub1). The messages, the
// host's checks, the kinds, the 3D marker and everything below are this game's own.
//
// Pings in a shared-station mission (src/net_shared.h): any player marks a place, on the tactical map (middle click) or
// under the sight in the 3D view (its own key, src/yw.h INPUT_BIND_COOP_PING), and every player sees it for kShowMs in
// the pinging player's seat colour with their name. What lies under the ping gives it its meaning (Classify): an enemy
// unit, station or building is "attack this" (a unit's ping follows it while it lives), an own or allied one "help
// here", anything else "look here".
//
// The host decides. Two control kinds of the co-op channel (src/coop_control.h):
//   CK_PING_ASK (43)  guest -> host  kAskBytes   a guest's ping: its number, where it pointed (map or view), the place,
//                                                 the unit it pointed at (0 none). The host takes the seat from the
//                                                 connection, checks the place (inside the map), the unit (alive, seen
//                                                 by the shared side), the rate (kRateCount in kRateWindowMs per seat;
//                                                 more are dropped without an answer), classifies it from its own world
//                                                 and sends it to everyone.
//   CK_PING (44)      host -> guests kPingBytes  a ping as the host made it: its serial (per mission), the seat and its
//                                                 roster generation, the kind, the source, the place and the unit.
// The host's own pings take the same checks and go out the same way. Nothing of it exists outside a shared mission:
// single player and versus never register, send or draw any of it.
//
// No engine headers: tests/coop_ping_test.cpp checks the rules on their own.

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

class NC_STACK_ypaworld;
struct TInputState;
typedef std::vector<uint8_t> CmdStream;   // (as src/system/gfx.h)

namespace CoopPing
{

enum : uint8_t
{
    kAskKind = 43,
    kPingKind = 44
};

constexpr int kSeats = 4;                  // src/net_seats.h kSeats; seat 0 is the host
constexpr uint32_t kShowMs = 4000;         // how long a ping is shown
constexpr uint32_t kPulseMs = 1000;        // one opening-out of the map ring
constexpr int kRateCount = 4;              // at most this many pings ...
constexpr uint32_t kRateWindowMs = 10000;  // ... per seat in this time; more are dropped quietly
constexpr int kBoardMax = 8;               // pings shown at once (the oldest gives way)
constexpr int kAskBudget = 8;              // the host reads at most this many asks of a seat per kRateWindowMs, refused or not
constexpr uint16_t kAskBytes = 20, kPingBytes = 28;

enum Kind : uint8_t
{
    PK_LOOK = 0,     // look here: a place
    PK_HELP = 1,     // help here: an own or allied unit or building
    PK_ATTACK = 2,   // attack this: an enemy unit, station or building
    PK_COUNT
};

enum Source : uint8_t
{
    SRC_MAP = 0,     // the tactical map
    SRC_VIEW = 1,    // the 3D view
    SRC_COUNT
};

inline const char *KindName(int k) { return k == PK_ATTACK ? "attack" : k == PK_HELP ? "help" : k == PK_LOOK ? "look" : "?"; }
inline const char *SourceName(int s) { return s == SRC_VIEW ? "view" : s == SRC_MAP ? "map" : "?"; }

inline void Put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t Get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void PutF(uint8_t *p, float f) { uint32_t v; memcpy(&v, &f, 4); Put32(p, v); }
inline float GetF(const uint8_t *p) { uint32_t v = Get32(p); float f; memcpy(&f, &v, 4); return f; }
inline bool Finite(float f) { return f == f && f < 1e9f && f > -1e9f; }
// serials wrap; 0 is never one
inline bool Newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

// ---- what lies under a ping ------------------------------------------------------------------------------------------
enum Side : uint8_t
{
    SIDE_NONE = 0,   // nothing there (or nothing alive)
    SIDE_OURS = 1,   // the shared station's side or an ally
    SIDE_ENEMY = 2
};

// a unit wins over the sector's building; nothing there is a place to look at
inline Kind Classify(Side unit, Side building)
{
    const Side s = unit != SIDE_NONE ? unit : building;
    return s == SIDE_ENEMY ? PK_ATTACK : s == SIDE_OURS ? PK_HELP : PK_LOOK;
}

// ---- CK_PING_ASK -------------------------------------------------------------------------------------------------------
// payload, little-endian: 0 u32 ask number (nonzero)  4 u8 source  5 u8[3] 0  8 f32 x  12 f32 z  16 u32 unit (0 none)
struct Ask
{
    uint32_t number = 0;
    uint8_t source = SRC_MAP;
    float x = 0.0f, z = 0.0f;
    uint32_t unit = 0;
};

inline void EncodeAsk(const Ask &a, uint8_t *b)
{
    memset(b, 0, kAskBytes);
    Put32(b, a.number);
    b[4] = a.source;
    PutF(b + 8, a.x);
    PutF(b + 12, a.z);
    Put32(b + 16, a.unit);
}

inline bool DecodeAsk(const uint8_t *b, size_t n, Ask *out)
{
    if ( !b || n != kAskBytes )
        return false;
    Ask a;
    a.number = Get32(b);
    a.source = b[4];
    a.x = GetF(b + 8);
    a.z = GetF(b + 12);
    a.unit = Get32(b + 16);
    if ( a.number == 0 || a.source >= SRC_COUNT || b[5] || b[6] || b[7] || !Finite(a.x) || !Finite(a.z) )
        return false;
    *out = a;
    return true;
}

// ---- CK_PING -----------------------------------------------------------------------------------------------------------
// payload: 0 u32 serial (nonzero)  4 u8 seat (0..3)  5 u8 kind  6 u8 source  7 u8 0  8 u32 the seat's generation
// (nonzero)  12 f32 x  16 f32 z  20 u32 unit (0 for a look ping, else nonzero)  24 u32 host mission time (ms)
struct Ping
{
    uint32_t serial = 0;
    uint8_t seat = 0, kind = PK_LOOK, source = SRC_MAP;
    uint32_t generation = 0;
    float x = 0.0f, z = 0.0f;
    uint32_t unit = 0;
    uint32_t hostMs = 0;
};

inline void EncodePing(const Ping &p, uint8_t *b)
{
    memset(b, 0, kPingBytes);
    Put32(b, p.serial);
    b[4] = p.seat;
    b[5] = p.kind;
    b[6] = p.source;
    Put32(b + 8, p.generation);
    PutF(b + 12, p.x);
    PutF(b + 16, p.z);
    Put32(b + 20, p.unit);
    Put32(b + 24, p.hostMs);
}

// a look ping names no unit; a help or attack ping may name one (a building's has none)
inline bool DecodePing(const uint8_t *b, size_t n, Ping *out)
{
    if ( !b || n != kPingBytes )
        return false;
    Ping p;
    p.serial = Get32(b);
    p.seat = b[4];
    p.kind = b[5];
    p.source = b[6];
    p.generation = Get32(b + 8);
    p.x = GetF(b + 12);
    p.z = GetF(b + 16);
    p.unit = Get32(b + 20);
    p.hostMs = Get32(b + 24);
    if ( p.serial == 0 || p.seat >= kSeats || p.kind >= PK_COUNT || p.source >= SRC_COUNT || b[7] || p.generation == 0 ||
         !Finite(p.x) || !Finite(p.z) || (p.kind == PK_LOOK && p.unit != 0) )
        return false;
    *out = p;
    return true;
}

// ---- the host's checks ----------------------------------------------------------------------------------------------
// The level box: x from 0 to width, z from 0 down to -height (world units, src/world/consts.h CVSectorLength a sector)
inline bool InMap(float x, float z, float width, float height)
{
    return Finite(x) && Finite(z) && width > 0.0f && height > 0.0f && x >= 0.0f && x <= width && z <= 0.0f && z >= -height;
}

// Per seat: at most kRateCount pings in any kRateWindowMs. A refused ping does not count.
struct RateWindow
{
    uint32_t at[kRateCount] = {0};
    int n = 0;
    void Reset() { n = 0; }
    bool Allow(uint32_t now)
    {
        int k = 0;
        for ( int i = 0; i < n; i++ )
            if ( now - at[i] < kRateWindowMs )
                at[k++] = at[i];
        n = k;
        if ( n >= kRateCount )
            return false;
        at[n++] = now;
        return true;
    }
};

// Every ask a seat sends counts here, refused or not, before the host reads it or looks anything up in its world: a
// seat that sends more than kAskBudget in a window gets the rest dropped unread (a player's own game sends kRateCount at
// most). Without it refused asks, which do not use the ping allowance, would cost the host a search and a log line each.
struct AskBudget
{
    uint32_t start = 0;
    int n = 0;
    int dropped = 0;        // dropped in this window
    bool any = false;
    bool Allow(uint32_t now)
    {
        if ( !any || now - start >= kRateWindowMs )
        {
            any = true;
            start = now;
            n = 0;
            dropped = 0;
        }
        if ( n >= kAskBudget )
        {
            dropped++;
            return false;
        }
        n++;
        return true;
    }
};

enum Verdict : uint8_t
{
    V_OK = 0,
    V_NO_SEAT,        // the connection holds no seat in this mission (or a seat still joining it)
    V_NOT_IN_MAP,     // the place is outside the level box
    V_TARGET_GONE,    // the unit it names is not there or not alive
    V_TARGET_UNSEEN,  // the shared side does not see that unit
    V_TOO_FAST,       // over the seat's rate
    V_COUNT
};
inline const char *VerdictName(int v)
{
    static const char *const n[V_COUNT] = {"ok", "no seat", "outside the map", "target gone", "target not seen", "too fast"};
    return v >= 0 && v < V_COUNT ? n[v] : "?";
}

struct Facts
{
    bool seated = false;       // the sender's connection holds an admitted seat
    float x = 0.0f, z = 0.0f;
    float width = 0.0f, height = 0.0f;
    uint32_t unit = 0;         // the unit named (0 none)
    bool unitAlive = false;    // ... on the host, alive
    bool unitSeen = false;     // ... seen by the shared side
    float unitX = 0.0f, unitZ = 0.0f;   // ... its own place on the host, which the ping takes instead of x, z
};

// The rate is taken last, so only a ping that would be shown uses up the seat's allowance.
inline Verdict Check(const Facts &f, RateWindow &rate, uint32_t now)
{
    if ( !f.seated )
        return V_NO_SEAT;
    if ( !InMap(f.x, f.z, f.width, f.height) )
        return V_NOT_IN_MAP;
    if ( f.unit && !f.unitAlive )
        return V_TARGET_GONE;
    if ( f.unit && !f.unitSeen )
        return V_TARGET_UNSEEN;
    // the place sent out is the unit's own: it must be inside the level box too
    if ( f.unit && !InMap(f.unitX, f.unitZ, f.width, f.height) )
        return V_NOT_IN_MAP;
    if ( !rate.Allow(now) )
        return V_TOO_FAST;
    return V_OK;
}

// ---- a guest's checks of the host's ping --------------------------------------------------------------------------------
// shown only when the seat is still held by the player who pinged (the same nonzero generation) and the place lies inside
// this computer's level box; DecodePing has checked the rest
enum GuestVerdict : uint8_t
{
    G_OK = 0,
    G_OTHER_PLAYER,   // the seat changed hands since (or is free)
    G_NOT_IN_MAP
};
inline GuestVerdict GuestCheck(const Ping &p, uint32_t seatGeneration, float width, float height)
{
    if ( seatGeneration == 0 || seatGeneration != p.generation )
        return G_OTHER_PLAYER;
    if ( !InMap(p.x, p.z, width, height) )
        return G_NOT_IN_MAP;
    return G_OK;
}

// ---- what is shown ------------------------------------------------------------------------------------------------------
struct Shown
{
    Ping ping;
    uint32_t bornMs = 0;    // this computer's clock when it arrived
};

// The pings on show: a newer serial only (an older or repeated one is ignored); a seat's new ping replaces its older
// one; when full, the oldest gives way. Expire drops what has been shown for kShowMs. Forget drops a ping whose seat
// is no longer held by the player who made it (the seat was given up or taken by someone else), so a ping on show never
// takes the next player's name.
struct Board
{
    Shown item[kBoardMax];
    int n = 0;
    uint32_t last = 0;      // the newest serial taken (0: none this mission)

    void Clear() { n = 0; last = 0; }
    bool Add(const Ping &p, uint32_t now)
    {
        if ( p.serial == 0 || (last && !Newer(p.serial, last)) )
            return false;
        last = p.serial;
        for ( int i = 0; i < n; i++ )
            if ( item[i].ping.seat == p.seat )
            {
                Remove(i);
                break;
            }
        if ( n == kBoardMax )
            Remove(0);
        item[n].ping = p;
        item[n].bornMs = now;
        n++;
        return true;
    }
    void Remove(int i)
    {
        for ( int k = i; k + 1 < n; k++ )
            item[k] = item[k + 1];
        n--;
    }
    // generation[s]: seat s's generation now (0 when free); returns how many were dropped
    int Forget(const uint32_t generation[kSeats])
    {
        int k = 0;
        for ( int i = 0; i < n; i++ )
            if ( item[i].ping.seat < kSeats && generation[item[i].ping.seat] != 0 &&
                 generation[item[i].ping.seat] == item[i].ping.generation )
                item[k++] = item[i];
        const int dropped = n - k;
        n = k;
        return dropped;
    }
    void Expire(uint32_t now)
    {
        int k = 0;
        for ( int i = 0; i < n; i++ )
            if ( now - item[i].bornMs < kShowMs )
                item[k++] = item[i];
        n = k;
    }
};

// the map ring's size as a share of its largest, 0.25 .. 1, opening out once every kPulseMs
inline float Pulse(uint32_t age)
{
    return 0.25f + 0.75f * (float)(age % kPulseMs) / (float)kPulseMs;
}

// ---- the edge arrow -------------------------------------------------------------------------------------------------------
// A place in camera space (x right, y down, z ahead): on the screen when ahead and inside the view (|x|, |y| < z), then
// *sx, *sy are its screen place in -1..1. Otherwise false, and *sx, *sy are where an arrow at the screen's edge points
// to it (inside by `margin`) and *angle its direction (radians, 0 = right, pi/2 = down). A place behind the camera
// points the way it lies; straight behind points down.
inline bool OnScreen(float x, float y, float z, float margin, float *sx, float *sy, float *angle)
{
    if ( z > 30.0f && x < z && x > -z && y < z && y > -z )
    {
        *sx = x / z;
        *sy = y / z;
        *angle = 0.0f;
        return true;
    }
    float dx = x, dy = y;
    if ( z > 0.0f )
    {
        dx = x / z;
        dy = y / z;
    }
    const float len = std::sqrt(dx * dx + dy * dy);
    if ( len < 1e-6f )
    {
        dx = 0.0f;
        dy = 1.0f;
    }
    else
    {
        dx /= len;
        dy /= len;
    }
    const float lim = 1.0f - margin;
    const float tx = std::fabs(dx) > 1e-6f ? lim / std::fabs(dx) : 1e9f;
    const float ty = std::fabs(dy) > 1e-6f ? lim / std::fabs(dy) : 1e9f;
    const float t = tx < ty ? tx : ty;
    *sx = dx * t;
    *sy = dy * t;
    *angle = std::atan2(dy, dx);
    return false;
}

// ---- the engine side (src/coop_ping.cpp) ----------------------------------------------------------------------------------
// Declarations only: the rules above build without them.
constexpr int kHotkeyId = 52;              // input.hotkey[52] in a profile; not in the engine's hotkey table
inline const char *DefaultKeyName() { return "9"; }

extern bool g_any;                         // a ping is on show now (the draw sites test this first)

bool On();                                 // in a shared mission now
void MissionStart(NC_STACK_ypaworld *yw);
void MissionStop(NC_STACK_ypaworld *yw);
void Frame(NC_STACK_ypaworld *yw);
// the frame's input in a shared mission: the ping key (and its controller action) pings under the sight
void MissionInput(NC_STACK_ypaworld *yw, TInputState *in, bool mission);
// a middle click on the tactical map at a world place; radius: how far from it a unit counts as clicked
void MapClick(NC_STACK_ypaworld *yw, float x, float z, float radius);
void DrawMap(NC_STACK_ypaworld *yw, CmdStream *cur);
uint32_t DrawKey();                        // the map's redraw key while a ping is on show (changes as its ring opens)
void Draw3D(NC_STACK_ypaworld *yw, CmdStream *cur);

// what the headset draws: the pings on show with their place now (a followed unit's own place)
struct Mark
{
    int seat = 0, kind = PK_LOOK;
    float x = 0.0f, y = 0.0f, z = 0.0f;   // world place (y down)
    uint32_t age = 0;                     // ms on show
    std::string label;                    // the player's name and the kind, plain ASCII
};
int Marks(NC_STACK_ypaworld *yw, Mark *out, int cap);

} // namespace CoopPing

#endif
