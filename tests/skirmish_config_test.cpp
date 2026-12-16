// The skirmish test switch's value (src/skirmish_config.h): what it accepts and every refusal. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/skirmish_config_test.cpp src/skirmish_config.cpp -o skirmish_config_test
#include "skirmish_config.h"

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

static void Good(const char *v)
{
    SkirmishConfig::Config c;
    std::string why;
    Check(SkirmishConfig::Parse(v, &c, &why), std::string("accepted: ") + v + " (" + why + ")");
}

static void Bad(const char *v, const char *expectWhy)
{
    SkirmishConfig::Config c;
    c.map = 77; // must stay untouched on a refusal
    std::string why;
    const bool ok = SkirmishConfig::Parse(v, &c, &why);
    Check(!ok, std::string("refused: ") + (v ? v : "(null)"));
    Check(!ok && why.find(expectWhy) != std::string::npos, std::string("reason for '") + (v ? v : "(null)") + "' has '" +
          expectWhy + "', got '" + why + "'");
    Check(c.map == 77, std::string("output untouched for ") + (v ? v : "(null)"));
}

int main()
{
    // accepted, and the values land where they belong
    SkirmishConfig::Config c;
    std::string why;
    Check(SkirmishConfig::Parse("81,me=1,ally=6,enemy=3,4", &c, &why), "plan example");
    Check(c.map == 81 && c.me == 1 && c.allies.size() == 1 && c.allies[0] == 6 && c.enemies.size() == 2 &&
          c.enemies[0] == 3 && c.enemies[1] == 4 && !c.bot && c.statusSecs == 60 && c.killMeAt == -1, "plan example values");
    Check(SkirmishConfig::Parse("82,me=1,ally=6,enemy=3,4,bot=1,status=30,killenemies=0,killme=86400,berserk=5,allymove=10,"
                                "allyorder=11,killally=600", &c, &why), "every option");
    Check(c.bot && c.statusSecs == 30 && c.killEnemiesAt == 0 && c.killMeAt == 86400 && c.berserkAt == 5 &&
          c.allyMoveAt == 10 && c.allyOrderAt == 11 && c.killAllyAt == 600, "every option values");
    Good("82,me=1,enemy=6,3,4");          // no ally: the control run
    Check(SkirmishConfig::Parse("82,me=1,ally=6,enemy=3,4,failstation=1", &c, &why) && c.failStation == 1, "failstation player");
    Good("82,enemy=3,me=1");              // order of keys free
    Good("255,me=7,ally=2,5,enemy=1");    // two allies

    // malformed numbers and map ids
    Bad(NULL, "empty");
    Bad("", "empty");
    Bad("0,me=1,enemy=3", "level id");
    Bad("256,me=1,enemy=3", "level id");
    Bad("81x,me=1,enemy=3", "level id");
    Bad("-81,me=1,enemy=3", "level id");
    Bad(" 81,me=1,enemy=3", "level id");
    Bad("99999999999999999999,me=1,enemy=3", "level id");
    Bad("81,me=1,enemy=3,killme=oops", "killme");
    Bad("81,me=1,enemy=3,killme=", "killme");
    Bad("81,me=1,enemy=3,killme=-1", "killme");
    Bad("81,me=1,enemy=3,killme=86401", "killme");
    Bad("81,me=1,enemy=3,killme=4294967296", "killme");
    Bad("81,me=1,enemy=3,killenemies=1e3", "killenemies");
    Bad("81,me=1,enemy=3,status=0", "status");
    Bad("81,me=1,enemy=3,status=3601", "status");
    Bad("81,me=1,enemy=3,bot=2", "bot");
    Bad("81,me=1,enemy=3,berserk=x", "berserk");
    // seats
    Bad("81,me=0,enemy=3", "owner 1..7");
    Bad("81,me=8,enemy=3", "owner 1..7");
    Bad("81,me=1,enemy=3,9", "owner '9'");
    Bad("81,me=1", "enemy=<owner> missing");
    Bad("81,ally=6,enemy=3", "me=<owner> missing");
    Bad("81,me=1,ally=1,enemy=3", "two seats");
    Bad("81,me=1,ally=6,enemy=6", "two seats");
    Bad("81,me=1,enemy=3,3", "two seats");
    Bad("81,me=1,me=3,enemy=4", "given twice");
    Bad("81,me=1,enemy=3,enemy=4", "given twice");
    Bad("81,3,me=1,enemy=4", "not key=value");
    Bad("81,me=1,enemy=3,colour=red", "unknown option");
    Bad("81,me=1,enemy=3,,", "owner");
    Bad("81,me=1,enemy=3,killally=10", "need an ally");
    Bad("81,me=1,enemy=3,failstation=6", "not a seat");
    Bad("81,me=1,enemy=3,failstation=0", "failstation");

    // the map as scanned
    SkirmishConfig::Parse("82,me=1,ally=6,enemy=3,4", &c, &why);
    const uint32_t four = (1u << 1) | (1u << 3) | (1u << 4) | (1u << 6);
    Check(SkirmishConfig::CheckMap(c, true, four, &why), "four-station multiplayer map");
    Check(!SkirmishConfig::CheckMap(c, false, four, &why) && why.find("not a multiplayer map") != std::string::npos,
          "campaign map refused");
    Check(!SkirmishConfig::CheckMap(c, true, four & ~(1u << 4), &why) && why.find("owner 4") != std::string::npos,
          "missing enemy station refused");
    SkirmishConfig::Parse("82,me=2,ally=6,enemy=3,4", &c, &why);
    Check(!SkirmishConfig::CheckMap(c, true, four, &why) && why.find("owner 2") != std::string::npos,
          "missing player station refused");
    SkirmishConfig::Parse("82,me=1,ally=5,enemy=3", &c, &why);
    Check(!SkirmishConfig::CheckMap(c, true, four, &why) && why.find("owner 5") != std::string::npos,
          "missing ally station refused");

    printf("%s: %d checks, %d failed\n", g_failed ? "FAIL" : "PASS", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
