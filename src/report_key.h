#ifndef REPORT_KEY_H_INCLUDED
#define REPORT_KEY_H_INCLUDED

// The Send Feedback key (src/report_box.h) for one loaded profile (no engine, unit tested: tests/report_logic_test.cpp).
//
// A profile's input section that names input.hotkey[47] keeps exactly that (a key, or "nop" = unbound: an unbind
// stays). A profile that does not name it (every profile written by 1998 or by 0.8.5 and older) gets the default key
// only if no other action of that profile uses that key; otherwise Send Feedback stays unbound (the player's own
// binding always wins, and the menus then name no key). Decided again at every profile load (new_input resets it), so
// nothing carries over from the profile loaded before. Limit: 0.8.5 drops the hotkey[47] line when it saves a profile,
// so after a 0.8.5 save the key is decided by this default rule again (a custom key or an unbind made in 0.8.6 is lost).

#include <stdint.h>
#include <vector>

namespace ReportKey
{
// named: the profile's input section names the slot; namedKey: its key (0 = nop). otherKeys: every key the profile's
// other actions use (sliders' both keys included). Returns the key to bind (0 = none).
inline int16_t Choose(bool named, int16_t namedKey, const std::vector<int16_t> &otherKeys, int16_t defaultKey)
{
    if ( named )
        return namedKey > 0 ? namedKey : 0;
    for (int16_t k : otherKeys)
        if ( k == defaultKey )
            return 0;
    return defaultKey;
}
}

#endif
