#include "folder_pick.h"

#include <SDL2/SDL.h>
#include <atomic>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>
#include <SDL2/SDL_syswm.h>
#elif !defined(__APPLE__)
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <vector>
#endif

namespace FolderPick
{
#if defined(__APPLE__) && !defined(__ANDROID__)
// folder_pick_apple.mm: NSOpenPanel, modal (the game waits while it is open, as any app's open panel)
bool AppleChooseFolder(const std::string &title, std::string *path);
#endif

static std::mutex s_lock;
static std::atomic<bool> s_busy(false);
static bool s_done = false;
static std::string s_answer;
static std::string s_dropped;
static bool s_haveDrop = false;

static void Finish(const std::string &path)
{
    std::lock_guard<std::mutex> g(s_lock);
    s_answer = path;
    s_done = true;
}

static std::string TestAnswer()
{
    const char *t = getenv("UA_IMPORT_PICK_TEST");
    return (t && t[0]) ? t : "";
}

#if !defined(_WIN32) && !defined(__APPLE__) && !defined(__ANDROID__)
static bool HaveTool(const char *name)
{
    const char *path = getenv("PATH");
    if ( !path )
        return false;
    std::string p = path;
    size_t a = 0;
    while ( a <= p.size() )
    {
        const size_t b = p.find(':', a);
        const std::string dir = p.substr(a, b == std::string::npos ? std::string::npos : b - a);
        if ( !dir.empty() && access((dir + "/" + name).c_str(), X_OK) == 0 )
            return true;
        if ( b == std::string::npos )
            break;
        a = b + 1;
    }
    return false;
}

// zenity or kdialog started directly (no shell: the title is one argument), its answer read from a pipe
static void LinuxPick(std::string title)
{
    const bool zen = HaveTool("zenity");
    const std::string titleArg = "--title=" + title;
    const char *home = getenv("HOME");
    std::vector<const char *> argv;
    if ( zen )
        argv = {"zenity", "--file-selection", "--directory", titleArg.c_str(), NULL};
    else
        argv = {"kdialog", "--title", title.c_str(), "--getexistingdirectory", home ? home : "/", NULL};
    std::string out;
    int fds[2];
    if ( pipe(fds) == 0 )
    {
        const pid_t pid = fork();
        if ( pid == 0 )
        {
            dup2(fds[1], 1);
            const int devnull = open("/dev/null", O_WRONLY);
            if ( devnull >= 0 )
                dup2(devnull, 2);
            close(fds[0]);
            close(fds[1]);
            execvp(argv[0], (char *const *)argv.data());
            _exit(127);
        }
        close(fds[1]);
        if ( pid > 0 )
        {
            char buf[1024];
            ssize_t n;
            while ( (n = read(fds[0], buf, sizeof(buf))) > 0 && out.size() < 16384 )
                out.append(buf, (size_t)n);
            int st = 0;
            waitpid(pid, &st, 0);
            if ( !WIFEXITED(st) || WEXITSTATUS(st) != 0 )
                out.clear();    // cancelled, or the tool failed
        }
        close(fds[0]);
    }
    while ( !out.empty() && (out.back() == '\n' || out.back() == '\r') )
        out.pop_back();
    Finish(out);
}
#endif

#if defined(_WIN32)
static std::string Narrow(const wchar_t *w)
{
    // the import reads folders with the ANSI file functions, as the rest of the game does
    const int n = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
    if ( n <= 1 )
        return "";
    std::string s(n - 1, '\0');
    WideCharToMultiByte(CP_ACP, 0, w, -1, &s[0], n, NULL, NULL);
    return s;
}

static std::wstring Widen(const std::string &s)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    if ( n <= 1 )
        return L"";
    std::wstring w(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

static std::string WindowsPick(const std::string &title)
{
    HWND owner = NULL;
    if ( SDL_Window *win = SDL_GL_GetCurrentWindow() )
    {
        SDL_SysWMinfo info;
        SDL_VERSION(&info.version);
        if ( SDL_GetWindowWMInfo(win, &info) )
            owner = info.info.win.window;
    }
    const HRESULT init = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::string out;
    IFileOpenDialog *dlg = NULL;
    if ( SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, IID_IFileOpenDialog, (void **)&dlg)) && dlg )
    {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        const std::wstring wt = Widen(title);
        if ( !wt.empty() )
            dlg->SetTitle(wt.c_str());
        if ( SUCCEEDED(dlg->Show(owner)) )
        {
            IShellItem *item = NULL;
            if ( SUCCEEDED(dlg->GetResult(&item)) && item )
            {
                PWSTR p = NULL;
                if ( SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p )
                {
                    out = Narrow(p);
                    CoTaskMemFree(p);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    if ( SUCCEEDED(init) )
        CoUninitialize();
    return out;
}
#endif

bool Available()
{
    if ( !TestAnswer().empty() )
        return true;
#if defined(__ANDROID__)
    return false;
#elif defined(_WIN32) || defined(__APPLE__)
    return true;
#else
    return HaveTool("zenity") || HaveTool("kdialog");
#endif
}

bool Busy()
{
    return s_busy;
}

bool Start(const std::string &title)
{
    if ( s_busy || !Available() )
        return false;
    {
        std::lock_guard<std::mutex> g(s_lock);
        s_done = false;
        s_answer.clear();
    }
    s_busy = true;

    const std::string test = TestAnswer();
    if ( !test.empty() )
    {
        // as a real folder window: the answer arrives on a later frame ("cancel": the player cancels it)
        std::thread([test]() { SDL_Delay(300); Finish(test == "cancel" ? std::string() : test); }).detach();
        return true;
    }
#if defined(__APPLE__) && !defined(__ANDROID__)
    std::string p;
    AppleChooseFolder(title, &p);
    Finish(p);
#elif defined(_WIN32)
    Finish(WindowsPick(title));
#elif !defined(__ANDROID__)
    // zenity / kdialog in their own process; the game keeps drawing meanwhile
    std::thread(LinuxPick, title).detach();
#else
    Finish("");
#endif
    return true;
}

bool Poll(std::string *path)
{
    if ( !s_busy )
        return false;
    std::lock_guard<std::mutex> g(s_lock);
    if ( !s_done )
        return false;
    *path = s_answer;
    s_done = false;
    s_busy = false;
    return true;
}

void NoteDropped(const std::string &path)
{
    std::lock_guard<std::mutex> g(s_lock);
    s_dropped = path;
    s_haveDrop = true;
}

bool TakeDropped(std::string *path)
{
    std::lock_guard<std::mutex> g(s_lock);
    if ( !s_haveDrop )
        return false;
    s_haveDrop = false;
    *path = s_dropped;
    // a dropped file means its folder (user.txt dropped: that profile)
    struct stat st;
    if ( stat(path->c_str(), &st) == 0 && !S_ISDIR(st.st_mode) )
    {
        const size_t s = path->find_last_of("/\\");
        if ( s != std::string::npos )
            path->erase(s);
    }
    return true;
}
}
