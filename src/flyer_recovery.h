#ifndef FLYER_RECOVERY_H_INCLUDED
#define FLYER_RECOVERY_H_INCLUDED

// The switch for the recovery of stuck computer-flown aircraft (NC_STACK_ypabact::FlyerUnstick).
//
//  - Saved in the player's profile (user.txt) as "flyer_recovery = on|off"; a profile without the line (every
//    profile before 0.9.3, and every new one) means off: classic flight is the default. Older versions skip the line.
//  - On:  desktop single player only. Network games never get it (each machine flies its own units and the
//         cross-owner contacts are not verified yet: enable here once they are), and VR builds (Quest and desktop
//         VR) never get it: there it is compiled to off whatever the profile says.
//  - Off: the 1998 flight. Nothing of the recovery runs or keeps state, not even the stuck test.
// Options: Game page, "Help stuck aircraft" (options_pages.h).

#include <string>

namespace FlyerRecovery
{

void SetChoice(bool on);
bool Choice();                         // the player's switch (default off)
const char *Key(bool on);              // "on" / "off"
bool FromKey(const std::string &key);  // "on", "yes", "1", "true" -> on; anything else -> off

// Whether the recovery may act: the switch, single player, not a VR build. Pure, so the unit test can drive it.
inline bool Allowed(bool choice, bool netGame, bool vrBuild)
{
    return choice && !netGame && !vrBuild;
}

#if defined(UA_VR_ENABLED) || defined(__ANDROID__)
constexpr bool VRBuild = true;
#else
constexpr bool VRBuild = false;
#endif

inline bool Active(bool netGame)
{
    return Allowed(Choice(), netGame, VRBuild);
}

}

#endif
