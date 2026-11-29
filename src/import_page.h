#ifndef IMPORT_PAGE_H_INCLUDED
#define IMPORT_PAGE_H_INCLUDED

#include <string>

class UserData;
class NC_STACK_ypaworld;

// "IMPORT SAVES" on the Save/Load page: the player picks an old Urban Assault folder (folder window,
// typed or pasted path, or a folder dropped on the window), sees the profiles found there and copies the
// marked ones in (save_import.h does the finding, checking and copying). The page reuses the Save/Load
// page's own widgets: its captions, the name field (the folder), the list (the profiles found) and the
// OK / CANCEL / HELP row; the four profile buttons are switched off while it is open.
// Desktop only: not on the Quest, not in a desktop VR session.
namespace ImportPage
{
static const int kButtonId = 1112;      // the IMPORT SAVES button (CHOOSE FOLDER while the page is open)
static const int kButtonCode = 1169;

bool Offered();                         // the button exists in this session
bool IsOpen();
// the page; withPicker: the folder window opens at once too (IMPORT SAVES clicked; cancel it to type a folder)
void Open(UserData *u, bool withPicker = false);
void Close(UserData *u);
// every shell frame on the Save/Load page while the page is open, after the page's own update
// (overrides the buttons and captions it set); `code` is the page's widget code of this frame (0: none)
void Process(UserData *u, int code);
// the list while the page is open (the profiles found); false = not open, draw the usual list
bool DrawList(NC_STACK_ypaworld *yw, UserData *u);

// test runs (UA_PROFILE_SEQ import:<folder>): find under <folder> and import every importable profile,
// with the page's own functions; logs each result
void DevImport(UserData *u, const std::string &folder);
// test runs (UA_PROFILE_SEQ importpage:<folder>): the page open, looking in <folder> (as typed + Enter)
void DevShow(UserData *u, const std::string &folder);
}

#endif
