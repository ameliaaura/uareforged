#ifndef UA_COOP_TARGETS_H
#define UA_COOP_TARGETS_H

// 2026-12-06: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the host sends
// the shared squads' primary and secondary targets (a unit by its id, a sector by its point) and the squad leaders'
// routes (up to 32 points, the loop bit, the point being followed), and every guest's tactical map, squad list and
// vehicle compass draw them as the host has them. The messages, their checks and the model below are this game's own
// (see "Differences" below).
//
// What a guest of a shared-station mission (src/net_shared.h) shows of where the shared squads go and what they
// attack. A guest simulates nothing, and targets are not part of the ordinary unit update, so its own copies of the
// squads never learn an order given after the mission began. The host keeps a table of what the map draws for every
// unit of the shared station's tree (squad leaders and their units; station guns are left out) and sends it on the
// co-op channel (src/coop_control.h), host -> active guests, mission phase, this mission's number:
//   CK_TARGET_PAGE (14)  one page of records (below). A change goes out at the next unit-data send as a "delta" page
//                        (only the units that changed, an emptied unit as an empty record); every kKeyframeMs the whole
//                        table goes out as a numbered keyframe of 1..kMaxPages pages. Unreliable: a lost delta is
//                        repaired by the next keyframe, a repeated or late one changes nothing (every record carries
//                        the host's serial for that unit's state). While the shared pause or a join's hold stops the
//                        unit-data sends, the host serves the table and the asks from its network frame instead.
//   CK_TARGET_ASK (15)   guest -> host, 4 bytes (u32 0): a whole keyframe to this guest alone, reliable (after its
//                        world was rebuilt from the host's full update, once it entered play, when a keyframe misses
//                        pages for kStageLimitMs or nothing was confirmed for kExpireMs). At most one answer per seat
//                        every kAskGapMs.
// The guest keeps what arrived in a presentation cache (Mirror below), never in the units' own target fields: the
// guest's simulation and its attacker lists are untouched. The draw sites read the cache through
// src/coop_targets.cpp Look; a unit target is looked up by its id at every draw (a read-only lookup kept up by the
// frame services, never rebuilt by a draw) and drawn only while alive and seen by the shared side. Nothing is drawn
// for a unit before the host's state for it has arrived, after it went away here, or after this guest's world was
// rebuilt, until the host confirms it again. A guest's Shift-clicks are decided on the host's state of the squad (and
// the clicks of the same hold still on their way: Pending below) and drawn as pending until the host shows them.
//
// Differences from how UA-Coop-Edition does it, and why:
//   - checked before anything changes: route count 0..32, the point followed within the route, loop only on a route,
//     finite points on the map, a sector target on the map, target kinds none/sector/unit only, the unit in the
//     shared station's tree; a page that breaks a rule is dropped whole (theirs bounded the bytes read but wrote
//     counts and indices as they came, and wrote into the simulation fields of the guest's units);
//   - per-unit serials and numbered keyframes: an older or repeated record never undoes a newer one, a unit the host
//     no longer lists is cleared at the next keyframe (theirs had no order, and a full buffer left the remaining units
//     stale until a later packet, which could stop at the same point);
//   - deltas plus periodic keyframes instead of the whole table every second send;
//   - a separate presentation cache (theirs set the units' target pointers, which the guest's own code then used).
//
// No engine headers: tests/coop_targets_test.cpp checks it on its own.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace CoopTargets
{

enum : uint8_t
{
    kPageKind = 14,   // CK_TARGET_PAGE
    kAskKind = 15     // CK_TARGET_ASK
};

constexpr int kMaxPoints = 32;                // route points (src/join_run.h kMaxWaypoints, the engine's array)
constexpr uint32_t kKeyframeMs = 2000;        // the whole table again this often (wall clock)
constexpr uint32_t kAskAfterMs = 3000;        // a guest with no whole keyframe this long asks for one (one is due every
                                              // 2 s), then again every kAskRetryMs until one comes, held or not
constexpr uint32_t kAskRetryMs = 1000;
constexpr uint32_t kRepairGraceMs = 3000;     // ... and hides what it shows only when an ask got nothing this long
constexpr uint32_t kExpireMs = 6000;          // ... and never before this long without a whole keyframe
constexpr uint32_t kStageLimitMs = 1500;      // a keyframe still missing pages this long after its first: asked again
constexpr uint32_t kPendingMs = 2500;         // a guest's route edit is drawn as pending at most this long after its
                                              // result, until the host's state for the squad changes
constexpr uint32_t kPendingLostMs = 5000;     // ... and at most this long while no result came
constexpr uint32_t kAskGapMs = 500;           // the host answers one ask per seat this often at most
constexpr int kPagesPerSend = 8;              // keyframe pages per unit-data send at most (the rest follow at the next)
constexpr int kDeltaPagesPerSend = 8;         // change pages per send at most (more changes: a keyframe carries them)
constexpr size_t kMaxPayload = 1172;          // src/net_msgcheck.h kControlMaxPayload
constexpr uint16_t kPageHead = 20;
constexpr uint16_t kRecHead = 40;
constexpr uint16_t kMaxPages = 256;
constexpr size_t kMaxEntries = 2048;          // units in one table (a larger tree: its keyframes are partial, below)
constexpr uint16_t kAskBytes = 4;

enum TargetKind : uint8_t
{
    K_NONE = 0,
    K_CELL = 1,   // a sector: id = its index (y * width + x), the point = the target point in it
    K_UNIT = 2,   // a unit: id = its unit id; the point is always 0,0 (no position travels: the guest draws to the
                  // unit where it sees it, or not at all)
    K_COUNT
};
// the flags byte: the route bits, then what the squad list and the route clicks need beyond the drawn targets
enum RouteFlags : uint8_t
{
    R_ROUTE = 1,    // a route (with points)
    R_LOOP = 2,     // ... looped
    R_ATTACK = 4,   // an attack order: a unit target, or the 1998 ground path towards one (a route click starts anew)
    R_PRIM = 8,     // any primary target (also kinds not drawn, as a formation): the squad list's "moving"
    R_SEC = 16,     // any secondary target: the squad list's "fighting"
    R_ALL = 31
};
// PG_PARTIAL: a keyframe of a table too large for one (kMaxEntries / kMaxPages): it confirms the units it lists and
// clears none it leaves out (successive ones cover the rest)
enum PageFlags : uint16_t { PG_KEYFRAME = 1, PG_PARTIAL = 2, PG_ALL = 3 };

inline void Put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t Get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline void Put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline uint16_t Get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline void PutF(uint8_t *p, float f) { uint32_t v; memcpy(&v, &f, 4); Put32(p, v); }
inline float GetF(const uint8_t *p) { uint32_t v = Get32(p); float f; memcpy(&f, &v, 4); return f; }
// serial numbers wrap; 0 is never a valid one
inline bool Newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }
inline uint32_t Next(uint32_t s) { return s + 1 ? s + 1 : 1; }

// ---- one unit's record ----------------------------------------------------------------------------------------------
// 40 bytes + 8 per route point, little-endian:
//   0 u32 unit   4 u32 serial (the host's number for this state of this unit; nonzero)
//   8 u8 primary kind   9 u8 secondary kind   10 u8 route flags (R_*)   11 u8 route points (0..32)
//   12 i16 point followed (-1 without a route; 0..points with one)   14 u16 0
//   16 u32 primary id   20 u32 secondary id   24 f32 primary x, z   32 f32 secondary x, z
//   40 points x (f32 x, f32 z)
// Rules: a kind's id and point as above (K_NONE: id 0, point 0,0; K_CELL: the point lies in that sector; K_UNIT:
// point 0,0); a route is its points: no points = no route bits and -1; points = R_ROUTE (R_LOOP optional) and a point
// followed within 0..points. Every number finite and on the map. An empty record (no target, no route, no flags)
// clears the unit.
struct Rec
{
    uint32_t unit = 0, serial = 0;
    uint8_t pk = K_NONE, sk = K_NONE, rflags = 0, rcount = 0;
    int16_t current = -1;
    uint32_t pid = 0, sid = 0;
    uint8_t retired = 0;   // the guest's own mark (not on the wire): the unit went away or its world was rebuilt; not
                           // shown until the host's state for it is confirmed again
    float px = 0, pz = 0, sx = 0, sz = 0;
    float pts[kMaxPoints][2];

    Rec() { memset(pts, 0, sizeof(pts)); }
    bool Empty() const { return pk == K_NONE && sk == K_NONE && rcount == 0 && rflags == 0; }
    size_t Bytes() const { return kRecHead + 8u * rcount; }
    // the same drawing: a unit target by its id only (its point is where it was, which moves all the time)
    bool SameContent(const Rec &o) const
    {
        if ( pk != o.pk || sk != o.sk || rflags != o.rflags || rcount != o.rcount || current != o.current || pid != o.pid || sid != o.sid )
            return false;
        if ( pk == K_CELL && (px != o.px || pz != o.pz) )
            return false;
        if ( sk == K_CELL && (sx != o.sx || sz != o.sz) )
            return false;
        for ( int i = 0; i < rcount; i++ )
            if ( pts[i][0] != o.pts[i][0] || pts[i][1] != o.pts[i][1] )
                return false;
        return true;
    }
};

// the map a record must lie on: sectors (width * height) and the world's extent (x 0..maxX, z -maxZ..0) with a margin
struct Bounds
{
    uint32_t cells = 0;
    uint32_t width = 0;   // sectors in a row (0: the sector/point agreement is not checked)
    float maxX = 0, maxZ = 0;
    static constexpr float kSector = 1200.0f;   // src/world/consts.h CVSectorLength
    static constexpr float kMargin = 1200.0f;   // one sector beyond the edge (the 1998 border sectors)
    bool Point(float x, float z) const
    {
        return std::isfinite(x) && std::isfinite(z) && x >= -kMargin && x <= maxX + kMargin && z <= kMargin && z >= -maxZ - kMargin;
    }
};

inline bool ValidTarget(uint8_t kind, uint32_t id, float x, float z, const Bounds &b)
{
    switch ( kind )
    {
    case K_NONE: return id == 0 && x == 0.0f && z == 0.0f;
    case K_CELL:
    {
        if ( id >= b.cells || !b.Point(x, z) )
            return false;
        if ( !b.width )
            return true;
        const long cx = (long)std::floor(x / Bounds::kSector), cy = (long)std::floor(-z / Bounds::kSector);
        return cx >= 0 && cy >= 0 && (uint32_t)cx < b.width && (uint32_t)(cy * (long)b.width + cx) == id;
    }
    case K_UNIT: return id != 0 && x == 0.0f && z == 0.0f;
    default: return false;
    }
}

inline bool ValidRec(const Rec &r, const Bounds &b)
{
    if ( !r.unit || !r.serial || r.rcount > kMaxPoints || (r.rflags & ~R_ALL) )
        return false;
    if ( !ValidTarget(r.pk, r.pid, r.px, r.pz, b) || !ValidTarget(r.sk, r.sid, r.sx, r.sz, b) )
        return false;
    if ( r.rcount == 0 )
    {
        if ( (r.rflags & (R_ROUTE | R_LOOP)) || r.current != -1 )
            return false;
    }
    else if ( !(r.rflags & R_ROUTE) || r.current < 0 || r.current > r.rcount )
        return false;
    for ( int i = 0; i < r.rcount; i++ )
        if ( !b.Point(r.pts[i][0], r.pts[i][1]) )
            return false;
    return true;
}

inline size_t EncodeRec(const Rec &r, uint8_t *o)
{
    memset(o, 0, kRecHead);
    Put32(o, r.unit);
    Put32(o + 4, r.serial);
    o[8] = r.pk;
    o[9] = r.sk;
    o[10] = r.rflags;
    o[11] = r.rcount;
    Put16(o + 12, (uint16_t)r.current);
    Put32(o + 16, r.pid);
    Put32(o + 20, r.sid);
    PutF(o + 24, r.px);
    PutF(o + 28, r.pz);
    PutF(o + 32, r.sx);
    PutF(o + 36, r.sz);
    for ( int i = 0; i < r.rcount; i++ )
    {
        PutF(o + kRecHead + 8 * i, r.pts[i][0]);
        PutF(o + kRecHead + 8 * i + 4, r.pts[i][1]);
    }
    return r.Bytes();
}

// false = malformed (too short, a reserved byte, a count over 32); the rules are ValidRec's
inline bool DecodeRec(const uint8_t *in, size_t left, Rec *r, size_t *used)
{
    if ( left < kRecHead || in[14] || in[15] || in[11] > kMaxPoints )
        return false;
    const size_t n = kRecHead + 8u * in[11];
    if ( left < n )
        return false;
    *r = Rec();
    r->unit = Get32(in);
    r->serial = Get32(in + 4);
    r->pk = in[8];
    r->sk = in[9];
    r->rflags = in[10];
    r->rcount = in[11];
    r->current = (int16_t)Get16(in + 12);
    r->pid = Get32(in + 16);
    r->sid = Get32(in + 20);
    r->px = GetF(in + 24);
    r->pz = GetF(in + 28);
    r->sx = GetF(in + 32);
    r->sz = GetF(in + 36);
    for ( int i = 0; i < r->rcount; i++ )
    {
        r->pts[i][0] = GetF(in + kRecHead + 8 * i);
        r->pts[i][1] = GetF(in + kRecHead + 8 * i + 4);
    }
    *used = n;
    return true;
}

// ---- a page (CK_TARGET_PAGE) --------------------------------------------------------------------------------------
//   0 u32 station (the shared station's unit id)   4 u32 keyframe number (0 in a delta)   8 u32 the host's serial when
//   the page was made   12 u16 page index   14 u16 pages (1..kMaxPages)   16 u16 records   18 u16 flags (PG_KEYFRAME)
//   20 records
// Rules: a delta is one page (index 0 of 1, keyframe number 0, flags 0); a keyframe has a nonzero number and
// PG_KEYFRAME; records exactly fill the payload, each unit at most once in a page, every record valid.
struct PageHead
{
    uint32_t station = 0, keyframe = 0, serial = 0;
    uint16_t index = 0, count = 1, records = 0, flags = 0;
    bool Keyframe() const { return (flags & PG_KEYFRAME) != 0; }
    bool Partial() const { return (flags & PG_PARTIAL) != 0; }
};

inline void EncodeHead(const PageHead &h, uint8_t *o)
{
    Put32(o, h.station);
    Put32(o + 4, h.keyframe);
    Put32(o + 8, h.serial);
    Put16(o + 12, h.index);
    Put16(o + 14, h.count);
    Put16(o + 16, h.records);
    Put16(o + 18, h.flags);
}

// Records from recs[first] on that fit one page; returns the payload length (0: not even one fits, impossible: one
// record is at most 296 bytes). *taken = how many went in.
inline size_t EncodePage(PageHead h, const Rec *recs, size_t n, uint8_t *out, size_t *taken)
{
    size_t at = kPageHead, k = 0;
    while ( k < n && at + recs[k].Bytes() <= kMaxPayload )
        at += EncodeRec(recs[k++], out + at);
    h.records = (uint16_t)k;
    EncodeHead(h, out);
    *taken = k;
    return k || n == 0 ? at : 0;
}

// how many pages a set of records needs (each page as full as EncodePage makes it)
inline size_t PagesFor(const Rec *recs, size_t n)
{
    size_t pages = 0, k = 0;
    do
    {
        size_t at = kPageHead;
        while ( k < n && at + recs[k].Bytes() <= kMaxPayload )
            at += recs[k++].Bytes();
        pages++;
    } while ( k < n );
    return pages;
}

enum Verdict : uint8_t
{
    V_OK = 0,
    V_MALFORMED,    // the bytes or a rule (whole page dropped)
    V_STATION,      // not this mission's shared station
    V_FOREIGN,      // a record names a unit that is not in the shared tree here (whole page dropped)
    V_OLD,          // a keyframe older than (or the same as) the one shown or being gathered
    V_REPEAT,       // a keyframe page already here
};
inline const char *VerdictName(uint8_t v)
{
    static const char *n[] = {"ok", "malformed", "not the shared station", "a unit outside the shared tree", "old keyframe", "repeat"};
    return v <= V_REPEAT ? n[v] : "?";
}

// the whole page decoded and checked into h and recs (cleared first); recs is the caller's (no allocation once it
// has grown)
inline Verdict DecodePage(const uint8_t *in, size_t len, const Bounds &b, PageHead *h, std::vector<Rec> *recs)
{
    recs->clear();
    if ( !in || len < kPageHead || len > kMaxPayload )
        return V_MALFORMED;
    h->station = Get32(in);
    h->keyframe = Get32(in + 4);
    h->serial = Get32(in + 8);
    h->index = Get16(in + 12);
    h->count = Get16(in + 14);
    h->records = Get16(in + 16);
    h->flags = Get16(in + 18);
    if ( !h->station || !h->serial || (h->flags & ~PG_ALL) || h->count == 0 || h->count > kMaxPages || h->index >= h->count )
        return V_MALFORMED;
    if ( h->Keyframe() ? h->keyframe == 0 : (h->keyframe != 0 || h->count != 1 || h->flags != 0) )
        return V_MALFORMED;
    size_t at = kPageHead;
    for ( uint16_t i = 0; i < h->records; i++ )
    {
        Rec r;
        size_t used = 0;
        if ( !DecodeRec(in + at, len - at, &r, &used) || !ValidRec(r, b) )
            return V_MALFORMED;
        // a delta may name a state newer than the page's own serial only if the host's numbers broke: refused
        if ( Newer(r.serial, h->serial) )
            return V_MALFORMED;
        for ( const Rec &o : *recs )
            if ( o.unit == r.unit )
                return V_MALFORMED;
        recs->push_back(r);
        at += used;
    }
    if ( at != len )
        return V_MALFORMED;
    return V_OK;
}

// ---- the host's table -----------------------------------------------------------------------------------------------
// What the map draws for every unit of the shared tree, each with the serial of its last change. Update takes this
// send's records (sorted by unit, no empties, serials unset) and gives the changes: a new or changed unit with a new
// serial, a unit no longer listed as an empty record with a new serial. The vectors keep their storage.
struct HostTable
{
    std::vector<Rec> cur;
    uint32_t serial = 0;

    void Clear()
    {
        cur.clear();
        serial = 0;
    }
    // fresh: sorted by unit, unique; dirty: cleared first, then filled; returns dirty->size()
    size_t Update(std::vector<Rec> *fresh, std::vector<Rec> *dirty)
    {
        dirty->clear();
        size_t i = 0, j = 0;
        while ( i < cur.size() || j < fresh->size() )
        {
            if ( j >= fresh->size() || (i < cur.size() && cur[i].unit < (*fresh)[j].unit) )
            {
                Rec gone;
                gone.unit = cur[i].unit;
                gone.serial = serial = Next(serial);
                dirty->push_back(gone);
                i++;
            }
            else if ( i >= cur.size() || (*fresh)[j].unit < cur[i].unit )
            {
                (*fresh)[j].serial = serial = Next(serial);
                dirty->push_back((*fresh)[j]);
                j++;
            }
            else
            {
                if ( cur[i].SameContent((*fresh)[j]) )
                {
                    (*fresh)[j].serial = cur[i].serial;
                    // the fallback point of a unit target follows the host's latest (sent with the next keyframe)
                }
                else
                {
                    (*fresh)[j].serial = serial = Next(serial);
                    dirty->push_back((*fresh)[j]);
                }
                i++;
                j++;
            }
        }
        cur.swap(*fresh);
        return dirty->size();
    }
};

// ---- the guest's cache ----------------------------------------------------------------------------------------------
// Entries sorted by unit; an empty entry is a cleared unit (kept with its serial so an older record cannot bring it
// back). A keyframe's pages are gathered apart and replace the entries at once when the last one arrives; an entry
// changed by a delta newer than the keyframe's serial stays. Every check of a page against the gathering keyframe
// (number, serial, page count, the units already gathered) is made before anything here changes.
// Ageing: what is shown must be confirmed by a whole keyframe at least every kExpireMs (Reanchor holds that clock
// still during a shared pause); else it is hidden, not forgotten: the serials, the keyframe number and the base stay,
// so a late or repeated page from before can never bring back a state the host had replaced. The next keyframe shows
// it again (with the same content too).
struct Mirror
{
    std::vector<Rec> entries;
    uint32_t station = 0;
    uint32_t base = 0;            // the serial of the newest whole keyframe shown, or the joiner's floor (0: none yet)
    uint32_t shownKeyframe = 0;
    bool haveBase = false;
    bool hidden = false;          // nothing shown (expired) until the next keyframe
    uint32_t heard = 0;           // wall ms of the last page taken (0: none)
    uint32_t confirmed = 0;       // wall ms of the last keyframe taken whole (or the seed, or the first delta)
    uint32_t askFirst = 0, askLast = 0;   // wall ms of this guest's first and last ask since then (0: none)
    uint32_t keyFloor = 0;        // no keyframe number at or below this is gathered (one dropped at a world rebuild)
    uint32_t serialMark = 0;      // the newest serial of a keyframe taken (whole or partial) or of the seed
    uint32_t revision = 0;        // changes with every change of what is drawn
    // the keyframe being gathered
    uint32_t stKey = 0, stSerial = 0, stStart = 0;
    uint16_t stCount = 0, stHave = 0;
    bool stPartial = false, stAsked = false;
    bool stPage[kMaxPages];
    std::vector<Rec> staged, merged;
    // counts (logs and tests)
    uint32_t deltas = 0, keyframes = 0, applied = 0, stale = 0, expiries = 0;

    Mirror() { memset(stPage, 0, sizeof(stPage)); }

    void ClearGathering()
    {
        stKey = stSerial = stStart = 0;
        stCount = stHave = 0;
        stPartial = stAsked = false;
        memset(stPage, 0, sizeof(stPage));
        staged.clear();
    }
    void Clear()
    {
        entries.clear();
        ClearGathering();
        station = base = shownKeyframe = heard = confirmed = askFirst = askLast = keyFloor = serialMark = 0;
        haveBase = hidden = false;
        deltas = keyframes = applied = stale = expiries = 0;
        revision++;
    }
    static std::vector<Rec>::const_iterator At(const std::vector<Rec> &v, uint32_t unit)
    {
        return std::lower_bound(v.begin(), v.end(), unit, [](const Rec &r, uint32_t u) { return r.unit < u; });
    }
    const Rec *Find(uint32_t unit) const
    {
        auto it = At(entries, unit);
        return (it != entries.end() && it->unit == unit) ? &*it : nullptr;
    }
    // what is drawn for a unit: nothing while hidden, retired or cleared
    const Rec *Shown(uint32_t unit) const
    {
        const Rec *r = hidden ? nullptr : Find(unit);
        return (r && !r->retired && !r->Empty()) ? r : nullptr;
    }
    size_t Shown() const
    {
        size_t n = 0;
        if ( !hidden )
            for ( const Rec &r : entries )
                n += (r.Empty() || r.retired) ? 0 : 1;
        return n;
    }
    // one record of a delta: taken when it is newer than what is known for the unit
    bool TakeOne(const Rec &r)
    {
        auto it = std::lower_bound(entries.begin(), entries.end(), r.unit, [](const Rec &e, uint32_t u) { return e.unit < u; });
        if ( it != entries.end() && it->unit == r.unit )
        {
            if ( !Newer(r.serial, it->serial) )
                return false;
            *it = r;
        }
        else
        {
            if ( haveBase && !Newer(r.serial, base) )
                return false;   // the keyframe shown is newer and did not list it: it is empty there
            entries.insert(it, r);
        }
        return true;
    }
    // a checked page (DecodePage); the caller checked the station and that every unit is in its shared tree
    Verdict Take(const PageHead &h, const std::vector<Rec> &recs, uint32_t now)
    {
        if ( station && h.station != station )
            Clear();
        if ( !h.Keyframe() )
        {
            station = h.station;
            heard = now ? now : 1;
            if ( !confirmed )
                confirmed = heard;
            deltas++;
            int n = 0;
            for ( const Rec &r : recs )
            {
                if ( TakeOne(r) )
                    n++;
                else
                    stale++;
            }
            applied += n;
            if ( n )
                revision++;
            return V_OK;
        }
        // every check first: nothing changes for an old, repeated or inconsistent page
        if ( shownKeyframe && !Newer(h.keyframe, shownKeyframe) )
            return V_OLD;
        if ( keyFloor && !Newer(h.keyframe, keyFloor) )
            return V_OLD;
        if ( (haveBase && Newer(base, h.serial)) || (serialMark && Newer(serialMark, h.serial)) )
            return V_OLD;   // a keyframe never goes back behind a state shown
        const bool same = stKey && stKey == h.keyframe;
        if ( same )
        {
            if ( h.count != stCount || h.serial != stSerial || h.Partial() != stPartial )
                return V_MALFORMED;
            if ( stPage[h.index] )
                return V_REPEAT;
            for ( const Rec &r : recs )
                for ( const Rec &o : staged )
                    if ( o.unit == r.unit )
                        return V_MALFORMED;   // one unit on two pages of a keyframe
        }
        else if ( stKey && (!Newer(h.keyframe, stKey) || Newer(stSerial, h.serial)) )
            return V_OLD;   // (nor behind the one being gathered)
        station = h.station;
        heard = now ? now : 1;
        if ( !same )
        {
            ClearGathering();
            stKey = h.keyframe;
            stSerial = h.serial;
            stCount = h.count;
            stPartial = h.Partial();
            stStart = heard;
        }
        stPage[h.index] = true;
        stHave++;
        staged.insert(staged.end(), recs.begin(), recs.end());
        if ( stHave == stCount )
            Commit(heard);
        return V_OK;
    }
    void Commit(uint32_t now)
    {
        std::sort(staged.begin(), staged.end(), [](const Rec &a, const Rec &b) { return a.unit < b.unit; });
        merged.clear();
        size_t i = 0, j = 0;
        while ( i < staged.size() || j < entries.size() )
        {
            if ( j >= entries.size() || (i < staged.size() && staged[i].unit < entries[j].unit) )
                merged.push_back(staged[i++]);
            else if ( i >= staged.size() || entries[j].unit < staged[i].unit )
            {
                // not in the keyframe: a whole one clears it unless a delta newer than the keyframe set it; a partial one
                // leaves it as it is
                if ( stPartial || Newer(entries[j].serial, stSerial) )
                    merged.push_back(entries[j]);
                j++;
            }
            else
            {
                merged.push_back(Newer(entries[j].serial, staged[i].serial) && Newer(entries[j].serial, stSerial) ? entries[j] : staged[i]);
                i++;
                j++;
            }
        }
        entries.swap(merged);
        if ( !stPartial )
        {
            base = stSerial;
            haveBase = true;
        }
        shownKeyframe = stKey;
        if ( !serialMark || Newer(stSerial, serialMark) )
            serialMark = stSerial;
        keyframes++;
        hidden = false;
        confirmed = now ? now : 1;
        askFirst = askLast = 0;
        revision++;
        ClearGathering();
    }
    // no whole keyframe for kAskAfterMs: time to ask (again every kAskRetryMs), whatever else arrives, held or not
    bool WantAsk(uint32_t now) const
    {
        return confirmed && (uint32_t)(now - confirmed) >= kAskAfterMs && (!askLast || (uint32_t)(now - askLast) >= kAskRetryMs);
    }
    void NoteAsk(uint32_t now)
    {
        if ( !askFirst )
            askFirst = now ? now : 1;
        askLast = now ? now : 1;
    }
    // nothing confirmed for ms, and an ask got nothing for kRepairGraceMs: hidden until the next keyframe (not on a link
    // that merely lost a table or two: the ask's whole keyframe comes first); true when it was hidden now
    bool Expire(uint32_t now, uint32_t ms)
    {
        if ( hidden || !confirmed || (uint32_t)(now - confirmed) < ms || !askFirst || (uint32_t)(now - askFirst) < kRepairGraceMs )
            return false;
        hidden = true;
        expiries++;
        revision++;
        return true;
    }
    // the world is rebuilt: the keyframe being gathered is dropped, and none at or below its number is taken later
    void DropGathering()
    {
        if ( stKey && (!keyFloor || Newer(stKey, keyFloor)) )
            keyFloor = stKey;
        ClearGathering();
    }
    // a stall (no frame service for a while: a load): the ageing clocks restart
    void Reanchor(uint32_t now)
    {
        if ( confirmed )
            confirmed = now ? now : 1;
        if ( stKey )
            stStart = now ? now : 1;
    }
    // a keyframe still missing pages for ms; true once per keyframe (the caller asks for a whole one)
    bool GatherOverdue(uint32_t now, uint32_t ms)
    {
        if ( !stKey || stAsked || (uint32_t)(now - stStart) < ms )
            return false;
        stAsked = true;
        return true;
    }
    // the unit went away here, or the world is rebuilt: its state is not shown until confirmed again (its serial stays)
    void Retire(uint32_t unit)
    {
        auto it = std::lower_bound(entries.begin(), entries.end(), unit, [](const Rec &e, uint32_t u) { return e.unit < u; });
        if ( it != entries.end() && it->unit == unit && !it->retired )
        {
            it->retired = 1;
            revision++;
        }
    }
    void RetireAll()
    {
        for ( Rec &r : entries )
            r.retired = 1;
        revision++;
    }
    // the joiner's first view: the records its mission state gave, at the host's serial `floor` of that moment (no
    // keyframe older than it is taken afterwards; 0: none known, anything the host sends replaces them)
    void Seed(uint32_t st, std::vector<Rec> &recs, uint32_t floor, uint32_t now)
    {
        Clear();
        station = st;
        std::sort(recs.begin(), recs.end(), [](const Rec &a, const Rec &b) { return a.unit < b.unit; });
        for ( Rec &r : recs )
        {
            r.serial = floor;
            if ( !r.Empty() && (entries.empty() || entries.back().unit != r.unit) )
                entries.push_back(r);
        }
        base = floor;
        haveBase = floor != 0;
        serialMark = floor;
        confirmed = now ? now : 1;
        revision++;
    }
};

// The route a guest's click is decided on, as a 15-bit tag (1..0x7FFF) of what the cache shows for the squad: route
// and loop and attack bits, the points (not the point being followed: progress along a route keeps the tag), and,
// without a route, the map target. The host computes the same from its own table (the same record) and runs a route
// click only when they agree (src/remote_orders.h WHY_ROUTE). No record (an idle squad) has its own tag.
inline uint16_t RouteTag(const Rec *r)
{
    uint32_t h = 2166136261u;
    auto mix = [&h](uint32_t x) {
        for ( int i = 0; i < 4; i++ )
        {
            h ^= (x >> (8 * i)) & 0xFF;
            h *= 16777619u;
        }
    };
    auto mixf = [&](float f) { uint32_t v; memcpy(&v, &f, 4); mix(v); };
    if ( r && !r->Empty() )
    {
        mix(r->rflags & (R_ROUTE | R_LOOP | R_ATTACK));
        mix(r->rcount);
        for ( int i = 0; i < r->rcount; i++ )
        {
            mixf(r->pts[i][0]);
            mixf(r->pts[i][1]);
        }
        if ( !(r->rflags & R_ROUTE) )
        {
            mix(r->pk);
            mix(r->pid);
            if ( r->pk == K_CELL )
            {
                mixf(r->px);
                mixf(r->pz);
            }
        }
    }
    const uint16_t t = (uint16_t)((h ^ (h >> 15) ^ (h >> 30)) & 0x7FFF);
    return t ? t : 1;
}
constexpr uint16_t kTagAfterMine = 0x8000;   // with the low 15 bits of the guest's previous route click's seq

// ---- a guest's own route clicks until the host's state shows them -------------------------------------------------
// A guest executes no order: its Shift-clicks go to the host. What a click means (begin, add, append after the
// current order, close the loop: src/route_queue.h) is decided from the HOST's state of the squad (the cache), and
// while the clicks of a hold are on their way, from that state with the clicks sent so far applied (RouteState), so
// a second click of the hold extends what the first one started. The clicked points are drawn as pending until the
// host's result: refused = gone at once; accepted = until the host's state for the squad changes (kPendingMs at most).
enum EditKind : uint8_t { E_BEGIN = 0, E_ADD, E_CYCLE, E_AFTER, E_APPEND };

struct RouteState
{
    bool onRoute = false, loop = false, cellTarget = false, attacking = false;
    int count = 0;
    float first[2] = {0, 0};    // the route's first point (the loop anchor of an append)
    float target[2] = {0, 0};   // the map position the squad is sent to (the anchor of "after")
};

inline RouteState StateOf(const Rec *r)
{
    RouteState s;
    if ( !r )
        return s;
    s.onRoute = (r->rflags & R_ROUTE) && r->rcount > 0;
    s.loop = (r->rflags & R_LOOP) != 0;
    s.count = r->rcount;
    s.cellTarget = r->pk == K_CELL;
    s.attacking = (r->rflags & R_ATTACK) != 0;
    if ( r->rcount )
    {
        s.first[0] = r->pts[0][0];
        s.first[1] = r->pts[0][1];
    }
    if ( r->pk == K_CELL )
    {
        s.target[0] = r->px;
        s.target[1] = r->pz;
    }
    return s;
}

struct Pending
{
    static constexpr int kMaxSeqs = 16;
    uint32_t unit = 0;
    RouteState st;                    // the host's state with the clicks sent so far applied
    float pts[kMaxPoints][2];         // the clicked points (drawn as pending)
    int n = 0;
    uint32_t seqs[kMaxSeqs];
    int nseq = 0;
    uint32_t startAt = 0, resolvedAt = 0, lastSeq = 0;
    uint16_t startTag = 0;            // the host's route tag the hold started from (the edit is shown once it differs)
    // where the pending line starts: the end of the shown route (add, append), the squad (begin), or fromPt (after: the
    // map target); a loop click closes it back to the route's first point
    enum From : uint8_t { FROM_ROUTE_END = 0, FROM_SQUAD = 1, FROM_POINT = 2 };
    uint8_t from = FROM_ROUTE_END;
    float fromPt[2] = {0, 0};
    bool closes = false;

    Pending() { Clear(); }
    void Clear()
    {
        unit = 0;
        st = RouteState();
        memset(pts, 0, sizeof(pts));
        n = nseq = 0;
        memset(seqs, 0, sizeof(seqs));
        startAt = resolvedAt = lastSeq = 0;
        startTag = 0;
        from = FROM_ROUTE_END;
        fromPt[0] = fromPt[1] = 0;
        closes = false;
    }
    bool Active() const { return unit != 0; }
    // the state a click of `forUnit` is decided on: the pending model for the squad being edited, else the host's
    RouteState For(uint32_t forUnit, const Rec *confirmed) const
    {
        return (unit && unit == forUnit) ? st : StateOf(confirmed);
    }
    // the route tag the next click of `forUnit` carries: after this guest's own click still pending (the next click of the
    // hold), else the tag of what the host shows (`known`: the cache shows the host's state; false: 0, not sent)
    uint16_t TagFor(uint32_t forUnit, const Rec *confirmed, bool known) const
    {
        if ( unit && unit == forUnit && lastSeq && (nseq || !resolvedAt || RouteTag(confirmed) == startTag) )
            return (uint16_t)(kTagAfterMine | (lastSeq & 0x7FFF));
        return known ? RouteTag(confirmed) : 0;
    }
    // one route click sent (its order number seq) for a squad whose host state is `confirmed`
    void Sent(uint32_t forUnit, const Rec *confirmed, uint32_t seq, uint8_t kind, float x, float z, uint32_t now)
    {
        if ( unit != forUnit )
        {
            Clear();
            unit = forUnit;
            st = StateOf(confirmed);
            startTag = RouteTag(confirmed);
            startAt = now ? now : 1;
        }
        resolvedAt = 0;
        lastSeq = seq;
        if ( nseq < kMaxSeqs )
            seqs[nseq++] = seq;
        auto add = [&](float px, float pz) {
            if ( n < kMaxPoints )
            {
                pts[n][0] = px;
                pts[n][1] = pz;
                n++;
            }
        };
        switch ( kind )
        {
        case E_CYCLE:
            st.loop = st.onRoute;
            closes = st.onRoute;
            break;
        case E_AFTER:
            from = st.cellTarget ? FROM_POINT : FROM_SQUAD;
            fromPt[0] = st.target[0];
            fromPt[1] = st.target[1];
            n = 0;
            if ( st.cellTarget )
            {
                st.first[0] = st.target[0];
                st.first[1] = st.target[1];
                st.count = 2;
            }
            else
            {
                st.first[0] = x;
                st.first[1] = z;
                st.count = 1;
            }
            st.onRoute = true;
            st.loop = st.attacking = st.cellTarget = false;
            add(x, z);
            break;
        case E_ADD:
        case E_APPEND:
            if ( st.onRoute && st.count > 0 && !st.attacking )
            {
                st.count = std::min(kMaxPoints, st.count + 1);
                add(x, z);
                break;
            }
            // (no route there any more: the host starts one, as a begin)
            /* fall through */
        default:   // E_BEGIN
            from = FROM_SQUAD;
            closes = false;
            st.onRoute = true;
            st.loop = st.attacking = st.cellTarget = false;
            st.count = 1;
            st.first[0] = x;
            st.first[1] = z;
            n = 0;
            add(x, z);
            break;
        }
    }
    // the host's result for order seq; a refusal drops the pending clicks at once (true: something changed)
    bool Result(uint32_t seq, bool ok, uint32_t now)
    {
        int at = -1;
        for ( int i = 0; i < nseq; i++ )
            if ( seqs[i] == seq )
                at = i;
        if ( at < 0 )
            return false;
        if ( !ok )
        {
            Clear();
            return true;
        }
        seqs[at] = seqs[--nseq];
        if ( !nseq )
            resolvedAt = now ? now : 1;
        return false;
    }
    // each frame, with the tag of what the host shows for the squad now: every click answered and the host's route no
    // longer the one the hold started from (the edit is shown, whichever of page and result came first), or the time is
    // up: no longer pending (true: cleared)
    bool Service(uint16_t tagNow, uint32_t now)
    {
        if ( !unit )
            return false;
        const bool done = (!nseq && resolvedAt && (tagNow != startTag || (uint32_t)(now - resolvedAt) >= kPendingMs)) ||
                          (nseq && (uint32_t)(now - startAt) >= kPendingLostMs);
        if ( done )
            Clear();
        return done;
    }
};

// a stable summary of a table or a cache for the test comparisons: units with something drawn, their content (a unit
// target by id), in unit order (FNV-1a)
inline uint32_t Digest(const std::vector<Rec> &v, size_t *shown = nullptr)
{
    uint32_t h = 2166136261u;
    auto mix = [&h](uint32_t x) {
        for ( int i = 0; i < 4; i++ )
        {
            h ^= (x >> (8 * i)) & 0xFF;
            h *= 16777619u;
        }
    };
    auto mixf = [&](float f) { mix((uint32_t)(int32_t)lroundf(f)); };
    size_t n = 0;
    for ( const Rec &r : v )
    {
        if ( r.Empty() )
            continue;
        n++;
        mix(r.unit);
        mix(r.pk | (r.sk << 8) | (r.rflags << 16) | ((uint32_t)r.rcount << 24));
        mix((uint32_t)(uint16_t)r.current);
        mix(r.pid);
        mix(r.sid);
        if ( r.pk == K_CELL )
        {
            mixf(r.px);
            mixf(r.pz);
        }
        if ( r.sk == K_CELL )
        {
            mixf(r.sx);
            mixf(r.sz);
        }
        for ( int i = 0; i < r.rcount; i++ )
        {
            mixf(r.pts[i][0]);
            mixf(r.pts[i][1]);
        }
    }
    if ( shown )
        *shown = n;
    return h;
}

// ---- the join's floor (a mission-state extension, src/join_run_net.h RegisterExtension, id kJoinExt) -------------
// 8 bytes: u32 the host's table serial at the capture (its table refreshed from the world first), u32 0. The joiner
// stamps its first view with it, so no keyframe made before the capture can replace that view.
constexpr uint16_t kJoinExt = 2;
constexpr size_t kJoinBytes = 8;
inline bool DecodeJoin(const uint8_t *p, size_t n, uint32_t *serial)
{
    if ( !p || n != kJoinBytes || Get32(p + 4) != 0 )
        return false;
    *serial = Get32(p);
    return true;
}

// ---- the engine side (src/coop_targets.cpp; not used by the unit test) ------------------------------------------------
} // namespace CoopTargets

class NC_STACK_ypaworld;
class NC_STACK_ypabact;
struct cellArea;

namespace CoopTargets
{
// a shared guest's mission runs (the draw sites test this one flag: solo, versus and the host pay only this test)
extern bool g_guest;
// changes whenever what the cache draws may have changed (part of the retained map's key)
extern uint32_t g_drawKey;

// What the draw sites draw for one unit on a shared guest, from the cache (Look): targets resolved by id now, a unit
// target only while alive and seen by the shared station's side.
struct View
{
    uint8_t pk = K_NONE, sk = K_NONE;
    NC_STACK_ypabact *pUnit = nullptr, *sUnit = nullptr;   // K_UNIT: the target here (nullptr: nothing drawn to it)
    cellArea *pCell = nullptr;                              // K_CELL: the sector
    float px = 0, pz = 0, sx = 0, sz = 0;                   // K_CELL: the point; K_UNIT: the unit's position now
    bool route = false, loop = false;                       // a route: squad leaders only
    int count = 0, current = -1;
    const float (*pts)[2] = nullptr;
    int pendingN = 0;                                       // this guest's route clicks not yet shown by the host
    const float (*pendingPts)[2] = nullptr;
    uint8_t pendingFrom = 0;                                // Pending::From: where its line starts
    const float *pendingFromPt = nullptr, *pendingFirst = nullptr;
    bool pendingCloses = false;                             // a loop click: closed back to pendingFirst
};
// false: nothing known for that unit (nothing is drawn). Only on a shared guest. No allocation, no lookup rebuild.
bool Look(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u, View *v);
// what the squad list shows of a unit on a shared guest: 0 nothing known, 1 moving (a primary target), 2 fighting (a
// secondary target)
int Activity(const NC_STACK_ypabact *u);
// a guest's Shift-click on squad `u`: the state its meaning is decided on (the host's, with this hold's clicks applied)
RouteState ClickState(const NC_STACK_ypabact *u);
// a guest's route order was sent (src/remote_orders.cpp Send: kind E_*, the click's point) / its result came
void GuestEditSent(uint32_t squad, uint32_t seq, uint8_t kind, float x, float z);
void GuestEditResult(uint32_t seq, bool ok);
// a guest's route click: the tag it carries (src/remote_orders.h Order::tag); 0 = the host's state of the squad is not
// known here (hidden, retired, nothing yet): the click is not sent (GuestRouteUnknown: the hold starts over, a
// keyframe is asked)
uint16_t GuestRouteTag(uint32_t squad);
void GuestRouteUnknown();
// the interface's Shift hold starts over (its click count and loop point): after a refused or undecidable click
bool TakeHoldReset();
// the host: a guest's route click (seat, its tag) is decided on the squad's route as it is now / it ran (or not)
bool HostRouteMatches(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact *sq, uint16_t tag);
void HostRouteEdited(NC_STACK_ypaworld *yw, int seat, uint32_t seq, NC_STACK_ypabact *sq, bool ok);
#ifdef UA_TEST_HOOKS
// test builds (UA_TGT_TEST "race <n>"): the host gives that squad a route of its own just before a guest's route click
// runs, as another player's order arriving first would
void TestRouteRace(NC_STACK_ypaworld *yw, NC_STACK_ypabact *sq);
#endif

void MissionStart(NC_STACK_ypaworld *yw);
void MissionStop(NC_STACK_ypaworld *yw);
// every frame of the mission (src/shared_play.cpp Frame)
void Frame(NC_STACK_ypaworld *yw);
// every network frame of a shared session, held or not (src/yw_net.cpp yw_HandleNetMsg): a guest's ageing, asks and
// lookup; a host's sends while the shared pause or the join's snapshot hold stops the unit-data sends
void NetFrame(NC_STACK_ypaworld *yw);
// the host: at its unit-data send (src/yw_net.cpp yw_HandleNetMsg), after the world's update and the orders ran
void HostSend(NC_STACK_ypaworld *yw);
// the host: a joiner is in play (src/join_run_engine.cpp): the table refreshed from the world, a keyframe to everyone
void HostJoinCommitted(NC_STACK_ypaworld *yw, int seat);
// the join's floor (kJoinExt): the host's bytes at the capture, the joiner's check and its keeping of them
std::vector<uint8_t> JoinCapture(NC_STACK_ypaworld *yw);
bool JoinCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
void JoinApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
// a joiner: its mission state's targets and routes are in the units' fields (src/yw_net.cpp yw_JoinRunApply): the
// cache starts from them, at the join's floor, until the host's first keyframe
void JoinSeed(NC_STACK_ypaworld *yw);
// a guest: the host's full update replaced the shared tree / is about to (src/shared_play.cpp GuestBeforeResync)
void BeforeWorldRefresh(NC_STACK_ypaworld *yw);
// a unit object goes away (no pointer to it stays in the lookup; its state is not shown until confirmed again)
void UnitGone(NC_STACK_ypabact *u);
} // namespace CoopTargets

#endif
