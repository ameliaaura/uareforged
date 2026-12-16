// The shared mission report (src/coop_report.h): the model built from a tally and a history, the encode / decode pair
// with its limits (one to four players, 9, 24 and 30 participants, a participant in two seats, a long history past the
// cap, more kills than the credit cap, the END summary alone), every truncation, one byte extra, garbage, wrong magic
// and version, frame times past the host's end, each rule Decode checks; the guest's presentation (repeats after a
// report is shown, another mission, the announced key, a summary then its full report), the wall-clock wait with a
// late report, and the replay cursor (the same timing as the engine's replay, a bounded amount of work per frame).
// No SDL, no engine.
//   c++ -std=c++14 -Wall -Isrc tests/coop_report_test.cpp src/coop_report.cpp src/kill_credit.cpp -o coop_report_test
#include "coop_report.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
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

using namespace CoopReport;
using KillCredit::Origin;
using KillCredit::Shooter;
using KillCredit::Tally;

// ---- a history as the engine writes it (src/world/history.h) ----
struct Hist
{
    std::vector<uint8_t> b;
    void U32(uint32_t v) { for ( int i = 0; i < 4; i++ ) b.push_back((uint8_t)(v >> (8 * i))); }
    void U16(uint16_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
    void Frame(uint32_t t) { b.push_back(1); U32(t); }
    void Conq(uint8_t x, uint8_t y, uint8_t o) { b.push_back(2); b.push_back(x); b.push_back(y); b.push_back(o); }
    void Kill(uint8_t victim, uint8_t killer, uint16_t vp) { b.push_back(3); b.push_back((uint8_t)((killer << 3) | victim)); U16(vp); b.push_back(10); b.push_back(20); }
    void Create(uint8_t o, uint16_t vp) { b.push_back(4); b.push_back(o); U16(vp); b.push_back(1); b.push_back(2); }
    void Power(uint8_t x, uint8_t y, uint8_t o) { b.push_back(6); b.push_back(x); b.push_back(y); b.push_back(o); }
    void Upgrade(uint8_t o, uint8_t kind, uint16_t v, uint16_t w, uint16_t bl) { b.push_back(7); b.push_back(3); b.push_back(4); b.push_back(o); b.push_back(kind); b.push_back(0); U16(v); U16(w); U16(bl); }
};

static Shooter Host()
{
    Shooter s;
    s.present = true;
    s.ours = true;
    s.hostDrives = true;
    s.hostParticipant = 1;
    return s;
}
static Shooter Guest(int slot, uint32_t p)
{
    Shooter s;
    s.present = true;
    s.ours = true;
    s.leaseSlot = slot;
    s.leaseParticipant = p;
    return s;
}
static Origin Kill(const Shooter &s) { return KillCredit::Resolve(KillCredit::Victim(), KillCredit::OriginOf(s, KillCredit::K_PROJECTILE)); }

static std::array<OwnerStats, 8> Stats()
{
    std::array<OwnerStats, 8> s;
    s[1].v[0] = 5; s[1].v[1] = 3; s[1].v[4] = 1234; s[1].v[3] = 2; s[1].v[6] = 1;
    s[2].v[0] = 1; s[2].v[4] = 10;
    return s;
}

static const uint32_t kEnd = 9000;   // the host's end: later than the last frame (players waited before it ended)

// a mission: host 2 kills, guest (seat 2) 2, forces 1, an enemy kill; guests with no kill (players >= 3); history
// with frames, conquest, upgrade
static void Mission(Tally *l, Hist *h, int players)
{
    l->Reset();
    l->NoteParticipant(1, 0, "HOSTMINI", true);
    if ( players >= 2 )
        l->NoteParticipant(2, 1, "GUESTMAC", true);
    for ( int p = 2; p < players; p++ )
        l->NoteParticipant((uint32_t)p + 1, (uint8_t)p, "", true);   // a guest that never fires
    h->Frame(0);
    h->Create(1, 5);
    h->Frame(1000);
    h->Conq(3, 4, 1);
    h->Kill(2, 1, 7); l->NoteKill(Kill(Host()), 7);
    h->Kill(2, 1, 7); l->NoteKill(Kill(Guest(1, 2)), 7);
    h->Frame(2500);
    h->Kill(2, 1, 0x8000 | 57); l->NoteKill(Kill(Guest(1, 2)), 0x8000 | 57);
    h->Kill(2, 1, 8); l->NoteKill(Kill(Host()), 8);
    h->Kill(2, 1, 9); { Shooter ai = Host(); ai.hostDrives = false; l->NoteKill(Kill(ai), 9); }
    h->Kill(1, 2, 5); { Shooter en; en.present = true; l->NoteKill(Kill(en), 5); }
    h->Power(3, 4, 1);
    h->Upgrade(1, 1, 5, 12, 0);
    h->Frame(4000);
    l->NoteLoss(2, 1);
}

static void Model()
{
    for ( int players = 1; players <= 4; players++ )
    {
        Tally l;
        Hist h;
        Mission(&l, &h, players);
        Report r = Build(l, h.b.data(), h.b.size(), Stats(), 1, 12, 77, kEnd, false);
        Check(r.flags == F_HISTORY, "history in, nothing partial");
        Check(r.level == 12 && r.mission == 77 && r.stationOwner == 1 && r.endTimeMs == kEnd,
              "header fields; the playing time is the host's end (9 s), not the last event (4 s)");
        Check(r.totalKills == 6 && r.credits.size() == 6, "one credit per history kill record");
        const size_t rows = players == 1 ? 2 : (size_t)players;   // (one player: the guest's kill still makes its row)
        Check(r.rows.size() == rows, "a row per participant of the roster, also those without a kill");
        Check(r.rows[0].name == "HOSTMINI" && r.rows[0].kills == 2 && r.rows[0].slot == 0, "host row: 2 kills");
        Check(r.rows[1].kills == 2 && r.rows[1].losses == 1 && r.rows[1].participant == 2, "guest row: 2 kills, 1 loss");
        Check(r.rows[1].types.size() == 2, "guest's kills by type (two types)");
        if ( players >= 3 )
            Check(r.rows[2].kills == 0 && r.rows[2].participant == 3, "a guest with no kill: its row with 0");
        Check(r.forces == 1 && r.cascade == 0 && r.friendly == 0, "team 1");
        Check(r.credits[0] == 0 && r.credits[1] == 1 && r.credits[4] == KillCredit::kCreditForces &&
                  r.credits[5] == KillCredit::kCreditNobody,
              "credits follow the history's kill order");
        Check(r.stats[1].v[4] == 1234 && r.stats[1].v[1] == 3, "the host's final stats");
        std::vector<uint8_t> enc;
        Check(Encode(r, &enc), "encodes");
        Check(enc.size() <= kMaxBytes, "within the size limit");
        Report d;
        Check(Decode(enc.data(), enc.size(), &d) == E_OK, "decodes");
        std::vector<uint8_t> again;
        Check(Encode(d, &again) && again == enc, "decode then encode: the same bytes");
        Check(d.rows.size() == r.rows.size() && d.history == h.b && d.credits == r.credits && d.endTimeMs == kEnd,
              "the decoded report is the built one");

        // the END summary alone
        Report s = Build(l, h.b.data(), h.b.size(), Stats(), 1, 12, 77, kEnd, true);
        Check((s.flags & F_SUMMARY) && s.credits.empty() && s.history.empty() && s.totalKills == 6 && s.endTimeMs == kEnd,
              "the END summary: totals and end time, no credits, no history");
        std::vector<uint8_t> se;
        Report sd;
        Check(Encode(s, &se) && Decode(se.data(), se.size(), &sd) == E_OK && se.size() < 700,
              "the summary encodes small and decodes");
        Check(SameTotals(sd, d), "summary and full report tell the same totals");
        Check(SameTotals(SummaryOf(d), d), "SummaryOf a full report");
    }

    // a participant departed during the mission: its row is kept and marked
    {
        Tally l;
        Hist h;
        Mission(&l, &h, 2);
        l.NoteParticipant(2, 1, "", false);
        Report r = Build(l, h.b.data(), h.b.size(), Stats(), 1, 12, 77, kEnd, false);
        std::vector<uint8_t> e;
        Report d;
        Check(r.rows.size() == 2 && r.rows[1].left && r.rows[1].kills == 2 && Encode(r, &e) && Decode(e.data(), e.size(), &d) == E_OK &&
                  d.rows[1].left,
              "a guest who left: its row, its kills, marked left (through the codec)");
    }
    // the same participant in two seats: one row
    {
        Tally l;
        Hist h;
        h.Frame(0);
        l.NoteParticipant(5, 1, "Echo", true);
        h.Kill(2, 1, 3); l.NoteKill(Kill(Guest(1, 5)), 3);
        l.NoteParticipant(5, 1, "", false);
        l.NoteParticipant(5, 2, "", true);
        h.Kill(2, 1, 3); l.NoteKill(Kill(Guest(2, 5)), 3);
        Report r = Build(l, h.b.data(), h.b.size(), Stats(), 1, 3, 1, 100, false);
        Check(r.rows.size() == 1 && r.rows[0].participant == 5 && r.rows[0].kills == 2 && r.rows[0].slot == 2 && !r.rows[0].left &&
                  r.credits[0] == 0 && r.credits[1] == 0,
              "participant 5 in seat 2 then seat 3: one row of 2 kills, both credits to it");
    }
    // a history holding kills the tally never saw (a mission loaded from a save): those come first, nobody's
    {
        Tally l;
        Hist h;
        h.Frame(10);
        h.Kill(2, 1, 4);
        h.Kill(2, 1, 4);
        h.Kill(2, 1, 4);
        l.NoteKill(Kill(Host()), 4);
        Report r = Build(l, h.b.data(), h.b.size(), Stats(), 1, 3, 1, 100, false);
        Check(r.totalKills == 3 && r.credits[0] == KillCredit::kCreditNobody && r.credits[1] == KillCredit::kCreditNobody &&
                  r.credits[2] == 0,
              "older kills of a loaded history: nobody's; this session's kill at its own ordinal");
        std::vector<uint8_t> e;
        Check(Encode(r, &e), "... and it encodes");
    }
    // a history with a frame after the host's end: left out (it does not check), totals kept
    {
        Tally l;
        Hist h;
        h.Frame(10);
        h.Kill(2, 1, 4);
        l.NoteKill(Kill(Host()), 4);
        h.Frame(5000);
        Report r = Build(l, h.b.data(), h.b.size(), Stats(), 1, 3, 1, 4000, false);
        Check((r.flags & F_HISTORY_CUT) && !(r.flags & F_HISTORY) && r.history.empty() && r.totalKills == 1 && r.rows[0].kills == 1,
              "a history with a frame past the end: left out, totals kept");
        std::vector<uint8_t> e;
        Check(Encode(r, &e), "... and it encodes");
    }
    // a long mission: the history past the cap is left out; more kill records than the credit cap: partial, counts exact
    {
        Tally l;
        Hist h;
        h.Frame(0);
        const uint32_t n = 10000;   // well past 2,048 player kills, as the spec asks
        for ( uint32_t i = 0; i < n; i++ )
        {
            h.Kill(2, 1, (uint16_t)(1 + i % 60));
            l.NoteKill(Kill(i % 3 ? Host() : Guest(1, 2)), (uint16_t)(1 + i % 60));
            if ( i % 50 == 0 )
                h.Frame(i * 10);
        }
        while ( h.b.size() <= kMaxHistory )
            h.Create(1, 2);
        Report r = Build(l, h.b.data(), h.b.size(), Stats(), 1, 70, 5, 200000, false);
        Check((r.flags & F_HISTORY_CUT) && !(r.flags & F_HISTORY), "a history past 192 KiB: left out (summary only)");
        Check((r.flags & F_CREDITS_PARTIAL) && r.credits.size() == kMaxCredits && r.totalKills == n, "credits capped, total exact");
        uint32_t sum = 0;
        for ( const Row &w : r.rows )
            sum += w.kills;
        Check(sum == n, "the rows' kills add up to every kill");
        Check(r.rows[0].types.size() <= (size_t)kMaxTypes, "60 victim types: at most 48 entries (the rest in 'other types')");
        uint32_t typeSum = 0;
        for ( const TypeCount &t : r.rows[0].types )
            typeSum += t.count;
        Check(typeSum == r.rows[0].kills, "... and they add up");
        std::vector<uint8_t> e;
        Check(Encode(r, &e) && e.size() <= kMaxBytes, "encodes within the limit");
        Report d;
        Check(Decode(e.data(), e.size(), &d) == E_OK && d.totalKills == n, "decodes");
    }
    // 9, 24 and 30 participants
    for ( uint32_t n : {9u, 24u, 30u} )
    {
        Tally l;
        Hist h;
        h.Frame(0);
        for ( uint32_t p = 1; p <= n; p++ )
        {
            l.NoteParticipant(p, (uint8_t)(1 + p % 3), "P" + std::to_string(p), p % 4 != 0);
            for ( uint32_t k = 0; k < p; k++ )
            {
                h.Kill(2, 1, 3);
                l.NoteKill(Kill(Guest(1 + (int)(p % 3), p)), 3);
            }
        }
        Report r = Build(l, h.b.data(), h.b.size(), Stats(), 1, 1, 1, 10, false);
        std::vector<uint8_t> e;
        Report d;
        const bool ok = Encode(r, &e) && Decode(e.data(), e.size(), &d) == E_OK;
        if ( n <= 24 )
            Check(ok && d.rows.size() == n && !(d.flags & F_OTHERS) && d.rows[n - 1].kills == n && d.rows[n - 1].name == "P" + std::to_string(n),
                  n == 9 ? "9 participants: 9 rows of their own (encoded, decoded)" : "24 participants: 24 rows of their own");
        else
        {
            uint32_t past = 0;
            for ( uint32_t p = 25; p <= n; p++ )
                past += p;
            Check(ok && d.rows.size() == (size_t)kMaxRows && (d.flags & F_OTHERS) && d.rows[23].kills == 24 &&
                      d.rows.back().kills == past && d.rows.back().participant == 0,
                  "30 participants: 24 rows of their own, then 'other players' with the rest's exact kills");
        }
        // every credit names its participant's row (one byte each, rows 0..24)
        bool credOk = ok;
        size_t at = 0;
        for ( uint32_t p = 1; p <= n && credOk; p++ )
            for ( uint32_t k = 0; k < p; k++, at++ )
                credOk = credOk && d.credits[at] == (p <= 24 ? p - 1 : 24);
        Check(credOk, "the credits name each participant's own row (one byte each)");
    }
    // names
    Check(CleanName("Bad\x01Name\x7F") == "BadName", "control characters dropped");
    Check(CleanName(std::string(40, 'x')).size() == 31, "cut to 31 bytes");
    Check(CleanName("\xD0\x98\xD0\xB3\xD1\x80\xD0\xBE\xD0\xBA") == "\xD0\x98\xD0\xB3\xD1\x80\xD0\xBE\xD0\xBA", "Cyrillic kept");
    Check(CleanName(std::string(15, 'a') + "\xE3\x83\x9B\xE3\x83\x9B\xE3\x83\x9B\xE3\x83\x9B\xE3\x83\x9B\xE3\x83\x9B").size() == 30,
          "cut on a character boundary");
    Check(!NameOk("\xC0\x80") && !NameOk("\xED\xA0\x80") && !NameOk("\xC2\x85") && NameOk("H\xC3\xB4te"),
          "overlong, surrogate and C1 refused; accents fine");
}

// a good encoded report to break
static std::vector<uint8_t> Good(Report *out = nullptr)
{
    Tally l;
    Hist h;
    Mission(&l, &h, 4);
    Report r = Build(l, h.b.data(), h.b.size(), Stats(), 1, 12, 77, kEnd, false);
    if ( out )
        *out = r;
    std::vector<uint8_t> e;
    Encode(r, &e);
    return e;
}

static int Dec(const std::vector<uint8_t> &b)
{
    Report r;
    return Decode(b.data(), b.size(), &r);
}

static void PutU32At(std::vector<uint8_t> *b, size_t at, uint32_t v)
{
    for ( int i = 0; i < 4; i++ )
        (*b)[at + i] = (uint8_t)(v >> (8 * i));
}

static void Codec()
{
    const std::vector<uint8_t> g = Good();
    Check(Dec(g) == E_OK, "the good report decodes");

    // every truncation and one byte extra
    bool allShort = true;
    for ( size_t n = 0; n < g.size(); n++ )
    {
        std::vector<uint8_t> t(g.begin(), g.begin() + n);
        if ( Dec(t) == E_OK )
            allShort = false;
    }
    Check(allShort, "every truncated report is refused");
    std::vector<uint8_t> extra = g;
    extra.push_back(0);
    Check(Dec(extra) == E_LONG, "one byte extra: refused");
    Check(Decode(nullptr, 100, nullptr) == E_SHORT, "no bytes");
    std::vector<uint8_t> huge(kMaxBytes + 1, 0);
    Check(Dec(huge) == E_LONG, "over the size limit: refused before anything else");

    // magic, version, flags, reserved
    std::vector<uint8_t> b = g;
    b[0] ^= 1;
    Check(Dec(b) == E_MAGIC, "wrong magic");
    b = g;
    b[4] = 1;
    Check(Dec(b) == E_VERSION, "wrong version (1, the old layout)");
    b[4] = 3;
    Check(Dec(b) == E_VERSION, "wrong version (3)");
    b = g;
    b[5] |= 0x80;
    Check(Dec(b) == E_FLAGS, "unknown flag");
    b = g;
    b[50] = 1;
    Check(Dec(b) == E_HEADER, "a reserved header byte not 0");
    b = g;
    b[6] = 0;
    Check(Dec(b) != E_OK, "no rows");
    b = g;
    b[6] = 26;
    Check(Dec(b) == E_HEADER, "26 rows");
    b = g;
    b[7] = 0;
    Check(Dec(b) == E_HEADER, "station owner 0");
    b = g;
    b[7] = 8;
    Check(Dec(b) == E_HEADER, "station owner 8");
    b = g;
    b[24] = 0xFF; b[25] = 0xFF;
    Check(Dec(b) == E_HEADER, "a credit count past the cap");
    b = g;
    b[30] = 0x10;   // history bytes far past the cap
    Check(Dec(b) == E_HEADER, "a history length past the cap");
    b = g;
    b[20] += 1;     // one kill more than the history has
    Check(Dec(b) != E_OK, "a kill total the history does not have");
    // frame times against the host's end and the replay range
    b = g;
    PutU32At(&b, 16, 3999);   // the end before the history's last frame (4000)
    Check(Dec(b) == E_HISTORY, "a history frame after the host's end time: refused");
    b = g;
    PutU32At(&b, 16, kMaxReplayMs + 1);
    Check(Dec(b) == E_HEADER, "an end time past the supported replay range: refused");
    b = g;
    PutU32At(&b, 16, 0xFFFFFFFFu);
    Check(Dec(b) == E_HEADER, "an end time of 2^32-1 ms: refused");
    b = g;
    b[64 + 4 * 7 + 4 * 4 + 3] = 0x80;   // owner 1's Score negative
    Check(Dec(b) == E_STATS, "negative stats");

    // rows
    Report r;
    Good(&r);
    const size_t row0 = kHeaderBytes + kStatsBytes;
    b = g;
    b[row0] = 4;    // slot 4
    Check(Dec(b) == E_ROW, "a slot past 3");
    b = g;
    b[row0 + 3] = 2;
    Check(Dec(b) == E_ROW, "a row flag that does not exist");
    b = g;
    b[row0 + 1] = 32;
    Check(Dec(b) == E_NAME, "a name of 32 bytes");
    b = g;
    b[row0 + 2] = kMaxTypes + 1;
    Check(Dec(b) == E_ROW, "too many types");
    b = g;
    b[row0 + 4] = 0; b[row0 + 5] = 0; b[row0 + 6] = 0; b[row0 + 7] = 0;
    Check(Dec(b) == E_ROW, "participant 0 on a player's row");
    b = g;
    b[row0 + 8] += 1;   // kills one more than its types
    Check(Dec(b) == E_ROW, "kills that do not match the types");
    b = g;
    b[row0 + kRowFixed] = 0x01;   // a control character in the host's name
    Check(Dec(b) == E_NAME, "a control character in a name");
    {
        Report d = r;
        d.rows[1].participant = d.rows[0].participant;   // two rows of one participant (other seats)
        std::vector<uint8_t> e;
        Check(!Encode(d, &e), "two rows of one participant: refused (one row per participant)");
        d = r;
        d.rows[0].slot = KillCredit::kNoSlot;
        d.rows[0].participant = 0;
        d.rows[0].name.clear();
        Check(!Encode(d, &e), "'other players' not last: refused");
        d = r;
        d.rows.back().slot = KillCredit::kNoSlot;
        d.rows.back().participant = 0;
        d.rows.back().name.clear();
        d.flags |= F_OTHERS;
        Check(!Encode(d, &e), "'other players' before 24 rows of their own: refused");
    }

    // credits
    {
        Report d = r;
        d.credits[0] = 7;   // a row that does not exist (4 rows)
        std::vector<uint8_t> e;
        Check(!Encode(d, &e), "a credit naming no row: refused");
        d = r;
        d.credits[0] = KillCredit::kCreditForces;   // the host's kill moved to the team: counts no longer add up
        Check(!Encode(d, &e), "credits that do not add up to the rows: refused");
        d = r;
        d.credits[0] = 0x40;
        Check(!Encode(d, &e), "an unknown credit value: refused");
        const size_t creditsAt = g.size() - r.history.size() - r.credits.size();
        b = g;
        b[creditsAt] = 0x30;
        Check(Dec(b) == E_CREDITS, "a credit naming no row (bytes)");
        const size_t histAt = g.size() - r.history.size();
        b = g;
        b[histAt] = 5;   // record type 5 does not exist
        Check(Dec(b) == E_HISTORY, "an unknown history record");
        b = g;
        b[histAt] = 0;
        Check(Dec(b) == E_HISTORY, "history record type 0");
    }
    // a summary that carries detail is not a summary
    {
        Report s = SummaryOf(r);
        std::vector<uint8_t> e;
        Check(Encode(s, &e), "a summary encodes");
        s.credits = r.credits;
        Check(!Encode(s, &e), "a summary with credits: refused");
        s = SummaryOf(r);
        s.flags |= F_HISTORY;
        Check(!Encode(s, &e), "a summary flagged with history: refused");
    }

    // garbage: random bytes, and random corruption of a good report, never crash and never decode to something
    // that breaks a rule (every accepted one encodes back to the same bytes)
    uint32_t seed = 12345;
    auto rnd = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 16) & 0x7FFF; };
    int accepted = 0, roundtrip = 0;
    for ( int i = 0; i < 20000; i++ )
    {
        std::vector<uint8_t> x;
        if ( i % 2 )
        {
            x.resize(rnd() % 600);
            for ( uint8_t &c : x )
                c = (uint8_t)rnd();
            if ( x.size() >= 5 && i % 4 == 1 )
            {
                x[0] = 0x55; x[1] = 0x41; x[2] = 0x4B; x[3] = 0x52; x[4] = kVersion;
            }
        }
        else
        {
            x = g;
            const int flips = 1 + rnd() % 4;
            for ( int k = 0; k < flips; k++ )
                x[rnd() % x.size()] ^= (uint8_t)(1 << (rnd() % 8));
        }
        Report d;
        if ( Decode(x.data(), x.size(), &d) == E_OK )
        {
            accepted++;
            std::vector<uint8_t> e;
            if ( Encode(d, &e) && e == x )
                roundtrip++;
        }
    }
    Check(accepted == roundtrip, "every accepted corrupted report is a valid report (encodes to the same bytes)");
    printf("  garbage: 20000 tries, %d accepted (all valid)\n", accepted);
}

static void History()
{
    Hist h;
    h.Frame(5);
    h.Conq(1, 2, 3);
    h.Kill(1, 2, 3);
    h.Create(1, 4);
    h.Power(1, 1, 1);
    h.Upgrade(1, 7, 1, 2, 3);
    h.Frame(5);
    uint32_t k = 0, last = 0;
    Check(CheckHistory(h.b.data(), h.b.size(), 0, 0, 100, &k, &last) && k == 1 && last == 5, "a history with every record");
    Check(CheckHistory(h.b.data(), 0, 0, 0, 100, &k, &last) && k == 0, "an empty history");
    Check(!CheckHistory(h.b.data(), h.b.size() - 1, 0, 0, 100, &k, &last), "a record cut short");
    Check(CheckHistory(h.b.data(), h.b.size(), 64, 64, 100, &k, &last), "inside a 64x64 map");
    Check(!CheckHistory(h.b.data(), h.b.size(), 2, 2, 100, &k, &last), "a sector outside a 2x2 map");
    Check(!CheckHistory(h.b.data(), h.b.size(), 0, 0, 4, &k, &last), "a frame after the given end");
    Hist far;
    far.Frame(kMaxReplayMs + 1);
    Check(!CheckHistory(far.b.data(), far.b.size(), 0, 0, 0xFFFFFFFFu, &k, &last), "a frame past the supported replay range");
    Hist back;
    back.Frame(10);
    back.Frame(9);
    Check(!CheckHistory(back.b.data(), back.b.size(), 0, 0, 100, &k, &last), "time going back");
    Hist own;
    own.Conq(1, 1, 8);
    Check(!CheckHistory(own.b.data(), own.b.size(), 0, 0, 100, &k, &last), "owner 8");
    Hist up;
    up.Upgrade(1, 8, 0, 0, 0);
    Check(!CheckHistory(up.b.data(), up.b.size(), 0, 0, 100, &k, &last), "upgrade kind 8");
    Hist pad;
    pad.Upgrade(1, 1, 0, 0, 0);
    pad.b[5] = 1;
    Check(!CheckHistory(pad.b.data(), pad.b.size(), 0, 0, 100, &k, &last), "the upgrade's padding byte not 0");
    Hist cr;
    cr.Create(8, 1);
    Check(!CheckHistory(cr.b.data(), cr.b.size(), 0, 0, 100, &k, &last), "a creation by owner 8");
    Check(!strcmp(ErrorName(E_HISTORY), "history") && !strcmp(ErrorName(99), "?"), "error names");
}

static Report Rep(bool summary, uint32_t level = 12, uint32_t mission = 77)
{
    Tally l;
    Hist h;
    Mission(&l, &h, 2);
    return Build(l, h.b.data(), h.b.size(), Stats(), 1, level, mission, kEnd, summary);
}

static void PresentationTests()
{
    // a full report, shown, then repeats
    {
        Presentation p;
        Report r = Rep(false);
        Check(p.Stage(Report(r), 12, 77) == Presentation::STAGED && p.Pending(), "a full report staged");
        Check(!p.Take(13, &r), "another level's debriefing does not take it");
        Report out;
        Check(p.Take(12, &out) && p.Shown() == 2 && !p.Pending() && out.rows.size() == 2, "the debriefing of level 12 takes it");
        Check(p.Stage(Rep(false), 12, 77) == Presentation::REPEAT && !p.Pending(), "the same report again after it is shown: ignored");
        Report other = Rep(false);
        other.rows[0].name = "CHANGED";   // (a different report of the same key)
        Check(p.Stage(std::move(other), 12, 77) == Presentation::REPEAT && !p.Pending(),
              "a different full report of the same mission after one is shown: ignored, nothing replaced");
        Check(p.Stage(Rep(true), 12, 77) == Presentation::REPEAT && !p.Pending(), "its summary afterwards: ignored");
        Check(p.Stage(Rep(false, 12, 78), 12, 78) == Presentation::OTHER_MISSION && !p.Pending(),
              "another mission's report while this key is held: refused");
        Report none;
        Check(!p.Take(12, &none), "nothing to take after that");
        p.Clear();
        Check(!p.Pending() && p.Shown() == 0 && !p.Expected(), "Clear: no key, nothing shown");
        Check(p.Stage(Rep(false, 12, 78), 12, 78) == Presentation::STAGED, "after Clear the next mission's report is taken");
    }
    // a repeat before it is shown: also ignored (the first stays)
    {
        Presentation p;
        Report a = Rep(false);
        a.rows[0].name = "FIRST";
        p.Stage(std::move(a), 12, 77);
        Report b = Rep(false);
        b.rows[0].name = "SECOND";
        Check(p.Stage(std::move(b), 12, 77) == Presentation::REPEAT, "a second report before the first is shown: ignored");
        Report out;
        Check(p.Take(12, &out) && out.rows[0].name == "FIRST", "the first one is shown");
    }
    // the announced key
    {
        Presentation p;
        p.Expect(12, 77);
        Check(p.Stage(Rep(false, 12, 76), 12, 76) == Presentation::OTHER_MISSION, "a report of another mission than announced: refused");
        Check(p.Stage(Rep(false, 12, 77), 12, 76) == Presentation::OTHER_MISSION, "a report for another mission than this machine's: refused");
        Check(p.Stage(Rep(false, 12, 77), 12, 77) == Presentation::STAGED, "the announced one: staged");
    }
    // the same level played twice: a late report of the first start staged before the second is announced is dropped,
    // and only the second start's report is taken
    {
        Presentation p;
        Check(p.Stage(Rep(false, 12, 77), 12, 77) == Presentation::STAGED, "a report of the first start staged (late)");
        p.Expect(12, 78);
        Report out;
        Check(!p.Pending() && !p.Take(12, &out), "the second start announced: the first start's report is gone, nothing to take");
        Check(p.Stage(Rep(false, 12, 77), 12, 77) == Presentation::OTHER_MISSION, "the first start's report again: refused");
        Check(p.Stage(Rep(false, 12, 78), 12, 78) == Presentation::STAGED && p.Take(12, &out) && out.mission == 78,
              "the second start's report is staged and taken");
    }
    // a report staged under the announced key is taken only for that key
    {
        Presentation p;
        p.Expect(12, 78);
        Check(p.Stage(Rep(false, 12, 78), 12, 78) == Presentation::STAGED, "staged under the announced key");
        Report out;
        Check(p.Take(12, &out), "taken by the debriefing of that level");
    }
    // a summary, then its full report (the same totals): the full one follows; changed totals: refused
    {
        Presentation p;
        Report out;
        Check(p.Stage(Rep(true), 12, 77) == Presentation::STAGED && p.Take(12, &out) && p.Shown() == 1 && (out.flags & F_SUMMARY),
              "the END summary staged and shown");
        Check(p.Stage(Rep(true), 12, 77) == Presentation::REPEAT, "the summary again: ignored");
        Report changed = Rep(false);
        changed.rows[1].name = "OTHER";
        Check(p.Stage(std::move(changed), 12, 77) == Presentation::CHANGED && !p.Pending(),
              "a full report with other totals than the summary shown: refused");
        Check(p.Stage(Rep(false), 12, 77) == Presentation::STAGED && p.Take(12, &out) && p.Shown() == 2 && !(out.flags & F_SUMMARY),
              "the full report of the summary's totals: shown (its replay)");
        Check(p.Stage(Rep(false), 12, 77) == Presentation::REPEAT, "and after that nothing more");
    }
}

static void WaitTests()
{
    Wait w;
    w.Start(100000, true);
    Check(w.Now(100000) == Wait::WAITING && w.Now(109999) == Wait::WAITING, "waiting for the stated 10 s of real time");
    Check(w.Now(110000) == Wait::UNAVAILABLE, "then 'Replay unavailable'");
    // the replay clock runs 60 times faster: 3 replay seconds are 50 ms of real time; the wait does not care
    Check(w.Now(100050) == Wait::WAITING, "50 ms of real time (3 s of replay clock): still waiting");
    // a late report (after the deadline) for the still open debriefing is still taken
    Presentation p;
    Check(w.Now(110000) == Wait::UNAVAILABLE && p.Stage(Rep(false), 12, 77) == Presentation::STAGED, "a late report is staged");
    Report out;
    Check(p.Take(12, &out), "... and the open debriefing takes it");
    w.Stop();
    Check(w.Now(200000) == Wait::NONE, "shown: no waiting line");
    Wait none;
    none.Start(5, false);
    Check(none.Now(1000000) == Wait::NONE, "nothing expected: never a waiting line");
    Wait wrap;
    wrap.Start(0xFFFFFF00u, true);
    Check(wrap.Now(0x00000100u) == Wait::WAITING, "the wall clock wrapping: still the elapsed time");
}

// the engine's replay loop (src/yw_brif.cpp yw_DebriefRunDebrief), records only: which records are scored at a drawn
// frame of replay time t, whether the replay ended, and the frame time it shows (lft, kept between frames)
static std::vector<size_t> EnginePass(const std::vector<uint8_t> &h, uint32_t t, uint32_t *lft, bool *ended)
{
    std::vector<size_t> added;
    uint32_t lastFrame = 0;
    size_t at = 0, idx = 0;
    *ended = true;
    while ( at < h.size() )
    {
        const uint8_t type = h[at++];
        const size_t len = type == 1 ? 4 : type == 2 || type == 6 ? 3 : type == 3 || type == 4 ? 5 : 11;
        if ( type == 1 )
        {
            const uint32_t f = (uint32_t)h[at] | ((uint32_t)h[at + 1] << 8) | ((uint32_t)h[at + 2] << 16) | ((uint32_t)h[at + 3] << 24);
            lastFrame = f;
            if ( f >= *lft )
                *lft = f;
            if ( f >= t )
            {
                *ended = false;
                break;
            }
        }
        else
        {
            if ( lastFrame == *lft )
                added.push_back(idx);
            idx++;
        }
        at += len;
    }
    return added;
}

static void CursorTests()
{
    // the same records scored at the same drawn frames as the engine's loop
    Hist h;
    h.Create(1, 2);                 // before the first frame
    h.Frame(1000);
    h.Kill(2, 1, 3);
    h.Conq(1, 1, 1);
    h.Frame(2000);
    h.Frame(3500);
    h.Kill(2, 1, 4);
    h.Upgrade(1, 1, 1, 1, 1);
    h.Frame(9000);
    h.Power(1, 1, 1);
    ReplayCursor c;
    Check(c.Load(h.b, 9000) && c.Events().size() == 6 && c.Frames() == 4, "loaded: 6 records, 4 frames");
    uint32_t lft = 0;
    bool same = true, endedSame = true;
    bool over = false;
    for ( uint32_t t : {0u, 500u, 1000u, 1001u, 1600u, 3000u, 3600u, 8000u, 9000u, 9001u, 20000u} )
    {
        if ( over )   // (the engine's replay stage is over: its loop runs no more)
            break;
        bool ended = false;
        const std::vector<size_t> ref = EnginePass(h.b, t, &lft, &ended);
        size_t from = 0;
        const size_t to = c.Advance(t, &from);
        std::vector<size_t> got;
        for ( size_t i = from; i < to; i++ )
            got.push_back(i);
        if ( got != ref || (!ended && c.ShownFrame(t) != lft) )
            printf("  t=%u engine %zu records (lft %u) cursor %zu records (shown %u)\n", t, ref.size(), lft, got.size(), c.ShownFrame(t));
        same = same && got == ref;
        endedSame = endedSame && ended == c.Ended(t);
        over = ended;
        same = same && (ended || c.ShownFrame(t) == lft);
    }
    Check(same, "the cursor scores the same records at the same drawn frames as the engine's replay, showing the same time");
    Check(endedSame, "... and ends at the same frame");
    Check(!c.Load(h.b, 8999), "a history with a frame after the end time is not loaded");

    // a large history: bounded work per drawn frame, never reread from the start
    Hist big;
    big.Frame(0);
    for ( int i = 0; i < 40000; i++ )
    {
        big.Kill(2, 1, 3);
        if ( i % 4000 == 3999 )
            big.Frame((uint32_t)(i / 4000 + 1) * 1000);
    }
    ReplayCursor b;
    Check(b.Load(big.b, 100000) && b.Events().size() == 40000, "a 40,000-record history loaded once");
    size_t maxAdd = 0, maxDraw = 0, frames = 0;
    uint32_t t = 0;
    while ( !b.Ended(t) && frames < 10000 )
    {
        size_t from = 0;
        const size_t to = b.Advance(t, &from);
        maxAdd = std::max(maxAdd, to - from);
        maxDraw = std::max(maxDraw, b.Added() - b.DrawFrom(t));
        t += 60 * 16;   // a drawn frame: 16 ms at 60 times game speed
        frames++;
    }
    Check(b.Ended(t) && b.Added() == 40000, "every record added, the replay ended");
    Check(maxAdd <= ReplayCursor::kAddPerFrame, "at most 512 records added per drawn frame");
    Check(maxDraw <= ReplayCursor::kDrawPerFrame, "at most 2048 records drawn per drawn frame");
    printf("  cursor: 40000 records over %zu drawn frames, at most %zu added and %zu drawn per frame\n", frames, maxAdd, maxDraw);
    b.Restart();
    Check(b.Added() == 0, "Restart: from the beginning again");
}

// the debriefing names a single enemy-forces figure only when the players were the same all mission
static void SeatsThroughout()
{
    auto row = [](uint8_t slot, uint32_t participant, bool left) {
        Row w;
        w.slot = slot;
        w.participant = participant;
        w.left = left;
        return w;
    };
    Report r;
    r.rows = {row(0, 1, false), row(1, 2, false)};
    Check(SameSeatsThroughout(r), "host and guest all mission: the same seats");
    r.rows = {row(0, 1, false), row(1, 2, false), row(2, 3, false), row(3, 4, false)};
    Check(SameSeatsThroughout(r), "four players all mission: the same seats");
    r.rows = {row(0, 1, false)};
    Check(SameSeatsThroughout(r), "the host alone: the same seat");
    // the review's case: host and guest, the guest leaves, a third player takes another seat
    r.rows = {row(0, 1, false), row(1, 2, true), row(2, 3, false)};
    Check(!SameSeatsThroughout(r), "a guest left and another joined: not the same seats");
    r.rows = {row(0, 1, false), row(1, 2, true)};
    Check(!SameSeatsThroughout(r), "a guest left: not the same seats");
    // a seat that passed from one participant to another (the first one's row is kept)
    r.rows = {row(0, 1, false), row(1, 2, false), row(1, 5, false)};
    Check(!SameSeatsThroughout(r), "one seat, two participants: not the same seats");
    // the "other players" row (more than 24 participants)
    r.rows = {row(0, 1, false), row(KillCredit::kNoSlot, 0, false)};
    Check(!SameSeatsThroughout(r), "an other-players row: not the same seats");
    r.rows = {row(0, 1, false), row(1, 2, false)};
    r.flags = F_OTHERS;
    Check(!SameSeatsThroughout(r), "the other-players flag: not the same seats");
    // the rule reads the rows as a decoded report carries them (summary and full alike)
    KillCredit::Tally t;
    t.NoteParticipant(1, 0, "HOST", true);
    t.NoteParticipant(2, 1, "GONE", false);
    t.NoteParticipant(3, 2, "LATE", true);
    std::array<OwnerStats, 8> stats{};
    const Report full = Build(t, nullptr, 0, stats, 1, 3, 1, 60000, false);
    std::vector<uint8_t> b;
    Report back;
    Check(Encode(SummaryOf(full), &b) && Decode(b.data(), b.size(), &back) == E_OK && !SameSeatsThroughout(back),
          "a decoded summary with a player who left: not the same seats");
    KillCredit::Tally s;
    s.NoteParticipant(1, 0, "HOST", true);
    s.NoteParticipant(2, 1, "GUEST", true);
    const Report steady = Build(s, nullptr, 0, stats, 1, 3, 1, 60000, false);
    Check(Encode(steady, &b) && Decode(b.data(), b.size(), &back) == E_OK && SameSeatsThroughout(back),
          "a decoded report of two players all mission: the same seats");
}

int main()
{
    SeatsThroughout();
    Model();
    Codec();
    History();
    PresentationTests();
    WaitTests();
    CursorTests();
    printf("coop_report_test: %d checks, %d failed (largest possible report %lu bytes)\n", g_checks, g_failed, (unsigned long)kMaxBytes);
    return g_failed ? 1 : 0;
}
