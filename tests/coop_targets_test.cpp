// The shared squads' targets and routes on a guest (src/coop_targets.h): the record and page codec, the checks, the
// host's table of changes, the guest's cache with lost, repeated, late and reordered pages, keyframes and ageing. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_targets_test.cpp -o coop_targets_test
#include "coop_targets.h"
#include "route_queue.h"

#include <cstdio>
#include <cstring>
#include <vector>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

using namespace CoopTargets;

static Bounds Map()
{
    Bounds b;
    b.cells = 64 * 64;
    b.width = 64;
    b.maxX = 64 * 1200.0f;
    b.maxZ = 64 * 1200.0f;
    return b;
}

static Rec Unit(uint32_t unit, uint32_t target)
{
    Rec r;
    r.unit = unit;
    r.pk = K_UNIT;
    r.pid = target;
    return r;
}

static Rec Route(uint32_t unit, int n, bool loop, int current)
{
    Rec r;
    r.unit = unit;
    r.pk = K_CELL;
    r.pid = 3 * 64 + 5;
    r.px = 5 * 1200 + 600;
    r.pz = -(3 * 1200 + 600);
    r.rcount = (uint8_t)n;
    r.rflags = (uint8_t)(n ? (R_ROUTE | (loop ? R_LOOP : 0)) : 0);
    r.current = (int16_t)(n ? current : -1);
    for ( int i = 0; i < n; i++ )
    {
        r.pts[i][0] = 1200.0f + 100 * i;
        r.pts[i][1] = -1200.0f - 50 * i;
    }
    return r;
}

// one page of these records, as bytes
static std::vector<uint8_t> Page(PageHead h, std::vector<Rec> recs)
{
    std::vector<uint8_t> b(kMaxPayload);
    size_t taken = 0;
    const size_t n = EncodePage(h, recs.data(), recs.size(), b.data(), &taken);
    b.resize(n);
    return b;
}

static Verdict Feed(Mirror &m, const std::vector<uint8_t> &b, uint32_t now = 100)
{
    PageHead h;
    std::vector<Rec> recs;
    const Verdict v = DecodePage(b.data(), b.size(), Map(), &h, &recs);
    if ( v != V_OK )
        return v;
    return m.Take(h, recs, now);
}

static PageHead Delta(uint32_t serial)
{
    PageHead h;
    h.station = 0x500;
    h.serial = serial;
    return h;
}
static PageHead Key(uint32_t key, uint32_t serial, uint16_t index, uint16_t count)
{
    PageHead h;
    h.station = 0x500;
    h.keyframe = key;
    h.serial = serial;
    h.index = index;
    h.count = count;
    h.flags = PG_KEYFRAME;
    return h;
}

static void Codec()
{
    Rec r = Route(0x101, 32, true, 31);
    r.serial = 7;
    r.sk = K_UNIT;
    r.sid = 0x900;
    r.rflags |= R_ATTACK | R_PRIM | R_SEC;
    uint8_t b[kRecHead + 8 * kMaxPoints];
    Check(EncodeRec(r, b) == kRecHead + 8 * 32, "a full route is 296 bytes");
    Rec d;
    size_t used = 0;
    Check(DecodeRec(b, sizeof(b), &d, &used) && used == sizeof(b), "a record reads back");
    Check(d.SameContent(r) && d.serial == 7 && d.sid == 0x900 && d.pts[31][0] == r.pts[31][0], "every field round-trips");
    Check(ValidRec(d, Map()), "a full looped route is valid");
    // truncated anywhere: refused
    bool cut = true;
    for ( size_t n = 0; n < sizeof(b); n++ )
        cut = cut && !DecodeRec(b, n, &d, &used);
    Check(cut, "every truncation of a record is refused");
    b[14] = 1;
    Check(!DecodeRec(b, sizeof(b), &d, &used), "a reserved byte is refused");
    b[14] = 0;
    b[11] = 33;
    Check(!DecodeRec(b, sizeof(b) + 8, &d, &used), "33 route points are refused before reading them");

    // a page of several records round-trips and is exactly as long as its records
    std::vector<Rec> recs = {Unit(1, 9), Route(2, 3, false, 1), Route(3, 0, false, -1)};
    for ( Rec &x : recs )
        x.serial = 4;
    std::vector<uint8_t> p = Page(Delta(5), recs);
    Check(p.size() == kPageHead + 40 + 64 + 40, "page length = head + records");
    PageHead h;
    std::vector<Rec> out;
    Check(DecodePage(p.data(), p.size(), Map(), &h, &out) == V_OK && out.size() == 3 && out[1].rcount == 3, "a page reads back");
    bool all = true;
    for ( size_t n = 0; n < p.size(); n++ )
        all = all && DecodePage(p.data(), n, Map(), &h, &out) == V_MALFORMED;
    Check(all, "every truncation of a page is refused");
    std::vector<uint8_t> extra = p;
    extra.push_back(0);
    Check(DecodePage(extra.data(), extra.size(), Map(), &h, &out) == V_MALFORMED, "one byte more is refused");
    // the same unit twice in a page
    std::vector<Rec> twice = {Unit(1, 9), Unit(1, 8)};
    for ( Rec &x : twice )
        x.serial = 4;
    std::vector<uint8_t> t = Page(Delta(5), twice);
    Check(DecodePage(t.data(), t.size(), Map(), &h, &out) == V_MALFORMED, "a unit twice in a page is refused");
    // a record newer than its page
    std::vector<Rec> ahead = {Unit(1, 9)};
    ahead[0].serial = 6;
    std::vector<uint8_t> a = Page(Delta(5), ahead);
    Check(DecodePage(a.data(), a.size(), Map(), &h, &out) == V_MALFORMED, "a record newer than its page is refused");
    // head rules
    std::vector<uint8_t> k = Page(Key(1, 5, 0, 1), {});
    Check(DecodePage(k.data(), k.size(), Map(), &h, &out) == V_OK && h.Keyframe() && out.empty(), "an empty keyframe clears all");
    std::vector<uint8_t> bad = Page(Key(0, 5, 0, 1), {});
    Check(DecodePage(bad.data(), bad.size(), Map(), &h, &out) == V_MALFORMED, "keyframe number 0 is refused");
    PageHead d2 = Delta(5);
    d2.count = 2;
    bad = Page(d2, {});
    Check(DecodePage(bad.data(), bad.size(), Map(), &h, &out) == V_MALFORMED, "a delta of two pages is refused");
    bad = Page(Key(3, 5, 2, 2), {});
    Check(DecodePage(bad.data(), bad.size(), Map(), &h, &out) == V_MALFORMED, "a page index past the count is refused");
    bad = Page(Key(3, 5, 0, kMaxPages + 1), {});
    Check(DecodePage(bad.data(), bad.size(), Map(), &h, &out) == V_MALFORMED, "more than 256 pages are refused");
    PageHead f = Delta(5);
    f.flags = 2;
    bad = Page(f, {});
    Check(DecodePage(bad.data(), bad.size(), Map(), &h, &out) == V_MALFORMED, "an unknown flag is refused");
    bad = Page(Delta(0), {});
    Check(DecodePage(bad.data(), bad.size(), Map(), &h, &out) == V_MALFORMED, "serial 0 is refused");
    PageHead s0 = Delta(5);
    s0.station = 0;
    bad = Page(s0, {});
    Check(DecodePage(bad.data(), bad.size(), Map(), &h, &out) == V_MALFORMED, "station 0 is refused");

    // a full page: as many records as fit, the rest on the next
    std::vector<Rec> many;
    for ( int i = 0; i < 100; i++ )
    {
        many.push_back(Route(100 + i, 32, false, 0));
        many.back().serial = 1;
    }
    std::vector<uint8_t> big(kMaxPayload);
    size_t taken = 0;
    const size_t n = EncodePage(Key(1, 1, 0, 1), many.data(), many.size(), big.data(), &taken);
    Check(taken == 3 && n == kPageHead + 3 * 296 && n <= kMaxPayload, "three full routes fill a page");
    Check(PagesFor(many.data(), many.size()) == 34, "100 full routes need 34 pages");
    Check(PagesFor(many.data(), 0) == 1, "no records: one (empty) page");
}

static void Rules()
{
    const Bounds b = Map();
    Rec r = Route(1, 3, false, 1);
    r.serial = 1;
    Check(ValidRec(r, b), "a route");
    Rec x = r;
    x.current = 3;
    Check(ValidRec(x, b), "the point followed may be the route's end");
    x.current = 4;
    Check(!ValidRec(x, b), "the point followed past the end is refused");
    x.current = -1;
    Check(!ValidRec(x, b), "a route without a point followed is refused");
    x = r;
    x.rflags = R_LOOP;
    Check(!ValidRec(x, b), "a loop without the route bit is refused");
    x.rflags = 32 | R_ROUTE;
    Check(!ValidRec(x, b), "an unknown route flag is refused");
    x = Route(1, 0, false, -1);
    x.serial = 1;
    Check(ValidRec(x, b), "no route");
    x.rflags = R_ROUTE;
    Check(!ValidRec(x, b), "route flags without points are refused");
    x.rflags = 0;
    x.current = 0;
    Check(!ValidRec(x, b), "a point followed without points is refused");
    x = r;
    x.pts[2][0] = NAN;
    Check(!ValidRec(x, b), "a route point that is not a number is refused");
    x = r;
    x.pts[0][1] = 1e9f;
    Check(!ValidRec(x, b), "a route point off the map is refused");
    x = r;
    x.pk = 3;
    Check(!ValidRec(x, b), "an unknown target kind is refused");
    x = r;
    x.pid = b.cells;
    Check(!ValidRec(x, b), "a sector off the map is refused");
    x = r;
    x.pk = K_NONE;
    Check(!ValidRec(x, b), "no target with a sector id is refused");
    x.pid = 0;
    x.px = x.pz = 0;
    Check(ValidRec(x, b), "no target, a route");
    x = Unit(1, 0);
    x.serial = 1;
    Check(!ValidRec(x, b), "a unit target without an id is refused");
    x = Unit(1, 9);
    x.serial = 1;
    x.px = 1000;
    Check(!ValidRec(x, b), "a unit target with a position is refused (no position travels)");
    x = r;
    x.px += 1200;   // the next sector east of the one named
    Check(!ValidRec(x, b), "a sector id that is not the sector of its point is refused");
    x = Unit(1, 0);
    x.pk = K_NONE;
    x.serial = 1;
    x.rflags = R_PRIM | R_SEC | R_ATTACK;
    Check(ValidRec(x, b) && !x.Empty(), "activity bits alone (a formation follower) are a record, not a clear");
    x.rflags = R_PRIM | R_LOOP;
    Check(!ValidRec(x, b), "a loop bit without points is refused");
    x.rflags = 32;
    Check(!ValidRec(x, b), "an unknown flag bit is refused");
    x = Unit(0, 9);
    x.serial = 1;
    Check(!ValidRec(x, b), "unit 0 is refused");
}

static void Table()
{
    HostTable t;
    std::vector<Rec> fresh = {Unit(1, 9), Route(2, 2, true, 0)}, dirty;
    Check(t.Update(&fresh, &dirty) == 2 && dirty[0].serial == 1 && dirty[1].serial == 2, "the first table: everything new");
    // the same again: nothing
    fresh = {Unit(1, 9), Route(2, 2, true, 0)};
    Check(t.Update(&fresh, &dirty) == 0 && t.cur[0].serial == 1, "the same table is no change");
    // unit 2's route moves on, unit 1 is gone, unit 3 new
    fresh = {Route(2, 2, true, 1), Unit(3, 9)};
    Check(t.Update(&fresh, &dirty) == 3, "one changed, one gone, one new");
    Check(dirty[0].unit == 1 && dirty[0].Empty() && dirty[0].serial == 3, "a unit gone is sent empty");
    Check(dirty[1].unit == 2 && dirty[1].current == 1 && dirty[2].unit == 3 && t.serial == 5, "serials in unit order");
    // a target changed from a unit to another unit
    fresh = {Route(2, 2, true, 1), Unit(3, 8)};
    Check(t.Update(&fresh, &dirty) == 1 && dirty[0].pid == 8, "another unit as target is a change");
}

static void Deltas()
{
    Mirror m;
    std::vector<Rec> a = {Unit(1, 9)};
    a[0].serial = 3;
    Check(Feed(m, Page(Delta(3), a)) == V_OK && m.Find(1) && m.Find(1)->pid == 9, "a delta shows a target");
    // the same page again (repeated): nothing changes
    const uint32_t rev = m.revision;
    Check(Feed(m, Page(Delta(3), a)) == V_OK && m.revision == rev && m.stale == 1, "a repeated delta changes nothing");
    // a newer one, then the older one late
    std::vector<Rec> b = {Unit(1, 7)};
    b[0].serial = 5;
    Feed(m, Page(Delta(5), b));
    Check(m.Find(1)->pid == 7, "a newer delta replaces");
    Feed(m, Page(Delta(4), {[] { Rec r = Unit(1, 6); r.serial = 4; return r; }()}));
    Check(m.Find(1)->pid == 7, "an older delta arriving late never undoes a newer one");
    // cleared (the target died: the host sends the unit empty)
    Rec gone;
    gone.unit = 1;
    gone.serial = 6;
    Feed(m, Page(Delta(6), {gone}));
    Check(m.Find(1) && m.Find(1)->Empty() && m.Shown() == 0, "an empty record clears the unit");
    Feed(m, Page(Delta(5), b));
    Check(m.Find(1)->Empty(), "the older target does not come back after the clear");
    // wrapping serials
    Mirror w;
    std::vector<Rec> x = {Unit(2, 9)};
    x[0].serial = 0xFFFFFFFEu;
    Feed(w, Page(Delta(0xFFFFFFFEu), x));
    x[0].serial = 1;
    x[0].pid = 5;
    Feed(w, Page(Delta(1), x));
    Check(w.Find(2)->pid == 5, "serials wrap past 0");
}

static void Keyframes()
{
    Mirror m;
    std::vector<Rec> one = {Unit(1, 9), Route(2, 3, true, 0)}, two = {Unit(3, 9)};
    for ( Rec &r : one )
        r.serial = 2;
    two[0].serial = 3;
    // two pages: nothing shown until both are in; the second page twice
    Check(Feed(m, Page(Key(1, 3, 1, 2), two)) == V_OK && m.entries.empty(), "half a keyframe shows nothing");
    Check(Feed(m, Page(Key(1, 3, 1, 2), two)) == V_REPEAT, "a page twice is a repeat");
    Check(Feed(m, Page(Key(1, 3, 0, 2), one)) == V_OK && m.Shown() == 3 && m.shownKeyframe == 1 && m.base == 3, "the whole keyframe at once");
    Check(m.Find(2)->rcount == 3 && (m.Find(2)->rflags & R_LOOP), "a looped route from a keyframe");
    // an older keyframe late: refused
    Check(Feed(m, Page(Key(1, 3, 0, 1), {})) == V_OLD, "the same keyframe again is old");
    // a lost delta (unit 1 cleared at 4, unit 2's route moved on at 5): the next keyframe repairs both
    std::vector<Rec> k2 = {Route(2, 3, true, 2), Unit(3, 9)};
    k2[0].serial = 5;
    k2[1].serial = 3;
    Check(Feed(m, Page(Key(2, 5, 0, 1), k2)) == V_OK, "keyframe 2");
    Check(!m.Find(1) && m.Find(2)->current == 2 && m.Shown() == 2, "a lost clear and a lost change are repaired by the keyframe");
    // a delta newer than a keyframe being gathered stays when it is committed
    std::vector<Rec> d = {Unit(4, 9)};
    d[0].serial = 8;
    Feed(m, Page(Key(3, 7, 0, 2), {}));
    Feed(m, Page(Delta(8), d));
    Feed(m, Page(Key(3, 7, 1, 2), {}));
    Check(m.Find(4) && m.Find(4)->pid == 9 && m.Shown() == 1, "a delta newer than the keyframe stays; everything older not listed goes");
    // an older delta than the keyframe shown, for a unit the keyframe did not list: dropped
    std::vector<Rec> old = {Unit(5, 9)};
    old[0].serial = 6;
    Feed(m, Page(Delta(6), old));
    Check(!m.Find(5), "a delta older than the keyframe shown cannot add a unit");
    // a newer keyframe interrupts one being gathered; the late pages of the old one are refused
    Feed(m, Page(Key(5, 9, 0, 2), {}));
    Feed(m, Page(Key(6, 9, 0, 1), {}));
    Check(m.shownKeyframe == 6 && m.Shown() == 0, "the newer keyframe is taken");
    Check(Feed(m, Page(Key(5, 9, 1, 2), {})) == V_OLD, "the rest of the interrupted one is old");
    // a page whose count disagrees with the keyframe being gathered
    Feed(m, Page(Key(7, 10, 0, 3), {}));
    Check(Feed(m, Page(Key(7, 10, 1, 2), {})) == V_MALFORMED, "a page count that changes within a keyframe is refused");
    // one unit on two pages of a keyframe: the keyframe is not used
    Mirror d2;
    std::vector<Rec> u = {Unit(1, 9)};
    u[0].serial = 1;
    Feed(d2, Page(Key(1, 1, 0, 2), u));
    Check(Feed(d2, Page(Key(1, 1, 1, 2), u)) == V_MALFORMED, "a unit on two pages of a keyframe is refused at that page");
    Check(d2.shownKeyframe == 0 && d2.entries.empty(), "nothing of it is shown");
}

static void Ageing()
{
    Mirror m;
    std::vector<Rec> a = {Unit(1, 9)};
    a[0].serial = 1;
    Feed(m, Page(Delta(1), a), 1000);
    Check(!m.Expire(1000 + kExpireMs, kExpireMs) && m.Shown() == 1, "never hidden while no ask went unanswered");
    Check(m.WantAsk(1000 + kAskAfterMs) && !m.WantAsk(1000 + kAskAfterMs - 1), "no whole keyframe for 3 s: ask");
    m.NoteAsk(1000 + kAskAfterMs);
    Check(!m.WantAsk(1000 + kAskAfterMs + kAskRetryMs - 1) && m.WantAsk(1000 + kAskAfterMs + kAskRetryMs), "asked again every 1 s");
    Check(!m.Expire(1000 + kExpireMs - 1, kExpireMs) && m.Shown() == 1, "kept before 6 s");
    Check(m.Expire(1000 + kExpireMs, kExpireMs) && m.Shown() == 0 && m.station == 0x500, "6 s, and the ask unanswered for 3 s: nothing shown");
    // after expiry any keyframe is taken again
    Check(Feed(m, Page(Key(1, 1, 0, 1), a), 9000) == V_OK && m.Shown() == 1, "the next keyframe shows again");
    // another station (a new mission's): everything before goes
    PageHead h = Delta(2);
    h.station = 0x600;
    std::vector<Rec> b = {Unit(2, 9)};
    b[0].serial = 2;
    Feed(m, Page(h, b), 9100);
    Check(m.station == 0x600 && !m.Find(1) && m.Find(2), "another station clears the cache");
    // seeded from a joiner's mission state: the host's first record replaces it, its first keyframe clears the rest
    Mirror s;
    std::vector<Rec> seed = {Route(7, 2, false, 0), Unit(8, 9), Rec()};
    seed[2].unit = 9;   // empty: not kept
    s.Seed(0x500, seed, 0, 9000);
    Check(s.Shown() == 2 && !s.Find(9), "seeded with what the mission state had");
    std::vector<Rec> c = {Unit(8, 3)};
    c[0].serial = 1;
    Feed(s, Page(Delta(1), c));
    Check(s.Find(8)->pid == 3, "the host's first record replaces a seeded one");
    Feed(s, Page(Key(1, 1, 0, 1), c));
    Check(!s.Find(7) && s.Shown() == 1, "the host's first keyframe drops what it does not list");
}

static void Digests()
{
    std::vector<Rec> a = {Unit(1, 9), Route(2, 3, true, 1)}, b = a;
    b[0].serial = 9;
    Check(Digest(a) == Digest(b), "the digest ignores serials");
    b[1].current = 2;
    Check(Digest(a) != Digest(b), "the digest sees the point followed");
    std::vector<Rec> c = a;
    Rec e;
    e.unit = 5;
    c.push_back(e);
    size_t n = 0;
    Check(Digest(a) == Digest(c, &n) && n == 2, "empty records do not count");
}

// expiry hides what is shown but keeps the order of the host's states: a late or repeated page from before can
// never bring back a route the host replaced or cleared
static void ExpiryKeepsOrder()
{
    Mirror m;
    std::vector<Rec> k = {Route(1, 3, true, 0)};
    k[0].serial = 5;
    Feed(m, Page(Key(1, 5, 0, 1), k), 1000);
    std::vector<Rec> clr(1);
    clr[0].unit = 1;
    clr[0].serial = 6;
    Feed(m, Page(Delta(6), clr), 1500);
    Check(!m.Shown(1), "the route is cleared");
    m.NoteAsk(1000 + kAskAfterMs);
    Check(m.Expire(1000 + kExpireMs, kExpireMs) && m.hidden && m.Shown() == 0, "no keyframe for 6 s, the ask unanswered: hidden");
    Check(m.base == 5 && m.shownKeyframe == 1 && m.Find(1) && m.Find(1)->serial == 6, "the serials and the keyframe number stay");
    // the old route, late (its delta) and repeated (its keyframe): nothing comes back
    std::vector<Rec> old = {Route(1, 3, true, 0)};
    old[0].serial = 4;
    Feed(m, Page(Delta(5), old), 7100);
    Check(Feed(m, Page(Key(1, 5, 0, 1), k), 7200) == V_OLD, "the repeated old keyframe is refused");
    Check(m.Find(1)->Empty() && m.Find(1)->serial == 6, "the late old route does not come back");
    // the next keyframe, same content as before the expiry: shown again
    std::vector<Rec> none;
    Check(Feed(m, Page(Key(2, 6, 0, 1), none), 7300) == V_OK && !m.hidden, "the next keyframe shows again");
    Feed(m, Page(Delta(5), old), 7400);
    Check(!m.Shown(1), "still no old route after it");
    // a keyframe newer by number but older by serial than the one shown: refused
    Check(Feed(m, Page(Key(3, 4, 0, 1), old), 7500) == V_OLD, "a keyframe behind the shown serial is refused");
    // a stall of the frame service (a load): the clock starts again
    Mirror p;
    Feed(p, Page(Key(1, 5, 0, 1), k), 1000);
    p.Reanchor(20000);
    Check(!p.WantAsk(20000 + kAskAfterMs - 1) && !p.Expire(20000 + kExpireMs - 1, kExpireMs) && p.Shown() == 1, "after a stall the clocks start again");
}

// a lost clear and keyframes that never complete (a page lost each time) cannot keep the route on screen
static void LostClearIncomplete()
{
    Mirror m;
    std::vector<Rec> k = {Route(1, 3, true, 0)};
    k[0].serial = 5;
    Feed(m, Page(Key(1, 5, 0, 1), k), 1000);
    Check(m.Shown(1) != nullptr, "the route is shown");
    // the clear (serial 6) is lost; every later keyframe has 2 pages and loses page 1; page 0 keeps arriving
    uint32_t t = 1000;
    bool asked = false;
    for ( uint32_t key = 2; key < 6; key++ )
    {
        t += 2000;
        std::vector<Rec> none;
        Feed(m, Page(Key(key, 6, 0, 2), none), t);
        asked = m.GatherOverdue(t + kStageLimitMs, kStageLimitMs) || asked;
        Check(!m.GatherOverdue(t + kStageLimitMs + 10, kStageLimitMs), "a keyframe is asked again once");
        if ( m.WantAsk(t + 100) )
            m.NoteAsk(t + 100);   // (the asks get no answer: their keyframes lose a page too)
        m.Expire(t + 100, kExpireMs);
    }
    Check(asked, "a keyframe missing pages for 1.5 s asks for a whole one");
    Check(m.hidden && !m.Shown(1), "no whole keyframe for 6 s although pages arrive: the stale route is hidden");
    Check(m.heard == t, "pages were heard all the time");
    // the whole keyframe (the repair) clears it for good
    std::vector<Rec> none;
    Feed(m, Page(Key(9, 6, 0, 1), none), t + 200);
    Check(!m.hidden && !m.Find(1), "the repair shows the host's state: no route");
}

// a joiner seeded at the capture's serial (during a pause) is not replaced by a keyframe made before it
static void JoinFloor()
{
    Mirror m;
    std::vector<Rec> seed = {Route(1, 4, true, 0)};   // the route as changed just before the pause
    m.Seed(0x500, seed, 10, 1000);
    Check(m.Shown(1) && m.Find(1)->rcount == 4 && m.base == 10, "the seed is stamped with the capture's serial");
    std::vector<Rec> older = {Route(1, 2, false, 0)};   // the table of the last send before the change
    older[0].serial = 8;
    Check(Feed(m, Page(Key(7, 8, 0, 1), older), 1100) == V_OLD, "a keyframe made before the capture is refused");
    Check(m.Find(1)->rcount == 4, "the current route stays");
    Feed(m, Page(Delta(9), older), 1150);
    Check(m.Find(1)->rcount == 4, "a delta older than the capture does not replace it");
    std::vector<Rec> now = {Route(1, 4, true, 1)};
    now[0].serial = 10;
    Check(Feed(m, Page(Key(8, 10, 0, 1), now), 1200) == V_OK && m.Find(1)->current == 1, "the host's keyframe at the capture's serial is taken");
    // without a floor (serial 0) the old keyframe would have replaced it
    Mirror n;
    std::vector<Rec> seed2 = {Route(1, 4, true, 0)};
    n.Seed(0x500, seed2, 0, 1000);
    Feed(n, Page(Key(7, 8, 0, 1), older), 1100);
    Check(n.Find(1)->rcount == 2, "(a seed without a floor is replaced by any keyframe)");
}

// a guest's Shift-clicks extend the route the host has, also when this guest's own copy has none
static void ShiftClickExtends()
{
    Rec host = Route(7, 5, true, 2);   // the host's looped route of 5 points (this guest's own copy: 0 points)
    host.serial = 3;
    Pending p;
    RouteQueue::Squad sq;
    auto fill = [&](const RouteState &s) {
        sq.onRoute = s.onRoute;
        sq.loop = s.loop;
        sq.count = s.count;
        sq.cellTarget = s.cellTarget;
        sq.attacking = s.attacking;
    };
    RouteQueue::Squad own;   // what the guest's copy says: no route
    Check(RouteQueue::Decide(true, 0, false, own) == RouteQueue::CLICK_BEGIN, "(the guest's own copy would begin a new route)");
    fill(p.For(7, &host));
    Check(RouteQueue::Decide(true, 0, false, sq) == RouteQueue::CLICK_APPEND, "first click: append to the host's route");
    Check(p.For(7, &host).first[0] == host.pts[0][0], "the loop anchor is the host's first point");
    p.Sent(7, &host, 101, E_APPEND, 5000, -5000, 100);
    fill(p.For(7, &host));   // the host's state has not changed yet
    Check(sq.count == 6 && sq.loop, "the hold's first click is applied while it travels");
    Check(RouteQueue::Decide(true, 1, false, sq) == RouteQueue::CLICK_APPEND, "second click of the hold: append again, never begin");
    p.Sent(7, &host, 102, E_APPEND, 6000, -5000, 120);
    Check(p.n == 2 && p.nseq == 2, "two clicks pending");
    // results: accepted; then the host's state changes: no longer pending
    const uint16_t before = RouteTag(&host);
    Rec shown = host;
    shown.rcount = 9;   // the host's route with the two stops (and their ground paths)
    const uint16_t after = RouteTag(&shown);
    Check(before != after, "the edited route has another tag");
    p.Result(101, true, 300);
    p.Result(102, true, 320);
    Check(p.Active() && !p.Service(before, 400), "accepted, still pending until the host's state shows it");
    Check(p.Service(after, 500) && !p.Active(), "the host's state for the squad changed: shown as confirmed");
    // the page showing the edit before the results: confirmed as soon as the results are in
    p.Sent(7, &host, 110, E_APPEND, 5000, -5000, 510);
    Check(!p.Service(after, 520), "results not in yet: still pending");
    p.Result(110, true, 530);
    Check(p.Service(after, 531), "page first, then the result: confirmed at once");
    // a refusal drops the pending clicks at once
    p.Sent(7, &host, 103, E_APPEND, 7000, -5000, 600);
    Check(p.Result(103, false, 700) && !p.Active(), "a refused click is not drawn as pending");
    // no result at all: given up after kPendingLostMs
    p.Sent(7, &host, 104, E_APPEND, 7000, -5000, 1000);
    Check(!p.Service(before, 1000 + kPendingLostMs - 1) && p.Service(before, 1000 + kPendingLostMs), "a click with no result is dropped after 5 s");
    // an attacking squad: a new route (1998); a squad sent to a map point: the route after it
    Rec att = Unit(8, 99);
    att.serial = 1;
    att.rflags = R_ATTACK | R_PRIM;
    Pending q;
    fill(q.For(8, &att));
    Check(RouteQueue::Decide(true, 0, false, sq) == RouteQueue::CLICK_BEGIN, "an attack is replaced, as in 1998");
    Rec mv = Route(9, 0, false, -1);
    mv.serial = 1;
    fill(q.For(9, &mv));
    Check(RouteQueue::Decide(true, 0, false, sq) == RouteQueue::CLICK_AFTER, "a map target gets the route after it");
    q.Sent(9, &mv, 200, E_AFTER, 9000, -9000, 10);
    fill(q.For(9, &mv));
    Check(sq.onRoute && sq.count == 2 && q.st.first[0] == mv.px && RouteQueue::Decide(true, 1, false, sq) == RouteQueue::CLICK_APPEND,
          "after 'after', the next click appends; the loop anchor is the map target");
    // a full route (32) on the host: refused with the message, never begun anew
    Rec full = Route(10, 32, false, 0);
    full.serial = 1;
    fill(q.For(10, &full));
    Check(RouteQueue::Decide(true, 0, false, sq) == RouteQueue::CLICK_FULL, "the host's full route is refused as full");
}

// partial keyframes, retired units, cross-page duplicates checked before anything changes
static void Partials()
{
    Mirror m;
    std::vector<Rec> a = {Unit(1, 9), Unit(2, 9)};
    for ( Rec &r : a )
        r.serial = 1;
    Feed(m, Page(Key(1, 1, 0, 1), a), 100);
    std::vector<Rec> b = {Unit(2, 8)};
    b[0].serial = 2;
    PageHead h = Key(2, 2, 0, 1);
    h.flags |= PG_PARTIAL;
    Feed(m, Page(h, b), 200);
    Check(m.Shown(1) && m.Find(2)->pid == 8 && m.base == 1, "a partial keyframe updates what it lists and clears nothing");
    PageHead bad = Delta(3);
    bad.flags = PG_PARTIAL;
    PageHead hh;
    std::vector<Rec> out;
    std::vector<uint8_t> bb = Page(bad, {});
    Check(DecodePage(bb.data(), bb.size(), Map(), &hh, &out) == V_MALFORMED, "a partial delta is refused");
    m.Retire(1);
    Check(!m.Shown(1) && m.Find(1), "a retired unit is not shown but known");
    std::vector<Rec> c = {Unit(1, 9), Unit(2, 8)};
    c[0].serial = 1;
    c[1].serial = 2;
    Feed(m, Page(Key(3, 2, 0, 1), c), 300);
    Check(m.Shown(1) != nullptr, "the host's keyframe confirms it again");
    m.RetireAll();
    Check(m.Shown() == 0, "a rebuilt world shows nothing until confirmed");
    // a unit already gathered on another page of the keyframe: refused before anything changes
    std::vector<Rec> p0 = {Unit(5, 9)};
    p0[0].serial = 3;
    Feed(m, Page(Key(4, 3, 0, 3), p0), 400);
    Check(Feed(m, Page(Key(4, 3, 1, 3), p0), 410) == V_MALFORMED && m.stHave == 1 && m.heard == 400, "a cross-page duplicate is refused untouched");
    std::vector<Rec> p1 = {Unit(6, 9)}, p2 = {Unit(7, 9)};
    p1[0].serial = p2[0].serial = 3;
    Feed(m, Page(Key(4, 3, 1, 3), p1), 420);
    Feed(m, Page(Key(4, 3, 2, 3), p2), 430);
    Check(m.shownKeyframe == 4 && m.Shown() == 3, "the keyframe still completes");
}

// a route click carries the route it was decided on: the host runs it on that route only; the next click of the same
// hold names the previous click; progress along the route keeps the tag
static void RouteTags()
{
    Rec a = Route(7, 5, true, 2);
    a.serial = 3;
    Rec b = a;
    b.current = 4;
    b.serial = 9;
    Check(RouteTag(&a) == RouteTag(&b), "progress along the route (and the serial) keeps the tag");
    Rec c = a;
    c.pts[4][0] += 1200;
    Check(RouteTag(&a) != RouteTag(&c), "another route has another tag");
    Rec d = a;
    d.rflags &= (uint8_t)~R_LOOP;
    Check(RouteTag(&a) != RouteTag(&d), "a loop and no loop differ");
    Rec e = Route(7, 0, false, -1);   // a map target, no route
    e.serial = 1;
    Rec f = e;
    f.px += 100;
    Check(RouteTag(&e) != RouteTag(&f), "without a route the map target counts");
    Rec att = Unit(7, 99);
    att.serial = 1;
    att.rflags = R_ATTACK | R_PRIM;
    Check(RouteTag(&att) != RouteTag(nullptr), "an attack is not an idle squad");
    Rec idle;
    idle.unit = 7;
    Check(RouteTag(&idle) == RouteTag(nullptr) && RouteTag(nullptr) != 0, "an idle squad (no record) has its own tag");
    // the guest's tags: the shown route's, then (pending) "after my click", 0 when nothing is known here
    Pending p;
    Check(p.TagFor(7, &a, true) == RouteTag(&a), "first click: the shown route's tag");
    Check(p.TagFor(7, &a, false) == 0, "nothing known here: no tag (the click is not sent)");
    p.Sent(7, &a, 0x18005, E_APPEND, 5000, -5000, 10);
    Check(p.TagFor(7, &a, true) == (kTagAfterMine | 0x0005), "the next click of the hold names the previous one");
    p.Result(0x18005, true, 20);
    Check(p.TagFor(7, &a, true) == (kTagAfterMine | 0x0005), "accepted but not shown yet: still after the previous click");
    Check(p.TagFor(7, &c, true) == RouteTag(&c), "the host shows a route other than the one the hold started from: its tag");
}

// the guest asks on the wall clock before it hides anything: ordinary loss never hides a healthy view; a hold does not
// put repair off (the clocks run on: the host serves keyframes and asks through a hold)
static void AskBeforeHide()
{
    Mirror m;
    std::vector<Rec> k = {Route(1, 3, true, 0)};
    k[0].serial = 5;
    Feed(m, Page(Key(1, 5, 0, 1), k), 1000);
    // two keyframes lost: at 3 s the guest asks; the whole keyframe to it comes 400 ms later
    Check(!m.WantAsk(3999) && m.WantAsk(1000 + kAskAfterMs), "asked 3 s after the last whole keyframe");
    m.NoteAsk(4000);
    Check(!m.Expire(4300, kExpireMs), "not hidden while the ask is out");
    Feed(m, Page(Key(5, 5, 0, 1), k), 4400);
    Check(!m.hidden && m.askFirst == 0 && !m.WantAsk(4500), "the answer resets the clocks: never hidden");
    // random loss of 10 % for two minutes (one table every 2 s, one ask a second, each answered unless lost): no hide
    uint32_t seed = 12345, t = 4400, lastKey = 1;
    int hides = 0;
    auto lost = [&]() { seed = seed * 1103515245u + 12345u; return ((seed >> 16) % 100) < 10; };
    for ( uint32_t now = 4400; now < 4400 + 120000; now += 100 )
    {
        if ( (now - t) % 2000 == 0 && !lost() )
            Feed(m, Page(Key(++lastKey + 1000, 5, 0, 1), k), now);
        if ( m.WantAsk(now) )
        {
            m.NoteAsk(now);
            if ( !lost() )
                Feed(m, Page(Key(++lastKey + 1000, 5, 0, 1), k), now);   // (answered at once)
        }
        hides += m.Expire(now, kExpireMs) ? 1 : 0;
    }
    Check(hides == 0, "two minutes of 10 % loss: never hidden");
    // a hold: the guest's clocks run on; the host goes on with keyframes and asks through it, so a lost clear is
    // repaired during the hold (here by the ask's keyframe at 3 s), not after it
    Mirror h;
    Feed(h, Page(Key(1, 5, 0, 1), k), 1000);
    std::vector<Rec> none;
    Check(h.WantAsk(4000), "held or not, the ask is due at 3 s");
    h.NoteAsk(4000);
    Feed(h, Page(Key(2, 6, 0, 1), none), 4200);   // (the clear came in it)
    Check(!h.Shown(1) && !h.hidden, "the clear is shown during the hold");
}

// a repair to one guest never renumbers the broadcast keyframe being sent: every other guest completes it
static void RepairBetweenBatches()
{
    // the host's numbering: the broadcast keeps its number, a repair takes the next from the allocator
    uint32_t alloc = 0, bcast = 0;
    bcast = alloc = Next(alloc);          // broadcast keyframe 1: 9 pages, sent 8 + 1
    const uint32_t repair = alloc = Next(alloc);   // a repair to guest A between the two batches
    Check(bcast == 1 && repair == 2, "the repair takes another number");
    std::vector<std::vector<Rec>> pages(9);
    for ( int i = 0; i < 9; i++ )
    {
        pages[i] = {Unit(100 + i, 9)};
        pages[i][0].serial = 4;
    }
    Mirror b, a;   // guest B (only the broadcast), guest A (the broadcast and its repair)
    for ( int i = 0; i < 8; i++ )
    {
        Feed(b, Page(Key(bcast, 4, (uint16_t)i, 9), pages[i]), 100);
        Feed(a, Page(Key(bcast, 4, (uint16_t)i, 9), pages[i]), 100);
    }
    std::vector<Rec> all;
    for ( auto &p : pages )
        all.push_back(p[0]);
    Check(Feed(a, Page(Key(repair, 5, 0, 1), all), 150) == V_OK && a.shownKeyframe == repair && a.Shown() == 9, "guest A takes its repair");
    Check(Feed(b, Page(Key(bcast, 4, 8, 9), pages[8]), 200) == V_OK && b.shownKeyframe == bcast && b.Shown() == 9,
          "guest B completes the broadcast with its own number");
    Check(Feed(a, Page(Key(bcast, 4, 8, 9), pages[8]), 200) == V_OLD && a.Shown() == 9, "guest A: the rest of the older broadcast is old");
    // a world rebuild drops the keyframe being gathered: its late pages cannot complete it
    Mirror r;
    Feed(r, Page(Key(7, 4, 0, 2), pages[0]), 100);
    r.DropGathering();
    Check(Feed(r, Page(Key(7, 4, 1, 2), pages[1]), 110) == V_OLD && r.shownKeyframe == 0, "a rebuild's dropped keyframe never completes");
    // a newer number with an older serial than one taken (also a partial one) is refused
    Mirror w;
    PageHead ph = Key(3, 9, 0, 1);
    ph.flags |= PG_PARTIAL;
    Feed(w, Page(ph, pages[0]), 100);
    Check(Feed(w, Page(Key(4, 8, 0, 1), pages[1]), 110) == V_OLD, "a keyframe behind a partial one's serial is refused");
}

int main()
{
    Codec();
    Rules();
    Table();
    Deltas();
    Keyframes();
    Ageing();
    Digests();
    ExpiryKeepsOrder();
    LostClearIncomplete();
    JoinFloor();
    ShiftClickExtends();
    Partials();
    RouteTags();
    AskBeforeHide();
    RepairBetweenBatches();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
