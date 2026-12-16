// Co-op invite codes (src/invite_code.h, src/join_target.h): round trips, fixed vectors of the format, every single-symbol
// typo and every swap of neighbours caught, look-alikes (O/I/L) read as their symbol, dashes / case / spaces, codes of an
// unknown version, unusable addresses; the internet code with its join key (version 3) the same way, what an earlier
// version of the game makes of it, and log lines that never hold the key; the join box: the address mode exactly as
// before codes, the code mode never connects but for a real code, and only the internet code gives a join key; the
// home-network address; paste. No SDL, no network.
//   c++ -std=c++14 -Wall -Isrc tests/invite_code_test.cpp -o invite_code_test
#include "invite_code.h"
#include "join_target.h"
#include "invite_message.h"

#include <cctype>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace IC = InviteCode;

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

static uint32_t Ip(const char *s)
{
    uint32_t v = 0;
    if ( !IC::ParseIPv4(s, &v) )
        printf("FAIL: test address %s\n", s);
    return v;
}

// a code written in another framing: `ver` in the first two bits, `payloadBits` bits of `payload` after it, the checksum
// over them (as the header frames every code); `symbols` long
static std::string Frame(int ver, uint64_t payload, int symbols)
{
    const int bits = 5 * symbols - 10;   // before the checksum
    std::vector<int> b(bits, 0);         // most significant first
    b[0] = ver >> 1 & 1;
    b[1] = ver & 1;
    for ( int i = 2; i < bits; i++ )
        b[i] = bits - 1 - i < 64 ? (int)(payload >> (bits - 1 - i) & 1) : 0;
    uint32_t crc = 0x3FF;
    for ( int i = 0; i < bits; i++ )
        crc = IC::Crc10((uint64_t)b[i], 1, crc);
    for ( int i = 9; i >= 0; i-- )
        b.push_back((int)(crc >> i & 1));
    std::string out;
    for ( int s = 0; s < symbols; s++ )
    {
        int v = 0;
        for ( int k = 0; k < 5; k++ )
            v = v << 1 | b[5 * s + k];
        out += IC::Alphabet()[v];
    }
    return out;
}

// (the format's samples: loopback with the test switch, which main sets for these parts; the shared range and link-local
// are refused by every kind now, so the samples next to them stand in: Slots tests the refusals)
static const char *kSamples[] = {"192.168.1.50", "192.168.1.113", "100.63.10.20", "10.0.0.2", "172.16.5.9",
                                 "127.0.0.1", "8.8.4.4", "81.2.69.160", "223.255.255.254", "1.0.0.0", "169.253.10.20"};
static const uint16_t kPorts[] = {61234, 61437, 1, 65535};

static void RoundTrips()
{
    for ( const char *a : kSamples )
        for ( uint16_t p : kPorts )
        {
            const std::string code = IC::Encode(Ip(a), p);
            Check(code.size() == 14 && code[4] == '-' && code[9] == '-', std::string("shape of the code of ") + a + ": " + code);
            for ( char c : code )
                Check(c == '-' || (IC::SymbolValue(c) >= 0 && c != 'I' && c != 'L' && c != 'O' && c != 'U'),
                      "only the alphabet: " + code);
            uint32_t ip = 0;
            uint16_t port = 0;
            int ver = -1;
            Check(IC::Decode(code, &ip, &port, &ver) == IC::OK && ip == Ip(a) && port == p && ver == IC::kVersionDirect,
                  std::string("round trip ") + a + ":" + std::to_string(p) + " " + code);
        }
    // the example in the lobby's own wording: an address of the home network, the game's port
    const std::string c = IC::Encode(Ip("192.168.1.50"), 61234);
    printf("example: 192.168.1.50:61234 -> %s\n", c.c_str());
    Check(IC::Encode(Ip("192.168.1.50"), 61234) == c, "the same address gives the same code");
    Check(IC::Encode(Ip("192.168.1.51"), 61234) != c && IC::Encode(Ip("192.168.1.50"), 61235) != c,
          "another address or port gives another code");
}

static void Spelling()
{
    const uint32_t a = Ip("192.168.1.50");
    const std::string code = IC::Encode(a, 61234);
    std::string bare, lower;
    for ( char c : code )
        if ( c != '-' )
            bare += c;
    for ( char c : code )
        lower += (char)tolower((unsigned char)c);
    const std::vector<std::string> forms = {code, bare, lower, "  " + code + "  ", "\t" + bare + "\n", code.substr(0, 4) + " " +
                                            code.substr(5, 4) + " " + code.substr(10), bare.substr(0, 6) + "-" + bare.substr(6),
                                            code.substr(0, 4) + "--" + code.substr(5)};
    for ( const std::string &f : forms )
    {
        uint32_t ip = 0;
        uint16_t port = 0;
        Check(IC::Decode(f, &ip, &port) == IC::OK && ip == a && port == 61234, "spelling \"" + f + "\" decodes");
    }
    // look-alikes: O for 0, I and L for 1, in any case, read as the symbol
    for ( const char *a2 : kSamples )
    {
        const std::string c2 = IC::Encode(Ip(a2), 61234);
        std::string alike = c2;
        bool changed = false;
        for ( char &ch : alike )
        {
            if ( ch == '0' )
            {
                ch = changed ? 'o' : 'O';
                changed = true;
            }
            else if ( ch == '1' )
            {
                ch = changed ? 'l' : 'I';
                changed = true;
            }
        }
        uint32_t ip = 0;
        uint16_t port = 0;
        Check(IC::Decode(alike, &ip, &port) == IC::OK && ip == Ip(a2), "look-alikes \"" + alike + "\" read as " + c2);
    }
}

// every symbol of every sample code replaced by every other character a keyboard gives: caught (BAD, or not a code at
// all), or the same code (a look-alike or the other case of the same symbol); never another address
static void Typos()
{
    int tried = 0, caught = 0, same = 0;
    for ( const char *a : kSamples )
        for ( uint16_t p : kPorts )
        {
            const uint32_t ip0 = Ip(a);
            const std::string code = IC::Encode(ip0, p);
            for ( size_t i = 0; i < code.size(); i++ )
            {
                if ( code[i] == '-' )
                    continue;
                for ( int ch = 33; ch < 127; ch++ )
                {
                    if ( ch == code[i] || ch == '-' )
                        continue;
                    std::string t = code;
                    t[i] = (char)ch;
                    tried++;
                    uint32_t ip = 0;
                    uint16_t port = 0;
                    const IC::Result r = IC::Decode(t, &ip, &port);
                    const bool alike = IC::SymbolValue((char)ch) == IC::SymbolValue(code[i]);
                    if ( alike )
                    {
                        same++;
                        Check(r == IC::OK && ip == ip0 && port == p, "look-alike typo decodes to the same address: " + t);
                    }
                    else
                    {
                        caught++;
                        Check(r == IC::BAD, "typo caught: " + t + " (from " + code + ")");
                    }
                }
            }
            // two neighbouring symbols swapped (also across a dash)
            std::string bare;
            for ( char c : code )
                if ( c != '-' )
                    bare += c;
            for ( size_t i = 0; i + 1 < bare.size(); i++ )
            {
                if ( bare[i] == bare[i + 1] )
                    continue;
                std::string t = bare;
                std::swap(t[i], t[i + 1]);
                uint32_t ip = 0;
                uint16_t port = 0;
                Check(IC::Decode(t, &ip, &port) == IC::BAD, "swap caught: " + t + " (from " + bare + ")");
            }
            // one symbol left out, one added (each place, each symbol)
            for ( size_t i = 0; i < bare.size(); i++ )
            {
                uint32_t ip = 0;
                uint16_t port = 0;
                const std::string shorter = bare.substr(0, i) + bare.substr(i + 1);
                const IC::Result r = IC::Decode(shorter.substr(0, 4) + "-" + shorter.substr(4, 4) + "-" + shorter.substr(8), &ip, &port);
                Check(r == IC::BAD || r == IC::NEWER, "a missing symbol is not an address: " + shorter);
                for ( int s = 0; s < 32; s++ )
                {
                    const std::string longer = bare.substr(0, i) + IC::Alphabet()[s] + bare.substr(i);
                    const IC::Result r2 = IC::Decode(longer.substr(0, 4) + "-" + longer.substr(4, 4) + "-" + longer.substr(8), &ip, &port);
                    Check(r2 != IC::OK, "an extra symbol is not an address: " + longer);
                }
            }
        }
    printf("typos: %d single-character changes, %d caught, %d look-alikes of the same symbol\n", tried, caught, same);
    Check(caught > 10000 && same > 0, "the typo sweep ran");
}

static void Versions()
{
    const uint64_t payload = (uint64_t)Ip("192.168.1.50") << 16 | 61234;
    for ( int ver = 0; ver < 4; ver++ )
    {
        uint32_t ip = 0;
        uint16_t port = 0;
        int got = -1;
        const std::string c = Frame(ver, payload, 12);
        const IC::Result r = IC::Decode(c.substr(0, 4) + "-" + c.substr(4, 4) + "-" + c.substr(8), &ip, &port, &got);
        Check(got == ver, "the version is read: " + std::to_string(ver));
        // version 3 is the keyed kind, 20 symbols: one of 12 is a typo
        Check(ver == IC::kVersionDirect ? r == IC::OK : ver == IC::kVersionKeyed ? r == IC::BAD : r == IC::NEWER,
              "version " + std::to_string(ver) + ": " + c);
    }
    // a later kind of code of another length (the lookup kind, 16 symbols): needs a newer game, not a typo
    {
        uint32_t ip = 0;
        uint16_t port = 0;
        const std::string c = Frame(IC::kVersionLookup, 0x123456789ABull, 16);
        const std::string grouped = c.substr(0, 4) + "-" + c.substr(4, 4) + "-" + c.substr(8, 4) + "-" + c.substr(12);
        Check(IC::Decode(grouped, &ip, &port) == IC::NEWER, "a 16-symbol code of the lookup kind: " + grouped);
        std::string typo = grouped;
        typo[2] = typo[2] == 'A' ? 'B' : 'A';
        Check(IC::Decode(typo, &ip, &port) == IC::BAD, "... with a typo: BAD, not NEWER");
    }
    // a direct code of the wrong length with a valid checksum: BAD
    {
        uint32_t ip = 0;
        uint16_t port = 0;
        const std::string c = Frame(IC::kVersionDirect, 0x1234, 11);
        Check(IC::Decode(c.substr(0, 4) + "-" + c.substr(4, 4) + "-" + c.substr(8), &ip, &port) == IC::BAD, "a short direct code: BAD");
    }
}

static void Unusable()
{
    struct { const char *ip; uint16_t port; } bad[] = {{"0.0.0.0", 61234}, {"0.1.2.3", 61234}, {"255.255.255.255", 61234},
                                                       {"224.0.0.1", 61234}, {"239.1.2.3", 61234}, {"240.0.0.1", 61234},
                                                       {"192.168.1.50", 0}};
    for ( const auto &b : bad )
    {
        Check(IC::Encode(Ip(b.ip), b.port).empty(), std::string("no code is made for ") + b.ip + ":" + std::to_string(b.port));
        // the same contents framed by hand: a valid code that is refused
        const std::string c = Frame(IC::kVersionDirect, (uint64_t)Ip(b.ip) << 16 | b.port, 12);
        uint32_t ip = 7;
        uint16_t port = 7;
        Check(IC::Decode(c, &ip, &port) == IC::NO_ADDRESS && ip == 7 && port == 7,
              std::string("refused: ") + b.ip + ":" + std::to_string(b.port) + " " + c);
    }
}

// fixed vectors of the version 1 format, worked out from the specification (bits, alphabet, CRC-10 0x233 from 0x3FF)
// by a separate implementation: a change of the polynomial, start value, bit order, alphabet or grouping breaks them
static void Vectors()
{
    struct { const char *ip; uint16_t port; const char *code; } v[] = {
        {"192.168.1.50", 61234, "E0N0-0K5V-SJ4B"}, {"10.0.0.2", 61234, "8A00-005V-SJB4"}, {"172.16.5.9", 61234, "DC20-2GKV-SJR5"},
        {"8.8.4.4", 61234, "8810-209V-SJ6P"},      {"127.0.0.1", 61437, "BZ00-003V-ZXT6"}, {"223.255.255.254", 65535, "EZZZ-ZZXZ-ZZZC"},
        {"1.0.0.0", 1, "8100-0000-01VS"}};
    for ( const auto &x : v )
    {
        Check(IC::Encode(Ip(x.ip), x.port) == x.code, std::string("encode vector ") + x.ip + " -> " + x.code + " (got " +
                                                         IC::Encode(Ip(x.ip), x.port) + ")");
        uint32_t ip = 0;
        uint16_t port = 0;
        Check(IC::Decode(x.code, &ip, &port) == IC::OK && ip == Ip(x.ip) && port == x.port, std::string("decode vector ") + x.code);
    }
    // a version 2 code (the reserved lookup kind) of the same framing, written out
    uint32_t ip = 0;
    uint16_t port = 0;
    int ver = -1;
    Check(IC::Decode("GA00-005V-ZXVH", &ip, &port, &ver) == IC::NEWER && ver == 2, "decode vector of version 2: newer");
}

// strict decoding: texts that are no code (names, addresses, the review's mistyped codes, odd bytes) are refused
static void Strict()
{
    const std::vector<std::string> bad = {"127.0.0.1", "192.168.1.50:61234", "game-room-pc", "desktopalpha", "host-room.test",
                                          "017700000001", "E0N-0K5V-SJ4B", "E0N00-0K5V-SJ4B", "E0N00K5VSJ4U", "E0N0-0K5V.SJ4B",
                                          "E0N0\xE2\x80\x93" "0K5V-SJ4B", "E0N0-0K5V-SJ4B:61234", "abcdefghjkmn", "0000-0000-0000",
                                          std::string("E0N0-0K5V\0-SJ4B", 15), std::string(1000000, 'A'), "x"};
    for ( const std::string &t : bad )
    {
        uint32_t ip = 0;
        uint16_t port = 0;
        Check(IC::Decode(t, &ip, &port) != IC::OK && ip == 0 && port == 0, "refused as a code: \"" + t.substr(0, 40) + "\"");
    }
}

// the join box (src/join_target.h)
static std::string OldHost(const std::string &t, int port, bool *ok)
{
    // the rule before invite codes (src/coop_page.cpp at the base): AddressOk, then AddressHost
    std::string h;
    *ok = CoopCampaign::AddressOk(t) && CoopCampaign::AddressHost(t, port, &h);
    return h;
}

static void JoinBox()
{
    namespace JT = JoinTarget;
    const int port = 61234;
    // address mode: every text goes exactly where it went before invite codes, except a text that reads as an invite code
    // (JT::CodeLike): that one is read as a code, exactly as code mode reads it, and never as a name
    const std::vector<std::string> any = {"127.0.0.1", "127.0.0.1:61234", "127.0.0.1:61437", "192.168.1.50", "10.0.0.2:61234",
                                          "game-room-pc", "desktopalpha", "host-room.test", "017700000001", "0x7f.1", "my-laptop",
                                          "host.local", "localhost", "E0N0-0K5V-SJ4B", "E0N00K5VSJ4B", "E0N-0K5V-SJ4B", "E0N00-0K5V-SJ4B",
                                          "E0N00K5VSJ4U", "----", "", ":61234", "a:b", "x y", "host_name", std::string(64, 'a'),
                                          "E0N0\xE2\x80\x93" "0K5V"};
    for ( const std::string &t : any )
    {
        const JT::Result r = JT::Resolve(false, t, port);
        if ( JT::CodeLike(t) )
        {
            const JT::Result c = JT::Resolve(true, t.substr(0, t.find(':')), port);
            Check(r.fromAddressBox && r.kind != JT::ADDRESS && r.kind == c.kind && r.host == c.host,
                  "address mode reads a code as code mode does: \"" + t.substr(0, 40) + "\"");
            continue;
        }
        bool ok = false;
        const std::string h = OldHost(t, port, &ok);
        Check(!r.fromAddressBox && JT::Connects(r) == ok && (!ok || (r.kind == JT::ADDRESS && r.host == h)) && (ok || r.host.empty()),
              "address mode as before: \"" + t.substr(0, 40) + "\"");
    }
    // the names the old box took: still looked up as names
    for ( const char *t : {"game-room-pc", "desktopalpha", "host-room.test", "017700000001", "living-room-gaming-pc", "my-laptop",
                           "office-pc-2", "pc", "abcdefghjkmnpqrstvw.lan", "10.0.0.2", "E0N00K5VSJ4U",
                           // macOS default computer names and other short-group names
                           "Toms-Mac-mini", "Johns-Mac-mini", "Mikes-Mac-mini", "dads-mac-mini", "Ozs-Mac-Pro", "Annas-iMac",
                           "Jonathans-MacBook-Pro", "Alexanders-MacBook-Air", "Elizabeths-MacBook-Pro", "Sams-MacBook-Air",
                           "Christophers-MacBook-Pro", "Toms-Mac-mini-2", "red-fox-den", "kid-den-rig", "win-box-one",
                           "abcd-efgh-jkmn", "DESKTOP-4F7K2QD", "LAPTOP-9QX3M1B7", "gamingrig", "server", "nas", "raspberrypi",
                           // a home code with a typo holds no key: looked up as a name, as before invite codes
                           "E0N-0K5V-SJ4B", "E0N00-0K5V-SJ4B", "GA00-005V-ZXVH"} )
    {
        const JT::Result r = JT::Resolve(false, t, port);
        Check(!JT::CodeLike(t) && r.kind == JT::ADDRESS && r.host == std::string(t), std::string("address mode keeps the name ") + t);
    }
    // the texts that read as codes in the address box: never a name (nothing to look up)
    for ( const char *t : {"E0N0-0K5V-SJ4B", "E0N00K5VSJ4B", "e0n0-0k5v-sj4b", "E0N0-0K5V-SJ4B:61234",
                           "Y0N0-0K5V-SJ28-T5CY-4TPW", "Y0N00K5VSJ28T5CY4TPW", "Y0N0-0K5V-SJ28-T5CY-4TPX", "Y0N0-0K5V-SJ28-T5CY-4TP",
                           "Y0N0-0K5V-SJ28-T5CY-4TPWW", "Y0N0-0K5V-SJ28-T5CY-4TPW:61234", "y0n0-0k5v-sj28-t5cy-4tpw", "Y0N00K5VSJ28T5CY4TP",
                           "Y0N0-0K5-SJ28-T5CY-4TPW", "Y0N0-0K-SJ28-T5CY-4TPW", "Y0N00K5V-SJ28-T5CY-4TPW", "Y0N0 0K5V SJ28 T5CY 4TPW"} )
    {
        const JT::Result r = JT::Resolve(false, t, port);
        Check(JT::CodeLike(t) && r.fromAddressBox && r.kind != JT::ADDRESS && r.kind != JT::ADDRESS_BAD,
              std::string("address mode reads a code as a code: ") + t);
    }
    Check(JT::Resolve(false, "E0N0-0K5V-SJ4B", port).kind == JT::CODE && JT::Resolve(false, "E0N0-0K5V-SJ4B", port).host == "192.168.1.50",
          "address mode: a home code connects to its address (never looked up as a name)");
    // code mode: only a code that decodes to a usable address of the game's port connects; every other text ends with
    // its reason and no host (nothing to look up, nothing to connect to)
    const std::string good = IC::Encode(Ip("192.168.1.50"), port);
    std::vector<std::string> codeTexts = any;
    for ( const char *t : {"E0N-0K5V-SJ4B", "E0N00-0K5V-SJ4B", "E0N00K5VSJ4U", "--------------", "   ", "GA00-005V-ZXVH",
                           "8000-001V-ZXXT", "F000-003V-ZXH2", "E0N0-0K5V-SJ4B", "e0n0 0k5v sj4b", " E0N0-0K5V-SJ4B ", "EON0-OK5V-SJ4B"} )
        codeTexts.push_back(t);
    codeTexts.push_back(std::string("E0N0-0K5V\0-SJ4B", 15));
    codeTexts.push_back(std::string(1000000, '-'));
    codeTexts.push_back(IC::Encode(Ip("192.168.1.50"), 61437));
    int connects = 0;
    for ( const std::string &t : codeTexts )
    {
        const JT::Result r = JT::Resolve(true, t, port);
        uint32_t ip = 0;
        uint16_t p = 0;
        const bool real = IC::Decode(t, &ip, &p) == IC::OK && p == port;
        if ( JT::Connects(r) )
            connects++;
        Check(JT::Connects(r) == real && (r.kind == JT::CODE) == real, "code mode connects only for a real code: \"" + t.substr(0, 40) + "\"");
        Check(real ? r.host == "192.168.1.50" : r.host.empty(), "code mode host: \"" + t.substr(0, 40) + "\"");
        Check(r.kind != JT::ADDRESS && r.kind != JT::ADDRESS_BAD, "code mode never takes the address path: \"" + t.substr(0, 40) + "\"");
    }
    // the six spellings of the one real code (two among the address texts, four added): dashed, bare, lower case with
    // spaces, surrounding spaces, O for 0 (and the dashed one twice)
    Check(connects == 6, "code mode: the spellings of the one real code connect (" + std::to_string(connects) + ")");
    Check(JT::Resolve(true, "E0N-0K5V-SJ4B", port).kind == JT::CODE_BAD, "code mode: a missing symbol is a typo");
    Check(JT::Resolve(true, "  - ", port).kind == JT::CODE_EMPTY, "code mode: nothing typed");
    Check(JT::Resolve(true, "GA00-005V-ZXVH", port).kind == JT::CODE_NEWER, "code mode: version 2 needs a newer game");
    Check(JT::Resolve(true, "8000-001V-ZXXT", port).kind == JT::CODE_NO_ADDRESS, "code mode: 0.0.0.0 refused");
    const JT::Result op = JT::Resolve(true, IC::Encode(Ip("192.168.1.50"), 61437), port);
    Check(op.kind == JT::CODE_OTHER_PORT && op.codePort == 61437 && op.host.empty(), "code mode: another port refused");
    // what the code box takes as typed
    Check(JT::CodeTextOk("E0N0-0K5V-SJ4B") && JT::CodeTextOk("eon0 ok5v sj4b") && !JT::CodeTextOk("E0N0.0K5V") &&
          !JT::CodeTextOk("UUUU") && !JT::CodeTextOk("") && !JT::CodeTextOk(std::string(73, '0')) && JT::CodeTextOk(std::string(72, '0')),
          "the code box's typing rule");
}

// Large sweeps: random computer names stay names; every one- and two-symbol slip of internet codes (dashed, bare, one
// dash missing) reads as a code, so a text that may hold a key never reaches name lookup
static void NameAndCodeSweeps()
{
    namespace JT = JoinTarget;
    uint64_t seed = 0x9E3779B97F4A7C15ull;
    auto next = [&seed]() {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return seed;
    };
    const char *alnum = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    // single labels of 1..15 letters and digits
    int labels = 0, labelCodes = 0, labelValid = 0;
    InviteCode::Code rc;
    for ( int i = 0; i < 1000000; i++ )
    {
        std::string t;
        const int len = 1 + (int)(next() % 15);
        for ( int k = 0; k < len; k++ )
            t += alnum[next() % 62];
        labels++;
        if ( JT::CodeLike(t) && IC::Read(t, &rc) == IC::OK )
            labelValid++;   // a valid home code by chance (its checksum matches): it joins the code's address
        else if ( JT::CodeLike(t) && ++labelCodes <= 5 )
            Check(false, "a random single label stays a name: " + t);
    }
    Check(labelCodes == 0, "random single labels of 1..15 characters stay names (" + std::to_string(labelCodes) + " of " +
                               std::to_string(labels) + " read as codes)");
    // macOS-style names: <Owner>s-Mac-mini / -MacBook-Pro / -MacBook-Air / -iMac / -Mac-Pro / -Mac-Studio, owners of 2..12
    const char *models[] = {"Mac-mini", "MacBook-Pro", "MacBook-Air", "iMac", "Mac-Pro", "Mac-Studio", "MacBook"};
    int macs = 0, macCodes = 0;
    for ( int i = 0; i < 200000; i++ )
    {
        std::string owner;
        const int len = 2 + (int)(next() % 11);
        owner += (char)('A' + next() % 26);
        for ( int k = 1; k < len; k++ )
            owner += (char)('a' + next() % 26);
        std::string t = owner + "s-" + models[next() % 7];
        if ( next() % 4 == 0 )
            t += "-" + std::to_string(2 + next() % 8);
        macs++;
        if ( JT::CodeLike(t) && IC::Read(t, &rc) == IC::OK )
            labelValid++;   // a valid home code by chance: it joins the code's address
        else if ( JT::CodeLike(t) && ++macCodes <= 5 )
            Check(false, "a macOS-style name stays a name: " + t);
    }
    Check(macCodes == 0, "macOS-style computer names stay names (" + std::to_string(macCodes) + " of " + std::to_string(macs) + ")");
    // Windows-style names: DESKTOP- / LAPTOP- plus 7 letters and digits; word-word-word names of 3..8 letters
    int other = 0, otherCodes = 0;
    for ( int i = 0; i < 200000; i++ )
    {
        std::string t = (next() % 2) ? "DESKTOP-" : "LAPTOP-";
        for ( int k = 0; k < 7; k++ )
            t += alnum[26 + next() % 36];
        other++;
        if ( JT::CodeLike(t) && IC::Read(t, &rc) == IC::OK )
            labelValid++;   // a valid home code by chance: it joins the code's address
        else if ( JT::CodeLike(t) && ++otherCodes <= 5 )
            Check(false, "a Windows-style name stays a name: " + t);
        std::string w;
        const int words = 2 + (int)(next() % 2);
        for ( int k = 0; k < words; k++ )
        {
            if ( k )
                w += '-';
            const int len = 3 + (int)(next() % 6);
            for ( int j = 0; j < len; j++ )
                w += (char)('a' + next() % 26);
        }
        other++;
        if ( JT::CodeLike(w) && IC::Read(w, &rc) == IC::OK )
            labelValid++;   // a valid home code by chance: it joins the code's address
        else if ( JT::CodeLike(w) && ++otherCodes <= 5 )
            Check(false, "a word-word name stays a name: " + w);
    }
    Check(otherCodes == 0, "Windows-style and two- or three-word names stay names (" + std::to_string(otherCodes) + " of " +
                               std::to_string(other) + ")");
    // every slip of internet codes: one symbol changed, dropped or added, two symbols dropped from one group; dashed, bare
    // and with one dash missing
    int slips = 0, missed = 0;
    for ( int i = 0; i < 64; i++ )
    {
        uint32_t ip = (uint32_t)next();
        if ( (ip >> 24) == 0 || (ip >> 24) >= 224 )
            ip = 0x51024500u | (ip & 0xFF);
        const std::string code = IC::EncodeKeyed(ip, 61234, next() & IC::kKeyMask);
        std::string bare;
        for ( char ch : code )
            if ( ch != '-' )
                bare += ch;
        // as typed from the dashed code: one symbol changed, dropped or added anywhere, or two dropped from one group
        // (the dashes kept); each also bare and with one dash missing (only the one-symbol slips: two symbols dropped
        // and no dashes is the rule's known gap, src/join_target.h)
        std::vector<std::pair<std::string, bool>> forms;   // (text, also bare and one-dash-missing)
        for ( size_t p = 0; p < code.size(); p++ )
        {
            if ( code[p] == '-' )
                continue;
            std::string a = code, b = code, d = code;
            a[p] = a[p] == 'Z' ? 'Y' : 'Z';
            b.erase(p, 1);
            d.insert(p, 1, 'K');
            forms.push_back({a, true});
            forms.push_back({b, true});
            forms.push_back({d, true});
        }
        for ( int g = 0; g < 5; g++ )
            for ( int o = 0; o < 3; o++ )
                forms.push_back({code.substr(0, g * 5 + o) + code.substr(g * 5 + o + 2), false});
        for ( const auto &f : forms )
        {
            std::vector<std::string> texts = {f.first};
            if ( f.second )
            {
                std::string bareSlip;
                for ( char ch : f.first )
                    if ( ch != '-' )
                        bareSlip += ch;
                texts.push_back(bareSlip);
                for ( size_t k = 0; k < f.first.size(); k++ )
                    if ( f.first[k] == '-' )
                        texts.push_back(f.first.substr(0, k) + f.first.substr(k + 1));
            }
            for ( const std::string &t : texts )
            {
                slips++;
                if ( !JT::CodeLike(t) )
                {
                    missed++;
                    if ( missed <= 5 )
                        Check(false, "an internet code with a slip reads as a code: " + JT::LogText(t));
                }
            }
        }
    }
    Check(missed == 0, "every slip of an internet code reads as a code (" + std::to_string(slips) + " spellings, " +
                           std::to_string(missed) + " missed)");
    Check(labelValid < 40, "names that happen to be valid home codes stay rare (" + std::to_string(labelValid) + ")");
    printf("name sweep: %d single labels (all sweeps: %d valid home codes by chance), %d macOS-style, %d others; code slips: %d\n", labels,
           labelValid, macs, other, slips);
}

static void Home()
{
    // `hw`: the addresses now on network hardware interfaces. The router's view first while hardware still holds it,
    // then the default route's interface when that is hardware; never the shared range (Tailscale, carrier-grade NAT),
    // loopback, link-local or 0
    const std::vector<uint32_t> hw = {Ip("192.168.1.50")}, none;
    Check(IC::PickHomeAddress(Ip("192.168.1.50"), Ip("10.8.0.2"), hw) == Ip("192.168.1.50"), "home: the router's view first");
    Check(IC::PickHomeAddress(0, Ip("192.168.1.50"), hw) == Ip("192.168.1.50"), "home: the default route's interface");
    Check(IC::PickHomeAddress(Ip("100.99.58.95"), Ip("192.168.1.50"), {Ip("100.99.58.95"), Ip("192.168.1.50")}) == Ip("192.168.1.50"),
          "home: a Tailscale address is passed over");
    Check(IC::PickHomeAddress(0, Ip("100.64.0.1"), {Ip("100.64.0.1")}) == 0, "home: only a shared-range address: none");
    Check(IC::PickHomeAddress(0, Ip("169.254.3.4"), {Ip("169.254.3.4")}) == 0 &&
              IC::PickHomeAddress(0, Ip("127.0.0.1"), {Ip("127.0.0.1")}) == 0 && IC::PickHomeAddress(0, 0, hw) == 0,
          "home: link-local, loopback, nothing: none");
    Check(IC::PickHomeAddress(0, Ip("81.2.69.160"), {Ip("81.2.69.160")}) == Ip("81.2.69.160"), "home: a public address given to the LAN itself");

    // a virtual or VPN adapter (TAP, Hyper-V, VirtualBox, a bridge) with a private address and the
    // lowest-metric default route is not network hardware: its address is never chosen
    Check(IC::PickHomeAddress(0, Ip("10.8.0.2"), hw) == 0, "home: the default route on a virtual adapter: none");
    Check(IC::PickHomeAddress(0, Ip("192.168.56.1"), none) == 0, "home: no hardware interface at all: none");
    Check(IC::PickHomeAddress(Ip("172.17.0.1"), Ip("192.168.1.50"), hw) == Ip("192.168.1.50"),
          "home: the router saw a virtual adapter's address: the default route's hardware address instead");
    Check(IC::PickHomeAddress(Ip("172.17.0.1"), Ip("10.8.0.2"), hw) == 0, "home: neither candidate on hardware: none");

    // an old router reply about an address this computer no longer has loses to the current one
    Check(IC::PickHomeAddress(Ip("192.168.1.50"), Ip("192.168.0.23"), {Ip("192.168.0.23")}) == Ip("192.168.0.23"),
          "home: the laptop moved to another network: the old router reply is passed over");
    Check(IC::PickHomeAddress(Ip("192.168.1.50"), Ip("192.168.1.77"), {Ip("192.168.1.77")}) == Ip("192.168.1.77"),
          "home: the address changed on the same network: the current one");
    Check(IC::PickHomeAddress(Ip("192.168.1.50"), 0, {Ip("192.168.0.23")}) == 0,
          "home: an old router reply and no default route: none (never the old address)");
    Check(IC::PickHomeAddress(Ip("192.168.1.50"), Ip("192.168.0.23"), {Ip("192.168.0.23"), Ip("192.168.1.50")}) == Ip("192.168.1.50"),
          "home: the router's address still on a hardware interface: still first");
}

static void LinkRules()
{
    // Windows: up, Ethernet (6) or Wi-Fi (71), and a hardware interface
    Check(IC::WindowsAdapterEligible(true, 6, true) && IC::WindowsAdapterEligible(true, 71, true), "windows: Ethernet and Wi-Fi hardware");
    Check(!IC::WindowsAdapterEligible(true, 6, false), "windows: an Ethernet-type virtual adapter (TAP, Hyper-V, VirtualBox)");
    Check(!IC::WindowsAdapterEligible(false, 6, true), "windows: an adapter that is down");
    Check(!IC::WindowsAdapterEligible(true, 53, true) && !IC::WindowsAdapterEligible(true, 131, true) &&
              !IC::WindowsAdapterEligible(true, 23, true) && !IC::WindowsAdapterEligible(true, 24, true),
          "windows: proprietary virtual, tunnel, PPP and loopback types");

    // Linux: up, broadcast, Ethernet link type, a device behind it, not virtual, not TUN/TAP
    IC::LinuxLinkFacts eth;
    eth.up = eth.broadcast = eth.hasDevice = true;
    eth.linkType = 1;
    Check(IC::LinuxLinkEligible(eth), "linux: a wired or Wi-Fi card");
    IC::LinuxLinkFacts f = eth;
    f.isVirtual = true;
    f.hasDevice = false;
    Check(!IC::LinuxLinkEligible(f), "linux: a bridge or veth (virtual, no device)");
    f = eth;
    f.isTun = true;
    Check(!IC::LinuxLinkEligible(f), "linux: a TAP device");
    f = eth;
    f.isVirtual = true;
    Check(!IC::LinuxLinkEligible(f), "linux: a device under /sys/devices/virtual");
    f = eth;
    f.hasDevice = false;
    Check(!IC::LinuxLinkEligible(f), "linux: no device behind the link");
    f = eth;
    f.linkType = 65534;
    Check(!IC::LinuxLinkEligible(f), "linux: a TUN link type (none)");
    f = eth;
    f.linkType = 776;
    Check(!IC::LinuxLinkEligible(f), "linux: a sit tunnel");
    f = eth;
    f.linkType = -1;
    Check(!IC::LinuxLinkEligible(f), "linux: an unreadable link type");
    f = eth;
    f.pointToPoint = true;
    Check(!IC::LinuxLinkEligible(f), "linux: point-to-point");
    f = eth;
    f.loopback = true;
    Check(!IC::LinuxLinkEligible(f), "linux: loopback");
    f = eth;
    f.up = false;
    Check(!IC::LinuxLinkEligible(f), "linux: down");
    f = eth;
    f.broadcast = false;
    Check(!IC::LinuxLinkEligible(f), "linux: no broadcast");
}

static void PasteChord()
{
    // (logicalV, nonLatinKeyAtV, ctrl, gui, alt, mac)
    for ( int mac = 0; mac < 2; mac++ )
    {
        Check(IC::PasteChord(true, false, true, false, false, mac), "chord: Ctrl+V");
        Check(!IC::PasteChord(true, false, false, false, false, mac), "chord: V alone");
        Check(!IC::PasteChord(false, false, true, false, false, mac), "chord: Ctrl + another key (the physical V on Dvorak types K)");
        Check(!IC::PasteChord(true, false, true, false, true, mac), "chord: Ctrl+Alt+V (AltGr on Windows)");
        Check(IC::PasteChord(false, true, true, false, false, mac), "chord: Ctrl + the V-position key on a non-Latin layout");
    }
    Check(IC::PasteChord(true, false, false, true, false, true), "chord: Cmd+V on macOS");
    Check(!IC::PasteChord(true, false, false, true, false, false), "chord: Windows key+V elsewhere (the system's clipboard history)");
    Check(!IC::PasteChord(true, false, false, true, true, true), "chord: Cmd+Option+V on macOS");
}

static bool AllowAll(const std::string &) { return true; }

static void Paste()
{
    namespace JT = JoinTarget;
    std::string out;
    Check(IC::CleanPaste("  E0N0\xE2\x80\x93" "0K5V\xC2\xA0SJ4B \n", 24, true, JT::CodeTextOk, &out) && out == "E0N0-0K5VSJ4B",
          "paste: en dash and no-break space in a code (" + out + ")");
    Check(IC::CleanPaste("E0N0\xE2\x88\x92" "0K5V\xE2\x80\xAF" "SJ4B", 24, true, JT::CodeTextOk, &out) && out == "E0N0-0K5VSJ4B",
          "paste: minus sign and narrow no-break space in a code");
    Check(!IC::CleanPaste("E0N0\xE2\x80\x93" "0K5V", 63, false, JT::AddressTextOk, &out), "paste: an en dash is no address character");
    Check(IC::CleanPaste(" 192.168.1.50:61234\r\n", 63, false, JT::AddressTextOk, &out) && out == "192.168.1.50:61234", "paste: an address");
    const std::string huge(1000000, 'A');
    Check(!IC::CleanPaste(huge.c_str(), 63, false, AllowAll, &out) && out.size() <= 64, "paste: an overlong text is refused, read only to the cap");
    Check(!IC::CleanPaste("", 63, false, AllowAll, &out) && !IC::CleanPaste(nullptr, 63, false, AllowAll, &out), "paste: empty");
    Check(!IC::CleanPaste("E0N0-0K5V-SJ4B!", 24, true, JT::CodeTextOk, &out), "paste: a character the code box never takes");

    // address mode trims around the text only; whitespace inside refuses the paste
    Check(!IC::CleanPaste("127.0.0.1\n2", 63, false, JT::AddressTextOk, &out) && out.empty(), "paste: an address with a newline inside");
    Check(!IC::CleanPaste("192.168 .1.50", 63, false, AllowAll, &out), "paste: an address with a space inside (even where the box would take it)");
    Check(!IC::CleanPaste("192.168.1.50\xC2\xA0:61234", 63, false, AllowAll, &out), "paste: a no-break space inside an address");
    Check(!IC::CleanPaste("my\xE2\x80\x8Bpc", 63, false, AllowAll, &out), "paste: a zero width space inside a name");
    Check(IC::CleanPaste("\xC2\xA0\t my-pc.local \xE2\x80\xAF\r\n", 63, false, JT::AddressTextOk, &out) && out == "my-pc.local",
          "paste: a host name, typographic and plain whitespace around it");
    Check(IC::CleanPaste("bzoo-oo3v-zxt6", 63, false, JT::AddressTextOk, &out) && out == "bzoo-oo3v-zxt6",
          "paste: a code-shaped name in address mode stays as it is");
    Check(IC::CleanPaste("127.0.0.1\n", 63, false, JT::AddressTextOk, &out) && out == "127.0.0.1", "paste: an address with a newline after it");
    Check(!IC::CleanPaste(" \n\t", 63, false, AllowAll, &out), "paste: only whitespace in address mode");
    // codes keep losing their whitespace wherever it is
    Check(IC::CleanPaste("E0N0 0K5V\nSJ4B", 24, true, JT::CodeTextOk, &out) && out == "E0N00K5VSJ4B", "paste: a code split over lines");
}

// ---- the internet code (version 3: address, port, join key)

static const uint64_t kKeys[] = {0, 1, IC::kKeyMask, 0x123456789Aull, 0xA5C3E1F207ull, 0x8000000000ull, 0x00FFFF0000ull};

// a separate writer of the version 3 layout, bit by bit (version 2, address 32, port 16, key 40, CRC-10 over them)
static std::string KeyedByHand(uint32_t ip, uint16_t port, uint64_t key)
{
    std::vector<int> b;
    auto put = [&](uint64_t v, int n) {
        for ( int i = n - 1; i >= 0; i-- )
            b.push_back((int)(v >> i & 1));
    };
    put(3, 2);
    put(ip, 32);
    put(port, 16);
    put(key, 40);
    uint32_t crc = 0x3FF;
    for ( int bit : b )
        crc = IC::Crc10((uint64_t)bit, 1, crc);
    put(crc, 10);
    std::string out;
    for ( size_t s = 0; s < b.size() / 5; s++ )
    {
        int v = 0;
        for ( int k = 0; k < 5; k++ )
            v = v << 1 | b[5 * s + k];
        if ( s && s % 4 == 0 )
            out += '-';
        out += IC::Alphabet()[v];
    }
    return out;
}

static uint64_t g_lcg = 0x9E3779B97F4A7C15ull;
static uint64_t NextKey()
{
    g_lcg = g_lcg * 6364136223846793005ull + 1442695040888963407ull;
    return g_lcg >> 24 & IC::kKeyMask;
}

static void KeyedRoundTrips()
{
    int n = 0;
    std::vector<uint64_t> keys(std::begin(kKeys), std::end(kKeys));
    for ( int i = 0; i < 200; i++ )
        keys.push_back(NextKey());
    for ( const char *a : kSamples )
        for ( uint16_t p : kPorts )
            for ( uint64_t k : keys )
            {
                const std::string code = IC::EncodeKeyed(Ip(a), p, k);
                bool shape = code.size() == 24;
                for ( size_t i = 0; i < code.size() && shape; i++ )
                    shape = i % 5 == 4 ? code[i] == '-' : (IC::SymbolValue(code[i]) >= 0 && code[i] != 'I' && code[i] != 'L' && code[i] != 'O' && code[i] != 'U');
                Check(shape, std::string("shape of a keyed code of ") + a + ": " + code);
                Check(code == KeyedByHand(Ip(a), p, k), "keyed code matches the layout written bit by bit: " + code);
                IC::Code c;
                Check(IC::Read(code, &c) == IC::OK && c.ip == Ip(a) && c.port == p && c.keyed && c.key == k && c.version == IC::kVersionKeyed,
                      std::string("keyed round trip ") + a + ":" + std::to_string(p) + " " + code);
                uint32_t ip = 0;
                uint16_t port = 0;
                int ver = -1;
                Check(IC::Decode(code, &ip, &port, &ver) == IC::OK && ip == Ip(a) && port == p && ver == IC::kVersionKeyed,
                      "Decode reads a keyed code's address: " + code);
                n++;
            }
    // the key's 40 bits only: higher bits never change the code
    Check(IC::EncodeKeyed(Ip("10.0.0.2"), 61234, 0xFFFF000000000001ull) == IC::EncodeKeyed(Ip("10.0.0.2"), 61234, 1), "only 40 bits of key");
    // unusable addresses: no code; framed by hand: refused
    Check(IC::EncodeKeyed(Ip("0.0.0.0"), 61234, 5).empty() && IC::EncodeKeyed(Ip("224.0.0.1"), 61234, 5).empty() &&
              IC::EncodeKeyed(Ip("192.168.1.50"), 0, 5).empty(), "no keyed code for an unusable address or port");
    IC::Code c;
    Check(IC::Read(KeyedByHand(0, 61234, 5), &c) == IC::NO_ADDRESS && IC::Read(KeyedByHand(Ip("10.0.0.2"), 0, 5), &c) == IC::NO_ADDRESS,
          "a keyed code with an unusable address or port is refused");
    // a home code read with Read: no key
    Check(IC::Read(IC::Encode(Ip("10.0.0.2"), 61234), &c) == IC::OK && !c.keyed && c.key == 0 && c.version == IC::kVersionDirect,
          "a home code has no key");
    // the fixed vector: 192.168.1.50:61234 with the key 0x123456789A
    Check(IC::EncodeKeyed(Ip("192.168.1.50"), 61234, 0x123456789Aull) == "Y0N0-0K5V-SJ28-T5CY-4TPW", "keyed vector");
    // the key as the transport carries it: 8 symbols, one text per key
    Check(IC::KeyText(0) == "00000000" && IC::KeyText(IC::kKeyMask) == "ZZZZZZZZ" && IC::KeyText(0x123456789Aull) == "28T5CY4T" &&
              IC::KeyText(0x123456789Aull) != IC::KeyText(0x123456789Bull),
          "the key's text");
    printf("keyed round trips: %d\n", n);
}

static void KeyedSpelling()
{
    const uint64_t k = 0xA5C3E1F207ull;
    const uint32_t a = Ip("81.2.69.160");
    const std::string code = IC::EncodeKeyed(a, 61234, k);
    std::string bare, lower, alike;
    for ( char ch : code )
        if ( ch != '-' )
            bare += ch;
    for ( char ch : code )
        lower += (char)tolower((unsigned char)ch);
    for ( char ch : code )
        alike += ch == '0' ? 'o' : ch == '1' ? 'L' : ch;
    const std::vector<std::string> forms = {code, bare, lower, alike, "  " + code + " \n", bare.substr(0, 10) + " " + bare.substr(10),
                                            code.substr(0, 9) + "--" + code.substr(10), "\t" + lower + "\r\n"};
    for ( const std::string &f : forms )
    {
        IC::Code c;
        Check(IC::Read(f, &c) == IC::OK && c.ip == a && c.port == 61234 && c.keyed && c.key == k, "keyed spelling \"" + f + "\" reads");
    }
    namespace JT = JoinTarget;
    std::string out;
    Check(IC::CleanPaste(("  " + code.substr(0, 4) + "\xE2\x80\x93" + code.substr(5, 14) + "\xC2\xA0" + code.substr(20) + "\n").c_str(), 32, true,
                         JT::CodeTextOk, &out) && JT::Resolve(true, out, 61234).keyed,
          "a pasted keyed code with an en dash and a no-break space");
    Check(JT::CodeTextOk(code) && JT::CodeTextOk(lower) && JT::CodeTextOk(code.substr(0, 4) + " - " + code.substr(5)), "the box takes a keyed code as typed");
}

static void KeyedTypos()
{
    int tried = 0, caught = 0, same = 0, swaps = 0, lengths = 0;
    std::vector<uint64_t> keys(std::begin(kKeys), std::end(kKeys));
    for ( int i = 0; i < 6; i++ )
        keys.push_back(NextKey());
    for ( const char *a : {"192.168.1.50", "81.2.69.160", "10.0.0.2", "223.255.255.254", "1.0.0.0"} )
        for ( uint16_t p : kPorts )
            for ( uint64_t k : keys )
            {
                const std::string code = IC::EncodeKeyed(Ip(a), p, k);
                for ( size_t i = 0; i < code.size(); i++ )
                {
                    if ( code[i] == '-' )
                        continue;
                    for ( int ch = 33; ch < 127; ch++ )
                    {
                        if ( ch == code[i] || ch == '-' )
                            continue;
                        std::string t = code;
                        t[i] = (char)ch;
                        tried++;
                        IC::Code c;
                        const IC::Result r = IC::Read(t, &c);
                        if ( IC::SymbolValue((char)ch) == IC::SymbolValue(code[i]) )
                        {
                            same++;
                            Check(r == IC::OK && c.ip == Ip(a) && c.port == p && c.key == k, "keyed look-alike typo: same code " + t);
                        }
                        else
                        {
                            caught++;
                            Check(r == IC::BAD, "keyed typo caught: " + t + " (from " + code + ")");
                        }
                    }
                }
                std::string bare;
                for ( char ch : code )
                    if ( ch != '-' )
                        bare += ch;
                for ( size_t i = 0; i + 1 < bare.size(); i++ )
                {
                    if ( bare[i] == bare[i + 1] )
                        continue;
                    std::string t = bare;
                    std::swap(t[i], t[i + 1]);
                    IC::Code c;
                    swaps++;
                    Check(IC::Read(t, &c) == IC::BAD, "keyed swap caught: " + t);
                }
                for ( size_t i = 0; i < bare.size(); i++ )
                {
                    IC::Code c;
                    lengths++;
                    Check(IC::Read(bare.substr(0, i) + bare.substr(i + 1), &c) != IC::OK, "keyed: a missing symbol is no code");
                    for ( int s2 = 0; s2 < 32; s2++ )
                    {
                        lengths++;
                        Check(IC::Read(bare.substr(0, i) + IC::Alphabet()[s2] + bare.substr(i), &c) != IC::OK, "keyed: an extra symbol is no code");
                    }
                }
            }
    printf("keyed typos: %d single-character changes, %d caught, %d look-alikes of the same symbol; %d swaps, %d missing/extra\n",
           tried, caught, same, swaps, lengths);
    Check(caught > 100000 && same > 0 && swaps > 1000, "the keyed typo sweep ran");
    // exhaustively: every one-symbol change of every symbol (31 other values each) of one code, and every pair of
    // changed neighbouring symbols (a 10-bit burst): never a code
    const std::string code = IC::EncodeKeyed(Ip("192.168.1.50"), 61234, 0x123456789Aull);
    std::string bare;
    for ( char ch : code )
        if ( ch != '-' )
            bare += ch;
    int bursts = 0, bad = 0;
    for ( size_t i = 0; i + 1 < bare.size(); i++ )
        for ( int x = 0; x < 32; x++ )
            for ( int y = 0; y < 32; y++ )
            {
                std::string t = bare;
                t[i] = IC::Alphabet()[x];
                t[i + 1] = IC::Alphabet()[y];
                if ( t == bare )
                    continue;
                IC::Code c;
                bursts++;
                bad += IC::Read(t, &c) != IC::BAD;
            }
    printf("keyed: %d changes of one or two neighbouring symbols, %d not caught\n", bursts, bad);
    Check(bad == 0 && bursts == 19 * 1023, "every change within two neighbouring symbols is caught");
}

// what the decoder of the earlier versions (version 1 only, as released) makes of a text: a verbatim copy of its rules
static IC::Result EarlierDecode(const std::string &text)
{
    std::string sym;
    for ( char c : text )
    {
        if ( c == '-' || c == ' ' || c == '\t' || c == '\r' || c == '\n' )
            continue;
        const int v = IC::SymbolValue(c);
        if ( v < 0 || sym.size() >= 32 )
            return IC::BAD;
        sym += IC::Alphabet()[v];
    }
    if ( sym.size() < 3 )
        return IC::BAD;
    uint32_t crc = 0x3FF;
    for ( size_t i = 0; i + 2 < sym.size(); i++ )
        crc = IC::Crc10((uint64_t)IC::SymbolValue(sym[i]), 5, crc);
    if ( crc != (uint32_t)(IC::SymbolValue(sym[sym.size() - 2]) << 5 | IC::SymbolValue(sym[sym.size() - 1])) )
        return IC::BAD;
    if ( (IC::SymbolValue(sym[0]) >> 3) != IC::kVersionDirect )
        return IC::NEWER;
    if ( (int)sym.size() != 12 )
        return IC::BAD;
    return IC::OK;
}

// the earlier versions' box: at most 24 characters typed or pasted (as released)
static bool EarlierBoxTakes(const std::string &t)
{
    if ( t.empty() || t.size() > 24 )
        return false;
    for ( char c : t )
        if ( c != '-' && c != ' ' && IC::SymbolValue(c) < 0 )
            return false;
    return true;
}

static void OldKinds()
{
    int n = 0;
    for ( const char *a : kSamples )
        for ( uint64_t k : kKeys )
        {
            const std::string code = IC::EncodeKeyed(Ip(a), 61234, k);
            std::string lower;
            for ( char ch : code )
                lower += (char)tolower((unsigned char)ch);
            Check(EarlierBoxTakes(code) && EarlierBoxTakes(lower), "an earlier version's box takes the whole keyed code: " + code);
            std::string pasted;
            Check(IC::CleanPaste(code.c_str(), 24, true, EarlierBoxTakes, &pasted) && pasted == code,
                  "... also pasted (its 24-character paste limit)");
            Check(EarlierDecode(code) == IC::NEWER && EarlierDecode(lower) == IC::NEWER,
                  "an earlier version reads the keyed code as one that needs a newer version: " + code);
            std::string typo = code;
            typo[11] = typo[11] == 'A' ? 'B' : 'A';
            Check(EarlierDecode(typo) == IC::BAD, "... and a keyed code with a typo as a typo");
            n++;
        }
    // home codes: unchanged for both, and this version's box gives no key for them
    for ( const char *a : kSamples )
    {
        const std::string code = IC::Encode(Ip(a), 61234);
        IC::Code c;
        Check(EarlierDecode(code) == IC::OK && IC::Read(code, &c) == IC::OK && !c.keyed, std::string("home code for both versions: ") + a);
        Check(JoinTarget::JoinKey(JoinTarget::Resolve(true, code, 61234)).empty(), "a home code sends no key");
    }
    printf("earlier versions: %d keyed codes read as needing a newer version\n", n);
}

static void KeyedJoinBox()
{
    namespace JT = JoinTarget;
    const int port = 61234;
    const uint64_t k = 0x123456789Aull;
    const std::string code = IC::EncodeKeyed(Ip("81.2.69.160"), port, k);
    JT::Result r = JT::Resolve(true, code, port);
    Check(r.kind == JT::CODE && r.host == "81.2.69.160" && r.keyed && r.key == k && JT::JoinKey(r) == IC::KeyText(k) && JT::JoinKey(r).size() == 8,
          "code mode: the internet code connects with its key");
    Check(r.port == port, "code mode: the internet code's port");
    const uint32_t lan = Ip("192.168.1.50");
    const std::string local = IC::EncodeKeyed(lan, port, k);
    Check(JT::Resolve(true, local, port).homeOnly, "valid keyed home invite is local even with a join key");
    Check(!JT::Resolve(true, local, port + 1).homeOnly, "a wrong port keeps its own diagnosis");
    Check(!r.homeOnly && !JT::Resolve(true, IC::EncodeHome(Ip("81.2.69.160"), port, lan, k), port).homeOnly,
          "outside codes with or without a private alternative are internet invites");
    Check(!JT::Resolve(false, "192.168.1.50", port).homeOnly, "manual addresses are not invites");
    // an internet code with an outside address may name another port (a router that gives the game another outside
    // port, joined without router setup): joined at that port, with its key
    r = JT::Resolve(true, IC::EncodeKeyed(Ip("203.0.113.70"), 61437, k), port);
    Check(r.kind == JT::CODE && r.port == 61437 && r.host == "203.0.113.70" && JT::JoinKey(r) == IC::KeyText(k),
          "code mode: an internet code with an outside address for another port: joined at that port");
    // ... but an internet code with a home address must still name the game's port
    r = JT::Resolve(true, IC::EncodeKeyed(Ip("192.168.1.50"), 61437, k), port);
    Check(r.kind == JT::CODE_OTHER_PORT && r.host.empty() && JT::JoinKey(r).empty(), "code mode: a home-address internet code for another port: refused, no key");
    r = JT::Resolve(true, IC::EncodeKeyed(Ip("10.0.0.7"), 61437, k), port);
    Check(r.kind == JT::CODE_OTHER_PORT && JT::JoinKey(r).empty(), "code mode: 10/8 internet code for another port: refused");
    std::string typo = code;
    typo[3] = typo[3] == 'A' ? 'B' : 'A';
    r = JT::Resolve(true, typo, port);
    Check(r.kind == JT::CODE_BAD && JT::JoinKey(r).empty(), "code mode: an internet code with a typo: no key");
    r = JT::Resolve(false, code, port);
    Check(r.kind == JT::CODE && r.fromAddressBox && r.host == "81.2.69.160" && JT::JoinKey(r) == IC::KeyText(k),
          "address mode: an internet code is read as a code, with its key (never a name)");
    r = JT::Resolve(false, typo, port);
    Check(r.kind == JT::CODE_BAD && r.fromAddressBox && r.host.empty() && JT::JoinKey(r).empty(),
          "address mode: an internet code with a typo is refused as a code (never a name)");
    r = JT::Resolve(false, "81.2.69.160", port);
    Check(r.kind == JT::ADDRESS && JT::JoinKey(r).empty(), "address mode: no key");
    r = JT::Resolve(true, IC::Encode(Ip("81.2.69.160"), port), port);
    Check(r.kind == JT::CODE && !r.keyed && JT::JoinKey(r).empty(), "code mode: a home code: no key");
}

static bool Holds(const std::string &hay, const std::string &needle)
{
    if ( needle.empty() )
        return false;
    std::string h, n;
    for ( char c : hay )
        h += (char)toupper((unsigned char)c);
    for ( char c : needle )
        n += (char)toupper((unsigned char)c);
    return h.find(n) != std::string::npos;
}

// every log line the game writes about a code (src/coop_page.cpp's formats) never holds a keyed code's symbols or key
static void KeyNeverLogged()
{
    int lines = 0;
    std::vector<uint64_t> keys(std::begin(kKeys), std::end(kKeys));
    for ( int i = 0; i < 50; i++ )
        keys.push_back(NextKey());
    for ( const char *a : {"81.2.69.160", "192.168.1.50", "127.0.0.1"} )
        for ( uint64_t k : keys )
        {
            const std::string code = IC::EncodeKeyed(Ip(a), 61234, k);
            std::string bare, lower;
            for ( char ch : code )
                if ( ch != '-' )
                    bare += ch;
            for ( char ch : code )
                lower += (char)tolower((unsigned char)ch);
            char dec[32], hex[32], hexu[32];
            snprintf(dec, sizeof(dec), "%" PRIu64, k);
            snprintf(hex, sizeof(hex), "%" PRIx64, k);
            snprintf(hexu, sizeof(hexu), "%" PRIX64, k);
            const std::string shown = IC::LogText(code);
            const std::vector<std::string> formatted = {
                "invite code shown: " + shown + " (the router's internet address)",
                "invite code shown: " + IC::LogText(lower) + " (the home-network address)",
                "invite code shown: " + IC::LogText("  " + bare + "  ") + " (the router's internet address)",
            };
            for ( const std::string &l : formatted )
            {
                lines++;
                bool leak = Holds(l, code) || Holds(l, bare) || Holds(l, IC::KeyText(k)) || Holds(l, code.substr(10)) ||
                            Holds(l, bare.substr(10, 4)) || (k > 0xFFFF && (Holds(l, dec) || Holds(l, hex) || Holds(l, hexu)));
                // no run of 4 of the code's key or checksum symbols (symbols 10..19)
                for ( size_t i = 10; i + 4 <= bare.size(); i++ )
                    leak = leak || Holds(l, bare.substr(i, 4));
                Check(!leak, "a log line holds no part of the key: " + l);
                Check(!Holds(l, std::string(a)) && !Holds(l, ":61234") && (Holds(l, " address #") || Holds(l, "loopback")),
                      "the log line names the address by its kind only (src/log_mask.h): " + l);
            }
        }
    // a home code is logged by its kind and its address's kind (its symbols hold the address); a text that is no code
    // says so, nothing of it
    Check(IC::LogText(IC::Encode(Ip("192.168.1.50"), 61234)).find("a code without a join key, for a home-network address #") == 0 &&
              IC::LogText("e0n0 0k5v sj4b") == IC::LogText(IC::Encode(Ip("192.168.1.50"), 61234)) &&
              IC::LogText("e0n0 0k5v sj4b").find("E0N0") == std::string::npos,
          "a home code is logged by kind only");
    Check(IC::LogText("Y0N0-0K5V-SJ28-T5CY-4TPX") == "a text that is no code", "a mistyped keyed code: nothing of it in the log");
    // the address box: a pasted or typed internet code (every spelling, typos too) and every log line the game writes on
    // its way (src/coop_page.cpp paste and JoinGate, the join line, src/yw_func2.cpp ConnectToServer, the test builds'
    // paste aid, src/windp.cpp's last gate): none holds any of the key
    namespace JT = JoinTarget;
    int addressLines = 0;
    for ( uint64_t k : keys )
    {
        const std::string code = IC::EncodeKeyed(Ip("81.2.69.160"), 61234, k);
        std::string bare;
        for ( char ch : code )
            if ( ch != '-' )
                bare += ch;
        std::string typo = code;
        typo[22] = typo[22] == 'A' ? 'B' : 'A';
        std::vector<std::string> texts = {code, bare, code + ":61234", typo, code.substr(0, 23), code + "W", bare.substr(0, 19)};
        std::string lower;
        for ( char ch : code )
            lower += (char)tolower((unsigned char)ch);
        texts.push_back(lower);
        for ( const std::string &t : texts )
        {
            const JT::Result r = JT::Resolve(false, t, 61234);
            Check(r.fromAddressBox && r.kind != JT::ADDRESS, "address box: read as a code: " + JT::LogText(t));
            Check(!JT::Connects(r) || r.host == "81.2.69.160", "address box: never a name to look up: " + JT::LogText(t));
            const std::vector<std::string> logged = {
                "paste into the address box: an invite code, moved to the invite code box (Join with is now Invite code)",
                "join box: the host address box held an invite code: read as one (Join with is now Invite code)",
                "invite code: read as " + r.host + (r.keyed ? " (an internet code: its join key goes with the join)" : ""),
                "joining " + JT::LogText(r.host) + " as TESTER",
                "Connecting to: " + JT::LogText(t),
                "[COOP-TEST] paste: the clipboard holds \"" + JT::LogText(t) + "\"",
            };
            for ( const std::string &l : logged )
            {
                addressLines++;
                bool leak = Holds(l, IC::KeyText(k)) || Holds(l, bare.substr(10, 4));
                for ( size_t i = 10; i + 4 <= bare.size(); i++ )
                    leak = leak || Holds(l, bare.substr(i, 4));
                Check(!leak, "address box: a log line holds no part of the key: " + l);
            }
        }
    }
    Check(JT::LogText("game-room-pc") == "a computer name of 12 characters" && JT::LogText("192.168.1.50").find("a home-network address #") == 0,
          "an address or a name is logged by its kind only");
    printf("log lines checked: %d (address box: %d)\n", lines, addressLines);
}

// the host's option "Friends outside need the invite code" in the profile: On unless the file says 0
static void OutsideOption()
{
    namespace JT = JoinTarget;
    Check(JT::ParseOutsideOption("") && JT::ParseOutsideOption("; nothing\n") && JT::ParseOutsideOption("outside_needs_code 1\n"),
          "the option: On by default and when the file says 1");
    Check(!JT::ParseOutsideOption("outside_needs_code 0\n") && !JT::ParseOutsideOption("; c\r\noutside_needs_code 0 \r\n"),
          "the option: Off when the file says 0");
    Check(JT::ParseOutsideOption(JT::FormatOutsideOption(true)) && !JT::ParseOutsideOption(JT::FormatOutsideOption(false)),
          "the option: written and read back");
}
// ---- version 2: the IPv6 code (sub-kind 1) and the IPv4 and IPv6 code (sub-kind 2)
static bool V6(const char *t, uint8_t out[16])
{
    const bool ok = ZNDNet::Parse6(t, strlen(t), out);
    if ( !ok )
        printf("FAIL: test address %s\n", t);
    return ok;
}

// what the previous release (keyed codes; the reader stops at 32 symbols, the box takes 32 characters) makes of a text:
// a verbatim copy of its rules
static IC::Result PreviousDecode(const std::string &text)
{
    std::string sym;
    for ( char c : text )
    {
        if ( c == '-' || c == ' ' || c == '\t' || c == '\r' || c == '\n' )
            continue;
        const int v = IC::SymbolValue(c);
        if ( v < 0 || sym.size() >= 32 )
            return IC::BAD;
        sym += IC::Alphabet()[v];
    }
    if ( sym.size() < 3 )
        return IC::BAD;
    uint32_t crc = 0x3FF;
    for ( size_t i = 0; i + 2 < sym.size(); i++ )
        crc = IC::Crc10((uint64_t)IC::SymbolValue(sym[i]), 5, crc);
    if ( crc != (uint32_t)(IC::SymbolValue(sym[sym.size() - 2]) << 5 | IC::SymbolValue(sym[sym.size() - 1])) )
        return IC::BAD;
    const int ver = IC::SymbolValue(sym[0]) >> 3;
    if ( ver != 1 && ver != 3 )
        return IC::NEWER;
    if ( (int)sym.size() != (ver == 1 ? 12 : 20) )
        return IC::BAD;
    return IC::OK;
}
static bool PreviousBoxTakes(const std::string &t)
{
    if ( t.empty() || t.size() > 32 )
        return false;
    for ( char c : t )
        if ( c != '-' && c != ' ' && IC::SymbolValue(c) < 0 )
            return false;
    return true;
}

// a separate writer of the version 2 layouts, bit by bit, with chosen spare bits
static std::string V2ByHand(int sub, uint32_t ip, uint16_t port, const uint8_t *ip6, uint16_t port6, uint64_t key, int spare,
                            int symbols)
{
    std::vector<int> b;
    auto put = [&](uint64_t v, int n) {
        for ( int i = n - 1; i >= 0; i-- )
            b.push_back((int)(v >> i & 1));
    };
    put(2, 2);
    put((uint64_t)sub, 3);
    if ( sub == 2 )
    {
        put(ip, 32);
        put(port, 16);
    }
    for ( int i = 0; i < 16; i++ )
        put(ip6[i], 8);
    put(port6, 16);
    put(key, 40);
    put((uint64_t)spare, symbols * 5 - 10 - (int)b.size());
    uint32_t crc = 0x3FF;
    for ( int bit : b )
        crc = IC::Crc10((uint64_t)bit, 1, crc);
    put(crc, 10);
    std::string out;
    for ( int s = 0; s < symbols; s++ )
    {
        int v = 0;
        for ( int k = 0; k < 5; k++ )
            v = v << 1 | b[5 * s + k];
        out += IC::Alphabet()[v];
    }
    return out;
}

static std::string Bare(const std::string &c)
{
    std::string b;
    for ( char ch : c )
        if ( ch != '-' )
            b += ch;
    return b;
}

static void IPv6Codes()
{
    IC::TestAllow6().documentation = true;   // (the documentation prefix: refused by a release game, below)
    const char *v6s[] = {"2001:db8:ffff:1::1", "2001:db8:0:0:1:2:3:4", "2001:db8:abcd:12:a1b2:c3d4:e5f6:789",
                         "fd12:3456:789a:1::42", "3fff:1::9"};
    const uint64_t keys[] = {0, 1, 0xFFFFFFFFFFull, 0x123456789Aull};
    int rt = 0;
    for ( const char *t : v6s )
    {
        uint8_t a[16];
        V6(t, a);
        for ( uint64_t k : keys )
            for ( uint16_t p6 : {(uint16_t)61234, (uint16_t)1, (uint16_t)65535} )
            {
                // sub-kind 1
                const std::string c6 = IC::Encode6(a, p6, k);
                Check(c6.size() == 49 && Bare(c6).size() == IC::kSymbols6, "an IPv6 code is 40 symbols, 49 characters: " + c6);
                Check(c6 == [&] {
                    const std::string h = V2ByHand(1, 0, 0, a, p6, k, 0, 40);
                    std::string g;
                    for ( size_t i = 0; i < h.size(); i++ )
                        g += (i && i % 4 == 0 ? "-" : "") + std::string(1, h[i]);
                    return g;
                }(), std::string("the IPv6 code matches the layout written by hand: ") + t);
                IC::Code c;
                Check(IC::Read(c6, &c) == IC::OK && c.has6 && !c.has4 && c.keyed && c.key == k && c.port6 == p6 &&
                      memcmp(c.ip6, a, 16) == 0 && c.version == 2 && c.sub == 1 && c.ip == 0,
                      std::string("an IPv6 code reads back: ") + t);
                // sub-kind 2 (its IPv4 slot is an outside slot: a home-network address is never put there, Slots)
                Check(IC::EncodeBoth(Ip("192.168.1.50"), 61437, a, p6, k).empty(), "no IPv4 and IPv6 code with a home-network IPv4 address");
                for ( const char *v4 : {"81.2.69.160", "203.0.113.9", "127.0.0.1"} )
                {
                    const std::string cb = IC::EncodeBoth(Ip(v4), 61437, a, p6, k);
                    Check(cb.size() == 62 && Bare(cb).size() == IC::kSymbolsBoth, "an IPv4 and IPv6 code is 50 symbols, 62 characters: " + cb);
                    Check(Bare(cb) == V2ByHand(2, Ip(v4), 61437, a, p6, k, 0, 50), "the IPv4 and IPv6 code matches the layout written by hand");
                    IC::Code d;
                    Check(IC::Read(cb, &d) == IC::OK && d.has6 && d.has4 && d.keyed && d.key == k && d.ip == Ip(v4) && d.port == 61437 &&
                          d.port6 == p6 && memcmp(d.ip6, a, 16) == 0 && d.sub == 2,
                          std::string("an IPv4 and IPv6 code reads back: ") + v4 + " " + t);
                    std::string lower;
                    for ( char ch : cb )
                        lower += (char)tolower((unsigned char)ch);
                    Check(IC::Read(lower, &d) == IC::OK && IC::Read(Bare(cb), &d) == IC::OK, "... also in lower case and without dashes");
                    // the join box: a code with both, IPv6 first, the key sent
                    const JoinTarget::Result r = JoinTarget::Resolve(true, cb, 61234);
                    Check(r.kind == JoinTarget::CODE && r.has6 && r.host == v4 && r.port == 61437 && r.keyed && r.key == k &&
                          r.addr6.Is6() && memcmp(r.addr6.ip, a, 16) == 0 && r.addr6.Port() == p6 && JoinTarget::Connects(r) &&
                          JoinTarget::JoinKey(r) == IC::KeyText(k),
                          "the join box reads an IPv4 and IPv6 code");
                    // ... also from the address box (never looked up as a name)
                    const JoinTarget::Result ra = JoinTarget::Resolve(false, cb, 61234);
                    Check(JoinTarget::CodeLike(cb) && ra.fromAddressBox && ra.kind == JoinTarget::CODE && ra.has6, "... and from the address box");
                    // the previous release refuses it as a typo, never as an address; its box does not take it whole
                    std::string pasted;
                    Check(PreviousDecode(cb) == IC::BAD && PreviousDecode(Bare(cb)) == IC::BAD && !PreviousBoxTakes(cb) &&
                          !IC::CleanPaste(cb.c_str(), 32, true, PreviousBoxTakes, &pasted) &&
                          PreviousDecode(cb.substr(0, 32)) == IC::BAD && EarlierDecode(cb) == IC::BAD,
                          "the previous release refuses an IPv4 and IPv6 code (too long: a typo)");
                    rt++;
                }
                const JoinTarget::Result r6 = JoinTarget::Resolve(true, c6, 61234);
                Check(r6.kind == JoinTarget::CODE && r6.has6 && r6.host.empty() && JoinTarget::Connects(r6) && r6.keyed && r6.key == k,
                      "the join box reads an IPv6 code (no IPv4 address)");
                std::string pasted;
                Check(PreviousDecode(c6) == IC::BAD && !IC::CleanPaste(c6.c_str(), 32, true, PreviousBoxTakes, &pasted),
                      "the previous release refuses an IPv6 code");
                rt++;
            }
    }
    printf("IPv6 codes: %d round trips\n", rt);

    // every single-symbol change and every change of two neighbours of an IPv4 and IPv6 code is caught
    {
        uint8_t a[16];
        V6("2001:db8:ffff:1::1", a);
        const std::string bare = Bare(IC::EncodeBoth(Ip("203.0.113.9"), 61234, a, 61234, 0x123456789Aull));
        int changes = 0, missed = 0;
        for ( size_t i = 0; i + 1 < bare.size(); i++ )
            for ( int x = 0; x < 32; x++ )
                for ( int y = 0; y < 32; y++ )
                {
                    std::string t = bare;
                    t[i] = IC::Alphabet()[x];
                    t[i + 1] = IC::Alphabet()[y];
                    if ( t == bare )
                        continue;
                    IC::Code c;
                    changes++;
                    missed += IC::Read(t, &c) != IC::BAD;
                }
        printf("IPv6 codes: %d changes of one or two neighbouring symbols, %d not caught\n", changes, missed);
        Check(missed == 0 && changes == 49 * 1023, "every change within two neighbouring symbols of a 50-symbol code is caught");
        // a symbol dropped or added anywhere: BAD
        int lenBad = 0;
        for ( size_t i = 0; i < bare.size(); i++ )
        {
            IC::Code c;
            lenBad += IC::Read(bare.substr(0, i) + bare.substr(i + 1), &c) == IC::BAD;
            lenBad += IC::Read(bare.substr(0, i) + "7" + bare.substr(i), &c) == IC::BAD;
        }
        Check(lenBad == 100, "a symbol dropped or added: a typo (" + std::to_string(lenBad) + "/100)");
    }

    // spare bits, sub-kinds, lengths
    {
        uint8_t a[16];
        V6("2001:db8:ffff:1::1", a);
        IC::Code c;
        for ( int spare = 1; spare < 8; spare++ )
            Check(IC::Read(V2ByHand(2, Ip("203.0.113.9"), 61234, a, 61234, 5, spare, 50), &c) == IC::BAD,
                  "a spare bit that is not zero: BAD (" + std::to_string(spare) + ")");
        Check(IC::Read(V2ByHand(1, 0, 0, a, 61234, 5, 1, 40), &c) == IC::BAD, "the IPv6 code's spare bit set: BAD");
        Check(IC::Read(V2ByHand(1, 0, 0, a, 61234, 5, 0, 40), &c) == IC::OK, "... clear: OK");
        // (sub-kinds 3 and 4 are known since the home-network address came: HomeCodes; a 40-symbol text of either is BAD)
        for ( int sub : {3, 4} )
            Check(IC::Read(V2ByHand(sub, 0, 0, a, 61234, 5, 0, 40), &c) == IC::BAD, "a known sub-kind of the wrong length: BAD " + std::to_string(sub));
        for ( int sub : {0, 5, 6, 7} )
        {
            const std::string t = V2ByHand(sub, 0, 0, a, 61234, 5, 0, 40);
            Check(IC::Read(t, &c) == IC::NEWER && c.version == 2 && c.sub == sub, "an unknown sub-kind needs a newer game: " + std::to_string(sub));
            Check(JoinTarget::Resolve(true, t, 61234).kind == JoinTarget::CODE_NEWER, "... in the join box too");
        }
        Check(IC::Read(V2ByHand(1, 0, 0, a, 61234, 5, 0, 50), &c) == IC::BAD, "sub-kind 1 at the length of sub-kind 2: BAD");
        Check(IC::Read(V2ByHand(2, Ip("203.0.113.9"), 61234, a, 61234, 5, 0, 52), &c) == IC::BAD, "sub-kind 2 too long: BAD");
        // the reader's stop: 64 symbols
        Check(IC::Read(std::string(65, '0'), &c) == IC::BAD, "65 symbols: no code");
    }

    // unusable addresses: never written, refused when read
    {
        const char *bad6[] = {"::", "::1", "fe80::1", "ff02::1", "::ffff:192.0.2.1", "64:ff9b::c000:201", "2001:db8::1"};
        IC::TestAllow6().documentation = false;   // (as a release game)
        for ( const char *t : bad6 )
        {
            uint8_t a[16];
            V6(t, a);
            IC::Code c;
            Check(IC::Encode6(a, 61234, 1).empty() && IC::EncodeBoth(Ip("203.0.113.9"), 61234, a, 61234, 1).empty(),
                  std::string("an unusable IPv6 address makes no code: ") + t);
            Check(IC::Read(V2ByHand(1, 0, 0, a, 61234, 1, 0, 40), &c) == IC::NO_ADDRESS &&
                  IC::Read(V2ByHand(2, Ip("203.0.113.9"), 61234, a, 61234, 1, 0, 50), &c) == IC::NO_ADDRESS,
                  std::string("... and is refused when read: ") + t);
            Check(JoinTarget::Resolve(true, V2ByHand(1, 0, 0, a, 61234, 1, 0, 40), 61234).kind == JoinTarget::CODE_NO_ADDRESS,
                  std::string("... in the join box too: ") + t);
            Check(JoinTarget::CodeLike(V2ByHand(1, 0, 0, a, 61234, 1, 0, 40)), "... and such a code is never looked up as a name");
        }
        uint8_t g[16];
        V6("fd12:3456:789a:1::42", g);
        IC::Code c;
        Check(IC::Read(V2ByHand(1, 0, 0, g, 0, 1, 0, 40), &c) == IC::NO_ADDRESS, "IPv6 port 0 refused");
        Check(IC::Read(V2ByHand(2, 0, 61234, g, 61234, 1, 0, 50), &c) == IC::NO_ADDRESS, "the IPv4 part 0.0.0.0 refused");
        Check(IC::Read(V2ByHand(1, 0, 0, g, 61234, 1, 0, 40), &c) == IC::OK, "a unique-local address is fine");
        // test switches: loopback for two games on one computer, the documentation prefix for tests
        uint8_t l[16], d[16];
        V6("::1", l);
        V6("2001:db8::1", d);
        IC::TestAllow6().loopback = true;
        Check(!IC::Encode6(l, 61234, 1).empty() && IC::Encode6(d, 61234, 1).empty(), "the loopback switch allows ::1 only");
        IC::TestAllow6().loopback = false;
        IC::TestAllow6().documentation = true;
        Check(IC::Encode6(l, 61234, 1).empty() && !IC::Encode6(d, 61234, 1).empty(), "the documentation switch allows 2001:db8::/32 only");
    }

    // old codes: every earlier kind still reads exactly as before
    for ( const char *a : kSamples )
    {
        IC::Code c;
        Check(IC::Read(IC::Encode(Ip(a), 61234), &c) == (IC::UsableAddress(Ip(a), 61234) ? IC::OK : IC::NO_ADDRESS) && !c.has6 &&
                  (c.has4 || !IC::UsableAddress(Ip(a), 61234)),
              std::string("a home code reads as before: ") + a);
        IC::Code k;
        Check(IC::Read(IC::EncodeKeyed(Ip(a), 61234, 77), &k) == IC::OK && !k.has6 && k.has4 && k.key == 77 && k.sub == -1,
              std::string("an internet code reads as before: ") + a);
        const JoinTarget::Result r = JoinTarget::Resolve(true, IC::EncodeKeyed(Ip(a), 61234, 77), 61234);
        Check(r.kind == JoinTarget::CODE && !r.has6 && r.host == a, std::string("... and joins over IPv4 as before: ") + a);
    }

    // log lines: the IPv6 part only as its /64, never the key or the code
    {
        uint8_t a[16];
        V6("2001:db8:ffff:1:a1b2:c3d4:e5f6:789", a);
        const std::string cb = IC::EncodeBoth(Ip("203.0.113.9"), 61234, a, 61437, 0x123456789Aull);
        const std::string lt = IC::LogText(cb);
        Check(lt.find("an internet code with a join key, for an outside address #") == 0 && lt.find(" and an IPv6 address #") != std::string::npos &&
                  lt.find("203.0.113") == std::string::npos && lt.find("2001:db8") == std::string::npos && lt.find("61234") == std::string::npos,
              "the log names the IPv4 and IPv6 addresses by kind only: " + lt);
        Check(lt.find(IC::KeyText(0x123456789Aull)) == std::string::npos && lt.find(Bare(cb).substr(10, 8)) == std::string::npos &&
                  lt.find("a1b2") == std::string::npos,
              "... never the key, the code or the computer's own part");
        Check(JoinTarget::LogText(cb) == lt, "the join box's log text is the same");
        const std::string l6 = IC::LogText(IC::Encode6(a, 61437, 1));
        Check(l6.find("an internet code with a join key, for an IPv6 address #") == 0 && l6.find("2001:db8") == std::string::npos, "IPv6 only: " + l6);
    }
    IC::TestAllow6() = IC::Test6();
}


// version 2 / sub-kinds 3 and 4: the internet code that holds the host's home-network address too
static std::string HomeByHand(uint32_t ip, uint16_t port, uint32_t home, const uint8_t *ip6, uint16_t port6, uint64_t key, int spare)
{
    std::vector<int> b;
    auto put = [&](uint64_t v, int n) {
        for ( int i = n - 1; i >= 0; i-- )
            b.push_back(i < 64 ? (int)(v >> i & 1) : 0);
    };
    const int symbols = ip6 ? IC::kSymbolsHome6 : IC::kSymbolsHome;
    put(2, 2);
    put(ip6 ? 4 : 3, 3);
    put(ip, 32);
    put(port, 16);
    put(home, 32);
    if ( ip6 )
    {
        for ( int i = 0; i < 16; i++ )
            put(ip6[i], 8);
        put(port6, 16);
    }
    put(key, 40);
    put((uint64_t)spare, symbols * 5 - 10 - (int)b.size());
    uint32_t crc = 0x3FF;
    for ( int bit : b )
        crc = IC::Crc10((uint64_t)bit, 1, crc);
    put(crc, 10);
    std::string out;
    for ( int s = 0; s < symbols; s++ )
    {
        int v = 0;
        for ( int k = 0; k < 5; k++ )
            v = v << 1 | b[5 * s + k];
        out += IC::Alphabet()[v];
    }
    return out;
}

static bool InviteMessageFindsCode(const std::string &code)
{
    const InviteMessage::Result m = InviteMessage::Find("Join my game (THANDI): https://uareforged.pages.dev/join#" + code + "\nmore");
    return m.found == InviteMessage::FOUND && m.code == code && m.name == "THANDI";
}

static void HomeCodes()
{
    const uint64_t key = 0x123456789Aull;
    uint8_t a6[16];
    V6("2001:db8::7", a6);
    IC::TestAllow6().documentation = true;
    for ( const char *home : {"192.168.1.20", "10.0.0.5", "172.20.3.4"} )
    {
        // sub-kind 3: 27 symbols, 33 characters
        const std::string c = IC::EncodeHome(Ip("198.51.100.7"), 58178, Ip(home), key);
        Check(c.size() == 33 && Bare(c).size() == IC::kSymbolsHome, std::string("an internet code with the home address is 27 symbols: ") + c);
        Check(Bare(c) == HomeByHand(Ip("198.51.100.7"), 58178, Ip(home), nullptr, 0, key, 0), "sub-kind 3 matches the layout written by hand");
        IC::Code r;
        Check(IC::Read(c, &r) == IC::OK && r.has4 && !r.has6 && r.hasHome && r.home == Ip(home) && r.ip == Ip("198.51.100.7") &&
              r.port == 58178 && r.keyed && r.key == key && r.version == 2 && r.sub == 3,
              std::string("sub-kind 3 reads back: ") + home);
        // the join box: the outside address and port as before, the home address beside it, the key sent
        const JoinTarget::Result j = JoinTarget::Resolve(true, c, 61234);
        Check(j.kind == JoinTarget::CODE && j.host == "198.51.100.7" && j.port == 58178 && j.home == Ip(home) && !j.has6 && j.keyed &&
              JoinTarget::JoinKey(j) == IC::KeyText(key) && JoinTarget::Connects(j) && JoinTarget::CodeLike(c),
              "the join box reads sub-kind 3 (outside address, home address, key)");
        // sub-kind 4: 56 symbols, 69 characters (fits the box's 72)
        const std::string c4 = IC::EncodeHome(Ip("198.51.100.7"), 61234, Ip(home), key, a6, 61234);
        Check(c4.size() == 69 && Bare(c4).size() == IC::kSymbolsHome6 && (int)c4.size() <= JoinTarget::kCodeTextMax && JoinTarget::CodeTextOk(c4),
              "sub-kind 4 is 56 symbols, 69 characters, and the box takes it");
        Check(Bare(c4) == HomeByHand(Ip("198.51.100.7"), 61234, Ip(home), a6, 61234, key, 0), "sub-kind 4 matches the layout written by hand");
        IC::Code back4;
        Check(IC::Read(c4, &back4) == IC::OK && back4.has4 && back4.has6 && back4.hasHome && back4.home == Ip(home) && memcmp(back4.ip6, a6, 16) == 0 &&
              back4.port6 == 61234 && back4.key == key && back4.sub == 4, "sub-kind 4 reads back");
        const JoinTarget::Result j4 = JoinTarget::Resolve(true, c4, 61234);
        Check(j4.kind == JoinTarget::CODE && j4.has6 && j4.host == "198.51.100.7" && j4.home == Ip(home), "the join box reads sub-kind 4");
        // the invite message finds it, and logs name only the addresses (never the code: it holds the key)
        Check(InviteMessageFindsCode(c) && InviteMessageFindsCode(c4), "the invite message reader finds both");
        const std::string log = IC::LogText(c);
        Check(log.find(Bare(c).substr(0, 8)) == std::string::npos && log.find(home) == std::string::npos &&
                  log.find("home network a home-network address #") != std::string::npos && log.find("not logged") != std::string::npos,
              "the log line names the home address by its kind, never the code: " + log);
        // every single-symbol slip and every swap of neighbours is caught
        const std::string bare = Bare(c);
        int missed = 0;
        for ( size_t i = 0; i < bare.size(); i++ )
            for ( int v = 0; v < 32; v++ )
            {
                std::string t = bare;
                if ( t[i] == IC::Alphabet()[v] )
                    continue;
                t[i] = IC::Alphabet()[v];
                IC::Code x;
                if ( IC::Read(t, &x) == IC::OK )
                    missed++;
            }
        for ( size_t i = 0; i + 1 < bare.size(); i++ )
        {
            std::string t = bare;
            if ( t[i] == t[i + 1] )
                continue;
            std::swap(t[i], t[i + 1]);
            IC::Code x;
            if ( IC::Read(t, &x) == IC::OK )
                missed++;
        }
        Check(missed == 0, "sub-kind 3: every slip and swap caught (" + std::to_string(missed) + " missed)");
        // one symbol too many or too few: never read as a code
        IC::Code y;
        Check(IC::Read(bare.substr(0, bare.size() - 1), &y) != IC::OK && IC::Read(bare + "0", &y) != IC::OK, "sub-kind 3 of the wrong length");
    }
    // the home address must be a private one: a public or loopback one is no code (loopback with the test switch only)
    Check(IC::EncodeHome(Ip("198.51.100.7"), 58178, Ip("203.0.113.5"), key).empty(), "a public home address: no code");
    Check(IC::EncodeHome(Ip("198.51.100.7"), 58178, Ip("127.0.0.1"), key).empty(), "loopback home address: no code (switch off)");
    Check(IC::EncodeHome(Ip("198.51.100.7"), 0, Ip("192.168.1.2"), key).empty(), "port 0: no code");
    IC::TestHomeLoopback() = true;
    const std::string lb = IC::EncodeHome(Ip("198.51.100.7"), 58178, Ip("127.0.0.1"), key);
    IC::Code l;
    Check(!lb.empty() && IC::Read(lb, &l) == IC::OK && l.home == Ip("127.0.0.1"), "loopback home address with the test switch");
    IC::TestHomeLoopback() = false;
    Check(IC::Read(lb, &l) == IC::NO_ADDRESS, "... and refused again without it");
    // a code made by hand with a public home address reads as NO_ADDRESS, one with a spare bit set (sub-kind 4) as BAD
    Check(IC::Read(HomeByHand(Ip("198.51.100.7"), 58178, Ip("203.0.113.5"), nullptr, 0, key, 0), &l) == IC::NO_ADDRESS,
          "a public home address in a code: no usable address");
    Check(IC::Read(HomeByHand(Ip("198.51.100.7"), 58178, Ip("192.168.1.2"), a6, 61234, key, 1), &l) == IC::BAD, "sub-kind 4 with its spare bit set");
    // sub-kinds 5 to 7 and 0 stay unknown (a later game's): NEWER, never a typo or an address
    for ( int sub : {0, 5, 6, 7} )
    {
        std::vector<int> b;
        auto put = [&](uint64_t v, int n) {
            for ( int i = n - 1; i >= 0; i-- )
                b.push_back(i < 64 ? (int)(v >> i & 1) : 0);
        };
        put(2, 2);
        put((uint64_t)sub, 3);
        put(0x5A5A5A5A5Aull, 40);
        put(0, 30 * 5 - 10 - (int)b.size());
        uint32_t crc = 0x3FF;
        for ( int bit : b )
            crc = IC::Crc10((uint64_t)bit, 1, crc);
        put(crc, 10);
        std::string t;
        for ( int s2 = 0; s2 < 30; s2++ )
        {
            int v = 0;
            for ( int k = 0; k < 5; k++ )
                v = v << 1 | b[5 * s2 + k];
            t += IC::Alphabet()[v];
        }
        Check(IC::Read(t, &l) == IC::NEWER, "version 2 / sub-kind " + std::to_string(sub) + ": a newer kind");
    }
    // the older kinds still read exactly as before
    IC::Code o;
    Check(IC::Read(IC::Encode(Ip("192.168.1.20"), 61234), &o) == IC::OK && !o.hasHome && !o.keyed, "version 1 still reads, no home address");
    Check(IC::Read(IC::EncodeKeyed(Ip("198.51.100.7"), 58178, key), &o) == IC::OK && !o.hasHome && o.keyed && o.ip == Ip("198.51.100.7"),
          "version 3 still reads, no home address");
    Check(IC::Read(IC::EncodeBoth(Ip("198.51.100.7"), 61234, a6, 61234, key), &o) == IC::OK && !o.hasHome && o.has6,
          "version 2 / sub-kind 2 still reads, no home address");
    Check(JoinTarget::Resolve(true, IC::EncodeKeyed(Ip("198.51.100.7"), 58178, key), 61234).home == 0, "an older internet code gives no home address");
    IC::TestAllow6().documentation = false;
}


// every slot of every kind checked before anything is read by family (a release game's rules: no test switch). The
// outside slots (versions 1 and 3 when not a home code, every IPv4 slot of version 2) hold outside addresses only; a home
// code's address and the home field are private, never a network's first or last number, and a home code names the
// game's port. Real encoder output first, then hostile codes made bit by bit
static void Slots()
{
    namespace JT = JoinTarget;
    const uint64_t key = 0x5A5A5A5A5Aull;
    uint8_t g[16];
    V6("2001:4860:4860::8888", g);
    const uint32_t out = Ip("81.2.69.160"), home = Ip("192.168.1.20");
    const char *notOutside[] = {"127.0.0.1", "10.0.0.2", "172.16.5.9", "192.168.1.50", "169.254.10.20", "100.64.10.20",
                                "100.127.255.1", "0.1.2.3", "224.0.0.1", "239.255.255.250", "255.255.255.255"};
    IC::Code c;
    // real codes of each kind read back with every address where it was put
    Check(IC::Read(IC::EncodeKeyed(out, 58178, key), &c) == IC::OK && c.ip == out && c.port == 58178, "keyed: outside address");
    Check(IC::Read(IC::EncodeKeyed(home, 61234, key), &c) == IC::OK && c.ip == home, "keyed: a home code");
    Check(IC::Read(IC::Encode(home, 61234), &c) == IC::OK && c.ip == home, "direct: a home code");
    Check(IC::Read(IC::EncodeBoth(out, 58178, g, 61234, key), &c) == IC::OK && c.has4 && c.ip == out && c.has6, "IPv4 and IPv6");
    Check(IC::Read(IC::EncodeHome(out, 58178, home, key), &c) == IC::OK && c.ip == out && c.home == home, "sub-kind 3");
    Check(IC::Read(IC::EncodeHome(out, 58178, home, key, g, 61234), &c) == IC::OK && c.home == home && c.has6, "sub-kind 4");
    int made = 0, read = 0;
    for ( const char *a : notOutside )
    {
        // no encoder puts these in an outside slot ...
        made += !IC::EncodeBoth(Ip(a), 61234, g, 61234, key).empty() + !IC::EncodeHome(Ip(a), 61234, home, key).empty() +
                !IC::EncodeHome(Ip(a), 61234, home, key, g, 61234).empty();
        // ... and a code made by hand with them reads as NO_ADDRESS, never as a target
        read += IC::Read(V2ByHand(2, Ip(a), 61234, g, 61234, key, 0, IC::kSymbolsBoth), &c) != IC::NO_ADDRESS;
        read += IC::Read(HomeByHand(Ip(a), 61234, home, nullptr, 0, key, 0), &c) != IC::NO_ADDRESS;
        read += IC::Read(HomeByHand(Ip(a), 61234, home, g, 61234, key, 0), &c) != IC::NO_ADDRESS;
        read += JT::Connects(JT::Resolve(true, V2ByHand(2, Ip(a), 61234, g, 61234, key, 0, IC::kSymbolsBoth), 61234));
    }
    Check(made == 0, "no IPv4 and IPv6 / home code with a loopback, private, link-local, shared, multicast or broadcast outside address");
    Check(read == 0, "such codes made by hand: refused (the IPv6 part does not let the IPv4 part through)");
    // a single-address code: loopback, link-local, shared, multicast, broadcast, 0.x refused; private only as a home code
    int single = 0;
    for ( const char *a : {"127.0.0.1", "169.254.10.20", "100.64.10.20", "224.0.0.1", "255.255.255.255", "0.1.2.3", "192.168.1.255",
                           "192.168.1.0", "10.0.0.255"} )
        single += !IC::EncodeKeyed(Ip(a), 61234, key).empty() + (IC::Read(KeyedByHand(Ip(a), 61234, key), &c) == IC::OK);
    Check(single == 0, "single-address codes: loopback, link-local, shared, multicast, broadcast and a network's first/last number refused");
    // a home code names the game's port: another port (another service on the friend's own network) is refused
    Check(JT::Resolve(true, KeyedByHand(home, 53, key), 61234).kind == JT::CODE_OTHER_PORT &&
              JT::Resolve(true, KeyedByHand(Ip("10.0.0.2"), 1900, key), 61234).kind == JT::CODE_OTHER_PORT,
          "a home code for another port (DNS, SSDP): refused");
    Check(JT::Resolve(true, KeyedByHand(out, 58178, key), 61234).kind == JT::CODE, "an outside code may name another port (the router's)");
    // the home field: private, not .0 / .255, never the outside address itself, never public or loopback
    for ( const char *h : {"192.168.1.255", "192.168.1.0", "203.0.113.5", "127.0.0.1", "169.254.1.1", "100.64.1.1"} )
        Check(IC::EncodeHome(out, 58178, Ip(h), key).empty() && IC::Read(HomeByHand(out, 58178, Ip(h), nullptr, 0, key, 0), &c) == IC::NO_ADDRESS,
              std::string("home field ") + h + ": refused");
    // loopback stays possible only with the test switch (test builds: two games on one computer)
    IC::TestHomeLoopback() = true;
    Check(IC::Read(IC::EncodeKeyed(Ip("127.0.0.1"), 61437, key), &c) == IC::OK, "loopback with the test switch");
    IC::TestHomeLoopback() = false;
    Check(IC::Read(KeyedByHand(Ip("127.0.0.1"), 61437, key), &c) == IC::NO_ADDRESS, "... and never without it");
}

int main()
{
    IC::TestHomeLoopback() = true;   // (the format's parts: loopback as two games on one computer)
    RoundTrips();
    Spelling();
    Typos();
    Versions();
    Unusable();
    Vectors();
    Strict();
    JoinBox();
    NameAndCodeSweeps();
    Home();
    LinkRules();
    PasteChord();
    Paste();
    KeyedRoundTrips();
    KeyedSpelling();
    KeyedTypos();
    OldKinds();
    KeyedJoinBox();
    KeyNeverLogged();
    OutsideOption();
    IPv6Codes();
    IC::TestHomeLoopback() = false;   // (from here: a release game's rules)
    HomeCodes();
    Slots();
    for ( const char *host : {"::1", "[::1]", "[::1]:61234", "fd00:1::acbd", "[fd00:1::acbd]:61234"} )
    {
        const auto r = JoinTarget::Resolve(false, host, 61234);
        Check(JoinTarget::Connects(r) && r.kind == JoinTarget::ADDRESS && r.has6 && r.addr6.Port() == 61234 &&
              r.host.empty() && JoinTarget::JoinKey(r).empty(), std::string("direct IPv6 ") + host);
        Check(JoinTarget::LogText(host).find("acbd") == std::string::npos, "interface part kept out of logs");
    }
    for ( const char *host : {"[::1]:0", "[::1]:1234", "[::1", "::1]", "host]", "[host]:61234", "a:b:c", "::", "ff02::1",
                              "fe80::1", "64:ff9b::1", "::ffff:127.0.0.1", "::192.0.2.1", "fd00::1%1"} )
        Check(!JoinTarget::Connects(JoinTarget::Resolve(false, host, 61234)), std::string("refuse ") + host);
    printf("invite_code_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
