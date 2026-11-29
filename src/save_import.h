#ifndef SAVE_IMPORT_H_INCLUDED
#define SAVE_IMPORT_H_INCLUDED

#include <cstdint>
#include <string>
#include <vector>

// Importing campaign profiles from an old Urban Assault folder (the 1998 game, the Metropolis Dawn
// package, repacks, OpenUA / UA_source, an older UA Reforged data folder). No game or SDL headers, so
// tests/save_import_test.cpp builds it on its own.
//
// - Find: the player picks a folder (the game folder, a SAVE folder or one profile folder); every
//   profile (a folder with a user.txt) under it is listed with its name, play time, missions won and
//   date. The source is only read.
// - Check: a profile whose user.txt the game could not read safely is refused with a reason; a damaged
//   mission save (.sgm .rst .fin) is left out of the copy, the rest of the profile comes in.
// - Import: each file is read once from the source, checked in memory, written to a private work folder inside
//   the save folder (SaveSafety::WriteSaveEx), read back and compared; the work folder is then moved into place
//   in one step under a free name ("NAME 2" when NAME is taken). What is published is exactly what was checked.
//   An existing profile is never touched.
// - Links (symbolic links, Windows junctions) under the picked folder are never followed or copied; the work
//   folder is checked to still be the one made before every write and before it is moved; cleanup removes only
//   work folders of processes that are gone, never through a link.
namespace SaveImport
{
// which campaign a save folder belongs to: SAVE (Urban Assault), Ghorsave / Taersave (the two
// Metropolis Dawn campaigns, each with its own save folder and missions)
enum Campaign { CAMPAIGN_BASE = 0, CAMPAIGN_GHOR = 1, CAMPAIGN_TAER = 2 };
Campaign CampaignOfSaveFolder(const std::string &folderName);   // by the folder's own name

enum Problem
{
    P_NONE = 0,
    P_NO_USER_FILE,     // no user.txt, or it cannot be read
    P_DAMAGED,          // user.txt is not a profile the game can read safely
    P_OTHER_CAMPAIGN,   // saved by the other campaign (start that campaign in the launcher, then import)
};

// what a user.txt says (and whether the game can read it safely)
struct UserSummary
{
    bool valid = false;
    std::string why;            // for the log when not valid
    uint32_t playTicks = 0;     // player 1's play time (game clock, 1000 per second)
    int won = 0;                // missions won (levels with status 3)
    bool progress = false;      // any statistic, play time or a won mission
};
UserSummary ReadUserText(const std::string &text);

// A mission save (.sgm), restart save (.rst) or won end state (.fin) as the game's loader reads it: only its
// sections, no included file, every section closed, maps and the history block complete with sizes and values in
// range, owners, waypoints, vehicle / weapon / building numbers in range, squads after their Host Station, a Host
// Station for the player, a level number 1..255. level = that number, -1 (with why) when the file is refused.
// The loader itself refuses anything else it cannot use (map sizes against the level, unreadable numbers).
struct MissionCheck
{
    int level = -1;
    std::string why;
};
MissionCheck CheckMission(const std::string &text);
// CheckMission(text).level
int SaveFileLevel(const std::string &text);

// the files of a profile folder an import copies: user.txt, the save files (.sgm .rst .fin .def, never
// a leftover "x.sgm.tmpXXXX"), sgisold.txt and the 0.8.6 side files resfit.txt and wintip.txt
bool IsProfileFile(const std::string &name);
bool IsMissionFile(const std::string &name);   // .sgm .rst .fin: checked with SaveFileLevel

struct Found
{
    std::string name;           // the profile's folder name in the source
    std::string dir;            // its folder on disk
    Campaign campaign = CAMPAIGN_BASE;
    Problem problem = P_NONE;
    UserSummary user;
    int64_t date = 0;           // newest file time in the profile (seconds since 1970)
    bool missionSave = false;   // has a loadable 0.sgm (a mission saved in the middle)
    std::vector<std::string> files;     // names to copy
    std::vector<std::string> leftOut;   // names left out (damaged save files, links, too big)
    std::string userFile;               // the profile file's own spelling (user.txt)
};

// Every profile under `picked`: the folder itself when it holds a user.txt; else its save folders
// (SAVE, Ghorsave, Taersave in any case, also under game/ as in a UA Reforged data folder); else its
// subfolders when they are profiles (a SAVE folder picked); else a short search a few levels down.
// `current` is the campaign the game runs now: profiles of another campaign are listed, refused.
// `extraRoots`: more folders to look in the same way (Windows: the VirtualStore copy of a game folder
// under Program Files, where the 1998 game's saves really are).
std::vector<Found> Find(const std::string &picked, Campaign current, const std::vector<std::string> &extraRoots = {});

// Windows only (pure string work, tested everywhere): the VirtualStore folder that holds what an old
// game wrote under Program Files ("C:\Program Files (x86)\UA" -> "<localAppData>\VirtualStore\Program
// Files (x86)\UA"), or "" for a folder outside Program Files.
std::string VirtualStoreFor(const std::string &path, const std::string &localAppData);

// A folder name the game accepts (no / \ : * ? " < > |, no control characters, not "." or "..",
// at most 32 characters, trimmed); "IMPORTED" when nothing is left.
std::string SafeName(const std::string &name);
// `wanted` when no name in `taken` matches it (case-insensitive, as on Mac and Windows disks), else
// "wanted 2", "wanted 3" ... (shortened to stay within 32 characters).
std::string FreeName(const std::string &wanted, const std::vector<std::string> &taken);

// hidden work folders of an import inside the save folder ("<save>/.ua-import-..."): never a profile
bool IsWorkFolderName(const std::string &name);

struct Result
{
    bool ok = false;
    std::string newName;        // the profile's name in the save folder
    int stage = -1;             // SaveSafety::WriteStage of a failed copy (-1: not a file write)
    int err = 0;
    std::string why;            // for the log
    std::vector<std::string> leftOut;   // files left out at the copy (changed or damaged since the look)
};
// Copy `f` into `saveDir` (the game's save folder on disk) under FreeName(SafeName(f.name), taken), as described
// above. user.txt changed since the look and no longer valid: nothing is published. A mission file changed into
// a damaged one: left out (Result::leftOut). On any error the work folder is removed and nothing else changes.
Result Import(const Found &f, const std::string &saveDir, const std::vector<std::string> &taken);
// names of the folders in `saveDir` (for `taken`), work folders left out
std::vector<std::string> FolderNames(const std::string &saveDir);
// remove work folders an interrupted import of a process that is gone left in `saveDir` (never through a link)
void CleanWorkFolders(const std::string &saveDir);

// "2026-11-25" (local time), "" for 0
std::string DateText(int64_t secs);

// tests only: fail the rename that puts the copy in place; call `hook` after each file written to the work folder
void SetTestFailRename(bool fail);
void SetTestHook(void (*hook)(const std::string &work, int filesWritten));
#define SAVE_IMPORT_HAS_TEST_HOOK 1
// the last Find stopped early (its work limit): the list may be incomplete
bool LastFindCut();
}

#endif
