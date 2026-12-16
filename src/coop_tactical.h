#ifndef UA_COOP_TACTICAL_H
#define UA_COOP_TACTICAL_H

// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: one fixed colour
// per player (their four colours), each player's mark and name over the unit it drives in the 3D view, on the tactical
// map (nested corners, one per player in a unit, names placed right then left, a line lower or higher, never over
// another name or mark and never outside the map) and in the squad manager; the host's station state and station
// messages shown on every guest. The messages, their checks and the model below are this game's own (see
// "Differences" below).
//
// What every machine shows about the other players in a shared-station mission (src/net_shared.h), and the host's
// station gauges and station messages on the guests. Three control kinds of the co-op channel (src/coop_control.h,
// 52..55 are this part's), host -> guests only, mission phase, this mission's number:
//   CK_PRESENCE (52)  who is where: per seat its binding generation, the unit it drives (from the host's live lease
//                     table: src/shared_play.h Drivers) and what it looks through (the station when it drives nothing).
//                     On every change (reliable) and again every kPresenceRepeatMs (unreliable); a guest takes only a
//                     newer revision and forgets the whole set when none came for kPresenceExpireMs.
//   CK_STATION (54)   the shared station's gauges: pools, maximum, fill mode, load and loss arrows, reload, hit serial;
//                     every kStationRepeatMs and at once on a hit (unreliable, sequenced: an older one is ignored).
//   CK_STATION_LOG (55) one station message the host's station placed (the ones the 1998 game prints and speaks):
//                     reliable, numbered per mission; a guest shows each once, in order, in its own language with its
//                     own voice file; repeats and late ones (kLogLateMs behind the host's newest time) are dropped.
//   53 is kept for a guest's view request (looking through a unit it does not drive); 56 for targets and routes.
// Names come from the roster (src/net_seats.h), matched by seat AND generation: nothing is shown for a seat whose
// roster entry has not arrived, and a newcomer in a seat gets that seat's colour, never the leaver's name.
//
// Differences from how UA-Coop-Edition does it, and why:
//   - one host snapshot, not view claims: their occupancy came from each machine's VIEWER messages and a name list
//     per unit, and a stale viewer could keep a mark alive; here only the host says who drives what, from its leases,
//     with a revision, and a guest never turns what it sees into occupancy.
//   - colours by seat for two players too (theirs switched on from two in the roster, with a different fallback
//     colour before the roster arrived; here nothing is drawn until the roster names the seat).
//   - station messages: theirs re-ran the receiver's own repetition filter and had no number, so a guest could drop
//     or double one; here the host's filter decides once, and each message has a number per mission.
//   - station state: theirs was not sequenced (an older packet could rewind the pools) and changed the guest's squad
//     counter; here an older state is ignored, values are clamped, and nothing but the display changes.
//
// No engine headers: tests/coop_tactical_test.cpp checks it on its own.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "coop_prefs.h"

namespace DisplayLayout { struct Box; }
namespace CoopTactical
{

enum : uint8_t
{
    kPresenceKind = 52,
    kViewKind = 53,      // reserved: a guest's view request
    kStationKind = 54,
    kLogKind = 55,
    kTargetKind = 56,    // reserved: targets and routes of the shared squads
    kLogAskKind = 57     // a guest asks for station message numbers it misses
};

constexpr int kSeats = 4;                     // src/net_seats.h kSeats; seat 0 is the host
constexpr uint32_t kPresenceRepeatMs = 1000;
constexpr uint32_t kPresenceExpireMs = 5000;  // a guest that heard nothing this long shows nobody
constexpr uint32_t kStationRepeatMs = 500;
constexpr uint32_t kFlashMs = 450;            // the main energy gauge shows the warning bar this long after a hit
constexpr uint32_t kLogLateMs = 5000;         // a station message this far behind the host's newest time: text only
constexpr uint32_t kGapMs = 2000;             // a missing station message number is waited for this long, then passed
constexpr uint32_t kGaugeStaleMs = 1500;      // gauges older than this give way to the world's own values
constexpr uint32_t kWaitingMs = 7000;         // a seat silent this long is shown as waiting (the game's waiting line)

inline void Put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t Get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void Put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline uint16_t Get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
// serial numbers wrap; 0 is never a valid one
inline bool Newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }

// ---- player colours ---------------------------------------------------------------------------------------------
// One per seat, for any number of players: seat 0 (the host) cyan, 1 orange, 2 green, 3 magenta. Light colours that
// read on the dark map and over the 3D world in both looks.
struct Rgb
{
    uint8_t r = 255, g = 255, b = 255;
};
// the player's own choice (src/coop_prefs.h): the standard colours, or a set whose every pair stays apart for
// deuteranopia, protanopia and tritanopia (measured in tests/coop_tactical_test.cpp); this screen only
inline Rgb SeatColour(int seat)
{
    static const uint8_t c[2][kSeats][3] = {{{110, 214, 255}, {255, 170, 70}, {130, 230, 120}, {235, 130, 235}},
                                            {{165, 120, 255}, {195, 255, 0}, {90, 165, 120}, {255, 195, 255}}};
    const int set = CoopPrefs::Current().seatColours == CoopPrefs::COLOURS_SAFE ? 1 : 0;
    Rgb o;
    if ( seat >= 0 && seat < kSeats )
    {
        o.r = c[set][seat][0];
        o.g = c[set][seat][1];
        o.b = c[set][seat][2];
    }
    return o;
}

// the colour-blind safe colours also put the seat's number before a player's name on the map and over units
inline bool SeatNumbers()
{
    return CoopPrefs::Current().seatColours == CoopPrefs::COLOURS_SAFE;
}

// ---- presence (CK_PRESENCE) -------------------------------------------------------------------------------------
// payload, little-endian: 0 u32 revision (nonzero, new on every change, per mission)  4 u8 count (0..4)  5 u8[3] 0,
// then count entries of 16 bytes: u8 seat (0..3), u8 flags (PRES_*), u16 0, u32 generation (nonzero), u32 view unit,
// u32 driven unit (0 = none).
// Rules: seats and generations unique; a driven unit is listed once and is also the view; PRES_GUN only with a driven
// unit; PRES_STATION (looks from the station) only without one and with the station as the view; PRES_WAITING (the
// host has not heard from the seat for kWaitingMs: no place is shown) alone, with no unit.
enum PresenceFlags : uint8_t
{
    PRES_GUN = 1,       // the driven unit is a station gun
    PRES_STATION = 2,   // drives nothing, looks from the shared station
    PRES_WAITING = 4,   // not heard from for kWaitingMs: shown without a place
    PRES_ALL = 7
};
constexpr uint16_t kPresenceHead = 8, kPresenceEntry = 16, kPresenceMax = kPresenceHead + kPresenceEntry * kSeats;

struct PresenceEntry
{
    uint8_t seat = 0;
    uint8_t flags = 0;
    uint32_t generation = 0;
    uint32_t viewGid = 0;
    uint32_t drivenGid = 0;
};

struct Presence
{
    uint32_t revision = 0;
    uint8_t count = 0;
    PresenceEntry e[kSeats];

    // false (nothing added) when the entry breaks a rule above
    bool Add(const PresenceEntry &x)
    {
        if ( count >= kSeats || x.seat >= kSeats || x.generation == 0 || (x.flags & ~PRES_ALL) != 0 )
            return false;
        if ( (x.flags & PRES_GUN) && !x.drivenGid )
            return false;
        if ( (x.flags & PRES_WAITING) && (x.flags != PRES_WAITING || x.drivenGid || x.viewGid) )
            return false;
        if ( (x.flags & PRES_STATION) && (x.drivenGid || !x.viewGid) )
            return false;
        if ( x.drivenGid && x.viewGid != x.drivenGid )
            return false;
        if ( !x.drivenGid && !(x.flags & PRES_STATION) && x.viewGid )
            return false;   // looking through a unit one does not drive is the view request's (reserved), not this
        for ( int i = 0; i < count; i++ )
            if ( e[i].seat == x.seat || e[i].generation == x.generation || (x.drivenGid && e[i].drivenGid == x.drivenGid) )
                return false;
        e[count++] = x;
        return true;
    }
    bool SameAs(const Presence &o) const
    {
        if ( o.count != count )
            return false;
        for ( int i = 0; i < count; i++ )
            if ( e[i].seat != o.e[i].seat || e[i].flags != o.e[i].flags || e[i].generation != o.e[i].generation ||
                 e[i].viewGid != o.e[i].viewGid || e[i].drivenGid != o.e[i].drivenGid )
                return false;
        return true;
    }
};

inline uint16_t EncodePresence(const Presence &p, uint8_t out[kPresenceMax])
{
    memset(out, 0, kPresenceMax);
    const uint8_t n = p.count <= kSeats ? p.count : (uint8_t)kSeats;
    Put32(out, p.revision);
    out[4] = n;
    for ( int i = 0; i < n; i++ )
    {
        uint8_t *q = out + kPresenceHead + kPresenceEntry * i;
        q[0] = p.e[i].seat;
        q[1] = p.e[i].flags;
        Put32(q + 4, p.e[i].generation);
        Put32(q + 8, p.e[i].viewGid);
        Put32(q + 12, p.e[i].drivenGid);
    }
    return (uint16_t)(kPresenceHead + kPresenceEntry * n);
}

// false = malformed (length not 8 + 16 * count, count over 4, a reserved byte, revision 0, an entry that breaks a rule)
inline bool DecodePresence(const uint8_t *in, size_t len, Presence *p)
{
    *p = Presence();
    if ( !in || len < kPresenceHead || len > kPresenceMax )
        return false;
    const uint32_t rev = Get32(in);
    const uint8_t n = in[4];
    if ( !rev || n > kSeats || len != (size_t)(kPresenceHead + kPresenceEntry * n) || in[5] || in[6] || in[7] )
        return false;
    Presence r;
    r.revision = rev;
    for ( int i = 0; i < n; i++ )
    {
        const uint8_t *q = in + kPresenceHead + kPresenceEntry * i;
        if ( q[2] || q[3] )
            return false;
        PresenceEntry x;
        x.seat = q[0];
        x.flags = q[1];
        x.generation = Get32(q + 4);
        x.viewGid = Get32(q + 8);
        x.drivenGid = Get32(q + 12);
        if ( !r.Add(x) )
            return false;
    }
    *p = r;
    return true;
}

// ---- the view model -----------------------------------------------------------------------------------------------
// What the interface reads: per seat whether someone is shown, its name and colour, what it drives and whether it looks
// from the station. Copies only (unit ids, names): no pointers into the world are kept. Filled from the last host
// snapshot and the roster, again whenever either changes.
struct RosterSeat
{
    bool present = false;       // seated and admitted (lobby, loading, mission, ending)
    uint32_t generation = 0;
    std::string name;
};

struct Seen
{
    bool on = false;
    uint8_t flags = 0;
    uint32_t generation = 0;
    uint32_t viewGid = 0;
    uint32_t drivenGid = 0;
    std::string name;
    Rgb colour;
};

struct Model
{
    Seen seat[kSeats];
    Presence last;              // the host's last snapshot taken (revision 0: none yet)
    uint32_t heardMs = 0;       // wall ms it came
    int shown = 0;              // seats on
    uint32_t changes = 0;       // one more whenever what is shown may have changed (the map's redraw key)

    void Clear()
    {
        for ( Seen &s : seat )
            s = Seen();
        last = Presence();
        heardMs = 0;
        shown = 0;
        expired = false;
        changes++;
    }

    // the snapshot joined with the roster: a seat is shown only when the roster has that seat with that generation
    void Rebuild(const RosterSeat roster[kSeats])
    {
        changes++;
        bool want[kSeats] = {false};
        shown = 0;
        for ( int i = 0; i < last.count; i++ )
        {
            const PresenceEntry &x = last.e[i];
            const RosterSeat &r = roster[x.seat];
            if ( !r.present || r.generation != x.generation || r.name.empty() )
                continue;
            Seen &s = seat[x.seat];
            s.on = true;
            s.flags = x.flags;
            s.generation = x.generation;
            s.viewGid = x.viewGid;
            s.drivenGid = x.drivenGid;
            if ( s.name != r.name )
                s.name = r.name;
            s.colour = SeatColour(x.seat);
            want[x.seat] = true;
            shown++;
        }
        for ( int i = 0; i < kSeats; i++ )
            if ( !want[i] && seat[i].on )
                seat[i] = Seen();
    }

    bool expired = false;       // the set was forgotten for silence (its revision kept)

    // a host snapshot: true when the shown set was (re)built from it. The host repeats its current revision: a repeat
    // only keeps the set alive (and brings back a set forgotten for silence); an older revision changes nothing.
    bool Apply(const Presence &p, const RosterSeat roster[kSeats], uint32_t nowMs)
    {
        if ( last.revision && p.revision == last.revision )
        {
            heardMs = nowMs;
            if ( !expired )
                return false;
        }
        else if ( last.revision && !Newer(p.revision, last.revision) )
            return false;
        last = p;
        heardMs = nowMs;
        expired = false;
        Rebuild(roster);
        return true;
    }

    // nothing heard for limitMs: nobody is shown (the revision is kept: an older snapshot cannot come back)
    bool Expire(uint32_t nowMs, uint32_t limitMs)
    {
        if ( expired || !last.revision || (int32_t)(nowMs - heardMs) <= (int32_t)limitMs )
            return false;   // (a time ahead of now counts as just heard)
        const uint32_t rev = last.revision;
        Clear();
        last.revision = rev;
        expired = true;
        return true;
    }

    // the seat that drives unit gid (-1: nobody shown drives it)
    int DriverOf(uint32_t gid) const
    {
        for ( int i = 0; gid && i < kSeats; i++ )
            if ( seat[i].on && seat[i].drivenGid == gid )
                return i;
        return -1;
    }
    // seats shown looking from the station, in seat order; returns how many
    int AtStation(int out[kSeats]) const
    {
        int n = 0;
        for ( int i = 0; i < kSeats; i++ )
            if ( seat[i].on && (seat[i].flags & PRES_STATION) )
                out[n++] = i;
        return n;
    }
};

// ---- labels that do not overlap -----------------------------------------------------------------------------------
struct Box
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // x1, y1 exclusive
    bool Hits(const Box &b) const { return x0 < b.x1 && b.x0 < x1 && y0 < b.y1 && b.y0 < y1; }
    bool Inside(const Box &a) const { return x0 >= a.x0 && y0 >= a.y0 && x1 <= a.x1 && y1 <= a.y1; }
};
inline Box MakeBox(int x, int y, int w, int h)
{
    Box b;
    b.x0 = x;
    b.y0 = y;
    b.x1 = x + w;
    b.y1 = y + h;
    return b;
}

// A label w x h beside a mark: right of it, else left, at the mark's middle height, else 1, 2, 3 lines lower or
// higher; never over one of taken[0..n) and always inside area. false: no place fits (the label is not drawn).
inline bool PlaceLabel(const Box &mark, int w, int h, const Box &area, const Box *taken, int n, Box *out)
{
    static const int rows[7] = {0, 1, -1, 2, -2, 3, -3};
    if ( w <= 0 || h <= 0 )
        return false;
    const int midY = (mark.y0 + mark.y1) / 2 - h / 2;
    for ( int side = 0; side < 2; side++ )
        for ( int k = 0; k < 7; k++ )
        {
            const int x = side == 0 ? mark.x1 + 2 : mark.x0 - 2 - w;
            const Box b = MakeBox(x, midY + rows[k] * h, w, h);
            if ( !b.Inside(area) )
                continue;
            bool hit = false;
            for ( int i = 0; i < n && !hit; i++ )
                hit = b.Hits(taken[i]);
            if ( hit )
                continue;
            *out = b;
            return true;
        }
    return false;
}

// A label w x h near an anchor point (ax, ay: the bottom middle of where the label would sit by default, e.g. above a
// unit's arrow): centred there, else 1..3 lines higher, else beside the anchor (left, right), else below it (by
// `below` pixels, 0..2 lines lower); never over one of taken[0..n), always inside area. false: none fits (the arrow
// stays, the name is not drawn).
inline bool PlaceNear(int ax, int ay, int below, int w, int h, const Box &area, const Box *taken, int n, Box *out)
{
    if ( w <= 0 || h <= 0 )
        return false;
    int cand[16][2];
    int c = 0;
    for ( int k = 0; k < 4; k++ )
        cand[c][0] = ax - w / 2, cand[c][1] = ay - h - k * h, c++;
    cand[c][0] = ax - w - h, cand[c][1] = ay - h, c++;
    cand[c][0] = ax + h, cand[c][1] = ay - h, c++;
    cand[c][0] = ax - w - h, cand[c][1] = ay - 2 * h, c++;
    cand[c][0] = ax + h, cand[c][1] = ay - 2 * h, c++;
    for ( int k = 0; k < 3; k++ )
        cand[c][0] = ax - w / 2, cand[c][1] = ay + below + k * h, c++;
    for ( int i = 0; i < c; i++ )
    {
        const Box b = MakeBox(cand[i][0], cand[i][1], w, h);
        if ( !b.Inside(area) )
            continue;
        bool hit = false;
        for ( int j = 0; j < n && !hit; j++ )
            hit = b.Hits(taken[j]);
        if ( !hit )
        {
            *out = b;
            return true;
        }
    }
    return false;
}

// When PlaceNear finds nothing: just outside one of the obstructions taken[0..n) (its top, bottom, left or right edge,
// nearest to the anchor first), at most maxReach from the anchor; the caller draws a short leader from the anchor.
inline bool PlaceAtEdge(int ax, int ay, int w, int h, int maxReach, const Box &area, const Box *taken, int n, Box *out)
{
    long best = -1;
    for ( int k = 0; k < n; k++ )
    {
        const Box &o = taken[k];
        const int cx = std::max(o.x0, std::min(ax - w / 2, o.x1 - w));
        const int cy = std::max(o.y0, std::min(ay - h / 2, o.y1 - h));
        const int cand[4][2] = {{cx, o.y0 - h - 2}, {cx, o.y1 + 2}, {o.x0 - w - 2, cy}, {o.x1 + 2, cy}};
        for ( const auto &c : cand )
        {
            const Box b = MakeBox(c[0], c[1], w, h);
            if ( !b.Inside(area) )
                continue;
            const int dx = std::max(b.x0 - ax, std::max(0, ax - b.x1)), dy = std::max(b.y0 - ay, std::max(0, ay - b.y1));
            const long d = (long)dx * dx + (long)dy * dy;
            if ( d > (long)maxReach * maxReach || (best >= 0 && d >= best) )
                continue;
            bool hit = false;
            for ( int j = 0; j < n && !hit; j++ )
                hit = b.Hits(taken[j]);
            if ( hit )
                continue;
            best = d;
            *out = b;
        }
    }
    return best >= 0;
}

// The bytes of the first `chars` characters of UTF-8 text (never inside a character; a broken sequence ends it)
inline size_t Utf8Prefix(const std::string &s, size_t chars)
{
    size_t i = 0, n = 0;
    while ( i < s.size() && n < chars )
    {
        const uint8_t c = (uint8_t)s[i];
        const size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if ( !len || i + len > s.size() )
            break;
        for ( size_t k = 1; k < len; k++ )
            if ( ((uint8_t)s[i + k] & 0xC0) != 0x80 )
                return i;
        i += len;
        n++;
    }
    return i;
}

// A name's four forms, longest first, at the same levels for every name: the whole name, cut to 8 characters with a
// dot, cut to 4 with a dot, its first character (cut at character boundaries; a name already as short as a level keeps
// the previous form there, so level k means the same cut for everyone). out[0..3]; returns 4.
inline int ShortForms(const std::string &name, std::string out[4])
{
    static const size_t keep[3] = {8, 4, 1};
    out[0] = name;
    for ( int i = 0; i < 3; i++ )
    {
        const size_t b = Utf8Prefix(name, keep[i]);
        out[i + 1] = out[i];
        if ( !b || b >= name.size() )
            continue;
        std::string f = name.substr(0, b);
        if ( keep[i] > 1 )
            f += ".";
        if ( f.size() < out[i].size() )
            out[i + 1] = f;
    }
    return 4;
}

// A row of n labels from x0 to rowW, gap between them, each with forms w[i][0..forms[i]) longest first. Everyone takes
// the same level of form (all whole, all cut to 8, ...), the longest level at which all fit; room left over then lets
// earlier labels take longer forms. When even the first letters do not all fit, each gets an equal share of the room
// left in turn. choice[i]: the form, -1 when none fits. Returns the x after the last label (plus one gap).
inline int ShareRow(const int w[][4], const int *forms, int n, int x0, int rowW, int gap, int *choice)
{
    int x = x0;
    bool level = false;
    for ( int L = 0; L < 4 && !level; L++ )
    {
        int t = x0;
        for ( int i = 0; i < n; i++ )
            t += w[i][forms[i] > L ? L : forms[i] - 1] + gap;
        if ( n && t - gap <= rowW )
        {
            for ( int i = 0; i < n; i++ )
                choice[i] = forms[i] > L ? L : forms[i] - 1;
            x = t;
            level = true;
        }
    }
    if ( !level )
        for ( int i = 0; i < n; i++ )
        {
            const int left = n - i;
            const int share = (rowW - x - gap * (left - 1)) / left;
            choice[i] = -1;
            for ( int f = 0; f < forms[i]; f++ )
                if ( w[i][f] <= share )
                {
                    choice[i] = f;
                    break;
                }
            if ( choice[i] >= 0 )
                x += w[i][choice[i]] + gap;
        }
    // room left over: earlier labels take longer forms, first come first served
    for ( int i = 0; i < n; i++ )
        for ( int f = 0; f < forms[i] && (choice[i] < 0 || f < choice[i]); f++ )
        {
            const int grow = w[i][f] - (choice[i] >= 0 ? w[i][choice[i]] : -gap);
            if ( x - gap + grow <= rowW )
            {
                x += grow;
                choice[i] = f;
                break;
            }
        }
    return x;
}

// ---- station gauges (CK_STATION) ----------------------------------------------------------------------------------
// payload, 40 bytes: 0 u32 seq (nonzero, per mission)  4 u32 station unit  8 u32 host time (ms)  12 i32 energy
// 16 i32 maximum  20 i32 vehicle pool  24 i32 beam pool  28 i32 reload per second  32 u32 hit serial  36 u8 fill mode
// 37 u8 load arrows  38 u8 loss arrows  39 u8 0. The arrows use the station's bank bits (1 main, 4 vehicle, 8 beam)
// only, the fill mode its four low bits. Maximum 1..kMaxEnergy; the others are clamped into 0..maximum (reload 0..kMaxReload).
constexpr uint16_t kStationBytes = 40;
constexpr int32_t kMaxEnergy = 100000000;
constexpr int32_t kMaxReload = 10000000;
constexpr uint8_t kBankBits = 1 | 4 | 8;
constexpr uint8_t kFillBits = 15;   // the fill mode word's bits (the banks and the station's own bit 2)

struct StationState
{
    uint32_t seq = 0;
    uint32_t stationGid = 0;
    uint32_t hostTick = 0;
    int32_t energy = 0, maxEnergy = 0, vehiclePool = 0, beamPool = 0, reloadPS = 0;
    uint32_t hitSerial = 0;
    uint8_t fill = 0, loadFlags = 0, lossFlags = 0;
};

inline void EncodeStation(const StationState &s, uint8_t out[kStationBytes])
{
    memset(out, 0, kStationBytes);
    Put32(out, s.seq);
    Put32(out + 4, s.stationGid);
    Put32(out + 8, s.hostTick);
    Put32(out + 12, (uint32_t)s.energy);
    Put32(out + 16, (uint32_t)s.maxEnergy);
    Put32(out + 20, (uint32_t)s.vehiclePool);
    Put32(out + 24, (uint32_t)s.beamPool);
    Put32(out + 28, (uint32_t)s.reloadPS);
    Put32(out + 32, s.hitSerial);
    out[36] = s.fill;
    out[37] = s.loadFlags;
    out[38] = s.lossFlags;
}

inline int32_t Clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

// false = refused (length, seq 0, no station, maximum out of range, unknown bits, reserved byte); else the values are
// clamped into their bounds
inline bool DecodeStation(const uint8_t *in, size_t len, StationState *s)
{
    *s = StationState();
    if ( !in || len != kStationBytes || in[39] )
        return false;
    StationState r;
    r.seq = Get32(in);
    r.stationGid = Get32(in + 4);
    r.hostTick = Get32(in + 8);
    r.maxEnergy = (int32_t)Get32(in + 16);
    if ( !r.seq || !r.stationGid || r.maxEnergy <= 0 || r.maxEnergy > kMaxEnergy )
        return false;
    r.energy = Clamp((int32_t)Get32(in + 12), 0, r.maxEnergy);
    r.vehiclePool = Clamp((int32_t)Get32(in + 20), 0, r.maxEnergy);
    r.beamPool = Clamp((int32_t)Get32(in + 24), 0, r.maxEnergy);
    r.reloadPS = Clamp((int32_t)Get32(in + 28), 0, kMaxReload);
    r.hitSerial = Get32(in + 32);
    r.fill = in[36];
    r.loadFlags = in[37];
    r.lossFlags = in[38];
    if ( (r.fill & ~kFillBits) || (r.loadFlags & ~kBankBits) || (r.lossFlags & ~kBankBits) || (r.loadFlags & r.lossFlags) )
        return false;
    *s = r;
    return true;
}

// A guest's copy: only a newer state of the same station counts; a change of the hit serial (not the first one heard)
// starts the flash. The gauges show it only while it is fresh (kGaugeStaleMs). A world refresh drops it from the display
// and fences it: a state sampled before the refresh (host time at or before the host's estimated time at the refresh)
// is not taken afterwards; the number reached stays, so a delayed older state cannot come back either. A shared hold
// latches what is shown at its start: a fresh state stays shown through the hold and keeps only the freshness it had
// left; a stale one stays replaced by the world's own values.
struct StationInbox
{
    StationState held;
    bool have = false;          // a state of this mission was taken (held.seq is the watermark)
    bool shown = false;         // ... and it may be shown (no world refresh since)
    uint32_t heardMs = 0;
    uint32_t flashUntil = 0;    // wall ms (0: none)
    bool fenced = false;
    uint32_t fenceTick = 0;     // a world refresh: states sampled at or before this host time are not taken
    bool holding = false, holdFresh = false;
    uint32_t holdLeft = 0;      // the freshness the shown state had left when the hold began

    void Clear() { *this = StationInbox(); }
    // true = taken
    bool Take(const StationState &s, uint32_t nowMs)
    {
        if ( have && (s.stationGid != held.stationGid || !Newer(s.seq, held.seq)) )
            return false;
        if ( fenced && !Newer(s.hostTick, fenceTick) )
            return false;   // sampled before the world refresh
        if ( have && s.hitSerial != held.hitSerial )
            flashUntil = (nowMs + kFlashMs) ? nowMs + kFlashMs : 1;
        held = s;
        have = true;
        shown = true;
        heardMs = nowMs;
        fenced = false;
        if ( holding )
        {
            holdFresh = true;   // a state that arrives during the hold is the one shown (fully fresh)
            holdLeft = kGaugeStaleMs;
        }
        return true;
    }
    // the world was refreshed now: the display uses the world's own values until a state sampled after it arrives
    void Refresh(uint32_t nowMs)
    {
        if ( have )
        {
            fenced = true;
            fenceTick = held.hostTick + (nowMs - heardMs);   // the host's time now, as far as this guest can tell
        }
        shown = false;
        holdFresh = false;
    }
    bool Fresh(uint32_t nowMs) const
    {
        if ( holding )
            return have && shown && holdFresh;
        return have && shown && (int32_t)(nowMs - heardMs) <= (int32_t)kGaugeStaleMs;
    }
    void Hold(uint32_t nowMs)
    {
        if ( holding )
            return;
        holdFresh = Fresh(nowMs);
        holdLeft = holdFresh ? kGaugeStaleMs - (uint32_t)(nowMs - heardMs > kGaugeStaleMs ? kGaugeStaleMs : nowMs - heardMs) : 0;
        holding = true;
    }
    void Resume(uint32_t nowMs)
    {
        if ( !holding )
            return;
        holding = false;
        if ( holdFresh )
            heardMs = nowMs - (kGaugeStaleMs - holdLeft);   // the freshness left at the hold's start, no more
        else
            heardMs = nowMs - kGaugeStaleMs - 1;            // stale before: stale now
    }
    bool Flash(uint32_t nowMs) const { return flashUntil && (int32_t)(flashUntil - nowMs) > 0; }
};

// A guest's fill banks (1, 4, 8): the panel draws and the click toggles the same effective bits. A bank this guest
// clicked keeps the clicked value until the host's state shows it (or kFillPendingMs passes); the others follow the
// host's state while it is fresh, else the station's own.
constexpr uint32_t kFillPendingMs = 3000;
struct FillBanks
{
    uint8_t mask = 0, value = 0;   // banks clicked here and their clicked values
    uint32_t since[16] = {0};

    void Clear() { *this = FillBanks(); }
    void Click(uint8_t bank, bool on, uint32_t nowMs)
    {
        mask |= bank;
        value = on ? (uint8_t)(value | bank) : (uint8_t)(value & ~bank);
        since[bank] = nowMs ? nowMs : 1;
    }
    // the host's state came: a bank it shows as clicked is no longer pending; an old click gives up
    void Reflect(uint8_t hostFill, uint32_t nowMs)
    {
        for ( uint8_t b : {(uint8_t)1, (uint8_t)4, (uint8_t)8} )
            if ( (mask & b) && (((hostFill & b) == (value & b)) || (uint32_t)(nowMs - since[b]) > kFillPendingMs) )
                mask &= (uint8_t)~b;
    }
    int Effective(int hostFill, bool hostFresh, int worldFill) const
    {
        const int base = hostFresh ? hostFill : worldFill;
        return (base & ~mask) | (value & mask);
    }
};

// ---- station messages (CK_STATION_LOG) ----------------------------------------------------------------------------
// payload, 32 bytes: 0 u32 seq (nonzero, per mission, one more per message)  4 u32 host time (ms)  8 u32 station unit
// 12 u32 the unit it speaks of (0 = none)  16 u16 message id  18 u8 priority (0..kMaxPriority)  19 u8 0
// 20 i32[3] the message's values (as the host's station had them; the guest's display does not use them)
constexpr uint16_t kLogBytes = 32;
constexpr uint8_t kMaxPriority = 100;

struct StationEvent
{
    uint32_t seq = 0;
    uint32_t hostTick = 0;
    uint32_t stationGid = 0;
    uint32_t unitGid = 0;
    uint16_t id = 0;
    uint8_t priority = 0;
    int32_t arg[3] = {0, 0, 0};
};

// The station messages a station places (src/yparobo.cpp placeMessage): the only ones carried
inline bool LogIdAllowed(uint16_t id)
{
    return (id >= 1 && id <= 19) || (id >= 31 && id <= 35) || id == 40;
}

inline void EncodeLog(const StationEvent &e, uint8_t out[kLogBytes])
{
    memset(out, 0, kLogBytes);
    Put32(out, e.seq);
    Put32(out + 4, e.hostTick);
    Put32(out + 8, e.stationGid);
    Put32(out + 12, e.unitGid);
    Put16(out + 16, e.id);
    out[18] = e.priority;
    for ( int i = 0; i < 3; i++ )
        Put32(out + 20 + 4 * i, (uint32_t)e.arg[i]);
}

inline bool DecodeLog(const uint8_t *in, size_t len, StationEvent *e)
{
    *e = StationEvent();
    if ( !in || len != kLogBytes || in[19] )
        return false;
    StationEvent r;
    r.seq = Get32(in);
    r.hostTick = Get32(in + 4);
    r.stationGid = Get32(in + 8);
    r.unitGid = Get32(in + 12);
    r.id = Get16(in + 16);
    r.priority = in[18];
    for ( int i = 0; i < 3; i++ )
        r.arg[i] = (int32_t)Get32(in + 20 + 4 * i);
    if ( !r.seq || !r.stationGid || !LogIdAllowed(r.id) || r.priority > kMaxPriority )
        return false;
    *e = r;
    return true;
}

// A guest's message order. The transport delivers each reliable message once but not in order, and a wholly lost
// datagram comes again only after many seconds, so messages wait here, at most kHold of them (one more slot lets a
// message that closes the gap in a full store go in before anything is passed): each number is shown once and in
// order; a missing number is asked for again (Missing: the host keeps a short history, LogHistory) and waited for
// kGapMs from when the gap was first seen, then passed. A message far behind the host's newest time (kLogLateMs), or
// tagged quiet when it arrived (a shared hold), is shown as text in the log only (no voice, no line over the view).
enum LogVerdict : uint8_t
{
    LV_HELD = 0,      // stored, shown in order
    LV_REPEAT = 1,    // this number was shown or is waiting already
    LV_STATION = 2    // another station than the shared one
};
struct LogStream
{
    enum { kHold = 32, kSlots = kHold + 1 };
    struct Held
    {
        bool on = false;
        bool quiet = false;
        StationEvent e;
        uint32_t arrivedMs = 0;
    };
    uint32_t next = 1;          // the number shown next (the host numbers each mission from 1)
    Held held[kSlots];
    int count = 0;
    uint32_t newestTick = 0;    // the host's newest time heard (station states and messages)
    bool haveTick = false;
    uint32_t passed = 0;        // numbers given up after kGapMs (or a full store)

    void Clear() { *this = LogStream(); }
    void NoteTick(uint32_t t)
    {
        if ( !haveTick || Newer(t, newestTick) )
            newestTick = t;
        haveTick = true;
    }
    LogVerdict Put(const StationEvent &e, uint32_t stationGid, uint32_t nowMs, bool quiet = false)
    {
        if ( e.stationGid != stationGid )
            return LV_STATION;
        if ( Newer(next, e.seq) )
            return LV_REPEAT;
        int free = -1;
        for ( int i = 0; i < kSlots; i++ )
        {
            if ( held[i].on && held[i].e.seq == e.seq )
                return LV_REPEAT;
            if ( !held[i].on && free < 0 )
                free = i;
        }
        if ( free < 0 )
            return LV_REPEAT;   // (cannot happen: the caller takes one out when Over())
        held[free].on = true;
        held[free].quiet = quiet;
        held[free].e = e;
        held[free].arrivedMs = nowMs;
        count++;
        NoteTick(e.hostTick);
        return LV_HELD;
    }
    bool Over() const { return count > kHold; }
    // everything waiting is shown as text only (a shared hold ended: no burst of old speech)
    void MarkQuiet()
    {
        for ( Held &h : held )
            if ( h.on )
                h.quiet = true;
    }
    // the gap the stream waits for: numbers [*from, *to] (at most 32), and since when (wall ms); false: no gap
    bool Missing(uint32_t *from, uint32_t *to, uint32_t *sinceMs) const
    {
        if ( !count )
            return false;
        int low = -1;
        uint32_t oldest = 0;
        bool first = true;
        for ( int i = 0; i < kSlots; i++ )
        {
            if ( !held[i].on )
                continue;
            if ( held[i].e.seq == next )
                return false;
            if ( low < 0 || Newer(held[low].e.seq, held[i].e.seq) )
                low = i;
            if ( first || Newer(oldest, held[i].arrivedMs) )
                oldest = held[i].arrivedMs;
            first = false;
        }
        *from = next;
        *to = held[low].e.seq - 1;
        if ( (uint32_t)(*to - *from) >= 32 )
            *to = *from + 31;
        *sinceMs = oldest;
        return true;
    }
    // the next message to show (in order), false when it is not due yet. *quiet: text only. A gap is passed when its
    // oldest waiting message has waited kGapMs, or at once when `force` (an overfull store)
    bool Take(uint32_t nowMs, StationEvent *out, bool *quiet, bool force = false)
    {
        if ( !count )
            return false;
        int at = -1, low = -1;
        for ( int i = 0; i < kSlots; i++ )
        {
            if ( !held[i].on )
                continue;
            if ( held[i].e.seq == next )
                at = i;
            if ( low < 0 || Newer(held[low].e.seq, held[i].e.seq) )
                low = i;
        }
        if ( at < 0 )
        {
            uint32_t oldest = held[low].arrivedMs;
            for ( int i = 0; i < kSlots; i++ )
                if ( held[i].on && Newer(oldest, held[i].arrivedMs) )
                    oldest = held[i].arrivedMs;
            if ( !force && (uint32_t)(nowMs - oldest) < kGapMs )
                return false;
            passed += held[low].e.seq - next;
            at = low;
        }
        *out = held[at].e;
        const bool q = held[at].quiet;
        held[at].on = false;
        count--;
        next = out->seq + 1 ? out->seq + 1 : 1;
        *quiet = q || (haveTick && Newer(newestTick, out->hostTick) && (uint32_t)(newestTick - out->hostTick) > kLogLateMs);
        return true;
    }
};

// The host's recent station messages of this start (kKeep of them, by number): a guest that misses one asks again
// (CK_LOG_ASK), and a player who joins a running mission can be given them
struct LogHistory
{
    enum { kKeep = 64 };
    StationEvent e[kKeep];
    uint32_t newest = 0;        // the newest number kept (0: none)

    void Clear() { *this = LogHistory(); }
    void Add(const StationEvent &x)
    {
        e[x.seq % kKeep] = x;
        newest = x.seq;
    }
    bool Find(uint32_t seq, StationEvent *out) const
    {
        if ( !seq || !newest || Newer(seq, newest) || (uint32_t)(newest - seq) >= kKeep || e[seq % kKeep].seq != seq )
            return false;
        *out = e[seq % kKeep];
        return true;
    }
    uint32_t Oldest() const
    {
        if ( !newest )
            return 0;
        uint32_t o = newest;
        while ( o > 1 && (uint32_t)(newest - (o - 1)) < kKeep && e[(o - 1) % kKeep].seq == o - 1 )
            o--;
        return o;
    }
};

// CK_LOG_ASK (guest -> host, 8 bytes): u32 first, u32 last: the station message numbers this guest misses (at most 32)
constexpr uint16_t kLogAskBytes = 8;
constexpr uint32_t kAskFirstMs = 250;   // a gap is asked for this long after it was first seen, then every kAskEveryMs
constexpr uint32_t kAskEveryMs = 500;
inline void EncodeLogAsk(uint32_t first, uint32_t last, uint8_t out[kLogAskBytes])
{
    Put32(out, first);
    Put32(out + 4, last);
}
inline bool DecodeLogAsk(const uint8_t *in, size_t len, uint32_t *first, uint32_t *last)
{
    if ( !in || len != kLogAskBytes )
        return false;
    *first = Get32(in);
    *last = Get32(in + 4);
    return *first && (*first == *last || Newer(*last, *first)) && (uint32_t)(*last - *first) < 32;
}

// The relayed voice by its unit's id: when the speech player's unit is no longer the unit that id names (gone, or the
// world was rebuilt), the voice moves to the shared station (MustMove true)
struct VoiceTrack
{
    uint32_t gid = 0;           // the unit the relayed voice speaks for (0: none, or the station)
    void Clear() { gid = 0; }
    // playing: the speech player is still speaking; resolvedIsHeld: the id still names the unit the player holds
    bool MustMove(bool playing, bool resolvedIsHeld)
    {
        if ( !gid )
            return false;
        if ( !playing )
        {
            gid = 0;
            return false;
        }
        if ( resolvedIsHeld )
            return false;
        gid = 0;
        return true;
    }
};

// Labels of players with similar names stay apart: where two shown players' forms at a level are the same text, both
// get their name's last character (or, if that is the same too, their seat number) after it
inline void Distinguish(std::string forms[kSeats][4], const std::string names[kSeats], const bool on[kSeats])
{
    for ( int lvl = 1; lvl < 4; lvl++ )
    {
        std::string orig[kSeats];
        for ( int a = 0; a < kSeats; a++ )
            orig[a] = forms[a][lvl];
        for ( int a = 0; a < kSeats; a++ )
        {
            if ( !on[a] || orig[a] == names[a] )
                continue;
            bool clash = false;
            for ( int b = 0; b < kSeats && !clash; b++ )
                clash = b != a && on[b] && orig[b] == orig[a] && names[b] != names[a];
            if ( !clash )
                continue;
            // the last character of a's name, unless a clashing name ends the same: then a's seat number
            size_t i = 0, last = 0;
            while ( i < names[a].size() )
            {
                const size_t n = Utf8Prefix(names[a].substr(i), 1);
                if ( !n )
                    break;
                last = i;
                i += n;
            }
            std::string cue = names[a].substr(last, i - last);
            for ( int b = 0; b < kSeats; b++ )
                if ( b != a && on[b] && orig[b] == orig[a] && names[b].size() >= cue.size() &&
                     names[b].compare(names[b].size() - cue.size(), cue.size(), cue) == 0 )
                    cue = std::string(1, (char)('1' + a));
            forms[a][lvl] = orig[a] + cue;
        }
    }
}

// What a player who joins a running mission needs to be given (HostSnapshot fills it on the host): the start, the
// station message boundary and history, the presence and the gauges, the hold
struct JoinSnapshot
{
    uint32_t startId = 0;           // the start's id (the tactical kinds' mission number)
    uint32_t nextLogSeq = 0;        // the number the host's next station message will have
    int historyCount = 0;
    StationEvent history[LogHistory::kKeep];   // oldest first
    Presence presence;              // the last presence sent
    uint32_t rosterRevision = 0;
    StationState station;           // the last station state sent (hitSerial: seed it, do not flash)
    bool held = false;              // the shared hold
};

// The snapshot as a joiner's mission state carries it (src/join_run_net.h extension kJoinExt, required in a shared
// session): u32 start id, u32 next station message number, u32 roster revision, u8 held (0/1), u8 history count
// (0..64), u16 presence bytes, the presence (EncodePresence), the station state (kStationBytes; station id 0: none sent
// yet), then the history (kLogBytes each, oldest first, numbers ascending and below the next number)
constexpr uint16_t kJoinExt = 1;
constexpr size_t kJoinHead = 16;
inline std::vector<uint8_t> EncodeJoin(const JoinSnapshot &j)
{
    uint8_t pres[kPresenceMax];
    const uint16_t pn = j.presence.revision ? EncodePresence(j.presence, pres) : 0;
    std::vector<uint8_t> b(kJoinHead + pn + kStationBytes + (size_t)j.historyCount * kLogBytes, 0);
    Put32(b.data(), j.startId);
    Put32(b.data() + 4, j.nextLogSeq);
    Put32(b.data() + 8, j.rosterRevision);
    b[12] = j.held ? 1 : 0;
    b[13] = (uint8_t)j.historyCount;
    Put16(b.data() + 14, pn);
    size_t at = kJoinHead;
    if ( pn )
        memcpy(b.data() + at, pres, pn);
    at += pn;
    if ( j.station.stationGid )
        EncodeStation(j.station, b.data() + at);
    at += kStationBytes;
    for ( int i = 0; i < j.historyCount; i++, at += kLogBytes )
        EncodeLog(j.history[i], b.data() + at);
    return b;
}
// false = malformed (sizes, a flag past 1, a history out of order or not below the next number, a record that breaks
// its own rule)
inline bool DecodeJoin(const uint8_t *b, size_t n, JoinSnapshot *j)
{
    *j = JoinSnapshot();
    if ( n < kJoinHead || b[12] > 1 || b[13] > LogHistory::kKeep )
        return false;
    j->startId = Get32(b);
    j->nextLogSeq = Get32(b + 4);
    j->rosterRevision = Get32(b + 8);
    j->held = b[12] != 0;
    j->historyCount = b[13];
    const uint16_t pn = Get16(b + 14);
    if ( !j->startId || !j->nextLogSeq || pn > kPresenceMax || n != kJoinHead + pn + kStationBytes + (size_t)j->historyCount * kLogBytes )
        return false;
    size_t at = kJoinHead;
    if ( pn && !DecodePresence(b + at, pn, &j->presence) )
        return false;
    at += pn;
    bool none = true;
    for ( size_t i = 0; i < kStationBytes; i++ )
        none = none && b[at + i] == 0;
    if ( !none && !DecodeStation(b + at, kStationBytes, &j->station) )
        return false;
    at += kStationBytes;
    for ( int i = 0; i < j->historyCount; i++, at += kLogBytes )
    {
        if ( !DecodeLog(b + at, kLogBytes, &j->history[i]) || !Newer(j->nextLogSeq, j->history[i].seq) ||
             (i && !Newer(j->history[i].seq, j->history[i - 1].seq)) )
            return false;
    }
    return true;
}

} // namespace CoopTactical

// ---- the engine side (src/coop_tactical.cpp, drawing in src/coop_marks.cpp; not used by the unit test) -----------
class NC_STACK_ypaworld;
class NC_STACK_ypabact;
class NC_STACK_yparobo;
struct robo_arg134;

namespace CoopTactical
{
// a shared mission runs on this machine (every hook below is inert while false: single player and versus never set it)
extern bool g_on;
// a shared guest's station: its own station messages are not placed (the host's come instead); nullptr elsewhere
extern const NC_STACK_ypabact *g_guestStation;
// the host's station: its hits count for the flash; nullptr elsewhere
extern const NC_STACK_ypabact *g_hostStation;
// the flash is due (wall ms; 0: none)
extern uint32_t g_flashUntil;
// somebody is shown (the draw sites test this before calling in: solo and versus pay only this test)
extern bool g_shown;
// changes whenever what the players' marks show may have changed (part of the retained map's key)
extern uint32_t g_drawKey;

// mission start and end (src/shared_play.cpp MissionStart / MissionStop); every state of this part is per mission
void MissionStart(NC_STACK_ypaworld *yw);
void MissionStop(NC_STACK_ypaworld *yw);
// each frame of a shared mission (src/shared_play.cpp Frame): the host's snapshots, a guest's gauges and expiry
void Frame(NC_STACK_ypaworld *yw);
// Resolve only a player in the current roster and only a live unit of our station.
// A caller drawing both eyes must copy the position, never retain this pointer.
NC_STACK_ypabact *PlayerUnit(NC_STACK_ypaworld *yw, int seat, bool includeStation);
// the view model (read only; empty outside a shared mission)
const Model &View();
// this machine's seat (0..3; -1 none)
int MySeat();

// src/yparobo.cpp placeMessage: a guest's own station message for the shared station is dropped (true)
inline bool GuestDropsLocalEvent(const NC_STACK_ypabact *robo) { return g_guestStation && robo == g_guestStation; }
// ... the host's station placed a message (its repetition filter passed): every guest in the mission gets it
void HostStationEvent(NC_STACK_yparobo *robo, const robo_arg134 *arg);
void HostStationHit();
// src/ypabact.cpp ModifyEnergy (called only when g_hostStation is set): the host's station lost energy to a hit (bySide:
// the hitting unit's owner, -1 none)
inline void NoteStationHit(const NC_STACK_ypabact *u, int energy, int ownSide, int bySide)
{
    if ( g_hostStation && u == g_hostStation && energy < 0 && bySide >= 0 && bySide != ownSide )
        HostStationHit();
}
// the station gauge shows the hit warning now (src/yw_game_ui.cpp)
bool StationFlash();
// the station panel's values on a guest while the host's last state is fresh (held: as latched at the hold's start;
// false: the world's own values are shown)
struct GaugeView
{
    int energy = 0, maxEnergy = 0, vehiclePool = 0, beamPool = 0, reloadPS = 0, loadFlags = 0, lossFlags = 0;
};
bool GuestGauges(GaugeView *g);
// the fill banks the panel draws AND its click toggles (one value for both): a guest's clicked banks until the host
// shows them, else the host's fresh state, else the station's own (worldFill); the host: worldFill
int PanelFill(int worldFill);
// a guest clicked a fill bank (1, 4 or 8) to `on` (src/yw_game_ui.cpp): kept until the host shows it
void NoteLocalFill(int bank, bool on);
// the host: what a player who joins the running mission needs (start id, station message boundary and history,
// presence, gauges, hold); false outside a shared mission or on a guest
bool HostSnapshot(JoinSnapshot *out);
// joining a running mission (src/join_run_net.h RegisterExtension, id kJoinExt): the host's bytes, taken at the capture
// with a fresh presence and station sample (published to the players too, so their numbers stay ordered); a joiner's
// check of them against its own mission; its import once its mission started (presence, gauges seeded without a flash,
// the history as text only, the next number, the hold as sampled); and the host's step at the join's commit (fresh
// presence and gauges to everyone, the station messages placed since the capture to the joiner)
std::vector<uint8_t> JoinCapture(NC_STACK_ypaworld *yw);
bool JoinCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
void JoinApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
void HostJoinCommitted(NC_STACK_ypaworld *yw, int seat);
// a guest's world is about to be rebuilt from the host's full update (src/shared_play.cpp GuestBeforeResync): no unit of
// the old tree stays in the speech player, the gauges fall back to the world's values until the next state
void BeforeWorldRefresh(NC_STACK_ypaworld *yw);
// a unit object goes away (src/shared_play.cpp UnitGone): the speech player does not keep it
void UnitGone(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u);
// every network mission frame (src/yw.cpp, after the session flow's hold is decided): the shared pause's boundary. While
// held the world, its gauges and the shown players stay as they are; at its end they count from then and the host
// sends them again; messages that arrive while held go into the log as text
void NoteHold(NC_STACK_ypaworld *yw, bool held);
// the mission's END was decided by the host (src/shared_play.cpp HostEndWait) or taken by a guest (GuestEndAck):
// everything of this start is cleared (restart, return to the lobby and a host that left end the same way)
void EndOfMission(NC_STACK_ypaworld *yw);
// src/yw_game_ui.cpp VoiceMessagePlayFile: a voice file the host's relayed message asked for (logged as proof)
extern bool g_voiceWatch;
void NoteVoice(const std::string &file, bool found);

// drawing (src/coop_marks.cpp): the 3D marks and names (overlay pass), the tactical map's marks and names (iconW x
// iconH: the map's unit icon at this zoom), a squad manager row's marks for units another player drives, and the
// station row's marks for the station guns another player drives
void Draw3D(NC_STACK_ypaworld *yw, std::vector<uint8_t> *cur);
void DrawMap(NC_STACK_ypaworld *yw, std::vector<uint8_t> *cur, int iconW, int iconH);
void SquadRowMarks(NC_STACK_ypaworld *yw, NC_STACK_ypabact *commander, std::vector<uint8_t> *cur);
void StationRowMarks(NC_STACK_ypaworld *yw, std::vector<uint8_t> *cur);
// the HUD's own boxes this frame, in screen pixels (the sight, the unit readout, the health bars, the top and bottom bars,
// the open windows): what an overlay keeps clear of (the chat over the game: src/coop_chat.cpp); up to cap, the count
int HudReserve(NC_STACK_ypaworld *yw, DisplayLayout::Box *out, int cap);
}

#endif
