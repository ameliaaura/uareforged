#ifndef UA_COOP_SAVE_H
#define UA_COOP_SAVE_H

// A SAVED CO-OP GAME (the rules as data; no engine types: tests/coop_save_test.cpp). The engine side is
// src/coop_save_engine.cpp (src/coop_save_net.h).
//
// Only the host saves, and only into its own profile: during a shared co-op mission the host's in-mission menu has
// "Save the game"; the host's world is written in the 1998 mission save format (the format of 0.sgm) as one file per
// mission of the host's campaign, save:<profile>/coop_<level>.sgm (a newer save of the same mission replaces the older
// one). Nothing is sent to a guest's computer and nothing of a guest's is written. The file starts with one comment
// line, the CO-OP HEADER below, which the 1998 loader passes over as a comment. It says what the game needs to know
// before anything is loaded:
//
//   ; UA co-op save 2 version=<a.b.c> campaign=<0..2> content=<hex8> rules=<hex8> mission=<hex8> progress=<hex8>
//     level=<1..255> difficulty=<0..2> flags=<0..1> ff=<0..1> station=<0..1> flying=<0..1> tx=<x> tz=<z> time=<ms>
//     date=<s> body=<hex8> head=<hex8>
//
// (one line; the format number first: a reader takes the keys of that format only; the keys in exactly this order,
// each once, separated by one space, nothing after head=). `version` is the game version that wrote it, `campaign`,
// `content` and `rules` the host's campaign, its data identity and its rules digest (src/coop_manifest.h), `mission`
// the mission's own data check (the shared data check of its level and the files it reads, src/yw_net.cpp), `progress` a digest of the host's campaign state the mission was started from (what a
// won mission later changes), `level` the mission, `difficulty`/`flags` the session's difficulty and player scaling
// (src/coop_difficulty.h), `ff` direct friendly fire (src/coop_combat.h), `station` the Host Station's movement and
// `flying`/`tx`/`tz` the leg it was flying (src/station_flight.h), `time` the mission time and `date` the wall clock
// (seconds since 1970) of the save, `body` the FNV-1a of every byte after the header line (a CR before a LF left out: Windows writes saves with CR LF), `head` the FNV-1a of the header line
// itself up to the space before head= (an edit of the line is a damaged save). Who was seated is not saved: any group
// of one to four may resume it.
//
// After the header line and before the 1998 body come the CO-OP RECORDS, comment lines the 1998 loader passes over too
// (all inside `body`): what the 1998 format does not keep and a resumed co-op mission needs, each "; coop <kind> ..." with
// decimal or 8-digit hex fields, in this order of kinds, ended by "; coop end":
//   gun <station hex8> <mount 0..63> <id hex8> <energy>       every live station gun by its station and mount
//   target <unit hex8> <primary type 0..6> <primary id hex8> <secondary type 0..6> <secondary id hex8>
//                                                              a unit's targets that are units (resolved by id on load)
//   build <x> <y> <building 0..255> <owner 0..7> <time ms> <total ms>   a building under construction
//   sector <index> <purpose 0..8> <purpose index>              a sector whose purpose the 1998 load does not rebuild
//   power <count> <value>...                                   every sector's power, in sector order
//   tech <x> <y> <upgrade> <owner 0..7>                        the technology taken, in the order taken
//   stats <owner 0..7> <destroyed> <by player> <time> <sectors> <score> <power> <upgrades>
//                                                              the mission's faction totals so far (the debriefing's)
//   layout <index> <model 0..255> <building 0..255> <health 0..255 x9>
//                                                              a protected sector's own layout (a technology sector,
//                                                              a gate, a super item), put back after the 1998 loader
//                                                              set them up from the mission's map
//   end
//
// Where a save may be loaded (each refusal with its reason before anything is taken down):
//   - a co-op save only in a co-op session, by its host, for the host's current campaign with the same content and
//     rules, the same campaign state it was started from, by a game that is not older than the one that wrote it;
//   - a single-player save (no co-op header) never in a co-op session; a co-op save never in single player (it was
//     played with the co-op rules: the difficulty, the station's movement, the enemy scaling).

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace CoopSave
{

constexpr int kFormat = 2;   // 2: the mission's data check, the header's own digest and the co-op records
constexpr const char *kTag = "; UA co-op save ";
constexpr size_t kMaxHeaderLine = 512;

struct Header
{
    int format = kFormat;
    std::string version;          // "0.8.7"
    int campaign = 0;
    uint32_t content = 0, rules = 0, mission = 0, progress = 0;
    int level = 0;
    int difficulty = 1, flags = 0, ff = 0, station = 0;
    bool flying = false;
    float tx = 0, tz = 0;
    uint32_t time = 0, date = 0;
    uint32_t body = 0;
    uint32_t head = 0;
};

inline uint32_t Fnv(const char *p, size_t n, uint32_t h = 2166136261u)
{
    for ( size_t i = 0; i < n; i++ )
        h = (h ^ (uint8_t)p[i]) * 16777619u;
    return h;
}
inline uint32_t Fnv(const std::string &s) { return Fnv(s.data(), s.size()); }
// the body's digest as the text reads: a CR before a LF is left out (a save is written in text mode, CR LF on Windows)
inline uint32_t BodyDigest(const char *p, size_t n)
{
    uint32_t h = 2166136261u;
    for ( size_t i = 0; i < n; i++ )
        if ( !(p[i] == '\r' && i + 1 < n && p[i + 1] == '\n') )
            h = (h ^ (uint8_t)p[i]) * 16777619u;
    return h;
}
inline uint32_t BodyDigest(const std::string &s) { return BodyDigest(s.data(), s.size()); }

// "coop_<level>.sgm": the file name of the host's save of a mission (its profile folder)
inline std::string FileName(int level)
{
    return "coop_" + std::to_string(level) + ".sgm";
}

// a version is made of numbers and dots only ("0.8.7")
inline bool VersionOk(const std::string &v)
{
    if ( v.empty() || v.size() > 16 || v.front() == '.' || v.back() == '.' )
        return false;
    for ( size_t i = 0; i < v.size(); i++ )
        if ( !((v[i] >= '0' && v[i] <= '9') || (v[i] == '.' && v[i - 1] != '.')) )
            return false;
    return true;
}

// a newer than b (dotted numbers, compared part by part; a missing part counts as 0)
inline bool VersionNewer(const std::string &a, const std::string &b)
{
    // each part as a 32-bit number of at most nine digits (the same on every system; more digits count as 999999999)
    size_t i = 0, j = 0;
    while ( i < a.size() || j < b.size() )
    {
        uint32_t x = 0, y = 0;
        int dx = 0, dy = 0;
        while ( i < a.size() && a[i] != '.' )
        {
            x = ++dx > 9 ? 999999999u : x * 10u + (uint32_t)(a[i] - '0');
            i++;
        }
        while ( j < b.size() && b[j] != '.' )
        {
            y = ++dy > 9 ? 999999999u : y * 10u + (uint32_t)(b[j] - '0');
            j++;
        }
        if ( x != y )
            return x > y;
        if ( i < a.size() )
            i++;
        if ( j < b.size() )
            j++;
    }
    return false;
}

// The header line (with its '\n') for a body
inline std::string HeaderLine(Header h, const std::string &body)
{
    h.body = BodyDigest(body);
    char b[kMaxHeaderLine];
    snprintf(b, sizeof(b),
             "%s%d version=%s campaign=%d content=%08x rules=%08x mission=%08x progress=%08x level=%d difficulty=%d flags=%d ff=%d "
             "station=%d flying=%d tx=%.1f tz=%.1f time=%u date=%u body=%08x",
             kTag, h.format, h.version.c_str(), h.campaign, h.content, h.rules, h.mission, h.progress, h.level, h.difficulty, h.flags,
             h.ff, h.station, h.flying ? 1 : 0, h.tx, h.tz, h.time, h.date, h.body);
    const std::string line = b;
    snprintf(b, sizeof(b), " head=%08x\n", Fnv(line));
    return line + b;
}

inline std::string Compose(const Header &h, const std::string &body)
{
    return HeaderLine(h, body) + body;
}

// Does this file (its first bytes are enough) carry a co-op header? (A single-player save never starts with it.)
inline bool HasTag(const std::string &bytes)
{
    return bytes.compare(0, strlen(kTag), kTag) == 0;
}

namespace detail
{
inline bool Key(const std::string &line, size_t *at, const char *key, std::string *val)
{
    const size_t k = strlen(key);
    if ( line.compare(*at, k, key) != 0 || *at + k >= line.size() || line[*at + k] != '=' )
        return false;
    size_t from = *at + k + 1, end = line.find(' ', from);
    if ( end == std::string::npos )
        end = line.size();
    *val = line.substr(from, end - from);
    *at = end == line.size() ? end : end + 1;
    return !val->empty();
}
inline bool Dec(const std::string &v, long lo, long hi, long *out)
{
    if ( v.empty() || v.size() > 10 )
        return false;
    size_t i = 0;
    bool neg = false;
    if ( v[0] == '-' )
    {
        neg = true;
        i = 1;
        if ( v.size() == 1 )
            return false;
    }
    long long x = 0;
    for ( ; i < v.size(); i++ )
    {
        if ( v[i] < '0' || v[i] > '9' )
            return false;
        x = x * 10 + (v[i] - '0');
    }
    if ( neg )
        x = -x;
    if ( x < lo || x > hi )
        return false;
    *out = (long)x;
    return true;
}
inline bool DecU(const std::string &v, uint32_t *out)
{
    if ( v.empty() || v.size() > 10 )
        return false;
    unsigned long long x = 0;
    for ( char c : v )
    {
        if ( c < '0' || c > '9' )
            return false;
        x = x * 10 + (unsigned)(c - '0');
    }
    if ( x > 0xFFFFFFFFull )
        return false;
    *out = (uint32_t)x;
    return true;
}
inline bool Hex8(const std::string &v, uint32_t *out)
{
    if ( v.size() != 8 )
        return false;
    uint32_t x = 0;
    for ( char c : v )
    {
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if ( d < 0 )
            return false;
        x = x << 4 | (uint32_t)d;
    }
    *out = x;
    return true;
}
inline bool Coord(const std::string &v, float *out)
{
    // a place on the map: digits, an optional '-' and one decimal (as HeaderLine writes it), within +-1e7
    if ( v.size() < 3 || v.size() > 12 )
        return false;
    const size_t dot = v.find('.');
    if ( dot == std::string::npos || dot + 2 != v.size() || v.find('.', dot + 1) != std::string::npos )
        return false;
    long whole = 0, frac = 0;
    if ( !Dec(v.substr(0, dot), -10000000, 10000000, &whole) || !Dec(v.substr(dot + 1), 0, 9, &frac) )
        return false;
    const bool neg = v[0] == '-';
    *out = (float)whole + (neg ? -1.0f : 1.0f) * (float)frac / 10.0f;
    return true;
}
} // namespace detail

// The header line of `bytes`, every field checked, and the body's digest compared (PARSE_NO_TAG: not a co-op save;
// PARSE_BAD_*: a damaged one)
enum ParseResult { PARSE_OK = 0, PARSE_NO_TAG, PARSE_BAD_HEADER, PARSE_BAD_BODY, PARSE_NEWER_FORMAT };
inline int Parse(const std::string &bytes, Header *out)
{
    if ( !HasTag(bytes) )
        return PARSE_NO_TAG;
    const size_t nl = bytes.find('\n');
    if ( nl == std::string::npos || nl > kMaxHeaderLine )
        return PARSE_BAD_HEADER;
    std::string line = bytes.substr(0, nl);
    if ( !line.empty() && line.back() == '\r' )
        line.pop_back();   // (a save copied through Windows)
    Header h;
    size_t at = strlen(kTag);
    const size_t sp = line.find(' ', at);
    long n = 0;
    if ( sp == std::string::npos || !detail::Dec(line.substr(at, sp - at), 1, 1000, &n) )
        return PARSE_BAD_HEADER;
    h.format = (int)n;
    // the format first: a newer one's keys are not this reader's to judge; an older one (a test build's) is not read
    if ( h.format > kFormat )
        return PARSE_NEWER_FORMAT;
    if ( h.format < kFormat )
        return PARSE_BAD_HEADER;
    at = sp + 1;
    std::string v;
    uint32_t x = 0;
    if ( !detail::Key(line, &at, "version", &v) || !VersionOk(v) )
        return PARSE_BAD_HEADER;
    h.version = v;
    if ( !detail::Key(line, &at, "campaign", &v) || !detail::Dec(v, 0, 2, &n) )
        return PARSE_BAD_HEADER;
    h.campaign = (int)n;
    if ( !detail::Key(line, &at, "content", &v) || !detail::Hex8(v, &h.content) || !h.content )
        return PARSE_BAD_HEADER;
    if ( !detail::Key(line, &at, "rules", &v) || !detail::Hex8(v, &h.rules) || !h.rules )
        return PARSE_BAD_HEADER;
    if ( !detail::Key(line, &at, "mission", &v) || !detail::Hex8(v, &h.mission) )
        return PARSE_BAD_HEADER;
    if ( !detail::Key(line, &at, "progress", &v) || !detail::Hex8(v, &h.progress) )
        return PARSE_BAD_HEADER;
    if ( !detail::Key(line, &at, "level", &v) || !detail::Dec(v, 1, 255, &n) )
        return PARSE_BAD_HEADER;
    h.level = (int)n;
    if ( !detail::Key(line, &at, "difficulty", &v) || !detail::Dec(v, 0, 2, &n) )
        return PARSE_BAD_HEADER;
    h.difficulty = (int)n;
    if ( !detail::Key(line, &at, "flags", &v) || !detail::Dec(v, 0, 1, &n) )
        return PARSE_BAD_HEADER;
    h.flags = (int)n;
    if ( !detail::Key(line, &at, "ff", &v) || !detail::Dec(v, 0, 1, &n) )
        return PARSE_BAD_HEADER;
    h.ff = (int)n;
    if ( !detail::Key(line, &at, "station", &v) || !detail::Dec(v, 0, 1, &n) )
        return PARSE_BAD_HEADER;
    h.station = (int)n;
    if ( !detail::Key(line, &at, "flying", &v) || !detail::Dec(v, 0, 1, &n) )
        return PARSE_BAD_HEADER;
    h.flying = n == 1;
    if ( !detail::Key(line, &at, "tx", &v) || !detail::Coord(v, &h.tx) )
        return PARSE_BAD_HEADER;
    if ( !detail::Key(line, &at, "tz", &v) || !detail::Coord(v, &h.tz) )
        return PARSE_BAD_HEADER;
    if ( !detail::Key(line, &at, "time", &v) || !detail::DecU(v, &h.time) )
        return PARSE_BAD_HEADER;
    if ( !detail::Key(line, &at, "date", &v) || !detail::DecU(v, &h.date) )
        return PARSE_BAD_HEADER;
    if ( !detail::Key(line, &at, "body", &v) || !detail::Hex8(v, &x) )
        return PARSE_BAD_HEADER;
    h.body = x;
    const size_t headAt = at;
    if ( !detail::Key(line, &at, "head", &v) || !detail::Hex8(v, &h.head) || at != line.size() || headAt < 1 ||
         Fnv(line.data(), headAt - 1) != h.head )
        return PARSE_BAD_HEADER;
    if ( BodyDigest(bytes.data() + nl + 1, bytes.size() - nl - 1) != h.body )
        return PARSE_BAD_BODY;
    *out = h;
    return PARSE_OK;
}

// ---- the co-op records -------------------------------------------------------------------------------------------
struct Gun { uint32_t station = 0; int mount = 0; uint32_t id = 0; int32_t energy = 0; };
struct Target { uint32_t unit = 0; int primType = 0; uint32_t prim = 0; int secType = 0; uint32_t sec = 0; };
struct Build { int x = 0, y = 0, building = 0, owner = 0; int32_t time = 0, total = 0; };
struct Sector { int index = 0, purpose = 0, purposeIndex = 0; };
struct Tech { int x = 0, y = 0, upgrade = 0, owner = 0; };
struct Stats { int owner = 0; int32_t v[7] = {0, 0, 0, 0, 0, 0, 0}; };
struct Layout { int index = 0, model = 0, building = 0; int health[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0}; };
struct Records
{
    std::vector<Gun> guns;
    std::vector<Target> targets;
    std::vector<Build> builds;
    std::vector<Sector> sectors;
    std::vector<int32_t> power;
    std::vector<Tech> tech;
    std::vector<Stats> stats;
    std::vector<Layout> layouts;
};
constexpr size_t kMaxRecords = 65536;   // of each kind (a 256 x 256 map's sectors at most)
constexpr const char *kRecTag = "; coop ";

inline std::string EncodeRecords(const Records &r)
{
    std::string o;
    char b[160];
    for ( const Gun &g : r.guns )
    {
        snprintf(b, sizeof(b), "%sgun %08x %d %08x %d\n", kRecTag, g.station, g.mount, g.id, g.energy);
        o += b;
    }
    for ( const Target &t : r.targets )
    {
        snprintf(b, sizeof(b), "%starget %08x %d %08x %d %08x\n", kRecTag, t.unit, t.primType, t.prim, t.secType, t.sec);
        o += b;
    }
    for ( const Build &c : r.builds )
    {
        snprintf(b, sizeof(b), "%sbuild %d %d %d %d %d %d\n", kRecTag, c.x, c.y, c.building, c.owner, c.time, c.total);
        o += b;
    }
    for ( const Sector &c : r.sectors )
    {
        snprintf(b, sizeof(b), "%ssector %d %d %d\n", kRecTag, c.index, c.purpose, c.purposeIndex);
        o += b;
    }
    o += std::string(kRecTag) + "power " + std::to_string(r.power.size());
    for ( int32_t v : r.power )
        o += " " + std::to_string(v);
    o += "\n";
    for ( const Tech &t : r.tech )
    {
        snprintf(b, sizeof(b), "%stech %d %d %d %d\n", kRecTag, t.x, t.y, t.upgrade, t.owner);
        o += b;
    }
    for ( const Stats &t : r.stats )
    {
        snprintf(b, sizeof(b), "%sstats %d %d %d %d %d %d %d %d\n", kRecTag, t.owner, t.v[0], t.v[1], t.v[2], t.v[3], t.v[4], t.v[5], t.v[6]);
        o += b;
    }
    for ( const Layout &l : r.layouts )
    {
        snprintf(b, sizeof(b), "%slayout %d %d %d %d %d %d %d %d %d %d %d %d\n", kRecTag, l.index, l.model, l.building, l.health[0],
                 l.health[1], l.health[2], l.health[3], l.health[4], l.health[5], l.health[6], l.health[7], l.health[8]);
        o += b;
    }
    return o + kRecTag + "end\n";
}

namespace detail
{
// the space-separated words of a record line after "; coop "
inline std::vector<std::string> Words(const std::string &line)
{
    std::vector<std::string> w;
    size_t at = strlen(kRecTag);
    while ( at <= line.size() )
    {
        const size_t sp = line.find(' ', at);
        const std::string t = line.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
        if ( t.empty() )
            return std::vector<std::string>();   // two spaces, or a space at the end: not a record
        w.push_back(t);
        if ( sp == std::string::npos )
            break;
        at = sp + 1;
    }
    return w;
}
}

// The co-op records of a save (its bytes, header line included), every line checked; false: missing, out of order, a
// field out of range or anything unknown before "; coop end" (a damaged save)
inline bool ParseRecords(const std::string &bytes, Records *out)
{
    Records r;
    size_t at = bytes.find('\n');
    if ( at == std::string::npos )
        return false;
    at++;
    int stage = 0;   // the kinds in their order: gun 0, target 1, build 2, sector 3, power 4, tech 5, stats 6, layout 7
    bool power = false;
    while ( true )
    {
        const size_t nl = bytes.find('\n', at);
        if ( nl == std::string::npos )
            return false;
        std::string line = bytes.substr(at, nl - at);
        at = nl + 1;
        if ( !line.empty() && line.back() == '\r' )
            line.pop_back();
        if ( line.compare(0, strlen(kRecTag), kRecTag) != 0 )
            return false;
        const std::vector<std::string> w = detail::Words(line);
        if ( w.empty() )
            return false;
        long n = 0;
        auto num = [&](const std::string &v, long lo, long hi, long *o) { return detail::Dec(v, lo, hi, o); };
        if ( w[0] == "end" && w.size() == 1 )
            break;
        int kind = w[0] == "gun" ? 0 : w[0] == "target" ? 1 : w[0] == "build" ? 2 : w[0] == "sector" ? 3 : w[0] == "power" ? 4
                 : w[0] == "tech" ? 5 : w[0] == "stats" ? 6 : w[0] == "layout" ? 7 : -1;
        if ( kind < stage || kind < 0 || (kind == 4 && power) )
            return false;
        stage = kind;
        if ( kind == 0 )
        {
            Gun g;
            long m = 0, e = 0;
            if ( w.size() != 5 || !detail::Hex8(w[1], &g.station) || !num(w[2], 0, 63, &m) || !detail::Hex8(w[3], &g.id) ||
                 !num(w[4], -100000000, 100000000, &e) || !g.station || !g.id || r.guns.size() >= kMaxRecords )
                return false;
            g.mount = (int)m;
            g.energy = (int32_t)e;
            r.guns.push_back(g);
        }
        else if ( kind == 1 )
        {
            Target t;
            long a = 0, b = 0;
            if ( w.size() != 6 || !detail::Hex8(w[1], &t.unit) || !num(w[2], 0, 6, &a) || !detail::Hex8(w[3], &t.prim) ||
                 !num(w[4], 0, 6, &b) || !detail::Hex8(w[5], &t.sec) || !t.unit || r.targets.size() >= kMaxRecords )
                return false;
            t.primType = (int)a;
            t.secType = (int)b;
            r.targets.push_back(t);
        }
        else if ( kind == 2 )
        {
            Build c;
            long x = 0, y = 0, bd = 0, o = 0, tm = 0, tt = 0;
            if ( w.size() != 7 || !num(w[1], 0, 255, &x) || !num(w[2], 0, 255, &y) || !num(w[3], 0, 255, &bd) || !num(w[4], 0, 7, &o) ||
                 !num(w[5], 0, 3600000, &tt) || !num(w[6], 0, 3600000, &tm) || tt > tm + 600000 || r.builds.size() >= kMaxRecords )
                return false;
            c.x = (int)x; c.y = (int)y; c.building = (int)bd; c.owner = (int)o; c.time = (int32_t)tt; c.total = (int32_t)tm;
            r.builds.push_back(c);
        }
        else if ( kind == 3 )
        {
            Sector c;
            long i = 0, pu = 0, pi = 0;
            if ( w.size() != 4 || !num(w[1], 0, 65535, &i) || !num(w[2], 0, 8, &pu) || !num(w[3], -1, 65535, &pi) ||
                 r.sectors.size() >= kMaxRecords )
                return false;
            c.index = (int)i; c.purpose = (int)pu; c.purposeIndex = (int)pi;
            r.sectors.push_back(c);
        }
        else if ( kind == 4 )
        {
            if ( w.size() < 2 || !num(w[1], 0, (long)kMaxRecords, &n) || w.size() != 2 + (size_t)n )
                return false;
            for ( size_t i = 2; i < w.size(); i++ )
            {
                long v = 0;
                if ( !num(w[i], 0, 1000000, &v) )
                    return false;
                r.power.push_back((int32_t)v);
            }
            power = true;
        }
        else if ( kind == 6 )
        {
            Stats t;
            long o = 0;
            if ( w.size() != 9 || !num(w[1], 0, 7, &o) || r.stats.size() >= 8 )
                return false;
            for ( const Stats &x : r.stats )
                if ( x.owner == (int)o )
                    return false;
            t.owner = (int)o;
            for ( int k = 0; k < 7; k++ )
            {
                long v = 0;
                if ( !num(w[2 + k], -2000000000L, 2000000000L, &v) )
                    return false;
                t.v[k] = (int32_t)v;
            }
            r.stats.push_back(t);
        }
        else if ( kind == 7 )
        {
            Layout l;
            long i = 0, m = 0, bd = 0;
            if ( w.size() != 13 || !num(w[1], 0, 65535, &i) || !num(w[2], 0, 255, &m) || !num(w[3], 0, 255, &bd) ||
                 r.layouts.size() >= kMaxRecords )
                return false;
            l.index = (int)i; l.model = (int)m; l.building = (int)bd;
            for ( int k = 0; k < 9; k++ )
            {
                long v = 0;
                if ( !num(w[4 + k], 0, 255, &v) )
                    return false;
                l.health[k] = (int)v;
            }
            r.layouts.push_back(l);
        }
        else
        {
            Tech t;
            long x = 0, y = 0, u = 0, o = 0;
            if ( w.size() != 5 || !num(w[1], 0, 255, &x) || !num(w[2], 0, 255, &y) || !num(w[3], 0, 65535, &u) || !num(w[4], 0, 7, &o) ||
                 r.tech.size() >= kMaxRecords )
                return false;
            t.x = (int)x; t.y = (int)y; t.upgrade = (int)u; t.owner = (int)o;
            r.tech.push_back(t);
        }
    }
    if ( !power )
        return false;
    *out = r;
    return true;
}

// ---- where a save may be loaded ---------------------------------------------------------------------------------
enum Verdict
{
    V_OK = 0,
    V_SINGLE_IN_COOP,    // a single-player save offered in a co-op session
    V_COOP_IN_SINGLE,    // a co-op save loaded in single player
    V_DAMAGED,           // the co-op header or the body does not check out (or the file cannot be read)
    V_NEWER,             // written by a newer version of the game (or a newer co-op save format)
    V_OTHER_CAMPAIGN,    // another campaign than the host's current one
    V_OTHER_CONTENT,     // the campaign's data is not the same (another edition, a changed file)
    V_OTHER_RULES,       // the campaign's rules digest is not the same
    V_PROGRESS,          // the host's campaign has moved on since the mission was started (a mission won since)
    V_NOT_HOST,          // only the host of a co-op session loads a co-op save
    V_OTHER_MISSION,     // the mission's own data is not the same as when it was saved (its level, what it reads)
    V_COUNT
};
inline const char *VerdictName(int v)
{
    static const char *n[] = {"ok", "a single-player save in co-op", "a co-op save in single player", "damaged", "a newer version's",
                              "another campaign's", "other campaign data", "other rules", "the campaign has moved on", "not the host",
                              "other mission data"};
    return v >= 0 && v < V_COUNT ? n[v] : "?";
}

// What the host's game is now (the facts a co-op save is checked against)
struct Here
{
    std::string version;   // this game's version
    int campaign = 0;
    uint32_t content = 0, rules = 0, progress = 0;
    uint32_t mission = 0;  // the mission's data check now (0: not known: refused)
};

// A co-op save offered to the host of a co-op session (`parse`: Parse's result for its bytes)
inline int CheckForCoop(bool host, int parse, const Header &h, const Here &here)
{
    if ( !host )
        return V_NOT_HOST;
    if ( parse == PARSE_NO_TAG )
        return V_SINGLE_IN_COOP;
    if ( parse == PARSE_NEWER_FORMAT )
        return V_NEWER;
    if ( parse != PARSE_OK )
        return V_DAMAGED;
    if ( h.format > kFormat || VersionNewer(h.version, here.version) )
        return V_NEWER;
    if ( h.campaign != here.campaign )
        return V_OTHER_CAMPAIGN;
    if ( h.content != here.content )
        return V_OTHER_CONTENT;
    if ( h.rules != here.rules )
        return V_OTHER_RULES;
    if ( !here.mission || h.mission != here.mission )
        return V_OTHER_MISSION;
    if ( h.progress != here.progress )
        return V_PROGRESS;
    return V_OK;
}

// A save the single-player game is about to load (its first bytes): a co-op save is refused, also one whose marker was
// edited or cut: a first line that is a comment naming a co-op save in any spelling ("co-op", "coop"), or any co-op record
inline int CheckForSingle(const std::string &head)
{
    if ( HasTag(head) )
        return V_COOP_IN_SINGLE;
    std::string first = head.substr(0, head.find('\n'));
    for ( char &c : first )
        c = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    const size_t semi = first.find_first_not_of(" \t");
    if ( semi != std::string::npos && first[semi] == ';' &&
         (first.find("co-op") != std::string::npos || first.find("coop") != std::string::npos) )
        return V_COOP_IN_SINGLE;
    if ( head.find("\n; coop ") != std::string::npos )
        return V_COOP_IN_SINGLE;
    return V_OK;
}

// ---- the host's list in the lobby -----------------------------------------------------------------------------------
struct Entry
{
    int level = 0;       // the mission (0: the single-player save 0.sgm)
    uint32_t date = 0;   // when it was saved (0: not known)
    int verdict = V_OK;
};

// Newest first; the single-player save (shown so the host sees why it cannot be used) last
inline void Sort(std::vector<Entry> *v)
{
    for ( size_t i = 1; i < v->size(); i++ )
        for ( size_t j = i; j > 0; j-- )
        {
            const Entry &a = (*v)[j - 1], &b = (*v)[j];
            const bool swap = (a.level == 0 && b.level != 0) || (a.level != 0 && b.level != 0 && (b.date > a.date ||
                              (b.date == a.date && b.level < a.level)));
            if ( !swap )
                break;
            std::swap((*v)[j - 1], (*v)[j]);
        }
}

// ---- the offer in the host's manifest (src/coop_manifest.h: the save everybody is about to resume) -------------------
// id: nonzero, the save's identity (its header's body digest mixed with its level and date: a newer save of the same
// mission is another offer); level and date as in its header
struct Offer
{
    uint32_t id = 0;
    uint32_t date = 0;
    uint16_t level = 0;
    bool operator==(const Offer &o) const { return id == o.id && date == o.date && level == o.level; }
    bool operator!=(const Offer &o) const { return !(*this == o); }
};
// (the header's own digest covers every field and the body's digest: the offer names exactly these bytes)
inline uint32_t OfferId(const Header &h)
{
    uint32_t x = h.head ^ (h.body * 2654435761u);
    return x ? x : 1;
}
// an offer is none (all zero) or a whole one (nonzero id, a level)
inline bool OfferValid(const Offer &o)
{
    return (o.id == 0 && o.level == 0 && o.date == 0) || (o.id != 0 && o.level >= 1 && o.level <= 255);
}

// ---- what the host's GO with a saved game starts ---------------------------------------------------------------------
// Every seat present in the lobby must be READY on the manifest that carries this offer (as for any start); the host
// may be alone. The game is never started for a set that changed since the save was chosen (the manifest id changes).
inline bool ResumeMayStart(uint32_t offerId, uint32_t manifestOffer, int guests, int readyGuests)
{
    return offerId != 0 && manifestOffer == offerId && guests >= 0 && readyGuests == guests;
}

} // namespace CoopSave

#endif
