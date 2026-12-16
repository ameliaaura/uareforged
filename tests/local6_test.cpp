// This computer's IPv6 address for the invite code (src/local6.h): the rules only (temporary first, the system's own
// choice and its interface, never a deprecated, tentative, VPN or EUI-64 address while another is there), and the home
// /64 networks. Addresses are from the documentation prefix 2001:db8::/32 (allowed by the test switch) and fd00::/8.
//   c++ -std=c++14 -Wall -Isrc tests/local6_test.cpp -o local6_test
#include "local6.h"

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

static Local6::Addr A(const char *t, uint32_t ifindex, bool temporary = false, bool deprecated = false, bool ready = true,
                      bool eligible = true)
{
    Local6::Addr a;
    if ( !ZNDNet::Parse6(t, strlen(t), a.ip) )
        printf("FAIL: test address %s\n", t);
    a.ifindex = ifindex;
    a.temporary = temporary;
    a.deprecated = deprecated;
    a.ready = ready;
    a.eligibleLink = eligible;
    return a;
}

static std::string Picked(const Local6::Addr *sys, const std::vector<Local6::Addr> &l)
{
    Local6::Addr out;
    return Local6::Pick(sys, l, &out) ? ZNDNet::Text6(out.ip) : std::string("none");
}

int main()
{
    InviteCode::TestAllow6().documentation = true;
    const Local6::Addr stable = A("2001:db8:1:2::a", 4), temp = A("2001:db8:1:2:1234:5678:9abc:def0", 4, true),
                       temp2 = A("2001:db8:1:2:aaaa:bbbb:cccc:dddd", 4, true), eui = A("2001:db8:1:2:211:22ff:fe33:4455", 4),
                       ll = A("fe80::1", 4), ula = A("fd00:1:2:3::5", 4), vpn = A("2001:db8:99:1::7", 9, false, false, true, false),
                       oldTemp = A("2001:db8:1:2:1111:2222:3333:4444", 4, true, true), dad = A("2001:db8:1:2:5555::1", 4, true, false, false),
                       other = A("2001:db8:7:7::9", 5, true);

    Check(Picked(nullptr, {}) == "none", "no address: none");
    Check(Picked(nullptr, {ll, ula}) == "none", "link-local and unique-local only: none (the code needs a global address)");
    Check(Picked(nullptr, {stable, temp}) == "2001:db8:1:2:1234:5678:9abc:def0", "a temporary address before a stable one");
    Check(Picked(&temp2, {stable, temp, temp2}) == "2001:db8:1:2:aaaa:bbbb:cccc:dddd", "the system's own temporary choice first");
    Check(Picked(&stable, {stable, temp}) == "2001:db8:1:2:1234:5678:9abc:def0", "a temporary address before the system's stable choice");
    Check(Picked(&stable, {eui, stable}) == "2001:db8:1:2::a", "the system's stable choice when there is no temporary one");
    Check(Picked(&eui, {eui, stable}) == "2001:db8:1:2::a", "never EUI-64 while another global address is there");
    Check(Picked(nullptr, {eui}) == "2001:db8:1:2:211:22ff:fe33:4455", "EUI-64 when it is the only one");
    Check(Picked(nullptr, {oldTemp, stable}) == "2001:db8:1:2::a", "never a deprecated address");
    Check(Picked(nullptr, {oldTemp}) == "none", "a deprecated address alone: none");
    Check(Picked(nullptr, {dad, stable}) == "2001:db8:1:2::a", "never a tentative or duplicated address");
    Check(Picked(nullptr, {vpn}) == "none", "never a VPN or virtual adapter's address");
    Check(Picked(&vpn, {vpn, stable}) == "2001:db8:1:2::a", "the system's choice on a VPN: the hardware interface's address");
    Check(Picked(&stable, {other, stable}) == "2001:db8:1:2::a", "the system's interface before another one's temporary address");
    Check(Picked(nullptr, {other, stable}) == "2001:db8:7:7::9", "no system choice: any interface, temporary first");
    {
        Local6::Addr sys = A("2001:db8:5:5::5", 3);   // not in the list (an address that went away)
        Check(Picked(&sys, {stable, temp}) == "2001:db8:1:2:1234:5678:9abc:def0", "a system choice not in the list is passed over");
    }
    // release rules: the documentation prefix is never a candidate
    InviteCode::TestAllow6().documentation = false;
    Check(Picked(nullptr, {stable, temp}) == "none", "a release game never puts a documentation address in its code");
    Local6::Addr g = A("3fff:1:2:3::4", 4, true);   // (3fff::/20: the newer documentation prefix, global by class)
    Check(Picked(nullptr, {g}) == "3fff:1:2:3::4", "a global address is picked in a release game");
    InviteCode::TestAllow6().documentation = true;

    // the home /64s
    const std::vector<uint64_t> nets = Local6::HomeNets({stable, temp, eui, ll, ula, vpn, oldTemp, other});
    Check(nets.size() == 3, "home networks: one /64 each, no repeats, no link-local, no VPN (" + std::to_string(nets.size()) + ")");
    Check(nets.size() == 3 && nets[0] == 0x20010db800010002ull && nets[1] == 0xfd00000100020003ull && nets[2] == 0x20010db800070007ull,
          "home networks: the right /64s");
    {
        std::vector<Local6::Addr> many;
        for ( int i = 0; i < 40; i++ )
        {
            Local6::Addr a = stable;
            a.ip[7] = (uint8_t)i;
            many.push_back(a);
        }
        Check(Local6::HomeNets(many).size() == 16, "home networks: at most 16");
    }
    printf("local6_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
