#ifndef USAGE_STATS_H_INCLUDED
#define USAGE_STATS_H_INCLUDED

// Anonymous usage stats (opt-in). Wire format and every rule: docs/usage-stats.md (v4; bodies that use nothing new
// in v4 still go as v3, so an older server keeps taking them).
//
// Off unless the player said yes. The question is asked once (desktop: the launcher's first-start
// dialog; Quest: a start screen); Options has "Send anonymous usage stats" on the desktop and in VR.
// When on, the game POSTs small JSON bodies to https://uareforged.pages.dev/api/ping:
//   launch (+ os, gpu, coarse hardware) · level_start (+ loading time) · level_end (result, length, controls,
//   Quest: table / unit time) · perf (after each mission) · session_end (minutes open, look / preset changes)
//   · crash (next start after a crash) · error (a code from a fixed list + a number) · bug_report (a reference
//   that matches the note the player writes on the site's form; the note itself never goes through here)
//   v4: level_end "done" (a training lesson finished) · setup (how far a new install got, each stage once) ·
//   coop_host (once per hosted co-op session) · coop_join (once per join the player started)
// Background thread only, 3 s timeout, one retry, then a local queue of at most 20 events (oldest
// dropped) sent on a later start. Never blocks the game; silent on failure; nothing about a request is
// logged to disk (UA_STATS_DEBUG=1: one console line per request, never the install number).
//
// Files (the app's settings folder: UA_SETTINGS_DIR from the launchers, else the platform default):
//   usage-stats.txt        answer + install number (deleted when turned off)
//   usage-stats-queue.txt  unsent events (deleted when turned off)
//   usage-stats-crash.txt  the last crash (deleted after sending, or at start when off)
//   usage-stats-session.txt this session so far, rewritten once a minute (a killed / crashed session is sent
//                          from it at the next start)
//
// The pure parts (state, records, body builder, perf maths, name clean-up) have no engine
// dependencies and are unit-tested (tests/usage_stats_test.cpp).

#include <atomic>
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

namespace UsageStats
{

// ------------------------------------------------------------------ state (usage-stats.txt)
enum Answer
{
    ANSWER_UNASKED = 0, // never asked, or the file is missing / unreadable: off
    ANSWER_NO,          // "No thanks", dismissed, or turned off in Options
    ANSWER_YES          // "Yes, happy to help", or turned on in Options
};

// How far a new install got (v4 "setup"): kept in usage-stats.txt as "setup = <stage>" next to the install number.
// SETUP_OFF: not followed (an install number from before v4, or stats turned on in Options): nothing is sent for it.
enum SetupStage { SETUP_OFF = -1, SETUP_NONE = 0, SETUP_TITLE, SETUP_MISSION_STARTED, SETUP_MISSION_ENDED };
const char *SetupStageName(int stage); // "title", "mission_started", "mission_ended"; "" for the others

struct State
{
    Answer answer = ANSWER_UNASKED;
    std::string install; // 32 lowercase hex; only kept while the answer is yes
    int setup = SETUP_OFF; // only while the answer is yes and a number is kept
};

typedef bool (*RandomFn)(uint8_t out[16]); // secure random bytes; false = none (stats stay off)

bool ValidInstallId(const std::string &id);
std::string HexId(const uint8_t bytes[16]);
State ParseState(const std::string &text);   // "answer = yes|no", "install = <hex>"
std::string FormatState(const State &s);
// The state machine; each returns true when the state changed.
bool ApplyAnswer(State &s, bool yes, RandomFn rnd); // first-start question (dismissed = no); yes follows the setup
bool SetEnabled(State &s, bool on, RandomFn rnd);   // Options: off deletes the number, on makes a NEW one
bool EnsureInstallId(State &s, RandomFn rnd);       // yes without a number (the launcher wrote the answer): follows the setup
bool Sending(const State &s);                       // yes + a valid number

// ------------------------------------------------------------------ events
// One event as ordered key/value strings: "event" first, then its own fields (docs/usage-stats.md).
// "frames" holds the crash frames comma-separated; "version" may be present (queued from an older run).
struct Record
{
    std::vector<std::pair<std::string, std::string>> f;
    void Set(const std::string &k, const std::string &v);
    std::string Get(const std::string &k) const;
    bool Has(const std::string &k) const;
};

struct Common
{
    std::string app;      // desktop | vr
    std::string platform; // mac | windows | linux | quest
    std::string version;
};

// The JSON body, or "" when anything breaks a rule (nothing is ever sent then).
std::string BuildBody(const std::string &install, const Common &c, const Record &r);
size_t MaxBody(const std::string &event); // 4096, crash 8192

// Queue / crash file lines: key=value pairs separated by tabs, one event per line.
std::string FormatRecordLine(const Record &r);
bool ParseRecordLine(const std::string &line, Record *out);
// The queue file's lines, keeping the newest `max` valid ones.
std::vector<Record> ParseQueue(const std::string &text, size_t max);
std::string FormatQueue(const std::vector<Record> &q, size_t max);

// Fixed error codes (docs/usage-stats.md)
bool ValidErrorCode(const std::string &code);

// ------------------------------------------------------------------ v4 helpers (pure)
// The wire version a record needs: 4 for coop_host, coop_join, setup and a level_end with result "done"; else 3.
int WireVersion(const Record &r);
// Training Mission 1 and 2 (levels 25, 26) are never won: their lesson ends and asks the player to leave. A run of
// one that ends as "quit" is "done" when the lesson asked to leave (exitShown) or no enemy Host Station was left
// (noEnemyStation; the same rule as the title card's "Training Mission 1 finished", src/newcomer.cpp). Single player only.
// worldLive: the mission's world is still there to look at (every mission end before its level is deleted, Exit
// Mission included); false only when the app is closing during the mission, and then noEnemyStation is not used.
bool LessonLevel(int level);
const char *LessonResult(const char *result, int level, bool netGame, bool exitShown, bool worldLive, bool noEnemyStation);
// Minutes from the invite being copied to the first guest in the lobby: "<1m", "1-3m", "3-10m", ">10m"; "none" (< 0)
const char *WaitBucket(long ms);
// One hosted co-op session (coop_host). reach: CoopStats::Reach ("" = never known: left out).
struct CoopHostFacts
{
    std::string reach;
    bool copied = false;   // the invite (message or code) was copied
    bool guest = false;    // a guest sat in the lobby
    long waitMs = -1;      // the first copy to the first guest in the lobby (-1: not both, or the guest came first)
    int missions = 0;      // shared missions started (two players or more)
    int maxPlayers = 0;    // the most players at a shared mission's start
};
Record CoopHostRecord(const CoopHostFacts &f);
Record CoopJoinRecord(const char *route, const char *outcome);

// Coarse hardware buckets (launch): 0 / "" = unknown (the field is left out).
int BucketRamGb(long long mb);            // 2, 4, 8, 16, 32, 64 (= 64 or more)
int BucketCores(int n);                   // 1, 2, 4, 6, 8, 12, 16, 24, 32 (= 32 or more)
const char *DisplayBucket(int w, int h);  // sd, 720p, 1080p, 1440p, 4k, 5k+ (by height)
// What was pressed: "keyboard_mouse" | "controller" | "mixed" | "vr_controllers" | "" (nothing).
const char *InputKind(uint32_t kbm, uint32_t pad, bool vr);
// Bug report reference: 8 characters from an unambiguous alphabet (not the install number).
std::string MakeBugRef(const uint8_t bytes[16]);
bool ValidBugRef(const std::string &ref);
std::string BugReportUrl(const std::string &ref); // the site's feedback form with ?ref=
extern const char *const kFeedbackUrl;

// Coarse names: "NVIDIA GeForce RTX 3070/PCIe/SSE2" -> "NVIDIA GeForce RTX 3070", "Adreno (TM) 740" -> "Adreno 740".
std::string CleanGpu(const std::string &raw);
std::string CleanOs(const std::string &raw);

// Frame-time summary of one mission (histogram: 0.25 ms bins up to 250 ms, O(1) memory).
class PerfHist
{
public:
    void Reset();
    void Add(double ms);
    uint32_t Frames() const { return frames_; }
    double Seconds() const { return sumMs_ / 1000.0; }
    uint32_t Hitches() const { return hitches_; }
    double FpsAvg() const;
    double Percentile(double p) const; // frame time in ms at percentile p (0..100)
    double FpsP1Low() const;           // 1000 / 99th-percentile frame time
private:
    static const int kBins = 1001;     // [0, 250) ms in 0.25 ms steps + one overflow bin
    uint32_t bins_[kBins] = {};
    uint32_t frames_ = 0, hitches_ = 0;
    double sumMs_ = 0, maxMs_ = 0;
};
// The perf record for a mission, or false when it was too short (< 5 s or < 30 frames).
bool PerfRecord(const PerfHist &h, int level, const std::string &preset, int resW, int resH, int vrHz, Record *out);

extern const char *const kSiteUrl;
// The fixed site address, or (test runs, UA_STATS_URL) plain http on 127.0.0.1 / localhost.
bool UrlAllowed(const std::string &url);

// ------------------------------------------------------------------ the game's side
// HTTP POST of a JSON body: the HTTP status, or < 0 for a network error. Background thread.
typedef int (*SendFn)(const std::string &url, const std::string &body, int timeoutMs);
void SetSender(SendFn fn);          // the Quest app registers its own; desktop: built in
void SetRandom(RandomFn fn);        // tests
bool OsRandom(uint8_t out[16]);     // getentropy / BCryptGenRandom / arc4random_buf
std::string OsName();               // "macOS 15.2", "Windows 11 23H2", "Quest OS 74"
std::string DefaultSettingsDir();
int DefaultSend(const std::string &url, const std::string &body, int timeoutMs); // platform sender (or -1)
// The same request for the report box: also hands back the answer's body (resp, at most 16 KB; a larger or cut-short
// answer is a failure, -1) and stops within about 100 ms when *cancel becomes true (-3). Every platform: a
// Content-Length (no chunked upload), no redirect followed (a 3xx is returned as its status), normal TLS checks, and a
// hard cap on the whole request of timeoutMs + 1 s (-2), connect, upload and answer together.
// retryAfter (optional): the answer's Retry-After header in seconds, -1 when absent (RetryAfterSeconds).
int MeetPost(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
             const std::atomic<bool> *cancel, long *retryAfter, int family);
int DefaultSendEx(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
                  const std::atomic<bool> *cancel, long *retryAfter = nullptr);
// A GET with no body for the report box's "Your reports" (the status of a report on the board): the same rules as
// DefaultSendEx (no redirect followed, at most 16 KB of answer, the hard deadline, cancel), no Content-Type. Linux: the
// address goes to curl on its stdin (a config line), never on its command line, so other users cannot see it. Linux and
// macOS run curl for it (macOS's own NSURLSession sends a GET again by itself when a connection closes unanswered).
int DefaultGetEx(const std::string &url, int timeoutMs, std::string *resp, const std::atomic<bool> *cancel,
                 long *retryAfter = nullptr);
// A Retry-After header value: delta-seconds (digits; more than 9 digits = 999999999, callers cap it), else -1 (absent,
// empty, an HTTP date or anything else).
long RetryAfterSeconds(const std::string &value);
#if defined(UA_CURL_SENDER_TEST) || defined(__APPLE__) || (defined(__linux__) && !defined(__ANDROID__))
// the curl child process sender (Linux; macOS for the status lookups), also built on macOS for the tests of the Linux
// sender (tests/report_sender_test.cpp)
int CurlSend(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
             const std::atomic<bool> *cancel, long *retryAfter = nullptr);
int CurlGet(const std::string &url, int timeoutMs, std::string *resp, const std::atomic<bool> *cancel,
            long *retryAfter = nullptr);
#endif

// Reads usage-stats.txt from <dir> (empty: UA_SETTINGS_DIR, else the platform default), makes the
// install number if needed, picks up the queue and a crash file (sent if on, deleted if off) and
// arms the crash handler. Call once at start-up. build = the build identifier ("dev" locally).
void Init(const std::string &dir, const char *app, const char *platform, const char *version, const char *build);
std::string SettingsDir();
bool Enabled();
bool Asked();
// Options (and the Quest start screen). Off: every unsent event, the queue, a crash file and the
// install number are deleted at once. On or off: a new accounting interval starts (session clock from now, every
// counter and flag from zero; a mission or co-op record already open is never reported), so nothing that happened
// while it was off is ever sent.
void SetEnabledByUser(bool on);
void RecordAnswer(bool yes);

// Events (each a no-op when off; return at once)
struct Hardware
{
    int ramGb = 0, cores = 0, refreshHz = 0; // already bucketed / rounded; 0 = unknown
    const char *display = "";                // DisplayBucket(); "" = unknown / not desktop
};
void Launch(const char *preset, const std::string &gpuRaw);
void Launch(const char *preset, const std::string &gpuRaw, const Hardware &hw);
void LevelStart(int level, const char *preset, long loadMs = -1);
void Error(const char *code, long detail = -1, const char *preset = nullptr, int level = -1); // once per code per run
// Perf: Begin at a mission start, Frame per played frame, End at its end (or quitting = true at quit,
// then the record goes to the queue for the next start instead of the network).
void PerfBegin(int level);
void PerfFrame(double ms);
void PerfEnd(const char *preset, int resW, int resH, int vrHz, bool quitting);
bool PerfRunning();

// A whole mission (v3): Requested when the player asks for it (Play / Load / Restart / network), Begin when the
// level is loaded, Frame on every gameplay frame (ms < 0 = no previous frame), End when it ends. The first Frame
// sends level_start with the loading time; End sends perf + level_end (result: won | lost | quit | restart;
// quitting = the app is closing: both wait in the queue for the next start). Frame is O(1): no allocation, no lock
// (except once, on the first frame, to send level_start).
enum VrView { VIEW_NONE = 0, VIEW_TABLE, VIEW_UNIT, VIEW_STATION }; // Quest only; desktop passes VIEW_NONE
void MissionRequested();
void MissionBegin(int level, const char *preset);
void MissionFrame(double ms, int vrView, uintptr_t unit);
void MissionEnd(const char *result, const char *preset, int resW, int resH, int vrHz, bool quitting);
bool MissionRunning();

// The session (session_end). Input counts: one relaxed atomic add per key press / click / pad button / stick push
// (any thread). NotePreset: the Graphics preset as a stats value, called when it may have changed (counts preset
// changes and New Look <-> Original switches). SessionTick: every frame; O(1), once a minute it hands the
// session file to the background thread.
enum InputSource { INPUT_KBM = 0, INPUT_PAD = 1 };
void NoteInput(InputSource s);
void NotePreset(const char *preset);
void SessionTick();

// "Report a bug": a new reference, the site's form opened in the browser with it, and (only when on) a
// bug_report event with the same reference. Returns the reference ("" if no random bytes / too many this start).
typedef bool (*UrlOpenFn)(const std::string &url);
void SetUrlOpener(UrlOpenFn fn); // desktop: SDL_OpenURL; Quest: an Android VIEW intent
std::string ReportBug(const char *preset, int level);
// The in-game report box's "Open the web form" (src/report_box.h): the site's form with no reference; nothing is
// sent through the stats. false = the browser could not be opened.
bool OpenBugForm();
// The report box's "Your reports": a ticket's page on the board in the browser, the same opener as OpenBugForm. Only
// https://uareforged.pages.dev/feedback/<number>/ (test runs: the same page of a board on this machine); false = not
// such an address, or the browser could not be opened.
bool OpenBoardPage(const std::string &url);
// The report box's "See the board": the board itself (https://uareforged.pages.dev/feedback/, what has been reported
// and what is fixed) in the browser, the same opener; nothing is sent through the stats. false = not opened.
bool OpenBoard();
const char *BoardUrl();
bool BoardPageAllowed(const std::string &url);
// ---- v4 (main thread; each a no-op when off: nothing is kept, counted or queued then)
// The setup stage reached (SETUP_TITLE ...): sent once per stage for an install that follows the setup.
void SetupReached(int stage);
// The mission just begun is not a player's (the first start's graphics benchmark): no setup stage from it.
void MissionNotForSetup();
// The training lesson asked the player to leave (res/lessons.lua, World.ExitTutorialWindow); reset per mission; kept only
// while on.
void NoteLessonExit();
bool LessonExitShown();
// Co-op hosting (src/coop_page.cpp): Begin when the player starts hosting, End when the hosted session ends (the
// app closing ends it too: Shutdown). Frame: the lobby's reach line value and the guests sitting in the lobby.
void CoopHostBegin();
void CoopInviteCopied();
void CoopHostFrame(const char *reach, int guestsSeated);
void CoopHostMission(int players);
void CoopHostEnd();
// Co-op joining: Link when the join page took a join link's code (kept only while on), Begin when the player starts a join (route from
// CoopStats::Route), End with its outcome (CoopStats::JoinOutcome, "joined", "cancelled", "bad_code"). One coop_join
// per Begin; an attempt still open at Shutdown is "cancelled". A join the game makes by itself (after a mission) has
// no Begin and sends nothing.
void CoopJoinLink(bool on);
bool CoopJoinLinked();
void CoopJoinBegin(const char *route);
void CoopJoinEnd(const char *outcome);
// What the crash handler records about "now" (cheap; any thread).
void SetCrashContext(const char *preset, int level);
// At quit: session_end, then waits up to 1 s for requests in flight, then keeps anything unsent in the queue (once
// each; a request still without an answer is kept too and taken out again if it then goes through before the exit).
void Shutdown();

// Crash handler (usage_stats_crash.cpp): installs once; writes usage-stats-crash.txt only while on.
void InstallCrashHandler(const std::string &crashPath, const char *version, const char *build);
void CrashHandlerEnabled(bool on);
void CrashHandlerContext(const char *preset, int level);
#ifdef UA_TEST_HOOKS
void TestCrashNow(const char *how); // "segv" | "abort" (test builds only)
#endif

} // namespace UsageStats

#endif // USAGE_STATS_H_INCLUDED
