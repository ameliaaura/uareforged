// The host's automatic network set-up defaults (src/coop_netdefaults.h): on with no file, on with a file that holds no
// choice, and a player's earlier choice kept, read from the files earlier versions wrote. No SDL, no network.
//   c++ -std=c++14 -Wall -Isrc tests/coop_netdefaults_test.cpp -o coop_netdefaults_test
#include "coop_netdefaults.h"

#include <cstdio>
#include <string>

using namespace CoopNetDefaults;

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

int main()
{
    // the files as earlier versions wrote them (src/net_helper.h FormatOption, the punch row's save)
    const std::string routerOff = "; co-op host: ask the home router (UPnP) to forward the game's port\nrouter_port_forwarding 0\n";
    const std::string routerOn = "; co-op host: ask the home router (UPnP) to forward the game's port\nrouter_port_forwarding 1\n";
    const std::string punchOff = "; co-op host: internet without router setup (asks public STUN servers for this computer's "
                                 "internet address while hosting)\nwithout_router_setup 0\n";
    const std::string punchOn = "; co-op host: internet without router setup\nwithout_router_setup 1\n";

    Check(RouterOn(false, std::string()), "router: no file: on");
    Check(PunchOn(false, std::string()), "punch: no file: on");
    Check(!RouterOn(true, routerOff), "router: turned off before: kept off");
    Check(RouterOn(true, routerOn), "router: turned on before: on");
    Check(!PunchOn(true, punchOff), "punch: turned off before: kept off");
    Check(PunchOn(true, punchOn), "punch: turned on before: on");
    Check(RouterOn(true, std::string()), "router: empty file: on");
    Check(RouterOn(true, "; only a comment\n"), "router: no line: on");
    Check(!RouterOn(true, "router_port_forwarding 0\r\n"), "router: CRLF file: off kept");
    Check(!RouterOn(true, "router_port_forwarding 0   \n"), "router: trailing spaces: off kept");
    Check(RouterOn(true, "router_port_forwarding 2\n"), "router: a broken value: the default");
    Check(RouterOn(true, "router_port_forwarding 00\n"), "router: a longer value: the default");
    Check(RouterOn(true, " router_port_forwarding 0\n"), "router: an indented line is not the line");
    Check(!RouterOn(true, "router_port_forwarding 0\nrouter_port_forwarding 1\n"), "router: the first line counts");
    Check(RouterOn(true, punchOff), "router: another option's file: the default");
    Check(PunchOn(true, routerOff), "punch: another option's file: the default");
    Check(Read("without_router_setup 1", "without_router_setup") == ON, "no newline at the end");
    Check(Read("without_router_setup", "without_router_setup") == NONE, "the key alone");
    Check(Read(std::string(5000, 'x') + "\nwithout_router_setup 0", "without_router_setup") == OFF, "after a long line");
    Check(Read(std::string("without_router_setup 0\0", 23), "without_router_setup") == NONE, "a NUL in the line");
    printf("coop_netdefaults_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
