// 2026-12-03: adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2 (see src/coop_report.h).
#include "coop_report.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <utility>

namespace CoopReport
{
namespace
{
void PutU16(std::vector<uint8_t> *o, uint16_t v)
{
    o->push_back((uint8_t)v);
    o->push_back((uint8_t)(v >> 8));
}
void PutU32(std::vector<uint8_t> *o, uint32_t v)
{
    for ( int i = 0; i < 4; i++ )
        o->push_back((uint8_t)(v >> (8 * i)));
}
uint16_t GetU16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t GetU32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// the engine's history records (src/world/history.h): the bytes after the type byte; 0 = no such record
size_t RecordBytes(uint8_t type)
{
    switch ( type )
    {
    case 1: return 4;    // Frame: u32 time
    case 2: return 3;    // Conq: x, y, owner
    case 3: return 5;    // VhclKill: owners, u16 type, x, y
    case 4: return 5;    // VhclCreate: owner, u16 type, x, y
    case 6: return 3;    // PowerST: x, y, owner
    case 7: return 11;   // Upgrade: x, y, owner, kind, 0, u16 vehicle, u16 weapon, u16 building
    default: return 0;
    }
}

// the reader: every read checked against the end
struct In
{
    const uint8_t *p;
    size_t n;
    size_t at = 0;
    bool Need(size_t k) const { return k <= n - at; }
};

int Validate(const Report &r)
{
    if ( r.flags & ~F_ALL )
        return E_FLAGS;
    if ( r.stationOwner < 1 || r.stationOwner > 7 || r.level > 999 || r.endTimeMs > kMaxReplayMs )
        return E_HEADER;
    for ( const OwnerStats &s : r.stats )
        for ( int32_t v : s.v )
            if ( v < 0 )
                return E_STATS;

    // rows: keyed by participant (unique), the seat only shown
    if ( r.rows.empty() || r.rows.size() > (size_t)kMaxRows )
        return E_ROW;
    std::set<uint32_t> seen;
    uint64_t rowKills = 0;
    for ( size_t i = 0; i < r.rows.size(); i++ )
    {
        const Row &w = r.rows[i];
        const bool other = w.slot == KillCredit::kNoSlot;
        if ( other )
        {
            if ( i + 1 != r.rows.size() || w.participant != 0 || !w.name.empty() || w.left || !(r.flags & F_OTHERS) ||
                 r.rows.size() != (size_t)kMaxRows )
                return E_ROW;
        }
        else if ( w.slot >= KillCredit::kSlots || w.participant == 0 || !seen.insert(w.participant).second )
            return E_ROW;
        if ( !NameOk(w.name) )
            return E_NAME;
        if ( w.types.size() > (size_t)kMaxTypes )
            return E_ROW;
        uint64_t sum = 0;
        std::set<uint16_t> types;
        for ( const TypeCount &t : w.types )
        {
            if ( t.count == 0 || !types.insert(t.type).second )
                return E_ROW;
            sum += t.count;
        }
        if ( sum != w.kills )
            return E_ROW;
        rowKills += w.kills;
    }
    if ( (r.flags & F_OTHERS) && r.rows.back().slot != KillCredit::kNoSlot )
        return E_ROW;

    // the kills add up
    if ( rowKills + r.forces + r.cascade + r.friendly > r.totalKills )
        return E_HEADER;

    if ( r.flags & F_SUMMARY )
    {
        // the END summary alone: no detail
        if ( (r.flags & (F_HISTORY | F_HISTORY_CUT | F_CREDITS_PARTIAL)) || !r.credits.empty() || !r.history.empty() )
            return E_FLAGS;
        return E_OK;
    }

    // credits, one per history kill record
    const bool partial = r.totalKills > kMaxCredits;
    if ( partial != ((r.flags & F_CREDITS_PARTIAL) != 0) )
        return E_FLAGS;
    if ( r.credits.size() != (partial ? kMaxCredits : r.totalKills) )
        return E_CREDITS;
    std::vector<uint32_t> per(r.rows.size(), 0);
    uint32_t forces = 0;
    for ( uint8_t c : r.credits )
    {
        if ( c < r.rows.size() )
            per[c]++;
        else if ( c == KillCredit::kCreditForces )
            forces++;
        else if ( c != KillCredit::kCreditNobody )
            return E_CREDITS;
    }
    for ( size_t i = 0; i < r.rows.size(); i++ )
        if ( partial ? per[i] > r.rows[i].kills : per[i] != r.rows[i].kills )
            return E_CREDITS;
    if ( partial ? forces > r.forces : forces != r.forces )
        return E_CREDITS;

    // history: frames never past the host's end
    if ( r.flags & F_HISTORY )
    {
        if ( (r.flags & F_HISTORY_CUT) || r.history.empty() || r.history.size() > kMaxHistory )
            return E_HISTORY;
        uint32_t kills = 0, last = 0;
        if ( !CheckHistory(r.history.data(), r.history.size(), 0, 0, r.endTimeMs, &kills, &last) || kills != r.totalKills )
            return E_HISTORY;
    }
    else if ( !r.history.empty() )
        return E_HISTORY;
    return E_OK;
}
}

const char *ErrorName(int e)
{
    static const char *n[E_COUNT] = {"ok", "short", "long", "magic", "version", "flags", "header", "stats", "row",
                                     "name", "credits", "history"};
    return e >= 0 && e < E_COUNT ? n[e] : "?";
}

bool NameOk(const std::string &s)
{
    if ( s.size() > (size_t)kMaxName )
        return false;
    size_t i = 0;
    while ( i < s.size() )
    {
        const uint8_t c = (uint8_t)s[i];
        size_t len;
        uint32_t cp;
        if ( c < 0x80 )
        {
            if ( c < 0x20 || c == 0x7F )
                return false;
            i++;
            continue;
        }
        else if ( (c & 0xE0) == 0xC0 ) { len = 2; cp = c & 0x1F; }
        else if ( (c & 0xF0) == 0xE0 ) { len = 3; cp = c & 0x0F; }
        else if ( (c & 0xF8) == 0xF0 ) { len = 4; cp = c & 0x07; }
        else
            return false;
        if ( i + len > s.size() )
            return false;
        for ( size_t k = 1; k < len; k++ )
        {
            const uint8_t d = (uint8_t)s[i + k];
            if ( (d & 0xC0) != 0x80 )
                return false;
            cp = (cp << 6) | (d & 0x3F);
        }
        // no overlong forms, no surrogates, nothing past U+10FFFF, no C1 controls
        if ( (len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) ||
             (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF || (cp >= 0x80 && cp < 0xA0) )
            return false;
        i += len;
    }
    return true;
}

std::string CleanName(const std::string &s)
{
    // keep whole valid characters while they fit; drop everything else
    std::string out;
    size_t i = 0;
    while ( i < s.size() )
    {
        const uint8_t c = (uint8_t)s[i];
        size_t len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if ( len == 0 || i + len > s.size() )
        {
            i++;
            continue;
        }
        const std::string ch = s.substr(i, len);
        i += len;
        if ( !NameOk(ch) )
            continue;
        if ( out.size() + ch.size() > (size_t)kMaxName )
            break;
        out += ch;
    }
    return out;
}

bool CheckHistory(const uint8_t *h, size_t n, int mapW, int mapH, uint32_t maxFrameMs, uint32_t *kills, uint32_t *lastFrameMs)
{
    uint32_t k = 0, last = 0;
    size_t at = 0;
    auto cellOk = [&](uint8_t x, uint8_t y) { return mapW <= 0 || mapH <= 0 || (x < mapW && y < mapH); };
    while ( at < n )
    {
        const uint8_t type = h[at++];
        const size_t len = RecordBytes(type);
        if ( len == 0 || len > n - at )
            return false;
        const uint8_t *d = h + at;
        switch ( type )
        {
        case 1:
        {
            const uint32_t t = GetU32(d);
            if ( t < last || t > maxFrameMs || t > kMaxReplayMs )
                return false;
            last = t;
            break;
        }
        case 2:
        case 6:
            if ( d[2] > 7 || !cellOk(d[0], d[1]) )
                return false;
            break;
        case 3:
            k++;
            break;
        case 4:
            if ( d[0] > 7 )
                return false;
            break;
        case 7:
            if ( d[2] > 7 || d[3] > 7 || d[4] != 0 || !cellOk(d[0], d[1]) )
                return false;
            break;
        }
        at += len;
    }
    *kills = k;
    *lastFrameMs = last;
    return true;
}

Report Build(const KillCredit::Tally &tally, const uint8_t *history, size_t historyBytes,
             const std::array<OwnerStats, 8> &stats, uint8_t stationOwner, uint32_t level, uint32_t mission,
             uint32_t endTimeMs, bool summary)
{
    Report r;
    r.stationOwner = stationOwner;
    r.level = level;
    r.mission = mission;
    r.stats = stats;
    r.endTimeMs = endTimeMs > kMaxReplayMs ? kMaxReplayMs : endTimeMs;
    for ( OwnerStats &s : r.stats )
        for ( int32_t &v : s.v )
            if ( v < 0 )
                v = 0;

    // the history: kept when it checks (no frame after the end) and fits; its kill records are the credits' ordinals
    uint32_t hk = 0, last = 0;
    const bool histOk = historyBytes > 0 && CheckHistory(history, historyBytes, 0, 0, r.endTimeMs, &hk, &last);
    // a history that holds kills the tally never saw (a mission loaded from a save): those come first, nobody's
    const bool aligned = histOk && hk >= tally.Kills();
    if ( !summary )
    {
        if ( aligned && historyBytes <= kMaxHistory )
        {
            r.flags |= F_HISTORY;
            r.history.assign(history, history + historyBytes);
        }
        else if ( historyBytes > 0 )
            r.flags |= F_HISTORY_CUT;
    }
    r.totalKills = aligned ? hk : tally.Kills();
    const uint32_t before = r.totalKills - tally.Kills();

    // rows, one per participant
    for ( const KillCredit::Row &lr : tally.Rows() )
    {
        Row w;
        w.slot = lr.slot;
        w.participant = lr.participant;
        w.name = lr.slot == KillCredit::kNoSlot ? std::string() : CleanName(lr.name);
        w.kills = lr.kills;
        w.losses = lr.losses;
        w.left = lr.slot != KillCredit::kNoSlot && !lr.present;
        uint32_t other = 0;
        for ( const auto &t : lr.byType )
        {
            const uint32_t c = t.second;
            // a count past 16 bits, or more types than fit: into "other types" (the sum stays exact)
            if ( (int)w.types.size() < kMaxTypes - 1 && c <= 0xFFFF && t.first != kOtherTypes )
            {
                TypeCount tc;
                tc.type = t.first;
                tc.count = (uint16_t)c;
                w.types.push_back(tc);
            }
            else
                other += c;
        }
        if ( other )
        {
            TypeCount tc;
            tc.type = kOtherTypes;
            tc.count = (uint16_t)(other > 0xFFFF ? 0xFFFF : other);
            w.types.push_back(tc);
        }
        if ( lr.slot == KillCredit::kNoSlot )
            r.flags |= F_OTHERS;
        r.rows.push_back(w);
    }
    if ( r.rows.empty() )   // always a row for the host's player
    {
        Row w;
        w.slot = 0;
        w.participant = 1;
        r.rows.push_back(w);
    }

    r.forces = tally.Forces();
    r.cascade = tally.Count(KillCredit::W_CASCADE);
    r.friendly = tally.Count(KillCredit::W_FRIENDLY);
    r.noRecord = tally.NoRecord();
    if ( summary )
    {
        r.flags |= F_SUMMARY;
        return r;
    }

    // credits, by kill ordinal: the tally's detail (its own cap is far above kMaxCredits)
    const uint32_t want = r.totalKills > kMaxCredits ? kMaxCredits : r.totalKills;
    if ( r.totalKills > kMaxCredits )
        r.flags |= F_CREDITS_PARTIAL;
    r.credits.assign(want, KillCredit::kCreditNobody);
    const std::vector<KillCredit::Entry> &e = tally.Entries();
    for ( uint32_t i = 0; i < e.size() && before + i < want; i++ )
        r.credits[before + i] = KillCredit::CreditCode(e[i]);
    return r;
}

Report SummaryOf(const Report &full)
{
    Report s = full;
    s.flags = (uint8_t)((full.flags & F_OTHERS) | F_SUMMARY);
    s.credits.clear();
    s.history.clear();
    return s;
}

bool SameTotals(const Report &a, const Report &b)
{
    if ( a.level != b.level || a.mission != b.mission || a.endTimeMs != b.endTimeMs || a.totalKills != b.totalKills ||
         a.forces != b.forces || a.cascade != b.cascade || a.friendly != b.friendly || a.stationOwner != b.stationOwner ||
         a.rows.size() != b.rows.size() )
        return false;
    for ( size_t i = 0; i < a.rows.size(); i++ )
        if ( a.rows[i].participant != b.rows[i].participant || a.rows[i].kills != b.rows[i].kills ||
             a.rows[i].losses != b.rows[i].losses || a.rows[i].name != b.rows[i].name )
            return false;
    for ( size_t i = 0; i < 8; i++ )
        for ( int k = 0; k < 7; k++ )
            if ( a.stats[i].v[k] != b.stats[i].v[k] )
                return false;
    return true;
}

bool Encode(const Report &r, std::vector<uint8_t> *out)
{
    if ( Validate(r) != E_OK )
        return false;
    std::vector<uint8_t> o;
    o.reserve(kHeaderBytes + kStatsBytes + r.credits.size() + r.history.size() + 1024);
    PutU32(&o, kMagic);
    o.push_back(kVersion);
    o.push_back(r.flags);
    o.push_back((uint8_t)r.rows.size());
    o.push_back(r.stationOwner);
    PutU32(&o, r.level);
    PutU32(&o, r.mission);
    PutU32(&o, r.endTimeMs);
    PutU32(&o, r.totalKills);
    PutU32(&o, (uint32_t)r.credits.size());
    PutU32(&o, (uint32_t)r.history.size());
    PutU32(&o, r.forces);
    PutU32(&o, r.cascade);
    PutU32(&o, r.friendly);
    PutU32(&o, r.noRecord);
    o.resize(kHeaderBytes, 0);
    for ( const OwnerStats &s : r.stats )
        for ( int32_t v : s.v )
            PutU32(&o, (uint32_t)v);
    for ( const Row &w : r.rows )
    {
        o.push_back(w.slot);
        o.push_back((uint8_t)w.name.size());
        o.push_back((uint8_t)w.types.size());
        o.push_back(w.left ? 1 : 0);
        PutU32(&o, w.participant);
        PutU32(&o, w.kills);
        PutU32(&o, w.losses);
        o.insert(o.end(), w.name.begin(), w.name.end());
        for ( const TypeCount &t : w.types )
        {
            PutU16(&o, t.type);
            PutU16(&o, t.count);
        }
    }
    o.insert(o.end(), r.credits.begin(), r.credits.end());
    o.insert(o.end(), r.history.begin(), r.history.end());
    if ( o.size() > kMaxBytes )
        return false;
    out->swap(o);
    return true;
}

int Decode(const uint8_t *p, size_t n, Report *out)
{
    if ( !p || n < kHeaderBytes + kStatsBytes )
        return E_SHORT;
    if ( n > kMaxBytes )
        return E_LONG;
    if ( GetU32(p) != kMagic )
        return E_MAGIC;
    if ( p[4] != kVersion )
        return E_VERSION;
    Report r;
    r.flags = p[5];
    const uint8_t rowCount = p[6];
    r.stationOwner = p[7];
    r.level = GetU32(p + 8);
    r.mission = GetU32(p + 12);
    r.endTimeMs = GetU32(p + 16);
    r.totalKills = GetU32(p + 20);
    const uint32_t creditCount = GetU32(p + 24);
    const uint32_t historyBytes = GetU32(p + 28);
    r.forces = GetU32(p + 32);
    r.cascade = GetU32(p + 36);
    r.friendly = GetU32(p + 40);
    r.noRecord = GetU32(p + 44);
    if ( r.flags & ~F_ALL )
        return E_FLAGS;
    for ( size_t i = 48; i < kHeaderBytes; i++ )
        if ( p[i] )
            return E_HEADER;
    // counts before any allocation
    if ( rowCount < 1 || rowCount > kMaxRows || creditCount > kMaxCredits || historyBytes > kMaxHistory ||
         r.endTimeMs > kMaxReplayMs )
        return E_HEADER;
    In in{p, n, kHeaderBytes};
    for ( OwnerStats &s : r.stats )
        for ( int32_t &v : s.v )
        {
            v = (int32_t)GetU32(p + in.at);
            in.at += 4;
        }
    for ( int i = 0; i < rowCount; i++ )
    {
        if ( !in.Need(kRowFixed) )
            return E_SHORT;
        const uint8_t *q = p + in.at;
        Row w;
        w.slot = q[0];
        const uint8_t nameBytes = q[1], typeCount = q[2];
        if ( q[3] > 1 )
            return E_ROW;
        w.left = q[3] == 1;
        if ( nameBytes > kMaxName )
            return E_NAME;
        if ( typeCount > kMaxTypes )
            return E_ROW;
        w.participant = GetU32(q + 4);
        w.kills = GetU32(q + 8);
        w.losses = GetU32(q + 12);
        in.at += kRowFixed;
        if ( !in.Need((size_t)nameBytes + typeCount * 4u) )
            return E_SHORT;
        w.name.assign((const char *)p + in.at, nameBytes);
        in.at += nameBytes;
        for ( int t = 0; t < typeCount; t++ )
        {
            TypeCount tc;
            tc.type = GetU16(p + in.at);
            tc.count = GetU16(p + in.at + 2);
            in.at += 4;
            w.types.push_back(tc);
        }
        r.rows.push_back(w);
    }
    if ( !in.Need(creditCount) )
        return E_SHORT;
    r.credits.assign(p + in.at, p + in.at + creditCount);
    in.at += creditCount;
    if ( !in.Need(historyBytes) )
        return E_SHORT;
    r.history.assign(p + in.at, p + in.at + historyBytes);
    in.at += historyBytes;
    if ( in.at != n )
        return E_LONG;
    const int v = Validate(r);
    if ( v != E_OK )
        return v;
    *out = std::move(r);
    return E_OK;
}

// ---- Presentation ----
void Presentation::Expect(uint32_t level, uint32_t mission)
{
    // a report staged under another key (a late one of an earlier start of the same level) is dropped, not shown
    if ( _keyed && (_level != level || _mission != mission) )
    {
        _pending = false;
        _staged = Report();
        _keyed = false;
        _shown = 0;
        _pendingKind = 0;
    }
    _expectSet = true;
    _expLevel = level;
    _expMission = mission;
}

bool SameSeatsThroughout(const Report &r)
{
    if ( r.flags & F_OTHERS )
        return false;
    bool seat[256] = {false};
    for ( const Row &w : r.rows )
    {
        if ( w.left || w.slot == KillCredit::kNoSlot || w.participant == 0 || seat[w.slot] )
            return false;
        seat[w.slot] = true;
    }
    return true;
}

bool Presentation::KeyOk(uint32_t level, uint32_t mission) const
{
    if ( _expectSet && (level != _expLevel || mission != _expMission) )
        return false;
    if ( _keyed && (level != _level || mission != _mission) )
        return false;
    return true;
}

Presentation::Result Presentation::Stage(Report &&r, uint32_t level, uint32_t mission)
{
    if ( r.level != level || r.mission != mission || !KeyOk(r.level, r.mission) )
        return OTHER_MISSION;
    const int kind = (r.flags & F_SUMMARY) ? 1 : 2;
    const int have = _pending ? _pendingKind : _shown;
    if ( have == 2 || (have == 1 && kind == 1) || (_pending && _shown == 2) )
        return REPEAT;   // ignored: nothing changes
    if ( have == 1 && !SameTotals(_pending ? _staged : _summary, r) )
        return CHANGED;  // a full report after a summary must tell the same totals
    _keyed = true;
    _level = r.level;
    _mission = r.mission;
    _staged = std::move(r);
    _pending = true;
    _pendingKind = kind;
    return STAGED;
}

bool Presentation::Take(uint32_t debriefLevel, Report *out)
{
    if ( !_pending || debriefLevel != _level || (_expectSet && (_level != _expLevel || _mission != _expMission)) )
        return false;   // only the report of the announced key (level and mission number) is shown
    _pending = false;
    _shown = _pendingKind;
    if ( _shown == 1 )
        _summary = _staged;
    *out = std::move(_staged);
    _staged = Report();   // (nothing of it kept here)
    return true;
}

void Presentation::Clear()
{
    *this = Presentation();   // every buffer freed
}

// ---- ReplayCursor ----
bool ReplayCursor::Load(const std::vector<uint8_t> &h, uint32_t maxFrameMs)
{
    *this = ReplayCursor();
    uint32_t kills = 0, last = 0;
    if ( !CheckHistory(h.data(), h.size(), 0, 0, maxFrameMs, &kills, &last) )
        return false;
    uint32_t frame = 0;
    size_t at = 0;
    while ( at < h.size() )
    {
        const uint8_t type = h[at++];
        const size_t len = RecordBytes(type);
        if ( type == 1 )
        {
            frame = GetU32(&h[at]);
            _frames.push_back(frame);
            _haveFrame = true;
            _lastFrame = frame;
        }
        else
        {
            Event e;
            e.type = type;
            e.frame = _frames.empty() ? 0 : frame;
            e.at = (uint32_t)at;
            _events.push_back(e);
            if ( _frames.empty() )
                _preFrame++;
        }
        at += len;
    }
    return true;
}

size_t ReplayCursor::Advance(uint32_t replayMs, size_t *from)
{
    *from = _added;
    size_t n = 0;
    while ( _added < _events.size() && n < kAddPerFrame )
    {
        // the records before the first frame at once; after a frame of time T once the replay is past T
        if ( _added >= _preFrame && !(replayMs > _events[_added].frame) )
            break;
        _added++;
        n++;
    }
    return _added;
}

size_t ReplayCursor::DrawFrom(uint32_t replayMs)
{
    while ( _window < _added && replayMs - _events[_window].frame >= kDrawWindowMs )
        _window++;
    size_t from = _window;
    if ( _added - from > kDrawPerFrame )
        from = _added - kDrawPerFrame;
    return from;
}

uint32_t ReplayCursor::ShownFrame(uint32_t replayMs) const
{
    const auto it = std::lower_bound(_frames.begin(), _frames.end(), replayMs);
    return it != _frames.end() ? *it : _lastFrame;
}
}
