// Restart the game for the player. See app_restart.h.

#include "app_restart.h"
#include "join_link.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace AppRestart
{

namespace
{
bool s_requested = false;
std::vector<std::string> s_args;
}

void SaveArgs(int argc, char **argv)
{
    s_args.clear();
    for (int i = 0; i < argc; i++)
        s_args.push_back(argv[i] ? argv[i] : "");
}

void Request(const char *why)
{
    if ( !s_requested )
        printf("restart: requested (%s)\n", why ? why : "");
    s_requested = true;
}

void Cancel()
{
    if ( s_requested )
        printf("restart: cancelled\n");
    s_requested = false;
}

bool Requested()
{
    return s_requested;
}

int Finish()
{
    const char *code = getenv("UA_RELAUNCH_CODE");
    if ( code && atoi(code) > 0 && atoi(code) < 256 )
    {
        printf("restart: the launcher starts the game again (exit code %d)\n", atoi(code));
        fflush(stdout);
        return atoi(code);
    }
#ifdef _WIN32
    // the same executable with the same command line, environment and folder
    wchar_t exe[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(NULL, exe, (DWORD)(sizeof(exe) / sizeof(exe[0])));
    if ( n > 0 && n < sizeof(exe) / sizeof(exe[0]) )
    {
        std::wstring cmd = GetCommandLineW();
        // a join link answered in this run (JOIN or BACK) is not asked again: the marker and the link after it (always
        // the last two arguments: src/join_link.h) are cut off; a link still unanswered stays
        if ( JoinLink::StartHadLink() && JoinLink::RestartLink().empty() )
        {
            size_t at = std::wstring::npos;
            for ( const wchar_t *m : {L" -joinlink", L" \"-joinlink\""} )
            {
                const size_t f = cmd.rfind(m);
                if ( f != std::wstring::npos && (at == std::wstring::npos || f < at) )
                    at = f;
            }
            if ( at != std::wstring::npos )
            {
                cmd.resize(at);
                printf("restart: the join link was answered: started again without it\n");
            }
        }
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(0);
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        ZeroMemory(&pi, sizeof(pi));
        if ( CreateProcessW(exe, buf.data(), NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi) )
        {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            printf("restart: started the game again\n");
            fflush(stdout);
            return 0;
        }
    }
    printf("restart: could not start the game again (error %lu)\n", (unsigned long)GetLastError());
    return 0;
#else
    if ( s_args.empty() )
        return 0;
    // the arguments before the join link marker (SaveArgs), and a link still unanswered after it (src/join_link.h);
    // an answered one is not passed on
    const std::string link = JoinLink::RestartLink();
    if ( !link.empty() )
    {
        s_args.push_back(JoinLink::kMarker);
        s_args.push_back(link);
        printf("restart: the join link is still unanswered: it goes on to the new start\n");
    }
    std::vector<char *> argv;
    for (std::string &a : s_args)
        argv.push_back(&a[0]);
    argv.push_back(nullptr);
    fflush(stdout);
    fflush(stderr);
    execv(argv[0], argv.data());
    // argv[0] without a path (started from PATH)
    execvp(argv[0], argv.data());
    printf("restart: could not start the game again\n");
    return 0;
#endif
}

}
