// The platform senders the report box uses (src/usage_stats_platform.cpp, src/usage_stats_net_apple.mm) against real
// loopback listeners: no redirect is followed (a second listener must receive nothing), a Content-Length is sent and
// no chunked upload, a trickled or endless answer is cut at the deadline, a cancel stops at once, an oversized answer
// fails, and (UA_CURL_SENDER_TEST) the curl child sender gives up on a child that never reads its stdin.
// POSIX only (macOS: NSURLSession sender + the curl sender; Linux: the curl sender, which is the platform's own).
//   macOS: c++ -std=c++14 -Wall -DUA_CURL_SENDER_TEST -Isrc tests/report_sender_test.cpp src/usage_stats.cpp \
//            src/usage_stats_platform.cpp src/usage_stats_crash.cpp src/usage_stats_net_apple.mm -framework Foundation
//   Linux: c++ -std=c++14 -Wall -Isrc tests/report_sender_test.cpp src/usage_stats.cpp src/usage_stats_platform.cpp \
//            src/usage_stats_crash.cpp -lpthread
#include "usage_stats.h"

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

static int g_checks = 0, g_failed = 0;
static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
    else
        printf("ok: %s\n", what);
}

static long long NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// A one-connection-at-a-time HTTP listener on 127.0.0.1. mode: "redirect:<port>", "ok", "trickle", "hang", "big".
struct Listener
{
    int fd = -1, port = 0;
    std::string mode;
    std::thread th;
    std::mutex m;
    std::vector<std::string> requests; // head + body of every request received
    std::atomic<bool> stop{false};

    void Start(const std::string &md)
    {
        mode = md;
        fd = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in a;
        memset(&a, 0, sizeof(a));
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = 0;
        bind(fd, (sockaddr *)&a, sizeof(a));
        socklen_t l = sizeof(a);
        getsockname(fd, (sockaddr *)&a, &l);
        port = ntohs(a.sin_port);
        listen(fd, 8);
        th = std::thread([this]() { Loop(); });
    }
    void Loop()
    {
        while ( !stop )
        {
            fd_set s;
            FD_ZERO(&s);
            FD_SET(fd, &s);
            timeval tv = {0, 100000};
            if ( select(fd + 1, &s, NULL, NULL, &tv) <= 0 )
                continue;
            int c = accept(fd, NULL, NULL);
            if ( c < 0 )
                continue;
            std::string req;
            char buf[65536];
            size_t need = std::string::npos;
            while ( !stop )
            {
                timeval t2 = {2, 0};
                setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &t2, sizeof(t2));
                ssize_t n = recv(c, buf, sizeof(buf), 0);
                if ( n <= 0 ) break;
                req.append(buf, (size_t)n);
                const size_t he = req.find("\r\n\r\n");
                if ( he != std::string::npos && need == std::string::npos )
                {
                    std::string low = req.substr(0, he);
                    for (char &ch : low) ch = (char)tolower(ch);
                    const size_t cl = low.find("content-length:");
                    need = he + 4 + (cl != std::string::npos ? (size_t)atol(low.c_str() + cl + 15) : 0);
                }
                if ( need != std::string::npos && req.size() >= need ) break;
            }
            {
                std::lock_guard<std::mutex> g(m);
                requests.push_back(req);
            }
            std::string out;
            if ( mode.compare(0, 9, "redirect:") == 0 )
                out = "HTTP/1.1 307 Temporary Redirect\r\nLocation: http://127.0.0.1:" + mode.substr(9) +
                      "/elsewhere\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            else if ( mode == "ok" )
                out = "HTTP/1.1 201 Created\r\nContent-Type: application/json\r\nContent-Length: 11\r\nConnection: close\r\n\r\n{\"ok\":true}";
            else if ( mode == "retry" ) // 429 with a Retry-After header larger than the body's retry_after
            {
                const std::string b = "{\"ok\":false,\"error\":\"x\",\"retry_after\":600}";
                out = "HTTP/1.1 429 Too Many Requests\r\nContent-Type: application/json\r\nRetry-After: 3600\r\nContent-Length: " +
                      std::to_string(b.size()) + "\r\nConnection: close\r\n\r\n" + b;
            }
            else if ( mode == "continue" ) // a 100 Continue block first, then the answer with its header
                out = "HTTP/1.1 100 Continue\r\nRetry-After: 1\r\n\r\nHTTP/1.1 503 Service Unavailable\r\nretry-after: 120\r\nContent-Length: 11\r\nConnection: close\r\n\r\n{\"ok\":true}";
            else if ( mode == "cap16384" || mode == "cap16388" )
            {
                const size_t n = mode == "cap16384" ? 16384 : 16388;
                out = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(n) + "\r\nConnection: close\r\n\r\n" + std::string(n, 'x');
            }
            else if ( mode == "big" )
                out = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 100000\r\nConnection: close\r\n\r\n" + std::string(100000, 'x');
            if ( mode == "trickle" )
            {
                const char *head = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 1000000\r\n\r\n";
                send(c, head, strlen(head), 0);
                while ( !stop && send(c, "x", 1, 0) == 1 )
                    std::this_thread::sleep_for(std::chrono::milliseconds(300));
            }
            else if ( mode == "drop" )
            {
                close(c); // read the request, answer nothing
                continue;
            }
            else if ( mode == "hang" )
            {
                while ( !stop )
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            else
                send(c, out.data(), out.size(), 0);
            close(c);
        }
    }
    size_t Count()
    {
        std::lock_guard<std::mutex> g(m);
        return requests.size();
    }
    std::string First()
    {
        std::lock_guard<std::mutex> g(m);
        return requests.empty() ? std::string() : requests[0];
    }
    void Stop()
    {
        stop = true;
        if ( th.joinable() ) th.join();
        close(fd);
    }
};

typedef int (*Sender)(const std::string &, const std::string &, int, std::string *, const std::atomic<bool> *, long *);
typedef int (*Getter)(const std::string &, int, std::string *, const std::atomic<bool> *, long *);

// The report list's status lookup (GET): no body, no Content-Type, no redirect followed, the answer's body, cancel.
static void GetSuite(const char *name, Getter get)
{
    printf("== %s (GET)\n", name);
    char what[200];
    const std::string ref = "k3j9x2m4q8w7e5r1";
    {
        Listener b, a;
        b.Start("ok");
        a.Start("redirect:" + std::to_string(b.port));
        std::string resp;
        const int st = get("http://127.0.0.1:" + std::to_string(a.port) + "/api/board/report/" + ref, 3000, &resp, nullptr, nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        snprintf(what, sizeof(what), "%s GET: a 307 is the answer (got %d), not followed (%zu at the second listener)", name, st, b.Count());
        Check(st == 307 && b.Count() == 0, what);
        std::string low = a.First();
        for (char &ch : low) ch = (char)tolower(ch);
        snprintf(what, sizeof(what), "%s GET: method GET, the reference in the path, no body, no Content-Type", name);
        Check(low.compare(0, 4, "get ") == 0 && low.find("/api/board/report/" + ref) != std::string::npos &&
                  low.find("content-type") == std::string::npos && low.find("\r\n\r\n") + 4 == low.size(),
              what);
        snprintf(what, sizeof(what), "%s GET: User-Agent UA-Reforged, Accept-Language en", name);
        Check(low.find("user-agent: ua-reforged") != std::string::npos && low.find("accept-language: en") != std::string::npos, what);
        a.Stop();
        b.Stop();
    }
    {
        Listener a;
        a.Start("ok");
        std::string resp;
        const int st = get("http://127.0.0.1:" + std::to_string(a.port) + "/r", 3000, &resp, nullptr, nullptr);
        snprintf(what, sizeof(what), "%s GET: the answer and its body (%d, '%s')", name, st, resp.c_str());
        Check(st == 201 && resp == "{\"ok\":true}", what);
        a.Stop();
    }
    {
        Listener a;
        a.Start("drop");
        std::string resp;
        const int st = get("http://127.0.0.1:" + std::to_string(a.port) + "/r", 3000, &resp, nullptr, nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        snprintf(what, sizeof(what), "%s GET: a connection closed without an answer fails (%d) after one request (%zu)", name, st, a.Count());
        Check(st < 0 && a.Count() == 1, what);
        a.Stop();
    }
    {
        Listener a;
        a.Start("big");
        std::string resp;
        const int st = get("http://127.0.0.1:" + std::to_string(a.port) + "/r", 3000, &resp, nullptr, nullptr);
        snprintf(what, sizeof(what), "%s GET: an answer over 16 KB fails (%d)", name, st);
        Check(st < 0 && resp.empty(), what);
        a.Stop();
    }
    {
        Listener a;
        a.Start("hang");
        std::atomic<bool> cancel{false};
        std::thread t([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            cancel = true;
        });
        std::string resp;
        const long long t0 = NowMs();
        const int st = get("http://127.0.0.1:" + std::to_string(a.port) + "/r", 10000, &resp, &cancel, nullptr);
        const long long ms = NowMs() - t0;
        t.join();
        snprintf(what, sizeof(what), "%s GET: a cancel stops it at once (%d after %lld ms)", name, st, ms);
        Check(st == -3 && ms < 1000, what);
        a.Stop();
    }
    {
        Listener a;
        a.Start("hang");
        std::string resp;
        const long long t0 = NowMs();
        const int st = get("http://127.0.0.1:" + std::to_string(a.port) + "/r", 2000, &resp, nullptr, nullptr);
        const long long ms = NowMs() - t0;
        snprintf(what, sizeof(what), "%s GET: no answer is cut at the deadline (%d after %lld ms, cap 3000)", name, st, ms);
        Check(st < 0 && ms <= 3300, what);
        a.Stop();
    }
}

// the Retry-After header comes through with the answer (status lookups and reports alike)
static void HeaderSuite(const char *name, Sender send, Getter get)
{
    char what[200];
    for (int g = 0; g < 2; g++)
    {
        if ( (g == 0 && !send) || (g == 1 && !get) )
            continue;
        const char *kind = g ? "GET" : "POST";
        auto call = [&](const std::string &url, std::string *resp, long *ra) {
            return g ? get(url, 3000, resp, nullptr, ra) : send(url, "{\"v\":1}", 3000, resp, nullptr, ra);
        };
        {
            Listener a;
            a.Start("retry");
            std::string resp;
            long ra = -7;
            const int st = call("http://127.0.0.1:" + std::to_string(a.port) + "/r", &resp, &ra);
            snprintf(what, sizeof(what), "%s %s: 429 with Retry-After 3600 (%d, header %ld, body kept)", name, kind, st, ra);
            Check(st == 429 && ra == 3600 && resp.find("\"retry_after\":600") != std::string::npos, what);
            a.Stop();
        }
        {
            Listener a;
            a.Start("ok");
            std::string resp;
            long ra = -7;
            call("http://127.0.0.1:" + std::to_string(a.port) + "/r", &resp, &ra);
            snprintf(what, sizeof(what), "%s %s: no Retry-After header: -1 (%ld)", name, kind, ra);
            Check(ra == -1, what);
            a.Stop();
        }
        if ( !strstr(name, "NSURLSession") )
        {
            Listener a;
            a.Start("continue");
            std::string resp;
            long ra = -7;
            const int st = call("http://127.0.0.1:" + std::to_string(a.port) + "/r", &resp, &ra);
            snprintf(what, sizeof(what), "%s %s: a 100 Continue block first: the final answer's status, header and body (%d, %ld, '%s')", name, kind, st, ra, resp.c_str());
            Check(st == 503 && ra == 120 && resp == "{\"ok\":true}", what);
            a.Stop();
        }
        for (const char *m : {"cap16384", "cap16388"})
        {
            Listener a;
            a.Start(m);
            std::string resp;
            const int st = call("http://127.0.0.1:" + std::to_string(a.port) + "/r", &resp, nullptr);
            const bool fits = !strcmp(m, "cap16384");
            snprintf(what, sizeof(what), "%s %s: a %s-byte answer %s (%d, %zu bytes)", name, kind, m + 3, fits ? "is taken" : "fails", st, resp.size());
            Check(fits ? (st == 200 && resp.size() == 16384) : (st < 0 && resp.empty()), what);
            a.Stop();
        }
    }
    Check(UsageStats::RetryAfterSeconds(" 120\r") == 120 && UsageStats::RetryAfterSeconds("Wed, 21 Oct 2026 07:28:00 GMT") == -1 &&
              UsageStats::RetryAfterSeconds("") == -1 && UsageStats::RetryAfterSeconds("12345678901") == 999999999,
          "Retry-After values: seconds, a date (not used), empty, absurd");
}

static void Suite(const char *name, Sender send)
{
    printf("== %s\n", name);
    const std::string body = "{\"v\":1,\"text\":\"SECRET-REPORT-TEXT\"}";
    char what[200];
    {
        Listener b, a;
        b.Start("ok");
        a.Start("redirect:" + std::to_string(b.port));
        std::string resp;
        const int st = send("http://127.0.0.1:" + std::to_string(a.port) + "/api/board/report", body, 3000, &resp, nullptr, nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        snprintf(what, sizeof(what), "%s: a 307 is the answer (got %d), not followed", name, st);
        Check(st == 307, what);
        snprintf(what, sizeof(what), "%s: the second listener received nothing (%zu requests)", name, b.Count());
        Check(b.Count() == 0, what);
        const std::string req = a.First();
        std::string low = req;
        for (char &ch : low) ch = (char)tolower(ch);
        snprintf(what, sizeof(what), "%s: Content-Length sent, no chunked upload", name);
        Check(low.find("content-length: " + std::to_string(body.size())) != std::string::npos &&
                  low.find("transfer-encoding") == std::string::npos,
              what);
        snprintf(what, sizeof(what), "%s: body arrived whole at the named listener", name);
        Check(req.find("SECRET-REPORT-TEXT") != std::string::npos, what);
        a.Stop();
        b.Stop();
    }
    {
        Listener a;
        a.Start("ok");
        std::string resp;
        const int st = send("http://127.0.0.1:" + std::to_string(a.port) + "/r", body, 3000, &resp, nullptr, nullptr);
        snprintf(what, sizeof(what), "%s: 201 with its body (%d, '%s')", name, st, resp.c_str());
        Check(st == 201 && resp == "{\"ok\":true}", what);
        a.Stop();
    }
    {
        Listener a;
        a.Start("big");
        std::string resp;
        const int st = send("http://127.0.0.1:" + std::to_string(a.port) + "/r", body, 3000, &resp, nullptr, nullptr);
        snprintf(what, sizeof(what), "%s: an answer over 16 KB fails (%d, %zu bytes kept)", name, st, resp.size());
        Check(st < 0 && resp.empty(), what);
        a.Stop();
    }
    {
        Listener a;
        a.Start("trickle");
        std::string resp;
        const long long t0 = NowMs();
        const int st = send("http://127.0.0.1:" + std::to_string(a.port) + "/r", body, 2000, &resp, nullptr, nullptr);
        const long long ms = NowMs() - t0;
        snprintf(what, sizeof(what), "%s: a trickled answer is cut at the deadline (%d after %lld ms, cap 3000)", name, st, ms);
        Check(st < 0 && ms <= 3300, what);
        a.Stop();
    }
    {
        Listener a;
        a.Start("hang");
        std::atomic<bool> cancel{false};
        std::thread t([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            cancel = true;
        });
        std::string resp;
        const long long t0 = NowMs();
        const int st = send("http://127.0.0.1:" + std::to_string(a.port) + "/r", body, 10000, &resp, &cancel, nullptr);
        const long long ms = NowMs() - t0;
        t.join();
        snprintf(what, sizeof(what), "%s: a cancel stops the request at once (%d after %lld ms)", name, st, ms);
        Check(st == -3 && ms < 1000, what);
        a.Stop();
    }
}

int main()
{
#if defined(__APPLE__)
    Suite("macOS NSURLSession sender", UsageStats::DefaultSendEx);
    HeaderSuite("macOS NSURLSession sender", UsageStats::DefaultSendEx, nullptr);
    GetSuite("macOS status lookup (curl child)", UsageStats::DefaultGetEx);
#endif
#if defined(UA_CURL_SENDER_TEST) || (defined(__linux__) && !defined(__ANDROID__))
#if defined(UA_CURL_SENDER_TEST)
    Sender curl = UsageStats::CurlSend;
#else
    Sender curl = UsageStats::DefaultSendEx;
#endif
    Suite("curl child sender", curl);
#if defined(UA_CURL_SENDER_TEST)
    Getter curlGet = UsageStats::CurlGet;
#else
    Getter curlGet = UsageStats::DefaultGetEx;
#endif
    GetSuite("curl child sender", curlGet);
    HeaderSuite("curl child sender", curl, curlGet);
    {
        // the address of a status lookup holds the report's reference: it goes to curl on stdin, never on its command line
        const char *tmp = getenv("TMPDIR");
        std::string tpl = std::string(tmp && tmp[0] ? tmp : "/tmp") + "/uaXXXXXX";
        std::vector<char> dir(tpl.begin(), tpl.end());
        dir.push_back(0);
        if ( mkdtemp(dir.data()) )
        {
            const std::string d = dir.data(), fake = d + "/curl", args = d + "/args", in = d + "/stdin";
            if ( FILE *f = fopen(fake.c_str(), "w") )
            {
                fprintf(f, "#!/bin/sh\nprintf '%%s\\n' \"$@\" > '%s'\ncat > '%s'\nprintf '{\"ok\":true}\\n200'\n", args.c_str(), in.c_str());
                fclose(f);
            }
            chmod(fake.c_str(), 0755);
            setenv("UA_CURL", fake.c_str(), 1);
            std::string resp;
            const int st = curlGet("https://uareforged.pages.dev/api/board/report/k3j9x2m4q8w7e5r1", 3000, &resp, nullptr, nullptr);
            unsetenv("UA_CURL");
            std::string a, i;
            if ( FILE *f = fopen(args.c_str(), "r") ) { char b[4096]; size_t n = fread(b, 1, sizeof(b), f); a.assign(b, n); fclose(f); }
            if ( FILE *f = fopen(in.c_str(), "r") ) { char b[4096]; size_t n = fread(b, 1, sizeof(b), f); i.assign(b, n); fclose(f); }
            char what[300];
            snprintf(what, sizeof(what), "curl GET: the reference is not on the command line, the address is on stdin (%d)", st);
            Check(st == 200 && resp == "{\"ok\":true}" && a.find("k3j9") == std::string::npos && a.find("-K\n-\n") != std::string::npos &&
                      i == "url = \"https://uareforged.pages.dev/api/board/report/k3j9x2m4q8w7e5r1\"\n",
                  what);
            snprintf(what, sizeof(what), "curl GET: -q first (no config files), no -L, no -k");
            Check(a.compare(0, 3, "-q\n") == 0 && a.find("\n-L\n") == std::string::npos && a.find("\n-k\n") == std::string::npos &&
                      a.find("--data") == std::string::npos, what);
            remove(fake.c_str());
            remove(args.c_str());
            remove(in.c_str());
            rmdir(d.c_str());
        }
    }
    {
        // a "curl" that never reads its stdin, with a body larger than any pipe: the sender must still give up
        const char *tmpd = getenv("TMPDIR");
        std::string tplt = std::string(tmpd && tmpd[0] ? tmpd : "/tmp") + "/uaXXXXXX";
        std::vector<char> dirv(tplt.begin(), tplt.end());
        dirv.push_back(0);
        char *dir = dirv.data();
        if ( mkdtemp(dir) )
        {
            const std::string fake = std::string(dir) + "/curl";
            if ( FILE *f = fopen(fake.c_str(), "w") )
            {
                fputs("#!/bin/sh\nexec sleep 30\n", f);
                fclose(f);
            }
            chmod(fake.c_str(), 0755);
            setenv("UA_CURL", fake.c_str(), 1);
            std::string resp;
            const long long t0 = NowMs();
            const int st = curl("http://127.0.0.1:9/r", std::string(4 * 1024 * 1024, 'x'), 2000, &resp, nullptr, nullptr);
            const long long ms = NowMs() - t0;
            char what[200];
            snprintf(what, sizeof(what), "curl child that never reads stdin: given up (%d after %lld ms, cap 3000)", st, ms);
            Check(st == -2 && ms <= 3300, what);
            std::atomic<bool> cancel{true};
            const int sc = curl("http://127.0.0.1:9/r", std::string(4 * 1024 * 1024, 'x'), 20000, &resp, &cancel, nullptr);
            snprintf(what, sizeof(what), "curl child: a cancel stops it (%d)", sc);
            Check(sc == -3, what);
            unsetenv("UA_CURL");
            remove(fake.c_str());
            rmdir(dir);
        }
    }
#endif
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
