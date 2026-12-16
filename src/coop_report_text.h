#ifndef UA_COOP_REPORT_TEXT_H
#define UA_COOP_REPORT_TEXT_H

// The shared debriefing's texts: ids 801-810 of the port's ADV table (src/locale/strid.h ADV_COOP_*), in all five
// languages in src/locale/default.cpp and lang_de/fr/ru/ja.cpp; and the fitting of players' names to a column.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace CoopText
{
enum : uint32_t
{
    TEAM_KILLS = 801,        // "Team kills" (the station's own forces)
    OTHER_PLAYERS = 802,     // "Other players"
    PLAYER_HOST = 803,       // "Host" (the host's player when the roster gave no name)
    PLAYER_N = 804,          // "Player %d" (a guest when the roster gave no name)
    REPLAY_WAIT = 805,       // "Receiving the replay"
    REPLAY_NONE = 806,       // "Replay unavailable"
    REPLAY_PARTIAL = 807,    // "Replay details are incomplete"
    PLAYERS_HEADING = 808,   // "Co-op players" (the rows' own heading, apart from the 1998 "Kills/Player" column)
    COLUMN_KILLS = 809,      // "Kills"
    COLUMN_LOSSES = 810      // "Losses"
};

// the text for the running game (Locale::Text::Advanced: the player's .lng first, then the built-in translation)
std::string Advanced(uint32_t id);

// Names for a column of maxWidth pixels as `width` measures them (the drawn font): a name that does not fit is cut on
// a character boundary and ends with `ellipsis`; names that would then look the same (or are the same) get a short
// disambiguator, " #n" in their order, kept visible (the name is cut further for it).
std::vector<std::string> FitNames(const std::vector<std::string> &names, int maxWidth,
                                  const std::function<int(const std::string &)> &width, const std::string &ellipsis);
}

#endif
