#ifndef MONITOR_CHOICE_H_INCLUDED
#define MONITOR_CHOICE_H_INCLUDED

// The screen the game opens on: the MONITOR row of Options > Display and compatibility, shown only
// while more than one display is connected. Header only, no game or SDL headers, so
// tests/monitor_choice_test.cpp can check every rule.
//
// Without a choice the window opens where it always did: the first display (or the display the native
// resolution was chosen on). The row lists the displays by number and name ("2: Screen B"); a choice
// is stored in the settings folder's display.txt as the display's number and its name ("monitor = 1",
// "monitor_name = Screen B") and applies from the next start (Options offers the restart, as for
// HIGH-DPI). At start the stored number is used while that display still carries the stored name;
// displays renumbered since (one unplugged) are found again by name; a display no longer connected
// means the game opens as it does without a choice, and the choice is kept for when it comes back. The
// window / full screen choice stays the Options page's own Windowed Mode box; full screen fills the chosen
// display's desktop.
//
// The native resolution's record ("nativepixels = WxH@D" with "nativepixels_name") is resolved by the same
// rule (Resolve), so both always mean the same display. A native choice made on another display than the
// MONITOR choice is dormant at that start (no effect) and kept, not cleared (NativeDormant).
//
// Limit: two displays that report the same name cannot be told apart once their numbers change; the stored
// number wins while that number still carries the name, else the first display with the name is taken.
// Windows, before SDL starts (the DPI setting has to be made first): names are not known yet, so MONITOR and
// the native record are both resolved by number only there (ResolveNumberOnly), the same for both.
//
// Desktop flat builds only: the VR runtime owns the window in VR builds.

#include <string>
#include <vector>
#include <cstdlib>

#if !defined(__ANDROID__) && !defined(UA_VR_ENABLED)
#define UA_MONITOR_ROW 1
#else
#define UA_MONITOR_ROW 0
#endif

namespace MonitorChoice
{
enum { NONE = -1 };

// display.txt "monitor": a display number 0..63; anything else (absent, empty, garbage) = NONE
inline int ParseStored(const std::string &s)
{
    if ( s.empty() || s.size() > 2 )
        return NONE;
    for (char c : s)
        if ( c < '0' || c > '9' )
            return NONE;
    return std::atoi(s.c_str());
}

// the row is shown with more than one display
inline bool RowShown(int count)
{
    return count > 1;
}

// A name that is only the display's own number ("0", "1"): what SDL 2 names a Mac's displays when it finds no
// name (always on Apple silicon), so what earlier versions stored there. It names no display: the stored number
// alone counts, as with no name.
inline bool NumberOnlyName(int stored, const std::string &storedName)
{
    return stored >= 0 && !storedName.empty() && storedName == std::to_string(stored);
}

// the display to open on (NONE = where the game always opened): the stored number while it exists and
// still carries the stored name (or no name was stored, or only the number as its name), else the display of
// that name, else NONE
inline int Resolve(int stored, const std::string &storedNameIn, const std::vector<std::string> &names)
{
    if ( stored < 0 )
        return NONE;
    const std::string storedName = NumberOnlyName(stored, storedNameIn) ? std::string() : storedNameIn;
    if ( stored < (int)names.size() && (storedName.empty() || names[stored] == storedName) )
        return stored;
    if ( !storedName.empty() )
        for (size_t i = 0; i < names.size(); i++)
            if ( names[i] == storedName )
                return (int)i;
    return NONE;
}

// the same rule without names (Windows, before SDL starts): the stored number while that many displays exist
inline int ResolveNumberOnly(int stored, int count)
{
    return Resolve(stored, std::string(), std::vector<std::string>(count > 0 ? count : 0));
}

// a native choice for display nativeResolved, MONITOR resolved to monitorResolved: dormant (no effect at this start,
// kept for when the game opens on that display again) when the two are different connected displays
inline bool NativeDormant(int nativeResolved, int monitorResolved)
{
    return monitorResolved >= 0 && nativeResolved >= 0 && nativeResolved != monitorResolved;
}

// Options OK: the display the row showed (its number in the list shown and its name), found in a fresh list of
// the connected displays (the same rule as at start). NONE: it is gone (unplugged while the page was open): store
// nothing, show the fresh list.
inline int OkTarget(int row, const std::vector<std::string> &shown, const std::vector<std::string> &fresh)
{
    if ( row < 0 || row >= (int)shown.size() )
        return NONE;
    return Resolve(row, shown[row], fresh);
}

// the row's value when Options opens: a stored choice that is waiting for the next start (another display than the
// window's) is shown, so the player sees it and can change it back; else the display the window is on
inline int RowAtOpen(int pending, int windowDisplay, int count)
{
    if ( pending >= 0 && pending < count )
        return pending;
    return windowDisplay >= 0 && windowDisplay < count ? windowDisplay : 0;
}

// one click on the row: the next display, round
inline int Next(int current, int count)
{
    if ( count <= 0 )
        return 0;
    return current < 0 || current + 1 >= count ? 0 : current + 1;
}

// the row's value: "2: Screen B" (numbered from 1, as the system's display settings do); a display
// without a name shows its number alone
inline std::string Caption(int index, const std::string &name)
{
    std::string c = std::to_string(index + 1);
    if ( !name.empty() )
        c += ": " + name;
    return c;
}

// OK: the row was changed from what it showed (the display the window is on): store the new one
inline bool OkStores(int shown, int row)
{
    return shown >= 0 && row >= 0 && row != shown;
}

// a restart is due: a choice that resolves to another display than the one the window is on
inline bool RestartDue(int resolved, int windowDisplay)
{
    return resolved >= 0 && resolved != windowDisplay;
}
}

#endif
