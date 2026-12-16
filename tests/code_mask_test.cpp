// Codes and addresses drawn as dots (src/code_mask.h): invite codes of every length and reply codes in a line of
// text, IPv4 and IPv6 addresses with and without ports, whole values, the text around them kept, and look-alikes that
// stay readable. No SDL, no engine.
//   c++ -std=c++14 -Wall -Isrc tests/code_mask_test.cpp src/code_mask.cpp -o code_mask_test
#include "code_mask.h"
#include "invite_code.h"
#include "reply_code.h"

#include <cstdio>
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

static void Same(const std::string &got, const std::string &want, const std::string &what)
{
    Check(got == want, what + ": \"" + got + "\", want \"" + want + "\"");
}

// nothing of the code's symbols is left in the line: none of its groups (of any length) is found in it
static bool Hidden(const std::string &line, const std::string &code)
{
    size_t from = 0;
    while ( from <= code.size() )
    {
        size_t to = code.find('-', from);
        if ( to == std::string::npos )
            to = code.size();
        if ( line.find(code.substr(from, to - from)) != std::string::npos )
            return false;
        from = to + 1;
    }
    return true;
}

static int Symbols(const std::string &code)
{
    int n = 0;
    for ( char c : code )
        n += c != '-';
    return n;
}

// one code of each kind, as the encoders make them (documentation addresses)
static const std::vector<std::string> &RealCodes()
{
    static std::vector<std::string> codes;
    if ( codes.empty() )
    {
        namespace IC = InviteCode;
        const uint32_t ip = 0xCB007109;     // 203.0.113.9
        const uint32_t home = 0xC0A80132;   // 192.168.1.50
        const uint64_t key = 0x12345ABCDEull;
        uint8_t six[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x12, 0x34};
        // (2001:db8::/32 is the documentation prefix: the encoders take it only with their test switch)
        IC::TestAllow6().documentation = true;
        codes.push_back(IC::Encode(ip, 61234));
        codes.push_back(IC::EncodeKeyed(ip, 61234, key));
        codes.push_back(IC::Encode6(six, 61234, key));
        codes.push_back(IC::EncodeBoth(ip, 61234, six, 61234, key));
        codes.push_back(IC::EncodeHome(ip, 61234, home, key));
        codes.push_back(IC::EncodeHome(ip, 61234, home, key, six, 61234));
        codes.push_back(ReplyCode::Encode(ip, 51000, key));
        ReplyCode::Code c6;
        ZNDNet::ParseHostPort("[2001:db8::1234]:51000", &c6.six);
        codes.push_back(ReplyCode::Encode(c6, key));
        ReplyCode::Code both = c6;
        both.ip = ip;
        both.port = 51000;
        codes.push_back(ReplyCode::Encode(both, key));
        IC::TestAllow6().documentation = false;
    }
    return codes;
}

int main()
{
    using CodeMask::Dots;
    using CodeMask::Line;
    const std::string d = "*";

    // whole values
    Same(Dots("ABCD-EFGH-JKMN", d), "****-****-****", "a code keeps its groups");
    Same(Dots("192.0.2.7", d), "*********", "an address");
    Same(Dots("", d), "", "nothing");
    Same(Dots("AB CD", "\xE2\x80\xA2"), "\xE2\x80\xA2\xE2\x80\xA2 \xE2\x80\xA2\xE2\x80\xA2", "a dot of several bytes");
    Same(Dots("\xD0\x90\xD0\x91", d), "**", "one dot for each character");

    // codes of every length the game makes (the encoders' own output, grouped as they group them), alone, in a sentence
    // and as the copy confirmation drew them
    for ( const std::string &code : RealCodes() )
    {
        const std::string n = std::to_string(Symbols(code)) + " symbols (" + std::to_string(code.size()) + " characters)";
        const std::string line = "Copied: " + code + " (send it to a friend)";
        const std::string masked = Line(line, d);
        Check(Hidden(masked, code), "code of " + n + " hidden: " + masked);
        Same(masked, "Copied: " + Dots(code, d) + " (send it to a friend)", "code of " + n + ", the rest kept");
        Same(Line(code, d), Dots(code, d), "code of " + n + " alone");
        Same(Line("Kopiert: " + code, d), "Kopiert: " + Dots(code, d), "code of " + n + " after a colon");
    }
    {
        // every length met, each once
        std::vector<int> got;
        for ( const std::string &code : RealCodes() )
            got.push_back(Symbols(code));
        const std::vector<int> want = {12, 20, 40, 50, 27, 56, 16, 36, 45};
        Check(got == want, "the test covers every code length the game makes");
        Check(RealCodes()[4].size() == 33 && RealCodes()[5].size() == 69, "the home codes are 33 and 69 characters long");
        const std::string &home = RealCodes()[4];
        Check(home.size() - home.rfind('-') - 1 == 3, "the 27-symbol code ends in a group of three");
    }
    Same(Line("Code ABCD-EFGH-JKMN.", d), "Code ****-****-****.", "a full stop after the code");
    Same(Line("(ABCD-EFGH-JKMN)", d), "(****-****-****)", "in brackets");
    Same(Line("AB-CDEF-GHJK", d), "**-****-****", "a short first group");
    Same(Line("ABCD-EFGH-JK", d), "****-****-**", "a short last group");
    Same(Line("ABCD-EFGH-J.", d), "****-****-*.", "a last group of one, a full stop after it");

    // look-alikes that stay as they are
    Same(Line("UDP port 61234", d), "UDP port 61234", "a port number alone");
    Same(Line("ABCD-EFGH", d), "ABCD-EFGH", "two groups are not a code");
    Same(Line("ABCD-EFG-HJKM", d), "ABCD-EFG-HJKM", "a short middle group");
    Same(Line("ABCD-EFG-HJKM-NPQ", d), "ABCD-EFG-HJKM-NPQ", "a short middle group before a short last one");
    Same(Line("AB-CDEF-GH", d), "AB-CDEF-GH", "short groups at both ends");
    Same(Line("ABCDE-FGHJ-KMNP", d), "ABCDE-FGHJ-KMNP", "a long first group");
    Same(Line("abcd-efgh-jkmn", d), "abcd-efgh-jkmn", "small letters are not the game's codes");
    Same(Line("ILOU-ILOU-ILOU", d), "ILOU-ILOU-ILOU", "letters outside the alphabet");
    Same(Line("Version 0.9.4", d), "Version 0.9.4", "a version number");
    Same(Line("Press F3: next unit", d), "Press F3: next unit", "a key and a colon");
    Same(Line("Others join at: (UDP port 61234)", d), "Others join at: (UDP port 61234)", "a colon at a word's end");
    Same(Line("1.2.3.4.5", d), "1.2.3.4.5", "five numbers are not an address");
    Same(Line("1234.1.1.1", d), "1234.1.1.1", "a part of four digits");

    // IPv4
    Same(Line("Others join at: 192.0.2.7 (UDP port 61234)", d), "Others join at: ********* (UDP port 61234)", "an address in a line");
    Same(Line("192.0.2.7:61234", d), "***************", "with its port");
    Same(Line("192.0.2.7, 198.51.100.20", d), "*********, *************", "two of them");
    Same(Line("Router address 203.0.113.9 is private", d), "Router address *********** is private", "the router's address");

    // IPv6
    Same(Line("at 2001:db8::1 now", d), "at *********** now", "a short IPv6 address");
    Same(Line("[2001:db8:0:0:1:2:3:4]:61234", d), "****************************", "in brackets with a port");
    Same(Line("fe80::1%en0 and ::1", d), "*********** and ***", "a zone and the loopback");
    Same(Line("::ffff:192.0.2.7", d), "****************", "an IPv4 address inside IPv6");
    Check(Line("2001:db8:85a3::8a2e:370:7334", d).find("db8") == std::string::npos, "a long IPv6 address hidden");

    // a code and an address in one line
    const std::string both = "The code holds the address 192.0.2.7 and ABCD-EFGH-JKMN-PQRS-TVWX";
    Same(Line(both, d), "The code holds the address ********* and ****-****-****-****-****", "a code and an address");

    // a lobby row's player name (the co-op page draws it through Line): a name written as an address or a code is
    // hidden, an ordinary name is not touched
    Same(Line("   192.0.2.7:61234", d), "   ***************", "a player named as an address with its port");
    Same(Line("   203.0.113.9", d), "   ***********", "a player named as an address");
    Same(Line("   ABCD-EFGH-JKMN", d), "   ****-****-****", "a player named as a code");
    Same(Line("   Thandi", d), "   Thandi", "an ordinary name");
    Same(Line("   Player 2", d), "   Player 2", "a name with a number");
    Same(Line("   Red-Fox-7", d), "   Red-Fox-7", "a name with dashes");

    printf("code_mask_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
