// A co-op campaign's difficulty and player scaling, the enemy units' memory of who hurt them, a station's defence
// against the group that hurts it, the line-of-fire budget (src/coop_difficulty.h), the plain words for the enemy forces
// and the host's remembered choice (src/coop_prefs.h). No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_difficulty_test.cpp -o coop_difficulty_test
#include "coop_difficulty.h"
#include "coop_prefs.h"

#include <cstdio>
#include <string>

namespace CD = CoopDifficulty;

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

// the old defence rule of the commander (yparobo.cpp buildDefense before this change): half the squad, at least the
// floor, at most 40000
static int OldDefence(int sum)
{
    int v = sum / 2;
    if ( v < 15000 )
        v = 15000;
    if ( v >= 40000 )
        v = 40000;
    return v;
}

static void Options()
{
    CD::Options o;
    Check(o.level == CD::NORMAL && o.Scaling(), "default: Normal, scaling on");
    CD::Options x;
    Check(CD::Decode(0, 1, &x) && x.level == CD::EASY && x.Scaling(), "Easy, scaling");
    Check(CD::Decode(2, 0, &x) && x.level == CD::HARD && !x.Scaling(), "Hard, no scaling");
    const CD::Options keep = x;
    Check(!CD::Decode(3, 1, &x) && x == keep, "an unknown level is refused, nothing changes");
    Check(!CD::Decode(-1, 1, &x) && x == keep, "a negative level is refused");
    Check(!CD::Decode(255, 1, &x) && x == keep, "level 255 is refused");
    Check(!CD::Decode(1, 2, &x) && !CD::Decode(1, 0x80, &x) && !CD::Decode(1, 3, &x) && x == keep, "unknown flag bits are refused");
    Check(CD::Step(CD::NORMAL, 1) == CD::HARD && CD::Step(CD::HARD, 1) == CD::HARD, "Right: up to Hard, then stays");
    Check(CD::Step(CD::NORMAL, -1) == CD::EASY && CD::Step(CD::EASY, -1) == CD::EASY, "Left: down to Easy, then stays");
    Check(std::string(CD::Name(0)) == "Easy" && std::string(CD::Name(1)) == "Normal" && std::string(CD::Name(2)) == "Hard" &&
              std::string(CD::Name(7)) == "?", "names");
}

static void Scale()
{
    Check(CD::PlayerScale(1, true) == 1000 && CD::PlayerScale(2, true) == 1000, "one or two seats: x1");
    Check(CD::PlayerScale(3, true) == 1250, "three seats: x1.25");
    Check(CD::PlayerScale(4, true) == 1500, "four seats: x1.5");
    Check(CD::PlayerScale(0, true) == 1000 && CD::PlayerScale(9, true) == 1500, "out of range: clamped");
    for ( int n = 1; n <= 4; n++ )
        Check(CD::PlayerScale(n, false) == 1000, "scaling off: x1 at any count");
}

// all nine combinations of level and player scale (2, 3, 4 seats): defence budget, floor and cap
static void Defence()
{
    const int floor = 15000;
    const int scales[3] = {1000, 1250, 1500};
    // squads: small (floor), middle, large (cap)
    const int squads[3] = {10000, 60000, 400000};
    for ( int d = 0; d < 3; d++ )
        for ( int si = 0; si < 3; si++ )
        {
            const int k = scales[si];
            const CD::Table &t = CD::Of(d);
            for ( int sq : squads )
            {
                const int got = CD::DefenceBudget(sq, d, k, floor);
                long long want = (long long)sq * t.share / 1000 * k / 1000;
                if ( want < floor )
                    want = floor;
                const long long cap = (long long)t.cap * k / 1000;
                if ( want > cap )
                    want = cap;
                Check(got == want, "defence " + std::string(CD::Name(d)) + " x" + std::to_string(k) + " squad " + std::to_string(sq));
            }
            Check(CD::DefenceBudget(400000, d, k, floor) == (int)((long long)t.cap * k / 1000), "a large squad meets the cap times the scale");
            Check(CD::DefenceBudget(1000, d, k, floor) == floor, "a small squad gets the floor (never scaled below it)");
        }
    // Normal at one or two seats is exactly the old rule, odd energies included (truncation)
    for ( int sq : {0, 1, 29999, 30001, 30002, 45555, 79999, 80000, 80001, 123457} )
        Check(CD::DefenceBudget(sq, CD::NORMAL, 1000, floor) == OldDefence(sq), "Normal x1 = the old rule at " + std::to_string(sq));
    Check(CD::DefenceBudget(5000000000LL, CD::HARD, 1500, floor) == 90000, "a squad past 32 bits still meets the cap (no overflow)");
    Check(CD::DefenceBudget(30001, CD::HARD, 1500, floor) == 33750, "Hard x1.5: 30001 * 0.75 = 22500, * 1.5 = 33750 (truncated)");
    Check(CD::DefenceBudget(30001, CD::EASY, 1250, floor) == 15000, "Easy x1.25: 30001 * 0.4 = 12000, * 1.25 = 15000 (the floor)");
    Check(CD::DefenceBudget(50000, CD::EASY, 1000, floor) == 20000, "Easy x1: 40 % of 50000");
}

static void Forces()
{
    Check(CD::ScaledForce(120000, 1000) == 120000, "a station attack at x1 is unchanged");
    Check(CD::ScaledForce(120000, 1250) == 150000 && CD::ScaledForce(120000, 1500) == 180000, "x1.25 and x1.5");
    Check(CD::ScaledForce(20001, 1250) == 25001, "conquer 20001 at x1.25 (truncated)");
    Check(CD::ScaledForce(2000000000, 1500) == 2000000000, "no overflow");
    Check(CD::Gain(100.0f, CD::NORMAL) == 100.0f && CD::Gain(100.0f, CD::EASY) == 100.0f, "Normal and Easy: recharge unchanged");
    Check(std::fabs(CD::Gain(100.0f, CD::HARD) - 115.0f) < 1e-4f, "Hard: 15 % more recharge");
    Check(CD::Gain(-50.0f, CD::HARD) == -50.0f && CD::Gain(0.0f, CD::HARD) == 0.0f, "a loss is never multiplied");
}

static void Waits()
{
    // Normal: exactly the frame's ms, nothing carried, at any frame rate
    int c = 0;
    for ( int ms : {16, 17, 33, 7, 1, 250} )
    {
        Check(CD::WaitStep(ms, CD::NORMAL, &c) == ms && c == 0, "Normal: the frame's ms (" + std::to_string(ms) + ")");
    }
    // the same game time runs the same wait down at 30, 60 and 144 frames a second (the remainder carried)
    for ( int d = 0; d < 3; d++ )
    {
        long long sum30 = 0, sum60 = 0, sum144 = 0;
        int c30 = 0, c60 = 0, c144 = 0;
        // 60 s of game time: 30 fps = 1800 frames of 33.33 ms (33,33,34), 60 fps (16,17,17), 144 fps (7 ms, rounding)
        for ( int i = 0; i < 1800; i++ )
            sum30 += CD::WaitStep(i % 3 == 2 ? 34 : 33, d, &c30);
        for ( int i = 0; i < 3600; i++ )
            sum60 += CD::WaitStep(i % 3 == 0 ? 16 : 17, d, &c60);
        int ms144 = 0;
        for ( int i = 0; ms144 < 60000; i++ )
        {
            const int f = (i % 9 < 3) ? 6 : 7;
            const int step = std::min(f, 60000 - ms144);
            ms144 += step;
            sum144 += CD::WaitStep(step, d, &c144);
        }
        const long long want = 60000LL * CD::Of(d).speed / 1000;
        Check(sum30 == want && sum60 == want && sum144 == want,
              std::string(CD::Name(d)) + ": 60 s of game time run " + std::to_string(want) + " ms of wait at 30/60/144 fps (" +
                  std::to_string(sum30) + "/" + std::to_string(sum60) + "/" + std::to_string(sum144) + ")");
    }
    c = 0;
    Check(CD::WaitStep(0, CD::HARD, &c) == 0 && CD::WaitStep(-5, CD::HARD, &c) == 0 && c == 0, "no time, no wait");
}

struct Ref
{
    int n = 0;
};

static void MemoryRules()
{
    CD::Memory<Ref> m;
    Check(m.Empty() && m.Strongest() < 0, "empty");
    Check(CD::HitThreat(500, 1000, false) == 50.0f, "a unit: 100 per whole of its energy");
    Check(CD::HitThreat(1, 100000, false) == 1.0f, "a unit: at least 1 per hit");
    Check(CD::HitThreat(5000, 0, true) == 100.0f && CD::HitThreat(10, 0, true) == 1.0f, "a station: one per 50, at least 1");
    Check(CD::HitThreat(0, 1000, false) == 0.0f && CD::HitThreat(-3, 1000, false) == 0.0f, "no damage, no threat");
    // four attackers fill the slots, a fifth replaces the weakest
    m.Add(Ref{1}, 11, 100, 10.0f, 0);
    m.Add(Ref{2}, 12, 100, 20.0f, 0);
    m.Add(Ref{3}, 13, 200, 5.0f, 0);
    m.Add(Ref{4}, 14, 300, 40.0f, 0);
    Check(m.Strongest() == 3 && m.slot[3].id == 14, "the strongest");
    m.Add(Ref{5}, 15, 400, 7.0f, 0);
    Check(m.Find(13) < 0 && m.Find(15) >= 0 && m.Find(11) >= 0 && m.Find(12) >= 0 && m.Find(14) >= 0, "the weakest (13) is replaced");
    m.Add(Ref{1}, 11, 100, 5.0f, 0);
    Check(m.ThreatOf(11) == 15.0f, "the same attacker adds up");
    Check(m.Add(Ref{9}, 0, 1, 3.0f, 0) < 0 && m.Add(Ref{9}, 9, 1, 0.0f, 0) < 0, "no id or no amount: nothing");
    // halved every 3 s, computed when read
    m.Decay(3000);
    Check(std::fabs(m.ThreatOf(14) - 20.0f) < 1e-3f && std::fabs(m.ThreatOf(11) - 7.5f) < 1e-3f, "halved after 3 s");
    m.Decay(3000);
    Check(std::fabs(m.ThreatOf(14) - 20.0f) < 1e-3f, "no time, no decay");
    m.Decay(12000);   // 9 s more: / 8
    Check(std::fabs(m.ThreatOf(14) - 2.5f) < 1e-3f, "after 12 s: an eighth of what was left");
    Check(m.Find(15) < 0 && m.Find(11) < 0, "below 1: forgotten (7 -> 0.44, 15 -> 0.94)");
    Check(std::fabs(m.ThreatOf(12) - 1.25f) < 1e-3f, "20 -> 1.25 stays");
    // the decay is the same in one step or many (game time, not frames)
    CD::Memory<Ref> a, b;
    a.Add(Ref{1}, 1, 1, 100.0f, 0);
    b.Add(Ref{1}, 1, 1, 100.0f, 0);
    a.Decay(4500);
    for ( int t = 16; t <= 4500; t += 16 )
        b.Decay(t);
    b.Decay(4500);
    Check(std::fabs(a.ThreatOf(1) - b.ThreatOf(1)) < 0.01f, "decay: one step = many steps");
    // a unit that died or whose object is another unit now (its id changed) is dropped
    CD::Memory<Ref> p;
    p.Add(Ref{1}, 21, 1, 50.0f, 0);
    p.Add(Ref{2}, 22, 1, 50.0f, 0);
    p.Add(Ref{3}, 23, 1, 50.0f, 0);
    // unit 2 died; the object of unit 3 is another unit now (its id is not 23 any more)
    p.Prune([](const Ref &r, uint32_t id) { return r.n == 1 && id == 21; });
    Check(p.Find(21) >= 0 && p.Find(22) < 0 && p.Find(23) < 0, "dead or reused units are dropped");
    // a squad reorganised: the entry keeps the attacker, its squad is the latest seen
    CD::Memory<Ref> s;
    s.Add(Ref{1}, 31, 500, 10.0f, 0);
    s.Add(Ref{1}, 31, 600, 10.0f, 100);
    Check(s.slot[s.Find(31)].squad == 600, "the attacker's squad is the one of its latest hit");
    // the switch threshold, exactly
    Check(CD::TakesOver(25.0f, 10.0f) && !CD::TakesOver(24.99f, 10.0f), "1.5 x 10 + 10 = 25: takes over at 25, not below");
    Check(CD::TakesOver(10.0f, 0.0f) && !CD::TakesOver(9.9f, 0.0f), "against nothing remembered: at 10");
}

static void Groups()
{
    CD::Memory<Ref> m;
    m.Add(Ref{1}, 41, 700, 2.5f, 0);   // below 3: never
    m.Add(Ref{2}, 42, 800, 60.0f, 0);
    m.Add(Ref{3}, 43, 900, 90.0f, 0);
    m.Add(Ref{4}, 44, 0, 500.0f, 0);   // no squad (a station or a gun noted without one): never
    CD::GroupPick p = CD::PickGroup(m, [](uint32_t) { return false; });
    Check(p.squad == 900 && p.score == 390, "the strongest group: 300 + 90");
    p = CD::PickGroup(m, [](uint32_t sq) { return sq == 900; });
    Check(p.squad == 800 && p.score == 360, "a group already defended against is passed over: the next one");
    p = CD::PickGroup(m, [](uint32_t sq) { return sq == 900 || sq == 800; });
    Check(p.slot < 0 && p.score < 0, "every group defended against (and the weak one below 3): none");
    CD::Memory<Ref> big;
    big.Add(Ref{1}, 51, 77, 5000.0f, 0);
    Check(CD::PickGroup(big, [](uint32_t) { return false; }).score == 499, "at most 499 (below an enemy next to the station)");
    CD::Memory<Ref> edge;
    edge.Add(Ref{1}, 61, 5, 3.0f, 0);
    Check(CD::PickGroup(edge, [](uint32_t) { return false; }).score == 303, "exactly 3 counts");
    // two groups on one dock: the first is defended, the next pick names the other
    CD::Memory<Ref> two;
    two.Add(Ref{1}, 71, 1000, 40.0f, 0);
    two.Add(Ref{2}, 72, 2000, 30.0f, 0);
    uint32_t sent = 0;
    CD::GroupPick first = CD::PickGroup(two, [&](uint32_t sq) { return sq == sent; });
    sent = first.squad;
    CD::GroupPick second = CD::PickGroup(two, [&](uint32_t sq) { return sq == sent; });
    Check(first.squad == 1000 && second.squad == 2000, "two attacking groups: one defence each, the stronger first");
    Check(!CD::ReopenDue(10000, 0) && CD::ReopenDue(10001, 0), "a held-back defence looks again only after more than 10 s");
    // the chosen group stays against one of about the same weight, and gives way to one that hurts clearly more
    CD::Memory<Ref> h;
    h.Add(Ref{1}, 81, 3000, 100.0f, 0);
    h.Add(Ref{2}, 82, 4000, 120.0f, 0);
    Check(CD::PickGroup(h, [](uint32_t) { return false; }).squad == 4000, "no choice before: the strongest");
    Check(CD::PickGroup(h, [](uint32_t) { return false; }, 3000).squad == 3000, "120 against the chosen 100: the choice stays");
    h.Add(Ref{2}, 82, 4000, 40.0f, 0);   // 160 = 1.5 x 100 + 10
    Check(CD::PickGroup(h, [](uint32_t) { return false; }, 3000).squad == 4000, "160 against 100: the other one takes over");
    Check(CD::PickGroup(h, [](uint32_t sq) { return sq == 4000; }, 3000).squad == 3000, "the other one defended: the chosen one");
    Check(CD::PickGroup(h, [](uint32_t sq) { return sq == 3000; }, 3000).squad == 4000, "the chosen one defended: the other one");
}

static void Budget()
{
    CD::FrameBudget b;
    int got = 0;
    for ( int i = 0; i < 300; i++ )
        got += b.Take(1) ? 1 : 0;
    Check(got == CD::kLofPerFrame && b.refused == 300 - CD::kLofPerFrame, "at most 48 traces a frame, the rest count as clear");
    Check(b.Take(2) && b.used == 1, "a new frame: a new budget");
    // only straight weapons are judged
    Check(!CD::StraightWeapon(1) && !CD::StraightWeapon(7) && !CD::StraightWeapon(11) && !CD::StraightWeapon(17),
          "bombs, homing and obstacle-avoiding missiles and grenades are never held");
    Check(CD::StraightWeapon(3) && CD::StraightWeapon(5) && CD::StraightWeapon(0), "the direct missile kinds are judged");
    // the short bound
    Check(CD::AheadFor(5000.0f, 50.0f) == CD::kAheadUnits, "a far target: the first 300 units only");
    Check(CD::AheadFor(200.0f, 50.0f) == 150.0f && CD::AheadFor(40.0f, 50.0f) == 0.0f, "a near target: up to its sphere");
    // the hold and its end
    int64_t since = 0;
    Check(!CD::HoldShot(0, 2, 1000, &since) && since == 0, "no barrel blocked: fire");
    Check(!CD::HoldShot(1, 2, 1000, &since) && since == 0, "one of two barrels blocked: the other fires, no hold");
    Check(CD::HoldShot(3, 2, 1000, &since) && since == 1000, "both blocked: held, the hold starts");
    Check(CD::HoldShot(3, 2, 2499, &since) && since == 1000, "still held within 1.5 s");
    Check(!CD::HoldShot(3, 2, 2500, &since) && since == 0, "after 1.5 s it fires anyway");
    Check(CD::HoldShot(1, 1, 3000, &since) && since == 3000, "a new hold starts afresh");
    Check(!CD::HoldShot(0, 1, 3100, &since) && since == 0, "a clear shot ends the hold");
    Check(CD::ScanDue(250, 0) && !CD::ScanDue(249, 0) && CD::ScanDue(5, 100), "the station's scan at most every 250 ms (a clock reset rescans)");
    Check(CD::AllBarrels(1) == 1u && CD::AllBarrels(4) == 15u && CD::AllBarrels(40) == 0xffffffffu, "barrel masks");
}

// the words the lobby, the map and the debriefing use, for every level, both settings of "More players, stronger
// enemy" and every player count: they say what PlayerScale does (usual size = x1, a quarter larger = x1.25, half as
// large again = x1.5) and never depend on the level
static void PlainWords()
{
    for ( int level = CD::EASY; level < CD::LEVEL_COUNT; level++ )
        for ( int scaling = 0; scaling < 2; scaling++ )
            for ( int seats = 0; seats <= 5; seats++ )
            {
                CD::Options o;
                o.level = (uint8_t)level;
                o.flags = scaling ? CD::kFlagScaling : 0;
                const CD::Forces f = CD::ForcesFor(seats, o.Scaling());
                const int scale = CD::PlayerScale(seats, o.Scaling());
                const std::string what = std::string(CD::Name(level)) + (scaling ? ", scaling on, " : ", scaling off, ") +
                                         std::to_string(seats) + " seat(s)";
                CD::Forces want = CD::FORCES_OFF;
                if ( scaling )
                    want = seats >= 4 ? CD::FORCES_HALF : seats == 3 ? CD::FORCES_QUARTER : CD::FORCES_USUAL;
                Check(f == want, what + ": the words");
                Check((f == CD::FORCES_HALF) == (scale == 1500) && (f == CD::FORCES_QUARTER) == (scale == 1250) &&
                          ((f == CD::FORCES_USUAL || f == CD::FORCES_OFF) == (scale == 1000)),
                      what + ": the words match the scale");
            }
    // the lobby row turns the flag over and back; the level stays
    CD::Options o;
    o.level = CD::HARD;
    Check(o.Scaling(), "scaling on by default");
    o.flags = (uint8_t)(o.flags & ~CD::kFlagScaling);
    CD::Options back;
    Check(!o.Scaling() && o.level == CD::HARD && CD::ValidFlags(o.flags) && CD::Decode(o.level, o.flags, &back) && back == o,
          "scaling off: a valid manifest value that reads back");
    o.flags = (uint8_t)(o.flags | CD::kFlagScaling);
    Check(o.Scaling() && o.level == CD::HARD, "scaling on again");
    Check(CD::PlayerScale(4, false) == 1000 && CD::PlayerScale(4, true) == 1500, "four seats: x1 off, x1.5 on");
    // the host's remembered choice, as the profile writes and reads it
    for ( int level = CD::EASY; level < CD::LEVEL_COUNT; level++ )
        Check(CoopPrefs::FromLevelKey(CoopPrefs::LevelKey(level)) == level, std::string("remembered level ") + CD::Name(level));
    Check(CoopPrefs::FromLevelKey("") == CD::NORMAL && CoopPrefs::FromLevelKey("whatever") == CD::NORMAL, "an unknown word: Normal");
    CoopPrefs::Values fresh;
    Check(fresh.hostLevel == CD::NORMAL && fresh.hostScaling, "a profile without the lines: Normal, scaling on");
}

// the debriefing's line when the players changed during the mission: the setting alone, in each language's own form
static void SettingLine()
{
    Check(CD::SettingWords("More players, stronger enemy", "More players, stronger enemy: %s. Everyone must be ready again.", "On") ==
              "More players, stronger enemy: On",
          "English: row, colon, value");
    Check(CD::SettingWords("Plus de joueurs, ennemi plus fort", "Plus de joueurs, ennemi plus fort : %s. Chacun doit se declarer pret a nouveau.",
                           "Oui") == "Plus de joueurs, ennemi plus fort : Oui",
          "French: the language's own ' : '");
    Check(CD::SettingWords("ROW", "ROW : %s\xE3\x80\x82...", "ON") == "ROW : ON", "Japanese form: ' : '");
    Check(CD::SettingWords("ROW", "something else: %s", "On") == "ROW: On", "a sentence that does not start with the row: ': '");
    Check(CD::SettingWords("ROW", "ROW", "On") == "ROW: On", "no %s in the sentence: ': '");
    Check(CD::SettingWords("ROW", "ROW and then a long text %s", "On") == "ROW: On", "a long gap is not a separator: ': '");
    Check(CD::SettingWords("", "%s", "On") == ": On", "an empty row name");
}

int main()
{
    SettingLine();
    Options();
    Scale();
    Defence();
    Forces();
    Waits();
    MemoryRules();
    Groups();
    Budget();
    PlainWords();
    printf("coop_difficulty_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
