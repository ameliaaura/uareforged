#ifndef SKIRMISH_SETUP_H_INCLUDED
#define SKIRMISH_SETUP_H_INCLUDED

// The SKIRMISH page's choices (src/skirmish_page.h) as data: which multiplayer maps can be played, the player's
// faction, a role for every other station on the map (enemy, computer ally, not playing), and how a choice becomes
// the skirmish's Config. A choice is written as the test switch's text (UA_SKIRMISH, skirmish_config.h) and read
// back with the switch's own Parse and CheckMap, so the page can never start a roster the switch would refuse; the
// page adds its own rules on top (at least one enemy, at most kMaxAllies computer allies).
// No game or SDL headers (tests/skirmish_setup_test.cpp).
#include <cstdint>
#include <string>
#include <vector>

#include "skirmish_config.h"

namespace SkirmishSetup
{

// computer allies the page offers today; the Config, the alliance rule and the end rule take more
enum { kMaxAllies = 1 };

enum Role
{
    ROLE_ENEMY = 0,
    ROLE_ALLY,
    ROLE_OFF,       // this station is not in the game
    ROLE_COUNT
};

// one station of a map, as the level file places it (sector units, x and z)
struct Station
{
    int owner = 0;
    float x = 0.f, z = 0.f;
};

// a map as the game scanned it
struct MapInfo
{
    int id = 0;
    bool network = false;             // a multiplayer map
    int width = 0, height = 0;        // in sectors
    std::vector<Station> stations;    // as the level file lists them
};

uint32_t OwnerBits(const MapInfo &m);
std::vector<int> Owners(const MapInfo &m);        // the station owners, ascending, each once
// a multiplayer map with at least two station owners (the player and one enemy)
bool Playable(const MapInfo &m);

struct Choice
{
    int map = 0;
    int me = 0;
    int role[8] = {};   // per owner; the player's own entry is unused
};

// The map's default: the player is the Resistance (owner 1) when the map has it, else its first station; on a map
// with three or more stations the station nearest to the player's is the computer ally; every other one an enemy.
Choice Default(const MapInfo &m);

// The player takes `owner`'s station: the station given up takes the role `owner` had.
void SetMe(Choice *c, const MapInfo &m, int owner);
// The next / previous faction for the player (wraps).
int StepMe(const Choice &c, const MapInfo &m, int dir);
// The next / previous role for `owner` (wraps; skips ALLY while kMaxAllies allies are already chosen).
int StepRole(const Choice &c, int owner, int dir);

enum Problem
{
    OK = 0,
    NO_ENEMY,        // every other station is an ally or not playing
    TOO_MANY_ALLIES, // more than kMaxAllies computer allies
    INVALID          // refused by the switch's own checks (see why)
};

// The switch text for a choice, e.g. "81,me=1,ally=6,enemy=3,4" (no ally= when there is none).
std::string Text(const Choice &c, const MapInfo &m);
// Check a choice and make its Config: the page's rules, then Text -> SkirmishConfig::Parse -> CheckMap.
Problem Build(const Choice &c, const MapInfo &m, SkirmishConfig::Config *out, std::string *why);

}

#endif
