// Linux Help / Report a bug: is xdg-open really there before the address goes to SDL_OpenURL
// (src/url_opener.h)? Uses throw-away folders as a fake PATH. No SDL, no game data. POSIX only.
//   c++ -std=c++14 -Wall -Isrc tests/url_opener_test.cpp -o url_opener_test && ./url_opener_test
#include "url_opener.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

static void MakeFile(const std::string &file, mode_t mode)
{
    FILE *f = fopen(file.c_str(), "w");
    if ( f )
    {
        fputs("#!/bin/sh\nexit 0\n", f);
        fclose(f);
    }
    chmod(file.c_str(), mode);
}

// a stand-in for the file check: records which files were asked about
static std::string g_asked;
static bool RecordAsked(const std::string &file)
{
    g_asked += file + "|";
    return false;
}

int main()
{
    char tmpl[] = "/tmp/ua-url-opener-XXXXXX";
    const char *made = mkdtemp(tmpl);
    if ( !made )
    {
        printf("FAIL: no temporary folder\n");
        return 1;
    }
    const std::string root(made);
    const std::string empty = root + "/empty", bin = root + "/bin", noexec = root + "/noexec",
                      folder = root + "/folder";
    mkdir(empty.c_str(), 0755);
    mkdir(bin.c_str(), 0755);
    mkdir(noexec.c_str(), 0755);
    mkdir(folder.c_str(), 0755);
    MakeFile(bin + "/xdg-open", 0755);
    MakeFile(noexec + "/xdg-open", 0644);           // there, but not runnable
    mkdir((folder + "/xdg-open").c_str(), 0755);    // a folder with the name

    // no PATH or an empty name: nothing found
    Check(!UrlOpener::UnixOpenerAvailable(nullptr), "no PATH: not available");
    Check(!UrlOpener::FoundOnPath(bin.c_str(), ""), "empty name: not found");

    // a desktop without xdg-utils
    Check(!UrlOpener::UnixOpenerAvailable(empty.c_str()), "folder without xdg-open: not available");
    Check(!UrlOpener::UnixOpenerAvailable((empty + ":" + root + "/missing").c_str()),
          "two folders without xdg-open (one missing): not available");
    Check(!UrlOpener::UnixOpenerAvailable(noexec.c_str()), "xdg-open not runnable: not available");
    Check(!UrlOpener::UnixOpenerAvailable(folder.c_str()), "a folder named xdg-open: not available");

    // xdg-utils installed
    Check(UrlOpener::UnixOpenerAvailable(bin.c_str()), "xdg-open in the only folder: available");
    Check(UrlOpener::UnixOpenerAvailable((empty + ":" + noexec + ":" + bin).c_str()),
          "xdg-open in the last folder: available");
    Check(UrlOpener::UnixOpenerAvailable((bin + "/:" + empty).c_str()), "folder with a trailing slash: available");

    // an empty PATH entry is the current folder (as the shell treats it)
    char here[4096];
    const bool haveHere = getcwd(here, sizeof(here)) != nullptr;
    if ( haveHere && chdir(bin.c_str()) == 0 )
    {
        Check(UrlOpener::UnixOpenerAvailable((empty + ":").c_str()), "trailing ':' = current folder: available");
        Check(UrlOpener::UnixOpenerAvailable((":" + empty).c_str()), "leading ':' = current folder: available");
        Check(!UrlOpener::UnixOpenerAvailable(empty.c_str()), "no empty entry: current folder not searched");
        Check(chdir(here) == 0, "back to the start folder");
    }

    // every folder is asked about, in order, with the program's name
    g_asked.clear();
    Check(!UrlOpener::FoundOnPath("/a:/b/::/c", "xdg-open", RecordAsked), "stand-in check: nothing found");
    Check(g_asked == "/a/xdg-open|/b/xdg-open|./xdg-open|/c/xdg-open|", "folders asked in PATH order");

    // the real machine running the test: the answer matches a plain look at PATH (informational)
    printf("this machine: xdg-open %s\n",
           UrlOpener::UnixOpenerAvailable(getenv("PATH")) ? "found on PATH" : "not on PATH");

    remove((bin + "/xdg-open").c_str());
    remove((noexec + "/xdg-open").c_str());
    rmdir((folder + "/xdg-open").c_str());
    rmdir(empty.c_str());
    rmdir(bin.c_str());
    rmdir(noexec.c_str());
    rmdir(folder.c_str());
    rmdir(root.c_str());

    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
