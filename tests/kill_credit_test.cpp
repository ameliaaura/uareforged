// The kill tally's attribution rules (src/kill_credit.h): every case of who gets a kill in a shared session, the
// tally's rows (participants, seat reuse, "other players"), losses, ordinals and the debriefing's count-up; and the
// fitting of players' names to a column (src/coop_report_text.h; the texts are checked by locale_builtin_test). No SDL.
//   c++ -std=c++14 -Wall -DUA_COOP_TEXT_STANDALONE -Isrc tests/kill_credit_test.cpp src/kill_credit.cpp \
//       src/coop_report_text.cpp -o kill_credit_test
#include "kill_credit.h"
#include "coop_report_text.h"

#include <cstdio>
#include <cstring>
#include <string>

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

using namespace KillCredit;

// a unit of the shared station nobody drives
static Shooter Ours()
{
    Shooter s;
    s.present = true;
    s.ours = true;
    s.hostParticipant = 1;
    return s;
}

static bool IsPlayer(const Origin &o, int slot, uint32_t participant, uint8_t why)
{
    return o.cls == C_PLAYER && o.slot == slot && o.participant == participant && o.why == why;
}

static Victim Enemy()
{
    return Victim();
}

static void Rules()
{
    // ---- the host's player ----
    {
        Shooter s = Ours();
        s.hostDrives = true;
        Check(IsPlayer(OriginOf(s, K_MGUN), 0, 1, W_DRIVEN), "host drives: the machine gun's hit is the host's (driven)");
        Check(IsPlayer(OriginOf(s, K_DIRECT), 0, 1, W_DRIVEN), "host drives: a direct hit is the host's");
        Check(IsPlayer(OriginOf(s, K_PROJECTILE), 0, 1, W_PROJECTILE), "host drives: a missile it fires is the host's (projectile)");
        Check(IsPlayer(OriginOf(s, K_BLAST), 0, 1, W_DRIVEN), "host drives the rock sled: its blast is the host's");
        Check(IsPlayer(Resolve(Enemy(), OriginOf(s, K_PROJECTILE)), 0, 1, W_PROJECTILE), "an enemy killed by it: the host's kill");
    }
    // ---- a guest's lease ----
    {
        Shooter s = Ours();
        s.leaseSlot = 1;
        s.leaseParticipant = 2;
        Check(IsPlayer(OriginOf(s, K_MGUN), 1, 2, W_DRIVEN), "a guest's lease: the machine gun's per-victim hit is the guest's");
        Check(IsPlayer(OriginOf(s, K_PROJECTILE), 1, 2, W_PROJECTILE), "a guest's lease: its missile is the guest's");
        s.leaseSlot = 3;
        s.leaseParticipant = 9;
        Check(IsPlayer(OriginOf(s, K_DIRECT), 3, 9, W_DRIVEN), "the fourth player (slot 3) gets its own kills");
        s.leaseParticipant = 0;
        Check(OriginOf(s, K_DIRECT).cls == C_FORCES, "a lease slot with no participant (nobody in it): the station's forces");
        s.leaseSlot = 0;
        s.leaseParticipant = 5;
        Check(OriginOf(s, K_DIRECT).cls == C_FORCES, "slot 0 is never a lease (the host does not lease)");
        s.leaseSlot = 4;
        Check(OriginOf(s, K_DIRECT).cls == C_FORCES, "a lease slot past 3: not a player");
    }
    // ---- a projectile already in flight when its player left ----
    // the origin is taken when it is fired and kept on the missile; the shooter's state at the hit is not looked at
    {
        Shooter atLaunch = Ours();
        atLaunch.hostDrives = true;
        const Origin stamped = OriginOf(atLaunch, K_PROJECTILE);
        // the host has jumped to another unit; a guest now drives the launcher: the missile is still the host's
        Check(IsPlayer(Resolve(Enemy(), stamped), 0, 1, W_PROJECTILE), "missile in flight after the host left: still the host's");
        Shooter guestAtLaunch = Ours();
        guestAtLaunch.leaseSlot = 2;
        guestAtLaunch.leaseParticipant = 3;
        const Origin g = OriginOf(guestAtLaunch, K_PROJECTILE);
        Check(IsPlayer(Resolve(Enemy(), g), 2, 3, W_PROJECTILE), "bomb in flight after the guest's lease ended: still the guest's");
        // the vehicle's next shot, fired by the computer after the player left (however soon): the station's forces
        Shooter after = Ours();
        Check(Resolve(Enemy(), OriginOf(after, K_PROJECTILE)).cls == C_FORCES,
              "the computer's shot from a vehicle a player left a moment ago: the forces' (no recent-driver credit)");
        // a seat taken by someone else: the new driver's shots are the new participant's, the old missile the old one's
        Shooter next = Ours();
        next.leaseSlot = 2;
        next.leaseParticipant = 7;
        Check(IsPlayer(OriginOf(next, K_PROJECTILE), 2, 7, W_PROJECTILE), "the seat's next person: their own participant");
        Check(g.participant == 3, "... and the earlier missile keeps the earlier participant");
    }
    // ---- the station's forces ----
    {
        Shooter s = Ours();
        Check(OriginOf(s, K_PROJECTILE).cls == C_FORCES && OriginOf(s, K_PROJECTILE).why == W_FORCES_AI, "an AI squad's missile: forces");
        s.gun = true;
        Check(OriginOf(s, K_MGUN).why == W_FORCES_STATION, "a station gun nobody drives: forces (station)");
        s.hostDrives = true;
        Check(IsPlayer(OriginOf(s, K_MGUN), 0, 1, W_DRIVEN), "the host's player in a station gun: the host's (a direct drive)");
        Shooter st = Ours();
        st.station = true;
        st.hostDrives = true;   // the host's player sits in the station
        Check(OriginOf(st, K_DIRECT).cls == C_FORCES && OriginOf(st, K_DIRECT).why == W_FORCES_STATION,
              "the station itself with the host's player sitting in it: never a player's (their 19/20-11 lesson)");
        st.leaseSlot = 1;
        st.leaseParticipant = 2;
        Check(OriginOf(st, K_DIRECT).cls == C_FORCES, "the station is never a guest's either");
    }
    // ---- nobody's ----
    {
        Shooter none;
        Check(OriginOf(none, K_DIRECT).cls == C_NOBODY && OriginOf(none, K_DIRECT).why == W_NO_KILLER, "no killer: nobody");
        Shooter enemy;
        enemy.present = true;
        enemy.ours = false;
        enemy.hostDrives = true;   // (cannot be, but it must not matter)
        Check(OriginOf(enemy, K_PROJECTILE).why == W_ENEMY && OriginOf(enemy, K_PROJECTILE).cls == C_NOBODY,
              "another side's shot: nobody (an enemy's kill)");
        Shooter s = Ours();
        s.hostDrives = true;
        const Origin o = OriginOf(s, K_PROJECTILE);
        Victim cascade;
        cascade.cascade = true;
        Check(Resolve(cascade, o).cls == C_NOBODY && Resolve(cascade, o).why == W_CASCADE,
              "a unit dying only because its station died: nobody's, even when a player killed the station");
        Victim friendly;
        friendly.hostile = false;
        Check(Resolve(friendly, o).why == W_FRIENDLY && Resolve(friendly, o).cls == C_NOBODY, "a friendly or allied victim: nobody");
        Check(Resolve(friendly, OriginOf(Ours(), K_DIRECT)).why == W_FRIENDLY, "the forces' friendly fire: nobody's too");
        Victim other;
        other.hostPath = false;
        Check(Resolve(other, o).why == W_OTHER_PATH && Resolve(other, o).cls == C_NOBODY,
              "a death outside the host's damage path (any report from elsewhere): never credited");
        // cascade wins over everything
        Victim both;
        both.cascade = true;
        both.hostPath = false;
        both.hostile = false;
        Check(Resolve(both, o).why == W_CASCADE, "cascade is checked first");
        Check(Resolve(friendly, OriginOf(enemy, K_DIRECT)).why == W_ENEMY, "an enemy killing its own: stays an enemy kill (nobody)");
        // ramming: the engine's crash damage has no killer (the vehicle's own energy), so a ramming death is a
        // no-killer death: nobody's, as it is not credited in the history today
        Check(OriginOf(none, K_DIRECT).why == W_NO_KILLER, "ramming (crash damage without a killer): nobody");
    }
    Check(!strcmp(WhyName(W_CASCADE), "cascade") && !strcmp(WhyName(200), "?") && !strcmp(KindName(K_BLAST), "blast"),
          "names for the log");
}

static void Tally_()
{
    Tally l;
    l.Reset();
    // the mission's roster: the host and a guest who never fires both have a row
    l.NoteParticipant(1, 0, "HOSTMINI", true);
    l.NoteParticipant(2, 1, "GUESTMAC", true);
    Check(l.Rows().size() == 2 && l.Rows()[1].kills == 0 && l.Rows()[1].name == "GUESTMAC",
          "a guest with no kill has a row (seeded from the roster)");
    Shooter host = Ours();
    host.hostDrives = true;
    Shooter guest = Ours();
    guest.leaseSlot = 1;
    guest.leaseParticipant = 2;
    // two simultaneous deaths in one frame: two ordinals, in the order they were written
    Check(l.NoteKill(Resolve(Enemy(), OriginOf(host, K_MGUN)), 5) == 0, "first kill: ordinal 0");
    Check(l.NoteKill(Resolve(Enemy(), OriginOf(guest, K_PROJECTILE)), 5) == 1, "same frame: ordinal 1");
    Check(l.NoteKill(Resolve(Enemy(), OriginOf(guest, K_MGUN)), 0x8000 | 56) == 2, "a station killed by the guest: ordinal 2");
    l.NoteKill(Resolve(Enemy(), OriginOf(Ours(), K_PROJECTILE)), 7);
    Victim c;
    c.cascade = true;
    l.NoteKill(Resolve(c, OriginOf(guest, K_PROJECTILE)), 7);
    Shooter enemy;
    enemy.present = true;
    l.NoteKill(Resolve(Enemy(), OriginOf(enemy, K_PROJECTILE)), 3);
    l.NoteNoRecord();
    l.NoteLoss(2, 1);
    Check(l.Kills() == 6, "six kill records");
    Check(l.Rows().size() == 2, "two rows (host, guest)");
    Check(l.Rows()[0].kills == 1 && l.Rows()[1].kills == 2, "host 1 kill, guest 2");
    Check(l.Rows()[1].byType.at(5) == 1 && l.Rows()[1].byType.at(0x8000 | 56) == 1, "guest's kills by type (a station flagged)");
    Check(l.Rows()[1].losses == 1 && l.Rows()[0].losses == 0, "guest lost one vehicle");
    Check(l.Forces() == 1 && l.Count(W_CASCADE) == 1 && l.Count(W_ENEMY) == 1 && l.NoRecord() == 1, "team, cascade, enemy, no record");
    Check(CreditCode(l.Entries()[0]) == 0 && CreditCode(l.Entries()[1]) == 1 && CreditCode(l.Entries()[3]) == kCreditForces &&
              CreditCode(l.Entries()[4]) == kCreditNobody && CreditCode(l.Entries()[5]) == kCreditNobody,
          "credit codes by ordinal");
    Check(!l.Partial(), "detail complete");

    // the guest leaves: its row stays for this mission, marked
    l.NoteParticipant(2, 1, "", false);
    Check(l.Rows().size() == 2 && !l.Rows()[1].present && l.Rows()[1].kills == 2 && l.Rows()[1].name == "GUESTMAC",
          "a guest who left keeps the row and its kills for this mission");
    // a seat used again by another person: another row, never merged
    l.NoteParticipant(6, 1, "Bravo", true);
    Shooter reused = Ours();
    reused.leaseSlot = 1;
    reused.leaseParticipant = 6;
    l.NoteKill(Resolve(Enemy(), OriginOf(reused, K_MGUN)), 5);
    Check(l.Rows().size() == 3 && l.Rows()[2].slot == 1 && l.Rows()[2].participant == 6 && l.Rows()[2].kills == 1 &&
              l.Rows()[1].kills == 2,
          "seat 2 taken by participant 6: its own row; participant 2 keeps its 2 kills");
    // the same participant back in another seat: one row (the seat is only shown)
    l.NoteParticipant(2, 3, "", true);
    Shooter back = Ours();
    back.leaseSlot = 3;
    back.leaseParticipant = 2;
    l.NoteKill(Resolve(Enemy(), OriginOf(back, K_MGUN)), 5);
    Check(l.Rows().size() == 3 && l.Rows()[1].participant == 2 && l.Rows()[1].kills == 3 && l.Rows()[1].slot == 3 &&
              l.Rows()[1].present && l.Rows()[1].name == "GUESTMAC",
          "participant 2 back in seat 4: the same row, 3 kills, shown in its new seat");
    l.NoteLoss(2, 3);
    Check(l.Rows()[1].losses == 2, "... its losses on the same row");

    // a new mission: nothing of the last one
    l.Reset();
    Check(l.Rows().empty() && l.Kills() == 0, "Reset: no rows, no kills");

    // four players at once
    Tally f;
    for ( int s = 0; s < 4; s++ )
    {
        Shooter p = Ours();
        if ( s == 0 )
            p.hostDrives = true;
        else
        {
            p.leaseSlot = s;
            p.leaseParticipant = 10 + s;
        }
        if ( s == 0 )
            p.hostParticipant = 10;
        for ( int k = 0; k <= s; k++ )
            f.NoteKill(Resolve(Enemy(), OriginOf(p, K_MGUN)), 2);
    }
    Check(f.Rows().size() == 4 && f.Rows()[0].kills == 1 && f.Rows()[1].kills == 2 && f.Rows()[2].kills == 3 &&
              f.Rows()[3].kills == 4 && f.Kills() == 10,
          "four participants, kills 1/2/3/4");

    // 9 participants: all individual (the old limit of 8 is gone)
    auto many = [](uint32_t n, Tally *t) {
        uint32_t total = 0;
        for ( uint32_t p = 1; p <= n; p++ )
        {
            Shooter s = Ours();
            s.leaseSlot = 1 + (int)(p % 3);
            s.leaseParticipant = p;
            for ( uint32_t k = 0; k < p; k++ )
            {
                t->NoteKill(Resolve(Enemy(), OriginOf(s, K_MGUN)), 2);
                total++;
            }
        }
        return total;
    };
    Tally nine;
    many(9, &nine);
    Check(nine.Rows().size() == 9 && nine.Rows()[8].participant == 9 && nine.Rows()[8].kills == 9,
          "9 participants: 9 rows of their own, the 9th with its own 9 kills");
    Tally t24;
    many(24, &t24);
    Check(t24.Rows().size() == 24 && t24.Rows()[23].participant == 24 && t24.Rows()[23].kills == 24,
          "24 participants: 24 rows of their own");
    Tally t30;
    const uint32_t total = many(30, &t30);
    uint32_t sum = 0;
    for ( const Row &r : t30.Rows() )
        sum += r.kills;
    uint32_t past = 0;
    for ( uint32_t p = 25; p <= 30; p++ )
        past += p;
    Check(t30.Rows().size() == (size_t)Tally::kMaxRows && t30.Rows().back().slot == kNoSlot &&
              t30.Rows().back().participant == 0 && t30.Rows()[23].kills == 24 && t30.Rows().back().kills == past && sum == total,
          "30 participants: 24 rows of their own and 'other players' (25..30); the sum is exact");

    // the debriefing's count-up by kill ordinal
    std::vector<uint8_t> credits = {0, 1, kCreditForces, 1, kCreditNobody};
    ReplayCount rc;
    rc.Reset(2);
    rc.Kill(credits);
    rc.Kill(credits);
    Check(rc.Row(0) == 1 && rc.Row(1) == 1 && rc.Forces() == 0, "after 2 kills replayed: 1 and 1");
    rc.Kill(credits);
    rc.Kill(credits);
    rc.Kill(credits);
    rc.Kill(credits);   // a record past the credits (partial detail): counted as seen, nobody's
    Check(rc.Row(0) == 1 && rc.Row(1) == 2 && rc.Forces() == 1 && rc.Seen() == 6, "all replayed: 1, 2, team 1");
    Check(rc.Row(9) == 0, "a row that does not exist: 0");
    ReplayCount r24;
    r24.Reset(25);
    std::vector<uint8_t> c24 = {23, 24, 0};
    r24.Kill(c24);
    r24.Kill(c24);
    Check(r24.Row(23) == 1 && r24.Row(24) == 1, "credits name rows up to 24 (one byte each)");
}

// a width as a font would measure it: 7 px per character, 14 for a wide (3- or 4-byte) one
static int Width7(const std::string &s)
{
    int w = 0;
    for ( size_t i = 0; i < s.size(); )
    {
        const uint8_t b = (uint8_t)s[i];
        const size_t len = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : 4;
        w += len >= 3 ? 14 : 7;
        i += len;
    }
    return w;
}

static void Names()
{
    const std::string ell = "\xE2\x80\xA6";
    std::vector<std::string> in = {"HOSTMINI", "GUESTMAC"};
    std::vector<std::string> out = CoopText::FitNames(in, 100, Width7, ell);
    Check(out == in, "short names stay as they are");
    in = {"Commander_Longname_Alpha", "Commander_Longname_Bravo", "Zed"};
    out = CoopText::FitNames(in, 100, Width7, ell);
    Check(Width7(out[0]) <= 100 && Width7(out[1]) <= 100 && out[2] == "Zed", "long names fit the column");
    Check(out[0] != out[1], "two long names that would look the same are told apart");
    Check(out[0].find(" #1") != std::string::npos && out[1].find(" #2") != std::string::npos, "... by a visible #1 / #2");
    Check(out[0].find(ell) != std::string::npos, "... and the cut name ends with the ellipsis");
    in = {"Ivan", "Ivan"};
    out = CoopText::FitNames(in, 100, Width7, ell);
    Check(out[0] == "Ivan #1" && out[1] == "Ivan #2", "the same callsign twice: Ivan #1, Ivan #2");
    // Cyrillic and Japanese callsigns are cut on character boundaries (never a broken UTF-8 byte)
    in = {"\xD0\x9A\xD0\xBE\xD0\xBC\xD0\xB0\xD0\xBD\xD0\xB4\xD0\xB8\xD1\x80\xD0\xA1\xD0\xB5\xD0\xB2\xD0\xB5\xD1\x80"};   // КомандирСевер
    out = CoopText::FitNames(in, 60, Width7, ell);
    Check(Width7(out[0]) <= 60 && out[0].size() >= 3 && out[0].compare(out[0].size() - 3, 3, ell) == 0, "Cyrillic cut whole");
    in = {"\xE5\x8C\x97\xE3\x81\xAE\xE6\x8C\x87\xE6\x8F\xAE\xE5\xAE\x98\xE5\xA4\xA7\xE4\xBD\x90"};   // 北の指揮官大佐
    out = CoopText::FitNames(in, 60, Width7, ell);
    Check(Width7(out[0]) <= 60 && (out[0].size() - 3) % 3 == 0, "Japanese cut whole (3-byte characters)");
    in = {"WWWWWWWWWWWWWWWWWW"};
    out = CoopText::FitNames(in, 5, Width7, ell);
    Check(out[0] == ell, "nothing fits: the ellipsis alone");
}

int main()
{
    Rules();
    Tally_();
    Names();
    printf("kill_credit_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
