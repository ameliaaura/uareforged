#ifndef FOLDER_PICK_H_INCLUDED
#define FOLDER_PICK_H_INCLUDED

#include <string>

// A folder chosen by the player for "Import saves": the system's own folder window, or a folder dropped
// on the game window. Mac: NSOpenPanel (folder_pick_apple.mm); Windows: the system folder dialog;
// Linux: zenity or kdialog when the desktop has one. Not on the Quest.
namespace FolderPick
{
// Open the folder window with this title. False when this system has none (Linux without zenity /
// kdialog, the Quest) or one is open already. The answer comes through Poll.
bool Start(const std::string &title);
// true once the window is closed: *path is the folder, or "" when the player cancelled
bool Poll(std::string *path);
bool Busy();
// is there a folder window on this system at all (else the page offers typing / dropping only)
bool Available();

// SDL_DROPFILE: the last thing dropped on the window (a folder, or a file whose folder is meant)
void NoteDropped(const std::string &path);
bool TakeDropped(std::string *path);

// test runs: UA_IMPORT_PICK_TEST=<folder> answers the folder window with that folder, "cancel" cancels it
// (no window shown)
}

#endif
