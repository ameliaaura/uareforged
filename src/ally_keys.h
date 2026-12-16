#ifndef ALLY_KEYS_H_INCLUDED
#define ALLY_KEYS_H_INCLUDED

// The allied station's keys (src/teammate_link.h) as four actions of the Input Settings key list:
// ALLY: HELP ME, ALLY: ATTACK WITH ME, ALLY: HOLD and ALLY: TALK (the chat line). They are rows 48..51
// (input.hotkey[48] .. input.hotkey[51] in a profile), after Send Feedback (47), but never in the engine's hotkey table.
//
// Defaults: 6, 7, 8 and T. Every one is free in the 1998 key table (input.def), in the modern (WASD) layout, in the
// engine's built-in table and among the keys the game reads directly (F9, F10, the cheat keys on the number pad).
// As for Send Feedback (src/report_key.h): a profile that names a slot keeps exactly that (a key, or "nop" =
// unbound); a profile that does not name it (every profile written before these actions existed) gets the default
// only if no other action of that profile uses that key, otherwise the action stays unbound and the player can give
// it a key in Input Settings. Decided again at every profile load.
//
// A profile written with these lines still loads in 0.8.8 and older: their reader skips a hotkey number it does
// not know (a warning in the log, never an error), and their writer leaves the lines out.
//
// No game headers: tests/ally_keys_test.cpp builds this on its own.

#include <stdint.h>
#include <string>
#include <vector>

namespace AllyKeys
{
enum Action
{
    HELP = 0,
    ATTACK = 1,
    HOLD = 2,
    TALK = 3,
    COUNT = 4,
};

// Their numbers in a profile (input.hotkey[48..51]). They are not in the engine's hotkey table (0..47): the game's
// hotkeys and the controller's are decided without them, and only the ally reads these rows (src/teammate_link.cpp).
const int kFirstHotkeyId = 48;   // HELP; ATTACK 49, HOLD 50, TALK 51

inline int HotkeyId(int action)
{
    return kFirstHotkeyId + action;
}

// the action of a hotkey id, -1 = not one of these
inline int ActionOf(int hotkeyId)
{
    return (hotkeyId >= kFirstHotkeyId && hotkeyId < kFirstHotkeyId + COUNT) ? hotkeyId - kFirstHotkeyId : -1;
}

// the default keys by the engine's key names (input.def's)
inline const char *DefaultKeyName(int action)
{
    static const char *const names[COUNT] = {"6", "7", "8", "t"};
    return (action >= 0 && action < COUNT) ? names[action] : "";
}

// One slot at a profile's load. named: the profile names the slot; namedKey: its key (0 = nop). otherKeys: every
// key the profile's other actions use (sliders' both keys, the other ally slots as decided so far). Returns the key
// to bind (0 = none).
inline int16_t Choose(bool named, int16_t namedKey, const std::vector<int16_t> &otherKeys, int16_t defaultKey)
{
    if ( named )
        return namedKey > 0 ? namedKey : 0;
    for (int16_t k : otherKeys)
        if ( k == defaultKey )
            return 0;
    return defaultKey;
}

// The modifier keys held (Shift, Ctrl, Alt, system key: the caller's bits) let an ally key through only when they are
// the bound key's own: a modifier bound to an ally action works pressed alone, any other key with a modifier held is
// not the ally's (as Shift / Ctrl / Alt + a key are often the system's or another program's).
inline bool ModifiersAllow(unsigned held, unsigned ownBits)
{
    return (held & ~ownBits) == 0;
}

// "a, b, c": the parts joined with the locale's separator (empty parts left out)
inline std::string Join(const std::vector<std::string> &parts, const std::string &sep)
{
    std::string out;
    for (const std::string &p : parts)
    {
        if ( p.empty() )
            continue;
        if ( !out.empty() )
            out += sep;
        out += p;
    }
    return out;
}

// the first "%s" of a locale text replaced by `v` (a text without one stays as it is)
inline std::string Fill(std::string text, const std::string &v)
{
    const size_t at = text.find("%s");
    if ( at != std::string::npos )
        text.replace(at, 2, v);
    return text;
}
}

#endif
