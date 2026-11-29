// "Your reports" and the name to credit (src/report_list.h, src/report_logic.h): the list file (damaged files, the
// cap, two profiles, a write that fails), the board's status answers and the words the player reads.
// No SDL, no game data.
//   c++ -std=c++14 -Wall -Isrc tests/report_list_test.cpp src/report_list.cpp src/report_logic.cpp src/save_safety.cpp
//       src/system/fsmgr.cpp -o report_list_test && ./report_list_test <temp folder>
//   (Windows, MinGW: without src/system/fsmgr.cpp; the reader is fopen + fread there, as FSMgr::FileHandle is)
#include "report_list.h"
#include "report_check.h"
#include "report_logic.h"
#include "save_safety.h"
#ifndef _WIN32
#include "system/fsmgr.h" // the game's file handle (its directory code is POSIX-only outside the game build)
#endif

#include <chrono>
#include <cstdio>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <string>
#ifndef _WIN32
#include <strings.h>
#endif
#include <sys/stat.h>

using namespace ReportList;

#ifndef _WIN32
// fsmgr.cpp's one outside helper (src/utils.cpp in the game)
int StriCmp(const std::string &a, const std::string &b)
{
    return strcasecmp(a.c_str(), b.c_str());
}
#endif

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

static std::string Ref(int i)
{
    char b[32];
    snprintf(b, sizeof(b), "abcdefgh%08d", i);
    for (char *p = b; *p; p++)
        if ( *p >= '0' && *p <= '9' )
            *p = (char)('a' + (*p - '0')); // a-z only: still a valid reference
    return b;
}

static Entry Make(int i, int64_t sent)
{
    Entry e;
    e.ref = Ref(i);
    e.sent = sent;
    e.type = i % 3;
    e.words = "Report number " + std::to_string(i);
    return e;
}

static bool ReadFile(const std::string &path, std::string *out)
{
    FILE *f = fopen(path.c_str(), "rb");
    if ( !f )
        return false;
    out->clear();
    char buf[4096];
    size_t n;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 )
        out->append(buf, n);
    fclose(f);
    return true;
}

static Io FileIo(const std::string &path)
{
    Io io;
    io.read = [path](std::string *t) { return ReadFile(path, t); };
    io.write = [path](const std::string &d) { return SaveSafety::WriteSaveEx(path, d).Ok(); };
    io.remove = [path]() { return std::remove(path.c_str()) == 0; };
    return io;
}

static void TestRoundTrip()
{
    List l;
    l.waitUntil = 1764201234;
    Entry a = Make(1, 1764200000);
    a.state = ST_PUBLIC;
    a.ticket = 12;
    a.ticketStatus = "fixed";
    a.fixedIn = "0.8.7";
    a.checked = 1764200100;
    a.wasPublic = true;
    a.words = "Rotors | glow\non the Hubi";
    Entry b = Make(2, 1764100000);
    b.state = ST_NOT_PUBLIC;
    b.checked = 1764200200;
    l.entries = {a, b};
    bool damaged = true;
    const List r = Parse(Serialize(l), &damaged);
    Check(!damaged, "a written list reads back undamaged");
    Check(r.waitUntil == l.waitUntil, "wait time kept");
    Check(r.entries.size() == 2, "both reports read back");
    if ( r.entries.size() == 2 )
    {
        const Entry &x = r.entries[0];
        Check(x.ref == a.ref && x.sent == a.sent && x.type == a.type && x.state == ST_PUBLIC && x.ticket == 12 &&
                  x.ticketStatus == "fixed" && x.fixedIn == "0.8.7" && x.checked == a.checked && x.wasPublic,
              "every field of a public report kept");
        Check(x.words == "Rotors   glow on the Hubi", "the words stay one line, the separator never in them");
        Check(r.entries[1].state == ST_NOT_PUBLIC && r.entries[1].ticket == 0 && !r.entries[1].wasPublic, "a report not on the board");
    }
    const std::string text = Serialize(l);
    Check(text.find("screenshot") == std::string::npos, "the file holds no screenshot");
    Check(text.find("v = 1\n") != std::string::npos, "format line");
}

static void TestDamaged()
{
    const std::string good = "report = " + Ref(1) + "|1764200000|0|0|0|-|-|0|0|First words\n";
    struct
    {
        const char *what;
        std::string text;
        size_t expect;
    } cases[] = {
        {"empty file", "", 0},
        {"only garbage", "\x01\x02\xff\xfe garbage\n\n=\n", 0},
        {"bad reference (upper case)", "report = ABCDEFGHABCDEFGH|1|0|0|0|-|-|0|0|x\n" + good, 1},
        {"short reference", "report = abc|1|0|0|0|-|-|0|0|x\n" + good, 1},
        {"too few fields", "report = " + Ref(2) + "|1|0|0\n" + good, 1},
        {"letters in a number", "report = " + Ref(2) + "|17x|0|0|0|-|-|0|0|x\n" + good, 1},
        {"kind out of range", "report = " + Ref(2) + "|1|7|0|0|-|-|0|0|x\n" + good, 1},
        {"state out of range", "report = " + Ref(2) + "|1|0|9|0|-|-|0|0|x\n" + good, 1},
        {"public without a ticket", "report = " + Ref(2) + "|1|0|2|0|planned|-|0|1|x\n" + good, 1},
        {"public with an unknown status", "report = " + Ref(2) + "|1|0|2|5|exploded|-|0|1|x\n" + good, 1},
        {"bad version", "report = " + Ref(2) + "|1|0|2|5|fixed|zero|0|1|x\n" + good, 1},
        {"cut-off last line", good + "report = " + Ref(3) + "|17642", 1},
        {"the same reference twice", good + good, 1},
        {"bad wait", "wait = soon\n" + good, 1},
        {"CRLF line ends", "v = 1\r\n" + std::string("report = ") + Ref(1) + "|1764200000|0|0|0|-|-|0|0|First words\r\n", 1},
    };
    for (const auto &c : cases)
    {
        bool damaged = false;
        const List l = Parse(c.text, &damaged);
        Check(l.entries.size() == c.expect, std::string("damaged file, ") + c.what + ": " + std::to_string(l.entries.size()) +
                                                " report(s) read");
        if ( c.expect == 1 && !l.entries.empty() )
            Check(l.entries[0].ref == Ref(1) && l.entries[0].words == "First words", std::string(c.what) + ": the good report");
    }
    bool damaged = false;
    Parse("report = " + Ref(2) + "|1|0|0|0|-|-|0|0|x\nwhatever\n", &damaged);
    Check(damaged, "a line that is not key = value marks the file damaged");
    damaged = true;
    Parse("; comment\nv = 1\nfuture = something\n", &damaged);
    Check(!damaged, "a later version's line is not damage");
    // a huge file is read only so far
    std::string huge;
    while ( huge.size() < 3 * kFileMax )
        huge += good;
    damaged = false;
    const List h = Parse(huge, &damaged);
    Check(damaged && h.entries.empty(), "a file over 64 KB: damaged, nothing from it used");
    // words longer than the file should hold are cut
    const List w = Parse("report = " + Ref(4) + "|1|0|0|0|-|-|0|0|" + std::string(500, 'w') + "\n", nullptr);
    Check(w.entries.size() == 1 && ReportLogic::Utf16Length(w.entries[0].words) <= kWordsMax + 3, "overlong words cut when read");
}

static void TestCap()
{
    List l;
    for (int i = 0; i < 35; i++)
        Add(&l, Make(i, 1764000000 + i));
    Check(l.entries.size() == kMax, "the list keeps the newest 30");
    Check(l.entries.front().ref == Ref(34) && l.entries.back().ref == Ref(5), "newest first, the oldest dropped");
    Entry again = Make(20, 1764999999);
    again.words = "sent again";
    Add(&l, again);
    Check(l.entries.size() == kMax && l.entries.front().ref == Ref(20) && l.entries.front().words == "sent again",
          "the same reference again: replaced and moved to the top, nothing dropped");
    int seen = 0;
    for (const Entry &e : l.entries)
        seen += e.ref == Ref(20);
    Check(seen == 1, "a reference is on the list once");
    // a file with more than 30 reports (written by hand) is read up to 30
    List big;
    for (int i = 0; i < 40; i++)
        big.entries.push_back(Make(i, 1764000000 + i));
    bool damaged = false;
    const List r = Parse(Serialize(big), &damaged);
    Check(r.entries.size() == kMax, "a file is never written or read past 30 reports");
}

static void TestFiles(const std::string &dir)
{
    const std::string a = dir + "/report_list_test_a.txt", b = dir + "/report_list_test_b.txt";
    std::remove(a.c_str());
    std::remove(b.c_str());
    const Io ia = FileIo(a), ib = FileIo(b);
    Check(Load(ia).entries.empty(), "no file: an empty list");
    Check(Record(ia, Make(1, 1764200000)), "first report written");
    Check(Record(ia, Make(2, 1764200100)), "second report written");
    Check(Record(ib, Make(9, 1764200200)), "another profile's report written");
    const List la = Load(ia), lb = Load(ib);
    Check(la.entries.size() == 2 && la.entries[0].ref == Ref(2), "profile A: its two reports, newest first");
    Check(lb.entries.size() == 1 && lb.entries[0].ref == Ref(9), "profile B: only its own report");

    // a write that fails at any step leaves the file exactly as it was
    std::string before;
    ReadFile(a, &before);
    const int faults[] = {SaveSafety::TF_TEMP_FAIL, SaveSafety::TF_SHORT_WRITE, SaveSafety::TF_SYNC, SaveSafety::TF_RENAME};
    const char *names[] = {"temp file", "short write", "sync", "rename"};
    for (int i = 0; i < 4; i++)
    {
        SaveSafety::SetTestFault(faults[i]);
        const bool ok = Record(ia, Make(3 + i, 1764300000));
        SaveSafety::SetTestFault(SaveSafety::TF_NONE);
        std::string after;
        ReadFile(a, &after);
        Check(!ok, std::string("write failing at the ") + names[i] + ": reported as not written");
        Check(after == before, std::string("write failing at the ") + names[i] + ": the old list is unchanged on disk");
    }
    Check(Load(ia).entries.size() == 2, "after the failed writes the list still reads");

    // a damaged file is replaced by a clean one on the next write, keeping what could be read
    {
        FILE *f = fopen(a.c_str(), "ab");
        fputs("report = garbage\x01\n", f);
        fclose(f);
        bool damaged = false;
        Check(Load(ia, &damaged).entries.size() == 2 && damaged, "damaged file: the two good reports read");
        Check(Record(ia, Make(7, 1764400000)), "a new report after the damage");
        Check(Load(ia, &damaged).entries.size() == 3 && !damaged, "the file is clean again");
    }

    // Forget this list: only this profile's list goes
    Check(Forget(ia), "forget removes the file");
    Check(Load(ia).entries.empty(), "forgotten: empty");
    Check(Load(ib).entries.size() == 1, "the other profile's list is untouched");
    Check(!Forget(ia), "forgetting a list that is not there says so");
    std::remove(b.c_str());

    // the name file is apart from the list
    const std::string nf = dir + "/report_list_test_name.txt";
    Check(SaveSafety::WriteSaveEx(nf, SerializeName("  Hubi\tPilot  ")).Ok(), "name written");
    std::string nt;
    ReadFile(nf, &nt);
    Check(ParseName(nt) == "Hubi Pilot", "name read back as one cleaned line");
    Check(ParseName(SerializeName("")) == "", "an empty name = none");
    Check(ParseName("name = " + std::string(80, 'x') + "\n") == std::string(40, 'x'), "a name in the file is cut to 40");
    Check(ParseName("garbage\x01\n") == "", "a damaged name file = no name");
    std::remove(nf.c_str());
}

static void TestStatus()
{
    const std::string r = Ref(1);
    auto body = [&r](const std::string &rest) { return "{\"ok\":true,\"ref\":\"" + r + "\"," + rest + "}"; };
    Answer a = ParseStatus(200, body("\"status\":\"public\",\"ticket\":12,\"url\":\"/feedback/12/\",\"ticket_status\":\"planned\",\"fixed_in\":null"), r);
    Check(a.check == CK_OK && a.isPublic && a.ticket == 12 && a.ticketStatus == "planned" && a.fixedIn.empty(), "public, planned");
    a = ParseStatus(200, body("\"status\":\"public\",\"ticket\":7,\"url\":\"/feedback/7/\",\"ticket_status\":\"fixed\",\"fixed_in\":\"0.8.7\""), r);
    Check(a.check == CK_OK && a.ticketStatus == "fixed" && a.fixedIn == "0.8.7", "public, fixed in 0.8.7");
    a = ParseStatus(200, body("\"status\":\"public\",\"ticket\":7,\"ticket_status\":\"fixed\",\"fixed_in\":null"), r);
    Check(a.check == CK_OK && a.fixedIn.empty(), "fixed without a version stays on the board");
    a = ParseStatus(200, body("\"status\":\"public\",\"ticket\":7,\"ticket_status\":\"planned\",\"fixed_in\":\"0.8.7\""), r);
    Check(a.fixedIn.empty(), "fixed_in is only read with the fixed status");
    a = ParseStatus(200, body("\"status\":\"public\",\"ticket\":7,\"ticket_status\":\"exploded\",\"fixed_in\":null"), r);
    Check(a.check == CK_OK && a.ticketStatus == "new", "a status this version does not know: on the board");
    a = ParseStatus(200, body("\"status\":\"public\",\"ticket\":\"x\""), r);
    Check(a.check == CK_FAILED, "public without a ticket number: not the board's answer");
    a = ParseStatus(200, body("\"status\":\"not_public\""), r);
    Check(a.check == CK_OK && !a.isPublic, "not public");
    a = ParseStatus(200, "{\"ok\":true,\"ref\":\"" + Ref(2) + "\",\"status\":\"not_public\"}", r);
    Check(a.check == CK_FAILED && a.wait == kNoAnswerWaitS, "another reference's answer is not used");
    a = ParseStatus(200, "<html>a captive portal</html>", r);
    Check(a.check == CK_FAILED, "an HTML page with 200 is not an answer");
    a = ParseStatus(200, "", r);
    Check(a.check == CK_FAILED, "an empty 200 is not an answer");
    a = ParseStatus(400, "{\"ok\":false,\"error\":\"invalid\",\"message\":\"ref: 16-32 characters a-z 0-9\"}", r);
    Check(a.check == CK_BAD_REF, "400: the reference is refused");
    a = ParseStatus(429, "{\"ok\":false,\"error\":\"rate_limited\",\"limit\":\"burst\",\"retry_after\":600}", r);
    Check(a.check == CK_WAIT && a.wait == 600, "429: wait as the board says");
    a = ParseStatus(429, "", r);
    Check(a.check == CK_WAIT && a.wait == 600, "429 without a body: 10 minutes");
    a = ParseStatus(503, "{\"ok\":false,\"error\":\"offline\",\"retry_after\":3600}", r);
    Check(a.check == CK_WAIT && a.wait == 3600, "503 offline: an hour");
    a = ParseStatus(500, "{\"ok\":false,\"error\":\"server_error\",\"retry_after\":300}", r);
    Check(a.check == CK_WAIT && a.wait == 300, "500: 5 minutes");
    a = ParseStatus(500, "{\"ok\":false,\"error\":\"server_error\",\"retry_after\":5}", r);
    Check(a.check == CK_WAIT && a.wait == 5, "an explicit short wait is kept (5 minutes only when none is given)");
    a = ParseStatus(429, "{\"ok\":false,\"error\":\"rate_limited\",\"retry_after\":600}", r, 3600);
    Check(a.check == CK_WAIT && a.wait == 3600, "Retry-After header 3600 and retry_after 600: the larger, 3600");
    a = ParseStatus(429, "{\"ok\":false,\"error\":\"rate_limited\",\"retry_after\":900}", r, 60);
    Check(a.wait == 900, "header 60 and body 900: 900");
    a = ParseStatus(503, "<html>busy</html>", r, 1200);
    Check(a.check == CK_WAIT && a.wait == 1200, "a header alone (no JSON body) is used");
    a = ParseStatus(503, "", r, 999999999);
    Check(a.wait == kMaxWaitS, "an absurd header is capped at a day");
    Check(WaitFor(-1, -1, 300) == 300 && WaitFor(-1, -1, 600) == 600, "fallback only when both are absent");
    Check(WaitFor(0, -1, 300) == 0, "a header of 0 is a wait of 0, not the fallback");
    a = ParseStatus(503, "{\"ok\":false,\"retry_after\":99999999}", r, -1);
    Check(a.check == CK_WAIT && a.wait == 86400, "a huge wait is capped at a day");
    a = ParseStatus(502, "<html>Bad gateway</html>", r);
    Check(a.check == CK_WAIT && a.wait == kMinWaitS, "a platform error page with no wait at all: 5 minutes");
    a = ParseStatus(302, "", r);
    Check(a.check == CK_FAILED && a.wait == kNoAnswerWaitS, "a redirect is never followed: not an answer");
    a = ParseStatus(-1, "", r);
    Check(a.check == CK_FAILED && a.wait == kNoAnswerWaitS, "no connection");
    a = ParseStatus(-2, "", r);
    Check(a.check == CK_FAILED, "timed out");
    a = ParseStatus(-3, "", r);
    Check(a.check == CK_CANCELLED, "cancelled");
    a = ParseStatus(404, "{\"ok\":false}", r);
    Check(a.check == CK_FAILED, "404: not an answer");
}

static void TestApplyPlanDescribe()
{
    const int64_t now = 1764200000;
    List l;
    l.entries = {Make(1, now - 100), Make(2, now - 40 * 86400), Make(3, now - 5 * 86400)};
    // plan: all three at first
    Check(Plan(l, now, {}).size() == 3, "never checked: all asked");
    // asked in this opening: not again
    Check(Plan(l, now, {Ref(1), Ref(2)}).size() == 1, "each report at most once per opening");
    // an answer
    Answer pub;
    pub.check = CK_OK;
    pub.isPublic = true;
    pub.ticket = 12;
    pub.ticketStatus = "planned";
    Check(Apply(&l, Ref(1), pub, now), "the answer is put on the list");
    Check(l.entries[0].state == ST_PUBLIC && l.entries[0].ticket == 12 && l.entries[0].checked == now && l.entries[0].wasPublic,
          "public with its ticket");
    Check(Describe(l.entries[0], now) == SH_ON_BOARD, "described: on the board as #12");
    Check(Plan(l, now + 30, {}).size() == 2, "checked 30 s ago: not asked again");
    Check(Plan(l, now + 61, {}).size() == 3, "checked over a minute ago: asked again (next opening)");
    // fixed: once a day
    pub.ticketStatus = "fixed";
    pub.fixedIn = "0.8.7";
    Apply(&l, Ref(1), pub, now);
    Check(Describe(l.entries[0], now) == SH_FIXED, "described: fixed in 0.8.7");
    Check(Plan(l, now + 3600, {}).size() == 2, "fixed: not asked again within a day");
    Check(Plan(l, now + 86401, {}).size() == 3, "fixed: asked again after a day");
    // taken off the board later
    Answer np;
    np.check = CK_OK;
    Apply(&l, Ref(1), np, now + 100);
    Check(l.entries[0].state == ST_NOT_PUBLIC && l.entries[0].ticket == 0 && l.entries[0].wasPublic, "off the board again");
    Check(Describe(l.entries[0], now + 100) == SH_NOT_ON_BOARD, "described: not on the board (was on it)");
    // not public and young: received; not public and older than the board keeps unread reports: not on the board
    Apply(&l, Ref(3), np, now);
    Check(Describe(l.entries[2], now) == SH_RECEIVED, "not public, 5 days old: received");
    Apply(&l, Ref(2), np, now);
    Check(Describe(l.entries[1], now) == SH_NOT_ON_BOARD, "not public, 40 days old: not on the board");
    Check(Plan(l, now + 3600, {}).size() == 3, "not public, whatever its age: asked again (age changes only the wording)");
    Check(Describe(Make(5, now - 40 * 86400), now) == SH_RECEIVED, "never checked: received (the last thing known)");
    // waits
    Answer w;
    w.check = CK_WAIT;
    w.wait = 600;
    Check(Apply(&l, Ref(3), w, now), "a wait is kept");
    Check(l.waitUntil == now + 600, "wait until now + 600");
    Check(Plan(l, now + 599, {}).empty(), "nothing asked while waiting");
    Check(!Plan(l, now + 600, {}).empty(), "asked again once the wait is over");
    Answer f;
    f.check = CK_FAILED;
    f.wait = 30;
    Check(!Apply(&l, Ref(3), f, now), "a shorter wait does not shorten a longer one");
    Check(l.waitUntil == now + 600, "the longer wait stays");
    // the wait survives a write and a read
    Check(Parse(Serialize(l)).waitUntil == now + 600, "the wait is kept in the file");
    // a wait read from the file is never more than a day away (a damaged file, or a clock that went back)
    List far = Parse("wait = 999999999999\nreport = " + Ref(1) + "|1764200000|0|0|0|-|-|0|0|x\n");
    Check(Plan(far, now, {}).empty(), "unclamped, a far wait would block every request");
    ClampWait(&far, now);
    Check(far.waitUntil == now + kMaxWaitS, "clamped on load: a day from now");
    Check(Plan(far, now + kMaxWaitS, {}).size() == 1, "asked again after that day");
    List nearWait;
    nearWait.waitUntil = now + 100;
    ClampWait(&nearWait, now);
    Check(nearWait.waitUntil == now + 100, "a short wait is left as it is");
    Answer unknown;
    unknown.check = CK_OK;
    Check(!Apply(&l, Ref(99), unknown, now), "an answer for a report not on the list changes nothing");
}

static void TestCredit()
{
    using ReportLogic::CleanCredit;
    using ReportLogic::BoardUnits;
    using ReportLogic::AppendCredit;
    Check(CleanCredit("") == "", "no name");
    Check(CleanCredit("   \t \n ") == "", "only spaces: no name");
    Check(CleanCredit("Pilot7") == "Pilot7", "a plain name");
    Check(CleanCredit("  Hubi \n\n Pilot\t") == "Hubi Pilot", "one line, spaces made one, trimmed");
    Check(CleanCredit("Ab\xE2\x80\x8B" "c\x01" "d") == "Abcd", "zero-width and control characters dropped");
    Check(CleanCredit(std::string(45, 'x')) == std::string(40, 'x'), "cut to 40 characters");
    // the safe bound (NFD length per class): 1 ASCII / CJK, 2 Cyrillic / kana, 4 other BMP, 6 above U+FFFF
    Check(BoardUnits("abc") == 3 && BoardUnits("\xE5\xB1\xB1\xE7\x94\xB0") == 2, "ASCII and CJK ideographs count 1");
    Check(BoardUnits("\xD0\x98\xD0\xB2") == 4 && BoardUnits("\xE3\x81\x8B") == 2, "Cyrillic and kana count 2");
    Check(BoardUnits("\xC3\xA9") == 4, "other BMP characters count 4 (U+1F82 decomposes to 4)");
    Check(BoardUnits("\xF0\x9F\x98\x80") == 6, "characters above U+FFFF count 6");
    // names at the edge of the bound
    {
        std::string n(39, 'a');
        Check(AppendCredit(&n, "\xEF\xA9\xAC") == 1 && n == std::string(39, 'a'), "39 letters + U+FA6C (41 after NFC): U+FA6C is not taken");
        Check(CleanCredit(std::string(39, 'a') + "\xEF\xA9\xAC") == std::string(39, 'a'), "... and cut from a name before sending");
        std::string m;
        for (int i = 0; i < 10; i++) AppendCredit(&m, "\xF0\x9D\x85\xA0"); // U+1D160 (6 units after NFC)
        Check(BoardUnits(m) <= 40 && ReportLogic::CodePoints(m) == 6, "musical U+1D160: 6 kept (server 36 units)");
        std::string k;
        for (int i = 0; i < 15; i++) AppendCredit(&k, "\xE3\x81\x8B\xE3\x82\x99"); // ka + combining dakuten
        Check(BoardUnits(k) <= 40 && ReportLogic::CodePoints(k) == 20, "decomposed kana + dakuten: 10 pairs kept (server 10 units)");
        std::string d;
        for (int i = 0; i < 20; i++) AppendCredit(&d, "\xE0\xA5\x98"); // U+0958 (2 units after NFC)
        Check(ReportLogic::CodePoints(d) == 10, "U+0958 x 20: 10 kept (server 20 units); a few names that would fit are refused");
        std::string t;
        Check(AppendCredit(&t, "a\tb\nc\x01") == 0 && t == "a b c", "tabs and newlines become spaces, controls dropped");
    }
    Check(CleanCredit("\xC3\xA9tienne " + std::string(3, ' ') + "B") == "\xC3\xA9tienne B", "UTF-8 names kept");
    // Fields: the credit goes in the body only when given
    ReportLogic::Info in;
    in.version = "0.8.7";
    in.platform = "mac";
    std::vector<ReportLogic::Field> f = ReportLogic::Fields(Ref(1), 0, "Rotors glow", " Pilot7 \n", in, nullptr);
    std::string body = ReportLogic::Body(f);
    Check(body.find("\"credit\":\"Pilot7\"") != std::string::npos, "credit in the body, cleaned");
    Check(body.find("\"text\":\"Rotors glow\",\"credit\"") != std::string::npos, "credit right after the text");
    body = ReportLogic::Body(ReportLogic::Fields(Ref(1), 0, "Rotors glow", "   ", in, nullptr));
    Check(body.find("credit") == std::string::npos, "an empty name sends no credit field (anonymous)");
    body = ReportLogic::Body(ReportLogic::Fields(Ref(1), 0, "Rotors glow", in, nullptr));
    Check(body.find("credit") == std::string::npos, "the old call sends no credit");
    body = ReportLogic::Body(ReportLogic::Fields(Ref(1), 0, "Rotors glow", "A \"quoted\" \\ name", in, nullptr));
    Check(body.find("\"credit\":\"A \\\"quoted\\\" \\\\ name\"") != std::string::npos, "credit escaped in JSON");
}

static void TestWordsAndAddresses()
{
    Check(FirstWords("Rotors glow on the Hubi in mission 7.") == "Rotors glow on the Hubi in mission 7.", "short text whole");
    const std::string w = FirstWords("The rotors of the Hubi glow bright white in mission seven when the sun is low and the camera turns");
    Check(w.size() > 3 && w.compare(w.size() - 3, 3, "...") == 0 && ReportLogic::Utf16Length(w) <= kWordsMax + 3, "long text: first words and ...");
    Check(w.find("  ") == std::string::npos && w.find(" ...") == std::string::npos, "cut between words");
    Check(FirstWords("line one\nline   two") == "line one line two", "one line");
    Check(StatusUrl("https://uareforged.pages.dev/api/board/report", Ref(1)) == "https://uareforged.pages.dev/api/board/report/" + Ref(1),
          "status address");
    Check(StatusUrl("https://uareforged.pages.dev/api/board/report", "BAD") == "", "no status address for a bad reference");
    Check(StatusUrl("https://example.org/other", Ref(1)) == "", "no status address for another address");
    Check(SiteOf("http://127.0.0.1:8931/api/board/report") == "http://127.0.0.1:8931", "the site of a test board");
    Check(TicketUrl("https://uareforged.pages.dev", 12) == "https://uareforged.pages.dev/feedback/12/", "ticket page");
    Check(TicketUrl("https://uareforged.pages.dev", 0) == "", "no ticket, no page");
    Check(Date(0) == "1970-01-01", "date 0");
    Check(Date(1764201234) == "2025-11-26" || Date(1764201234) == "2025-11-27", "a date");
    Check(Date(1795737600) == "2026-11-27", "2026-11-27 00:00 UTC");
    Check(Date(1795737600, -3600) == "2026-11-26", "an hour west of UTC: the day before");
    Check(Date(951782400) == "2000-02-29", "leap day");
}

static void WriteRaw(const std::string &path, const std::string &data)
{
    FILE *f = fopen(path.c_str(), "wb");
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
}

// the game's reader: an FSMgr file handle opened "rb" and ReadBounded, as ProfileIo does
static std::string GameRead(const std::string &path, bool *cut)
{
#ifndef _WIN32
    FSMgr::FileHandle f(path, "rb");
    return ReadBounded([&f](char *buf, size_t n) { return f.read(buf, n); }, cut);
#else
    // Windows CI: FSMgr::FileHandle is fopen(path, "rb") + fread underneath; the same calls here
    FILE *f = fopen(path.c_str(), "rb");
    std::string t = ReadBounded([f](char *buf, size_t n) { return f ? fread(buf, 1, n, f) : (size_t)0; }, cut);
    if ( f ) fclose(f);
    return t;
#endif
}

static void TestRealReader(const std::string &dir)
{
    const std::string p = dir + "/report_list_test_raw.txt";
    const std::string good = "report = " + Ref(1) + "|1764200000|0|0|0|-|-|0|0|First words\n";
    // a huge file with no newline at all
    WriteRaw(p, std::string(5 * kFileMax, 'x'));
    bool cut = false;
    std::string t = GameRead(p, &cut);
    Check(t.size() == kFileMax + 1 && cut, "huge newline-free file: 64 KB + 1 byte read, the rest never looked at");
    bool damaged = false;
    Check(Parse(t, &damaged).entries.empty() && damaged, "... over the cap: damaged, nothing taken");
    // a file over the cap whose first 64 KB are good reports: still damaged, nothing taken (no cut prefix used)
    {
        std::string many;
        while ( many.size() <= kFileMax + 100 )
            many += good;
        WriteRaw(p, many);
        bool c2 = false;
        const std::string t2 = GameRead(p, &c2);
        bool d2 = false;
        Check(c2 && Parse(t2, &d2).entries.empty() && d2, "over the cap with good lines first: damaged, nothing used");
        Check(ParseName("name = Pilot7\n" + std::string(kFileMax, 'x')) == "", "a name file over the cap: no name");
    }
    // one pass: a 64 KB name line and a 64 KB list line are read quickly on the game's thread
    {
        const std::string longName = "name = " + std::string(kFileMax - 8, 'n');
        const auto t0 = std::chrono::steady_clock::now();
        const std::string nm = ParseName(longName);
        bool d3 = false;
        Parse("report = " + Ref(1) + "|1|0|0|0|-|-|0|0|" + std::string(kFileMax - 80, 'w'), &d3);
        const long ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        Check(nm == std::string(40, 'n') && ms < 50, "64 KB name line and 64 KB list line parsed in " + std::to_string(ms) + " ms (one pass, < 50)");
        printf("info: 64 KB name line + 64 KB list line parsed in %ld ms\n", ms);
    }
    // a NUL byte at the very start, then a good line
    WriteRaw(p, std::string("\0", 1) + "garbage\n" + good + std::string("\0\0", 2));
    t = GameRead(p, &cut);
    List l = Parse(t, &damaged);
    Check(!cut && l.entries.size() == 1 && l.entries[0].ref == Ref(1) && damaged, "NUL at the start: no crash, the good report read");
    Check(ParseName(std::string("\0name = x\n", 10)) == "" && ParseName("name = a\0b\n" + std::string()) == "a", "NUL bytes in the name file");
    // truncated in the middle of the second report
    WriteRaw(p, good + "report = " + Ref(2) + "|17642");
    l = Parse(GameRead(p, &cut), &damaged);
    Check(l.entries.size() == 1 && damaged, "truncated file: the complete report read, the cut one left out");
    // the name file through the same reader
    WriteRaw(p, SerializeName("Hubi Pilot"));
    Check(ParseName(GameRead(p, &cut)) == "Hubi Pilot", "name file through the game's reader");
    // an empty file
    WriteRaw(p, "");
    Check(GameRead(p, &cut).empty() && !cut, "empty file");
    std::remove(p.c_str());
}

static void TestClearName()
{
    std::string disk = SerializeName("Pilot7");
    bool canRemove = false, canWrite = false;
    Io io;
    io.read = [&disk](std::string *t) { *t = disk; return !disk.empty(); };
    io.write = [&](const std::string &d) { if ( !canWrite ) return false; disk = d; return true; };
    io.remove = [&]() { if ( !canRemove ) return false; disk.clear(); return true; };
    canRemove = true;
    Check(ClearName(io) == CLEAR_REMOVED && disk.empty(), "clear: the file is removed");
    disk = SerializeName("Pilot7");
    canRemove = false;
    canWrite = true;
    Check(ClearName(io) == CLEAR_EMPTIED && ParseName(disk) == "", "cannot remove: overwritten with no name (level 1)");
    disk = SerializeName("Pilot7");
    canWrite = false;
    Check(ClearName(io) == CLEAR_FAILED && ParseName(disk) == "Pilot7", "can neither remove nor overwrite: failed, said (level 2)");
}

static void TestWaitState()
{
    const uint64_t day = 86400000ull;
    // a far-future value: clamped, written back once, never a fresh day at the next openings
    {
        WaitState w;
        List file = Parse("wait = 999999999999\n");
        int64_t wall = 1795800000;
        uint64_t mono = 5000;
        bool rewrite = false;
        List l = file;
        Reconcile(&w, &l, wall, mono, "A", &rewrite);
        Check(rewrite && l.waitUntil == wall + kMaxWaitS && WaitLeftS(&w, mono) == kMaxWaitS, "opening 1: clamped to a day, written back");
        file = l; // the game writes the clamped value back
        wall += 86400; mono += day;
        l = file;
        Reconcile(&w, &l, wall, mono, "A", &rewrite);
        Check(!rewrite && WaitLeftS(&w, mono) == 0 && !w.set, "opening 2, a day later: the wait is over (not a fresh day)");
        wall += 86400; mono += day;
        l = file;
        Reconcile(&w, &l, wall, mono, "A", &rewrite);
        Check(!rewrite && WaitLeftS(&w, mono) == 0, "opening 3, two days later: still no wait");
    }
    // a running wait is timed by the game's clock: the wall clock jumping does not change it
    {
        WaitState w;
        NoteWait(&w, 600, 1000, "A");
        List l;
        l.waitUntil = 1795800000 + 600;
        Reconcile(&w, &l, 1795800000 + 7200, 1000 + 1000, "A", nullptr); // the wall clock jumped 2 h ahead
        Check(WaitLeftS(&w, 2000) == 599, "a running wait is kept when the wall clock jumps");
    }
    // expiry, then a newly loaded (longer) wait is honoured
    {
        WaitState w;
        NoteWait(&w, 10, 0, "A");
        Check(WaitLeftS(&w, 9000) == 1, "10 s wait: 1 s left after 9 s");
        Check(WaitLeftS(&w, 11000) == 0 && !w.set, "over after 10 s: cleared");
        List l;
        l.waitUntil = 1795800000 + 1200;
        Reconcile(&w, &l, 1795800000, 11000, "A", nullptr);
        Check(WaitLeftS(&w, 11000) == 1200, "a wait loaded after that is honoured (1200 s)");
    }
    // two profiles: A's wait does not hide B's longer one, nor block B when B has none
    {
        WaitState w;
        NoteWait(&w, 60, 0, "A");
        List b;
        Reconcile(&w, &b, 1795800000, 1000, "B", nullptr);
        Check(!w.set && WaitLeftS(&w, 1000) == 0, "profile B without a wait: A's wait is dropped");
        NoteWait(&w, 60, 1000, "A");
        List b2;
        b2.waitUntil = 1795800000 + 3000;
        Reconcile(&w, &b2, 1795800000, 1000, "B", nullptr);
        Check(w.profile == "B" && WaitLeftS(&w, 1000) == 3000, "profile B with a longer wait: B's 3000 s is honoured");
    }
    // a longer answer extends, a shorter one does not shorten
    {
        WaitState w;
        NoteWait(&w, 600, 0, "A");
        NoteWait(&w, 30, 0, "A");
        Check(WaitLeftS(&w, 0) == 600, "a shorter wait does not shorten a running one");
        NoteWait(&w, 3600, 0, "A");
        Check(WaitLeftS(&w, 0) == 3600, "a longer one extends it");
    }
}

// The status round's worker with a fake transport: the last answer is never lost whenever it is published
static void TestCheckJob()
{
    const std::string r1 = Ref(1), r2 = Ref(2);
    const std::string w429 = "{\"ok\":false,\"error\":\"rate_limited\",\"retry_after\":600}";
    // 1) published at the last moment: Poll reads done and the answers under one lock (many rounds, an immediate answer)
    {
        int lost = 0, rounds = 3000;
        for (int i = 0; i < rounds; i++)
        {
            auto job = ReportCheck::Job::Start({r1, r2}, [&w429](const std::string &, std::string *reply, long *, const std::atomic<bool> *) {
                *reply = w429;
                return 429;
            });
            int answers = 0;
            for (;;)
            {
                const ReportCheck::Taken t = job->Poll();
                answers += (int)t.answers.size();
                if ( t.done )
                    break;
            }
            lost += answers != 1;
        }
        Check(lost == 0, "last-moment answer: kept in all " + std::to_string(rounds) + " rounds (" + std::to_string(lost) + " lost)");
        printf("info: last-moment answer: %d rounds, %d lost\n", rounds, lost);
    }
    // 2) the answer arrives just as the round is stopped: Stop waits for the worker and hands it back
    {
        auto job = ReportCheck::Job::Start({r1, r2}, [&w429](const std::string &, std::string *reply, long *ra, const std::atomic<bool> *cancel) {
            while ( !cancel->load() )
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            *reply = w429;
            *ra = 3600;
            return 429; // the board's answer had come in anyway
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        const ReportCheck::Taken t = job->Stop(1000);
        Check(t.done && t.started.size() == 1 && t.answers.size() == 1 && t.answers[0].second.check == CK_WAIT &&
                  t.answers[0].second.wait == 3600,
              "answer at the moment of Stop: collected (wait 3600 from the header)");
    }
    // 3) published after Poll saw nothing, then Stop at once
    {
        std::atomic<bool> go{false};
        auto job = ReportCheck::Job::Start({r1}, [&](const std::string &, std::string *reply, long *, const std::atomic<bool> *) {
            while ( !go.load() )
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            *reply = w429;
            return 429;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const ReportCheck::Taken a = job->Poll();
        go = true;
        const ReportCheck::Taken b = job->Stop(1000);
        Check(a.answers.empty() && !a.done && b.done && b.answers.size() == 1, "answer right after an empty Poll, then Stop: collected");
    }
    // 4) a worker that outlives the bounded wait: stays alive (no new round may start), its answer is collected later
    {
        auto job = ReportCheck::Job::Start({r1}, [](const std::string &, std::string *reply, long *, const std::atomic<bool> *) {
            std::this_thread::sleep_for(std::chrono::milliseconds(400)); // a transport slow to stop
            *reply = "{\"ok\":false,\"error\":\"offline\",\"retry_after\":3600}";
            return 503;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const ReportCheck::Taken t = job->Stop(50);
        Check(!t.done && job->Alive() && t.answers.empty(), "worker still running after the bounded wait: kept alive");
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        const ReportCheck::Taken later = job->Poll();
        Check(later.done && !job->Alive() && later.answers.size() == 1 && later.answers[0].second.wait == 3600,
              "its late answer is collected afterwards (the wait is not lost)");
    }
    // 5) a cancelled request with no answer gives no wait (unknown outcome)
    {
        auto job = ReportCheck::Job::Start({r1}, [](const std::string &, std::string *, long *, const std::atomic<bool> *cancel) {
            while ( !cancel->load() )
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return -3;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const ReportCheck::Taken t = job->Stop(1000);
        Check(t.done && t.started.size() == 1 && t.answers.size() == 1 && t.answers[0].second.check == CK_CANCELLED,
              "cancelled with no answer: counted as asked, no wait");
    }
}

static void TestPrivate(const std::string &dir)
{
#ifdef _WIN32
    (void)dir; // Windows: the folder's inherited ACL (no mode to check)
    return;
#else
    const std::string p = dir + "/report_list_test_private.txt";
    std::remove(p.c_str());
    const mode_t old = umask(022);
    Check(SaveSafety::WriteSaveEx(p, "v = 1\n", true).Ok(), "private write");
    struct stat st;
    Check(stat(p.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600, "a new list file is 0600 (umask 022)");
    chmod(p.c_str(), 0644);
    Check(SaveSafety::WriteSaveEx(p, "v = 1\nwait = 1\n", true).Ok(), "private replace");
    Check(stat(p.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600, "replacing a 0644 file leaves it 0600");
    Check(SaveSafety::WriteSaveEx(p, "x\n").Ok() && stat(p.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600,
          "the ordinary writer keeps the old mode (other saves unchanged)");
    std::remove(p.c_str());
    const std::string q = dir + "/report_list_test_ordinary.txt";
    std::remove(q.c_str());
    Check(SaveSafety::WriteSaveEx(q, "x\n").Ok() && stat(q.c_str(), &st) == 0 && (st.st_mode & 0777) == 0644,
          "a new ordinary save file is still 0666 & ~umask");
    std::remove(q.c_str());
    umask(old);
#endif
}

int main(int argc, char **argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    TestRoundTrip();
    TestDamaged();
    TestCap();
    TestFiles(dir);
    TestRealReader(dir);
    TestPrivate(dir);
    TestClearName();
    TestWaitState();
    TestCheckJob();
    TestStatus();
    TestApplyPlanDescribe();
    TestCredit();
    TestWordsAndAddresses();
    printf("report_list_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
