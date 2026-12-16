// The switch for the recovery of stuck computer-flown aircraft (flyer_recovery.h).
#include "flyer_recovery.h"

namespace FlyerRecovery
{

static bool s_on = false; // classic flight unless the player switches it on

void SetChoice(bool on)
{
    s_on = on;
}

bool Choice()
{
    return s_on;
}

const char *Key(bool on)
{
    return on ? "on" : "off";
}

bool FromKey(const std::string &key)
{
    std::string k;
    for ( char c : key )
    {
        if ( c == ' ' || c == '\t' || c == '\r' || c == '\n' )
            continue;
        k += (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    return k == "on" || k == "yes" || k == "1" || k == "true";
}

}
