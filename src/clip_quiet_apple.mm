#include "clip_quiet.h"
#include "join_offer.h"

#import <AppKit/AppKit.h>

// macOS 15.4 and later: NSPasteboard accessBehavior says, without reading anything, whether a read the player did not
// start would ask them first. Only "Always allow" (or a system without the setting) reads quietly.
namespace ClipQuiet
{

static long Behavior(bool *known)
{
    *known = false;
    if ( @available(macOS 15.4, *) )
    {
        *known = true;
        return (long)[NSPasteboard generalPasteboard].accessBehavior;
    }
    return 0;
}

bool Allowed()
{
    bool known = false;
    const long b = Behavior(&known);
    return JoinOffer::MacQuietRead(known, b);
}

const char *Why()
{
    bool known = false;
    const long b = Behavior(&known);
    if ( !known )
        return "this macOS reads the clipboard without asking";
    switch ( b )
    {
    case 2: return "macOS: the player allows clipboard reads (Always allow)";
    case 3: return "macOS: the player denied clipboard reads";
    default: return "macOS would ask the player first";
    }
}

}
