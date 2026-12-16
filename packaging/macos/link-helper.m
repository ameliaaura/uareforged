/* UA Reforged - "UA Reforged Link.app" (Contents/Helpers), the Mac side of join links.
 *
 * The app itself starts through a shell script (Contents/MacOS/UA Reforged = launcher.sh), which cannot receive the
 * link: macOS hands a clicked link to an app as an Apple event, not as an argument. This small helper owns the
 * uareforged scheme instead. It takes the link, checks it (link_check.h), and starts UA Reforged with the two arguments
 * "-joinlink" and the link (never through a shell). The game checks the code again and asks before it joins.
 * Already running: the helper only brings UA Reforged to the front (a running game takes no new arguments, and macOS
 * would start a second copy of the launcher script); the join page's "Copy invite" covers that case. No window, no
 * Dock icon; it quits by itself.
 *
 * Build (build-mac.sh): clang -fobjc-arc -framework Cocoa link-helper.m -o "UA Reforged Link"
 */
#import <Cocoa/Cocoa.h>

#include "link_check.h"

#ifndef UA_LINK_SCHEME
#define UA_LINK_SCHEME "uareforged"
#endif

@interface LinkHelper : NSObject <NSApplicationDelegate>
@end

@implementation LinkHelper

- (void)applicationWillFinishLaunching:(NSNotification *)note
{
    [[NSAppleEventManager sharedAppleEventManager] setEventHandler:self
                                                       andSelector:@selector(gotURL:withReply:)
                                                     forEventClass:kInternetEventClass
                                                        andEventID:kAEGetURL];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    // opened by hand, without a link: nothing to do
    [NSApp performSelector:@selector(terminate:) withObject:nil afterDelay:10.0];
}

// the app this helper sits in: <UA Reforged.app>/Contents/Helpers/UA Reforged Link.app
- (NSURL *)gameApp
{
    NSURL *u = [[NSBundle mainBundle] bundleURL];
    for (int i = 0; i < 3; i++)
        u = [u URLByDeletingLastPathComponent];
    return u;
}

- (void)gotURL:(NSAppleEventDescriptor *)event withReply:(NSAppleEventDescriptor *)reply
{
    NSString *s = [[event paramDescriptorForKeyword:keyDirectObject] stringValue];
    const char *rest = NULL;
    if (!s || !ua_link_ok([s UTF8String], UA_LINK_SCHEME, &rest))
    {
        NSLog(@"UA Reforged Link: not a join link; ignored");
        [NSApp terminate:nil];
        return;
    }
    // the game always gets the link under its own scheme name
    NSString *link = [@"uareforged://join/" stringByAppendingString:[NSString stringWithUTF8String:rest]];
    NSURL *app = [self gameApp];
    NSString *gameId = [[NSBundle bundleWithURL:app] bundleIdentifier];
    NSArray<NSRunningApplication *> *running =
        gameId ? [NSRunningApplication runningApplicationsWithBundleIdentifier:gameId] : @[];
    if (running.count > 0)
    {
        NSLog(@"UA Reforged Link: UA Reforged is already running; brought to the front");
        [running.firstObject activateWithOptions:NSApplicationActivateAllWindows];
        [NSApp terminate:nil];
        return;
    }
    NSWorkspaceOpenConfiguration *cfg = [NSWorkspaceOpenConfiguration configuration];
    cfg.arguments = @[ @"-joinlink", link ];
    cfg.activates = YES;
    [[NSWorkspace sharedWorkspace] openApplicationAtURL:app
                                          configuration:cfg
                                      completionHandler:^(NSRunningApplication *ra, NSError *err) {
                                          if (err)
                                              NSLog(@"UA Reforged Link: could not start UA Reforged: %@", err.localizedDescription);
                                          dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
                                      }];
}

@end

int main(int argc, const char *argv[])
{
    @autoreleasepool
    {
        NSApplication *app = [NSApplication sharedApplication];
        LinkHelper *h = [LinkHelper new];
        app.delegate = h;
        [app run];
    }
    return 0;
}
