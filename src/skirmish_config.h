#ifndef SKIRMISH_CONFIG_H_INCLUDED
#define SKIRMISH_CONFIG_H_INCLUDED

// TEST ONLY: the UA_SKIRMISH value (skirmish.h), parsed and checked without the game, so a unit test can
// cover every refusal. Nothing here touches the world.
#include <cstdint>
#include <string>
#include <vector>

namespace SkirmishConfig
{
struct Config
{
    int map = 0;
    int me = 0;
    std::vector<int> allies, enemies;
    bool bot = false;
    int statusSecs = 60;                    // 1 .. 3600
    int killEnemiesAt = -1, killMeAt = -1;  // game seconds 0 .. 86400, -1 = off
    int berserkAt = -1;                     // test aids, same range
    int allyMoveAt = -1, allyOrderAt = -1, killAllyAt = -1;
    int failStation = 0;                    // test aid: this seat's station cannot be created (0 = off)
};

enum { MAX_SECS = 86400, MAX_STATUS = 3600 };

// "<map>,me=<o>,ally=<o>[,<o>],enemy=<o>[,<o>...][,key=value...]": every number a whole decimal token in its
// range, every key known and given once, owners 1..7, every seat different. false + why on any problem.
bool Parse(const char *text, Config *out, std::string *why);

// the map as the game scanned it: a multiplayer map (networkMap) whose stations (bit per owner) include every
// seat. false + why otherwise.
bool CheckMap(const Config &c, bool networkMap, uint32_t stationOwnerBits, std::string *why);
}

#endif
