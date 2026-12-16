// Unit tests for the usage stats' v4 additions (docs/usage-stats.md v4), no game data needed. A process of its own:
// the stats runtime is one per process, and this one starts as a player who was never asked.
//   c++ -std=c++14 -Wall -DUA_TEST_HOOKS -Isrc tests/usage_stats_v4_test.cpp src/usage_stats.cpp \
//       src/usage_stats_platform.cpp src/usage_stats_crash.cpp [src/usage_stats_net_apple.mm -framework Foundation] -o t
// Covers: the wire version per body (v4 only where something new is used), every new body against the docs, refused
// values, the setup stage in usage-stats.txt and the state machine around it, the lesson's "done", the coop_host and
// coop_join records, and the runtime end to end with a fake sender: nothing kept or sent before the answer, after
// "no" and after turning off; each setup stage once; one coop_host per hosted session and one coop_join per attempt;
// an older server's 400 dropped without a retry or a queue entry; open co-op records kept for the next start at quit;
// turning the switch on (or off and on, also in the middle of a mission, the Quest's pause menu) starts a fresh
// interval: nothing from before it (time, levels, input, look changes, a lesson left, a link, an open mission) is sent.
#include "usage_stats.h"
#include "coop_stats.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace UsageStats;

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static const char *kId = "3f9c2a7d0b5e4c18a6d2f0e9b7c41a55";
static int g_rndN = 0;
static bool RndCount(uint8_t o[16]) { g_rndN++; for (int i = 0; i < 16; i++) o[i] = (uint8_t)(g_rndN * 7 + i); return true; }
static bool RndNone(uint8_t[16]) { return false; }

static Record Rec(std::initializer_list<std::pair<std::string, std::string>> kv)
{
    Record r;
    for (auto &p : kv) r.Set(p.first, p.second);
    return r;
}

static std::string ReadAll(const std::string &p)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return "";
    std::string s;
    char b[4096];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
    fclose(f);
    return s;
}
static bool Exists(const std::string &p)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (f) fclose(f);
    return f != nullptr;
}
static bool Has(const std::string &s, const std::string &part) { return s.find(part) != std::string::npos; }

// ---------------------------------------------------------------- pure parts
static void TestBodies()
{
    const Common c{"desktop", "windows", "0.9.3"};
    const std::string head = std::string("{\"v\":4,\"install\":\"") + kId + "\",\"app\":\"desktop\",\"platform\":\"windows\",\"version\":\"0.9.3\",";
    // wire version: only bodies that use something new say 4
    CHECK(WireVersion(Rec({{"event", "launch"}})) == 3);
    CHECK(WireVersion(Rec({{"event", "level_end"}, {"result", "quit"}})) == 3);
    CHECK(WireVersion(Rec({{"event", "level_end"}, {"result", "done"}})) == 4);
    CHECK(WireVersion(Rec({{"event", "coop_host"}})) == 4 && WireVersion(Rec({{"event", "coop_join"}})) == 4 &&
          WireVersion(Rec({{"event", "setup"}})) == 4);
    std::string b = BuildBody(kId, c, Rec({{"event", "level_end"}, {"preset", "high"}, {"level", "25"}, {"result", "done"}, {"duration_s", "301"}}));
    CHECK(b == head + "\"event\":\"level_end\",\"preset\":\"high\",\"level\":25,\"result\":\"done\",\"duration_s\":301}");
    b = BuildBody(kId, c, Rec({{"event", "level_end"}, {"preset", "high"}, {"level", "25"}, {"result", "quit"}, {"duration_s", "30"}}));
    CHECK(b.compare(0, 7, "{\"v\":3,") == 0);                         // unchanged events keep v3 (an older server takes them)
    // coop_host: every field, in the table's order
    CoopHostFacts f;
    f.reach = "reply";
    f.copied = f.guest = true;
    f.waitMs = 95000;
    f.missions = 2;
    f.maxPlayers = 3;
    b = BuildBody(kId, c, CoopHostRecord(f));
    CHECK(b == head + "\"event\":\"coop_host\",\"reach\":\"reply\",\"invite_copied\":\"yes\",\"guest_joined\":\"yes\",\"first_guest\":\"1-3m\","
                      "\"mission_started\":\"yes\",\"second_mission\":\"yes\",\"max_players\":3}");
    // a session where nothing happened: no reach (never settled), no max_players
    b = BuildBody(kId, c, CoopHostRecord(CoopHostFacts()));
    CHECK(b == head + "\"event\":\"coop_host\",\"invite_copied\":\"no\",\"guest_joined\":\"no\",\"first_guest\":\"none\","
                      "\"mission_started\":\"no\",\"second_mission\":\"no\"}");
    // a guest without a copy (typed address at home): no time; one mission: no second; 4 players at most
    CoopHostFacts g;
    g.guest = true;
    g.waitMs = 5000;
    g.missions = 1;
    g.maxPlayers = 9;
    const Record gr = CoopHostRecord(g);
    CHECK(gr.Get("first_guest") == "none" && gr.Get("second_mission") == "no" && gr.Get("max_players") == "4");
    b = BuildBody(kId, c, CoopJoinRecord("link", "stale_invite"));
    CHECK(b == head + "\"event\":\"coop_join\",\"route\":\"link\",\"outcome\":\"stale_invite\"}");
    b = BuildBody(kId, Common{"vr", "quest", "0.9.3"}, Rec({{"event", "setup"}, {"stage", "mission_started"}}));
    CHECK(b == std::string("{\"v\":4,\"install\":\"") + kId + "\",\"app\":\"vr\",\"platform\":\"quest\",\"version\":\"0.9.3\",\"event\":\"setup\",\"stage\":\"mission_started\"}");
    // refused: anything outside the fixed lists, unknown or missing keys
    CHECK(BuildBody(kId, c, CoopJoinRecord("lan_list", "joined")).empty());
    // a join from the list of games on the home network (src/coop_page_lanfind.h): its own route
    b = BuildBody(kId, c, CoopJoinRecord("home_list", "joined"));
    CHECK(b == head + "\"event\":\"coop_join\",\"route\":\"home_list\",\"outcome\":\"joined\"}");
    CHECK(BuildBody(kId, c, CoopJoinRecord("typed", "THANDI")).empty());
    CHECK(BuildBody(kId, c, CoopJoinRecord(nullptr, "joined")).empty());
    Record extra = CoopJoinRecord("typed", "joined");
    extra.Set("code", "ABCD-EFGH");
    CHECK(BuildBody(kId, c, extra).empty());
    Record bad = CoopHostRecord(f);
    bad.Set("max_players", "5");
    CHECK(BuildBody(kId, c, bad).empty());
    bad = CoopHostRecord(f);
    bad.Set("first_guest", "95s");
    CHECK(BuildBody(kId, c, bad).empty());
    bad = CoopHostRecord(f);
    bad.Set("reach", "maybe");
    CHECK(BuildBody(kId, c, bad).empty());
    CHECK(BuildBody(kId, c, Rec({{"event", "coop_host"}, {"invite_copied", "yes"}})).empty());   // required fields missing
    CHECK(BuildBody(kId, c, Rec({{"event", "setup"}, {"stage", "files_ready"}})).empty());      // before the answer: never
    CHECK(BuildBody(kId, c, Rec({{"event", "setup"}})).empty());
    CHECK(BuildBody(kId, c, Rec({{"event", "level_end"}, {"preset", "high"}, {"level", "25"}, {"result", "finished"}, {"duration_s", "1"}})).empty());
    // a queue line keeps the values with < and >
    Record back;
    f.waitMs = 1000;
    CHECK(ParseRecordLine(FormatRecordLine(CoopHostRecord(f)), &back) && back.Get("first_guest") == "<1m" &&
          BuildBody(kId, c, back) == BuildBody(kId, c, CoopHostRecord(f)));
}

static void TestHelpers()
{
    CHECK(!strcmp(WaitBucket(-1), "none") && !strcmp(WaitBucket(0), "<1m") && !strcmp(WaitBucket(59999), "<1m") &&
          !strcmp(WaitBucket(60000), "1-3m") && !strcmp(WaitBucket(179999), "1-3m") && !strcmp(WaitBucket(180000), "3-10m") &&
          !strcmp(WaitBucket(599999), "3-10m") && !strcmp(WaitBucket(600000), ">10m") && !strcmp(WaitBucket(86400000), ">10m"));
    CHECK(LessonLevel(25) && LessonLevel(26) && !LessonLevel(1) && !LessonLevel(24) && !LessonLevel(27));
    // the values src/main.cpp's StatsResult passes: Exit Mission (STATE_ABORTED) and the other mission ends look at a
    // live world (worldLive true, noEnemyStation as counted); closing the app mid-mission: worldLive false
    CHECK(!strcmp(LessonResult("quit", 25, false, true, true, false), "done"));    // the lesson asked to leave
    CHECK(!strcmp(LessonResult("quit", 25, false, false, true, true), "done"));    // Exit Mission, no enemy Host Station left,
    CHECK(!strcmp(LessonResult("quit", 26, false, false, true, true), "done"));    //   before the delayed exit prompt
    CHECK(!strcmp(LessonResult("quit", 26, false, false, true, false), "quit"));   // left before the lesson ended
    CHECK(!strcmp(LessonResult("quit", 25, false, false, false, true), "quit"));   // the app closing: the world is not used
    CHECK(!strcmp(LessonResult("quit", 25, false, true, false, false), "done"));   // ... but the lesson's own exit counts
    CHECK(!strcmp(LessonResult("quit", 25, true, true, true, true), "quit"));      // never in a network game
    CHECK(!strcmp(LessonResult("quit", 7, false, true, true, true), "quit"));      // other levels: as before
    CHECK(!strcmp(LessonResult("restart", 25, false, true, true, true), "restart"));
    CHECK(!strcmp(LessonResult("lost", 25, false, true, true, true), "lost"));
    CHECK(LessonResult(nullptr, 25, false, true, true, true) == nullptr);           // the benchmark stays unrecorded
    CHECK(!strcmp(SetupStageName(SETUP_TITLE), "title") && !strcmp(SetupStageName(SETUP_MISSION_STARTED), "mission_started") &&
          !strcmp(SetupStageName(SETUP_MISSION_ENDED), "mission_ended") && !strcmp(SetupStageName(SETUP_NONE), "") &&
          !strcmp(SetupStageName(SETUP_OFF), ""));
}

static void TestState()
{
    // the setup line: read only with a valid number; an older file (no line) is not followed
    State s = ParseState(std::string("answer = yes\ninstall = ") + kId + "\nsetup = title\n");
    CHECK(Sending(s) && s.setup == SETUP_TITLE);
    s = ParseState(std::string("answer = yes\ninstall = ") + kId + "\n");
    CHECK(Sending(s) && s.setup == SETUP_OFF);
    CHECK(!Has(FormatState(s), "setup"));
    s = ParseState(std::string("answer = yes\ninstall = ") + kId + "\nsetup = files_ready\n");
    CHECK(s.setup == SETUP_OFF);
    s = ParseState("answer = no\nsetup = title\n");
    CHECK(s.setup == SETUP_OFF && !Has(FormatState(s), "setup"));
    s = ParseState("answer = yes\nsetup = none\n");                       // no number: nothing kept
    CHECK(s.setup == SETUP_OFF);
    State t = ParseState(std::string("answer = yes\ninstall = ") + kId + "\nsetup = mission_ended\n");
    CHECK(ParseState(FormatState(t)).setup == SETUP_MISSION_ENDED);
    t.setup = SETUP_NONE;
    CHECK(Has(FormatState(t), "setup = none") && ParseState(FormatState(t)).setup == SETUP_NONE);
    // who is followed: the first-start answer (Quest screen, or the launcher's "yes" when the number is made)
    State a;
    CHECK(ApplyAnswer(a, true, RndCount) && Sending(a) && a.setup == SETUP_NONE);
    State n;
    CHECK(ApplyAnswer(n, false, RndCount) && n.setup == SETUP_OFF);
    State l = ParseState("answer = yes\n");
    CHECK(EnsureInstallId(l, RndCount) && l.setup == SETUP_NONE);
    State z = ParseState("answer = yes\n");
    CHECK(EnsureInstallId(z, RndNone) && z.setup == SETUP_OFF);
    // Options: off forgets it; on again is a new number that is not followed
    CHECK(SetEnabled(a, false, RndCount) && a.setup == SETUP_OFF);
    CHECK(SetEnabled(a, true, RndCount) && Sending(a) && a.setup == SETUP_OFF);
}

// ---------------------------------------------------------------- the runtime, with a fake sender
static std::mutex g_m;
static std::condition_variable g_cv;
static std::vector<std::string> g_sent;
static int g_status = 204;
// a slow network: a request for this event gets no answer until Release (then g_status)
static std::string g_hold;
static int FakeSend(const std::string &url, const std::string &body, int timeoutMs)
{
    std::unique_lock<std::mutex> g(g_m);
    if (url != kSiteUrl || timeoutMs != 3000) return -1;
    g_sent.push_back(body);
    if (!g_hold.empty() && Has(body, "\"event\":\"" + g_hold + "\""))
        g_cv.wait(g, [] { return g_hold.empty(); });
    return g_status;
}
static void Hold(const char *ev) { std::lock_guard<std::mutex> g(g_m); g_hold = ev; }
static void Release(int status) { std::lock_guard<std::mutex> g(g_m); g_status = status; g_hold.clear(); g_cv.notify_all(); }
static size_t Count(const std::string &s, const std::string &part)
{
    size_t n = 0;
    for (size_t p = s.find(part); p != std::string::npos; p = s.find(part, p + 1)) n++;
    return n;
}
static size_t SentCount() { std::lock_guard<std::mutex> g(g_m); return g_sent.size(); }
static std::string SentAt(size_t i) { std::lock_guard<std::mutex> g(g_m); return i < g_sent.size() ? g_sent[i] : ""; }
static bool WaitSent(size_t n)
{
    for (int i = 0; i < 300 && SentCount() < n; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    return SentCount() >= n;
}
static void Settle() { std::this_thread::sleep_for(std::chrono::milliseconds(150)); }
static size_t CountEvent(const char *ev, const char *part = "")
{
    std::lock_guard<std::mutex> g(g_m);
    size_t n = 0;
    for (const std::string &b : g_sent)
        if (Has(b, std::string("\"event\":\"") + ev + "\"") && Has(b, part)) n++;
    return n;
}

// every v4 hook with the given facts (what a whole co-op evening and a training run would call)
static void EveryHook()
{
    SetupReached(SETUP_TITLE);
    CoopHostBegin();
    CoopInviteCopied();
    CoopStats::HostFrame(NetPunch::REACH_CODES, true, true, false, 1);
    CoopHostMission(2);
    CoopHostEnd();
    CoopJoinLink(true);
    CoopStats::JoinStarted(true, true);
    CoopJoinEnd("joined");
    CoopStats::JoinCodeRefused(false);
    NoteLessonExit();
    MissionBegin(25, "high");
    MissionFrame(16.0, VIEW_NONE, 0);
    MissionEnd(LessonResult("quit", 25, false, LessonExitShown(), true, false), "high", 640, 480, 0, false);
}

// what a player does with the switch off: input, two look changes and a preset change, `missions` played missions, a
// lesson left, a link taken
static void PlayWhileOff(int missions)
{
    for (int i = 0; i < 25; i++) NoteInput(INPUT_KBM);
    for (int i = 0; i < 7; i++) NoteInput(INPUT_PAD);
    NotePreset("high");
    NotePreset("original");
    NotePreset("high");
    NotePreset("ultra");
    CoopJoinLink(true);
    for (int m = 0; m < missions; m++)
    {
        MissionBegin(7, "high");
        MissionFrame(-1, VIEW_NONE, 0);
        for (int i = 0; i < 40; i++) MissionFrame(200.0, VIEW_NONE, 0);
        NoteLessonExit();
        MissionEnd("won", "high", 640, 480, 0, false);
    }
}

// a session record (session file or queue line) that holds nothing from before its interval
static bool FreshSession(const std::string &text)
{
    Record r;
    std::string line = text.substr(0, text.find('\n'));
    if (!ParseRecordLine(line, &r) || r.Get("event") != "session_end") { printf("  session record: [%s]\n", text.c_str()); return false; }
    const bool ok = r.Get("minutes") == "0" && r.Get("levels") == "0" && !r.Has("input") && r.Get("look_switches") == "0" &&
                    r.Get("preset_changes") == "0";
    if (!ok) printf("  session record: [%s]\n", line.c_str());
    return ok;
}

static void TestRuntime(const std::string &dir)
{
    const std::string st = dir + "/usage-stats.txt", qf = dir + "/usage-stats-queue.txt";
    SetSender(FakeSend);
    SetRandom(RndCount);
    Init(dir, "desktop", "mac", "0.9.3", "test");

    // never asked: nothing is kept, counted, queued or sent, and no file is made
    CHECK(!Enabled() && !Asked());
    EveryHook();
    Settle();
    CHECK(SentCount() == 0 && !Exists(st) && !Exists(qf));

    // "No thanks": the same
    RecordAnswer(false);
    EveryHook();
    Settle();
    CHECK(SentCount() == 0 && !Exists(qf) && !Has(ReadAll(st), "setup"));

    // still off: play on (input, look and preset changes, two missions, a lesson left, a link taken), and leave a
    // training mission, a hosted session and a join open while the switch is turned on
    PlayWhileOff(4);
    CoopHostBegin();
    CoopInviteCopied();
    CoopStats::JoinStarted(true, true);
    MissionBegin(25, "high");
    MissionFrame(-1, VIEW_NONE, 0);
    for (int i = 0; i < 40; i++) MissionFrame(200.0, VIEW_TABLE, 0);
    NoteLessonExit();
    CHECK(!LessonExitShown());                                       // off: the lesson flag is not even kept
    // Yes on the first-start question (the Quest's way; the launchers' "yes" goes through Init, see TestState)
    RecordAnswer(true);
    CHECK(Enabled() && Has(ReadAll(st), "setup = none"));
    // a fresh interval: nothing from before the yes, not even the flags
    CHECK(!LessonExitShown() && !CoopJoinLinked());
    // the open co-op session and join began unfollowed: their ends send nothing
    CoopHostEnd();
    CoopJoinEnd("joined");
    // the training mission that began while off goes on and ends after the yes: no level_end, perf or setup stage
    for (int i = 0; i < 40; i++) MissionFrame(200.0, VIEW_TABLE, 0);
    NoteLessonExit();
    MissionEnd(LessonResult("quit", 25, false, LessonExitShown(), true, true), "high", 640, 480, 0, false);
    Settle();
    CHECK(SentCount() == 0);
    CHECK(!Has(ReadAll(st), "setup = mission"));
    // the first session record of the interval: no time, level, input or look / preset change from before it
    SessionTick();
    Settle();
    CHECK(FreshSession(ReadAll(dir + "/usage-stats-session.txt")));

    // setup stages: each once, the file keeps the furthest
    SetupReached(SETUP_TITLE);
    SetupReached(SETUP_TITLE);
    CHECK(WaitSent(1));
    Settle();
    CHECK(SentCount() == 1 && Has(SentAt(0), "\"event\":\"setup\",\"stage\":\"title\"") && Has(SentAt(0), "\"v\":4"));
    CHECK(Has(ReadAll(st), "setup = title"));
    // the first start's benchmark is no player's mission
    MissionBegin(5, "high");
    MissionNotForSetup();
    for (int i = 0; i < 40; i++) MissionFrame(16.0, VIEW_NONE, 0);
    MissionEnd(nullptr, "high", 640, 480, 0, false);
    Settle();
    CHECK(CountEvent("setup") == 1);
    // Training Mission 1: started, the lesson asks to leave, left: level_end "done" (v4) and both mission stages
    MissionBegin(25, "high");
    CHECK(!LessonExitShown());
    MissionFrame(-1, VIEW_NONE, 0);
    for (int i = 0; i < 40; i++) MissionFrame(16.0, VIEW_NONE, 0);
    NoteLessonExit();
    CHECK(LessonExitShown());
    MissionEnd(LessonResult("quit", 25, false, LessonExitShown(), true, false), "high", 640, 480, 0, false);
    Settle();
    CHECK(CountEvent("setup", "\"stage\":\"mission_started\"") == 1 && CountEvent("setup", "\"stage\":\"mission_ended\"") == 1);
    CHECK(CountEvent("level_end", "\"result\":\"done\"") == 1 && CountEvent("level_end", "\"v\":4") == 1);
    CHECK(Has(ReadAll(st), "setup = mission_ended"));
    // the next mission: the lesson flag starts again, no more stages
    MissionBegin(26, "high");
    CHECK(!LessonExitShown());
    MissionFrame(16.0, VIEW_NONE, 0);
    MissionEnd(LessonResult("quit", 26, false, LessonExitShown(), true, false), "high", 640, 480, 0, false);
    Settle();
    CHECK(CountEvent("setup") == 3 && CountEvent("level_end", "\"level\":26,\"result\":\"quit\"") == 1);
    SetupReached(SETUP_TITLE);
    Settle();
    CHECK(CountEvent("setup") == 3);

    // a hosted session: copy, the reach line settles, a guest sits down, two shared missions (3 then 2 players)
    size_t before = SentCount();
    CoopHostBegin();
    CoopStats::HostFrame(NetPunch::REACH_CHECKING, true, true, false, 0);
    CoopInviteCopied();
    CoopStats::HostFrame(NetPunch::REACH_CODES, true, true, false, 0);
    CoopInviteCopied();                                              // copied again: the time runs from the first copy
    CoopStats::HostFrame(NetPunch::REACH_ROUTER, true, true, false, 1);
    CoopStats::HostFrame(NetPunch::REACH_CHECKING, true, true, false, 2);   // checking again later: the last settled value stays
    CoopHostMission(3);
    CoopHostMission(1);                                              // the host alone: no shared mission
    CoopHostMission(2);
    Settle();
    CHECK(SentCount() == before);                                    // nothing before the session ends
    CoopHostEnd();
    CoopHostEnd();                                                   // once per session
    CHECK(WaitSent(before + 1));
    Settle();
    CHECK(SentCount() == before + 1);
    const std::string host = SentAt(before);
    CHECK(Has(host, "\"event\":\"coop_host\",\"reach\":\"direct\",\"invite_copied\":\"yes\",\"guest_joined\":\"yes\",\"first_guest\":\"<1m\","
                    "\"mission_started\":\"yes\",\"second_mission\":\"yes\",\"max_players\":3}"));
    // a session where the host gave up: no copy, nobody, the set-up said home only
    CoopHostBegin();
    CoopStats::HostFrame(NetPunch::REACH_NOAUTO, true, true, true, 0);
    CoopHostEnd();
    CHECK(WaitSent(before + 2));
    CHECK(Has(SentAt(before + 1), "\"reach\":\"home_only\",\"invite_copied\":\"no\",\"guest_joined\":\"no\",\"first_guest\":\"none\","
                                  "\"mission_started\":\"no\",\"second_mission\":\"no\"}"));
    // a guest that came before any copy (a typed address at home): no time
    CoopHostBegin();
    CoopStats::HostFrame(NetPunch::REACH_NOAUTO, false, false, false, 1);
    CoopInviteCopied();
    CoopHostEnd();
    CHECK(WaitSent(before + 3));
    CHECK(Has(SentAt(before + 2), "\"reach\":\"off\",\"invite_copied\":\"yes\",\"guest_joined\":\"yes\",\"first_guest\":\"none\""));

    // join attempts: one coop_join each
    before = SentCount();
    CoopJoinLink(true);
    CoopStats::JoinStarted(true, true);
    CoopJoinEnd("joined");
    CoopJoinEnd("no_answer");                                        // already ended
    CoopJoinLink(false);
    CoopStats::JoinStarted(true, true);
    CoopJoinEnd(CoopStats::JoinOutcome(NetJoin::REFUSE_SECRET, false));
    CoopStats::JoinStarted(false, false);
    CoopStats::JoinStarted(false, true);                             // the earlier one never ended: other
    CoopJoinEnd("cancelled");
    CoopStats::JoinCodeRefused(false);
    CoopJoinEnd("joined");                                           // a join the game makes by itself: nothing
    CoopStats::JoinStartedHomeList();                                // a game chosen in the home network's list
    CoopJoinEnd("joined");
    CHECK(WaitSent(before + 6));
    Settle();
    CHECK(SentCount() == before + 6);
    CHECK(Has(SentAt(before), "\"route\":\"link\",\"outcome\":\"joined\""));
    CHECK(Has(SentAt(before + 1), "\"route\":\"paste\",\"outcome\":\"stale_invite\""));
    CHECK(Has(SentAt(before + 2), "\"route\":\"address\",\"outcome\":\"other\""));
    CHECK(Has(SentAt(before + 3), "\"route\":\"typed\",\"outcome\":\"cancelled\""));
    CHECK(Has(SentAt(before + 4), "\"route\":\"typed\",\"outcome\":\"bad_code\""));
    CHECK(Has(SentAt(before + 5), "\"route\":\"home_list\",\"outcome\":\"joined\""));
    for (size_t i = 0; i < SentCount(); i++)
    {
        // never a code, an address, a name or a time of day
        const std::string b = SentAt(i);
        CHECK(!Has(b, "THANDI") && !Has(b, "127.0.0.1") && !Has(b, "\"at\"") && !Has(b, "\"time\""));
    }

    // an older server refuses the v4 bodies (400 "unknown field" / "event must be"): dropped, no retry, not queued
    { std::lock_guard<std::mutex> g(g_m); g_status = 400; }
    before = SentCount();
    CoopStats::JoinStarted(false, true);
    CoopJoinEnd("full");
    CHECK(WaitSent(before + 1));
    Settle();
    CHECK(SentCount() == before + 1 && !Has(ReadAll(qf), "coop_join"));
    { std::lock_guard<std::mutex> g(g_m); g_status = 204; }

    // the VR pause menu's case: a mission begun while on, the switch turned off and on again in the middle of it. The
    // mission, the hosted session and the join open across the switch are never reported; the flags start again.
    before = SentCount();
    MissionBegin(9, "high");
    MissionFrame(-1, VIEW_NONE, 0);
    for (int i = 0; i < 40; i++) MissionFrame(200.0, VIEW_UNIT, 0);
    CHECK(WaitSent(before + 1) && CountEvent("level_start", "\"level\":9") == 1);
    before = SentCount();
    NoteLessonExit();
    CoopJoinLink(true);
    CHECK(LessonExitShown() && CoopJoinLinked());                    // on: kept
    CoopHostBegin();
    CoopInviteCopied();
    CoopStats::JoinStarted(true, true);
    SetEnabledByUser(false);
    CHECK(!LessonExitShown() && !CoopJoinLinked());                  // off: reset with the counters
    for (int i = 0; i < 9; i++) NoteInput(INPUT_PAD);
    NotePreset("original");
    NoteLessonExit();
    CoopJoinLink(true);
    for (int i = 0; i < 40; i++) MissionFrame(200.0, VIEW_TABLE, 0);
    SetEnabledByUser(true);
    CHECK(!LessonExitShown() && !CoopJoinLinked());
    for (int i = 0; i < 40; i++) MissionFrame(200.0, VIEW_UNIT, 0);
    MissionEnd("won", "high", 640, 480, 0, false);
    CoopHostEnd();
    CoopJoinEnd("joined");
    SessionTick();
    Settle();
    CHECK(SentCount() == before);
    CHECK(FreshSession(ReadAll(dir + "/usage-stats-session.txt")));
    // the next mission, begun while on, is reported as usual
    MissionBegin(10, "high");
    MissionFrame(-1, VIEW_NONE, 0);
    for (int i = 0; i < 40; i++) MissionFrame(200.0, VIEW_NONE, 0);
    MissionEnd("won", "high", 640, 480, 0, false);
    CHECK(WaitSent(before + 3));
    Settle();
    CHECK(SentCount() == before + 3 && CountEvent("level_start", "\"level\":10") == 1 &&
          CountEvent("level_end", "\"level\":10,\"result\":\"won\"") == 1 && CountEvent("perf", "\"level\":10") == 1);

    // off in Options: a session being followed is dropped; nothing is sent any more
    CoopHostBegin();
    CoopStats::JoinStarted(true, true);
    SetEnabledByUser(false);
    before = SentCount();
    CoopHostEnd();
    CoopJoinEnd("joined");
    EveryHook();
    PlayWhileOff(3);
    Settle();
    CHECK(SentCount() == before && !Has(ReadAll(st), "setup"));
    // on again in Options: a new number whose setup is not followed (not a new player)
    SetEnabledByUser(true);
    CHECK(Enabled() && !Has(ReadAll(st), "setup"));
    SetupReached(SETUP_TITLE);
    SetupReached(SETUP_MISSION_ENDED);
    Settle();
    CHECK(SentCount() == before);

    // the app closes during a hosted session and a join: both kept for the next start, once each. A slow network: the
    // host record's request gets no answer for longer than the 1 s the app waits at quit, then fails.
    { std::lock_guard<std::mutex> g(g_m); g_status = -1; }
    Hold("coop_host");
    CoopHostBegin();
    CoopInviteCopied();
    CoopStats::JoinStarted(false, true);
    before = SentCount();
    const size_t hostsBefore = CountEvent("coop_host");
    const auto q0 = std::chrono::steady_clock::now();
    Shutdown();
    const long quitMs = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - q0).count();
    CHECK(quitMs >= 900 && quitMs < 2000);                           // the request was still waiting when the app went on
    std::string q = ReadAll(qf);
    CHECK(Has(q, "event=coop_host") && Has(q, "invite_copied=yes") && Has(q, "event=coop_join") && Has(q, "outcome=cancelled"));
    CHECK(Count(q, "event=coop_host") == 1 && Count(q, "event=coop_join") == 1 && Count(q, "event=session_end") == 1);
    Release(-1);                                                     // then the request fails: no retry, no second copy
    Settle();
    q = ReadAll(qf);
    CHECK(Count(q, "event=coop_host") == 1 && Count(q, "event=coop_join") == 1 && Count(q, "event=session_end") == 1);
    CHECK(CountEvent("coop_host") == hostsBefore + 1 && SentCount() == before + 1); // one try
    CHECK(!Has(q, "event=setup"));
    // the session record of the last interval (on again in Options): nothing from the time it was off
    const size_t sp = q.find("event=session_end");
    CHECK(sp != std::string::npos && FreshSession(q.substr(sp)));
}

// ---------------------------------------------------------------- runs in a process of their own (fork, POSIX)
#ifndef _WIN32
static std::string g_childOut;
static int ChildSend(const std::string &, const std::string &body, int)
{
    FILE *f = fopen(g_childOut.c_str(), "ab");
    if (f) { fprintf(f, "%s\n", body.c_str()); fclose(f); }
    return 204;
}
static std::string ChildDir(const std::string &dir, const char *name, const char *answer)
{
    const std::string d = dir + "/" + name;
    mkdir(d.c_str(), 0700);
    FILE *f = fopen((d + "/usage-stats.txt").c_str(), "wb");
    if (f) { fputs(answer, f); fclose(f); }
    g_childOut = d + "/sent.txt";
    fflush(stdout);
    return d;
}
static int Reap(pid_t pid)
{
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// The Quest: stats off, a training mission played at the table, the switch turned on in the pause menu in the middle
// of it, the mission played on and left after the lesson: nothing of that mission, and a session record without it.
static void TestVrSwitchedOnMidMission(const std::string &dir)
{
    const std::string d = ChildDir(dir, "vr-mid", "answer = no\n");
    pid_t pid = fork();
    if (pid == 0)
    {
        SetSender(ChildSend);
        SetRandom(RndCount);
        Init(d, "vr", "quest", "0.9.3", "test");
        NotePreset("high");                                         // VR: "high" (the VR look)
        MissionRequested();
        MissionBegin(25, "high");
        MissionFrame(-1, VIEW_STATION, 77);
        for (int i = 0; i < 900; i++) MissionFrame(10.0, VIEW_TABLE, 77);
        for (int i = 0; i < 500; i++) MissionFrame(10.0, VIEW_UNIT, 501);
        for (int i = 0; i < 30; i++) NoteInput(INPUT_PAD);
        NotePreset("original");                                     // the VR Original look
        NoteLessonExit();
        SetEnabledByUser(true);                                      // the pause menu's switch
        for (int i = 0; i < 900; i++) MissionFrame(10.0, VIEW_UNIT, 502);
        NoteLessonExit();
        MissionEnd(LessonResult("quit", 25, false, LessonExitShown(), true, true), "original", 1680, 1760, 90, false);
        Shutdown();
        fflush(stdout);
        _exit(0);
    }
    Reap(pid);
    const std::string out = ReadAll(g_childOut);
    CHECK(!Has(out, "\"level_start\"") && !Has(out, "\"level_end\"") && !Has(out, "\"perf\"") && !Has(out, "\"setup\""));
    const size_t a = out.find("\"event\":\"session_end\"");
    CHECK(a != std::string::npos);
    const std::string se = a == std::string::npos ? "" : out.substr(a, out.find('\n', a) - a);
    // (the Quest's input is always "vr_controllers": a fixed value, not counted)
    CHECK(Has(se, "\"levels\":0") && Has(se, "\"look_switches\":0") && Has(se, "\"preset_changes\":0"));
    if (!Has(se, "\"levels\":0")) printf("  vr child sent: %s\n", out.c_str());
}

// Quitting while a request has no answer yet, and it then goes through (a slow network): the record is not kept for the
// next start as well (it would count twice); the others still waiting are kept once.
static void TestQuitSlowThenSent(const std::string &dir)
{
    const std::string d = ChildDir(dir, "slow-sent", "answer = yes\ninstall = 3f9c2a7d0b5e4c18a6d2f0e9b7c41a55\n");
    const std::string qf = d + "/usage-stats-queue.txt";
    pid_t pid = fork();
    if (pid == 0)
    {
        SetSender(FakeSend);
        SetRandom(RndCount);
        Init(d, "desktop", "mac", "0.9.3", "test");
        Hold("coop_host");
        CoopHostBegin();
        CoopInviteCopied();
        CoopStats::JoinStarted(false, true);
        Shutdown();                                                  // waits 1 s: the host record is still in flight
        const std::string q = ReadAll(qf);
        const bool kept = Count(q, "event=coop_host") == 1 && Count(q, "event=coop_join") == 1;
        Release(204);                                                // ... and then goes through
        for (int i = 0; i < 100 && Has(ReadAll(qf), "event=coop_host"); i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        Settle();
        fflush(stdout);
        _exit(kept ? 0 : 3);
    }
    CHECK(Reap(pid) == 0);                                           // kept once while it had no answer
    const std::string q = ReadAll(qf);
    CHECK(!Has(q, "event=coop_host") && Count(q, "event=coop_join") == 1 && Count(q, "event=session_end") == 1);
    if (Has(q, "event=coop_host")) printf("  queue after a late success: %s\n", q.c_str());
}
#endif

int main()
{
    char tmpl[] = "/tmp/uastats4-XXXXXX";
#ifndef _WIN32
    std::string dir = mkdtemp(tmpl);
#else
    std::string dir = ".";
    (void)tmpl;
#endif
#ifndef _WIN32
    // the separate processes first, before this one starts the stats' sender thread
    TestVrSwitchedOnMidMission(dir);
    TestQuitSlowThenSent(dir);
#endif
    TestBodies();
    TestHelpers();
    TestState();
    TestRuntime(dir);
    printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
