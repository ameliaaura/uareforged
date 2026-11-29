// macOS: what the system says about a screen that SDL does not (system/display_native.cpp).
//  - its name: SDL 2 asks IOKit through CGDisplayIOServicePort, which has no answer on Apple silicon, so SDL
//    falls back to the display's number ("0", "1"); NSScreen's localizedName is the name the system shows
//    ("Built-in Retina Display", "LED MONITOR").
#import <AppKit/AppKit.h>
#include <CoreGraphics/CoreGraphics.h>
#include <string>

namespace System
{
// the NSScreen showing display `did` (nil when none)
static NSScreen *AppleScreen(CGDirectDisplayID did)
{
    for (NSScreen *s in [NSScreen screens])
    {
        NSNumber *n = [[s deviceDescription] objectForKey:@"NSScreenNumber"];
        if ( n && (CGDirectDisplayID)[n unsignedIntValue] == did )
            return s;
    }
    return nil;
}

bool AppleScreenName(unsigned int did, std::string *name)
{
    @autoreleasepool
    {
        NSScreen *s = AppleScreen((CGDirectDisplayID)did);
        if ( !s )
            return false;
        if ( @available(macOS 10.15, *) )
        {
            NSString *n = [s localizedName];
            const char *u = n ? [n UTF8String] : NULL;
            if ( u && *u )
            {
                *name = u;
                return true;
            }
        }
        return false;
    }
}
}
