#ifndef UA_URL_OPENER_H
#define UA_URL_OPENER_H

// Is there a program that can open a web address? (Help, Report a bug: StatsOpenUrl in main.cpp)
//
// On Linux SDL_OpenURL runs "xdg-open" (it tries nothing else) from a forked child and can report success
// even when xdg-open is not installed, so the player would see nothing at all. The engine therefore looks for
// xdg-open on PATH first and, when there is none, shows the address to type instead. Other platforms always
// have a system opener.
#include <string>

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace UrlOpener
{
// The program SDL_OpenURL starts on Linux and other Unix desktops.
constexpr const char *kUnixOpener = "xdg-open";

// True when `dir/name` is a file this process may run.
inline bool IsRunnable(const std::string &file)
{
#if defined(_WIN32)
    (void)file;
    return false;
#else
    struct stat st;
    return stat(file.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(file.c_str(), X_OK) == 0;
#endif
}

// True when `name` is found as a runnable file in one of the directories of `path` (a PATH value, ':'
// separated; an empty entry means the current directory, as the shell treats it). No PATH = not found.
inline bool FoundOnPath(const char *path, const char *name, bool (*runnable)(const std::string &) = IsRunnable)
{
    if ( !path || !name || !name[0] )
        return false;
    const std::string all(path);
    size_t start = 0;
    while ( start <= all.size() )
    {
        size_t end = all.find(':', start);
        if ( end == std::string::npos )
            end = all.size();
        std::string dir = all.substr(start, end - start);
        if ( dir.empty() )
            dir = ".";
        if ( dir.back() != '/' )
            dir += '/';
        if ( runnable(dir + name) )
            return true;
        start = end + 1;
    }
    return false;
}

// Linux: can SDL_OpenURL really open an address with this PATH?
inline bool UnixOpenerAvailable(const char *path)
{
    return FoundOnPath(path, kUnixOpener);
}
}

#endif
