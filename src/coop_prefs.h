#ifndef UA_COOP_PREFS_H
#define UA_COOP_PREFS_H

// The player's own co-op choices: the display ones (Options > Game) change only what this screen shows and are never
// sent; the host's remembered difficulty choices only preset the next hosted lobby. Kept with the profile (user.txt;
// versions that do not know a line skip it).
//
// Header only, no engine headers (the standalone tests include it).

#include <string>

namespace CoopPrefs
{
enum SeatColours
{
    COLOURS_STANDARD = 0,
    COLOURS_SAFE = 1,   // apart for every kind of colour blindness, with seat numbers (src/coop_tactical.h)
};

struct Values
{
    bool awards = true;      // the debriefing's co-op awards (src/coop_awards.h)
    bool hideCodes = false;  // invite codes, reply codes and addresses on the co-op page as dots (src/code_mask.h)
    int seatColours = COLOURS_STANDARD;   // the players' colours (src/coop_tactical.h SeatColour)
    bool pings = true;       // the other players' pings in a mission (src/coop_ping.h; one's own always show)
    // the host's last lobby choices, taken again when it hosts next (src/coop_difficulty_game.h SessionReset); they
    // travel in the campaign manifest as before, nothing else is sent for them
    int hostLevel = 1;                    // CoopDifficulty::NORMAL
    bool hostScaling = true;
};

inline Values &Current()
{
    static Values v;
    return v;
}

inline const char *OnOff(bool on)
{
    return on ? "on" : "off";
}

inline const char *ColoursKey(int c)
{
    return c == COLOURS_SAFE ? "colour_blind_safe" : "standard";
}

// a profile value as one token: spaces dropped, lower case ("On " -> "on")
inline std::string Token(const std::string &key)
{
    std::string k;
    for ( char c : key )
    {
        if ( c == ' ' || c == '\t' || c == '\r' || c == '\n' )
            continue;
        k += (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    return k;
}

// the readers below take whole words only; anything else (a typo, a word from a later version) gives the field's
// declared default, so a damaged line never turns a choice the player did not make on or off

// "colour_blind_safe" (what is written) or "color_blind_safe" -> safe; "standard" -> standard
inline int FromColoursKey(const std::string &key, int def = Values().seatColours)
{
    const std::string k = Token(key);
    if ( k == "colour_blind_safe" || k == "color_blind_safe" )
        return COLOURS_SAFE;
    if ( k == "standard" )
        return COLOURS_STANDARD;
    return def;
}

inline const char *LevelKey(int level)
{
    return level == 0 ? "easy" : level == 2 ? "hard" : "normal";
}

// "easy", "normal", "hard"
inline int FromLevelKey(const std::string &key, int def = Values().hostLevel)
{
    const std::string k = Token(key);
    return k == "easy" ? 0 : k == "normal" ? 1 : k == "hard" ? 2 : def;
}

// "on", "yes", "1", "true" -> true; "off", "no", "0", "false" -> false (any case, spaces ignored); else the default
inline bool FromOnOff(const std::string &key, bool def)
{
    const std::string k = Token(key);
    if ( k == "on" || k == "yes" || k == "1" || k == "true" )
        return true;
    if ( k == "off" || k == "no" || k == "0" || k == "false" )
        return false;
    return def;
}
}

#endif
