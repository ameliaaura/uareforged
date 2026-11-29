// Importing old saves (src/save_import.h): finding profiles under a picked folder, checking them, free
// names, and the copy (built in a hidden folder, put in place in one step, the source only read).
// No SDL, no game data. Writes only inside a temp folder it creates and removes.
//   c++ -std=c++14 -Wall -Isrc tests/save_import_test.cpp src/save_import.cpp src/save_safety.cpp -o save_import_test
//   ./save_import_test [work-dir]          (default: the current folder)
#include "save_import.h"
#include "keys_answer.h"
#include "save_safety.h"

#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <dirent.h>
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#include <process.h>
#else
#include <unistd.h>
#endif

using namespace SaveImport;

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

static std::string ReadAll(const std::string &path, bool *exists = NULL)
{
    FILE *f = fopen(path.c_str(), "rb");
    if ( exists )
        *exists = f != NULL;
    if ( !f )
        return std::string();
    std::string s;
    char buf[4096];
    size_t n;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 )
        s.append(buf, n);
    fclose(f);
    return s;
}

static void WriteAll(const std::string &path, const std::string &data)
{
    FILE *f = fopen(path.c_str(), "wb");
    if ( !f )
    {
        printf("FAIL: cannot write fixture %s\n", path.c_str());
        g_failed++;
        return;
    }
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
}

static void Mkdir(const std::string &p)
{
#if defined(_WIN32)
    _mkdir(p.c_str());
#else
    mkdir(p.c_str(), 0755);
#endif
}

static std::vector<std::string> ListDir(const std::string &dir)
{
    std::vector<std::string> out;
    DIR *d = opendir(dir.c_str());
    if ( !d )
        return out;
    while ( struct dirent *e = readdir(d) )
        if ( strcmp(e->d_name, ".") && strcmp(e->d_name, "..") )
            out.push_back(e->d_name);
    closedir(d);
    return out;
}

static void RemoveTree(const std::string &p)
{
    struct stat st;
    if ( stat(p.c_str(), &st) != 0 )
        return;
    if ( S_ISDIR(st.st_mode) )
    {
#if !defined(_WIN32)
        chmod(p.c_str(), 0755);
#endif
        for (const std::string &n : ListDir(p))
            RemoveTree(p + "/" + n);
#if defined(_WIN32)
        _rmdir(p.c_str());
#else
        rmdir(p.c_str());
#endif
    }
    else
    {
#if !defined(_WIN32)
        chmod(p.c_str(), 0644);
#endif
        remove(p.c_str());
    }
}

// ---- fixtures: profile text in the shapes the game and older versions write

// as UA Reforged 0.8.5 / OpenUA write it (the 1998 keys plus newer ones, ";#!" lines)
static std::string UserText(uint32_t playTicks, int won, int open)
{
    std::string s = "new_user\n";
    s += "    playerstatus = 0_0_0_" + std::to_string(playTicks) + "_1_1_0_0\n";
    s += "    playerstatus = 1_955_388_" + std::to_string(playTicks) + "_1409_36139_23_14\n";
    for (int i = 2; i < 8; i++)
        s += "    playerstatus = " + std::to_string(i) + "_0_0_" + std::to_string(playTicks) + "_0_0_0_0\n";
    s += "    maxroboenergy = 160000\n    maxreloadconst = 143125\n    numbuddies    = 128\n    beamenergy    = 1100\n"
         "    jodiefoster   = 0_0_0_0_1_0_1_0      ; the contact flags\nend\n\n";
    s += "new_input\n    joystick = yes\n    altjoystick = no\n    forcefeedback = yes\n    enginerumble = no\n"
         "    moviehd = yes\n    input.hotkey[32] = p         ; Pause Game\nend\n\n";
    s += "new_video\n    videomode = 2621920\n    farview = yes\n    fxnumber = 16\n    ;#!gfxmode = 640_480_0\nend\n\n";
    s += "new_sound\n    volume = 127\n    cdvolume = 50\n    invertlr = no\n    cdsound = yes\nend\n\n";
    for (int l = 1; l <= won + open; l++)
        s += "begin_levelstatus " + std::to_string(l) + "\n    status = " + (l <= won ? "3" : "2") + "\nend\n\n";
    s += "begin_buddy\n    commandid = 1\n    type      = 2\n    energy    = 100\nend\n\n";
    s += "new_shell\n    language = LANGUAGE\n    finder = na_0_0_0_0\nend\n\n";
    s += "modify_vehicle 1\n    enable         = 1\n    shield         = 40\nend\n\n";
    s += "modify_weapon 2\n    energy         = 7000\nend\n\n";
    s += "modify_building 3\n    enable         = 1\nend\n\n";
    return s;
}

// a mission / restart save in the shape the game writes it (the sections the check reads)
static std::string MissionText(int level)
{
    std::string s = "; save game\n\nbegin_robo 56\n    owner = 1\n    is_user_robo = yes\n    num_wp = 0\nend\n\n";
    s += "begin_commander 1\n    owner = 1\nend\n\nbegin_slave 2\n    owner = 1\nend\n\n";
    s += "begin_levelnum\n    levelnum = " + std::to_string(level) + "\nend\n\nbegin_kwfactor\n    kw = 1\nend\n";
    s += "begin_ownermap\n        2 2\n        00 01\n        01 00\nend\n";
    s += "begin_buildingmap\n        2 2\n        00 00\n        00 00\nend\n";
    s += "begin_energymap\n        6 6\n";
    for (int r = 0; r < 6; r++)
        s += "        ff ff ff ff ff ff\n";
    s += "end\n";
    return s;
}

static void MakeProfile(const std::string &dir, const std::string &user)
{
    Mkdir(dir);
    WriteAll(dir + "/user.txt", user);
}

static const Found *Named(const std::vector<Found> &v, const std::string &name)
{
    for (const Found &f : v)
        if ( f.name == name )
            return &f;
    return NULL;
}

static bool Has(const std::vector<std::string> &v, const std::string &n)
{
    for (const std::string &s : v)
        if ( s == n )
            return true;
    return false;
}

// ---- tests

static void TestUserText()
{
    UserSummary s = ReadUserText(UserText(9468815, 12, 3));
    Check(s.valid, "0.8.5-style profile is valid");
    Check(s.playTicks == 9468815, "play time is player 1's (field 4)");
    Check(s.won == 12, "12 missions won (status 3)");
    Check(s.progress, "progress seen");

    // the 1998 format (keys of the 1998 writer only: no ";#!" lines, no newer input/movie keys)
    const std::string y98 =
        "new_user\n    playerstatus = 0_0_0_0_0_0_0_0\n    playerstatus = 1_10_5_3600000_7_900_2_1\n"
        "    maxroboenergy = 0\n    maxreloadconst = 0\n    numbuddies    = 128\n    beamenergy    = 650\n"
        "    jodiefoster   = 0_0_0_0_0_0_0_0\nend\n\nnew_input\n    joystick = yes\n    altjoystick = yes\n"
        "    forcefeedback = yes\n    input.button[0] = $space\nend\n\nnew_sound\n    volume = 127\n    cdvolume = 50\n"
        "    invertlr = no\n    cdsound = yes\nend\n\nnew_video\n    videomode = 2621920\n    farview = yes\n"
        "    16bittexture = yes\n    drawprimitive = no\n    heaven = yes\n    softmouse = yes\n    enemyindicator = yes\n"
        "    fxnumber = 16\nend\n\nbegin_levelstatus 1\n    status = 3\nend\n\nbegin_levelstatus 25\n    status = 2\nend\n";
    s = ReadUserText(y98);
    Check(s.valid && s.won == 1 && s.playTicks == 3600000, "1998-format profile valid, 1 won, 1 hour");
    // Windows line ends (the game wrote text mode there)
    std::string crlf;
    for (char c : y98)
    {
        if ( c == '\n' )
            crlf += '\r';
        crlf += c;
    }
    s = ReadUserText(crlf);
    Check(s.valid && s.won == 1, "CRLF profile valid");
    // a fresh profile: valid, no progress
    s = ReadUserText(UserText(0, 0, 0).replace(UserText(0, 0, 0).find("1_955_388_0_1409_36139_23_14"), 28, "1_0_0_0_0_0_0_0"));
    Check(s.valid && s.won == 0, "fresh profile valid, nothing won");

    // refused: what the game's reader would fail on or crash with
    Check(!ReadUserText("").valid, "empty user.txt refused");
    Check(!ReadUserText(std::string("new_user\n\0\0\0\x01\x02", 15)).valid, "binary user.txt refused");
    std::string garbage;
    for (int i = 0; i < 2000; i++)
        garbage += (char)(i * 37 % 251 + 1);
    Check(!ReadUserText(garbage).valid, "random bytes refused");
    const std::string full = UserText(5000, 2, 1);
    Check(!ReadUserText(full.substr(0, full.size() / 2)).valid || ReadUserText(full.substr(0, full.size() / 2)).valid == false,
          "truncated profile (ends inside a scope) refused");
    Check(!ReadUserText("new_user\n    playerstatus = 1_0_0_5_0_0_0_0\n").valid, "no end of new_user refused");
    Check(!ReadUserText("new_input\n    joystick = yes\nend\n").valid, "no player section refused");
    Check(!ReadUserText("new_user\n    playerstatus = 9_0_0_5_0_0_0_0\nend\n").valid, "player slot 9 refused (array of 8)");
    Check(!ReadUserText("new_user\n    playerstatus = 1_x_0_5\nend\n").valid, "non-number playerstatus refused");
    Check(!ReadUserText("new_user\n    playerstatus = 1_0_0_5_0_0_0_0\nend\nbegin_levelstatus 300\n    status = 3\nend\n").valid,
          "level 300 refused (256 regions)");
    Check(!ReadUserText("new_user\n    playerstatus = 1_0_0_5_0_0_0_0\nend\nbegin_levelstatus abc\n    status = 3\nend\n").valid,
          "level id not a number refused");
    Check(!ReadUserText("new_user\n    playerstatus = 1_0_0_5_0_0_0_0\nend\nmodify_vehicle 256\nend\n").valid, "vehicle 256 refused");
    Check(ReadUserText("new_user\n    playerstatus = 1_0_0_5_0_0_0_0\nend\nmodify_vehicle 255\nend\n").valid, "vehicle 255 accepted");
    Check(!ReadUserText("new_user\n    playerstatus = 1_0_0_5_0_0_0_0\nend\nmodify_weapon 128\nend\n").valid, "weapon 128 refused");
    Check(!ReadUserText("new_user\n    playerstatus = 1_0_0_5_0_0_0_0\nend\nnew_building -1\nend\n").valid, "building -1 refused");
    // words outside a scope are skipped by the game: fine
    Check(ReadUserText("; old comment\nsomething else\nnew_user\n    playerstatus = 1_0_0_5_0_0_0_0\nend\n").valid,
          "words outside scopes are fine");
    // a key the game does not know inside a scope is skipped by the game: fine
    Check(ReadUserText("new_user\n    playerstatus = 1_0_0_5_0_0_0_0\n    futurekey = 3\nend\n").valid, "unknown key inside a scope is fine");
}

static void TestSaveFiles()
{
    Check(SaveFileLevel(MissionText(7)) == 7, "mission save for level 7");
    Check(SaveFileLevel("old\n") == -1, "the 4-byte save (\"old\\n\") is refused");
    Check(SaveFileLevel("") == -1, "empty save refused");
    Check(SaveFileLevel(std::string(200, '\0')) == -1, "zero bytes refused");
    Check(SaveFileLevel("begin_robo\n    owner = 1\nend\n; no level number in here at all, a long line\n") == -1, "no levelnum refused");
    Check(SaveFileLevel("; header .......................\nbegin_levelnum\n    levelnum = 0\nend\n") == -1, "level 0 refused");
    Check(SaveFileLevel("; header .......................\nbegin_levelnum\n    levelnum = 999\nend\n") == -1, "level 999 refused");
    {
        std::string crlf;
        for (char c : MissionText(12))
        {
            if ( c == '\n' )
                crlf += '\r';
            crlf += c;
        }
        Check(SaveFileLevel(crlf) == 12, "CRLF save read");
    }
    Check(SaveFileLevel("; header ........................\nlevelnum = 4\n") == -1, "levelnum outside its scope ignored");

    Check(IsProfileFile("user.txt") && IsProfileFile("USER.TXT"), "user.txt copied");
    Check(IsProfileFile("0.sgm") && IsProfileFile("12.rst") && IsProfileFile("3.FIN") && IsProfileFile("tod.def"), "save files copied");
    Check(IsProfileFile("resfit.txt") && IsProfileFile("wintip.txt") && IsProfileFile("sgisold.txt"), "side files copied");
    Check(!IsProfileFile("0.sgm.tmpABC123") && !IsProfileFile("notes.txt") && !IsProfileFile("settings.tmp"), "others not copied");
    Check(IsMissionFile("0.sgm") && IsMissionFile("1.rst") && IsMissionFile("2.fin") && !IsMissionFile("tod.def"), "mission files");
}

static void TestNames()
{
    Check(SafeName("SDU7") == "SDU7", "plain name kept");
    Check(SafeName("A/B:C*D?") == "ABCD", "forbidden characters dropped");
    Check(SafeName("  ..hidden") == "hidden", "leading dots and spaces dropped");
    Check(SafeName("name. ") == "name", "trailing dot and space dropped");
    Check(SafeName("..") == "IMPORTED" && SafeName("") == "IMPORTED" && SafeName("///") == "IMPORTED", "nothing left -> IMPORTED");
    Check(SafeName(std::string(40, 'X')).size() == 32, "cut to 32");
    // UTF-8 (2-byte letters) never cut in half
    std::string u;
    for (int i = 0; i < 20; i++)
        u += "\xC3\xA9";
    Check(SafeName(u).size() == 32, "UTF-8 name cut on a character boundary");

    std::vector<std::string> taken = {"SDU7", "sdu7 2", "Other"};
    Check(FreeName("NEW", taken) == "NEW", "free name kept");
    Check(FreeName("SDU7", taken) == "SDU7 3", "SDU7 taken, SDU7 2 taken (any case) -> SDU7 3");
    Check(FreeName("other", taken) == "other 2", "case-insensitive clash");
    std::vector<std::string> longTaken = {std::string(32, 'L')};
    const std::string ln = FreeName(std::string(32, 'L'), longTaken);
    Check(ln.size() <= 32 && ln.substr(ln.size() - 2) == " 2", "long name shortened to fit \" 2\"");

    Check(IsWorkFolderName(".ua-import-123-1") && !IsWorkFolderName("SDU7") && !IsWorkFolderName(".a"), "work folder names");

    Check(CampaignOfSaveFolder("SAVE") == CAMPAIGN_BASE && CampaignOfSaveFolder("save") == CAMPAIGN_BASE, "SAVE = base");
    Check(CampaignOfSaveFolder("Ghorsave") == CAMPAIGN_GHOR && CampaignOfSaveFolder("TAERSAVE") == CAMPAIGN_TAER, "MD save folders");

    Check(VirtualStoreFor("C:\\Program Files (x86)\\Urban Assault", "C:\\Users\\p\\AppData\\Local") ==
          "C:\\Users\\p\\AppData\\Local\\VirtualStore\\Program Files (x86)\\Urban Assault", "VirtualStore for Program Files (x86)");
    Check(VirtualStoreFor("c:/program files/UA/", "C:\\L\\") == "C:\\L\\VirtualStore\\program files\\UA\\", "VirtualStore, slashes");
    Check(VirtualStoreFor("D:\\Games\\UA", "C:\\L") == "", "no VirtualStore outside Program Files");
    Check(VirtualStoreFor("/home/x/UA", "C:\\L") == "", "no VirtualStore for a non-Windows path");

    Check(DateText(0) == "" && DateText(86400 * 365).size() == 10, "date text");
}

static void TestFind(const std::string &root)
{
    // a game folder as the Metropolis Dawn package has it: SAVE + Ghorsave + Taersave
    const std::string game = root + "/Old Game";
    Mkdir(game);
    Mkdir(game + "/SAVE");
    Mkdir(game + "/Ghorsave");
    MakeProfile(game + "/SAVE/SDU7", UserText(9468815, 10, 2));
    WriteAll(game + "/SAVE/SDU7/1.fin", MissionText(1));
    WriteAll(game + "/SAVE/SDU7/1.rst", MissionText(1));
    WriteAll(game + "/SAVE/SDU7/0.sgm", MissionText(5));
    WriteAll(game + "/SAVE/SDU7/sgisold.txt", "");
    WriteAll(game + "/SAVE/SDU7/resfit.txt", "resfit = 1\n");
    WriteAll(game + "/SAVE/SDU7/notes.doc", "not a save");
    WriteAll(game + "/SAVE/settings.tmp", UserText(1, 0, 0));
    MakeProfile(game + "/SAVE/BROKEN", "this is not a profile\n");
    MakeProfile(game + "/SAVE/BADSGM", UserText(1000, 1, 0));
    WriteAll(game + "/SAVE/BADSGM/0.sgm", "old\n");
    WriteAll(game + "/SAVE/BADSGM/1.fin", MissionText(1));
    Mkdir(game + "/SAVE/EMPTYDIR");
    Mkdir(game + "/SAVE/.ua-import-1-1");
    MakeProfile(game + "/SAVE/.ua-import-1-1/X", UserText(1, 0, 0));
    MakeProfile(game + "/Ghorsave/Conrade", UserText(500, 3, 0));

    std::vector<Found> v = Find(game, CAMPAIGN_BASE);
    Check(v.size() == 4, "game folder: 3 profiles in SAVE + 1 in Ghorsave (got " + std::to_string(v.size()) + ")");
    const Found *sdu = Named(v, "SDU7");
    Check(sdu && sdu->problem == P_NONE && sdu->user.won == 10 && sdu->user.playTicks == 9468815, "SDU7 found, 10 won");
    Check(sdu && sdu->missionSave, "SDU7 has a mission save");
    Check(sdu && Has(sdu->files, "user.txt") && Has(sdu->files, "1.fin") && Has(sdu->files, "1.rst") && Has(sdu->files, "0.sgm") &&
          Has(sdu->files, "sgisold.txt") && Has(sdu->files, "resfit.txt") && !Has(sdu->files, "notes.doc"), "SDU7 files to copy");
    Check(sdu && sdu->date > 0, "SDU7 has a date");
    const Found *broken = Named(v, "BROKEN");
    Check(broken && broken->problem == P_DAMAGED, "BROKEN refused: damaged");
    const Found *bad = Named(v, "BADSGM");
    Check(bad && bad->problem == P_NONE && !bad->missionSave && Has(bad->leftOut, "0.sgm") && Has(bad->files, "1.fin"),
          "BADSGM: the 4-byte 0.sgm left out, the rest comes in");
    const Found *con = Named(v, "Conrade");
    Check(con && con->campaign == CAMPAIGN_GHOR && con->problem == P_OTHER_CAMPAIGN, "Ghorkov profile refused in the base campaign");
    Check(!Named(v, "X") && !Named(v, "EMPTYDIR"), "work folders and folders without user.txt are not profiles");

    // the same game folder while the Ghorkov campaign runs: only Conrade
    v = Find(game, CAMPAIGN_GHOR);
    con = Named(v, "Conrade");
    sdu = Named(v, "SDU7");
    Check(con && con->problem == P_NONE && sdu && sdu->problem == P_OTHER_CAMPAIGN, "in the Ghorkov campaign: Conrade yes, SDU7 no");

    // the SAVE folder picked
    v = Find(game + "/SAVE", CAMPAIGN_BASE);
    Check(v.size() == 3 && Named(v, "SDU7"), "SAVE folder picked: its 3 profiles");
    // one profile folder picked (and with a trailing slash)
    v = Find(game + "/SAVE/SDU7/", CAMPAIGN_BASE);
    Check(v.size() == 1 && v[0].name == "SDU7" && v[0].problem == P_NONE, "profile folder picked");
    v = Find(game + "/Ghorsave/Conrade", CAMPAIGN_BASE);
    Check(v.size() == 1 && v[0].campaign == CAMPAIGN_GHOR, "a Ghorsave profile picked alone is still Ghorkov's");
    // the folder above the game folder: a short search finds it
    v = Find(root, CAMPAIGN_BASE);
    Check(Named(v, "SDU7") != NULL, "folder above the game: found by the short search");
    // an older UA Reforged data folder: <data>/game/SAVE
    Mkdir(root + "/Reforged data");
    Mkdir(root + "/Reforged data/game");
    Mkdir(root + "/Reforged data/game/SAVE");
    MakeProfile(root + "/Reforged data/game/SAVE/PLAYER", UserText(777, 4, 1));
    v = Find(root + "/Reforged data", CAMPAIGN_BASE);
    Check(v.size() == 1 && v[0].name == "PLAYER" && v[0].user.won == 4, "UA Reforged data folder: game/SAVE found");
    // nothing there / not a folder
    Mkdir(root + "/empty");
    Check(Find(root + "/empty", CAMPAIGN_BASE).empty(), "empty folder: nothing");
    Check(Find(root + "/does-not-exist", CAMPAIGN_BASE).empty(), "missing folder: nothing");
    // an extra root (VirtualStore) is searched too, no duplicates
    v = Find(root + "/empty", CAMPAIGN_BASE, {game + "/SAVE", game + "/SAVE"});
    Check(v.size() == 3, "extra root searched once");
}

static void TestImport(const std::string &root)
{
    const std::string game = root + "/Old Game";
    const std::string dest = root + "/dest";
    Mkdir(dest);
    MakeProfile(dest + "/SDU7", UserText(1, 0, 0));       // the player's own SDU7: never touched
    const std::string own = ReadAll(dest + "/SDU7/user.txt");

    std::vector<Found> v = Find(game + "/SAVE", CAMPAIGN_BASE);
    const Found *sdu = Named(v, "SDU7");
    Result r = Import(*sdu, dest, {});
    Check(r.ok && r.newName == "SDU7 2", "name clash: imported as SDU7 2 (got " + r.newName + ")");
    Check(ReadAll(dest + "/SDU7/user.txt") == own, "the existing SDU7 is untouched");
    Check(ReadAll(dest + "/SDU7 2/user.txt") == ReadAll(game + "/SAVE/SDU7/user.txt"), "user.txt copied byte for byte");
    Check(ReadAll(dest + "/SDU7 2/0.sgm") == MissionText(5), "mission save copied");
    bool ex = false;
    ReadAll(dest + "/SDU7 2/sgisold.txt", &ex);
    Check(ex, "empty marker file copied");
    Check(ReadAll(dest + "/SDU7 2/resfit.txt") == "resfit = 1\n", "resfit.txt copied (the source had it)");
    ReadAll(dest + "/SDU7 2/notes.doc", &ex);
    Check(!ex, "other files not copied");
    ReadAll(dest + "/SDU7 2/wintip.txt", &ex);
    Check(!ex, "no wintip.txt written when the source had none");
    // the title's keys question is never asked of an imported profile (src/keys_answer.h)
    Check(KeysAnswer::Parse(ReadAll(dest + "/SDU7 2/keysask.txt")) == KeysAnswer::IMPORTED, "keysask.txt says imported");
    bool work = false;
    for (const std::string &n : ListDir(dest))
        work = work || IsWorkFolderName(n);
    Check(!work, "no work folder left after an import");

    // again: SDU7 3
    r = Import(*sdu, dest, {});
    Check(r.ok && r.newName == "SDU7 3", "second import: SDU7 3");
    // a name in the shell's list but not on disk (taken) is avoided too
    r = Import(*sdu, dest, {"SDU7 4"});
    Check(r.ok && r.newName == "SDU7 5", "taken list honoured: SDU7 5");

    // BADSGM: imported without its broken 0.sgm
    const Found *bad = Named(v, "BADSGM");
    r = Import(*bad, dest, {});
    ReadAll(dest + "/BADSGM/0.sgm", &ex);
    Check(r.ok && !ex && !ReadAll(dest + "/BADSGM/1.fin").empty(), "BADSGM imported without the 4-byte 0.sgm");

    // refused profiles are never copied
    const Found *broken = Named(v, "BROKEN");
    r = Import(*broken, dest, {});
    ReadAll(dest + "/BROKEN/user.txt", &ex);
    Check(!r.ok && !ex, "damaged profile not imported");

    // the rename fails: nothing appears, no work folder left
    const size_t before = ListDir(dest).size();
    SetTestFailRename(true);
    r = Import(*sdu, dest, {});
    SetTestFailRename(false);
    Check(!r.ok && r.stage == SaveSafety::WS_RENAME && ListDir(dest).size() == before, "failed rename: nothing changes");

    // a write fails half way (disk full): nothing appears, no work folder
    SaveSafety::SetTestFault(SaveSafety::TF_SHORT_WRITE);
    r = Import(*sdu, dest, {});
    SaveSafety::SetTestFault(SaveSafety::TF_NONE);
    Check(!r.ok && r.stage == SaveSafety::WS_WRITE && ListDir(dest).size() == before, "failed write: nothing changes");

    // leftover work folders are cleaned, and never listed as names (a process id no system can have, so the
    // folder's owner is never "still running": a low id such as 99 can be a live system process on a CI runner)
    Mkdir(dest + "/.ua-import-999999999-9");
    Check(!Has(FolderNames(dest), ".ua-import-999999999-9"), "work folder not a name");
    CleanWorkFolders(dest);
    ReadAll(dest + "/.ua-import-999999999-9", &ex);
    struct stat st;
    Check(stat((dest + "/.ua-import-999999999-9").c_str(), &st) != 0, "leftover work folder removed");

#if !defined(_WIN32)
    // a read-only source imports fine and stays as it was
    // the keys answer travels only when the copy holds a real one: pending, empty or damaged -> "keys = imported"
    {
        const std::string kd = root + "/keys";
        const std::string kdest = root + "/keysdest";
        Mkdir(kd);
        Mkdir(kdest);
        const char *names[] = {"PEND", "EMPTY", "DAMAGED", "KEPT", "WASD"};
        const char *texts[] = {"keys = pending\n", "", "keys = impor", "keys = 1998\n", "keys = wasd\n"};
        const KeysAnswer::Value want[] = {KeysAnswer::IMPORTED, KeysAnswer::IMPORTED, KeysAnswer::IMPORTED,
                                          KeysAnswer::KEPT_1998, KeysAnswer::MODERN};
        for (int i = 0; i < 5; i++)
        {
            MakeProfile(kd + "/" + names[i], UserText(0, 0, 0));
            WriteAll(kd + "/" + names[i] + "/keysask.txt", texts[i]);
        }
        const std::vector<Found> kv = Find(kd, CAMPAIGN_BASE);
        for (int i = 0; i < 5; i++)
        {
            const Found *fp = Named(kv, names[i]);
            const Result kr = fp ? Import(*fp, kdest, {}) : Result();
            Check(kr.ok && KeysAnswer::Parse(ReadAll(kdest + "/" + kr.newName + "/keysask.txt")) == want[i],
                  std::string("keys answer after import: ") + names[i]);
        }
    }

    const std::string ro = root + "/ro";
    Mkdir(ro);
    MakeProfile(ro + "/RO", UserText(42, 1, 0));
    WriteAll(ro + "/RO/2.rst", MissionText(2));
    chmod((ro + "/RO/user.txt").c_str(), 0444);
    chmod((ro + "/RO/2.rst").c_str(), 0444);
    chmod((ro + "/RO").c_str(), 0555);
    chmod(ro.c_str(), 0555);
    v = Find(ro, CAMPAIGN_BASE);
    r = v.size() == 1 ? Import(v[0], dest, {}) : Result();
    Check(r.ok && r.newName == "RO" && !ReadAll(dest + "/RO/2.rst").empty(), "read-only source imported");
    Check(ListDir(ro + "/RO").size() == 2, "read-only source unchanged");
    chmod(ro.c_str(), 0755);
    chmod((ro + "/RO").c_str(), 0755);

    // a read-only save folder: refused at the first step, nothing written
    if ( geteuid() != 0 )
    {
        const std::string rod = root + "/rodest";
        Mkdir(rod);
        chmod(rod.c_str(), 0555);
        v = Find(game + "/SAVE/SDU7", CAMPAIGN_BASE);
        r = Import(v[0], rod, {});
        Check(!r.ok && r.stage == SaveSafety::WS_TEMP_FAILED && ListDir(rod).empty(), "read-only save folder: refused, nothing written");
        chmod(rod.c_str(), 0755);
    }
#endif
}

int main(int argc, char **argv)
{
    std::string base = argc > 1 ? argv[1] : ".";
#if defined(_WIN32)
    const std::string root = base + "/save_import_test_" + std::to_string(_getpid());
#else
    const std::string root = base + "/save_import_test_" + std::to_string(getpid());
#endif
    RemoveTree(root);
    Mkdir(root);

    TestUserText();
    TestSaveFiles();
    TestNames();
    TestFind(root);
    TestImport(root);

    RemoveTree(root);
    printf("save_import: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
