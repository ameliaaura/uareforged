// Unit tests for src/lan_find.h (games on your home network) and src/lan_ask.h (the host's requests), no network needed.
//   c++ -std=c++14 -Wall -Isrc tests/lan_find_test.cpp -o t
// Covers: the message format (round trips, every wrong magic / version / kind / length / checksum / spare byte / field
// refused, every single-bit change caught), the home-network rules (which interfaces are asked, which sources are
// answered), the rate limit (per source and overall), and the list (appear, refresh in place, age out, rows that keep
// their place, the pre-selected row).
#include "lan_find.h"
#include "lan_ask.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

using namespace LanFind;

static uint32_t IP(int a, int b, int c, int d) { return (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)c << 8 | (uint32_t)d; }

static Answer Sample()
{
    Answer a;
    a.number = 0x12345678;
    a.compat = Compat(2, "dev-abc1234", "beta");
    a.state = S_LOBBY;
    a.seated = 2;
    a.seats = 4;
    a.mission = 25;
    a.session = 0x0BADCAFE;
    a.callsign = "THANDI";
    a.missionName = "Training Mission 3: Hyde Park";
    return a;
}

static Read ParseBytes(const uint8_t *b, size_t n, Kind *k, Answer *a) { return Parse(b, n, k, a); }

static void TestFormat()
{
    uint8_t q[kSize];
    MakeQuestion(q, 0xCAFEF00D, 77);
    CHECK(Ours(q, kSize));
    CHECK(q[0] == 'U' && q[1] == 'A' && q[2] == 'L' && q[3] == 'F' && q[4] == 2 && q[5] == 1 && q[7] == 96);
    Kind k = K_ANSWER;
    Answer got;
    CHECK(Parse(q, kSize, &k, &got) == RD_OK && k == K_QUESTION && got.number == 0xCAFEF00D && got.compat == 77);

    // answer round trip, every field
    const Answer a = Sample();
    uint8_t b[kSize];
    CHECK(MakeAnswer(b, a));
    CHECK(Parse(b, kSize, &k, &got) == RD_OK && k == K_ANSWER);
    CHECK(got.number == a.number && got.compat == a.compat && got.state == S_LOBBY && got.seated == 2 && got.seats == 4 &&
          got.mission == 25 && got.session == 0x0BADCAFE && got.callsign == "THANDI" && got.missionName == a.missionName);
    // the longest callsign and a name in Japanese cut inside its byte limit without breaking a character
    Answer l = a;
    l.callsign = std::string(20, 'Z');
    l.missionName = "";
    for ( int i = 0; i < 20; i++ )
        l.missionName += "\xE8\xA8\x93";   // 60 bytes of three-byte characters
    CHECK(MakeAnswer(b, l));
    CHECK(Parse(b, kSize, &k, &got) == RD_OK && got.callsign == l.callsign && got.missionName.size() == 39 && TextOk(got.missionName));
    // a name that is no UTF-8 is sent empty (the guest names the mission by its id then)
    l.missionName = "\xFF\xFE";
    CHECK(MakeAnswer(b, l) && Parse(b, kSize, &k, &got) == RD_OK && got.missionName.empty());
    // answers that cannot be sent
    Answer bad = a;
    bad.callsign = "";                       CHECK(!MakeAnswer(b, bad));
    bad = a; bad.callsign = "A|B";           CHECK(!MakeAnswer(b, bad));
    bad = a; bad.callsign = std::string(21, 'A'); CHECK(!MakeAnswer(b, bad));
    bad = a; bad.state = 0;                  CHECK(!MakeAnswer(b, bad));
    bad = a; bad.state = 4;                  CHECK(!MakeAnswer(b, bad));
    bad = a; bad.seated = 5;                 CHECK(!MakeAnswer(b, bad));
    bad = a; bad.seats = 5; bad.seated = 1;  CHECK(!MakeAnswer(b, bad));
    bad = a; bad.mission = 0;                CHECK(!MakeAnswer(b, bad));
    bad = a; bad.session = 0;                CHECK(!MakeAnswer(b, bad));

    // refusals
    CHECK(MakeAnswer(b, a));
    uint8_t c[kSize + 8];
    memcpy(c, b, kSize);
    CHECK(Parse(c, kSize - 1, &k, &got) == RD_SIZE);
    CHECK(Parse(c, kSize + 1, &k, &got) == RD_SIZE);
    CHECK(Parse(c, 3, &k, &got) == RD_NOT_OURS);
    c[0] = 'V';                              CHECK(Parse(c, kSize, &k, &got) == RD_NOT_OURS);
    memcpy(c, b, kSize); c[3] = 'G';         CHECK(Parse(c, kSize, &k, &got) == RD_NOT_OURS);
    memcpy(c, b, kSize); c[4] = 3; Seal(c);  CHECK(Parse(c, kSize, &k, &got) == RD_VERSION);   // a later version: ignored
    memcpy(c, b, kSize); c[4] = 0; Seal(c);  CHECK(Parse(c, kSize, &k, &got) == RD_VERSION);
    memcpy(c, b, kSize); c[5] = 3; Seal(c);  CHECK(Parse(c, kSize, &k, &got) == RD_KIND);
    memcpy(c, b, kSize); c[7] = 95; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_SIZE);
    memcpy(c, b, kSize); c[6] = 1; Seal(c);  CHECK(Parse(c, kSize, &k, &got) == RD_SIZE);
    memcpy(c, b, kSize); c[95] ^= 1;         CHECK(Parse(c, kSize, &k, &got) == RD_CHECKSUM);
    memcpy(c, b, kSize); c[19] = 1; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);    // spare bytes
    memcpy(c, b, kSize); c[22] = 1; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
    memcpy(c, b, kSize); c[16] = 0; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);    // state
    memcpy(c, b, kSize); c[16] = 4; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
    memcpy(c, b, kSize); c[17] = 5; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);    // seated > seats
    memcpy(c, b, kSize); c[17] = 0; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
    memcpy(c, b, kSize); c[20] = c[21] = 0; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);   // mission 0
    memcpy(c, b, kSize); memset(c + 88, 0, 4); Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);   // session 0
    memcpy(c, b, kSize); c[4] = 1; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_VERSION);   // the first version (no session)
    memcpy(c, b, kSize); c[24 + 10] = 'X'; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);    // after its zero
    memcpy(c, b, kSize); c[24] = '|'; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
    memcpy(c, b, kSize); memset(c + 24, 0, kCallsignBytes); Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);   // empty callsign (the whole field zero)
    memcpy(c, b, kSize); c[48] = 7; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);          // a control character
    memcpy(c, b, kSize); c[48] = (uint8_t)0xC3; c[49] = 'x'; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);   // broken UTF-8
    // strict text (review C point 6): each re-sealed, so only the field itself is wrong
    {
        const struct { const char *bytes; size_t n; const char *what; } bad[] = {
            {"\xE0\x80\x80", 3, "an overlong zero"},
            {"\xC0\xAF", 2, "an overlong slash"},
            {"\xED\xA0\x80", 3, "a surrogate"},
            {"\xF4\x90\x80\x80", 4, "past U+10FFFF"},
            {"\xC2\x85", 2, "a C1 control (NEL)"},
            {"\xE2\x80\xAE", 3, "a right-to-left override"},
            {"\xE2\x81\xA6", 3, "a left-to-right isolate"},
            {"\xE2\x80\xA8", 3, "a line separator"},
            {"\x7F", 1, "DEL"},
            {"\xEF\xBF\xBE", 3, "a non-character"},
        };
        for ( const auto &x : bad )
        {
            memcpy(c, b, kSize);
            memset(c + 48, 0, kNameBytes);
            memcpy(c + 48, "Park ", 5);
            memcpy(c + 53, x.bytes, x.n);
            Seal(c);
            CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
            CHECK(!TextOk(std::string("Park ") + std::string(x.bytes, x.n)));
        }
        CHECK(TextOk("Тренировочная миссия 3") && TextOk("\xE8\xA8\x93") && TextOk(""));
        // a text field with no zero at all: the name (40 bytes) and the callsign (24)
        memcpy(c, b, kSize); memset(c + 48, 'N', kNameBytes); Seal(c);      CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
        memcpy(c, b, kSize); memset(c + 24, 'C', kCallsignBytes); Seal(c);  CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
        // the longest name that fits (39 bytes and its zero) is read
        memcpy(c, b, kSize); memset(c + 48, 'N', kNameBytes - 1); c[48 + kNameBytes - 1] = 0; Seal(c);
        CHECK(Parse(c, kSize, &k, &got) == RD_OK && got.missionName.size() == kNameBytes - 1);
        // seats past the game's four
        memcpy(c, b, kSize); c[18] = 8; c[17] = 1; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
        memcpy(c, b, kSize); c[18] = 5; c[17] = 5; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
        Answer five = a; five.seats = 5; five.seated = 1; CHECK(!MakeAnswer(c, five));
    }
    // a question carries nothing else
    memcpy(c, q, kSize); c[40] = 'A'; Seal(c); CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
    memcpy(c, q, kSize); c[16] = 1; Seal(c);   CHECK(Parse(c, kSize, &k, &got) == RD_FIELDS);
    // every single-bit change of an answer is caught (never read as another valid answer)
    int caught = 0;
    for ( size_t bit = 0; bit < kSize * 8; bit++ )
    {
        memcpy(c, b, kSize);
        c[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        caught += ParseBytes(c, kSize, &k, &got) != RD_OK;
    }
    CHECK(caught == (int)(kSize * 8));
    // CRC-32 known value ("123456789" -> CBF43926)
    CHECK(Crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u);
    // the version id: equal parts equal, any part different differs, never 0
    CHECK(Compat(2, "dev-abc1234", "beta") == 0x711A136Du);   // a known value: the CRC-32 of "2|dev-abc1234|beta"
    CHECK(Compat(2, "dev-abc1234", "beta") != Compat(3, "dev-abc1234", "beta"));
    CHECK(Compat(2, "dev-abc1234", "beta") != Compat(2, "dev-abc1235", "beta"));
    CHECK(Compat(2, "dev-abc1234", "beta") != Compat(2, "dev-abc1234", ""));
    CHECK(Compat(0, "", "") != 0);
}

static void TestHome()
{
    // ranges
    CHECK(HomeRange(IP(10, 1, 2, 3)) && HomeRange(IP(172, 16, 0, 1)) && HomeRange(IP(172, 31, 255, 1)) && HomeRange(IP(192, 168, 1, 20)) &&
          HomeRange(IP(169, 254, 3, 4)));
    CHECK(!HomeRange(IP(172, 32, 0, 1)) && !HomeRange(IP(172, 15, 0, 1)) && !HomeRange(IP(100, 64, 0, 1)) && !HomeRange(IP(203, 0, 113, 5)) &&
          !HomeRange(IP(198, 51, 100, 7)) && !HomeRange(IP(192, 0, 2, 1)) && !HomeRange(IP(127, 0, 0, 1)) && !HomeRange(IP(8, 8, 8, 8)) &&
          !HomeRange(IP(224, 0, 0, 251)));
    // masks
    CHECK(MaskOk(IP(255, 255, 255, 0)) && MaskOk(IP(255, 0, 0, 0)) && MaskOk(IP(255, 255, 255, 252)));
    CHECK(!MaskOk(IP(255, 255, 255, 254)) && !MaskOk(IP(255, 255, 255, 255)) && !MaskOk(IP(254, 0, 0, 0)) && !MaskOk(0) &&
          !MaskOk(IP(255, 255, 0, 255)));
    Subnet home{IP(192, 168, 1, 20), IP(255, 255, 255, 0)};
    CHECK(home.Broadcast() == IP(192, 168, 1, 255));
    CHECK(AskOn(home));
    CHECK(AskOn(Subnet{IP(10, 0, 0, 5), IP(255, 0, 0, 0)}));
    CHECK(AskOn(Subnet{IP(169, 254, 7, 9), IP(255, 255, 0, 0)}));
    CHECK(!AskOn(Subnet{IP(203, 0, 113, 5), IP(255, 255, 255, 0)}));   // a public interface: never asked on
    CHECK(!AskOn(Subnet{IP(100, 64, 1, 2), IP(255, 192, 0, 0)}));       // carrier-grade / VPN range
    CHECK(!AskOn(Subnet{IP(192, 168, 1, 20), IP(255, 255, 255, 255)})); // a /32 (a tunnel's)
    CHECK(!AskOn(Subnet{IP(192, 168, 1, 255), IP(255, 255, 255, 0)}));
    CHECK(!AskOn(Subnet{IP(127, 0, 0, 1), IP(255, 0, 0, 0)}));
    // sources
    const std::vector<Subnet> mine = {home, Subnet{IP(10, 8, 0, 2), IP(255, 255, 0, 0)}};
    CHECK(FromHome(IP(192, 168, 1, 30), mine, false));
    CHECK(FromHome(IP(10, 8, 77, 1), mine, false));
    CHECK(!FromHome(IP(192, 168, 2, 30), mine, false));      // private, but not on this computer's subnet
    CHECK(!FromHome(IP(10, 9, 0, 1), mine, false));
    CHECK(!FromHome(IP(192, 168, 1, 255), mine, false));     // the subnet's broadcast address
    CHECK(!FromHome(IP(192, 168, 1, 0), mine, false));       // ... and its network address
    CHECK(!FromHome(IP(203, 0, 113, 9), mine, false));       // public: no answer at all
    CHECK(!FromHome(IP(198, 51, 100, 7), mine, false));
    CHECK(!FromHome(IP(100, 64, 1, 2), mine, false));
    CHECK(!FromHome(IP(127, 0, 0, 1), mine, false));         // loopback: test builds only
    CHECK(FromHome(IP(127, 0, 0, 1), mine, true));
    CHECK(!FromHome(IP(192, 168, 1, 30), std::vector<Subnet>(), false));   // no home interface: nobody
    // a public interface's subnet never makes its sources home
    const std::vector<Subnet> pub = {Subnet{IP(203, 0, 113, 5), IP(255, 255, 255, 0)}};
    CHECK(!FromHome(IP(203, 0, 113, 9), pub, false));
}

// which interfaces are asked (review C point 7)
static void TestLinks()
{
    BsdLink w;
    w.up = w.broadcast = true;
    w.linkType = 6;
    w.name = "en0";
    CHECK(BsdLinkEligible(w));
    BsdLink x = w; x.linkType = 71;           CHECK(BsdLinkEligible(x));    // Wi-Fi by its own type
    for ( const char *n : {"bridge100", "vmenet0", "vmnet8", "feth0", "utun3", "awdl0", "llw0", "anpi0", "ap1", "tap0", "vboxnet0",
                           "docker0", "veth12", "zt0", "lo0"} )
    {
        x = w; x.name = n;                    CHECK(!BsdLinkEligible(x));
    }
    x = w; x.linkType = 209;                  CHECK(!BsdLinkEligible(x));   // a bridge by its type (IFT_BRIDGE)
    x = w; x.linkType = -1;                   CHECK(!BsdLinkEligible(x));   // no link-level entry: unknown, not asked
    x = w; x.up = false;                      CHECK(!BsdLinkEligible(x));
    x = w; x.pointToPoint = true;             CHECK(!BsdLinkEligible(x));
    x = w; x.broadcast = false;               CHECK(!BsdLinkEligible(x));
    x = w; x.loopback = true;                 CHECK(!BsdLinkEligible(x));
    // each network once, at most kAskMax, only home ranges
    std::vector<Subnet> out;
    Subnet a; a.addr = IP(192, 168, 1, 5); a.mask = 0xFFFFFF00u;
    Subnet a2 = a; a2.addr = IP(192, 168, 1, 77);   // a second interface on the same network
    CHECK(AddSubnet(&out, a) && !AddSubnet(&out, a2) && out.size() == 1);
    Subnet pub; pub.addr = IP(198, 51, 100, 7); pub.mask = 0xFFFFFF00u;
    CHECK(!AddSubnet(&out, pub) && out.size() == 1);
    for ( int i = 0; i < 20; i++ )
    {
        Subnet n; n.addr = IP(10, (uint8_t)i, 0, 5); n.mask = 0xFFFF0000u;
        AddSubnet(&out, n);
    }
    CHECK(out.size() == kAskMax);
    // duplicates do not use up the room: eight different networks after many copies of one
    std::vector<Subnet> d;
    for ( int i = 0; i < 20; i++ )
        AddSubnet(&d, a);
    for ( int i = 0; i < 7; i++ )
    {
        Subnet n; n.addr = IP(10, (uint8_t)i, 0, 5); n.mask = 0xFFFF0000u;
        CHECK(AddSubnet(&d, n));
    }
    CHECK(d.size() == kAskMax);
}

static void TestRate()
{
    RateLimit r;
    const uint32_t a = IP(192, 168, 1, 30), b = IP(192, 168, 1, 31);
    uint32_t t = 1000;
    // per source: three at once, then one a second
    CHECK(r.Allow(a, t) && r.Allow(a, t) && r.Allow(a, t));
    CHECK(!r.Allow(a, t));
    CHECK(!r.Allow(a, t + 999));
    CHECK(r.Allow(a, t + 1000));
    CHECK(!r.Allow(a, t + 1001));
    // another source has its own
    CHECK(r.Allow(b, t + 1001));
    // a flood from one source: at most one answer a second after the first three
    RateLimit f;
    int answered = 0;
    for ( uint32_t ms = 0; ms < 10000; ms += 10 )
        answered += f.Allow(a, 5000 + ms);
    CHECK(answered >= 11 && answered <= 13);
    // overall: many sources at once get at most the overall burst, then one per 100 ms
    RateLimit g;
    int all = 0;
    for ( int i = 0; i < 100; i++ )
        all += g.Allow(IP(10, 0, 0, (uint8_t)(i + 1)), 2000);
    CHECK(all == (int)RateLimit::kAllBurst);
    CHECK(!g.Allow(IP(10, 0, 1, 1), 2050));
    CHECK(g.Allow(IP(10, 0, 1, 1), 2100));
    // a full table forgets its oldest source and keeps working (no growth)
    RateLimit h;
    for ( int i = 0; i < 200; i++ )
        h.Allow(IP(10, 1, (uint8_t)(i / 250), (uint8_t)(i % 250 + 1)), (uint32_t)(10000 + i * 200));
    size_t used = 0;
    for ( const RateLimit::Bucket &x : h.b )
        used += x.used;
    CHECK(used == RateLimit::kTable);
    // the clock wrapping around does not stop answers
    RateLimit w;
    CHECK(w.Allow(a, 0xFFFFFF00u) && w.Allow(a, 0xFFFFFF00u) && w.Allow(a, 0xFFFFFF00u) && !w.Allow(a, 0xFFFFFF00u));
    CHECK(w.Allow(a, 0x00000400u));
}

static void TestList()
{
    const uint32_t me = Compat(2, "dev-abc1234", "beta");
    List l;
    Answer a = Sample();
    a.compat = me;
    // appear
    l.Saw(IP(192, 168, 1, 20), 61234, a, 1000);
    CHECK(l.games.size() == 1);
    const uint32_t first = l.games[0].id;
    // the same host answering again: refreshed in place (no second row), its new state taken
    Answer a2 = a;
    a2.seated = 3;
    l.Saw(IP(192, 168, 1, 20), 61234, a2, 3500);
    CHECK(l.games.size() == 1 && l.games[0].id == first && l.games[0].a.seated == 3 && l.games[0].lastAt == 3500);
    // a second host: a second row after the first; the first keeps its place
    Answer b = a;
    b.callsign = "PIETER";
    l.Saw(IP(192, 168, 1, 21), 61234, b, 3600);
    CHECK(l.games.size() == 2 && l.games[0].id == first && l.games[1].a.callsign == "PIETER");
    // which answers the finder takes (the same rule Finder::Read uses): this round's or the last round's number, the
    // game's port, a home source on this computer's subnets; test builds: exactly a loopback target
    {
        Subnet home; home.addr = IP(192, 168, 1, 5); home.mask = 0xFFFFFF00u;
        const std::vector<Subnet> mine = {home};
        Answer r = a;
        r.number = 77;
        CHECK(AnswerCounts(IP(192, 168, 1, 20), 61234, r, 77, 66, 61234, mine, nullptr));
        CHECK(AnswerCounts(IP(192, 168, 1, 20), 61234, r, 88, 77, 61234, mine, nullptr));     // the last round's
        CHECK(!AnswerCounts(IP(192, 168, 1, 20), 61234, r, 88, 99, 61234, mine, nullptr));    // an older round's
        CHECK(!AnswerCounts(IP(192, 168, 1, 20), 61235, r, 77, 66, 61234, mine, nullptr));    // another port
        CHECK(!AnswerCounts(IP(192, 168, 2, 20), 61234, r, 77, 66, 61234, mine, nullptr));    // another subnet
        CHECK(!AnswerCounts(IP(203, 0, 113, 9), 61234, r, 77, 66, 61234, mine, nullptr));     // a public address
        CHECK(!AnswerCounts(IP(127, 0, 0, 1), 61234, r, 77, 66, 61234, mine, nullptr));       // loopback (no test)
        Answer z = r;
        z.number = 0;
        CHECK(!AnswerCounts(IP(192, 168, 1, 20), 61234, z, 0, 0, 61234, mine, nullptr));      // no question asked
        const std::vector<std::pair<uint32_t, uint16_t>> t = {{IP(127, 0, 0, 1), 61651}};
        CHECK(AnswerCounts(IP(127, 0, 0, 1), 61651, r, 77, 66, 61234, mine, &t));
        CHECK(!AnswerCounts(IP(127, 0, 0, 1), 61652, r, 77, 66, 61234, mine, &t));
        CHECK(!AnswerCounts(IP(192, 168, 1, 20), 61234, r, 77, 66, 61234, mine, &t));         // a test asks nobody else
    }
    // the same address at another port is another game in the list (two games on one computer)
    l.Saw(IP(192, 168, 1, 21), 61235, b, 3700);
    CHECK(l.games.size() == 3);
    // age out: silent for kGoneMs
    CHECK(!l.Age(3500 + kGoneMs - 1));
    l.Saw(IP(192, 168, 1, 21), 61234, b, 9000);
    l.Saw(IP(192, 168, 1, 21), 61235, b, 9000);
    CHECK(l.Age(3500 + kGoneMs));
    CHECK(l.games.size() == 2 && l.Find(first) == nullptr && l.games[0].a.callsign == "PIETER");
    // ids are never reused
    l.Saw(IP(192, 168, 1, 20), 61234, a, 12000);
    CHECK(l.games.size() == 3 && l.games[2].id != first && l.Find(l.games[2].id) == &l.games[2]);
    // rows shown: all when they fit; else kShown - 1 and a count; the ones that can be joined first (review C point 9)
    List m;
    for ( int i = 0; i < 20; i++ )
        m.Saw(IP(192, 168, 1, (uint8_t)(30 + i)), 61234, a, 1000);
    size_t more = 0;
    std::vector<const Game *> rows = Rows(m, me, &more);
    CHECK(m.games.size() == kListMax && rows.size() == kShown - 1 && more == kListMax - (kShown - 1) && rows[0] == &m.games[0]);
    {
        List f4;
        Answer fullA = a;
        fullA.seated = fullA.seats;
        for ( int i = 0; i < 4; i++ )
            f4.Saw(IP(192, 168, 5, (uint8_t)(10 + i)), 61234, fullA, 1000);   // four full games first
        Answer otherV = a;
        otherV.compat = me ^ 1;
        f4.Saw(IP(192, 168, 5, 20), 61234, otherV, 1000);
        f4.Saw(IP(192, 168, 5, 30), 61234, a, 1000);                           // the one that can be joined comes last
        rows = Rows(f4, me, &more);
        CHECK(rows.size() == kShown - 1 && more == 3 && rows[0]->ip == IP(192, 168, 5, 30));
        CHECK(JoinableCount(f4, me) == 1 && PreSelect(f4, me, false, false, false) == rows[0]->id);
        List two;
        two.Saw(IP(192, 168, 5, 10), 61234, fullA, 1000);
        two.Saw(IP(192, 168, 5, 30), 61234, a, 1000);
        rows = Rows(two, me, &more);
        CHECK(rows.size() == 2 && more == 0 && rows[0]->ip == IP(192, 168, 5, 30) && rows[1]->ip == IP(192, 168, 5, 10));
    }
    m.Clear();
    CHECK(m.games.empty() && Rows(m, me, &more).empty() && more == 0);
    // a socket that could not be opened is tried again later and later, at most every 30 s
    CHECK(RetryMs(1) == 1000 && RetryMs(2) == 2000 && RetryMs(3) == 4000 && RetryMs(6) == 30000 && RetryMs(50) == 30000);

    // can join
    Answer s = a;
    CHECK(CanJoin(s, me) == CAN_JOIN);
    s.seated = 4;                    CHECK(CanJoin(s, me) == FULL);
    s = a; s.state = S_RUNNING_CLOSED; CHECK(CanJoin(s, me) == IN_MISSION);
    s = a; s.state = S_RUNNING_OPEN;   CHECK(CanJoin(s, me) == CAN_JOIN_RUNNING && Joinable(CanJoin(s, me)));
    s.seated = 4;                    CHECK(CanJoin(s, me) == FULL);
    s = a; s.compat = me + 1;        CHECK(CanJoin(s, me) == OTHER_VERSION && !Joinable(CanJoin(s, me)));
    s.state = S_RUNNING_CLOSED;      CHECK(CanJoin(s, me) == OTHER_VERSION);   // the version first: nothing else helps
    s = a; s.compat = 0;             CHECK(CanJoin(s, 0) == OTHER_VERSION);    // unknown versions are never joinable
    s = a;                           CHECK(CanJoin(s, 0) == OTHER_VERSION);

    // what an answer did: new, changed, the same, ignored (the list full)
    {
        List w;
        Answer x = a;
        CHECK(w.Saw(IP(192, 168, 1, 40), 61234, x, 100) == SEEN_NEW);
        CHECK(w.Saw(IP(192, 168, 1, 40), 61234, x, 200) == SEEN_SAME && w.games[0].lastAt == 200);
        x.seated = 3;
        CHECK(w.Saw(IP(192, 168, 1, 40), 61234, x, 300) == SEEN_CHANGED);
        const uint32_t was = w.games[0].id;
        // the host started a new session at the same address: another game (a new id), the old one gone
        Answer y = x;
        y.session = x.session + 1;
        // ... within the round that address answered already: folded (a sender that keeps changing its answer cannot
        // churn the list or the log); the next round replaces
        CHECK(w.Saw(IP(192, 168, 1, 40), 61234, y, 350) == SEEN_FOLDED && w.games.size() == 1 && w.games[0].id == was);
        y.number = x.number + 1;
        CHECK(w.Saw(IP(192, 168, 1, 40), 61234, y, 400) == SEEN_NEW && w.games.size() == 1 && w.games[0].id != was && !w.Find(was));
        // another callsign at the same address: another game too
        const uint32_t was2 = w.games[0].id;
        Answer z = y;
        z.callsign = "AISHA";
        z.number = y.number + 1;
        CHECK(w.Saw(IP(192, 168, 1, 40), 61234, z, 500) == SEEN_NEW && w.games.size() == 1 && w.games[0].id != was2);
        for ( int i = 0; i < 40; i++ )
            w.Saw(IP(192, 168, 2, (uint8_t)i), 61234, a, 600);
        CHECK(w.games.size() == kListMax);
        CHECK(w.Saw(IP(192, 168, 3, 1), 61234, a, 700) == SEEN_IGNORED && w.games.size() == kListMax);
        // fresh: answered within kGoneMs (Age may not have run yet)
        CHECK(w.Fresh(w.games[0].id, 500 + kGoneMs - 1) && !w.Fresh(w.games[0].id, 500 + kGoneMs) && !w.Fresh(0, 500));
    }
    // M5: a sender that keeps changing its answer within one round adds nothing (folded, list and rows unchanged), the
    // rows are built again only when what they show changes, and the log says counts at most once per interval
    {
        List f;
        Answer x = a;
        x.number = 77;
        CHECK(f.Saw(IP(192, 168, 1, 41), 61234, x, 100) == SEEN_NEW);
        const uint32_t first = f.games[0].id;
        const uint64_t sig0 = ShownSig(f, me);
        int folded = 0;
        for ( int i = 0; i < 200; i++ )
        {
            Answer v = x;
            v.session = x.session + 1 + (uint32_t)i;
            v.callsign = i & 1 ? "THANDI" : "SIPHO";
            folded += f.Saw(IP(192, 168, 1, 41), 61234, v, 101 + (uint32_t)i) == SEEN_FOLDED;
        }
        CHECK(folded == 200 && f.games.size() == 1 && f.games[0].id == first && ShownSig(f, me) == sig0);
        // the same game answering the same again (any round): nothing shown changed
        x.number = 78;
        CHECK(f.Saw(IP(192, 168, 1, 41), 61234, x, 400) == SEEN_SAME && ShownSig(f, me) == sig0);
        // a seat taken: shown
        x.seated++;
        CHECK(f.Saw(IP(192, 168, 1, 41), 61234, x, 500) == SEEN_CHANGED && ShownSig(f, me) != sig0);
        const uint64_t sig1 = ShownSig(f, me);
        // the same callsign, mission and seats but another game (a new id): shown (a press on the old row must not act on it)
        Answer w2 = x;
        w2.number = 79;
        w2.session = x.session + 9;
        CHECK(f.Saw(IP(192, 168, 1, 41), 61234, w2, 600) == SEEN_NEW && ShownSig(f, me) != sig1);
        // a game beyond the shown rows changes nothing shown but the "more" count
        List big;
        for ( int i = 0; i < (int)kShown + 3; i++ )
            big.Saw(IP(192, 168, 4, (uint8_t)(i + 1)), 61234, a, 100);
        const uint64_t bigSig = ShownSig(big, me);
        Answer last = a;
        last.seated = (uint8_t)(a.seated + 1);
        CHECK(big.Saw(IP(192, 168, 4, (uint8_t)(kShown + 3)), 61234, last, 200) == SEEN_CHANGED && ShownSig(big, me) == bigSig);
        // the log: once at the first count, then not again within kSayEveryMs, then once; never with nothing to say
        LogCounts c;
        CHECK(!c.Due(1000));
        c.fresh = 1;
        CHECK(c.Due(1000));
        c.Reset();
        for ( uint32_t t = 1001; t < 1000 + LogCounts::kSayEveryMs; t += 7 )
        {
            c.folded++;
            CHECK(!c.Due(t));
        }
        CHECK(c.Due(1000 + LogCounts::kSayEveryMs) && c.folded > 1000);
        c.Reset();
        c.gone = 1;
        CHECK(!c.Due(1001 + LogCounts::kSayEveryMs) && c.Due(1002 + LogCounts::kSayEveryMs, true));
    }
    // S1: Try again on a list join goes only to the very game chosen: the same session, address, port and callsign, fresh
    {
        List r;
        Answer x = a;
        x.number = 5;
        r.Saw(IP(192, 168, 1, 60), 61234, x, 1000);
        const Listing pick = ListingOf(r.games[0]);
        CHECK(SameListing(r, pick, 1000 + kGoneMs - 1) == &r.games[0]);
        CHECK(!SameListing(r, pick, 1000 + kGoneMs));                    // not answered lately: not fresh
        CHECK(!SameListing(r, Listing(), 1000));                         // nothing chosen
        Listing other = pick;
        other.port++;
        CHECK(!SameListing(r, other, 1000));                             // another port
        other = pick;
        other.ip++;
        CHECK(!SameListing(r, other, 1000));                             // another address
        // the host restarted (a new session) at the same address and port: a replacement, never the game chosen
        Answer y = x;
        y.number = 6;
        y.session = x.session + 1;
        CHECK(r.Saw(IP(192, 168, 1, 60), 61234, y, 2000) == SEEN_NEW && !SameListing(r, pick, 2000));
        // another program with the same session number but another callsign: not it either
        List q;
        Answer z = x;
        z.callsign = "PIETER";
        q.Saw(IP(192, 168, 1, 60), 61234, z, 1000);
        CHECK(!SameListing(q, pick, 1000));
    }
    // M4: the automatic rejoin of a game joined from the list goes only to that very game, and only when it can be joined
    {
        List r;
        Answer x = a;
        x.number = 5;
        CHECK(RejoinGate(r, Listing(), 1000, me) == G_TRY);              // a join by invite or address: as before
        r.Saw(IP(192, 168, 1, 60), 61234, x, 1000);
        const Listing pick = ListingOf(r.games[0]);
        CHECK(RejoinGate(r, pick, 1000, me) == G_TRY);                   // that game, in its lobby
        Answer closed = x;
        closed.number = 6;
        closed.state = S_RUNNING_CLOSED;                                 // its host on the debriefing
        r.Saw(IP(192, 168, 1, 60), 61234, closed, 1100);
        CHECK(RejoinGate(r, pick, 1100, me) == G_HOLD);
        Answer full = x;
        full.number = 7;
        full.seated = full.seats;
        r.Saw(IP(192, 168, 1, 60), 61234, full, 1200);
        CHECK(RejoinGate(r, pick, 1200, me) == G_HOLD);
        CHECK(RejoinGate(r, pick, 1200, me + 1) == G_HOLD);              // another version: never tried either
        CHECK(RejoinGate(r, pick, 1200 + kGoneMs, me) == G_UNSEEN);      // silent lately
        CHECK(RejoinGate(List(), pick, 1000, me) == G_UNSEEN);           // not seen yet
        // the host's game restarted at that address (a new session), or another program took it: never joined by itself
        List n;
        Answer y = x;
        y.session = x.session + 1;
        n.Saw(IP(192, 168, 1, 60), 61234, y, 1000);
        CHECK(RejoinGate(n, pick, 1000, me) == G_OTHER);
        CHECK(RejoinGate(n, pick, 1000 + kGoneMs, me) == G_UNSEEN);      // (a silent one decides nothing)
        List c;
        Answer z = x;
        z.callsign = "PIETER";
        c.Saw(IP(192, 168, 1, 60), 61234, z, 1000);
        CHECK(RejoinGate(c, pick, 1000, me) == G_OTHER);
        List p2;
        p2.Saw(IP(192, 168, 1, 60), 61235, y, 1000);                     // another port: not that address, not that game
        CHECK(RejoinGate(p2, pick, 1000, me) == G_UNSEEN);
    }
    // acting on a game: down on one game, it expires, the rows move up, up on the same row (now another game): nothing
    {
        List t;
        t.Saw(IP(192, 168, 1, 50), 61234, a, 1000);   // row 0: game A
        Answer bb = a;
        bb.callsign = "SIPHO";
        t.Saw(IP(192, 168, 1, 51), 61234, bb, 1000);  // row 1: game B
        const uint32_t ga = t.games[0].id, gb = t.games[1].id;
        size_t mo = 0;
        const uint32_t pressed = Rows(t, me, &mo)[0]->id;   // down on row 0
        t.Saw(IP(192, 168, 1, 51), 61234, bb, 9000);  // B keeps answering, A falls silent
        CHECK(t.Age(1000 + kGoneMs) && t.games.size() == 1);
        const std::vector<const Game *> after = Rows(t, me, &mo);
        const uint32_t releasedOn = after.empty() ? 0 : after[0]->id;   // the rebuilt row 0 shows B now
        // the page's click rule compares the row's level, the game's id: the same place now holds another id
        CHECK(pressed == ga && releasedOn == gb && pressed != releasedOn && ga != 0 && gb != 0);
    }
    // the interfaces changed
    {
        Subnet s1, s2;
        s1.addr = IP(192, 168, 1, 5); s1.mask = 0xFFFFFF00u;
        s2.addr = IP(10, 0, 0, 5);    s2.mask = 0xFF000000u;
        CHECK(SameSubnets({s1, s2}, {s1, s2}) && SameSubnets({}, {}));
        CHECK(!SameSubnets({s1}, {s1, s2}) && !SameSubnets({s1}, {s2}));
    }

    // pre-selection
    List p;
    CHECK(PreSelect(p, me, false, false, false) == 0);
    p.Saw(IP(192, 168, 1, 20), 61234, a, 1000);
    const uint32_t only = p.games[0].id;
    CHECK(PreSelect(p, me, false, false, false) == only);
    CHECK(PreSelect(p, me, true, false, false) == 0);    // an invite is offered
    CHECK(PreSelect(p, me, false, true, false) == 0);    // something typed in the box
    CHECK(PreSelect(p, me, false, false, true) == 0);    // the player moved
    Answer full = a;
    full.seated = 4;
    p.Saw(IP(192, 168, 1, 21), 61234, full, 1000);      // a second game that cannot be joined: still one joinable
    CHECK(PreSelect(p, me, false, false, false) == only);
    Answer other = a;
    other.compat = me ^ 0x55;
    p.Saw(IP(192, 168, 1, 22), 61234, other, 1000);
    CHECK(PreSelect(p, me, false, false, false) == only);
    p.Saw(IP(192, 168, 1, 23), 61234, a, 1000);         // two joinable: no choice made for the player
    CHECK(PreSelect(p, me, false, false, false) == 0);

    // the quiet line
    List e;
    CHECK(QuietLine(e, 0, false, false) == Q_LOOKING);
    CHECK(QuietLine(e, kAskEveryMs + 1499, false, false) == Q_LOOKING);
    CHECK(QuietLine(e, kAskEveryMs + 1500, false, false) == Q_NOTHING);
    CHECK(QuietLine(e, 100, true, false) == Q_NO_NETWORK);
    CHECK(QuietLine(e, 100, false, true) == Q_BLOCKED);
    CHECK(QuietLine(p, 100000, true, true) == Q_NONE);
}

// a sentence with a network message's values: the values are never read as a format (review: a callsign "50%")
static void TestFill()
{
    CHECK(Fill("%s's game is full (%d of %d seats taken).", {"THANDI", "4", "4"}) == "THANDI's game is full (4 of 4 seats taken).");
    for ( const char *name : {"50%", "%s%d%n", "{}", "{0}{1:>9}", "%%", "A%{x}%", "%"} )
    {
        const std::string n = name;
        CHECK(Fill("%s is full (%d of %d)", {n, "4", "4"}) == n + " is full (4 of 4)");
        CHECK(Fill("Press Enter to join %s's game.", {n}) == "Press Enter to join " + n + "'s game.");
    }
    CHECK(Fill("100%% sure, %s", {"X"}) == "100% sure, X");
    CHECK(Fill("%s and %s", {"A"}) == "A and ");         // a value too few: empty, no throw
    CHECK(Fill("no values", {"A", "B"}) == "no values");  // too many: unused
    CHECK(Fill("ends with %", {}) == "ends with %");
}

// the host's option: Off until the player turns it on; no file, an unreadable file or a file without the line is Off
void TestShowOption()
{
    CHECK(!LanFind::kShowDefault);   // the host's option is Off by default
    CHECK(!LanFind::ShowOn(false, std::string()));   // no file (or one that could not be read): Off
    CHECK(!LanFind::ShowOn(false, "show_on_home_network 1\n"));   // a file that could not be read counts as none, whatever it held
    CHECK(!LanFind::ShowOn(true, "; nothing here\n"));   // a file without the line: Off
    CHECK(!LanFind::ShowOn(true, "show_on_home_network 2\nshow_on_home_network x\n"));   // a line with another value: Off
    CHECK(LanFind::ShowOn(true, "; co-op host\nshow_on_home_network 1\r\n"));   // the player's On is kept
    CHECK(!LanFind::ShowOn(true, "show_on_home_network 0\n"));   // the player's Off is kept
}

// the host's requests: a keyless joiner from the home network (src/lan_ask.h)
void TestAsk()
{
    using namespace LanAsk;
    const uint8_t ipA[4] = {192, 168, 1, 20}, ipB[4] = {192, 168, 1, 21}, ipC[4] = {10, 0, 0, 5}, ipD[4] = {10, 0, 0, 6},
                  ipE[4] = {10, 0, 0, 7};
    const std::string a = Endpoint(4, ipA, 4000, 0), sa = Source(4, ipA, 0), a2 = Endpoint(4, ipA, 4001, 0);
    const std::string b = Endpoint(4, ipB, 4000, 0), sb = Source(4, ipB, 0);
    const std::string c = Endpoint(4, ipC, 4000, 0), sc = Source(4, ipC, 0), d = Endpoint(4, ipD, 4000, 0), sd = Source(4, ipD, 0);
    const std::string e = Endpoint(4, ipE, 4000, 0), se = Source(4, ipE, 0);
    CHECK(sa == Source(4, ipA, 0) && a != a2 && Source(4, ipA, 0) != Source(4, ipB, 0));   // one computer, two ports: one source
    // IPv6 link-local: the interface is part of the endpoint and the source (two links, the same address: two peers)
    uint8_t ll[16] = {0xfe, 0x80};
    ll[15] = 9;
    CHECK(Endpoint(6, ll, 4000, 2) != Endpoint(6, ll, 4000, 3) && Source(6, ll, 2) != Source(6, ll, 3));
    Request r;
    const uint32_t S = 41;   // the hosted session

    // private (not open): refused, nothing kept
    Table t;
    CHECK(t.Ask(a, sa, "THANDI", true, 1000) == REFUSE && t.Pending() == 0);
    t.Open(true, S, 1000);
    CHECK(t.Ask(a, sa, "THANDI", true, 1000) == ASKING);
    CHECK(t.Ask(a, sa, "THANDI", true, 2000) == ASKING && t.Pending() == 1);   // its next join: the same request
    // the same endpoint with another name never gets this request (the answer is for the name the player sees)
    CHECK(t.Ask(a, sa, "MALLORY", true, 2100) == DENIED && t.Pending() == 1 && t.Count().otherName == 1);
    CHECK(t.First(&r) && r.name == "THANDI" && r.id != 0);
    // an answer only for a request the player has seen
    CHECK(!t.Decide(r.id, true, 2200));
    t.Show(r.id, 2200);
    CHECK(!t.Decide(r.id + 99, false, 3000));
    CHECK(t.Decide(r.id, true, 3000) && !t.Decide(r.id, false, 3001));   // a second answer changes nothing
    CHECK(t.Ask(a, sa, "THANDI", true, 3100) == LET_IN && t.Granted() == 1);   // (asking again uses nothing up)
    // the seat: only for this endpoint and this name, once
    CHECK(t.Admit(a, "MALLORY", 3200) == DENIED && t.Granted() == 1);
    CHECK(t.Admit(a2, "THANDI", 3200) == DENIED && t.Granted() == 1);
    CHECK(t.Admit(a, "THANDI", 3200) == LET_IN && t.Granted() == 0 && t.Count().admitted == 1);
    CHECK(t.Admit(a, "THANDI", 3300) == DENIED && t.Count().admitted == 1);   // a second seat needs a second LET IN

    // a grant is gone when the lobby stops being open (the option Off, the page left, a mission begins), and when
    // another hosted session starts
    Table g;
    g.Open(true, S, 0);
    CHECK(g.Ask(b, sb, "PIETER", true, 0) == ASKING && g.First(&r));
    g.Show(r.id, 0);
    CHECK(g.Decide(r.id, true, 100) && g.Granted() == 1);
    g.Open(false, S, 200);
    CHECK(g.Granted() == 0 && g.Pending() == 0 && g.Count().closed == 1);
    g.Open(true, S, 300);
    CHECK(g.Admit(b, "PIETER", 300) == DENIED && g.Ask(b, sb, "PIETER", true, 300) == DENIED);   // (one new request per 5 s)
    CHECK(g.Ask(b, sb, "PIETER", true, kSourceEveryMs) == ASKING && g.First(&r));
    g.Show(r.id, kSourceEveryMs);
    CHECK(g.Decide(r.id, true, kSourceEveryMs + 100));
    g.Open(true, S + 1, kSourceEveryMs + 200);   // a new listener: a new session
    CHECK(g.Granted() == 0 && g.Admit(b, "PIETER", kSourceEveryMs + 200) == DENIED);
    CHECK(!g.Decide(r.id, true, kSourceEveryMs + 300));   // (an answer to the last session's request does nothing)

    // names: one the lobby would not take is refused (never shown as "?"); two the player could not tell apart neither
    Table n;
    n.Open(true, S, 0);
    CHECK(n.Ask(a, sa, "BAD|NAME", false, 0) == REFUSE && n.Pending() == 0 && n.Count().badName == 1);
    CHECK(n.Ask(a, sa, std::string(LanAsk::kNameMax + 1, 'W'), true, 0) == REFUSE && n.Pending() == 0);
    CHECK(n.Ask(a, sa, "SIPHO", true, 0) == ASKING);
    CHECK(n.Ask(b, sb, "sipho", true, 0) == REFUSE && n.Count().ambiguous == 1 && n.Pending() == 1);

    // one computer: one request, whatever its port; a refusal (or no answer) keeps it quiet a while; and no more than
    // one new request from it every kSourceEveryMs
    Table q;
    q.Open(true, S, 0);
    CHECK(q.Ask(a, sa, "AISHA", true, 0) == ASKING && q.Ask(a2, sa, "AISHA2", true, 10) == DENIED && q.Count().perSource == 1);
    CHECK(q.First(&r));
    q.Show(r.id, 20);
    CHECK(q.Decide(r.id, false, 100));                                      // REFUSE
    CHECK(q.Ask(a2, sa, "AISHA", true, 200) == DENIED);                       // from another port right after: no
    CHECK(q.Ask(a, sa, "AISHA", true, 300) == DENIED);                        // ... nor its own repeats (the answer)
    CHECK(q.Ask(a2, sa, "AISHA", true, 100 + kKeepMs) == DENIED && q.Count().quiet >= 1);   // answer forgotten, still quiet
    CHECK(q.Ask(a2, sa, "AISHA", true, 100 + kQuietMs - 1) == DENIED);
    CHECK(q.Ask(a2, sa, "AISHA", true, 100 + kQuietMs) == ASKING);            // later: a new request (quiet over)
    Table q2;
    q2.Open(true, S, 0);
    CHECK(q2.Ask(a, sa, "AISHA", true, 0) == ASKING && q2.First(&r));
    q2.Show(r.id, 0);
    CHECK(q2.Decide(r.id, true, 10) && q2.Admit(a, "AISHA", 20) == LET_IN);
    CHECK(q2.Ask(a2, sa, "AISHA", true, kSourceEveryMs - 1) == DENIED && q2.Ask(a2, sa, "AISHA", true, kSourceEveryMs) == ASKING);

    // at most kPendingMax wait at once, and at most kBudget new requests a minute overall
    Table m;
    m.Open(true, S, 0);
    CHECK(m.Ask(a, sa, "A", true, 0) == ASKING && m.Ask(b, sb, "B", true, 0) == ASKING && m.Ask(c, sc, "C", true, 0) == ASKING);
    CHECK(m.Ask(d, sd, "D", true, 0) == DENIED && m.Count().full == 1 && m.Pending() == kPendingMax);
    // the names waiting behind the one shown, for the player to see; the oldest is shown first
    CHECK(m.First(&r) && r.name == "A" && m.Behind().size() == 2 && m.Behind()[0] == "B" && m.Behind()[1] == "C");
    m.Show(r.id, 0);
    CHECK(m.Decide(r.id, false, 10) && m.First(&r) && r.name == "B");
    CHECK(m.Ask(e, se, "E", true, 20) == ASKING);   // a place came free (4 asked so far)
    m.Open(false, S, 30);
    m.Open(true, S, 40);
    const uint8_t ip5[4] = {10, 0, 1, 5}, ip6[4] = {10, 0, 1, 6}, ip7[4] = {10, 0, 1, 7};
    CHECK(m.Ask(Endpoint(4, ip5, 1, 0), Source(4, ip5, 0), "F", true, 50) == ASKING);
    CHECK(m.Ask(Endpoint(4, ip6, 1, 0), Source(4, ip6, 0), "G", true, 60) == ASKING);   // the sixth this minute
    CHECK(m.Ask(Endpoint(4, ip7, 1, 0), Source(4, ip7, 0), "H", true, 70) == DENIED && m.Count().budget == 1);
    CHECK(m.Ask(Endpoint(4, ip7, 1, 0), Source(4, ip7, 0), "H", true, kBudgetMs) == ASKING);   // a minute after the first

    // the 30 s start when the player sees the request: one waiting behind another never runs out unseen
    Table w;
    w.Open(true, S, 0);
    CHECK(w.Ask(a, sa, "FIRST", true, 0) == ASKING && w.Ask(b, sb, "SECOND", true, 0) == ASKING && w.First(&r));
    w.Show(r.id, 0);
    w.Expire(kWaitMs);   // the first runs out (never answered) ...
    CHECK(w.Count().timedOut == 1 && w.First(&r) && r.name == "SECOND" && !r.shown);   // ... the second was never shown: still waiting
    w.Show(r.id, kWaitMs);
    CHECK(w.Ask(b, sb, "SECOND", true, 2 * kWaitMs - 1) == ASKING);
    CHECK(w.Ask(b, sb, "SECOND", true, 2 * kWaitMs) == DENIED && w.Count().timedOut == 2);
    // a request never shown (the lobby not drawn) ends after kQueueMs
    Table u;
    u.Open(true, S, 0);
    CHECK(u.Ask(a, sa, "U", true, 0) == ASKING && u.Ask(a, sa, "U", true, kQueueMs - 1) == ASKING && u.Ask(a, sa, "U", true, kQueueMs) == DENIED);

    // exactly 30,000 ms: Decide expires first (no Ask or Expire before it)
    Table x;
    x.Open(true, S, 1000);
    CHECK(x.Ask(a, sa, "X", true, 1000) == ASKING && x.First(&r));
    x.Show(r.id, 1000);
    CHECK(!x.Decide(r.id, true, 1000 + kWaitMs) && x.Count().timedOut == 1 && x.Admit(a, "X", 1000 + kWaitMs) == DENIED);
    Table y;
    y.Open(true, S, 1000);
    CHECK(y.Ask(a, sa, "Y", true, 1000) == ASKING && y.First(&r));
    y.Show(r.id, 1000);
    CHECK(y.Decide(r.id, true, 1000 + kWaitMs - 1));
    // a time read a little before the request was made (another thread's older tick): no time at all, never 49 days
    Table z;
    z.Open(true, S, 5000);
    CHECK(z.Ask(a, sa, "Z", true, 5000) == ASKING && z.First(&r));
    z.Show(r.id, 5000);
    z.Expire(4990);
    CHECK(z.Pending() == 1 && z.Decide(r.id, true, 4995));
    // the clock wrapping (SDL ticks after 49 days) does not end a request early
    Table wr;
    wr.Open(true, S, 0xFFFFFF00u);
    CHECK(wr.Ask(a, sa, "W", true, 0xFFFFFF00u) == ASKING && wr.First(&r));
    wr.Show(r.id, 0xFFFFFF00u);
    CHECK(wr.Ask(a, sa, "W", true, 0x00000100u) == ASKING);
}

// the lobby's choice around a request (src/lan_ask.h Focus): what a refresh may and may not choose
void TestAskFocus()
{
    using namespace LanAsk;
    bool commit = false;
    // the host's Network (advanced) page: the invite's row is row 2 and chosen (to copy the code). A request arrives in
    // the frame a router result builds the rows directly: the request's rows take the top (its line 0, REFUSE 1, LET IN 2)
    Focus f;
    CHECK(f.AfterBuild(0, -1, -1, 2, &commit) == -1 && !commit);
    CHECK(f.AfterBuild(7, 1, 2, 2, &commit) == 1 && commit);   // the direct build: REFUSE chosen, the barrier set
    CHECK(!f.KeyMayLetIn(7));                                    // Enter meant for the invite cannot let anyone in
    CHECK(f.AfterBuild(7, 1, 2, 1, &commit) == -1 && !commit);   // the Rebuild later in the frame: nothing new, REFUSE stays
    // an old row index (or the rows moving) lands on LET IN: never left there, never armed
    CHECK(f.AfterBuild(7, 1, 2, 2, &commit) == 1 && !commit && !f.KeyMayLetIn(7));
    // the player moves to LET IN: now a key may let it in
    f.PlayerChose(2, 2);
    CHECK(f.KeyMayLetIn(7) && f.AfterBuild(7, 1, 2, 2, &commit) == -1);
    // the next request comes up while LET IN is chosen (the first was answered or ran out): REFUSE again, disarmed
    CHECK(f.AfterBuild(8, 1, 2, 2, &commit) == 1 && commit && !f.KeyMayLetIn(8) && !f.KeyMayLetIn(7));
    f.PlayerChose(1, 2);   // (a move to REFUSE arms nothing)
    CHECK(!f.KeyMayLetIn(8));
    // the request goes: a change (the barrier), and nothing to choose for it
    CHECK(f.AfterBuild(0, -1, -1, 5, &commit) == -1 && commit && !f.KeyMayLetIn(8));

    // the lobby keeps its last row among the 20 drawn: blank rows give their place (from the end backwards, never
    // above `from`); every mix of top rows, request rows and actions that fits in non-blank rows fits
    struct R { bool blank; };
    for ( int top = 8; top <= 9; top++ )
        for ( int ask = 0; ask <= 4; ask += 4 )
            for ( int actions = 4; actions <= 7; actions++ )
                for ( int blanks = 0; blanks <= 3; blanks++ )
                {
                    std::vector<R> rows;
                    for ( int i = 0; i < top; i++ )
                        rows.push_back({false});
                    for ( int i = 0; i < blanks; i++ )
                        rows.push_back({true});
                    for ( int i = 0; i < ask; i++ )
                        rows.push_back({i == 3});   // (the request's last row: blank when nobody waits behind it)
                    for ( int i = 0; i < actions; i++ )
                        rows.push_back({false});
                    size_t solid = 0;
                    for ( const R &x : rows )
                        solid += !x.blank;
                    const bool fits = FitRows(rows, 19, 0, [](const R &x) { return x.blank; });
                    CHECK(fits == (solid <= 19) && (!fits || rows.size() <= 19));
                }
    // the reviewer's case: eight top rows, a blank, the request, seven actions: Leave is row 19 (of 0..19)
    std::vector<R> worst;
    for ( int i = 0; i < 8; i++ )
        worst.push_back({false});
    worst.push_back({true});
    for ( int i = 0; i < 4; i++ )
        worst.push_back({i == 3});
    for ( int i = 0; i < 7; i++ )
        worst.push_back({false});
    CHECK(worst.size() == 20 && FitRows(worst, 19, 0, [](const R &x) { return x.blank; }) && worst.size() == 19);
}

// the key-cap while a request's question shows: on the chosen answer or nowhere, never on the strip's own row (the
// host's "Copy the invite again" with REFUSE chosen)
static void TestCue()
{
    CHECK(LanAsk::CueRow(false, false, 4, 9) == 9);    // no question: the strip's row
    CHECK(LanAsk::CueRow(false, false, 4, -1) == -1);
    CHECK(LanAsk::CueRow(true, true, 4, 9) == 4);      // REFUSE (row 4) chosen, the strip names the copy row (9): row 4
    CHECK(LanAsk::CueRow(true, true, 5, 9) == 5);      // LET IN chosen
    CHECK(LanAsk::CueRow(true, false, 9, 9) == -1);    // the copy row itself chosen while the question shows: none
    CHECK(LanAsk::CueRow(true, false, 2, 9) == -1);
}

int main()
{
    TestCue();
    TestAsk();
    TestAskFocus();
    TestShowOption();
    TestFill();
    TestFormat();
    TestHome();
    TestLinks();
    TestRate();
    TestList();
    printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
