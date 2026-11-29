#ifndef REPORT_LIST_H_INCLUDED
#define REPORT_LIST_H_INCLUDED

// "Your reports" in the Send Feedback box (src/report_box.h): the parts with no engine in them, unit tested
// (tests/report_list_test.cpp).
//
// Each profile keeps a small list of the reports it sent, in its own folder next to its saves:
// SAVE/<profile>/fbreports.txt. Per report: the reference (the only key to the report's status on the board), the
// date it was sent, the kind, the first words of the text, and the last status the board gave. Never the screenshot,
// never the whole text, never a name. At most kMax reports (the newest). The file is written the way the saves are
// (a temp file renamed over the old one: a write that fails leaves the old file as it was) and deleted by
// "Forget this list". The last name to credit is kept apart, in SAVE/<profile>/fbname.txt, so forgetting the list
// keeps it and clearing the name keeps the list.
//
// Status: GET /api/board/report/<ref> (docs/report-box.md). Asked only when the player opens the list or presses
// Refresh, one report at a time, each at most once per opening of the list (Plan); an answer that asks to wait
// (429, 503, 500) or no answer stops the round and is remembered (waitUntil), so no request goes out before then.

#include <stddef.h>
#include <stdint.h>
#include <functional>
#include <string>
#include <vector>

namespace ReportList
{
static const char kFile[] = "fbreports.txt";
static const char kNameFile[] = "fbname.txt";
const size_t kMax = 30;                 // reports kept (the newest)
const size_t kWordsMax = 48;            // the first words of the text: at most this many characters (UTF-16 units)
const size_t kFileMax = 65536;          // a longer file is read only this far
const int64_t kRecheckS = 60;           // a report checked this recently is not asked again (the board lags up to 60 s)
const int64_t kFinalRecheckS = 86400;   // fixed / not planned: asked again at most once a day
const int64_t kForgottenS = 31 * 86400; // not on the board this long after it was sent: worded "Not on the board"
const int64_t kMaxWaitS = 86400;        // a wait is never longer than a day (an answer's, or one read from the file)
const int64_t kNoAnswerWaitS = 30;      // no answer / not the board's answer: no new request for 30 s
const int64_t kMinWaitS = 300;          // 429 / 503 / 500 with no Retry-After header and no retry_after: 5 minutes

enum State { ST_RECEIVED = 0, ST_NOT_PUBLIC, ST_PUBLIC };

struct Entry
{
    std::string ref;
    int64_t sent = 0;               // Unix seconds (UTC)
    int type = 0;                   // ReportLogic::Type
    std::string words;              // FirstWords of the text
    int state = ST_RECEIVED;        // the last status known
    int ticket = 0;                 // ST_PUBLIC: the ticket number
    std::string ticketStatus;       // ST_PUBLIC: new | looking | planned | fixed | not_planned
    std::string fixedIn;            // ST_PUBLIC + fixed: the version, else ""
    int64_t checked = 0;            // when the board last answered for it (0 = never)
    bool wasPublic = false;         // it was on the board once
};

struct List
{
    std::vector<Entry> entries;     // newest first
    int64_t waitUntil = 0;          // no status request before this (Unix seconds)
};

// ---- the file
// Parse never fails: lines it cannot read are left out (*damaged = true when any were), and so are repeated
// references and anything past kMax. Serialize writes what Parse reads.
List Parse(const std::string &text, bool *damaged = nullptr);
std::string Serialize(const List &l);
// The first words of a report's text: one line, at most kWordsMax characters, cut between words when it can
// (then "..." is added).
std::string FirstWords(const std::string &text);
// Newest first; a report already on the list (same reference) is replaced; the oldest past kMax are dropped.
void Add(List *l, const Entry &e);

// Storage: read (false = no file), write (replace in one step; false = failed and the old file is as it was) and
// remove (false = it is still there). The game passes the profile folder's file; the tests a folder of their own.
struct Io
{
    std::function<bool(std::string *)> read;
    std::function<bool(const std::string &)> write;
    std::function<bool()> remove;
};
List Load(const Io &io, bool *damaged = nullptr);
// The bounded reader both files go through: read(buf, n) gives up to n bytes (0 = end). At most kFileMax + 1 bytes are
// kept, whatever the file holds (no line is read whole first); more than kFileMax (and *cut = true) means the file is over
// the cap: Parse then reads nothing and says damaged, ParseName gives no name, Save as does not copy it. NUL bytes stay
// in the text and are dropped by Parse / ParseName with the other control characters.
std::string ReadBounded(const std::function<size_t(char *, size_t)> &read, bool *cut = nullptr);
// A wait read from the file (or recorded under a clock that has since gone back) is never more than kMaxWaitS from now.
void ClampWait(List *l, int64_t now);
// The wait for an answer that asks for one: the larger of the Retry-After header and the body's retry_after (seconds,
// -1 = absent), at most kMaxWaitS; `fallback` only when both are absent.
int64_t WaitFor(long header, long body, int64_t fallback);
// Adds the report and writes the list. false = not written (the list on disk is unchanged).
bool Record(const Io &io, const Entry &e);
bool Save(const Io &io, const List &l);
bool Forget(const Io &io);

// Clearing the remembered name: remove the file; if it cannot be removed, overwrite it with an empty name.
enum ClearResult { CLEAR_REMOVED = 0, CLEAR_EMPTIED, CLEAR_FAILED };
int ClearName(const Io &io);

// A status wait in the running game, on its own (monotonic) clock: a wait from an answer (Note), or the profile file's
// wait converted once when the list is opened (Reconcile). Cleared when it is over and when the profile changes.
struct WaitState
{
    bool set = false;
    uint64_t untilMs = 0;   // monotonic milliseconds
    std::string profile;
};
// Seconds left (0 = none); clears the state once it is over.
int64_t WaitLeftS(WaitState *w, uint64_t nowMs);
// An answer asked to wait `seconds` (the longer of it and a running wait is kept).
void NoteWait(WaitState *w, int64_t seconds, uint64_t nowMs, const std::string &profile);
// The list was just read for `profile`: another profile's wait is dropped; with no running wait, the file's wait
// (clamped to a day from nowWall) becomes the running one. *rewrite = true when the file's value was clamped and should be
// written back once (so a far-future value does not come back as a fresh day at every opening).
void Reconcile(WaitState *w, List *l, int64_t nowWall, uint64_t nowMs, const std::string &profile, bool *rewrite);

// The last name to credit (fbname.txt): "" = none.
std::string ParseName(const std::string &text);
std::string SerializeName(const std::string &name);

// ---- asking the board
// The references to ask in one round, in list order: not asked yet in this opening (askedNow: every request sent, answered
// or not), not checked in the last kRecheckS, fixed / not planned not in the last kFinalRecheckS; nothing while
// now < waitUntil. A report that is not public stays asked whatever its age (the board does not tell unread, refused and
// forgotten apart; age changes only its wording).
std::vector<std::string> Plan(const List &l, int64_t now, const std::vector<std::string> &askedNow);

enum CheckResult
{
    CK_OK = 0,      // the board's answer for this reference
    CK_WAIT,        // 429 / 503 / 500 / other 5xx: stop the round, nothing before `wait` seconds
    CK_FAILED,      // no answer, timed out, a redirect (never followed), not the board's answer: stop the round
    CK_BAD_REF,     // 400: the board does not take this reference (never asked again in this opening)
    CK_CANCELLED,   // the list was closed while asking
};
struct Answer
{
    int check = CK_FAILED;
    int http = 0;
    bool isPublic = false;
    int ticket = 0;
    std::string ticketStatus, fixedIn;
    int64_t wait = 0;               // seconds (CK_WAIT, CK_FAILED)
};
// http: the status, or < 0 from the sender (-1 no connection, -2 timed out, -3 cancelled); retryAfterHeader: the answer's
// Retry-After header in seconds (-1 = none)
Answer ParseStatus(int http, const std::string &body, const std::string &ref, long retryAfterHeader = -1);
// The answer into the list: CK_OK updates that report; CK_WAIT / CK_FAILED set waitUntil. Returns true when the list
// changed (it is then written).
bool Apply(List *l, const std::string &ref, const Answer &a, int64_t now);

// ---- what the player reads
enum Shown
{
    SH_RECEIVED = 0,    // "Received"
    SH_ON_BOARD,        // "On the board as #12: planned"
    SH_FIXED,           // "Fixed in 0.8.7"
    SH_NOT_ON_BOARD,    // "Not on the board"
};
int Describe(const Entry &e, int64_t now);
// The ticket's page: <site>/feedback/<n>/ ("" for no ticket). site = "https://uareforged.pages.dev" (or a test board).
std::string TicketUrl(const std::string &site, int ticket);
// The status address of a report from the address reports are sent to (…/api/board/report): …/api/board/report/<ref>
std::string StatusUrl(const std::string &reportUrl, const std::string &ref);
// The site from the address reports are sent to: everything before "/api/board/report" ("" if it is not that).
std::string SiteOf(const std::string &reportUrl);
// "2026-11-27" for a Unix time and a UTC offset in seconds
std::string Date(int64_t unixTime, long utcOffset = 0);
}

#endif // REPORT_LIST_H_INCLUDED
