// Import saves, hardening (src/save_import.h): links are never followed (source, work folder, cleanup), a profile
// that includes another file is refused, damaged mission files are left out, what is published is what was
// checked (a file changed after the look), names that collide by case are refused. Uses only functions every
// version of the module has, so the same test shows the old behaviour too. No SDL, no game data; writes only
// inside a temp folder it creates and removes.
//   c++ -std=c++14 -Wall -Isrc tests/save_import_hardening_test.cpp src/save_import.cpp src/save_safety.cpp -o save_import_hardening_test
//   ./save_import_hardening_test [work-dir]
#include "save_import.h"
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

static std::string ReadAllF(const std::string &path, bool *exists = NULL)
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

static void WriteAllF(const std::string &path, const std::string &data)
{
    FILE *f = fopen(path.c_str(), "wb");
    if ( f )
    {
        fwrite(data.data(), 1, data.size(), f);
        fclose(f);
    }
}

static void Mkdir(const std::string &p)
{
#if defined(_WIN32)
    _mkdir(p.c_str());
#else
    mkdir(p.c_str(), 0755);
#endif
}

static bool Exists(const std::string &p)
{
#if defined(_WIN32)
    struct stat st;
    return stat(p.c_str(), &st) == 0;
#else
    struct stat st;
    return lstat(p.c_str(), &st) == 0;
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
#if !defined(_WIN32)
    struct stat st;
    if ( lstat(p.c_str(), &st) != 0 )
        return;
    if ( S_ISLNK(st.st_mode) )
    {
        unlink(p.c_str());
        return;
    }
    if ( S_ISDIR(st.st_mode) )
    {
        chmod(p.c_str(), 0755);
        for (const std::string &n : ListDir(p))
            RemoveTree(p + "/" + n);
        rmdir(p.c_str());
    }
    else
        unlink(p.c_str());
#else
    struct stat st;
    if ( stat(p.c_str(), &st) != 0 )
        return;
    if ( S_ISDIR(st.st_mode) )
    {
        for (const std::string &n : ListDir(p))
            RemoveTree(p + "/" + n);
        _rmdir(p.c_str());
    }
    else
        remove(p.c_str());
#endif
}

static std::string UserText(int won)
{
    std::string s = "new_user\n    playerstatus = 1_10_5_3600000_7_900_2_1\n    beamenergy = 650\nend\n\n";
    for (int l = 1; l <= won; l++)
        s += "begin_levelstatus " + std::to_string(l) + "\n    status = 3\nend\n\n";
    return s;
}

static std::string MissionText(int level)
{
    std::string s = "; save game\n\nbegin_robo 56\n    owner = 1\n    is_user_robo = yes\n    num_wp = 0\nend\n\n";
    s += "begin_commander 1\n    owner = 1\nend\n\nbegin_slave 2\n    owner = 1\nend\n\n";
    s += "begin_levelnum\n    levelnum = " + std::to_string(level) + "\nend\n\n";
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
    WriteAllF(dir + "/user.txt", user);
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

#if !defined(_WIN32)
// ---- 1. links: never followed in the source, the work folder or the cleanup
static void TestLinks(const std::string &root)
{
    const std::string dest = root + "/links-dest";
    Mkdir(dest);
    MakeProfile(dest + "/CURRENT", UserText(5));
    WriteAllF(dest + "/CURRENT/1.rst", MissionText(1));
    WriteAllF(dest + "/CURRENT/0.sgm", MissionText(3));
    const std::string curUser = ReadAllF(dest + "/CURRENT/user.txt");

    // a leftover work entry that is a link into a current profile (and a dead process's id in its name)
    symlink((dest + "/CURRENT").c_str(), (dest + "/.ua-import-999999-1").c_str());
    CleanWorkFolders(dest);
    Check(ReadAllF(dest + "/CURRENT/user.txt") == curUser && Exists(dest + "/CURRENT/1.rst") && Exists(dest + "/CURRENT/0.sgm"),
          "cleanup: a work-folder link into a current profile deletes nothing in that profile");
    Check(!Exists(dest + "/.ua-import-999999-1"), "cleanup: the link itself is removed");

    // the same through an import (the old import cleaned before copying)
    symlink((dest + "/CURRENT").c_str(), (dest + "/.ua-import-999998-1").c_str());
    const std::string src0 = root + "/links-src0";
    Mkdir(src0);
    MakeProfile(src0 + "/OTHER", UserText(1));
    std::vector<Found> v = Find(src0, CAMPAIGN_BASE);
    if ( v.size() == 1 )
        Import(v[0], dest, {});
    CleanWorkFolders(dest);
    Check(ReadAllF(dest + "/CURRENT/user.txt") == curUser && Exists(dest + "/CURRENT/1.rst"),
          "import + cleanup: the current profile is untouched");

    // a source profile with links: one into the destination SAVE folder, one outside, a linked folder
    const std::string outside = root + "/outside-secret.txt";
    WriteAllF(outside, MissionText(9));
    const std::string src = root + "/links-src";
    Mkdir(src);
    Mkdir(src + "/SAVE");
    MakeProfile(src + "/SAVE/LINKY", UserText(2));
    WriteAllF(src + "/SAVE/LINKY/2.rst", MissionText(2));
    symlink((dest + "/CURRENT/0.sgm").c_str(), (src + "/SAVE/LINKY/0.sgm").c_str());
    symlink(outside.c_str(), (src + "/SAVE/LINKY/1.rst").c_str());
    symlink((dest + "/CURRENT").c_str(), (src + "/SAVE/LINKY/sub").c_str());
    symlink((dest + "/CURRENT").c_str(), (src + "/SAVE/ALIAS").c_str());    // a whole profile through a link
    v = Find(src, CAMPAIGN_BASE);
    const Found *l = Named(v, "LINKY");
    Check(l && l->problem == P_NONE, "a profile with links inside is still found");
    Check(l && !Has(l->files, "0.sgm") && !Has(l->files, "1.rst") && Has(l->files, "2.rst"), "links in a profile are not on the copy list");
    Check(!Named(v, "ALIAS"), "a profile folder that is a link is not listed");
    Result r = l ? Import(*l, dest, {}) : Result();
    Check(r.ok && Exists(dest + "/LINKY/2.rst") && !Exists(dest + "/LINKY/0.sgm") && !Exists(dest + "/LINKY/1.rst") &&
          !Exists(dest + "/LINKY/sub"), "imported without the linked files (nothing read through a link)");
    Check(ReadAllF(dest + "/CURRENT/user.txt") == curUser && ReadAllF(outside) == MissionText(9), "link targets untouched");

#ifdef SAVE_IMPORT_HAS_TEST_HOOK
    // the work folder swapped for a link in the middle of an import
    const std::string victim = root + "/victim";
    Mkdir(victim);
    WriteAllF(victim + "/keep.txt", "keep");
    struct Swap
    {
        static std::string &Victim() { static std::string v; return v; }
        static void Hook(const std::string &work, int n)
        {
            if ( n != 1 )
                return;
            rename(work.c_str(), (work + ".moved").c_str());
            symlink(Victim().c_str(), work.c_str());
        }
    };
    Swap::Victim() = victim;
    MakeProfile(src0 + "/SWAPME", UserText(3));
    WriteAllF(src0 + "/SWAPME/1.rst", MissionText(1));
    WriteAllF(src0 + "/SWAPME/2.rst", MissionText(2));
    v = Find(src0 + "/SWAPME", CAMPAIGN_BASE);
    SetTestHook(&Swap::Hook);
    r = v.size() == 1 ? Import(v[0], dest, {}) : Result();
    SetTestHook(NULL);
    std::vector<std::string> vic = ListDir(victim);
    Check(!r.ok, "work folder swapped for a link: the import fails");
    Check(vic.size() == 1 && ReadAllF(victim + "/keep.txt") == "keep", "nothing written into or deleted from the link's target");
    Check(!Exists(dest + "/SWAPME"), "nothing published");
    for (const std::string &n : ListDir(dest))
        if ( n.find(".moved") != std::string::npos )
            RemoveTree(dest + "/" + n);
#else
    printf("note: the mid-import swap test needs SetTestHook (not in this version)\n");
#endif
}
#endif

// ---- 2. an included file in a profile
static void TestInclude(const std::string &root)
{
    const std::string src = root + "/incl";
    Mkdir(src);
    MakeProfile(src + "/INCL", UserText(1) + "include save:INCL/more.def\n");
    WriteAllF(src + "/INCL/more.def", "begin_levelstatus 100000000\n    status = 3\nend\n");
    std::vector<Found> v = Find(src, CAMPAIGN_BASE);
    const Found *f = Named(v, "INCL");
    Check(f && f->problem != P_NONE, "a profile that includes another file is refused");
    Check(!ReadUserText(UserText(1) + "include x.def\n").valid, "include in user.txt refused");
}

// ---- 3. damaged mission files with a good level number
static void TestMissions(const std::string &root)
{
    const std::string full = MissionText(2);
    const std::string headerOnly = "; save game ...........................\nbegin_levelnum\n    levelnum = 2\nend\n";
    std::string cut = full.substr(0, full.find("begin_ownermap") + 30);     // ends inside the owner map
    std::string mismatched = full;
    mismatched.replace(mismatched.find("begin_ownermap\n        2 2\n        00 01\n        01 00"), 52,
                       "begin_ownermap\n        1 1\n        00");             // smaller than the other maps
    std::string bigHistory = full + "begin_history\n    history_buffer =\n    99999 99999\nend\n";
    std::string noRobo = full;
    noRobo.replace(noRobo.find("    is_user_robo = yes\n"), 23, "");
    std::string badOwner = full;
    badOwner.replace(badOwner.find("owner = 1"), 9, "owner = 77");
    std::string squadFirst = "begin_commander 1\n    owner = 1\nend\n" + full;
    std::string incl = "include foo\n" + full;

    Check(SaveFileLevel(full) == 2, "a whole mission file passes");
    const char *names[] = {"header only", "cut off in a map", "maps of different size", "history size huge",
                           "no Host Station for the player", "owner 77", "squad before any Host Station", "included file"};
    const std::string *texts[] = {&headerOnly, &cut, &mismatched, &bigHistory, &noRobo, &badOwner, &squadFirst, &incl};
    for (int i = 0; i < 8; i++)
        Check(SaveFileLevel(*texts[i]) < 0, std::string("mission file refused: ") + names[i]);

    // through the import: left out, the profile still comes in
    const std::string src = root + "/missions";
    Mkdir(src);
    MakeProfile(src + "/MIS", UserText(2));
    WriteAllF(src + "/MIS/0.sgm", cut);
    WriteAllF(src + "/MIS/1.fin", headerOnly);
    WriteAllF(src + "/MIS/2.rst", full);
    std::vector<Found> v = Find(src, CAMPAIGN_BASE);
    const Found *f = Named(v, "MIS");
    Check(f && Has(f->leftOut, "0.sgm") && Has(f->leftOut, "1.fin") && Has(f->files, "2.rst") && !f->missionSave,
          "damaged mission files left out at the look");
}

// ---- 5. what is published is what was checked
static void TestChangedAfterLook(const std::string &root)
{
    const std::string src = root + "/changed", dest = root + "/changed-dest";
    Mkdir(src);
    Mkdir(dest);
    MakeProfile(src + "/EMPTIED", UserText(4));
    MakeProfile(src + "/GARBLED", UserText(4));
    MakeProfile(src + "/SGM4", UserText(4));
    WriteAllF(src + "/SGM4/0.sgm", MissionText(3));
    WriteAllF(src + "/SGM4/1.rst", MissionText(1));
    std::vector<Found> v = Find(src, CAMPAIGN_BASE);
    // after the look: another program empties one user.txt, garbles another, and cuts a mission save to 4 bytes
    WriteAllF(src + "/EMPTIED/user.txt", "");
    WriteAllF(src + "/GARBLED/user.txt", "new_user\n    playerstatus = 9_0_0_5\n");
    WriteAllF(src + "/SGM4/0.sgm", "old\n");
    const Found *e = Named(v, "EMPTIED"), *g = Named(v, "GARBLED"), *s4 = Named(v, "SGM4");
    Result r = e ? Import(*e, dest, {}) : Result();
    Check(!r.ok && !Exists(dest + "/EMPTIED"), "user.txt emptied after the look: not published");
    r = g ? Import(*g, dest, {}) : Result();
    Check(!r.ok && !Exists(dest + "/GARBLED"), "user.txt garbled after the look: not published");
    r = s4 ? Import(*s4, dest, {}) : Result();
    Check(r.ok && !Exists(dest + "/SGM4/0.sgm") && ReadAllF(dest + "/SGM4/1.rst") == MissionText(1),
          "mission save cut after the look: left out, the rest published");
    bool work = false;
    for (const std::string &n : ListDir(dest))
        work = work || IsWorkFolderName(n);
    Check(!work, "no work folder left");

    // two names that are the same file on Mac / Windows disks (needs a case-sensitive disk to set up)
    const std::string cs = root + "/case";
    Mkdir(cs);
    MakeProfile(cs + "/TWICE", UserText(1));
    WriteAllF(cs + "/TWICE/USER.TXT", "new_user\n    playerstatus = 1_0_0_1_0_0_0_0\nend\n");
    if ( ListDir(cs + "/TWICE").size() == 2 )
    {
        v = Find(cs, CAMPAIGN_BASE);
        const Found *t = Named(v, "TWICE");
        Check(t && t->problem != P_NONE, "user.txt and USER.TXT in one profile: refused");
        r = t ? Import(*t, dest, {}) : Result();
        Check(!r.ok && !Exists(dest + "/TWICE"), "case-colliding profile not imported");
    }
    else
        printf("note: this disk is not case-sensitive: the user.txt / USER.TXT case was not set up here\n");
}

int main(int argc, char **argv)
{
    std::string base = argc > 1 ? argv[1] : ".";
#if defined(_WIN32)
    const std::string root = base + "/save_import_hardening_test_" + std::to_string(_getpid());
#else
    const std::string root = base + "/save_import_hardening_test_" + std::to_string(getpid());
#endif
    RemoveTree(root);
    Mkdir(root);
#if !defined(_WIN32)
    TestLinks(root);
#endif
    TestInclude(root);
    TestMissions(root);
    TestChangedAfterLook(root);
    RemoveTree(root);
    printf("save_import_hardening: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
