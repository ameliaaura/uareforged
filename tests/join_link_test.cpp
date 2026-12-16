// Join links (src/join_link.h, packaging/windows/stub/join_arg.h, packaging/macos/link_check.h): good links of every
// code kind, hostile links (other schemes, spaces, quotes, options, '%' sequences, very long, damaged codes) refused,
// the start's arguments cut at the marker, and the whole Windows path from the registered command to the game's
// arguments under the Windows quoting rules. The Linux menu entry's Exec= line is tested in
// tests/packaging/desktop_entry_test.py. No SDL, no network.
//   c++ -std=c++14 -Wall -Isrc -Ipackaging/macos -Ipackaging/windows/stub tests/join_link_test.cpp src/join_link.cpp -o join_link_test
#include "join_link.h"
#include "invite_code.h"
#include "join_arg.h"
#include "link_check.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace IC = InviteCode;
namespace JL = JoinLink;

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

static uint32_t Ip(const char *s)
{
    uint32_t v = 0;
    IC::ParseIPv4(s, &v);
    return v;
}

// a 12-symbol code in the version 1 framing with any version and address (its checksum right)
static std::string Framed(int ver, uint32_t ip, uint16_t port)
{
    uint64_t v = (uint64_t)ver << 48 | (uint64_t)ip << 16 | port;
    v = v << 10 | IC::Crc10(v, 50);
    return IC::Grouped(0, v, IC::kSymbols);
}

static JL::Result P(const std::string &link, std::string *code = nullptr)
{
    std::string c;
    const JL::Result r = JL::Parse(link, &c);
    if ( code )
        *code = c;
    if ( r != JL::OK )
        Check(c.empty(), "no code is handed out for a refused link: " + link);
    return r;
}

// ---- argv as a program sees it: the Windows rules (the C runtime and CommandLineToArgvW, since 2008)
// whitespace separates; '"' starts and ends quoted text; inside quotes "" is one quote; 2n backslashes and a quote: n
// backslashes, the quote counts as above; 2n+1 backslashes and a quote: n backslashes and a literal quote; other
// backslashes are literal. The program name (first) ends at the first whitespace outside quotes, with no backslash rules.
static std::vector<std::wstring> WinArgv(const std::wstring &line)
{
    std::vector<std::wstring> out;
    size_t i = 0;
    std::wstring a;
    bool q = false;
    for ( ; i < line.size(); i++ )
    {
        if ( line[i] == L'"' )
            q = !q;
        else if ( !q && (line[i] == L' ' || line[i] == L'\t') )
            break;
        else
            a += line[i];
    }
    out.push_back(a);
    while ( true )
    {
        while ( i < line.size() && (line[i] == L' ' || line[i] == L'\t') )
            i++;
        if ( i >= line.size() )
            break;
        a.clear();
        q = false;
        while ( i < line.size() )
        {
            const wchar_t c = line[i];
            if ( !q && (c == L' ' || c == L'\t') )
                break;
            if ( c == L'\\' )
            {
                size_t n = 0;
                while ( i < line.size() && line[i] == L'\\' )
                    n++, i++;
                if ( i < line.size() && line[i] == L'"' )
                {
                    a.append(n / 2, L'\\');
                    if ( n % 2 )
                    {
                        a += L'"';
                        i++;
                    }
                }
                else
                    a.append(n, L'\\');
                continue;
            }
            if ( c == L'"' )
            {
                if ( q && i + 1 < line.size() && line[i + 1] == L'"' )
                {
                    a += L'"';
                    i += 2;
                    continue;
                }
                q = !q;
                i++;
                continue;
            }
            a += c;
            i++;
        }
        out.push_back(a);
    }
    return out;
}

// the text after the program name, as wWinMain gets it
static std::wstring WinTail(const std::wstring &line)
{
    size_t i = 0;
    bool q = false;
    for ( ; i < line.size(); i++ )
    {
        if ( line[i] == L'"' )
            q = !q;
        else if ( !q && (line[i] == L' ' || line[i] == L'\t') )
            break;
    }
    while ( i < line.size() && (line[i] == L' ' || line[i] == L'\t') )
        i++;
    return line.substr(i);
}

static std::wstring W(const std::string &s)
{
    return std::wstring(s.begin(), s.end());
}

static std::string N(const std::wstring &s)
{
    std::string o;
    for ( wchar_t c : s )
        o += (c < 128) ? (char)c : '?';
    return o;
}

// the game's start with these arguments: what Capture keeps and how many arguments are options
struct Start
{
    JL::Result r;
    int options;
    std::string code;
    std::vector<std::string> optionArgs;
};

static Start Run(const std::vector<std::string> &args)
{
    std::vector<std::string> a = args;
    std::vector<char *> argv;
    for ( auto &s : a )
        argv.push_back(&s[0]);
    argv.push_back(nullptr);
    JL::ResetForTest();
    Start st;
    st.options = JL::Capture((int)a.size(), argv.data());
    st.r = JL::Last();
    for ( int i = 0; i < st.options; i++ )
        st.optionArgs.push_back(a[i]);
    st.code = JL::Pending() ? JL::Take() : "";
    return st;
}

static bool HasOption(const Start &s, const char *opt)
{
    for ( const auto &a : s.optionArgs )
        if ( a.find(opt) != std::string::npos )
            return true;
    return false;
}

// The Windows path: the registered command with the link put in place of %1, the stub's check, its command line to
// Windows PowerShell, the launcher's arguments to the game (Quote-Arg leaves the link's plain characters as they are).
static const std::wstring kExe = L"C:\\Users\\Thandi\\AppData\\Local\\Programs\\UA Reforged\\UA Reforged.exe";
static const std::wstring kTemplate = L"\"" + kExe + L"\" -joinlink \"%1\"";

static Start WindowsChain(const std::string &link, int *stubResult)
{
    std::wstring line = kTemplate;
    line.replace(line.find(L"%1"), 2, W(link));
    const std::wstring tail = WinTail(line);
    wchar_t out[JOINARG_MAX + 32];
    const int jr = join_arg_check(tail.c_str(), out, sizeof out / sizeof out[0]);
    *stubResult = jr;
    std::wstring args = tail;
    if ( jr == 1 )
        args = out;
    else if ( jr < 0 )
        args.clear();
    if ( jr == 0 )
        return Start{JL::NONE, 0, "", {}};   // (not reached for the registered command: it always starts with the marker)
    // the stub's PowerShell command line
    const std::wstring ps = L"\"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoLogo -NoProfile -NonInteractive -Sta "
                            L"-ExecutionPolicy Bypass -WindowStyle Hidden -File \"C:\\Users\\Thandi\\AppData\\Local\\Programs\\UA Reforged\\launcher\\UA-Reforged.ps1\"" +
                            std::wstring(args.empty() ? L"" : L" ") + args;
    std::vector<std::wstring> psArgv = WinArgv(ps);
    // the script's own arguments: everything after the script's path
    std::vector<std::string> game = {"UA-Reforged-engine.exe", "-env", "Ghor_env"};
    bool after = false;
    for ( const auto &a : psArgv )
    {
        if ( after )
            game.push_back(N(a));
        if ( a.find(L"UA-Reforged.ps1") != std::wstring::npos )
            after = true;
    }
    return Run(game);
}

// The same registered command if nothing checked it before the game (the game's own defence alone)
static Start WindowsRaw(const std::string &link)
{
    std::wstring line = kTemplate;
    line.replace(line.find(L"%1"), 2, W(link));
    std::vector<std::string> game;
    for ( const auto &a : WinArgv(line) )
        game.push_back(N(a));
    return Run(game);
}

int main()
{
    // ---------------------------------------------------------------- good links, every code kind
    const std::string room = "0H1YT0FFP64YAWMGBF32S12TGJ";
    std::string returned;
    Check(P("uareforged://join/r/" + room, &returned) == JL::OK && returned == "r=" + room, "return link");
    Check(P("uareforged://join/r/" + room + "/x") == JL::BAD_LINK, "return link with suffix");
    Check(P("uareforged://join/r=" + room) == JL::BAD_LINK, "web fragment is not a launcher argument");
    std::string shortCode;
    Check(P("uareforged://join/k7qf2m", &shortCode) == JL::OK && shortCode == "K7Q-F2M", "short protocol link");
    Check(P("uareforged://join/K7Q-F2M/") == JL::OK, "grouped short protocol link");
    Check(P("uareforged://join/K7Q-F2U") == JL::BAD_CODE, "wrong short code alphabet");
    const std::string v1 = IC::Encode(Ip("192.168.1.20"), 61234);
    const std::string v3 = IC::EncodeKeyed(Ip("203.0.113.7"), 61234, 0x12345ABCDEull);
    uint8_t a6[16] = {0x2a, 0x00, 0x14, 0x50, 0x40, 0x01, 0x08, 0x10, 0, 0, 0, 0, 0, 0, 0x20, 0x0e};
    const std::string v2a = IC::Encode6(a6, 61234, 0xABCDEF0123ull);
    const std::string v2b = IC::EncodeBoth(Ip("198.51.100.4"), 61234, a6, 61239, 0x0102030405ull);
    Check(!v1.empty() && !v3.empty() && !v2a.empty() && !v2b.empty(), "test codes made");
    for ( const std::string &code : {v1, v3, v2a, v2b} )
    {
        std::string got;
        Check(P("uareforged://join/" + code, &got) == JL::OK && got == code, "a good link: " + code);
        Check(P("uareforged://join/" + code + "/", &got) == JL::OK && got == code, "one '/' after the code: " + code);
        std::string lower = code, bare;
        for ( char &c : lower )
            c = (char)tolower((unsigned char)c);
        Check(P("UAReforged://JOIN/" + lower, &got) == JL::OK && got == code, "any case: " + code);
        for ( char c : code )
            if ( c != '-' )
                bare += c;
        Check(P("uareforged://join/" + bare, &got) == JL::OK && got == code, "no dashes: written grouped again: " + code);
        Check(strlen("uareforged://join/") + code.size() + 1 <= JL::kMaxLink, "the longest code fits the length cap");
    }
    {
        std::string got, alike = v1;
        for ( char &c : alike )
            if ( c == '0' )
                c = 'o';
        Check(P("uareforged://join/" + alike, &got) == JL::OK && got == v1, "look-alikes read as their symbol");
    }

    // ---------------------------------------------------------------- refused: not our link
    const char *notLinks[] = {
        "",
        "uareforged:",
        "uareforged://",
        "uareforged://join",
        "uareforged:join/",
        "uareforged:/join/",
        "uareforged:///join/",
        "uareforgedx://join/",
        "uareforged-evil://join/",
        "xuareforged://join/",
        "http://join/",
        "https://uareforged.pages.dev/join#",
        "javascript:alert(1)//join/",
        "file:///C:/Windows/join/",
        "uareforged://host/",
        "uareforged://join//",
        "uareforged://join/../",
        "uareforged://join/a/b/",
        "uareforged://join/:",
        " uareforged://join/",
        "-devmode",
        "--join-link=uareforged://join/",
    };
    for ( const char *head : notLinks )
    {
        const std::string l = std::string(head) + (strstr(head, "join/") || strstr(head, "join#") ? v1 : "");
        const JL::Result r = P(l);
        Check(r != JL::OK, "refused: " + l);
    }
    Check(P("uareforged://join/") == JL::BAD_CODE && P("uareforged://join//") != JL::OK, "refused: no code");
    // hostile characters anywhere: spaces, quotes, options, '%' sequences, backslashes, control and non-ASCII bytes
    const char *inserts[] = {" ", "\"", "'", " -devmode", "\" -devmode \"", "%22", "%20-devmode", "%00", "%", "\\", "\t", "\r\n",
                             ";", "&", "|", "`", "$(x)", "?a=b", "#x", "\xC3\xA9", "\xE2\x80\x8B", ".", "_", "+", "=", "@"};
    for ( const char *ins : inserts )
    {
        Check(P("uareforged://join/" + v3 + ins) != JL::OK, std::string("refused: code + '") + ins + "'");
        Check(P(std::string("uareforged://join/") + ins + v3) != JL::OK, std::string("refused: '") + ins + "' + code");
        Check(P(std::string("uareforged") + ins + "://join/" + v3) != JL::OK, std::string("refused: scheme with '") + ins + "'");
    }
    {
        std::string nul = "uareforged://join/" + v1;
        nul.insert(20, 1, '\0');
        Check(P(nul) != JL::OK, "refused: a NUL inside");
        std::string longLink = "uareforged://join/" + v2b + "-" + std::string(200, 'A');
        Check(P(longLink) == JL::BAD_LINK, "refused: very long (length cap before anything else)");
        Check(P("uareforged://join/" + std::string(100000, '0')) == JL::BAD_LINK, "refused: 100 000 characters");
        Check(P("uareforged://join/" + v1 + "-" + v1) != JL::OK, "refused: two codes");
    }

    // ---------------------------------------------------------------- refused: damaged, newer, no address
    {
        std::string bad = v3;
        bad[3] = bad[3] == 'A' ? 'B' : 'A';
        Check(P("uareforged://join/" + bad) == JL::BAD_CODE, "a damaged code: BAD_CODE");
        Check(P("uareforged://join/" + v3.substr(0, v3.size() - 1)) == JL::BAD_CODE, "a code with a symbol missing: BAD_CODE");
        Check(P("uareforged://join/" + Framed(0, Ip("192.168.1.2"), 61234)) == JL::NEWER, "a code of a kind not known yet: NEWER");
        Check(P("uareforged://join/" + Framed(1, Ip("0.1.2.3"), 61234)) == JL::NO_ADDRESS, "a code with no usable address: NO_ADDRESS");
        Check(P("uareforged://join/" + Framed(1, Ip("192.168.1.2"), 0)) == JL::NO_ADDRESS, "a code with port 0: NO_ADDRESS");
    }
    // a result's log text never holds the code
    for ( int r = JL::NONE; r <= JL::SPLIT; r++ )
        Check(strstr(JL::LogText((JL::Result)r), v1.substr(0, 4).c_str()) == nullptr, "log text holds no code");

    // ---------------------------------------------------------------- the start's arguments
    {
        Start s = Run({"game"});
        Check(s.r == JL::NONE && s.options == 1 && s.code.empty(), "no marker: every argument is an option");
        s = Run({"game", "-env", "Ghor_env"});
        Check(s.r == JL::NONE && s.options == 3, "no marker: options as before");
        s = Run({"game", "-env", "Ghor_env", "-joinlink", "uareforged://join/" + v3});
        Check(s.r == JL::OK && s.options == 3 && s.code == v3, "a link after the options: kept, the options stay");
        s = Run({"game", "-joinlink"});
        Check(s.r == JL::NONE && s.options == 1 && s.code.empty(), "the marker alone (a menu start without a link): nothing");
        s = Run({"game", "-joinlink", "uareforged://join/" + v3, "-devmode"});
        Check(s.r == JL::SPLIT && s.code.empty() && !HasOption(s, "-devmode"), "a link in two pieces: refused, nothing after it an option");
        s = Run({"game", "-joinlink", "-devmode"});
        Check(s.r == JL::BAD_LINK && !HasOption(s, "-devmode"), "an option as the link: refused, not an option");
        s = Run({"game", "-joinlink", "uareforged://join/" + v1, "-joinlink", "uareforged://join/" + v3});
        Check(s.r == JL::SPLIT && s.code.empty(), "two links: refused");
        s = Run({"game", "-joinlink", "uareforged://join/BAD"});
        Check(s.r == JL::BAD_CODE && s.code.empty() && s.options == 1, "a damaged code: nothing pending");
        s = Run({"-joinlink", "uareforged://join/" + v1});
        Check(s.r == JL::NONE && s.options == 2, "the program name is never the marker");
        // Take empties it
        s = Run({"game", "-joinlink", "uareforged://join/" + v1});
        Check(s.code == v1 && !JL::Pending() && JL::Take().empty(), "Take hands the code out once");
    }

    // ---------------------------------------------------------------- Windows: the registered command, end to end
    {
        int jr = 0;
        Start s = WindowsChain("uareforged://join/" + v3, &jr);
        Check(jr == 1 && s.r == JL::OK && s.code == v3 && s.options == 3, "Windows: a good link reaches the game as one argument");
        s = WindowsChain("uareforged://join/" + v2b + "/", &jr);
        Check(jr == 1 && s.r == JL::OK && s.code == v2b, "Windows: the longest code with a '/' after it");
        const std::string hostile[] = {
            "uareforged://join/" + v3 + "\" -devmode \"",
            "uareforged://join/" + v3 + "\" -env \"..\\..\\x",
            "uareforged://join/" + v3 + " -devmode",
            "uareforged://join/" + v3 + "\\\" -devmode",
            "uareforged://join/" + v3 + "\\\\\" -devmode \"",
            "uareforged://join/" + v3 + "\"\" -devmode",
            "\" -devmode \"",
            "uareforged://join/%22%20-devmode",
            "uareforged://join/" + v3 + "%20--x",
            "uareforged://join/" + v3 + "\t-devmode",
            "--devmode",
            "uareforged://join/" + std::string(5000, 'A'),
            "file:///C:/Windows/System32/calc.exe",
            "\\\\server\\share\\x",
            "uareforged://join/" + v3 + "\"&calc&\"",
            "",
        };
        for ( const std::string &h : hostile )
        {
            s = WindowsChain(h, &jr);
            Check(jr != 1 && s.r == JL::NONE && !HasOption(s, "-devmode") && !HasOption(s, "--") && s.options == 3,
                  "Windows: the stub refuses " + h + " and the game starts with no link and no extra option");
            s = WindowsRaw(h);
            Check(s.r != JL::OK && !HasOption(s, "-devmode") && !HasOption(s, "-env") && !HasOption(s, "--"),
                  "Windows, the game's own defence: " + h + " gives no option and no link");
        }
        // a quote the browser left in: the stub sees a broken link and drops everything
        wchar_t out[JOINARG_MAX + 32];
        Check(join_arg_check(L"-joinlink \"uareforged://join/A\" \"-devmode\"", out, 160) == -1, "stub: anything after the link: refused");
        Check(join_arg_check(L"-env Ghor_env", out, 160) == 0, "stub: an ordinary start is left alone");
        Check(join_arg_check(L"-UaQuest", out, 160) == 0, "stub: the Quest shortcut is left alone");
        Check(join_arg_check(L"", out, 160) == 0 && join_arg_check(nullptr, out, 160) == 0, "stub: no arguments");
        Check(join_arg_check(L"-joinlinkx uareforged://join/A", out, 160) == 0, "stub: only the exact marker");
        Check(join_arg_check(L"-joinlink uareforged://join/AB-CD", out, 160) == 1 && wcscmp(out, L"-joinlink uareforged://join/AB-CD") == 0,
              "stub: unquoted link passes on as it is");
        Check(join_arg_check(L"-joinlink \"uareforged://join/AB\"", out, 8) == -1, "stub: a too small output is a refusal, never cut");
        Check(join_arg_check(L"-joinlink \"http://join/AB\"", out, 160) == -1, "stub: another scheme");
        Check(join_arg_check(L"-joinlink \"uareforged:\"", out, 160) == -1, "stub: the scheme alone");
    }

    // ---------------------------------------------------------------- Mac: the link helper's check
    {
        const char *rest = nullptr;
        Check(ua_link_ok(("uareforged://join/" + v3).c_str(), "uareforged", &rest) && v3 == rest, "Mac helper: a good link");
        Check(ua_link_ok(("UAREFORGED://JOIN/" + v3).c_str(), "uareforged", &rest), "Mac helper: any case");
        Check(ua_link_ok(("uareforged-test://join/" + v1).c_str(), "uareforged-test", &rest) && v1 == rest,
              "Mac helper: a test scheme (the test bundle) and the code after it");
        const std::string bad[] = {"uareforged://join/", "uareforged://join/A B", "uareforged://join/A\"", "uareforged://join/%41",
                                   "uareforged://joi/AB", "uareforgedx://join/AB", "uareforged:join/AB", "http://join/AB",
                                   "uareforged://join/" + std::string(200, 'A'), "uareforged://join/A\\B", "uareforged://join/\xC3\xA9"};
        for ( const std::string &b : bad )
            Check(!ua_link_ok(b.c_str(), "uareforged", &rest), "Mac helper: refuses " + b);
        Check(!ua_link_ok(nullptr, "uareforged", &rest), "Mac helper: no link");
        // what the helper hands on: "-joinlink" and the rebuilt link, two arguments, never through a shell
        Start s = Run({"UA_source", "-joinlink", std::string("uareforged://join/") + v2a});
        Check(s.r == JL::OK && s.code == v2a, "Mac: the helper's two arguments reach the game");
    }

    // ---------------------------------------------------------------- RESTART NOW keeps the link's state
    {
        auto start = [](const std::vector<std::string> &args) {
            static std::vector<std::string> keep;
            keep = args;
            static std::vector<char *> argv;
            argv.clear();
            for ( auto &x : keep )
                argv.push_back(&x[0]);
            argv.push_back(nullptr);
            JL::ResetForTest();
            return JL::Capture((int)keep.size(), argv.data());
        };
        const std::string link = "uareforged://join/" + v3;
        start({"UA_source", "-joinlink", link});
        Check(JL::Pending() && JL::RestartLink() == link && JL::StartHadLink(), "restart: an unanswered link goes on");
        Check(JL::RestartNote(1000).empty(), "restart: nothing answered, no note");
        JL::Take();   // BACK (or JOIN)
        Check(JL::RestartLink().empty(), "restart: an answered link is not passed on");
        const std::string note = JL::RestartNote(1000);
        Check(!note.empty() && note.find(v3) == std::string::npos, "restart: the note is left, without the code");
        // the launcher starts the engine again with the original arguments: the note drops the replayed link
        start({"UA_source", "-joinlink", link});
        Check(JL::DropAfterRestart(note, 1005) && !JL::Pending(), "restart: the replayed link is dropped by the note");
        Check(!JL::RestartNote(1006).empty(), "restart: ... and stays answered for a further restart");
        // another link, a stale note, a note from the future, a broken note: the link is asked about
        start({"UA_source", "-joinlink", "uareforged://join/" + v1});
        Check(!JL::DropAfterRestart(note, 1005) && JL::Pending(), "restart: a note for another code drops nothing");
        start({"UA_source", "-joinlink", link});
        Check(!JL::DropAfterRestart(note, 1000 + JL::kNoteSecs + 1) && JL::Pending(), "restart: a stale note drops nothing");
        Check(!JL::DropAfterRestart(note, 999) && JL::Pending(), "restart: a note from the future drops nothing");
        Check(!JL::DropAfterRestart("joinlink = answered x", 1005) && JL::Pending(), "restart: a broken note drops nothing");
        Check(JL::Fingerprint(v3) == JL::Fingerprint(std::string(v3).erase(4, 1)), "restart: dashes do not count");
        start({"UA_source"});
        Check(!JL::StartHadLink() && JL::RestartLink().empty() && JL::RestartNote(1000).empty(), "restart: no link, nothing");
    }

    printf("join_link_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
