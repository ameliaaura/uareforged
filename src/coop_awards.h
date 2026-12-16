#ifndef UA_COOP_AWARDS_H
#define UA_COOP_AWARDS_H

// End-of-mission co-op awards: up to four short titles under the debriefing's co-op table ("Top gun: <name>, most
// kills (23)"). Chosen from the shared mission report alone (src/coop_report.h), so every machine that shows the same
// report shows the same titles; nothing is sent for them. Only the rows (kills, losses, the kinds of victim, left) are
// read: an END summary carries those as the full report does, while the per-kill credits come only with the full one.
//
// Rules, in this order (a title that does not apply is skipped, the next one may take its place):
//   TOP_GUN          most kills (at least 1); NECK_AND_NECK instead when the top two have the same count (at least 2)
//   CLEAN_MISSION    the whole crew: nobody lost a vehicle and the players destroyed something (no name)
//   STATION_BREAKER  destroyed an enemy Host Station (the most of them)
//   IRON_HULL        at least one kill and no vehicle lost (the most kills of those)
//   SHARPSHOOTER     at least two kills for every vehicle lost, at least one lost (the best ratio, compared exactly;
//                    the figure shown is the ratio rounded down)
//   WINGMAN          the second most kills (at least 1)
//   ALL_ROUNDER      at least three kinds of enemy destroyed (the most kinds)
//   SCRAP_COLLECTOR  the most vehicles lost (at least 3), only for a player who also scored: a gentle joke, never a
//                    title that singles out a new player who had a hard time
// One title per player at most, no title twice, at most min(4, players) titles; none when no player destroyed or lost
// anything. Ties go to the lower seat, then the lower participant number. A player who left during the mission keeps
// what they did and can be named. The "other players" row (past 24 participants) is never named.
//
// No engine headers: tests/coop_awards_test.cpp checks it on its own.

#include <cstdint>
#include <string>
#include <vector>

#include "coop_report.h"

namespace CoopAwards
{
enum Title : uint8_t
{
    T_TOP_GUN = 0,
    T_NECK_AND_NECK,
    T_CLEAN_MISSION,
    T_STATION_BREAKER,
    T_IRON_HULL,
    T_SHARPSHOOTER,
    T_WINGMAN,
    T_ALL_ROUNDER,
    T_SCRAP_COLLECTOR,
    T_COUNT
};

static const int kMaxAwards = 4;
static const uint16_t kStationType = 0x8000;   // the bit that marks a Host Station in the report's victim type
                                               // (0x8000 | its vehicle id); 0xFFFF is the catch-all, not a station

// a victim type that is a Host Station
inline bool IsStationType(uint16_t type)
{
    return type != CoopReport::kOtherTypes && (type & kStationType) != 0;
}

struct Award
{
    uint8_t title = T_COUNT;
    int row[2] = {-1, -1};   // the report's rows named (NECK_AND_NECK: two; CLEAN_MISSION: none)
    uint32_t value = 0;      // the figure the title shows (kills, kinds, ratio, losses); 0 when it shows none
};

// the awards of a report, in the order they are shown
std::vector<Award> Choose(const CoopReport::Report &r);

// "top_gun", ... (logs, tests)
const char *TitleKey(int title);

// The debriefing's panel ends under the table: when the awards' rows do not all fit in the rows left (`room`, the
// "Awards" heading not counted), they are shown in turns. lines[i]: the rows award i takes (wrapped). Pages hold whole
// awards in order, as many as fit; an award taller than the room is a page of its own, drawn cut to the room. Page p
// shows from p * kPageMs in a cycle of all pages, so every award is seen. room <= 0: nothing fits (pages = 0).
static const uint32_t kPageMs = 4000;

struct Page
{
    int first = 0, end = 0;   // the awards shown: [first, end)
    int page = 0, pages = 0;  // this page and how many there are (1: everything fits, no turns)
};

Page PageAt(const std::vector<int> &lines, int room, uint32_t nowMs);

// one line per award for the log, the same on every machine for the same report:
// "<key> seat <s> participant <p> [seat <s> participant <p>] value <v>"
std::string LogText(const Award &a, const CoopReport::Report &r);
}

#endif
