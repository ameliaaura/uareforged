#include "save_import.h"
#include "keys_answer.h"
#include "save_safety.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <time.h>
#include <algorithm>
#include <set>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#if defined(_WIN32) && !defined(__WINE__)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <direct.h>
#include <process.h>
#define SI_WIN 1
#else
#include <unistd.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#define SI_WIN 0
#endif

namespace SaveImport
{

// ---------------------------------------------------------------- small helpers

static std::string Lower(std::string s)
{
    for (char &c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

static bool IEq(const std::string &a, const std::string &b)
{
    return Lower(a) == Lower(b);
}

static bool EndsWithI(const std::string &s, const char *ext)
{
    const size_t n = strlen(ext);
    return s.size() > n && IEq(s.substr(s.size() - n), ext);
}

static std::string Join(const std::string &dir, const std::string &name)
{
    if ( dir.empty() )
        return name;
    const char last = dir.back();
    if ( last == '/' || last == '\\' )
        return dir + name;
    return dir + "/" + name;
}

static std::string BaseName(std::string p)
{
    while ( p.size() > 1 && (p.back() == '/' || p.back() == '\\') )
        p.pop_back();
    const size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
}

static std::string Parent(std::string p)
{
    while ( p.size() > 1 && (p.back() == '/' || p.back() == '\\') )
        p.pop_back();
    const size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? std::string() : p.substr(0, s);
}

// ---- the file system, never through a link
// Everything under the picked folder is looked at with lstat: a symbolic link (or a Windows junction / reparse
// point) is neither followed nor copied, so an import never reads or writes outside what it was shown. The picked
// folder itself may be a link (the player chose it).

enum Kind { K_NONE = 0, K_FILE, K_DIR, K_LINK, K_OTHER };

static Kind KindOf(const std::string &p, int64_t *mtime = nullptr, int64_t *size = nullptr)
{
#if SI_WIN
    const DWORD a = GetFileAttributesA(p.c_str());
    if ( a == INVALID_FILE_ATTRIBUTES )
        return K_NONE;
    if ( a & FILE_ATTRIBUTE_REPARSE_POINT )
        return K_LINK;
#endif
    struct stat st;
#if SI_WIN
    if ( stat(p.c_str(), &st) != 0 )
#else
    if ( lstat(p.c_str(), &st) != 0 )
#endif
        return K_NONE;
    if ( mtime )
        *mtime = (int64_t)st.st_mtime;
    if ( size )
        *size = (int64_t)st.st_size;
#if !SI_WIN
    if ( S_ISLNK(st.st_mode) )
        return K_LINK;
#endif
    if ( S_ISDIR(st.st_mode) )
        return K_DIR;
    if ( S_ISREG(st.st_mode) )
        return K_FILE;
    return K_OTHER;
}

// the picked folder (it may be a link the player chose); everything below it: KindOf
static bool IsDirFollow(const std::string &p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

static bool IsDir(const std::string &p)
{
    return KindOf(p) == K_DIR;
}

static bool IsFile(const std::string &p, int64_t *mtime = nullptr, int64_t *size = nullptr)
{
    return KindOf(p, mtime, size) == K_FILE;
}

// How much one look may do (a whole disk picked, a slow network share): folders opened, entries read, seconds.
struct Budget
{
    int dirs = 4000;
    int entries = 200000;
    clock_t until = 0;
    bool exhausted = false;
    bool Spend(int d, int e)
    {
        dirs -= d;
        entries -= e;
        if ( dirs < 0 || entries < 0 || (until && clock() > until) )
            exhausted = true;
        return !exhausted;
    }
};
static Budget *s_budget = nullptr;

struct Entry
{
    std::string name;
    Kind kind = K_NONE;
    bool dir = false;
};

static std::vector<Entry> List(const std::string &dir, bool followTop = false)
{
    std::vector<Entry> out;
    if ( s_budget && !s_budget->Spend(1, 0) )
        return out;
    if ( !followTop && KindOf(dir) != K_DIR )
        return out;     // never into a link
    DIR *d = opendir(dir.c_str());
    if ( !d )
        return out;
    while ( struct dirent *e = readdir(d) )
    {
        const std::string n = e->d_name;
        if ( n == "." || n == ".." )
            continue;
        if ( s_budget && !s_budget->Spend(0, 1) )
            break;
        if ( out.size() >= 20000 )
            break;      // no game folder has this many entries in one place
        Entry en;
        en.name = n;
        en.kind = KindOf(Join(dir, n));
        en.dir = en.kind == K_DIR;
        out.push_back(en);
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) { return Lower(a.name) < Lower(b.name); });
    return out;
}

static const int64_t kMaxFile = 32 * 1024 * 1024;       // no save file of the game comes near this
static const int64_t kMaxProfile = 512 * 1024 * 1024;   // a whole profile (the biggest seen: about 30 MB)

// the whole regular file, or false (missing, a link, not a regular file, unreadable, too big). The file is opened
// without following a link and checked on the open handle, so it cannot be swapped between the check and the read.
static bool ReadAll(const std::string &path, std::string *out)
{
    out->clear();
    int64_t size = 0;
    if ( KindOf(path, nullptr, &size) != K_FILE || size > kMaxFile )
        return false;
#if SI_WIN
    FILE *f = fopen(path.c_str(), "rb");
    if ( !f )
        return false;
    struct stat st;
    if ( fstat(_fileno(f), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > kMaxFile )
    {
        fclose(f);
        return false;
    }
#else
    int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if ( fd < 0 )
        return false;
    struct stat st;
    if ( fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > kMaxFile )
    {
        close(fd);
        return false;
    }
    FILE *f = fdopen(fd, "rb");
    if ( !f )
    {
        close(fd);
        return false;
    }
#endif
    char buf[65536];
    size_t n;
    bool ok = true;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 )
    {
        out->append(buf, n);
        if ( (int64_t)out->size() > kMaxFile )
        {
            ok = false;
            break;
        }
    }
    if ( ferror(f) )
        ok = false;
    fclose(f);
    return ok;
}

// a whole number as the game's parser reads it (std::stol, base 0): sign, digits / 0x...
static bool Int(const std::string &s, long *v)
{
    if ( s.empty() || s.size() > 12 )
        return false;
    char *end = nullptr;
    errno = 0;
    const long r = strtol(s.c_str(), &end, 0);
    if ( errno || !end || *end )
        return false;
    *v = r;
    return true;
}

// a line as the game's script parser splits it (def_parser.cpp ParseNextLine): ";#!" hides a line from
// 1998 readers and is read by ours; ";" starts a comment; words are split at '=', space and tab
static std::vector<std::string> Words(std::string line)
{
    const size_t hid = line.find(";#!");
    if ( hid != std::string::npos )
        line = line.substr(hid + 3);
    const size_t cut = line.find_first_of(";\n\r");
    if ( cut != std::string::npos )
        line.erase(cut);
    std::vector<std::string> w;
    size_t p = 0;
    while ( p < line.size() )
    {
        const size_t a = line.find_first_not_of("= \t", p);
        if ( a == std::string::npos )
            break;
        const size_t b = line.find_first_of("= \t", a);
        w.push_back(line.substr(a, b == std::string::npos ? std::string::npos : b - a));
        p = b == std::string::npos ? line.size() : b;
    }
    return w;
}

static bool LooksBinary(const std::string &text)
{
    if ( text.find('\0') != std::string::npos )
        return true;
    size_t ctl = 0;
    const size_t n = std::min<size_t>(text.size(), 65536);
    for (size_t i = 0; i < n; i++)
    {
        const unsigned char c = (unsigned char)text[i];
        if ( c < 32 && c != '\n' && c != '\r' && c != '\t' )
            ctl++;
    }
    return ctl > n / 100 + 2;
}

// ---------------------------------------------------------------- what a profile says

Campaign CampaignOfSaveFolder(const std::string &folderName)
{
    const std::string n = Lower(folderName);
    if ( n == "ghorsave" )
        return CAMPAIGN_GHOR;
    if ( n == "taersave" )
        return CAMPAIGN_TAER;
    return CAMPAIGN_BASE;
}

// the profile scopes the game reads (yw.cpp AddSettingsParsers) and the highest id each one takes
struct ScopeKind
{
    const char *word;
    long maxId;     // -1: no id
};
static const ScopeKind kScopes[] = {
    {"new_user", -1}, {"new_input", -1}, {"new_video", -1}, {"new_sound", -1}, {"new_shell", -1},
    {"begin_levelstatus", 255},          // MapRegions[256]
    {"begin_buddy", -1},
    {"new_vehicle", 255}, {"modify_vehicle", 255},       // NUM_VHCL_PROTO 256
    {"new_weapon", 127}, {"modify_weapon", 127},         // NUM_WEAPON_PROTO 128
    {"new_building", 127}, {"modify_building", 127},     // NUM_BUILD_PROTO 128
};

UserSummary ReadUserText(const std::string &text)
{
    UserSummary s;
    if ( text.empty() )
    {
        s.why = "empty";
        return s;
    }
    if ( LooksBinary(text) )
    {
        s.why = "not a text file";
        return s;
    }

    const ScopeKind *scope = nullptr;
    long scopeId = 0;
    bool sawUser = false, sawPlayer = false;
    size_t lineNo = 0;
    for (size_t pos = 0; pos <= text.size(); )
    {
        size_t nl = text.find('\n', pos);
        const std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
        lineNo++;
        const std::vector<std::string> w = Words(line);
        if ( w.empty() )
            continue;
        if ( line.size() > 4096 )
        {
            s.why = "line " + std::to_string(lineNo) + " is too long";
            return s;
        }

        if ( !scope )
        {
            // the profile reader would read an included file with the same handlers: an imported profile is
            // refused instead, so everything the game will read for it is what was checked here
            if ( IEq(w[0], "include") )
            {
                s.why = "line " + std::to_string(lineNo) + ": an included file";
                return s;
            }
            for (const ScopeKind &k : kScopes)
                if ( IEq(w[0], k.word) )
                    scope = &k;
            if ( !scope )
                continue;   // the game skips words outside a scope
            scopeId = 0;
            if ( scope->maxId >= 0 && (w.size() < 2 || !Int(w[1], &scopeId) || scopeId < 0 || scopeId > scope->maxId) )
            {
                s.why = "line " + std::to_string(lineNo) + ": " + w[0] + " with a bad number";
                return s;
            }
            if ( IEq(w[0], "new_user") )
                sawUser = true;
            continue;
        }

        if ( IEq(w[0], "end") )
        {
            scope = nullptr;
            continue;
        }

        if ( IEq(scope->word, "new_user") && IEq(w[0], "playerstatus") )
        {
            // "<slot>_<destroyed>_<by player>_<play time>_<sectors>_<score>_<power>_<upgrades>"
            const std::string v = w.size() > 1 ? w[1] : std::string();
            std::vector<long> f;
            size_t a = 0;
            while ( a <= v.size() )
            {
                const size_t b = v.find('_', a);
                long x = 0;
                if ( !Int(v.substr(a, b == std::string::npos ? std::string::npos : b - a), &x) )
                {
                    s.why = "line " + std::to_string(lineNo) + ": bad playerstatus";
                    return s;
                }
                f.push_back(x);
                if ( b == std::string::npos )
                    break;
                a = b + 1;
            }
            if ( f.empty() || f[0] < 0 || f[0] > 7 )
            {
                s.why = "line " + std::to_string(lineNo) + ": playerstatus for a slot outside 0..7";
                return s;
            }
            for (size_t i = 1; i < f.size(); i++)
                if ( f[i] != 0 )
                    s.progress = true;
            if ( f[0] == 1 && f.size() > 3 && f[3] > 0 )
                s.playTicks = (uint32_t)f[3];
            sawPlayer = true;
        }
        else if ( IEq(scope->word, "begin_levelstatus") && IEq(w[0], "status") )
        {
            long st = 0;
            if ( w.size() > 1 && Int(w[1], &st) && st == 3 )
            {
                s.won++;
                s.progress = true;
            }
        }
    }

    if ( scope )
    {
        s.why = std::string("ends inside ") + scope->word + " (no \"end\")";
        return s;
    }
    if ( !sawUser || !sawPlayer )
    {
        s.why = "no player section (new_user with playerstatus)";
        return s;
    }
    s.valid = true;
    return s;
}

// ---- mission files (.sgm .rst .fin): what the game's loader (LoadGame: no included files, unknown words and
// unreadable numbers refused) needs from them, checked without the game. The loader checks the rest against the
// level itself (map sizes) and refuses a file it cannot use; this check keeps such files out of an import.

struct SaveScope
{
    const char *word;
    long maxId;     // -1: no id after the word
};
static const SaveScope kSaveScopes[] = {
    {"new_user", -1}, {"begin_robo", 255}, {"begin_commander", 255}, {"begin_slave", 255}, {"begin_wunderinfo", -1},
    {"new_vehicle", 255}, {"modify_vehicle", 255}, {"new_weapon", 127}, {"modify_weapon", 127},
    {"new_building", 127}, {"modify_building", 127}, {"begin_extraviewer", -1}, {"begin_kwfactor", -1},
    {"begin_globals", -1}, {"begin_ownermap", -1}, {"begin_buildingmap", -1}, {"begin_energymap", -1},
    {"begin_levelnum", -1}, {"begin_levelstatus", 255}, {"begin_history", -1}, {"begin_masks", -1},
    {"begin_superbomb", -1},
};

static bool HexByte(const std::string &t, long *v)
{
    if ( t.empty() || t.size() > 2 )
        return false;
    char *e = nullptr;
    *v = strtol(t.c_str(), &e, 16);
    return e && !*e;
}

// "<w> <h>" and h rows of at least w hex bytes, from line i on; returns the next line index or -1
static long ReadPlane(const std::vector<std::string> &lines, size_t i, long maxW, long maxH, long *w, long *h, long maxValue,
                      std::string *why)
{
    if ( i >= lines.size() )
    {
        *why = "a map ends at the end of the file";
        return -1;
    }
    std::vector<std::string> d = Words(lines[i]);
    if ( d.size() < 2 || !Int(d[0], w) || !Int(d[1], h) || *w < 1 || *h < 1 || *w > maxW || *h > maxH )
    {
        *why = "a map with a bad size";
        return -1;
    }
    for (long r = 0; r < *h; r++)
    {
        if ( i + 1 + r >= lines.size() )
        {
            *why = "a map cut off";
            return -1;
        }
        std::vector<std::string> row = Words(lines[i + 1 + r]);
        if ( (long)row.size() < *w )
        {
            *why = "a map row cut off";
            return -1;
        }
        for (long c = 0; c < *w; c++)
        {
            long v = 0;
            if ( !HexByte(row[c], &v) || v > maxValue )
            {
                *why = "a map with a bad value";
                return -1;
            }
        }
    }
    return (long)(i + 1 + *h);
}

MissionCheck CheckMission(const std::string &text)
{
    MissionCheck m;
    if ( text.size() < 32 || LooksBinary(text) )
    {
        m.why = "empty, tiny or not text";
        return m;
    }
    // the game writes saved games as plain printable ASCII (every real one seen); any other byte is damage
    for (unsigned char c : text)
        if ( (c < 32 && c != '\t' && c != '\n' && c != '\r') || c > 126 )
        {
            m.why = "a byte that is no plain text";
            return m;
        }
    std::vector<std::string> lines;
    for (size_t pos = 0; pos <= text.size(); )
    {
        size_t nl = text.find('\n', pos);
        lines.push_back(text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
    }

    const SaveScope *scope = nullptr;
    long level = -1, ownW = -1, ownH = -1, bldW = -1, bldH = -1, nrgW = -1, nrgH = -1;
    bool robo = false, commander = false, userRobo = false;
    for (size_t i = 0; i < lines.size(); i++)
    {
        const std::vector<std::string> w = Words(lines[i]);
        if ( w.empty() )
            continue;
        const std::string at = " (line " + std::to_string(i + 1) + ")";
        if ( lines[i].size() > 65536 )
        {
            m.why = "a line too long" + at;
            return m;
        }
        if ( !scope )
        {
            if ( IEq(w[0], "include") )
            {
                m.why = "an included file" + at;
                return m;
            }
            for (const SaveScope &k : kSaveScopes)
                if ( IEq(w[0], k.word) )
                    scope = &k;
            if ( !scope )
            {
                m.why = "an unknown word outside a section: " + w[0] + at;
                return m;
            }
            long id = 0;
            if ( scope->maxId >= 0 && (w.size() < 2 || !Int(w[1], &id) || id < 0 || id > scope->maxId) )
            {
                m.why = std::string(scope->word) + " with a bad number" + at;
                return m;
            }
            const std::string sw = scope->word;
            if ( sw == "begin_robo" )
                robo = true, commander = false;
            else if ( sw == "begin_commander" )
            {
                if ( !robo )
                {
                    m.why = "a squad before any Host Station" + at;
                    return m;
                }
                commander = true;
            }
            else if ( sw == "begin_slave" && !commander )
            {
                m.why = "a unit before any squad leader" + at;
                return m;
            }
            // the map sections: the size line and the rows follow the opening word
            if ( sw == "begin_ownermap" || sw == "begin_buildingmap" || sw == "begin_energymap" )
            {
                long pw = 0, ph = 0;
                const bool nrg = sw == "begin_energymap";
                const long next = ReadPlane(lines, i + 1, nrg ? 256 * 9 : 256, nrg ? 256 * 9 : 256, &pw, &ph,
                                            sw == "begin_ownermap" ? 7 : 255, &m.why);
                if ( next < 0 )
                {
                    m.why += at;
                    return m;
                }
                if ( sw == "begin_ownermap" ) ownW = pw, ownH = ph;
                else if ( sw == "begin_buildingmap" ) bldW = pw, bldH = ph;
                else nrgW = pw, nrgH = ph;
                i = next - 1;
            }
            continue;
        }

        if ( IEq(w[0], "end") )
        {
            scope = nullptr;
            continue;
        }
        long v = 0;
        const std::string sw = scope->word;
        // a value that starts like a number is numbers only ("12", "-3.5", "1_2_3.25"): the loader refuses
        // anything else in it
        if ( w.size() > 1 && (isdigit((unsigned char)w[1][0]) || (w[1][0] == '-' && w[1].size() > 1)) )
        {
            for (size_t k = 1; k < w.size(); k++)
            {
                size_t a = 0;
                while ( a <= w[k].size() )
                {
                    const size_t b = w[k].find('_', a);
                    const std::string t = w[k].substr(a, b == std::string::npos ? std::string::npos : b - a);
                    char *e = nullptr;
                    if ( t.empty() || (strtod(t.c_str(), &e), !e || *e) )
                    {
                        m.why = "a damaged number" + at;
                        return m;
                    }
                    if ( b == std::string::npos )
                        break;
                    a = b + 1;
                }
            }
        }
        if ( sw == "begin_levelnum" && IEq(w[0], "levelnum") )
        {
            if ( w.size() < 2 || !Int(w[1], &level) || level < 1 || level > 255 )
            {
                m.why = "a bad level number" + at;
                return m;
            }
        }
        else if ( sw == "begin_history" && IEq(w[0], "history_buffer") )
        {
            long hw = 0, hh = 0;
            const long next = ReadPlane(lines, i + 1, 4096, 65536, &hw, &hh, 255, &m.why);
            if ( next < 0 )
            {
                m.why += " (history)" + at;
                return m;
            }
            i = next - 1;
        }
        else if ( (sw == "begin_robo" || sw == "begin_commander" || sw == "begin_slave") )
        {
            const std::string k = Lower(w[0]);
            const std::string val = w.size() > 1 ? w[1] : std::string();
            if ( k == "owner" || k == "killerowner" )
            {
                if ( !Int(val, &v) || v < 0 || v > 7 )
                {
                    m.why = "an owner outside 0..7" + at;
                    return m;
                }
            }
            else if ( k == "is_user_robo" && sw == "begin_robo" && IEq(val, "yes") )
                userRobo = true;
            else if ( k == "num_wp" || k == "count_wp" )
            {
                if ( !Int(val, &v) || v < 0 || v > 32 )
                {
                    m.why = "a bad waypoint count" + at;
                    return m;
                }
            }
            else if ( k == "waypoint" )
            {
                std::string first = val.substr(0, val.find('_'));
                if ( !Int(first, &v) || v < 0 || v > 31 )
                {
                    m.why = "a bad waypoint" + at;
                    return m;
                }
            }
        }
        else if ( (sw == "new_vehicle" || sw == "modify_vehicle" || sw == "new_weapon" || sw == "modify_weapon" ||
                   sw == "new_building" || sw == "modify_building") )
        {
            const std::string k = Lower(w[0]);
            const std::string val = w.size() > 1 ? w[1] : std::string();
            if ( (k == "enable" || k == "disable") && (!Int(val, &v) || v < 0 || v > 31) )
            {
                m.why = "a bad owner in " + sw + at;
                return m;
            }
            if ( (k == "weapon" || k == "mgun") && sw.find("vehicle") != std::string::npos && (!Int(val, &v) || v < -1 || v > 127) )
            {
                m.why = "a bad weapon in " + sw + at;
                return m;
            }
        }
    }
    if ( scope )
    {
        m.why = std::string("ends inside ") + scope->word;
        return m;
    }
    if ( level < 1 )
    {
        m.why = "no level number";
        return m;
    }
    if ( !userRobo )
    {
        m.why = "no Host Station for the player";
        return m;
    }
    if ( ownW < 0 || bldW < 0 )
    {
        m.why = "no owner or building map";
        return m;
    }
    if ( ownW != bldW || ownH != bldH || (nrgW >= 0 && nrgW * nrgH < ownW * ownH * 9) )
    {
        m.why = "the maps do not match each other";
        return m;
    }
    m.level = (int)level;
    return m;
}

int SaveFileLevel(const std::string &text)
{
    return CheckMission(text).level;
}

bool IsMissionFile(const std::string &name)
{
    return EndsWithI(name, ".sgm") || EndsWithI(name, ".rst") || EndsWithI(name, ".fin");
}

bool IsProfileFile(const std::string &name)
{
    // plain ASCII names only (the game writes nothing else): no two copied names can be the same file after
    // Unicode normalisation on the destination disk
    if ( name.empty() || name.size() > 64 )
        return false;
    for (char c : name)
        if ( (unsigned char)c < 33 || (unsigned char)c > 126 )
            return false;
    if ( IEq(name, "user.txt") || IEq(name, "sgisold.txt") || IEq(name, "resfit.txt") || IEq(name, "wintip.txt") ||
         IEq(name, KeysAnswer::kFile) )
        return true;
    return SaveSafety::IsSaveFileName(name);
}

// ---------------------------------------------------------------- finding profiles

static void CheckProfile(Found &f, Campaign current)
{
    // the folder's files, once: links are never read or copied; two names that are the same file on a Mac or
    // Windows disk (user.txt / USER.TXT on a case-sensitive source) make the profile ambiguous: refused
    const std::vector<Entry> entries = List(f.dir);
    std::set<std::string> folded;
    std::string userName;
    for (const Entry &e : entries)
    {
        if ( !IsProfileFile(e.name) )
            continue;
        if ( !folded.insert(Lower(e.name)).second )
        {
            f.problem = P_DAMAGED;
            f.user.why = "two files named " + e.name + " (in different case)";
            return;
        }
        if ( IEq(e.name, "user.txt") )
            userName = e.name;
    }

    std::string text;
    int64_t t = 0;
    if ( userName.empty() || !IsFile(Join(f.dir, userName), &t) || !ReadAll(Join(f.dir, userName), &text) )
    {
        f.problem = P_NO_USER_FILE;
        f.user.why = "user.txt cannot be read (missing, a link or too big)";
        return;
    }
    f.userFile = userName;
    f.user = ReadUserText(text);
    f.date = t;
    if ( !f.user.valid )
    {
        f.problem = P_DAMAGED;
        return;
    }
    int64_t total = 0;
    for (const Entry &e : entries)
    {
        if ( !IsProfileFile(e.name) )
            continue;
        if ( e.kind != K_FILE )
        {
            if ( e.kind == K_LINK )
                f.leftOut.push_back(e.name);    // a link: never followed
            continue;
        }
        const std::string p = Join(f.dir, e.name);
        int64_t mt = 0, size = 0;
        if ( !IsFile(p, &mt, &size) )
            continue;
        if ( size > kMaxFile || total + size > kMaxProfile )
        {
            f.leftOut.push_back(e.name);
            continue;
        }
        if ( IsMissionFile(e.name) )
        {
            std::string body;
            if ( !ReadAll(p, &body) || CheckMission(body).level < 0 )
            {
                f.leftOut.push_back(e.name);
                continue;
            }
            if ( IEq(e.name, "0.sgm") )
                f.missionSave = true;
        }
        total += size;
        f.files.push_back(e.name);
        if ( mt > f.date )
            f.date = mt;
    }
    if ( f.campaign != current )
        f.problem = P_OTHER_CAMPAIGN;
}

static void AddProfile(std::vector<Found> &out, std::set<std::string> &seen, const std::string &dir, Campaign c, Campaign current)
{
    std::string key = dir;
    while ( key.size() > 1 && (key.back() == '/' || key.back() == '\\') )
        key.pop_back();
    if ( !seen.insert(Lower(key)).second )
        return;
    Found f;
    f.name = BaseName(key);
    f.dir = key;
    f.campaign = c;
    CheckProfile(f, current);
    out.push_back(f);
}

static bool IsProfileDir(const std::string &dir)
{
    return IsFile(Join(dir, "user.txt"));
}

// the profiles in one save folder
static int ScanSaveFolder(std::vector<Found> &out, std::set<std::string> &seen, const std::string &dir, Campaign current)
{
    const Campaign c = CampaignOfSaveFolder(BaseName(dir));
    int n = 0;
    for (const Entry &e : List(dir))
        if ( e.dir && !IsWorkFolderName(e.name) && IsProfileDir(Join(dir, e.name)) )
        {
            AddProfile(out, seen, Join(dir, e.name), c, current);
            n++;
        }
    return n;
}

static bool IsSaveFolderName(const std::string &n)
{
    return IEq(n, "save") || IEq(n, "ghorsave") || IEq(n, "taersave");
}

// save folders named as the game names them, right in `dir` or in its "game" folder (UA Reforged's data
// folder: <data>/game/SAVE)
static int ScanGameFolder(std::vector<Found> &out, std::set<std::string> &seen, const std::string &dir, Campaign current)
{
    int n = 0;
    for (const Entry &e : List(dir))
    {
        if ( !e.dir )
            continue;
        if ( IsSaveFolderName(e.name) )
            n += ScanSaveFolder(out, seen, Join(dir, e.name), current);
        else if ( IEq(e.name, "game") )
            for (const Entry &g : List(Join(dir, e.name)))
                if ( g.dir && IsSaveFolderName(g.name) )
                    n += ScanSaveFolder(out, seen, Join(Join(dir, e.name), g.name), current);
    }
    return n;
}

// a few levels down, for a folder that holds the game folder (bounded: a big disk is not walked)
static int Search(std::vector<Found> &out, std::set<std::string> &seen, const std::string &dir, Campaign current,
                  int depth, int *budget)
{
    if ( depth <= 0 || *budget <= 0 )
        return 0;
    int n = 0;
    for (const Entry &e : List(dir))
    {
        if ( !e.dir || e.name[0] == '.' || --*budget <= 0 )
            continue;
        const std::string sub = Join(dir, e.name);
        if ( IsSaveFolderName(e.name) )
            n += ScanSaveFolder(out, seen, sub, current);
        else
            n += Search(out, seen, sub, current, depth - 1, budget);
    }
    return n;
}

// the folder's real path (links resolved: the picked folder may be one); unchanged on Windows and on failure
static std::string Real(const std::string &p)
{
#if SI_WIN
    return p;
#else
    char buf[PATH_MAX];
    if ( realpath(p.c_str(), buf) )
        return buf;
    return p;
#endif
}

static void FindIn(std::vector<Found> &out, std::set<std::string> &seen, const std::string &pickedIn, Campaign current)
{
    if ( !IsDirFollow(pickedIn) )
        return;
    const std::string picked = Real(pickedIn);
    if ( !IsDir(picked) )
        return;     // Windows: a picked junction is not followed
    if ( IsProfileDir(picked) )
    {
        AddProfile(out, seen, picked, CampaignOfSaveFolder(BaseName(Parent(picked))), current);
        return;
    }
    if ( ScanGameFolder(out, seen, picked, current) )
        return;
    if ( ScanSaveFolder(out, seen, picked, current) )
        return;
    int budget = 2000;
    Search(out, seen, picked, current, 3, &budget);
}

static bool s_lastFindCut = false;
bool LastFindCut() { return s_lastFindCut; }

std::vector<Found> Find(const std::string &picked, Campaign current, const std::vector<std::string> &extraRoots)
{
    // one look does a bounded amount of work (a whole disk, a slow share): folders, entries, about 5 seconds
    Budget budget;
    budget.until = clock() + 5 * CLOCKS_PER_SEC;
    s_budget = &budget;
    std::vector<Found> out;
    std::set<std::string> seen;
    FindIn(out, seen, picked, current);
    for (const std::string &r : extraRoots)
        if ( !r.empty() )
            FindIn(out, seen, r, current);
    s_budget = nullptr;
    s_lastFindCut = budget.exhausted;
    if ( out.size() > 500 )
    {
        out.resize(500);
        s_lastFindCut = true;
    }
    return out;
}

std::string VirtualStoreFor(const std::string &path, const std::string &localAppData)
{
    if ( path.size() < 4 || localAppData.empty() || path[1] != ':' || (path[2] != '\\' && path[2] != '/') )
        return "";
    std::string rest = path.substr(3);
    for (char &c : rest)
        if ( c == '/' )
            c = '\\';
    const std::string first = Lower(rest.substr(0, rest.find('\\')));
    if ( first != "program files" && first != "program files (x86)" )
        return "";
    std::string base = localAppData;
    while ( !base.empty() && (base.back() == '\\' || base.back() == '/') )
        base.pop_back();
    return base + "\\VirtualStore\\" + rest;
}

// ---------------------------------------------------------------- names

std::string SafeName(const std::string &name)
{
    std::string s;
    for (char ch : name)
    {
        const unsigned char c = (unsigned char)ch;
        if ( c < 32 || c == 127 || strchr("/\\:*?\"<>|", ch) )
            continue;
        s += ch;
    }
    const size_t a = s.find_first_not_of(" .");
    if ( a == std::string::npos )
        return "IMPORTED";
    s = s.substr(a);
    // at most 32 bytes, never cut inside a UTF-8 character
    if ( s.size() > 32 )
    {
        size_t cut = 32;
        while ( cut > 0 && ((unsigned char)s[cut] & 0xC0) == 0x80 )
            cut--;
        s.erase(cut);
    }
    while ( !s.empty() && (s.back() == ' ' || s.back() == '.') )
        s.pop_back();   // Windows drops trailing dots and spaces from folder names
    if ( s.empty() || s == "." || s == ".." )
        return "IMPORTED";
    // Windows device names are no folder names there (CON, PRN, AUX, NUL, COM1..9, LPT1..9, also with an extension)
    const std::string stem = Lower(s.substr(0, s.find('.')));
    static const char *kDevices[] = {"con", "prn", "aux", "nul"};
    bool device = false;
    for (const char *d : kDevices)
        device = device || stem == d;
    if ( stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '1' && stem[3] <= '9' )
        device = true;
    if ( device )
        s = "_" + s;
    return s;
}

std::string FreeName(const std::string &wanted, const std::vector<std::string> &taken)
{
    auto isTaken = [&](const std::string &n) {
        for (const std::string &t : taken)
            if ( IEq(t, n) )
                return true;
        return false;
    };
    if ( !isTaken(wanted) )
        return wanted;
    for (int i = 2; i < 10000; i++)
    {
        const std::string suffix = " " + std::to_string(i);
        std::string base = wanted;
        if ( base.size() + suffix.size() > 32 )
        {
            size_t cut = 32 - suffix.size();
            while ( cut > 0 && ((unsigned char)base[cut] & 0xC0) == 0x80 )
                cut--;
            base.erase(cut);
            while ( !base.empty() && base.back() == ' ' )
                base.pop_back();
        }
        if ( !isTaken(base + suffix) )
            return base + suffix;
    }
    return wanted + " " + std::to_string(rand());
}

static const char kWorkPrefix[] = ".ua-import-";

bool IsWorkFolderName(const std::string &name)
{
    return name.compare(0, sizeof(kWorkPrefix) - 1, kWorkPrefix) == 0;
}

std::vector<std::string> FolderNames(const std::string &saveDir)
{
    std::vector<std::string> n;
    for (const Entry &e : List(Real(saveDir)))
        if ( !IsWorkFolderName(e.name) )
            n.push_back(e.name);    // every name is taken, folders, files and links alike
    return n;
}

// ---------------------------------------------------------------- copying

static int MakeDir(const std::string &p)
{
#if SI_WIN
    return _mkdir(p.c_str());
#else
    return mkdir(p.c_str(), 0755);
#endif
}

static long ThisPid()
{
#if SI_WIN
    return (long)_getpid();
#else
    return (long)getpid();
#endif
}

// a process with this id runs (a work folder of a live import of another copy of the game is never touched)
static bool PidAlive(long pid)
{
    if ( pid <= 0 )
        return false;
    if ( pid == ThisPid() )
        return true;
#if SI_WIN
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
    if ( !h )
        return GetLastError() == ERROR_ACCESS_DENIED;
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    CloseHandle(h);
    return alive;
#else
    return kill((pid_t)pid, 0) == 0 || errno == EPERM;
#endif
}

// Remove one work folder of an import, and only that: `name` is a direct entry of the save folder with the work
// prefix. A link with that name is removed as a link (its target is never touched); a real folder is emptied
// without following any link inside it (links are removed as links), checking at every level that its real path
// is still inside the work folder. Any check failing removes nothing more.
static bool RemoveInside(const std::string &dir, const std::string &realDir)
{
    for (const Entry &e : List(dir))
    {
        const std::string p = Join(dir, e.name);
        if ( e.kind == K_DIR )
        {
            const std::string rp = Real(p);
#if !SI_WIN
            if ( rp != Join(realDir, e.name) )
                return false;   // moved or swapped meanwhile: stop
#endif
            if ( !RemoveInside(p, rp) )
                return false;
#if SI_WIN
            if ( !RemoveDirectoryA(p.c_str()) )
                return false;
#else
            if ( rmdir(p.c_str()) != 0 )
                return false;
#endif
        }
        else
        {
#if SI_WIN
            // a junction / reparse point is removed as itself (RemoveDirectory on it deletes the link only)
            if ( e.kind == K_LINK && (GetFileAttributesA(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY) )
            {
                if ( !RemoveDirectoryA(p.c_str()) )
                    return false;
                continue;
            }
            if ( !DeleteFileA(p.c_str()) )
                return false;
#else
            if ( unlink(p.c_str()) != 0 )   // unlink never follows a link
                return false;
#endif
        }
    }
    return true;
}

static bool RemoveWork(const std::string &saveReal, const std::string &name)
{
    if ( !IsWorkFolderName(name) || name.find_first_of("/\\") != std::string::npos )
        return false;
    const std::string p = Join(saveReal, name);
    const Kind k = KindOf(p);
    if ( k == K_LINK )
    {
#if SI_WIN
        if ( GetFileAttributesA(p.c_str()) & FILE_ATTRIBUTE_DIRECTORY )
            return RemoveDirectoryA(p.c_str()) != 0;
        return DeleteFileA(p.c_str()) != 0;
#else
        return unlink(p.c_str()) == 0;
#endif
    }
    if ( k != K_DIR )
        return false;
#if !SI_WIN
    if ( Real(p) != p )
        return false;   // not where it should be: nothing is removed
#endif
    if ( !RemoveInside(p, p) )
        return false;
#if SI_WIN
    return RemoveDirectoryA(p.c_str()) != 0;
#else
    return rmdir(p.c_str()) == 0;
#endif
}

void CleanWorkFolders(const std::string &saveDir)
{
    const std::string saveReal = Real(saveDir);
    for (const Entry &e : List(saveReal))
    {
        if ( !IsWorkFolderName(e.name) )
            continue;
        // ".ua-import-<pid>-<n>": only the leftovers of a process that is gone (a live import keeps its folder)
        const long pid = atol(e.name.c_str() + sizeof(kWorkPrefix) - 1);
        if ( pid <= 0 || PidAlive(pid) )
            continue;
        RemoveWork(saveReal, e.name);
    }
}

static bool s_failRename = false;
void SetTestFailRename(bool fail) { s_failRename = fail; }
static void (*s_testHook)(const std::string &work, int filesWritten) = nullptr;
void SetTestHook(void (*hook)(const std::string &work, int filesWritten)) { s_testHook = hook; }

// the work folder is still the one this import made (not swapped for a link or another folder)
struct WorkId
{
    std::string path;
#if !SI_WIN
    dev_t dev = 0;
    ino_t ino = 0;
#endif
    bool Take()
    {
#if SI_WIN
        return KindOf(path) == K_DIR;
#else
        struct stat st;
        if ( lstat(path.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) )
            return false;
        dev = st.st_dev;
        ino = st.st_ino;
        return true;
#endif
    }
    bool Same() const
    {
#if SI_WIN
        return KindOf(path) == K_DIR;
#else
        struct stat st;
        return lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_dev == dev && st.st_ino == ino;
#endif
    }
};

// put the finished copy in place under `to` in one step; never over anything that exists
static bool PlaceDir(const std::string &from, const std::string &to, int *err)
{
    if ( s_failRename )
    {
        *err = EIO;
        return false;
    }
    if ( KindOf(to) != K_NONE )
    {
        *err = EEXIST;
        return false;
    }
#if SI_WIN
    if ( !MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH) )
    {
        *err = (int)GetLastError();
        return false;
    }
    return true;
#elif defined(__APPLE__)
    if ( renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) != 0 )
    {
        *err = errno;
        return false;
    }
    return true;
#else
#if defined(__linux__) && defined(SYS_renameat2)
    // atomic and never over an existing name (RENAME_NOREPLACE)
    if ( syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), 1u) == 0 )
        return true;
    if ( errno != ENOSYS && errno != EINVAL )
    {
        *err = errno;
        return false;
    }
#endif
    if ( rename(from.c_str(), to.c_str()) != 0 )
    {
        *err = errno;
        return false;
    }
    return true;
#endif
}

static void SyncDir(const std::string &dir)
{
#if !SI_WIN
    int fd = open(dir.c_str(), O_RDONLY);
    if ( fd >= 0 )
    {
        fsync(fd);
        close(fd);
    }
#else
    (void)dir;
#endif
}

static bool IsMarkerFile(const std::string &name)
{
    return IEq(name, "sgisold.txt") || IEq(name, "resfit.txt") || IEq(name, "wintip.txt");
}

// a new empty file in the work folder (a marker), never through a link
static bool CreateEmpty(const std::string &path)
{
#if SI_WIN
    FILE *e = fopen(path.c_str(), "wbx");
    return e && fclose(e) == 0;
#else
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if ( fd < 0 )
        return false;
    return close(fd) == 0;
#endif
}

Result Import(const Found &f, const std::string &saveDir, const std::vector<std::string> &taken)
{
    Result r;
    if ( f.problem != P_NONE )
    {
        r.why = "the profile did not pass the check";
        return r;
    }
    const std::string saveReal = Real(saveDir);
    if ( !IsDir(saveReal) )
    {
        r.why = "the save folder is not there";
        return r;
    }

    // the private work folder, unique to this import
    static int counter = 0;
    WorkId work;
    std::string workName;
    for (int i = 0; i < 100; i++)
    {
        workName = std::string(kWorkPrefix) + std::to_string(ThisPid()) + "-" + std::to_string(++counter);
        work.path = Join(saveReal, workName);
        if ( MakeDir(work.path) == 0 )
            break;
        if ( errno != EEXIST )
        {
            r.stage = SaveSafety::WS_TEMP_FAILED;
            r.err = errno;
            r.why = "could not create a folder in the save folder";
            return r;
        }
        work.path.clear();
    }
    if ( work.path.empty() || !work.Take() )
    {
        r.stage = SaveSafety::WS_TEMP_FAILED;
        r.err = EEXIST;
        r.why = "could not create a work folder";
        if ( !work.path.empty() )
            RemoveWork(saveReal, workName);
        return r;
    }
    auto fail = [&](int stage, int err, const std::string &why) {
        r.ok = false;
        r.stage = stage;
        r.err = err;
        r.why = why;
        RemoveWork(saveReal, workName);     // only the work folder (a swapped one: the link itself)
        return r;
    };

    // Each file: read once from the source, checked IN MEMORY, written to the work folder with the save helper,
    // read back and compared. What is published is exactly what was checked; the source is not read again.
    std::vector<std::string> order;
    order.push_back(f.userFile.empty() ? std::string("user.txt") : f.userFile);
    for (const std::string &n : f.files)
        if ( !IEq(n, order[0]) )
            order.push_back(n);
    int written = 0;
    int64_t total = 0;
    for (const std::string &name : order)
    {
        const bool isUser = IEq(name, "user.txt");
        std::string data;
        if ( !ReadAll(Join(f.dir, name), &data) )
        {
            if ( isUser )
                return fail(-1, 0, "user.txt could not be read (gone, a link or too big)");
            r.leftOut.push_back(name);      // gone or changed into something else meanwhile
            continue;
        }
        total += (int64_t)data.size();
        if ( total > kMaxProfile )
            return fail(-1, 0, "the profile is too big");
        if ( isUser )
        {
            const UserSummary u = ReadUserText(data);
            if ( !u.valid )
                return fail(-1, 0, "user.txt changed since it was looked at and is not valid now (" + u.why + ")");
        }
        else if ( IsMissionFile(name) && CheckMission(data).level < 0 )
        {
            r.leftOut.push_back(name);      // damaged now (changed since it was looked at)
            continue;
        }
        else if ( data.empty() && !IsMarkerFile(name) )
        {
            r.leftOut.push_back(name);
            continue;
        }
        if ( !work.Same() )
            return fail(SaveSafety::WS_TEMP_FAILED, EXDEV, "the work folder was changed by something else");
        const std::string to = Join(work.path, isUser ? std::string("user.txt") : name);
        if ( data.empty() )
        {
            if ( !CreateEmpty(to) )
                return fail(SaveSafety::WS_TEMP_FAILED, errno, "could not create " + name);
        }
        else
        {
            const SaveSafety::WriteResult w = SaveSafety::WriteSaveEx(to, data);
            if ( !w.Ok() )
                return fail(w.stage, w.err, std::string("could not write ") + name + ": " + SaveSafety::StageName(w.stage));
        }
        std::string back;
        if ( !work.Same() || (!data.empty() && (!ReadAll(to, &back) || back != data)) )
            return fail(SaveSafety::WS_WRITE, EIO, "the copy of " + name + " is not what was checked");
        written++;
        if ( s_testHook )
            s_testHook(work.path, written);
    }

    // an imported profile is never asked the title's keys question (src/keys_answer.h): "keys = imported", unless
    // the copy that was written holds a real answer (a missing, empty, damaged or "pending" file is replaced)
    {
        std::string copied;
        const bool hasAnswer = ReadAll(Join(work.path, KeysAnswer::kFile), &copied) && KeysAnswer::IsAnswer(KeysAnswer::Parse(copied));
        if ( !hasAnswer )
        {
            const std::string to = Join(work.path, KeysAnswer::kFile);
            const SaveSafety::WriteResult w = SaveSafety::WriteSaveEx(to, KeysAnswer::Serialize(KeysAnswer::IMPORTED));
            if ( !w.Ok() )
                return fail(w.stage, w.err, std::string("could not write ") + KeysAnswer::kFile + ": " + SaveSafety::StageName(w.stage));
        }
    }

    // in place in one step, under a free name (a name that appeared meanwhile is never replaced)
    std::vector<std::string> names = taken;
    for (const std::string &n : FolderNames(saveReal))
        names.push_back(n);
    const std::string want = SafeName(f.name);
    for (int tries = 0; tries < 20; tries++)
    {
        if ( !work.Same() )
            return fail(SaveSafety::WS_TEMP_FAILED, EXDEV, "the work folder was changed by something else");
        const std::string newName = FreeName(want, names);
        int err = 0;
        if ( PlaceDir(work.path, Join(saveReal, newName), &err) )
        {
            SyncDir(saveReal);
            r.ok = true;
            r.newName = newName;
            return r;
        }
        if ( err != EEXIST && err != ENOTEMPTY
#if SI_WIN
             && err != ERROR_ALREADY_EXISTS && err != ERROR_FILE_EXISTS
#endif
           )
            return fail(SaveSafety::WS_RENAME, err, "could not put the copy in place");
        names.push_back(newName);
    }
    return fail(SaveSafety::WS_RENAME, EEXIST, "no free name");
}

std::string DateText(int64_t secs)
{
    if ( secs <= 0 )
        return "";
    time_t t = (time_t)secs;
    struct tm tmv;
#if SI_WIN
    const struct tm *lt = localtime(&t);
    if ( !lt )
        return "";
    tmv = *lt;
#else
    if ( !localtime_r(&t, &tmv) )
        return "";
#endif
    char buf[16];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    return buf;
}

}
