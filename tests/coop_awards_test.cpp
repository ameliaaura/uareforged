// End-of-mission co-op awards (src/coop_awards.h): one, two and four players, ties broken by seat and then by
// participant, a shared top, zero kills, nobody fighting, a player who left during the mission, the "other players"
// row, a seat used by two participants, the title order and limits, the same answer for an END summary and its full
// report (through the report's own encode / decode), and the same answer for the same report every time.
// No SDL, no engine.
//   c++ -std=c++14 -Wall -Isrc tests/coop_awards_test.cpp src/coop_awards.cpp src/coop_report.cpp src/kill_credit.cpp -o coop_awards_test
#include "coop_awards.h"

#include <cstdio>
#include <set>
#include <string>
#include <vector>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

using namespace CoopAwards;
using CoopReport::Report;
using CoopReport::Row;

static Row P(uint8_t slot, uint32_t participant, uint32_t kills, uint32_t losses, std::vector<std::pair<uint16_t, uint16_t>> types = {},
             bool left = false)
{
    Row w;
    w.slot = slot;
    w.participant = participant;
    w.name = "P" + std::to_string(participant);
    w.kills = kills;
    w.losses = losses;
    w.left = left;
    for ( const auto &t : types )
    {
        CoopReport::TypeCount c;
        c.type = t.first;
        c.count = t.second;
        w.types.push_back(c);
    }
    return w;
}

static Report R(std::vector<Row> rows)
{
    Report r;
    r.rows = rows;
    return r;
}

static std::string Text(const std::vector<Award> &v, const Report &r)
{
    std::string s;
    for ( const Award &a : v )
        s += (s.empty() ? "" : "; ") + LogText(a, r);
    return s;
}

static bool Has(const std::vector<Award> &v, uint8_t title, int row = -2)
{
    for ( const Award &a : v )
        if ( a.title == title && (row == -2 || a.row[0] == row || a.row[1] == row) )
            return true;
    return false;
}

// the rules every answer keeps: at most four and at most one per player, no title twice, named rows are players
static void Rules(const std::vector<Award> &v, const Report &r, const std::string &what)
{
    int players = 0;
    for ( const Row &w : r.rows )
        players += w.slot != KillCredit::kNoSlot && w.participant != 0;
    Check((int)v.size() <= kMaxAwards && (int)v.size() <= players, what + ": at most min(4, players) titles");
    std::set<int> titles, named;
    for ( const Award &a : v )
    {
        Check(a.title < T_COUNT && titles.insert(a.title).second, what + ": no title twice");
        for ( int k = 0; k < 2; k++ )
            if ( a.row[k] >= 0 )
            {
                Check(a.row[k] < (int)r.rows.size() && r.rows[a.row[k]].slot != KillCredit::kNoSlot, what + ": a named row is a player");
                Check(named.insert(a.row[k]).second, what + ": one title per player");
            }
    }
}

static void Nobody()
{
    Check(Choose(Report()).empty(), "no rows: no titles");
    const Report r = R({P(0, 1, 0, 0), P(1, 2, 0, 0)});
    Check(Choose(r).empty(), "nobody fought: no titles");
    // the station's own forces killed, the players did nothing: still nobody's titles
    Report f = r;
    f.forces = 40;
    Check(Choose(f).empty(), "only the station's forces fought: no titles");
}

static void OnePlayer()
{
    const Report r = R({P(0, 1, 5, 0)});
    const std::vector<Award> v = Choose(r);
    Rules(v, r, "one player");
    Check(v.size() == 1 && v[0].title == T_TOP_GUN && v[0].row[0] == 0 && v[0].value == 5, "one player: top gun only (" + Text(v, r) + ")");
}

static void TwoPlayers()
{
    {
        const Report r = R({P(0, 1, 12, 0), P(1, 2, 4, 0)});
        const std::vector<Award> v = Choose(r);
        Rules(v, r, "two clean players");
        Check(v.size() == 2 && v[0].title == T_TOP_GUN && v[0].row[0] == 0 && v[1].title == T_CLEAN_MISSION,
              "two players, nobody lost a vehicle: top gun and the crew's clean mission (" + Text(v, r) + ")");
    }
    {
        const Report r = R({P(0, 1, 3, 2), P(1, 2, 9, 0)});
        const std::vector<Award> v = Choose(r);
        Rules(v, r, "two players");
        Check(v.size() == 2 && v[0].title == T_TOP_GUN && v[0].row[0] == 1 && v[1].title == T_WINGMAN && v[1].row[0] == 0,
              "two players: top gun to the guest, wingman to the host (" + Text(v, r) + ")");
    }
    {
        // the same kills at the top: shared, both named, lower seat first
        const Report r = R({P(1, 7, 6, 1), P(0, 3, 6, 4)});
        const std::vector<Award> v = Choose(r);
        Rules(v, r, "tie");
        Check(v.size() == 1 && v[0].title == T_NECK_AND_NECK && v[0].row[0] == 1 && v[0].row[1] == 0 && v[0].value == 6,
              "a tie at the top: neck and neck, the lower seat named first (" + Text(v, r) + ")");
    }
    {
        // a tie at one kill is not worth a shared title: the lower seat is top gun
        const Report r = R({P(1, 2, 1, 0), P(0, 1, 1, 1)});
        const std::vector<Award> v = Choose(r);
        Rules(v, r, "tie at one");
        Check(!v.empty() && v[0].title == T_TOP_GUN && v[0].row[0] == 1, "a tie at one kill: top gun to seat 0 (" + Text(v, r) + ")");
        Check(Has(v, T_IRON_HULL, 0), "... and iron hull to seat 1, who lost nothing");
    }
    {
        // zero kills for one player, who lost vehicles: no teasing title for them
        const Report r = R({P(0, 1, 8, 1), P(1, 2, 0, 5)});
        const std::vector<Award> v = Choose(r);
        Rules(v, r, "zero kills");
        Check(!Has(v, T_SCRAP_COLLECTOR) && !Has(v, T_TOP_GUN, 1), "a player with no kill and five losses is not singled out (" + Text(v, r) + ")");
        Check(Has(v, T_TOP_GUN, 0) && Has(v, T_SHARPSHOOTER, 0) == false, "top gun takes the host's one title");
    }
    {
        // every player at zero kills, but vehicles were lost: no title names anybody for losing
        const Report r = R({P(0, 1, 0, 3), P(1, 2, 0, 4)});
        const std::vector<Award> v = Choose(r);
        Check(v.empty(), "no kills at all: nothing to award (" + Text(v, r) + ")");
    }
}

static void FourPlayers()
{
    const uint16_t S = kStationType | 5;   // as the recorder stores a station: 0x8000 | its vehicle id
    const Report r = R({P(0, 1, 23, 6, {{1, 10}, {2, 8}, {3, 5}}), P(1, 2, 11, 0, {{1, 11}}), P(2, 3, 9, 2, {{S, 1}, {4, 8}}),
                        P(3, 4, 4, 5, {{1, 2}, {2, 1}, {5, 1}})});
    const std::vector<Award> v = Choose(r);
    Rules(v, r, "four players");
    Check(v.size() == 4, "four players: four titles (" + Text(v, r) + ")");
    Check(Has(v, T_TOP_GUN, 0), "top gun: seat 0 (23 kills)");
    Check(Has(v, T_STATION_BREAKER, 2), "station breaker: seat 2 (a Host Station)");
    Check(Has(v, T_IRON_HULL, 1), "iron hull: seat 1 (11 kills, nothing lost)");
    Check(Has(v, T_WINGMAN, 3) && !Has(v, T_SCRAP_COLLECTOR), "wingman: seat 3 (four kills); the scrap title is not needed");
    Check(!Has(v, T_CLEAN_MISSION), "vehicles were lost: no clean mission");
    // the same report again: the same answer
    Check(Text(Choose(r), r) == Text(v, r), "the same report: the same titles");

    // all-rounder: three kinds of enemy, once wingman has gone to someone else
    const Report k = R({P(0, 1, 20, 5), P(1, 2, 10, 5), P(2, 3, 8, 8), P(3, 4, 5, 6, {{1, 2}, {2, 2}, {7, 1}})});
    const std::vector<Award> z = Choose(k);
    Rules(z, k, "all-rounder");
    Check(Has(z, T_TOP_GUN, 0) && Has(z, T_SHARPSHOOTER, 1) && Has(z, T_WINGMAN, 2) && Has(z, T_ALL_ROUNDER, 3) && z.back().value == 3,
          "top gun, sharpshooter, wingman, all-rounder (" + Text(z, k) + ")");

    // a gentle joke for a player who scored and lost a lot, when the earlier titles left room
    const Report s = R({P(0, 1, 30, 0), P(1, 2, 2, 7), P(2, 3, 0, 0), P(3, 4, 0, 0)});
    const std::vector<Award> w = Choose(s);
    Rules(w, s, "scrap");
    Check(Has(w, T_TOP_GUN, 0) && Has(w, T_WINGMAN, 1) && !Has(w, T_SCRAP_COLLECTOR), "wingman comes before the joke (" + Text(w, s) + ")");
    const Report t = R({P(0, 1, 30, 0), P(1, 2, 1, 7), P(2, 3, 3, 2), P(3, 4, 0, 0)});
    const std::vector<Award> x = Choose(t);
    Check(Has(x, T_WINGMAN, 2) && Has(x, T_SCRAP_COLLECTOR, 1) && x.back().value == 7,
          "scrap collector: one kill, seven vehicles, once wingman went to seat 2 (" + Text(x, t) + ")");
    Check(x.size() == 3, "the one who did nothing gets nothing");

    // four-way tie on kills: neck and neck names seats 0 and 1, the others get what is left
    const Report u = R({P(3, 4, 5, 0), P(2, 3, 5, 1), P(1, 2, 5, 0), P(0, 1, 5, 2)});
    const std::vector<Award> y = Choose(u);
    Rules(y, u, "four-way tie");
    Check(!y.empty() && y[0].title == T_NECK_AND_NECK && y[0].row[0] == 3 && y[0].row[1] == 2,
          "four-way tie: seats 0 and 1 share the top (" + Text(y, u) + ")");
    Check(Has(y, T_IRON_HULL, 0), "... iron hull to seat 3 (nothing lost, higher seat than nobody)");
    Check(Has(y, T_SHARPSHOOTER, 1), "... sharpshooter to seat 2 (five for one)");
}

static void SeatsAndLeavers()
{
    // a seat used by two participants: the lower participant wins a tie on the same seat
    const Report r = R({P(1, 9, 4, 0), P(1, 5, 4, 0), P(0, 1, 0, 1)});
    const std::vector<Award> v = Choose(r);
    Rules(v, r, "seat reused");
    Check(!v.empty() && v[0].title == T_NECK_AND_NECK && v[0].row[0] == 1 && v[0].row[1] == 0,
          "the same seat twice: the lower participant first (" + Text(v, r) + ")");

    // a player who left during the mission keeps what they did
    const Report l = R({P(0, 1, 3, 1), P(2, 3, 14, 0, {}, true)});
    const std::vector<Award> w = Choose(l);
    Rules(w, l, "left");
    Check(Has(w, T_TOP_GUN, 1), "a player who left can still be top gun (" + Text(w, l) + ")");

    // the "other players" row is counted for nothing and never named
    Row other = P(KillCredit::kNoSlot, 0, 99, 0);
    other.name.clear();
    const Report o = R({P(0, 1, 2, 0), P(1, 2, 1, 1), other});
    const std::vector<Award> x = Choose(o);
    Rules(x, o, "others");
    Check(Has(x, T_TOP_GUN, 0), "the other players' row never wins (" + Text(x, o) + ")");
}

static void SummaryAndFull()
{
    // a summary and its full report give the same titles: built by the report itself, both through encode / decode
    KillCredit::Tally tally;
    tally.NoteParticipant(1, 0, "HOST", true);
    tally.NoteParticipant(2, 1, "GUEST", true);
    tally.NoteParticipant(3, 2, "THIRD", false);
    KillCredit::Origin host, guest;
    host.cls = guest.cls = KillCredit::C_PLAYER;
    host.slot = 0;
    host.participant = 1;
    guest.slot = 1;
    guest.participant = 2;
    for ( int i = 0; i < 7; i++ )
        tally.NoteKill(host, (uint16_t)(1 + i % 3));
    for ( int i = 0; i < 7; i++ )
        tally.NoteKill(guest, 2);
    tally.NoteKill(guest, (uint16_t)(kStationType | 5));   // a station with vehicle id 5, as the recorder stores it
    tally.NoteLoss(1, 0);
    std::array<CoopReport::OwnerStats, 8> stats{};
    const Report full = CoopReport::Build(tally, nullptr, 0, stats, 1, 3, 1, 60000, false);
    const Report sum = CoopReport::SummaryOf(full);
    std::vector<uint8_t> a, b;
    Check(CoopReport::Encode(full, &a) && CoopReport::Encode(sum, &b), "both encode");
    Report fa, sb;
    Check(CoopReport::Decode(a.data(), a.size(), &fa) == CoopReport::E_OK && CoopReport::Decode(b.data(), b.size(), &sb) == CoopReport::E_OK,
          "both decode");
    const std::string tf = Text(Choose(fa), fa), ts = Text(Choose(sb), sb);
    Check(tf == ts && !tf.empty(), "summary and full report: the same titles (" + tf + " | " + ts + ")");
    Check(Has(Choose(fa), T_STATION_BREAKER) || Has(Choose(fa), T_TOP_GUN), "the guest's eight kills with a station are seen");
}

static void Stations()
{
    // a station is stored as 0x8000 | its vehicle id; any such id counts, the catch-all 0xFFFF does not
    Check(IsStationType(0x8000) && IsStationType(0x8005) && IsStationType(0x80FF), "tagged station ids are stations");
    Check(!IsStationType(CoopReport::kOtherTypes) && !IsStationType(5) && !IsStationType(0x7FFF), "the catch-all and vehicles are not");
    const Report r = R({P(0, 1, 3, 0), P(1, 2, 1, 1, {{0x8005, 1}})});
    const std::vector<Award> v = Choose(r);
    Rules(v, r, "station 0x8005");
    Check(Has(v, T_STATION_BREAKER, 1) && v.back().value == 1, "a station with vehicle id 5 earns station breaker (" + Text(v, r) + ")");
    // two stations of different ids add up
    const Report two = R({P(0, 1, 9, 0), P(1, 2, 2, 1, {{0x8003, 1}, {0x8011, 1}})});
    const std::vector<Award> w = Choose(two);
    Check(Has(w, T_STATION_BREAKER, 1) && w.back().value == 2, "two different stations: station breaker, two (" + Text(w, two) + ")");
    // the catch-all bucket is never a station
    const Report c = R({P(0, 1, 3, 0), P(1, 2, 1, 1, {{CoopReport::kOtherTypes, 1}})});
    const std::vector<Award> x = Choose(c);
    Check(!Has(x, T_STATION_BREAKER), "the catch-all bucket earns no station breaker (" + Text(x, c) + ")");
}

static void RatiosAndWingman()
{
    // seat 2 is top gun; seat 1 (5:2 = 2.5) beats seat 0 (4:2 = 2) for sharpshooter, though both round down to 2
    const Report r = R({P(0, 1, 4, 2), P(1, 2, 5, 2), P(2, 3, 7, 0)});
    const std::vector<Award> v = Choose(r);
    Rules(v, r, "ratio");
    Check(Has(v, T_TOP_GUN, 2) && Has(v, T_SHARPSHOOTER, 1), "sharpshooter: 5:2 beats 4:2 (" + Text(v, r) + ")");
    for ( const Award &a : v )
        if ( a.title == T_SHARPSHOOTER )
            Check(a.value == 2, "the ratio shown is rounded down: 2");
    // an exact tie still goes to the lower seat: 6:3 and 4:2
    const Report t = R({P(0, 1, 6, 3), P(1, 2, 4, 2), P(2, 3, 9, 0)});
    const std::vector<Award> u = Choose(t);
    Check(Has(u, T_SHARPSHOOTER, 0), "the same ratio: the lower seat (" + Text(u, t) + ")");
    // large figures do not overflow the comparison
    const Report big = R({P(0, 1, 4000000000u, 1999999999u), P(1, 2, 3999999999u, 1999999998u), P(2, 3, 4100000000u, 0)});
    const std::vector<Award> b = Choose(big);
    Check(Has(b, T_SHARPSHOOTER, 1), "large figures compared exactly (" + Text(b, big) + ")");
    // just under two for every loss: not a sharpshooter
    const Report under = R({P(0, 1, 9, 0), P(1, 2, 3, 2)});
    Check(!Has(Choose(under), T_SHARPSHOOTER), "3:2 is under two for every loss");

    // wingman's minimum is one kill: three and one, both with two losses
    const Report w = R({P(0, 1, 3, 2), P(1, 2, 1, 2)});
    const std::vector<Award> x = Choose(w);
    Rules(x, w, "wingman at one");
    Check(Has(x, T_TOP_GUN, 0) && Has(x, T_WINGMAN, 1) && x.back().value == 1, "wingman with one kill (" + Text(x, w) + ")");
    // no kill, no wingman
    const Report z = R({P(0, 1, 3, 2), P(1, 2, 0, 2)});
    Check(!Has(Choose(z), T_WINGMAN), "no kill: no wingman");
}

// the debriefing's awards in turns when they do not all fit under the table
static void Paging()
{
    const std::vector<int> four2 = {2, 2, 2, 2};
    Page p = PageAt(four2, 8, 0);
    Check(p.pages == 1 && p.first == 0 && p.end == 4, "eight rows for four two-row awards: one page, all of them");
    p = PageAt(four2, 20, 123456);
    Check(p.pages == 1 && p.first == 0 && p.end == 4, "more room: still one page at any time");
    // the review's case: four players, two-row difficulty, four two-row awards, room for five rows
    for ( int room = 1; room <= 9; room++ )
    {
        std::set<int> seen;
        int pages = -1;
        for ( uint32_t t = 0; t < 10 * kPageMs; t += kPageMs / 2 )
        {
            p = PageAt(four2, room, t);
            Check(pages < 0 || pages == p.pages, "the page count does not change over time");
            pages = p.pages;
            int rows = 0;
            for ( int i = p.first; i < p.end; i++ )
            {
                rows += four2[i];
                seen.insert(i);
            }
            Check(p.end > p.first, "every page shows at least one award");
            Check(rows <= room || p.end - p.first == 1, "a page fits its room (or is one award, cut to the room)");
        }
        Check(seen.size() == 4, "room " + std::to_string(room) + ": every award is seen within the cycle");
    }
    p = PageAt(four2, 5, 0);
    Check(p.pages == 2 && p.first == 0 && p.end == 2, "room for five rows: first page, awards 1 and 2");
    p = PageAt(four2, 5, kPageMs);
    Check(p.page == 1 && p.first == 2 && p.end == 4, "... then awards 3 and 4 after four seconds");
    p = PageAt(four2, 5, 2 * kPageMs + 10);
    Check(p.page == 0 && p.first == 0, "... then the first page again");
    // mixed heights keep their order; whole awards only
    const std::vector<int> mixed = {1, 2, 1, 2};
    p = PageAt(mixed, 3, 0);
    Check(p.pages == 2 && p.first == 0 && p.end == 2, "1+2 rows fill a three-row room");
    p = PageAt(mixed, 3, kPageMs);
    Check(p.first == 2 && p.end == 4, "then 1+2 again");
    // an award taller than the room: a page of its own
    p = PageAt(four2, 1, 3 * kPageMs);
    Check(p.pages == 4 && p.first == 3 && p.end == 4, "one row of room: each award on its own page");
    // nothing fits / nothing to show
    Check(PageAt(four2, 0, 0).pages == 0 && PageAt(four2, -3, 0).pages == 0, "no room: no page");
    Check(PageAt(std::vector<int>(), 5, 0).pages == 0, "no awards: no page");
}

int main()
{
    Paging();
    Nobody();
    OnePlayer();
    TwoPlayers();
    FourPlayers();
    SeatsAndLeavers();
    SummaryAndFull();
    Stations();
    RatiosAndWingman();
    printf("coop_awards_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
