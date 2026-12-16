// Anonymous usage stats: platform parts (files with UTF-8 paths, secure random bytes, the OS name, the
// settings folder, and the Windows sender over WinHTTP). macOS sends with NSURLSession
// (usage_stats_net_apple.mm); the Quest app registers its own sender (java.net.HttpURLConnection); Linux hands
// the request to curl (the copy the launcher names in UA_CURL, else the system's), on the stats worker thread.
// Only system libraries: WinHTTP + BCrypt on Windows, Foundation on macOS, libc on Android and Linux.
#include "usage_stats.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <vector>
#include <bcrypt.h>
#include <winhttp.h>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#if defined(__APPLE__)
#include <sys/random.h>
#include <sys/sysctl.h>
#endif
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif
// the curl child sender: Linux's sender, and on macOS the status lookups (GET) of "Your reports"
#if (defined(__linux__) && !defined(__ANDROID__)) || defined(__APPLE__) || defined(UA_CURL_SENDER_TEST)
#define UA_CURL_CHILD 1
#endif
#if defined(UA_CURL_CHILD)
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <sys/random.h>
#include <sys/wait.h>
#include <time.h>
extern char **environ;
#endif

namespace UsageStats
{

#ifdef _WIN32
static std::wstring Wide(const std::string &s)
{
    if ( s.empty() ) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::string Utf8(const std::wstring &w)
{
    if ( w.empty() ) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}
#endif

std::string EnvVar(const char *name)
{
#ifdef _WIN32
    const wchar_t *v = _wgetenv(Wide(name).c_str());
    return v ? Utf8(v) : std::string();
#else
    const char *v = getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

std::string PathJoin(const std::string &dir, const char *leaf)
{
    if ( dir.empty() ) return leaf;
    char last = dir[dir.size() - 1];
#ifdef _WIN32
    return (last == '\\' || last == '/') ? dir + leaf : dir + "\\" + leaf;
#else
    return last == '/' ? dir + leaf : dir + "/" + leaf;
#endif
}

static FILE *Open(const std::string &path, const char *mode)
{
#ifdef _WIN32
    return _wfopen(Wide(path).c_str(), Wide(mode).c_str());
#else
    return fopen(path.c_str(), mode);
#endif
}

bool FileRead(const std::string &path, std::string *out, size_t max)
{
    FILE *f = Open(path, "rb");
    if ( !f ) return false;
    out->clear();
    char buf[4096];
    size_t n;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 && out->size() <= max )
        out->append(buf, n);
    fclose(f);
    if ( out->size() > max ) out->resize(max);
    return true;
}

bool FileExists(const std::string &path)
{
    FILE *f = Open(path, "rb");
    if ( !f ) return false;
    fclose(f);
    return true;
}

void FileRemove(const std::string &path)
{
    if ( path.empty() ) return;
#ifdef _WIN32
    DeleteFileW(Wide(path).c_str());
#else
    unlink(path.c_str());
#endif
}

void MakeDir(const std::string &path)
{
#ifdef _WIN32
    CreateDirectoryW(Wide(path).c_str(), NULL);
#else
    mkdir(path.c_str(), 0700);
#endif
}

// through a sibling temp file, so a crash or a full disk never leaves half a file
bool FileWriteAtomic(const std::string &path, const std::string &text)
{
    const std::string tmp = path + ".tmp";
    FILE *f = Open(tmp, "wb");
    if ( !f ) return false;
#ifndef _WIN32
    // Settings may contain local invite credentials.
    if ( fchmod(fileno(f), 0600) != 0 ) { fclose(f); FileRemove(tmp); return false; }
#endif
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = (fflush(f) == 0) && ok;
    ok = (fclose(f) == 0) && ok;
    if ( !ok ) { FileRemove(tmp); return false; }
#ifdef _WIN32
    ok = MoveFileExW(Wide(tmp).c_str(), Wide(path).c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
    ok = rename(tmp.c_str(), path.c_str()) == 0;
#endif
    if ( !ok ) FileRemove(tmp);
    return ok;
}

bool OsRandom(uint8_t out[16])
{
#if defined(_WIN32)
    return BCRYPT_SUCCESS(BCryptGenRandom(NULL, out, 16, BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#elif defined(__APPLE__)
    return getentropy(out, 16) == 0;
#elif defined(__ANDROID__)
    arc4random_buf(out, 16);
    return true;
#elif defined(__linux__)
    return getrandom(out, 16, 0) == 16;
#else
    FILE *f = fopen("/dev/urandom", "rb");
    if ( !f ) return false;
    bool ok = fread(out, 1, 16, f) == 16;
    fclose(f);
    return ok;
#endif
}

#if defined(__ANDROID__)
static std::string Prop(const char *k)
{
    char v[PROP_VALUE_MAX] = {0};
    __system_property_get(k, v);
    return v;
}
#endif

std::string OsName()
{
#if defined(__APPLE__)
    char v[64] = {0};
    size_t n = sizeof(v) - 1;
    if ( sysctlbyname("kern.osproductversion", v, &n, NULL, 0) == 0 && v[0] )
        return std::string("macOS ") + v;
    return "macOS";
#elif defined(_WIN32)
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW *);
    OSVERSIONINFOW vi;
    memset(&vi, 0, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    RtlGetVersionFn fn = nt ? (RtlGetVersionFn)(void *)GetProcAddress(nt, "RtlGetVersion") : NULL;
    if ( !fn || fn(&vi) != 0 )
        return "Windows";
    std::string name;
    if ( vi.dwMajorVersion == 10 )
        name = vi.dwBuildNumber >= 22000 ? "Windows 11" : "Windows 10";
    else
        name = "Windows " + std::to_string(vi.dwMajorVersion) + "." + std::to_string(vi.dwMinorVersion);
    // "22H2" / "23H2" (older Windows 10: "ReleaseId", e.g. 2004)
    wchar_t dv[32];
    DWORD sz = sizeof(dv);
    if ( RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion",
                      RRF_RT_REG_SZ, NULL, dv, &sz) == ERROR_SUCCESS ||
         (sz = sizeof(dv), RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ReleaseId",
                                        RRF_RT_REG_SZ, NULL, dv, &sz) == ERROR_SUCCESS) )
        return name + " " + Utf8(dv);
    return name + " (build " + std::to_string(vi.dwBuildNumber) + ")";
#elif defined(__ANDROID__)
    // Horizon OS version where the system says it; else the Android version underneath
    std::string v = Prop("ro.vros.build.version");
    if ( v.empty() ) v = Prop("ro.ovr.os.api.version");
    if ( !v.empty() )
    {
        size_t dot = v.find('.');
        return "Quest OS " + v.substr(0, dot);
    }
    return "Quest OS (Android " + Prop("ro.build.version.release") + ")";
#elif defined(__linux__)
    // the distribution's name + version from os-release, e.g. "Ubuntu 24.04", "Fedora Linux 41", "SteamOS 3.7"
    std::string text, name, ver;
    if ( !FileRead("/etc/os-release", &text, 8192) )
        FileRead("/usr/lib/os-release", &text, 8192);
    size_t pos = 0;
    while ( pos < text.size() )
    {
        size_t end = text.find('\n', pos);
        if ( end == std::string::npos ) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        std::string *dst = NULL;
        if ( line.compare(0, 5, "NAME=") == 0 ) { dst = &name; line.erase(0, 5); }
        else if ( line.compare(0, 11, "VERSION_ID=") == 0 ) { dst = &ver; line.erase(0, 11); }
        if ( !dst ) continue;
        if ( line.size() >= 2 && (line[0] == '"' || line[0] == '\'') && line[line.size() - 1] == line[0] )
            line = line.substr(1, line.size() - 2);
        *dst = line;
    }
    if ( name.empty() ) return "Linux";
    return ver.empty() ? name : name + " " + ver;
#else
    return "unknown";
#endif
}

std::string DefaultSettingsDir()
{
#if defined(__APPLE__)
    std::string home = EnvVar("HOME");
    return home.empty() ? std::string() : home + "/Library/Application Support/UA Reforged";
#elif defined(_WIN32)
    std::string la = EnvVar("LOCALAPPDATA");
    return la.empty() ? std::string() : la + "\\UA Reforged";
#elif defined(__linux__) && !defined(__ANDROID__)
    std::string data = EnvVar("XDG_DATA_HOME");
    if ( data.empty() || data[0] != '/' )
    {
        std::string home = EnvVar("HOME");
        if ( home.empty() ) return std::string();
        data = home + "/.local/share";
    }
    return data + "/UA Reforged";
#else
    return std::string(); // Quest: the app passes its private storage (UA_SETTINGS_DIR)
#endif
}

#if !defined(__APPLE__)
int DefaultSend(const std::string &url, const std::string &body, int timeoutMs)
{
    return DefaultSendEx(url, body, timeoutMs, nullptr, nullptr);
}
#endif

static const size_t kReplyCap = 16384; // a board answer is a few hundred bytes; anything larger is not one
static const size_t kHeadCap = 8192;   // its headers (curl -i), likewise

long RetryAfterSeconds(const std::string &value)
{
    size_t a = 0, b = value.size();
    while ( a < b && (value[a] == ' ' || value[a] == '\t') ) a++;
    while ( b > a && (value[b - 1] == ' ' || value[b - 1] == '\t' || value[b - 1] == '\r' || value[b - 1] == '\n') ) b--;
    if ( a == b )
        return -1;
    for (size_t i = a; i < b; i++)
        if ( value[i] < '0' || value[i] > '9' )
            return -1;
    return b - a > 9 ? 999999999L : atol(value.substr(a, b - a).c_str());
}

#if defined(_WIN32) || defined(UA_CURL_CHILD)
static int CurlResponse(std::string &got, std::string *resp, long *retryAfter)
{
    if ( resp )
    {
        const size_t nl = got.rfind('\n');
        if ( nl == std::string::npos ) return -1;
        std::string all = got.substr(0, nl);
        got.erase(0, nl + 1);
        // -i: one header block per answer received (100 Continue, a proxy's CONNECT answer, then the board's): the
        // last block is the board's; the body follows it
        size_t at = 0;
        std::string head;
        while ( all.compare(at, 5, "HTTP/") == 0 )
        {
            size_t end = all.find("\r\n\r\n", at), skip = 4;
            const size_t lf = all.find("\n\n", at);
            if ( lf != std::string::npos && (end == std::string::npos || lf < end) ) { end = lf; skip = 2; }
            if ( end == std::string::npos ) return -1; // headers cut short
            head = all.substr(at, end - at);
            at = end + skip;
        }
        if ( head.size() > kHeadCap || all.size() - at > kReplyCap ) return -1;
        *resp = all.substr(at);
        if ( retryAfter )
        {
            std::string low = head;
            for (char &ch : low) ch = (char)tolower((unsigned char)ch);
            const size_t h = low.find("\nretry-after:");
            if ( h != std::string::npos )
            {
                const size_t e = low.find('\n', h + 1);
                *retryAfter = RetryAfterSeconds(head.substr(h + 13, e == std::string::npos ? std::string::npos : e - h - 13));
            }
        }
    }
    if ( got.size() != 3 ) { if ( resp ) resp->clear(); return -1; }
    const int code = atoi(got.c_str());
    if ( code < 100 || code > 599 ) { if ( resp ) resp->clear(); return -1; }
    return code;
}
#endif

#if defined(_WIN32)
// WinHTTP, synchronous, on the caller's (worker) thread. The session never follows a redirect (policy NEVER, checked;
// the request also disables redirects, cookies and authentication, checked), so a 3xx is returned as its status. The
// whole body goes with WinHttpSendRequest and its length: a Content-Length is sent. Normal TLS checks (no security
// flags changed). A watchdog thread closes the request handle at timeoutMs + 1 s or on *cancel: a blocking WinHTTP
// call on that handle then fails at once, so a server that trickles its answer cannot hold the request open.
static int WinRequest(bool post, const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
                      const std::atomic<bool> *cancel, long *retryAfter)
{
    if ( resp )
        resp->clear();
    if ( retryAfter )
        *retryAfter = -1;
    std::wstring wurl = Wide(url);
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256], path[1024];
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 1024;
    if ( !WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc) )
        return -1;
    const bool https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    const ULONGLONG t0 = GetTickCount64(), limit = (ULONGLONG)timeoutMs + 1000;
    int status = -1;
    HINTERNET s = WinHttpOpen(L"UA-Reforged", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if ( !s )
        return -1;
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if ( !WinHttpSetOption(s, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof(never)) )
    {
        WinHttpCloseHandle(s);
        return -1; // a session that cannot be told not to follow redirects sends nothing
    }
    WinHttpSetTimeouts(s, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, post ? L"POST" : L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         https ? WINHTTP_FLAG_SECURE : 0) : NULL;
    DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_AUTHENTICATION;
    if ( r && !WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off)) )
    {
        WinHttpCloseHandle(r);
        r = NULL;
    }
    if ( r )
    {
        std::mutex m;
        std::condition_variable cv;
        bool finished = false, fired = false;
        std::thread dog([&]() {
            std::unique_lock<std::mutex> lk(m);
            while ( !finished )
            {
                if ( (cancel && cancel->load()) || GetTickCount64() - t0 >= limit )
                {
                    fired = true;
                    WinHttpCloseHandle(r); // the blocking call on r returns with an error
                    return;
                }
                cv.wait_for(lk, std::chrono::milliseconds(50));
            }
        });
        DWORD n = (DWORD)body.size();
        bool ok = false;
        const BOOL sent = post ? WinHttpSendRequest(r, L"Content-Type: application/json\r\n", (DWORD)-1L, (LPVOID)body.data(), n, n, 0)
                               : WinHttpSendRequest(r, L"Accept-Language: en\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        if ( sent &&
             WinHttpReceiveResponse(r, NULL) )
        {
            DWORD code = 0, sz = sizeof(code);
            if ( WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                     &code, &sz, WINHTTP_NO_HEADER_INDEX) )
            {
                status = (int)code;
                ok = true;
            }
            wchar_t ra[64];
            DWORD raSize = sizeof(ra);
            if ( retryAfter && WinHttpQueryHeaders(r, WINHTTP_QUERY_RETRY_AFTER, WINHTTP_HEADER_NAME_BY_INDEX, ra, &raSize,
                                                   WINHTTP_NO_HEADER_INDEX) )
            {
                std::string v;
                for (DWORD i = 0; i < raSize / sizeof(wchar_t) && ra[i]; i++)
                    v += ra[i] < 128 ? (char)ra[i] : '?';
                *retryAfter = RetryAfterSeconds(v);
            }
            // the answer's body, all of it or a failure (never a cut-short "success")
            while ( ok && resp )
            {
                DWORD avail = 0;
                if ( !WinHttpQueryDataAvailable(r, &avail) ) { ok = false; break; }
                if ( avail == 0 ) break; // the end of the answer
                char buf[4096];
                DWORD got = 0;
                if ( !WinHttpReadData(r, buf, avail < sizeof(buf) ? avail : (DWORD)sizeof(buf), &got) || got == 0 ) { ok = false; break; }
                if ( resp->size() + got > kReplyCap ) { ok = false; break; }
                resp->append(buf, got);
            }
        }
        {
            std::lock_guard<std::mutex> g(m);
            finished = true;
        }
        cv.notify_all();
        dog.join();
        if ( fired )
            status = (cancel && cancel->load()) ? -3 : -2;
        else
        {
            WinHttpCloseHandle(r);
            if ( !ok )
                status = -1;
        }
        if ( status < 0 && resp )
            resp->clear();
    }
    if ( c ) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return status;
}

int DefaultSendEx(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
                  const std::atomic<bool> *cancel, long *retryAfter)
{
    return WinRequest(true, url, body, timeoutMs, resp, cancel, retryAfter);
}

int DefaultGetEx(const std::string &url, int timeoutMs, std::string *resp, const std::atomic<bool> *cancel, long *retryAfter)
{
    return WinRequest(false, url, std::string(), timeoutMs, resp, cancel, retryAfter);
}

// Some Windows releases reject WinHTTP's per-request DNS override. For
// family-specific service requests use the system curl with -4 or -6.
// Only the fixed service endpoint goes in the command, never an invite.
// Limit inherited handles so simultaneous wait/answer calls stay isolated.
struct MeetPipe
{
    HANDLE read = nullptr, write = nullptr;
    bool Open(bool input)
    {
        SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
        return CreatePipe(&read, &write, &sa, 8192) &&
               SetHandleInformation(input ? write : read, HANDLE_FLAG_INHERIT, 0);
    }
    static void Close(HANDLE &h) { if ( h ) CloseHandle(h); h = nullptr; }
    ~MeetPipe() { Close(read); Close(write); }
};

static int WinMeet(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
                   const std::atomic<bool> *cancel, long *retryAfter, int family)
{
    if ( resp ) resp->clear();
    if ( retryAfter ) *retryAfter = -1;
    if ( !resp || body.size() > 2048 || (family != 4 && family != 6) ||
         url.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:/._-") != std::string::npos )
        return -1;
    if ( cancel && *cancel ) return -3;
    // Numeric IPv4 loopback already has the required family.
    if ( family == 4 && url.compare(0, 17, "http://127.0.0.1:") == 0 )
        return WinRequest(true, url, body, timeoutMs, resp, cancel, retryAfter);
    wchar_t sys[MAX_PATH];
    const UINT len = GetSystemDirectoryW(sys, MAX_PATH);
    if ( !len || len >= MAX_PATH ) return -1;
    const std::wstring exe = std::wstring(sys) + L"\\curl.exe";
    std::wstring cmd = L"\"" + exe + L"\" -q -" + std::to_wstring(family) +
        L" -s -i -o - -w \"\\n%{http_code}\" --max-time " + std::to_wstring(std::max(1, timeoutMs / 1000)) +
        L" --proto =https,http -H \"Content-Type: application/json\" -A UA-Reforged --data-binary @- \"" + Wide(url) + L"\"";

    MeetPipe in, out;
    if ( !in.Open(true) || !out.Open(false) ) return -1;
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if ( !bytes ) return -1;
    std::vector<unsigned char> attributes(bytes);
    STARTUPINFOEXW start = {};
    start.StartupInfo.cb = sizeof(start);
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = in.read;
    start.StartupInfo.hStdOutput = start.StartupInfo.hStdError = out.write;
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if ( !InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &bytes) ) return -1;
    HANDLE pass[] = {in.read, out.write};
    PROCESS_INFORMATION child = {};
    const bool launched = UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                   pass, sizeof(pass), nullptr, nullptr) &&
                          CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                                         nullptr, sys, &start.StartupInfo, &child);
    DeleteProcThreadAttributeList(start.lpAttributeList);
    if ( !launched ) return -1;
    CloseHandle(child.hThread);
    MeetPipe::Close(in.read);
    MeetPipe::Close(out.write);
    const ULONGLONG startMs = GetTickCount64();
    DWORD n = 0;
    // The request fits in the empty 8 KiB pipe even if the child has not read yet.
    int failure = WriteFile(in.write, body.data(), (DWORD)body.size(), &n, nullptr) && n == body.size() ? 0 : -1;
    MeetPipe::Close(in.write);
    std::string got;
    while ( !failure )
    {
        if ( cancel && *cancel ) { failure = -3; break; }
        if ( GetTickCount64() - startMs >= (ULONGLONG)timeoutMs + 1000 ) { failure = -2; break; }
        DWORD available = 0;
        if ( PeekNamedPipe(out.read, nullptr, 0, nullptr, &available, nullptr) && available )
        {
            char buf[4096];
            if ( got.size() + available > kReplyCap + kHeadCap + 4 ||
                 !ReadFile(out.read, buf, std::min<DWORD>(available, sizeof(buf)), &n, nullptr) || !n )
                failure = -1;
            else got.append(buf, n);
            continue;
        }
        if ( WaitForSingleObject(child.hProcess, 25) != WAIT_OBJECT_0 ) continue;
        if ( !PeekNamedPipe(out.read, nullptr, 0, nullptr, &available, nullptr) || !available ) break;
    }
    if ( failure )
    {
        TerminateProcess(child.hProcess, 1);
        WaitForSingleObject(child.hProcess, 1000);
    }
    DWORD code = 1;
    GetExitCodeProcess(child.hProcess, &code);
    CloseHandle(child.hProcess);
    if ( failure ) return failure;
    if ( code != 0 ) return code == 28 ? -2 : -1;
    return CurlResponse(got, resp, retryAfter);
}
#endif

#if defined(UA_CURL_CHILD)
// curl in a child process (Linux): the body goes in on stdin, the answer (status, and for the report box its body)
// comes back on stdout. No cookies, no config files (-q), fixed User-Agent, no redirects (no -L: a 3xx is the answer),
// http(s) only, curl's own TLS checks (no -k). --data-binary @- reads all of stdin before sending, so a Content-Length is
// sent (never chunked). stdin is written without blocking, inside the same deadline as the answer, so a child that never
// reads cannot hold the game's worker: at timeoutMs + 1 s (or *cancel) the child is killed. Returns the status, -1 (no
// curl, curl failed, or an answer cut short / over the cap), -2 (timed out) or -3 (cancelled).
// GET (the report list's status lookups, Linux and macOS): curl reads its options from stdin (-K -), where the one line
// names the address, so the address (it holds a report's reference) is never on curl's command line. curl never repeats
// a request by itself (macOS's NSURLSession sends a GET again, at once, when a connection closes without an answer).
static int CurlRun(bool post, const std::string &url, const std::string &bodyIn, int timeoutMs, std::string *resp,
                   const std::atomic<bool> *cancel, long *retryAfter, int family = 0)
{
    if ( retryAfter )
        *retryAfter = -1;
#if defined(__APPLE__) && !defined(UA_TEST_HOOKS) && !defined(UA_CURL_SENDER_TEST)
    const std::string curl = "/usr/bin/curl"; // part of every macOS; release builds take no other
#elif defined(__APPLE__)
    std::string curl = EnvVar("UA_CURL"); // test builds: a stand-in
    if ( curl.empty() ) curl = "/usr/bin/curl";
#else
    std::string curl = EnvVar("UA_CURL");
    if ( curl.empty() ) curl = "curl";
#endif
    const std::string secs = std::to_string(timeoutMs / 1000 > 0 ? timeoutMs / 1000 : 1);
    std::string body = bodyIn;
    if ( !post )
    {
        body = "url = \"";
        for (char ch : url)
        {
            if ( ch == '"' || ch == '\\' ) body += '\\';
            if ( ch == '\n' || ch == '\r' ) return -1;
            body += ch;
        }
        body += "\"\n";
    }
    // -i: the answer's headers come first (for Retry-After); the status trailer last
    const char *argvGet[] = {curl.c_str(), "-q", "-s", "-i", "-o", "-", "-w", "\n%{http_code}", "--max-time", secs.c_str(),
                             "--proto", "=https,http", "-H", "Accept-Language: en", "-A", "UA-Reforged", "-K", "-", NULL};
    const char *argvStats[] = {curl.c_str(), "-q", "-s", "-o", "/dev/null", "-w", "%{http_code}", "--max-time", secs.c_str(),
                               "--proto", "=https,http", "-X", "POST", "-H", "Content-Type: application/json",
                               "-H", "Accept-Language: en", "-A", "UA-Reforged", "--data-binary", "@-", url.c_str(), NULL};
    const char *argvBody[] = {curl.c_str(), "-q", family == 4 ? "-4" : family == 6 ? "-6" : "-s", "-s", "-i", "-o", "-", "-w", "\n%{http_code}", "--max-time", secs.c_str(),
                              "--proto", "=https,http", "-X", "POST", "-H", "Content-Type: application/json",
                              "-H", "Accept-Language: en", "-A", "UA-Reforged", "--data-binary", "@-", url.c_str(), NULL};
    const char *const *argv = !post ? argvGet : resp ? argvBody : argvStats;
    if ( resp )
        resp->clear();
    int in[2], out[2];
    if ( pipe(in) != 0 ) return -1;
    if ( pipe(out) != 0 ) { close(in[0]); close(in[1]); return -1; }
    for (int fd : {in[0], in[1], out[0], out[1]})
        fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(in[1], F_SETFL, fcntl(in[1], F_GETFL) | O_NONBLOCK);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], 0);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    pid_t pid = -1;
    int rc = posix_spawnp(&pid, curl.c_str(), &fa, NULL, (char *const *)argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(in[0]);
    close(out[1]);
    if ( rc != 0 ) { close(in[1]); close(out[0]); return -1; }
    // a closed pipe must not kill the game (SIGPIPE): MSG_NOSIGNAL does not exist for pipes, so block it here
    sigset_t pipeSet, oldSet;
    sigemptyset(&pipeSet);
    sigaddset(&pipeSet, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipeSet, &oldSet);
    std::string got;
    size_t off = 0;
    int inFd = in[1];
    if ( body.empty() ) { close(inFd); inFd = -1; }
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    const long limitMs = timeoutMs + 1000;
    int stop = 0; // 0 running, -2 timed out, -3 cancelled
    bool overCap = false;
    for (;;)
    {
        if ( cancel && cancel->load() ) { stop = -3; break; }
        struct timespec t1;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const long left = limitMs - ((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        if ( left <= 0 ) { stop = -2; break; }
        struct pollfd pf[2];
        int n = 0, outAt = -1, inAt = -1;
        pf[n] = {out[0], POLLIN, 0}; outAt = n++;
        if ( inFd >= 0 ) { pf[n] = {inFd, POLLOUT, 0}; inAt = n++; }
        const int pr = poll(pf, (nfds_t)n, (int)std::min(left, 50L));
        if ( pr < 0 && errno == EINTR ) continue;
        if ( pr < 0 ) break;
        if ( inAt >= 0 && (pf[inAt].revents & (POLLOUT | POLLERR | POLLHUP)) )
        {
            const ssize_t w = write(inFd, body.data() + off, std::min<size_t>(body.size() - off, 65536));
            if ( w > 0 ) off += (size_t)w;
            if ( (w < 0 && errno != EAGAIN && errno != EINTR) || off >= body.size() || (pf[inAt].revents & (POLLERR | POLLHUP)) )
            {
                close(inFd); // all of it (curl then sends), or the child closed its end
                inFd = -1;
            }
        }
        if ( pf[outAt].revents & (POLLIN | POLLHUP | POLLERR) )
        {
            char buf[4096];
            const ssize_t r = read(out[0], buf, sizeof(buf));
            if ( r < 0 && errno == EINTR ) continue;
            if ( r <= 0 ) break; // the child closed stdout: done
            got.append(buf, (size_t)r);
            // the answer, its headers (with -i, at most kHeadCap) and the 4-byte status trailer, no more
            if ( got.size() > kReplyCap + (resp ? kHeadCap : 0) + 4 ) { overCap = true; break; }
        }
    }
    if ( inFd >= 0 ) close(inFd);
    close(out[0]);
    {
        sigset_t pend;
        sigemptyset(&pend);
        int sig = 0;
        if ( sigpending(&pend) == 0 && sigismember(&pend, SIGPIPE) )
            sigwait(&pipeSet, &sig); // drop a SIGPIPE raised by a write above
    }
    pthread_sigmask(SIG_SETMASK, &oldSet, NULL);
    if ( stop || overCap ) kill(pid, SIGKILL);
    int st = 0;
    while ( waitpid(pid, &st, 0) < 0 && errno == EINTR ) {}
    if ( stop ) return stop;
    if ( overCap ) return -1;
    if ( !WIFEXITED(st) ) return -1;
    if ( WEXITSTATUS(st) == 28 ) return -2;  // curl: operation timed out
    if ( WEXITSTATUS(st) != 0 ) return -1;   // curl failed (no connection, cut short, ...): never a partial answer
    return CurlResponse(got, resp, retryAfter);
}

int CurlSend(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
             const std::atomic<bool> *cancel, long *retryAfter)
{
    return CurlRun(true, url, body, timeoutMs, resp, cancel, resp ? retryAfter : nullptr);
}

int CurlGet(const std::string &url, int timeoutMs, std::string *resp, const std::atomic<bool> *cancel, long *retryAfter)
{
    std::string r;
    return CurlRun(false, url, std::string(), timeoutMs, resp ? resp : &r, cancel, retryAfter); // GET always reads the answer
}
#endif

#if defined(__linux__) && !defined(__ANDROID__)
int DefaultSendEx(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
                  const std::atomic<bool> *cancel, long *retryAfter)
{
    return CurlSend(url, body, timeoutMs, resp, cancel, retryAfter);
}
int DefaultGetEx(const std::string &url, int timeoutMs, std::string *resp, const std::atomic<bool> *cancel, long *retryAfter)
{
    return CurlGet(url, timeoutMs, resp, cancel, retryAfter);
}
#elif !defined(__APPLE__) && !defined(_WIN32)
int DefaultSendEx(const std::string &, const std::string &, int, std::string *resp, const std::atomic<bool> *, long *retryAfter)
{
    if ( retryAfter )
        *retryAfter = -1;
    if ( resp )
        resp->clear();
    return -1; // Quest: registered by the app (SetSender); other platforms: never sends
}
int DefaultGetEx(const std::string &, int, std::string *resp, const std::atomic<bool> *, long *retryAfter)
{
    if ( retryAfter )
        *retryAfter = -1;
    if ( resp )
        resp->clear();
    return -1; // the Quest has no report box
}
#endif

// This uses only the bounded HTTP transport. No stats record, identifier or disk queue.
int MeetPost(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
             const std::atomic<bool> *cancel, long *retryAfter, int family)
{
#ifdef UA_CURL_CHILD
    return CurlRun(true, url, body, timeoutMs, resp, cancel, retryAfter, family);
#elif defined(_WIN32)
    return WinMeet(url, body, timeoutMs, resp, cancel, retryAfter, family);
#else
    (void)family;
    return DefaultSendEx(url, body, timeoutMs, resp, cancel, retryAfter);
#endif
}

} // namespace UsageStats
