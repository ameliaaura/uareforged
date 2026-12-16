// "Invite a friend" messages (src/invite_message.h): the three lines built, and the join box's reading of a pasted text:
// the whole message, the link, the bare code, look-alikes and dashes; hostile texts (over-long, a wrong checksum,
// control characters, two different codes, a code-like word) refused or ignored. No SDL, no network.
//   c++ -std=c++14 -Wall -Isrc tests/invite_message_test.cpp -o invite_message_test
#include "invite_message.h"

#include <cstdio>
#include <string>

using namespace InviteMessage;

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

static const char *L1 = "Join my UA Reforged co-op game (%s): %s";
static const char *L2 = "Or open UA Reforged > Co-op Campaign > Join a friend and paste this message.";
static const char *L3 = "Same version needed (%s). No game yet? https://uareforged.pages.dev/";

int main()
{
    uint32_t ip = 0, ip2 = 0;
    InviteCode::ParseIPv4("192.168.1.20", &ip);
    InviteCode::ParseIPv4("192.168.1.21", &ip2);
    const std::string home = InviteCode::Encode(ip, 61234);
    const std::string keyed = InviteCode::EncodeKeyed(ip, 61234, 0x123456789ULL);
    const std::string other = InviteCode::Encode(ip2, 61234);
    Check(!home.empty() && !keyed.empty() && !other.empty(), "test codes");

    const std::string shortMsg = Build(L1, L2, L3, "Thandi", "K7QF2M", "0.9.3");
    const std::string room = "r=0H1YT0FFP64YAWMGBF32S12TGJ";
    const std::string url = kJoinLink + room;
    Check(Find(url).code == room && Find(url + " " + url).found == FOUND, "can paste a return link");
    Check(Find(shortMsg + "\n" + url).found == TWO && Find(url + " " + home).found == TWO, "mixed links");
    Check(Find(url + "X").found == NONE && Find(room).found == NONE, "require whole return link");
    const Result link = Find(shortMsg);
    Check(link.found == FOUND && link.code == "K7Q-F2M" && link.name == "Thandi", "short link and callsign");
    Check(Find(shortMsg + "\n" + home).found == TWO, "different short and long invites");
    Check(Find("Please send it").found == NONE && Find("secret").found == NONE, "no clipboard words as short codes");
    const std::string msg = Build(L1, L2, L3, "Thandi", keyed, "0.8.7");
    Check(msg == "Join my UA Reforged co-op game (Thandi): https://uareforged.pages.dev/join#" + keyed +
                     "\nOr open UA Reforged > Co-op Campaign > Join a friend and paste this message.\n"
                     "Same version needed (0.8.7). No game yet? https://uareforged.pages.dev/",
          "the three lines");
    Result r = Find(msg);
    Check(r.found == FOUND && r.code == keyed && r.name == "Thandi", "the whole message: code and name");
    r = Find("https://uareforged.pages.dev/join#" + keyed);
    Check(r.found == FOUND && r.code == keyed && r.name.empty(), "the link alone");
    r = Find("  " + home + "  \n");
    Check(r.found == FOUND && r.code == home, "the bare code");
    std::string lower = keyed;
    for ( char &c : lower )
        c = (char)tolower((unsigned char)c);
    r = Find(lower);
    Check(r.found == FOUND, "lower case");
    std::string crlf = msg;
    for ( size_t at = crlf.find('\n'); at != std::string::npos; at = crlf.find('\n', at + 2) )
        crlf.insert(at, "\r");
    Check(Find(crlf).found == FOUND, "CRLF lines");
    Check(Find("Thanks! " + msg + "\nsee you").found == FOUND, "the message inside a chat");
    Check(Find(msg + "\n" + msg).found == FOUND, "the same message twice");
    std::string undashed;
    for ( char c : keyed )
        if ( c != '-' )
            undashed += c;
    Check(Find(keyed + " " + undashed).found == FOUND, "one code, two spellings");
    Check(Find(home + "\n" + other).found == TWO, "two different codes");
    Check(Find(Build(L1, L2, L3, "Thandi", keyed, "0.8.7") + "\n" + Build(L1, L2, L3, "Sipho", home, "0.8.7")).found == TWO,
          "two different messages");
    // a wrong checksum: the last symbol changed
    std::string bad = keyed;
    bad.back() = bad.back() == '0' ? '1' : '0';
    Check(Find(bad).found == NONE, "a wrong checksum");
    Check(Find(Build(L1, L2, L3, "Thandi", bad, "0.8.7")).found == NONE, "a message with a broken code");
    Check(Find(std::string(kTextMax + 1, 'A')).found == TOO_LONG, "over-long");
    Check(Find(std::string(kTextMax - 40, ' ') + home).found == FOUND, "long but within the limit");
    Check(Find(std::string(200, '7')).found == NONE, "a long run of symbols");
    Check(Find("").found == NONE && Find("hello there").found == NONE, "no code");
    Check(Find(std::string("\x01\x02") + home + "\x7f").found == FOUND, "control characters around");
    Check(Find(std::string("ab\0cd", 5) + " " + home).found == FOUND, "a NUL before");
    // the name: control characters and brackets dropped, capped
    r = Find("Join (Th\x01" "an\x1b" "di): " + home);
    Check(r.found == FOUND && r.name == "Thandi", "control characters out of the name");
    r = Find("Join (" + std::string(60, 'W') + "): " + home);
    Check(r.name.size() == kNameMax, "a long name capped");
    r = Find(home + " (Pieter)");
    Check(r.found == FOUND && r.name.empty(), "a name after the code is not the host's");
    Check(CleanName("Aisha (x)") == "Aisha x", "brackets dropped");
    Check(CleanName("\xE3\x81\x82\xE3\x81") == "\xE3\x81\x82", "a cut UTF-8 character dropped");
    Check(Build(L1, L2, L3, "(evil)\n%s", home, "0.8.7").find("\n%s") == std::string::npos, "a callsign cannot add a line");
    printf("invite_message_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
