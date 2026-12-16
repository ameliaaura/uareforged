// The shared campaign map of a co-op session (src/coop_map.h): the host's map snapshot and what a guest takes of it,
// the players' pointers (normalised to the map picture, rate, expiry, a seat that leaves), the host-only click and the
// briefing's steps. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_map_test.cpp -o coop_map_test
#include "coop_map.h"
#include "coop_campaign.h"
#include "campaign_mask.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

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

using namespace CoopMap;

static MapState Sample()
{
    MapState m;
    m.mapRev = 7;
    m.selectionRev = 3;
    m.campaign = 0x1234abcd;
    m.action = ACT_MAP;
    for ( int i = 1; i < kRegions; i++ )
        m.status[i] = ST_DISABLED;
    m.status[1] = ST_COMPLETED;
    m.status[2] = ST_ENABLED;
    m.status[255] = ST_ENABLED;   // the last region of the table
    m.status[254] = ST_NETWORK;
    m.selected = 255;
    return m;
}

static void MapCodec()
{
    uint8_t b[kMapStateHead + 4];
    const MapState m = Sample();
    Check(EncodeMapState(m, b) == kMapStateHead, "map state: 280 bytes without a layout");
    MapState d;
    Check(DecodeMapState(b, kMapStateHead, &d) == MAP_OK, "map state: decodes");
    Check(d.mapRev == 7 && d.selectionRev == 3 && d.campaign == 0x1234abcd && d.action == ACT_MAP && d.selected == 255,
          "map state: header fields encoded and decoded again");
    Check(memcmp(d.status, m.status, sizeof(d.status)) == 0, "map state: all 256 region states encoded and decoded again");
    Check(d.status[255] == ST_ENABLED && d.status[254] == ST_NETWORK, "map state: region 255 (the 256-entry boundary) kept");
    // sizes: one byte short, one byte over
    Check(DecodeMapState(b, kMapStateHead - 1, &d) == MAP_SIZE, "map state: one byte short refused");
    Check(DecodeMapState(b, kMapStateHead + 1, &d) == MAP_SIZE, "map state: one byte over refused");
    for ( size_t cut = 0; cut < kMapStateHead; cut += 25 )
        Check(DecodeMapState(b, cut, &d) != MAP_OK, "map state: every truncation refused");
    // a status past the enum, at the first and the last region
    uint8_t c[kMapStateHead];
    memcpy(c, b, sizeof(c));
    c[20 + 255] = 5;
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_STATUS, "map state: status 5 at region 255 refused");
    memcpy(c, b, sizeof(c));
    c[20 + 1] = 200;
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_STATUS, "map state: status 200 at region 1 refused");
    // region 0's byte and the reserved bytes must be 0
    memcpy(c, b, sizeof(c));
    c[20] = 2;
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_RESERVED, "map state: region 0 holds no state");
    memcpy(c, b, sizeof(c));
    c[13] = 1;
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_RESERVED, "map state: reserved byte refused");
    // the mission end the host's lobby came back from: carried whole
    MapState e = Sample();
    e.endSerial = 0x9abcdef1u;
    uint8_t eb[kMapStateHead + 4];
    Check(EncodeMapState(e, eb) == kMapStateHead && DecodeMapState(eb, kMapStateHead, &d) == MAP_OK && d.endSerial == 0x9abcdef1u,
          "map state: the mission end is encoded and decoded again");
    Check(!e.SameAs(m), "map state: another mission end is another map (a new revision goes out)");
    // revision 0, an unknown action
    memcpy(c, b, sizeof(c));
    Put32(c, 0);
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_REVISION, "map state: revision 0 refused");
    memcpy(c, b, sizeof(c));
    c[12] = 2;
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_ACTION, "map state: action 2 refused");
    // the chosen mission must be one the host could choose
    MapState s = Sample();
    s.selected = 3;   // locked
    EncodeMapState(s, c);
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_SELECTION, "map state: a locked region as the selection refused");
    s.selected = 254; // a network-only region
    EncodeMapState(s, c);
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_SELECTION, "map state: a network region as the selection refused");
    s.selected = 256; // past the table
    EncodeMapState(s, c);
    Put16(c + 14, 256);
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_SELECTION, "map state: selection 256 refused");
    s.selected = 1;   // won: may be replayed
    EncodeMapState(s, c);
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_OK, "map state: a won region as the selection taken");
    s.selected = 0;
    EncodeMapState(s, c);
    Check(DecodeMapState(c, sizeof(c), &d) == MAP_OK && d.selected == 0, "map state: no selection taken");
    Check(DecodeMapState(nullptr, kMapStateHead, &d) == MAP_SIZE, "map state: no bytes refused");
}

static void TakeRules()
{
    MapState m = Sample();
    // a stale or repeated revision changes nothing
    Check(TakeRule(m, 0, m.campaign, 0) == TAKE_YES, "take: the first snapshot is taken");
    Check(TakeRule(m, 7, m.campaign, 0) == TAKE_STALE, "take: the same revision again (a repeat) changes nothing");
    Check(TakeRule(m, 8, m.campaign, 0) == TAKE_STALE, "take: an older revision (late copy) changes nothing");
    m.mapRev = 1;
    Check(TakeRule(m, 0xfffffff0u, m.campaign, 0) == TAKE_YES, "take: a revision that wrapped is newer");
    m.mapRev = 9;
    // another campaign
    Check(TakeRule(m, 7, 0x99, 0) == TAKE_CAMPAIGN, "take: a different campaign is not shown");
    // an older lobby selection than the one taken
    Check(TakeRule(m, 7, m.campaign, 5) == TAKE_SELECTION, "take: a snapshot for an older selection changes nothing");
    Check(TakeRule(m, 7, m.campaign, 3) == TAKE_YES, "take: the same selection revision is taken");
    Check(TakeRule(m, 7, m.campaign, 2) == TAKE_YES, "take: a newer selection revision is taken");
}

static void Campaign()
{
    CampaignId a, b, c;
    a.Add(1, "l101", 4);
    a.Add(2, "l102", 4);
    b.Add(1, "l101", 4);
    b.Add(2, "l102", 4);
    c.Add(1, "l101", 4);
    c.Add(3, "l102", 4);
    Check(a.Value() == b.Value(), "campaign: the same regions and folders give the same identity");
    Check(a.Value() != c.Value(), "campaign: a region moved gives another identity");
    CampaignId d;
    d.Add(1, "l101", 4);
    d.Add(2, "", 0);
    d.Add(2, "l102", 4);
    Check(d.Value() == a.Value(), "campaign: regions without a folder do not count");
    CampaignId e;
    Check(e.Value() != 0, "campaign: never 0");
}

static void Clicks()
{
    // only the host's click chooses, only an offered region; the selected one again opens the briefing
    Check(ClickRule(false, 5, true, 0) == CLICK_NONE, "click: a guest's click chooses nothing");
    Check(ClickRule(false, 5, true, 5) == CLICK_NONE, "click: a guest's click on the selection opens nothing");
    Check(ClickRule(true, 5, false, 0) == CLICK_NONE, "click: a region the mission list does not offer chooses nothing");
    Check(ClickRule(true, 0, true, 0) == CLICK_NONE, "click: no region chooses nothing");
    Check(ClickRule(true, 300, true, 0) == CLICK_NONE, "click: a region past the table chooses nothing");
    Check(ClickRule(true, 5, true, 4) == CLICK_CHOOSE, "click: the host chooses an offered region");
    Check(ClickRule(true, 5, true, 5) == CLICK_BRIEFING, "click: the host's click on its selection opens the briefing");
    View v;
    v.state = Sample();
    Check(v.Choosable(2, true) && v.Choosable(1, true), "view: open and won regions are choosable");
    Check(!v.Choosable(3, true), "view: a locked region is not choosable");
    Check(!v.Choosable(2, false), "view: a region without its mission folder here is not choosable");
    Check(!v.Hoverable(254), "view: a network-only region is not pointed at");
}

static void Normalise()
{
    // the same spot of the picture at 4:3 and ultrawide, at several interface sizes (the menu's logical screen)
    struct Size { int w, h; } sizes[] = {{640, 480}, {1024, 768}, {1280, 720}, {1920, 1080}, {2560, 1080}, {3440, 1440},
                                         {854, 480}, {427, 240}, {1707, 720}};
    // a spot given as a fraction of the picture
    const double fx[] = {0.0, 0.25, 0.5, 0.731, 1.0};
    const double fy[] = {0.0, 0.333, 0.5, 0.9, 1.0};
    for ( const double x : fx )
        for ( const double y : fy )
        {
            uint16_t nx0 = 0, ny0 = 0;
            bool first = true;
            for ( const Size &s : sizes )
            {
                const int px = (int)(x * (s.w - 1) + 0.5), py = (int)(y * (s.h - 1) + 0.5);
                const uint16_t nx = ToNorm(px, s.w), ny = ToNorm(py, s.h);
                if ( first )
                {
                    nx0 = nx;
                    ny0 = ny;
                    first = false;
                }
                // within one pixel of the smallest screen (427 wide: 154 units)
                Check(abs((int)nx - (int)nx0) <= 160 && abs((int)ny - (int)ny0) <= 280, "pointer: the same picture spot on every screen shape");
                // and back on every other screen within a pixel
                for ( const Size &t : sizes )
                {
                    const int bx = FromNorm(nx, t.w), by = FromNorm(ny, t.h);
                    const int ex = (int)(x * (t.w - 1) + 0.5), ey = (int)(y * (t.h - 1) + 0.5);
                    Check(abs(bx - ex) <= (t.w + s.w - 1) / s.w + 1 && abs(by - ey) <= (t.h + s.h - 1) / s.h + 1,
                          "pointer: drawn on the same spot of another screen");
                }
            }
        }
    Check(ToNorm(0, 640) == 0 && ToNorm(639, 640) == 65535 && ToNorm(-5, 640) == 0 && ToNorm(9000, 640) == 65535,
          "pointer: edges and outside values clamp");
    Check(FromNorm(0, 640) == 0 && FromNorm(65535, 640) == 639, "pointer: the picture's corners map to its corner pixels");
    Check(ToNorm(10, 0) == 0 && FromNorm(100, 0) == 0, "pointer: no screen, no point");
}

static void PointerCodec()
{
    PointerSend s;
    s.mapRev = 4;
    s.x = 1000;
    s.y = 65535;
    s.inside = 1;
    s.seq = 77;
    uint8_t b[kPointerMax];
    Check(EncodePointerSend(s, b) == 12, "pointer send: 12 bytes");
    PointerSend d;
    Check(DecodePointerSend(b, 12, &d) && d.x == 1000 && d.y == 65535 && d.inside == 1 && d.mapRev == 4, "pointer send: encoded and decoded again");
    Check(!DecodePointerSend(b, 11, &d) && !DecodePointerSend(b, 13, &d), "pointer send: wrong size refused");
    uint8_t c[12];
    memcpy(c, b, 12);
    c[8] = 2;
    Check(!DecodePointerSend(c, 12, &d), "pointer send: inside must be 0 or 1");
    memcpy(c, b, 12);
    c[9] = 1;
    Check(!DecodePointerSend(c, 12, &d), "pointer send: the reserved byte refused");
    memcpy(c, b, 12);
    c[8] = 0;
    Check(!DecodePointerSend(c, 12, &d), "pointer send: outside the picture with a position refused");
    s.inside = 0;
    EncodePointerSend(s, c);
    Check(DecodePointerSend(c, 12, &d) && d.inside == 0 && d.x == 0 && d.y == 0, "pointer send: outside the picture sends no position");
    memcpy(c, b, 12);
    Put32(c, 0);
    Check(!DecodePointerSend(c, 12, &d), "pointer send: map revision 0 refused");

    PointerState ps;
    ps.mapRev = 9;
    ps.hover = 21;
    ps.count = 3;
    ps.seq = 9;
    for ( int i = 0; i < 3; i++ )
    {
        ps.e[i].seat = (uint8_t)(i + 1);
        ps.e[i].inside = 1;
        ps.e[i].x = (uint16_t)(100 * i);
        ps.e[i].y = (uint16_t)(200 * i);
        ps.e[i].generation = 10 + i;
    }
    const size_t n = EncodePointerState(ps, b);
    Check(n == 12 + 36, "pointer state: 12 + 3 x 12 bytes");
    PointerState q;
    Check(DecodePointerState(b, n, &q) && q.count == 3 && q.hover == 21 && q.e[2].seat == 3 && q.e[2].generation == 12 &&
              q.e[1].x == 100 && q.e[2].y == 400, "pointer state: encoded and decoded again");
    Check(!DecodePointerState(b, n - 1, &q) && !DecodePointerState(b, n + 1, &q), "pointer state: length must match the count");
    uint8_t e[kPointerMax];
    memcpy(e, b, n);
    e[kPointerHead + kPointerEntry] = 1;   // seat 2 entry says seat 1 again
    Check(!DecodePointerState(e, n, &q), "pointer state: a seat twice refused");
    memcpy(e, b, n);
    e[kPointerHead] = 4;
    Check(!DecodePointerState(e, n, &q), "pointer state: seat 4 refused");
    memcpy(e, b, n);
    Put32(e + kPointerHead + 8, 0);
    Check(!DecodePointerState(e, n, &q), "pointer state: generation 0 refused");
    memcpy(e, b, n);
    e[6] = 5;
    Check(!DecodePointerState(e, n, &q), "pointer state: more than four pointers refused");
    memcpy(e, b, n);
    Put16(e + 4, 256);
    Check(!DecodePointerState(e, n, &q), "pointer state: hover past the table refused");
    PointerState none;
    none.mapRev = 1;
    none.seq = 1;
    Check(EncodePointerState(none, e) == 12 && DecodePointerState(e, 12, &q) && q.count == 0, "pointer state: no pointers");
}

static void PointerRules()
{
    PointerTable t;
    PointerSend p;
    p.mapRev = 3;
    p.inside = 1;
    p.x = 30000;
    p.y = 20000;
    // three guests point; each is shown with its generation
    Check(t.Sample(1, 11, p, 1000), "pointers: guest 1's sample taken");
    p.x = 31000;
    Check(t.Sample(2, 12, p, 1001), "pointers: guest 2's sample taken");
    Check(t.Sample(3, 13, p, 1002), "pointers: guest 3's sample taken");
    Check(t.Shown(1, 11, 1100) && t.Shown(2, 12, 1100) && t.Shown(3, 13, 1100), "pointers: three guests' pointers shown");
    // the rate: one sample per sender every 80 ms at most
    Check(!t.Sample(1, 11, p, 1040), "pointers: a second sample within 80 ms dropped");
    Check(t.Sample(1, 11, p, 1081), "pointers: the next one after 80 ms taken");
    // expiry: about a second without updates
    Check(t.Shown(2, 12, 1990) && !t.Shown(2, 12, 2001), "pointers: a pointer not heard of for a second is not shown");
    Check(t.Expire(2005) && !t.s[2].on && !t.s[3].on && t.s[1].on, "pointers: expired ones go, a fresh one stays");
    // a seat that leaves, or is taken by another binding, loses its pointer at once
    t.Seat(1, 0);
    Check(!t.s[1].on && !t.Shown(1, 11, 1100), "pointers: the seat left: its pointer goes at once");
    Check(t.Sample(1, 21, p, 3000) && !t.Shown(1, 11, 3010) && t.Shown(1, 21, 3010), "pointers: a newcomer's pointer, not the leaver's");
    t.Seat(1, 22);
    Check(!t.s[1].on, "pointers: a pointer of an older generation is not kept");
    // a pointer off the picture is not drawn (but the sender is heard of)
    p.inside = 0;
    p.x = p.y = 0;
    Check(t.Sample(2, 12, p, 3000) && !t.Shown(2, 12, 3010), "pointers: off the picture: not drawn");
    // the host's state lists the fresh ones; a guest takes the whole picture
    p.inside = 1;
    p.x = 100;
    p.y = 200;
    t.Sample(0, 1, p, 3001, false);
    t.Sample(1, 22, p, 3002);
    PointerState ps = t.State(5, 21, 3020);
    ps.seq = 1;
    Check(ps.count == 3 && ps.hover == 21 && ps.mapRev == 5, "pointers: the host sends every fresh pointer and its hover");
    uint8_t b[kPointerMax];
    PointerState q;
    Check(DecodePointerState(b, EncodePointerState(ps, b), &q), "pointers: the host's state decodes");
    PointerTable g;
    g.Sample(3, 13, p, 3000, false);
    g.Take(q, 3030);
    Check(g.Shown(0, 1, 3040) && g.Shown(1, 22, 3040) && !g.Shown(2, 12, 3040) && !g.Shown(3, 13, 3040),
          "pointers: a guest shows what the host listed (on the picture), nothing else");
    // a pointer is never a selection: nothing here changes the map's selection
    View v;
    v.state = Sample();
    const uint16_t before = v.state.selected;
    g.Take(q, 3050);
    Check(v.state.selected == before, "pointers: no pointer changes the selection");
}

static void LayoutRules()
{
    // the same campaign at another picture size: the same regions, centres a few 256ths apart
    MapState m = Sample();
    for ( int r = 1; r <= 60; r++ )
        Check(m.layout.Add(r, (r * 37) % 256, (r * 91) % 256), "layout: rising regions are taken");
    Check(!m.layout.Add(60, 1, 1) && !m.layout.Add(0, 1, 1), "layout: a region again, or region 0, is refused");
    uint8_t b[kMapStateMax];
    const size_t n = EncodeMapState(m, b);
    Check(n == kMapStateHead + 4 * 60, "layout: four bytes a region");
    MapState d;
    Check(DecodeMapState(b, n, &d) == MAP_OK && d.layout.count == 60 && d.layout.cx[59] == (60 * 37) % 256, "layout: encoded and decoded again");
    Check(d.SameAs(m), "layout: the decoded map is the same map");
    Check(DecodeMapState(b, n - 4, &d) == MAP_SIZE, "layout: a count that does not match the length is refused");
    uint8_t c[kMapStateMax];
    memcpy(c, b, n);
    c[kMapStateHead + 4 * 3] = 2;   // region 4 written as 2: not rising
    Check(DecodeMapState(c, n, &d) == MAP_LAYOUT, "layout: regions out of order are refused");
    memcpy(c, b, n);
    c[kMapStateHead + 4 * 3 + 3] = 1;
    Check(DecodeMapState(c, n, &d) == MAP_LAYOUT, "layout: a padding byte is refused");
    memcpy(c, b, n);
    c[20 + kRegions] = 201;
    Check(DecodeMapState(c, kMapStateHead + 4 * 201, &d) != MAP_OK, "layout: more than 200 regions refused");
    Layout own = m.layout;
    Check(LayoutMatches(m.layout, own), "layout: the same layout matches");
    own.cx[10] = (uint8_t)(own.cx[10] + kLayoutSlack);
    Check(LayoutMatches(m.layout, own), "layout: a centre within the slack (another picture size) matches");
    own.cx[10] = (uint8_t)(own.cx[10] + 1);
    Check(!LayoutMatches(m.layout, own), "layout: a centre further off does not (another map)");
    Layout fewer;
    for ( int r = 1; r <= 59; r++ )
        fewer.Add(r, (r * 37) % 256, (r * 91) % 256);
    Check(!LayoutMatches(m.layout, fewer), "layout: a region missing here does not match");
    Layout none;
    Check(LayoutMatches(none, fewer), "layout: the host's layout not known yet: not compared");
    MapState x = m;
    x.layout.cy[0]++;
    Check(!x.SameAs(m), "layout: a changed layout is a changed map (a new revision)");
}

static void Staging()
{
    // a guest's map ahead of its checked lobby selection: shown as waiting, READY waits
    View v;
    v.valid = true;
    v.state = Sample();
    v.state.selectionRev = 6;
    v.state.selected = 2;
    Check(!v.Agreed(5, 21), "staged: the snapshot's selection is newer than the checked one: not agreed");
    Check(!v.Agreed(6, 21), "staged: the same revision but another mission: not agreed");
    Check(v.Agreed(6, 2), "staged: the checked selection arrived: agreed");
    v.state.selected = 0;
    Check(!v.Agreed(6, 0), "staged: no mission chosen: nothing to be ready for");

    // a guest back from a mission end before the host: the map it holds is from before that end (its progress and its
    // selection, which still agree with the checked one): no progress shown, READY waits for the host's map after it
    View w;
    w.valid = true;
    w.state = Sample();
    w.state.selectionRev = 6;
    w.state.selected = 21;
    w.state.status[21] = ST_ENABLED;
    w.state.endSerial = 0;          // made before any mission end
    Check(w.Agreed(6, 21), "after a win: before the mission the map and the selection agree");
    w.BackFromEnd(0x1111);
    Check(w.AwaitsEnd() && !w.Agreed(6, 21), "after a win: back before the host: the old map and the old selection are not agreed");
    MapState again = w.state;       // the host still in its debriefing: the same map once more (also the old selection)
    w.state = again;
    Check(w.AwaitsEnd(), "after a win: the same map from before the end again changes nothing");
    w.state.endSerial = 0x1111;     // the host's map from after that end
    w.state.status[21] = ST_COMPLETED;
    w.state.status[22] = ST_ENABLED;
    w.state.selectionRev = 7;
    w.state.selected = 22;
    Check(!w.AwaitsEnd() && !w.Agreed(6, 21), "after a win: the host's new map: no longer waiting for it, the old selection is not it");
    Check(w.Agreed(7, 22), "after a win: the host's new selection checked: agreed (READY possible)");
    // the host's map from after the end arrived while this guest was still in its debriefing: nothing to wait for
    View x;
    x.valid = true;
    x.state = w.state;
    x.BackFromEnd(0x1111);
    Check(!x.AwaitsEnd() && x.Agreed(7, 22), "after a win: the new map came during the debriefing: shown at once");
    // an end this guest never took (it still holds the one before): it does not wait for a map naming that end
    View y;
    y.valid = true;
    y.state = w.state;
    y.state.endSerial = 0x0f0f;     // the map from before the mission names the end before it
    y.BackFromEnd(0x0f0f);
    Check(!y.AwaitsEnd(), "after an end not taken here: nothing to wait for");
    // a map from before any end, a guest whose last end is not the host's newest: any map naming another end will do
    View u;
    u.valid = true;
    u.state = w.state;
    u.state.endSerial = 0;
    u.BackFromEnd(0x0f0f);
    Check(u.AwaitsEnd(), "after an end: the map from before it waits");
    u.state.endSerial = 0x2222;
    Check(!u.AwaitsEnd(), "after an end: a map naming a later end than the one held is taken (never a wait for ever)");
    // a fresh session (a rejoin) starts without an end to wait for
    View z;
    z.valid = true;
    z.state = w.state;
    Check(!z.AwaitsEnd() && z.Agreed(7, 22), "a fresh view waits for no mission end");

    // a selection that reaches a guest during a briefing the host cancelled: kept, the newest only, taken in the lobby
    CoopCampaign::StagedSelection st;
    uint32_t lvl = 0, rev = 0;
    st.Offer(22, 8);
    st.Offer(21, 7);                // an older one arriving later
    Check(st.Held() && st.level == 22 && st.rev == 8, "staged selection: the newest is kept");
    Check(st.Take(6, &lvl, &rev) && lvl == 22 && rev == 8 && !st.Held(), "staged selection: taken once in the lobby (newer than revision 6)");
    Check(!st.Take(6, &lvl, &rev), "staged selection: given out once");
    st.Offer(23, 9);
    Check(!st.Take(10, &lvl, &rev) && !st.Held(), "staged selection: older than the one taken since: dropped");
    st.Offer(0, 4);
    st.Offer(5, 0);
    Check(!st.Held(), "staged selection: mission 0 or revision 0 is never kept");
}

static void PointerOrder()
{
    // a late sample never moves a pointer back
    PointerTable t;
    PointerSend p;
    p.mapRev = 2;
    p.inside = 1;
    p.x = 100;
    p.seq = 5;
    Check(t.Sample(1, 9, p, 1000), "order: sample 5 taken");
    p.x = 50;
    p.seq = 4;
    Check(!t.Sample(1, 9, p, 1200) && t.s[1].x == 100, "order: the older sample 4 arriving later changes nothing");
    p.x = 200;
    p.seq = 6;
    Check(t.Sample(1, 9, p, 1300) && t.s[1].x == 200, "order: sample 6 taken");
    p.seq = 1;
    Check(t.Sample(1, 10, p, 1400), "order: a new binding in the seat starts its own numbers");
    uint8_t b[kPointerMax];
    PointerSend d;
    p.seq = 0;
    EncodePointerSend(p, b);
    Check(!DecodePointerSend(b, kPointerSendBytes, &d), "order: sample number 0 refused");
    PointerState ps;
    ps.mapRev = 3;
    ps.seq = 0;
    PointerState z;
    Check(!DecodePointerState(b, EncodePointerState(ps, b), &z), "order: pointer state number 0 refused");
    ps.seq = 0xfffffff0u;
    PointerState q;
    Check(DecodePointerState(b, EncodePointerState(ps, b), &q) && q.seq == 0xfffffff0u, "order: the pointer state's number is carried");
}

static BriefState St(uint32_t open, uint32_t sel, uint32_t rev, uint16_t page, uint16_t restarts, uint8_t video = VS_NONE,
                     uint8_t stage = 0, int16_t element = -1)
{
    BriefState b;
    b.openSerial = open;
    b.selectionRev = sel;
    b.stateRev = rev;
    b.briefId = 4;
    b.video = video;
    b.movie = video != VS_NONE ? kMovieFirst + 5 : 0;
    b.level = 21;
    b.page = page;
    b.restarts = restarts;
    b.stage = stage;
    b.element = element;
    return b;
}

static void Brief()
{
    uint8_t x[kBriefStateBytes];
    const BriefState s = St(11, 3, 7, 12, 1, VS_PLAYING);
    Check(EncodeBriefState(s, x) == 28, "brief: 28 bytes");
    BriefState d;
    Check(DecodeBriefState(x, 28, &d) && d.openSerial == 11 && d.selectionRev == 3 && d.stateRev == 7 && d.page == 12 &&
              d.restarts == 1 && d.video == VS_PLAYING && d.movie == kMovieFirst + 5, "brief: encoded and decoded again");
    Check(!DecodeBriefState(x, 27, &d), "brief: short refused");
    uint8_t y[28];
    memcpy(y, x, 28);
    Put16(y + 14, kMovieFirst + kMovieListMax);
    Check(!DecodeBriefState(y, 28, &d), "brief: an unknown video number refused");
    memcpy(y, x, 28);
    Put16(y + 14, 0);
    Check(!DecodeBriefState(y, 28, &d), "brief: a video playing without a video refused");
    memcpy(y, x, 28);
    y[13] = 3;
    Check(!DecodeBriefState(y, 28, &d), "brief: an unknown video state refused");
    memcpy(y, x, 28);
    y[27] = 1;
    Check(!DecodeBriefState(y, 28, &d), "brief: reserved bytes refused");
    Check(EncodeBriefState(St(11, 3, 8, 4, 0, VS_NONE, 14, 2), y) == 28 && DecodeBriefState(y, 28, &d) && d.stage == 14 &&
              d.element == 2, "brief: the host's part and element carried");
    Check(EncodeBriefState(St(11, 3, 8, 0, 0), y) == 28 && DecodeBriefState(y, 28, &d) && d.stage == 0 && d.element == -1,
          "brief: before the first part: no part, no element");
    memcpy(y, x, 28);
    Put32(y, 0);
    Check(!DecodeBriefState(y, 28, &d), "brief: open serial 0 refused");

    // the state is kept from before its open is ready, and taken only for that open and selection
    BriefFollow f;
    Check(f.Take(St(11, 3, 1, 0, 0, VS_PLAYING)) && f.VideoPlaying(), "brief: a video start before the open is held");
    f.Begin(11, 3);
    Check(f.have && f.VideoPlaying(), "brief: the open arrives: the held start is still there");
    Check(!f.Take(St(10, 3, 9, 4, 0)), "brief: an older open's state changes nothing");
    Check(!f.Take(St(11, 3, 1, 0, 0)), "brief: the same state again changes nothing");
    Check(f.Take(St(11, 3, 3, 0, 0, VS_ENDED)) && f.VideoEnded(), "brief: the video's end taken");
    Check(!f.Take(St(11, 3, 2, 0, 0, VS_PLAYING)) && f.VideoEnded(), "brief: a start older than the end changes nothing");
    // Next before Rewind: the newest state counts, whatever came first
    Check(f.Take(St(11, 3, 6, 2, 1)), "brief: state 6 (back to the start once, then page 2) taken");
    Check(!f.Take(St(11, 3, 5, 0, 1)), "brief: the older state 5 (the return alone) arriving later changes nothing");
    uint32_t now = 1000;
    Check(BriefDecide(&f, 7, 14, 1, now) == BM_RESTART, "brief: the guest goes back to the start once");
    Check(BriefDecide(&f, 0, 7, -1, now) == BM_NONE, "brief: ... and only once");
    Check(BriefDecide(&f, 0, 8, 0, now + 100) == BM_NONE && BriefDecide(&f, 0, 8, 0, now + 350) == BM_NEXT, "brief: behind for a moment: a step forward");
    Check(BriefDecide(&f, 1, 9, 0, now + 400) == BM_NONE && BriefDecide(&f, 1, 9, 0, now + 750) == BM_NEXT, "brief: still behind: another step");
    Check(BriefDecide(&f, 2, 25, 0, now + 800) == BM_HOLD && BriefDecide(&f, 2, 25, 0, now + 2000) == BM_HOLD,
          "brief: on the host's page: it holds there (its own clock does not take it on)");
    Check(BriefDecide(&f, 5, 26, 1, now + 2100) == BM_HOLD, "brief: ahead: it holds (never a step back on its own)");
    // the host on part 14 element 2, the guest on the same count but element 1 (the host's long frame): one step on
    BriefFollow h;
    h.Begin(30, 2);
    Check(h.Take(St(30, 2, 1, 6, 0, VS_NONE, 14, 2)), "brief: the host's part and element taken");
    Check(BriefDecide(&h, 6, 14, 1, 5000) == BM_NONE && BriefDecide(&h, 6, 14, 1, 5400) == BM_NEXT,
          "brief: the same page count, an earlier element of the same part: a step forward");
    Check(BriefDecide(&h, 6, 14, 2, 5500) == BM_HOLD, "brief: on the host's part and element: it holds");
    // a guest without the host's video runs its text briefing while the host's video plays: it holds on its first page
    BriefFollow v;
    v.Begin(31, 2);
    Check(v.Take(St(31, 2, 1, 0, 0, VS_PLAYING)), "brief: the host's video playing (no part yet)");
    Check(BriefDecide(&v, 2, 8, 0, 6000) == BM_HOLD, "brief: a guest without the video holds on the first part until the host is there");
    Check(v.Take(St(31, 2, 2, 2, 0, VS_ENDED, 8, 0)) && BriefDecide(&v, 2, 8, 0, 6100) == BM_HOLD, "brief: the host reaches it: both there");
    Check(v.Take(St(31, 2, 3, 4, 0, VS_ENDED, 25, -1)) && BriefDecide(&v, 2, 8, 0, 6200) == BM_NONE &&
              BriefDecide(&v, 2, 8, 0, 6600) == BM_NEXT, "brief: the host moves on: the guest steps after it");
    // the clock of a guest holding on its page: short of the next element of a part that runs by the clock
    Check(HoldClock(8, 0, 1000, 5000) == 3499, "hold: the players' part: never 2500 ms past its start");
    Check(HoldClock(14, 2, 1000, 9000) == 8499 && HoldClock(14, 2, 1000, 8000) == 8000, "hold: element 2: up to its own end only");
    Check(HoldClock(14, -1, 1000, 9000) == 9000 && HoldClock(13, 0, 1000, 9000) == 9000 && HoldClock(28, 0, 1000, 9000) == 9000,
          "hold: no element yet, a part's set-up and the video: the clock is not touched");
    for ( int stg : {8, 11, 14, 17, 20, 23, 26} )
        Check(ClockedStage(stg), "hold: every running part follows the clock");
    for ( int stg : {4, 5, 6, 7, 9, 10, 12, 27, 28, 29} )
        Check(!ClockedStage(stg), "hold: the other stages do not");
    // REWIND: the first part, never stage 29 (no such part: the briefing stood still there)
    Check(RewindStage(14) == 7 && RewindStage(7) == 7 && RewindStage(27) == 7, "rewind: from any part to the first part");
    Check(RewindStage(5) == -1 && RewindStage(28) == -1 && RewindStage(4) == -1, "rewind: the zoom, the video, the loading: left as they are");
    Check(RewindStage(29) == -1, "rewind: stage 29 is never a target");
    // after REWIND both count from the first part again and the guest follows the host past it
    PageCounter hp, gp;
    hp.Reset();
    gp.Reset();
    const int after[][2] = {{7, -1}, {8, -1}, {8, 0}, {9, 0}, {25, 0}, {26, -1}, {26, 0}};
    for ( const auto &p : after )
    {
        hp.Observe(p[0], p[1]);
        gp.Observe(p[0], p[1]);
    }
    Check(hp.count == gp.count && hp.count == 6 && hp.stage == 26 && hp.element == 0, "rewind: the pages after REWIND counted alike");
    // a newer open's state while the old one shows: held for the new open (the old briefing is replaced)
    Check(f.Take(St(12, 3, 1, 0, 0)), "brief: the next open's state taken for it");
    Check(f.openSerial == 12 && f.restartsApplied == 0, "brief: the next open starts afresh");
    BriefFollow g;
    g.Begin(20, 4);
    Check(!g.Take(St(20, 5, 1, 0, 0)), "brief: a state for another selection changes nothing");

    // the page count: the same changes counted on both computers, the loop of parts included
    PageCounter host, guest;
    const int seq[][2] = {{4, -1}, {5, -1}, {7, -1}, {8, 0}, {8, 1}, {9, -1}, {25, -1}, {26, 0}, {27, -1}, {10, -1}, {8, 0}};
    for ( const auto &p : seq )
        host.Observe(p[0], p[1]);
    for ( const auto &p : seq )
    {
        guest.Observe(p[0], p[1]);
        guest.Observe(p[0], p[1]);   // the guest sees each page for several frames
    }
    Check(host.count == guest.count && host.count == 8, "pages: the same pages counted alike, the loop back to the players counts on");
    host.Reset();
    Check(host.Observe(5, -1) == 0, "pages: the stages before the first part count nothing");
}

// Pointers between a host on the Reforged menu style (the picture beside the co-op controls) and a guest on the 1998
// style (the picture fills the screen), both ways: a pointer drawn on the other computer lies over the same mask pixel,
// or its neighbour (one screen pixel of the smaller picture covers more than one mask pixel)
static void PointerAcrossStyles()
{
    struct Pic { int x, y, w, h; };
    const Pic reforged = {243, 28, 397, 392};   // 640x480 logical: sidebar 38 %, title band, notes band
    const Pic reforgedWide = {364, 28, 596, 472};   // a 16:9 host (960x540)
    const Pic classic = {0, 0, 640, 480};
    const int mw = 640, mh = 480;
    bool allNear = true, allIn = true, offOut = true;
    const Pic *from[] = {&reforged, &classic, &reforgedWide, &classic};
    const Pic *to[] = {&classic, &reforged, &classic, &reforgedWide};
    for ( int k = 0; k < 4; k++ )
    {
        const Pic &a = *from[k], &b = *to[k];
        for ( int sy = a.y - 2; sy < a.y + a.h + 2; sy += 3 )
            for ( int sx = a.x - 2; sx < a.x + a.w + 2; sx += 3 )
            {
                uint16_t nx = 0, ny = 0;
                const bool in = PointerToNorm(sx, sy, a.x, a.y, a.w, a.h, true, &nx, &ny);
                int amx, amy;
                const bool onMask = CampaignUI::MaskAt(sx, sy, a.x, a.y, a.w, a.h, mw, mh, &amx, &amy);
                if ( in != onMask )
                    allIn = false;   // the pointer is shared exactly where this computer's clicks pick
                if ( !in )
                {
                    if ( nx || ny )
                        offOut = false;
                    continue;
                }
                int bx, by, bmx, bmy;
                NormToScreen(nx, ny, b.x, b.y, b.w, b.h, &bx, &by);
                if ( !CampaignUI::MaskAt(bx, by, b.x, b.y, b.w, b.h, mw, mh, &bmx, &bmy) )
                {
                    allNear = false;
                    continue;
                }
                // the mask pixels this screen pixel covers on the sender's picture, widened by one
                const int lox = amx - 1, hix = (int)((int64_t)(sx - a.x + 1) * mw / a.w) + 1;
                const int loy = amy - 1, hiy = (int)((int64_t)(sy - a.y + 1) * mh / a.h) + 1;
                const int spanx = (b.w < mw ? mw / b.w + 1 : 0), spany = (b.h < mh ? mh / b.h + 1 : 0);
                if ( bmx < lox - spanx || bmx > hix + spanx || bmy < loy - spany || bmy > hiy + spany )
                    allNear = false;
            }
    }
    Check(allIn, "a pointer is shared exactly where it would pick on its own picture");
    Check(offOut, "off the picture: nothing sent");
    Check(allNear, "Reforged host and 1998 guest (and back): the pointer lies over the same map spot");
    // the corners land on the corners
    uint16_t nx, ny;
    int bx, by;
    Check(PointerToNorm(reforged.x, reforged.y, reforged.x, reforged.y, reforged.w, reforged.h, true, &nx, &ny) && nx == 0 && ny == 0,
          "top left corner");
    NormToScreen(nx, ny, classic.x, classic.y, classic.w, classic.h, &bx, &by);
    Check(bx == 0 && by == 0, "top left on the 1998 picture");
    Check(PointerToNorm(reforged.x + reforged.w - 1, reforged.y + reforged.h - 1, reforged.x, reforged.y, reforged.w, reforged.h, true,
                        &nx, &ny) && nx == 65535 && ny == 65535, "bottom right corner");
    NormToScreen(nx, ny, classic.x, classic.y, classic.w, classic.h, &bx, &by);
    Check(bx == 639 && by == 479, "bottom right on the 1998 picture");
    NormToScreen(65535, 65535, reforged.x, reforged.y, reforged.w, reforged.h, &bx, &by);
    Check(bx == reforged.x + reforged.w - 1 && by == reforged.y + reforged.h - 1, "bottom right on the Reforged picture");
    // the system pointer outside the window: not shared, whatever the position says
    Check(!PointerToNorm(300, 200, reforged.x, reforged.y, reforged.w, reforged.h, false, &nx, &ny) && !nx && !ny,
          "pointer outside the window: not on the map");
    // the sidebar and the notes band are off the picture
    Check(!PointerToNorm(reforged.x - 1, 200, reforged.x, reforged.y, reforged.w, reforged.h, true, &nx, &ny), "the sidebar");
    Check(!PointerToNorm(400, reforged.y + reforged.h, reforged.x, reforged.y, reforged.w, reforged.h, true, &nx, &ny), "the notes");
}

int main()
{
    MapCodec();
    TakeRules();
    PointerAcrossStyles();
    Campaign();
    Clicks();
    Normalise();
    PointerCodec();
    PointerRules();
    LayoutRules();
    Staging();
    PointerOrder();
    Brief();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
