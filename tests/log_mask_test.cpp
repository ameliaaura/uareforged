// Network addresses in ordinary log lines (src/log_mask.h and the log helpers built on it: InviteCode::LogText,
// ReplyCode::LogText, JoinTarget::LogText, ZNDNet::LogText6): never a whole address, port, code or reply endpoint; the
// kind and a mark that is the same for the same address and port within a run. UA_LOG_ADDRESSES=1 shows them whole.
// No SDL, no network.
//   c++ -std=c++14 -Wall -Isrc tests/log_mask_test.cpp -o log_mask_test
#include "log_mask.h"
#include "invite_code.h"
#include "reply_code.h"
#include "join_target.h"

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

// none of these texts appears in the line
static bool Clean(const std::string &line, const std::vector<std::string> &secret)
{
    for ( const std::string &s : secret )
        if ( line.find(s) != std::string::npos )
            return false;
    return true;
}

int main()
{
    namespace IC = InviteCode;
    const uint32_t out = 0xCB007109;    // 203.0.113.9
    const uint32_t home = 0xC0A80132;   // 192.168.1.50
    const std::vector<std::string> secret = {"203.0.113", "192.168.1", "61234", "51000", "2001:db8", "db8:"};

    // addresses
    Check(LogMask::V4(out, 61234).find("an outside address #") == 0, "an outside address by kind: " + LogMask::V4(out, 61234));
    Check(LogMask::V4(home).find("a home-network address #") == 0, "a home-network address by kind");
    Check(LogMask::V4(0x64400001).find("a home-network address") == 0, "the shared 100.64/10 range counts as home-network");
    Check(LogMask::V4(0x7F000001, 61234) == "loopback (port 61234)", "loopback names no one: its port may show");
    Check(Clean(LogMask::V4(out, 61234), secret) && Clean(LogMask::V4(home, 61234), secret), "no address or port in the text");
    Check(LogMask::V4(out, 61234) == LogMask::V4(out, 61234), "the same address and port: the same mark");
    Check(LogMask::V4(out, 61234) != LogMask::V4(out, 61334), "a moved port: another mark");
    Check(LogMask::V4(out) != LogMask::V4(out + 1), "another address: another mark");
    uint8_t six[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 1, 0, 2, 0, 0, 0, 0, 0, 0, 0x12, 0x34};
    Check(LogMask::V6(six).find("an IPv6 address #") == 0 && Clean(LogMask::V6(six, 51000), secret), "IPv6 by kind");
    Check(ZNDNet::LogText6(six) == LogMask::V6(six), "the netlib's IPv6 log text is the masked one");
    Check(LogMask::List("192.168.1.50, 203.0.113.9").find("a home-network address #") == 0 &&
          Clean(LogMask::List("192.168.1.50, 203.0.113.9"), secret), "a list of the computer's own addresses");
    Check(LogMask::List("") == "none", "an empty list");
    Check(LogMask::Text("203.0.113.9:61234") == LogMask::V4(out, 61234), "address text with its port");

    // codes and replies
    IC::TestAllow6().documentation = true;
    const uint64_t key = 0x12345ABCDEull;
    const std::vector<std::string> codes = {IC::Encode(home, 61234), IC::EncodeKeyed(out, 61234, key), IC::Encode6(six, 61234, key),
                                            IC::EncodeBoth(out, 61234, six, 61234, key), IC::EncodeHome(out, 61234, home, key),
                                            IC::EncodeHome(out, 61234, home, key, six, 61234)};
    for ( const std::string &c : codes )
    {
        const std::string l = IC::LogText(c);
        std::vector<std::string> s = secret;
        s.push_back(c.substr(0, 9));
        Check(!c.empty() && Clean(l, s) && l.find("(the code is not logged)") != std::string::npos, "code of " + std::to_string(c.size()) + " characters: " + l);
        Check(Clean(JoinTarget::LogText(c), s), "the box's text holding a code of " + std::to_string(c.size()) + " characters");
    }
    Check(IC::LogText("hello") == "a text that is no code", "no code");
    ReplyCode::Code r;
    r.ip = out;
    r.port = 51000;
    ZNDNet::ParseHostPort("[2001:db8:1:2::1234]:51000", &r.six);
    Check(Clean(ReplyCode::LogText(r), secret), "a reply's endpoints: " + ReplyCode::LogText(r));
    IC::TestAllow6().documentation = false;

    // the join box's other texts
    Check(Clean(JoinTarget::LogText("203.0.113.9"), secret), "an address typed in the box");
    Check(Clean(JoinTarget::LogText("[2001:db8::1]:61234"), secret), "an IPv6 address typed in the box");
    Check(JoinTarget::LogText("my-friends-pc.example") == "a computer name of 21 characters", "a computer name by its length");

    // whole addresses only on request (a diagnosis)
    LogMask::FullForTests() = true;
    Check(LogMask::V4(out, 61234) == "203.0.113.9:61234", "UA_LOG_ADDRESSES: the whole address");
    LogMask::FullForTests() = false;

    printf("log_mask_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
