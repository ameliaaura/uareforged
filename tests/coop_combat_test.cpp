// The host's friendly-fire option of a shared co-op session (src/coop_combat.h): the option's message and its checks,
// the host's value (fixed for a mission), a guest's copy (display only; a late or repeated message changes nothing in a
// mission), the join baseline's value, and the rule's whole decision table. No engine.
//   c++ -std=c++14 -Wall -Isrc tests/coop_combat_test.cpp -o coop_combat_test
#include "coop_combat.h"

#include <cstdio>
#include <cstring>
#include <string>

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

using namespace CoopCombat;

static void Codec()
{
    uint8_t b[kOptionBytes + 4];
    Option o;
    o.revision = 7;
    o.ff = FF_ON;
    o.stage = STAGE_LOBBY;
    Check(EncodeOption(o, b) == kOptionBytes && kOptionBytes == 16, "option: 16 bytes");
    Option d;
    Check(DecodeOption(b, kOptionBytes, &d) && d.revision == 7 && d.ff == FF_ON && d.stage == STAGE_LOBBY && d.level == 0 && d.start == 0,
          "option: round trip in the lobby");
    o.stage = STAGE_START;
    o.level = 21;
    o.start = 0xabcd1234;
    EncodeOption(o, b);
    Check(DecodeOption(b, kOptionBytes, &d) && d.stage == STAGE_START && d.level == 21 && d.start == 0xabcd1234,
          "option: round trip, for start abcd1234 of mission 21");
    Option keep;
    keep.revision = 99;
    auto refused = [&](const uint8_t *p, size_t n) {
        Option x = keep;
        return !DecodeOption(p, n, &x) && x.revision == 99;
    };
    Check(refused(b, kOptionBytes - 1) && refused(b, kOptionBytes + 1) && refused(nullptr, kOptionBytes), "option: wrong length refused");
    uint8_t c[kOptionBytes];
    memcpy(c, b, kOptionBytes); c[4] = 2;
    Check(refused(c, kOptionBytes), "option: a value past On refused");
    memcpy(c, b, kOptionBytes); c[5] = 2;
    Check(refused(c, kOptionBytes), "option: an unknown stage refused");
    memcpy(c, b, kOptionBytes); c[6] = 1;
    Check(refused(c, kOptionBytes), "option: a reserved byte set refused");
    memcpy(c, b, kOptionBytes); Put32(c, 0);
    Check(refused(c, kOptionBytes), "option: revision 0 refused");
    memcpy(c, b, kOptionBytes); Put32(c + 8, 0);
    Check(refused(c, kOptionBytes), "option: a start without its level refused");
    memcpy(c, b, kOptionBytes); Put32(c + 8, 300);
    Check(refused(c, kOptionBytes), "option: a level past 255 refused");
    memcpy(c, b, kOptionBytes); Put32(c + 12, 0);
    Check(refused(c, kOptionBytes), "option: a start of id 0 refused");
    memcpy(c, b, kOptionBytes); c[5] = STAGE_LOBBY;
    Check(refused(c, kOptionBytes), "option: a lobby value with a level or start refused");
    uint8_t a[kAckBytes];
    uint32_t r = 0, st = 0;
    Check(EncodeAck(5, 0x1234, a) == 8 && DecodeAck(a, 8, &r, &st) && r == 5 && st == 0x1234, "answer: round trip");
    Check(!DecodeAck(a, 7, &r, &st), "answer: wrong length refused");
    Put32(a, 0);
    Check(!DecodeAck(a, 8, &r, &st), "answer: revision 0 refused");
}

static void Host()
{
    HostValue h;
    Check(h.lobby == FF_OFF && h.Deciding() == FF_OFF && h.revision != 0, "host: Off by default");
    const uint32_t r0 = h.revision;
    Check(h.Set(FF_OFF) && h.revision == r0, "host: the same value is no new revision");
    Check(h.Set(FF_ON) && h.lobby == FF_ON && h.revision == r0 + 1, "host: a change is a new revision");
    Check(!h.Set(2) && !h.Set(-1) && h.lobby == FF_ON, "host: values out of range refused");
    h.Fix(21, 0x55);
    Check(h.fixed && h.mission == FF_ON && h.Deciding() == FF_ON && h.start == 0x55, "host: the start takes the lobby value");
    Check(!h.Set(FF_OFF) && h.lobby == FF_ON && h.Deciding() == FF_ON, "host: no change once a start is made");
    Option m = h.Message();
    Check(m.stage == STAGE_START && m.level == 21 && m.start == 0x55 && m.ff == FF_ON && OptionOk(m), "host: the message names the start");
    h.Release();
    Check(!h.fixed && h.Set(FF_OFF) && h.Deciding() == FF_OFF, "host: after the mission the lobby value can change again");
    Check(h.Message().stage == STAGE_LOBBY && OptionOk(h.Message()), "host: a lobby message");
    HostValue w;
    w.revision = 0xffffffffu;
    w.Set(FF_ON);
    Check(w.revision == 1, "host: the revision never becomes 0");
}

static Option Lobby(uint32_t rev, uint8_t ff)
{
    Option o;
    o.revision = rev;
    o.ff = ff;
    return o;
}
static Option Start(uint32_t rev, uint8_t ff, uint32_t level, uint32_t start)
{
    Option o = Lobby(rev, ff);
    o.stage = STAGE_START;
    o.level = level;
    o.start = start;
    return o;
}

static void Guest()
{
    // the case that went wrong: the lobby's Off reached the guest, the host chose On, the On update was late; the start
    // must play On, never the cached Off
    GuestCopy g;
    Check(g.Offer(Lobby(1, FF_OFF), false, 0, 21) == GuestCopy::T_TAKEN && g.Shown() == FF_OFF, "guest: the lobby's Off");
    Check(!g.Fix(0x77, 21) && !g.fixed, "guest: a start with no value for it is not fixed by the lobby's value");
    Check(g.Offer(Lobby(2, FF_ON), true, 0x77, 21) == GuestCopy::T_FIXED && g.Shown() == FF_OFF,
          "guest: a lobby value in a mission is refused");
    Check(g.Offer(Start(2, FF_ON, 21, 0x77), true, 0x77, 21) == GuestCopy::T_FIXED_NOW && g.fixed && g.Shown() == FF_ON,
          "guest: the late value for this start fixes On");
    Check(g.Offer(Start(3, FF_OFF, 21, 0x77), true, 0x77, 21) == GuestCopy::T_FIXED && g.Shown() == FF_ON,
          "guest: another value for the same start changes nothing");
    Check(g.Offer(Start(2, FF_ON, 21, 0x77), true, 0x77, 21) == GuestCopy::T_SAME, "guest: a repeat is the same");
    Check(g.Offer(Start(4, FF_OFF, 21, 0x99), true, 0x77, 21) == GuestCopy::T_FIXED && g.Shown() == FF_ON,
          "guest: another start's value changes nothing in this mission");
    g.Release();
    Check(!g.fixed && g.Shown() == FF_OFF, "guest: back in the lobby the lobby's value shows");
    // the usual order: the start's value before this computer's LOAD and BEGIN
    GuestCopy h;
    h.Offer(Lobby(1, FF_OFF), false, 0, 21);
    Check(h.Offer(Start(2, FF_ON, 21, 0x42), false, 0, 21) == GuestCopy::T_STAGED && !h.fixed, "guest: a start's value is kept");
    Check(!h.Fix(0x41, 21) && h.Fix(0x42, 21) && h.Shown() == FF_ON, "guest: fixed only for exactly that start");
    // a same-level restart: the value for the start this computer loaded is not replaced by a late copy of the
    // earlier start's
    GuestCopy r;
    Check(r.Offer(Start(3, FF_ON, 21, 0x51), false, 0x51, 21) == GuestCopy::T_STAGED, "guest: the loaded start's value kept");
    Check(r.Offer(Start(2, FF_OFF, 21, 0x50), false, 0x51, 21) == GuestCopy::T_OLD && r.staged.start == 0x51 && r.staged.ff == FF_ON,
          "guest: a late value of an earlier start does not replace it");
    Check(r.Fix(0x51, 21) && r.Shown() == FF_ON, "guest: the loaded start's value fixed");
    GuestCopy k;
    k.Offer(Start(2, FF_ON, 22, 0x42), false, 0, 21);
    Check(!k.Fix(0x42, 21), "guest: a start's value for another level never fixes");
    // lobby order rules
    GuestCopy l;
    l.Offer(Lobby(5, FF_ON), false, 0, 21);
    Check(l.Offer(Lobby(4, FF_OFF), false, 0, 21) == GuestCopy::T_OLD && l.Shown() == FF_ON, "guest: an older revision changes nothing");
    Option bad = Lobby(9, 3);
    Check(l.Offer(bad, false, 0, 21) == GuestCopy::T_BAD, "guest: a bad value refused");
    // a friend joining: the mission state's value
    GuestCopy j;
    j.FixFrom(FF_OFF, 12, 21, 0x42);
    Check(j.fixed && j.Offer(Start(13, FF_ON, 21, 0x42), true, 0x42, 21) == GuestCopy::T_FIXED && j.Shown() == FF_OFF,
          "guest: a joiner's value from the mission state is fixed");
}

static void Ext()
{
    uint8_t b[kExtBytes];
    Check(EncodeExt(FF_ON, 77, b) == kExtBytes, "ext: 8 bytes");
    uint8_t ff = 9;
    uint32_t rev = 0;
    Check(DecodeExt(b, kExtBytes, &ff, &rev) && ff == FF_ON && rev == 77, "ext: round trip");
    uint8_t c[kExtBytes];
    memcpy(c, b, kExtBytes); c[0] = 2;
    Check(!DecodeExt(c, kExtBytes, &ff, &rev), "ext: an unknown version refused");
    memcpy(c, b, kExtBytes); c[1] = 2;
    Check(!DecodeExt(c, kExtBytes, &ff, &rev), "ext: a value past On refused");
    memcpy(c, b, kExtBytes); c[3] = 1;
    Check(!DecodeExt(c, kExtBytes, &ff, &rev), "ext: a reserved byte refused");
    memcpy(c, b, kExtBytes); Put32(c + 4, 0);
    Check(!DecodeExt(c, kExtBytes, &ff, &rev), "ext: revision 0 refused");
    Check(!DecodeExt(b, kExtBytes - 1, &ff, &rev) && !DecodeExt(nullptr, kExtBytes, &ff, &rev), "ext: a short one refused");
}

// every combination of the eight facts: spared exactly when the rule says so
static void Table()
{
    int spared = 0, total = 0;
    for ( int bits = 0; bits < (1 << 8); bits++ )
        for ( int kind = HIT_PROJECTILE; kind <= HIT_SECTOR; kind++ )
        {
            Hit h;
            h.shared = bits & 1;
            h.setting = (bits & 2) ? FF_ON : FF_OFF;
            h.shooterPlayer = (bits & 4) != 0;
            h.victimDriven = (bits & 8) != 0;
            h.victimStation = (bits & 16) != 0;
            h.sameSide = (bits & 32) != 0;
            h.self = (bits & 64) != 0;
            const bool spare = h.shared && h.setting == FF_OFF && (kind == HIT_PROJECTILE || kind == HIT_MGUN) && h.shooterPlayer &&
                               h.victimDriven && !h.victimStation && h.sameSide && !h.self;
            h.kind = (uint8_t)kind;
            total++;
            spared += Decide(h) == V_SPARED;
            if ( (Decide(h) == V_SPARED) != spare )
                Check(false, "table: bits " + std::to_string(bits) + " kind " + std::to_string(kind));
        }
    Check(spared == 2 * 2, "table: spared in exactly the two direct kinds (bit 7 free: twice each)");
    Check(total == 256 * 4, "table: every row seen");
    // the named cases of the tests
    Hit h;
    h.shared = true;
    h.shooterPlayer = h.victimDriven = h.sameSide = true;
    Check(Decide(h) == V_SPARED, "a player's missile on another player's unit, Off: spared");
    h.kind = HIT_MGUN;
    Check(Decide(h) == V_SPARED, "a player's machine gun on another player's unit, Off: spared");
    h.setting = FF_ON;
    Check(Decide(h) == V_DAMAGE, "the same, On: damage");
    h.setting = FF_OFF;
    h.victimDriven = false;
    Check(Decide(h) == V_DAMAGE, "a player shooting a shared squad unit nobody drives: damage");
    h.victimDriven = true;
    h.kind = HIT_SECTOR;
    Check(Decide(h) == V_DAMAGE, "splash on a driven unit: damage");
    h.kind = HIT_BLAST;
    Check(Decide(h) == V_DAMAGE, "the sled's blast: damage");
    h.kind = HIT_PROJECTILE;
    h.victimStation = true;
    Check(Decide(h) == V_DAMAGE, "the Host Station: damage");
    h.victimStation = false;
    h.shooterPlayer = false;
    Check(Decide(h) == V_DAMAGE, "a computer-driven shooter: damage");
    h.shooterPlayer = true;
    h.sameSide = false;
    Check(Decide(h) == V_DAMAGE, "another side's unit: damage");
    h.sameSide = true;
    h.shared = false;
    Check(Decide(h) == V_DAMAGE, "single player, Skirmish, versus: never spared");
}

int main()
{
    Codec();
    Host();
    Guest();
    Ext();
    Table();
    printf("coop_combat_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
