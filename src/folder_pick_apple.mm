// "Import saves" folder window on the Mac (folder_pick.h): the system's open panel, folders only.
#import <AppKit/AppKit.h>
#include <string>

namespace FolderPick
{
bool AppleChooseFolder(const std::string &title, std::string *path)
{
    path->clear();
    @autoreleasepool
    {
        NSOpenPanel *panel = [NSOpenPanel openPanel];
        [panel setCanChooseDirectories:YES];
        [panel setCanChooseFiles:NO];
        [panel setAllowsMultipleSelection:NO];
        [panel setCanCreateDirectories:NO];
        [panel setResolvesAliases:YES];
        NSString *t = [NSString stringWithUTF8String:title.c_str()];
        if ( t )
        {
            [panel setMessage:t];
            [panel setTitle:t];
        }
        [panel setDirectoryURL:[NSURL fileURLWithPath:NSHomeDirectory() isDirectory:YES]];
        NSWindow *key = [NSApp keyWindow];
        [panel setLevel:(key ? [key level] + 1 : NSModalPanelWindowLevel)];
        if ( [panel runModal] == NSModalResponseOK )
        {
            NSURL *u = [[panel URLs] firstObject];
            if ( u && [u isFileURL] )
            {
                const char *p = [[u path] fileSystemRepresentation];
                if ( p )
                    *path = p;
            }
        }
        if ( key )
            [key makeKeyAndOrderFront:nil];
    }
    return !path->empty();
}
}
