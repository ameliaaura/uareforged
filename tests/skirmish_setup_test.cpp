// The SKIRMISH page's choices (src/skirmish_setup.h): defaults, stepping, the choice -> Config mapping and every
// refusal, checked against the test switch's own parser. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/skirmish_setup_test.cpp src/skirmish_setup.cpp src/skirmish_config.cpp -o skirmish_setup_test
#include "skirmish_setup.h"

#include <cstdio>
#include <string>

namespace SS = SkirmishSetup;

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

static SS::MapInfo Map(int id, bool network, std::initializer_list<SS::Station> st)
{
    SS::MapInfo m;
    m.id = id;
    m.network = network;
    m.width = 16;
    m.height = 16;
    m.stations = st;
    return m;
}

static std::string Str(const std::vector<int> &v)
{
    std::string s;
    for ( int o : v )
        s += (s.empty() ? "" : ",") + std::to_string(o);
    return s;
}

static void Owners()
{
    const SS::MapInfo four = Map(81, true, {{1, 0, 0}, {6, 1, 0}, {3, 9, 9}, {4, 0, 9}});
    Check(SS::OwnerBits(four) == ((1u << 1) | (1u << 3) | (1u << 4) | (1u << 6)), "owner bits of a four-station map");
    Check(Str(SS::Owners(four)) == "1,3,4,6", "owners ascending: " + Str(SS::Owners(four)));
    Check(SS::Playable(four), "four-station multiplayer map is playable");
    Check(!SS::Playable(Map(12, false, {{1, 0, 0}, {3, 1, 1}})), "a campaign map is not offered");
    Check(!SS::Playable(Map(90, true, {{1, 0, 0}})), "one station: not playable");
    Check(!SS::Playable(Map(90, true, {{1, 0, 0}, {1, 5, 5}})), "two stations of one owner: not playable");
    Check(SS::Playable(Map(90, true, {{4, 0, 0}, {6, 5, 5}})), "two owners without the Resistance: playable");
    Check(SS::OwnerBits(Map(90, true, {{0, 0, 0}, {9, 1, 1}, {3, 2, 2}})) == (1u << 3), "owners outside 1..7 ignored");
}

static void Defaults()
{
    // the nearest station to the player's (owner 6 at distance 1) is the ally; the others enemies
    const SS::MapInfo four = Map(81, true, {{3, 9, 9}, {1, 0, 0}, {4, 0, 9}, {6, 1, 0}});
    SS::Choice c = SS::Default(four);
    Check(c.map == 81 && c.me == 1, "default player: the Resistance");
    Check(c.role[6] == SS::ROLE_ALLY && c.role[3] == SS::ROLE_ENEMY && c.role[4] == SS::ROLE_ENEMY, "nearest is the ally");
    Check(SS::Text(c, four) == "81,me=1,ally=6,enemy=3,4", "switch text: " + SS::Text(c, four));

    // without the Resistance: the first station's owner (ascending)
    const SS::MapInfo noRes = Map(84, true, {{6, 0, 0}, {4, 5, 0}, {3, 1, 0}});
    c = SS::Default(noRes);
    Check(c.me == 3 && c.role[6] == SS::ROLE_ALLY && c.role[4] == SS::ROLE_ENEMY, "no Resistance: owner 3 plays, 6 nearest");

    // two stations: no ally
    const SS::MapInfo two = Map(88, true, {{1, 0, 0}, {4, 1, 0}});
    c = SS::Default(two);
    Check(c.me == 1 && c.role[4] == SS::ROLE_ENEMY, "two stations: one enemy, no ally");
    Check(SS::Text(c, two) == "88,me=1,enemy=4", "two-station text: " + SS::Text(c, two));
    Check(SS::Build(c, two, nullptr, nullptr) == SS::OK, "two-station default builds");

    // every playable default builds
    for ( const SS::MapInfo *m : {&four, &noRes, &two} )
        Check(SS::Build(SS::Default(*m), *m, nullptr, nullptr) == SS::OK, "default of map " + std::to_string(m->id) + " builds");
}

static void Stepping()
{
    const SS::MapInfo four = Map(81, true, {{1, 0, 0}, {6, 1, 0}, {3, 9, 9}, {4, 0, 9}});
    SS::Choice c = SS::Default(four);

    // the player's faction walks the map's owners and wraps both ways
    Check(SS::StepMe(c, four, 1) == 3, "after 1 comes 3");
    Check(SS::StepMe(c, four, -1) == 6, "before 1 wraps to 6");
    // taking the ally's station: the old player's station becomes the ally
    SS::SetMe(&c, four, 6);
    Check(c.me == 6 && c.role[1] == SS::ROLE_ALLY && c.role[3] == SS::ROLE_ENEMY, "swap with the ally");
    Check(SS::Text(c, four) == "81,me=6,ally=1,enemy=3,4", "after the swap: " + SS::Text(c, four));
    SS::SetMe(&c, four, 3);
    Check(c.me == 3 && c.role[6] == SS::ROLE_ENEMY && c.role[1] == SS::ROLE_ALLY, "swap with an enemy");
    SS::SetMe(&c, four, 2);
    Check(c.me == 3, "a faction without a station on the map is ignored");

    // roles: enemy -> ally -> not playing -> enemy; ally is skipped while the one ally slot is taken
    c = SS::Default(four);                      // 6 is the ally
    Check(SS::StepRole(c, 3, 1) == SS::ROLE_OFF, "3: enemy -> not playing (ally slot taken)");
    Check(SS::StepRole(c, 3, -1) == SS::ROLE_OFF, "3: back from enemy -> not playing (ally slot taken)");
    Check(SS::StepRole(c, 6, 1) == SS::ROLE_OFF, "6: ally -> not playing");
    Check(SS::StepRole(c, 6, -1) == SS::ROLE_ENEMY, "6: ally back -> enemy");
    c.role[6] = SS::ROLE_ENEMY;
    Check(SS::StepRole(c, 3, 1) == SS::ROLE_ALLY, "3: enemy -> ally (slot free)");
    Check(SS::StepRole(c, 3, -1) == SS::ROLE_OFF, "3: enemy back -> not playing");
    c.role[3] = SS::ROLE_OFF;
    Check(SS::StepRole(c, 3, 1) == SS::ROLE_ENEMY, "3: not playing -> enemy");
    Check(SS::StepRole(c, 3, -1) == SS::ROLE_ALLY, "3: not playing back -> ally");
}

static void Building()
{
    const SS::MapInfo four = Map(81, true, {{1, 0, 0}, {6, 1, 0}, {3, 9, 9}, {4, 0, 9}});
    SS::Choice c = SS::Default(four);
    SkirmishConfig::Config cfg;
    std::string why;

    Check(SS::Build(c, four, &cfg, &why) == SS::OK, "default builds (" + why + ")");
    Check(cfg.map == 81 && cfg.me == 1 && Str(cfg.allies) == "6" && Str(cfg.enemies) == "3,4" && !cfg.bot &&
          cfg.killEnemiesAt < 0 && cfg.killMeAt < 0 && cfg.failStation == 0, "the Config is the switch's for the same text");

    // the same text through the switch's parser gives the same Config
    SkirmishConfig::Config viaSwitch;
    Check(SkirmishConfig::Parse("81,me=1,ally=6,enemy=3,4", &viaSwitch, &why) && viaSwitch.map == cfg.map &&
          viaSwitch.me == cfg.me && viaSwitch.allies == cfg.allies && viaSwitch.enemies == cfg.enemies,
          "page and switch agree");

    // stations left out are not in the Config
    c.role[4] = SS::ROLE_OFF;
    Check(SS::Build(c, four, &cfg, &why) == SS::OK && Str(cfg.enemies) == "3", "a station not playing is left out");
    Check(SS::Text(c, four) == "81,me=1,ally=6,enemy=3", "text without 4: " + SS::Text(c, four));

    // no enemy: refused, out untouched
    cfg.map = 77;
    c.role[3] = SS::ROLE_OFF;
    Check(SS::Build(c, four, &cfg, &why) == SS::NO_ENEMY && cfg.map == 77, "no enemy refused");
    c.role[6] = SS::ROLE_OFF;
    Check(SS::Build(c, four, &cfg, &why) == SS::NO_ENEMY, "nobody else playing refused");

    // two allies: the page offers one today
    c = SS::Default(four);
    c.role[3] = SS::ROLE_ALLY;
    Check(SS::Build(c, four, &cfg, &why) == SS::TOO_MANY_ALLIES && cfg.map == 77, "two allies refused");

    // the switch's own checks apply: a campaign map, a map whose stations do not cover the seats, a bad owner
    c = SS::Default(four);
    SS::MapInfo camp = four;
    camp.network = false;
    Check(SS::Build(c, camp, &cfg, &why) == SS::INVALID && why.find("not a multiplayer map") != std::string::npos,
          "campaign map refused by CheckMap: " + why);
    SS::Choice other = c;
    other.map = 82;
    Check(SS::Build(other, four, &cfg, &why) == SS::INVALID, "a choice for another map refused");
    SS::Choice ghost = c;
    ghost.me = 2;                               // no station of owner 2 on this map
    Check(SS::Build(ghost, four, &cfg, &why) == SS::INVALID && why.find("owner 2") != std::string::npos,
          "player without a station refused: " + why);
    SS::Choice zero = c;
    zero.me = 0;
    Check(SS::Build(zero, four, &cfg, &why) == SS::INVALID, "no player faction refused (" + why + ")");
    SS::MapInfo big = four;
    big.id = 300;
    SS::Choice bigC = SS::Default(big);
    Check(SS::Build(bigC, big, &cfg, &why) == SS::INVALID && why.find("level id") != std::string::npos,
          "map id out of range refused: " + why);
    Check(cfg.map == 77, "every refusal leaves the Config untouched");
}

int main()
{
    Owners();
    Defaults();
    Stepping();
    Building();
    printf("%s: %d checks, %d failed\n", g_failed ? "FAIL" : "PASS", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
