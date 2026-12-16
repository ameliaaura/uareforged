// The local co-op diagnostics file (src/coop_diag.h): the event ring, the size cap, and the redaction: the file is made
// from numbers and fixed words only, so names, chat text, addresses and paths cannot reach it even when they are put
// into every field that takes text. No engine.
//   c++ -std=c++14 -Wall -Isrc tests/coop_diag_test.cpp -o coop_diag_test
#include "coop_diag.h"

#include <cstdio>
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

using namespace CoopDiag;

// four numbers joined by dots (an IPv4 address) anywhere in the text
static bool HasAddress(const std::string &t)
{
    for ( size_t i = 0; i < t.size(); i++ )
    {
        size_t j = i;
        int groups = 0;
        while ( groups < 4 )
        {
            size_t k = j;
            while ( k < t.size() && t[k] >= '0' && t[k] <= '9' && k - j < 3 )
                k++;
            if ( k == j )
                break;
            groups++;
            j = k;
            if ( groups < 4 )
            {
                if ( j < t.size() && t[j] == '.' )
                    j++;
                else
                    break;
            }
        }
        if ( groups == 4 )
            return true;
    }
    return false;
}

static void Rings()
{
    Ring r;
    for ( int i = 0; i < kRing + 10; i++ )
        r.Add((uint32_t)i, EV_CHAT_SENT, i, 0);
    Check(r.count == kRing && r.total == (uint32_t)kRing + 10, "ring: capped, the total counted");
    Check(r.At(0).a == 10 && r.At(kRing - 1).a == kRing + 9, "ring: the oldest dropped first");
    r.Add(1, EV_REFUSED, 36, 2);
    r.Add(2, 999, 0, 0);
    Check(r.errors == 1 && r.At(kRing - 1).code == EV_NONE, "ring: errors counted, an unknown code kept as none");
    r.Clear();
    Check(r.count == 0 && r.total == 0, "ring: cleared");
}

static void Labels()
{
    Check(Label("0.9.4 dev-combatchat") == "0.9.4", "label: cut at a space");
    Check(Label("dev-combatchat") == "dev-combatchat" && Label("C10") == "C10", "label: a build label and a capability kept");
    Check(Label("/var/games/ua") == "-", "label: a path gives nothing");
    Check(Label("C:\\Games\\x") == "C", "label: cut at a drive's colon");
    Check(Label("192.168.1.20") == "-" && Label("10.0.0.1x") == "-", "label: three dots (an address) give nothing");
    Check(Label(std::string(100, 'a')).size() == 24, "label: 24 characters at most");
    Check(Label("") == "-", "label: never empty");
}

static void Redaction()
{
    Facts f;
    // every text field filled with what must never appear
    const std::string secret[] = {"/var/games/ua/env", "192.168.1.20", "GUESTTWO", "hello friends", "C:\\Games\\x"};
    f.version = "0.9.4 /var/games/ua/env 192.168.1.20";
    f.build = "192.168.1.20";
    f.capability = "C10 GUESTTWO";
    f.platform = "macOS hello friends";
    f.role = 2;
    f.mySeat = 2;
    for ( int s = 0; s < kSeats; s++ )
    {
        f.seat[s].state = s < 3 ? 2 : 0;
        f.seat[s].me = s == 2;
        f.seat[s].host = s == 0;
        f.seat[s].rttMs = 12;
        f.seat[s].bytesTo = 123456;
    }
    f.seat[1].provisional = true;
    f.level = 21;
    f.inMission = true;
    f.missionMs = 65000;
    f.chatSent = 3;
    f.chatLines = 9;
    Ring r;
    for ( int i = 0; i < 40; i++ )
        r.Add(1000u * i, (uint16_t)(i % EV_COUNT), i, -i);
    const std::string t = Format(f, r);
    Check(t.find("UA Reforged co-op diagnostics") == 0, "file: its heading first");
    Check(t.find("seat 3: in, this computer") != std::string::npos && t.find("seat 2: in, joining the running mission") != std::string::npos,
          "file: seats by number");
    Check(t.find("mission: 21") != std::string::npos && t.find("chat: 3 sent, 9 received") != std::string::npos, "file: the mission and the counts");
    for ( const std::string &s : secret )
        Check(t.find(s) == std::string::npos, "file: no '" + s + "'");
    Check(t.find('/') == std::string::npos && t.find('\\') == std::string::npos && t.find('@') == std::string::npos, "file: no path or mail characters");
    Check(!HasAddress(t), "file: no address");
    Check(HasAddress("x 10.0.0.1 y") && !HasAddress("0.9.4"), "the address test itself");
    Check(t.find("end\n") == t.size() - 4, "file: ends with its end line");
}

static void Cap()
{
    Facts f;
    Ring r;
    for ( int i = 0; i < kRing; i++ )
        r.Add(0xFFFFFFFFu, EV_REFUSED, -2147483647 - 1, -2147483647 - 1);
    const std::string t = Format(f, r);
    Check(t.size() <= kMaxFileBytes, "file: within the cap at the largest values");
    Check(FileName(2026, 12, 6, 9, 5, 7) == "coop-diagnostics-20261206-090507.txt", "file name");
    Check(FileName(2026, 12, 6, 9, 5, 7, 2) == "coop-diagnostics-20261206-090507-2.txt", "file name: a second one of the same second");
    // the host's file: a seat with no round trip yet says so; the data check and the campaign state's revision as numbers
    Facts h;
    h.role = 1;
    h.mySeat = 0;
    h.seat[0].state = 2;
    h.seat[0].me = h.seat[0].host = true;
    h.seat[1].state = 2;
    h.seat[1].dataCheck = 1;
    h.seat[2].state = 1;
    h.seat[2].rttMs = 40;
    h.seat[2].dataCheck = 0;
    h.manifest = 0x1234abcd;
    const std::string ht = Format(h, r);
    Check(ht.find("seat 2: in; round trip unavailable; data check matched") != std::string::npos, "file: no round trip yet: unavailable");
    Check(ht.find("seat 3: joining; round trip 40 ms; data check not matched") != std::string::npos, "file: a round trip and a data check");
    Check(ht.find("campaign state: revision 1234abcd") != std::string::npos, "file: the campaign state's revision");
}

int main()
{
    Rings();
    Labels();
    Redaction();
    Cap();
    printf("coop_diag_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
