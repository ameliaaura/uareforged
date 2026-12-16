#ifndef UA_CLIP_QUIET_H
#define UA_CLIP_QUIET_H

// Whether the game may read the system clipboard on its own (the join page's invite offer, src/join_offer.h) without
// the system showing the player anything. What SDL's clipboard read does on each system:
//   Windows    OpenClipboard / GetClipboardData: no prompt, no notice.
//   Linux      X11: asks the clipboard's owner for the text and waits for it (up to about a second); Wayland: reads the
//              offer the compositor gave the focused window. No prompt, no notice.
//   macOS      NSPasteboard: from macOS 15.4 a read the player did not start (no Cmd+V) shows "UA Reforged would like
//              to paste from ..." unless the player set the game to "Always allow" (clip_quiet_apple.mm checks
//              NSPasteboard accessBehavior without reading anything).
//   Android    the Quest: Android 12 and later show "UA Reforged pasted from your clipboard": never read on our own.
// A player's own paste (Ctrl+V / Cmd+V) is not affected: it is the player's action.
namespace ClipQuiet
{

bool Allowed();        // reading now shows the player nothing
const char *Why();     // what decided it, for the log (never the clipboard's text)

}

#endif
