#ifndef REPORT_LOGIC_H_INCLUDED
#define REPORT_LOGIC_H_INCLUDED

// The in-game report box ("Send feedback", src/report_box.h): the parts with no engine in them, unit tested
// (tests/report_logic_test.cpp). Wire format: the site's open feedback board, POST /api/board/report
// (docs/report-box.md lists every field and where it comes from).
//
// One list of fields (Fields) feeds both the JSON body and the box's "What is sent" view, so the player always
// sees exactly what leaves the machine: nothing is added to the body that is not on that list.

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <utility>
#include <vector>

namespace ReportLogic
{

enum Type { TYPE_BUG = 0, TYPE_CONFUSING, TYPE_IDEA, TYPE_COUNT };
const char *TypeKey(int t); // "bug" | "confusing" | "idea"

// ------------------------------------------------------------------ limits (the board's, docs/feedback-board.md)
const size_t kTextMin = 3;                      // characters after clean-up
const size_t kTextMax = 2000;                   // characters as the site counts them (UTF-16 units)
// The board's documented limits are 3 MiB / 2 MiB; its hardened version takes a 1.5 MiB body with a 1 MiB picture
// of at most 4096 px a side. The game keeps to the stricter of both.
const size_t kBodyMax = 1536u * 1024u;          // whole JSON body
const size_t kShotMax = 1024u * 1024u;          // screenshot bytes (before base64)
const size_t kShotTarget = 900u * 1024u;        // what the game aims for (room under kShotMax)
const int kShotMaxW = 1920;                     // the site's suggestion: up to 1920 px wide
const int kShotMaxSide = 4096;                  // the board: at most 4096 px a side ...
const long kShotMaxPixels = 8388608;            // ... and 8,388,608 pixels
const int kTimeoutMs = 12000;                   // one try; offline (no route / DNS) fails at once
const int kRateWaitS = 600;                     // after 429 without a retry_after: at least this long

// ------------------------------------------------------------------ text
// UTF-8 helpers. Invalid bytes never reach the body: Clean drops them.
size_t Utf16Length(const std::string &utf8);    // how the site counts characters
size_t CodePoints(const std::string &utf8);
void PopCodePoint(std::string *utf8);           // Backspace: one whole character off the end
// Appends what may be appended without going over `maxUnits` (UTF-16 units): typed or pasted text. Control
// characters except newline and tab are dropped (CR / CRLF become LF), as are invalid bytes. Returns the
// number of characters that did not fit (0 = all taken).
size_t Append(std::string *utf8, const std::string &add, size_t maxUnits);
// The text as the site stores it: control characters (except \n, \t) and the invisible direction / zero-width
// marks dropped, CRLF -> LF, invalid UTF-8 dropped, leading / trailing white space trimmed.
std::string Clean(const std::string &utf8);
bool TextOk(const std::string &utf8);           // Clean() has kTextMin .. kTextMax characters

// ------------------------------------------------------------------ name to credit (optional, public only if kept)
const size_t kCreditMax = 40;                   // the board's limit: one line, at most 40 characters
// An upper bound of the board's count (UTF-16 units after NFC), with no Unicode tables in the game. The board's NFC is
// canonical decomposition (NFD) followed by canonical composition; composition never makes a string longer in UTF-16,
// so len16(NFC(s)) <= len16(NFD(s)) = the sum over its code points of len16(NFD(cp)). Each code point counts the
// largest len16(NFD) of its class (Unicode 17 tables, every code point checked): 1 for ASCII and the CJK ideographs
// U+4E00-U+9FFF, 2 for Cyrillic U+0400-U+04FF and kana U+3041-U+30FF, 4 for any other BMP character, 6 for any
// character above U+FFFF. A name this count keeps at 40 or less is never over 40 on the board; some names that would
// have fitted are refused (e.g. 39 letters and U+FA6C, which NFC makes 41).
size_t BoardUnits(const std::string &utf8);
// Typing / pasting into the name: appends what fits (newlines and tabs become spaces, control characters dropped)
// while BoardUnits stays at kCreditMax or less. Returns the number of characters that did not fit.
size_t AppendCredit(std::string *utf8, const std::string &add);
// The name as it is sent: one line (newlines and tabs become spaces), cleaned as Clean does, runs of white space made
// one space, trimmed, and cut (whole characters off the end) to kCreditMax by BoardUnits. "" = no name (anonymous).
std::string CleanCredit(const std::string &utf8);

// ------------------------------------------------------------------ reference
// The report's reference: 16 characters from an unambiguous alphabet (a-z 0-9 without i l o 0 1), from secure
// random bytes. `rnd` fills 16 bytes; false = none (no report can be made then). Uniform (rejection sampling).
typedef bool (*RandomFn)(uint8_t out[16]);
std::string MakeRef(RandomFn rnd);
bool ValidRef(const std::string &ref);          // the board's rule: 16..32 characters a-z 0-9
// "k3j9 x2m4 q8w7 e5r1": as shown to the player (the same characters, spaced for reading)
std::string ShowRef(const std::string &ref);

// ------------------------------------------------------------------ the report
struct Info
{
    std::string app = "desktop";       // desktop | vr
    std::string version;               // 0.8.6
    std::string platform;              // mac | windows | linux | quest
    std::string look;                  // 1998 | reforged | "" (left out)
    std::string quality;               // original | low | medium | high | ultra | custom | ""
    int resW = 0, resH = 0;            // 0 = left out
    std::string uiScale;               // auto | 1x | 1.5x | 2x | 3x | 4x | ""
    int mission = -1;                  // level number, -1 = not in a mission (left out)
    // No app_ref: a report and the usage stats never share a reference (the board's optional app_ref is never sent).
};

struct Shot
{
    std::string type;                  // image/jpeg | image/png; "" = no screenshot
    std::vector<uint8_t> data;
    int w = 0, h = 0;
};

// One field of the body, in the order sent. `key` is the JSON key; `value` its JSON text form (quoted strings
// already escaped, numbers bare); `shown` the value in plain words for the "What is sent" view.
struct Field
{
    std::string key, value, shown;
};

// Every field that will be sent, in order; empty when a required one breaks a rule (nothing is sent then).
// The screenshot is listed as {"type", "data"} with shown = "<w> x <h> <JPEG|PNG>, <n> KB".
std::vector<Field> Fields(const std::string &ref, int type, const std::string &text, const Info &info, const Shot *shot);
// The same with the optional name to credit (CleanCredit; an empty name adds no field), sent after the text.
std::vector<Field> Fields(const std::string &ref, int type, const std::string &text, const std::string &credit,
                          const Info &info, const Shot *shot);
// The screenshot's "What is sent" value: "<w> x <h> JPEG, <n> KB" (the same words Fields uses).
std::string ShotShown(const Shot &shot);
// The JSON body from Fields (UTF-8), or "" when it is empty or over kBodyMax.
std::string Body(const std::vector<Field> &fields);

// JSON string literal (with quotes): ", \ and control characters escaped, UTF-8 passed through.
std::string JsonString(const std::string &utf8);
std::string Base64(const uint8_t *data, size_t n);

// Value checks (the board's rules; a value that breaks one is left out, or for a required one stops the send)
bool ValidVersion(const std::string &v);       // 0.8.6, 0.8.6.1, 0.8.6-rc.2
bool ValidEnum(const std::string &v, const char *const *allowed);
extern const char *const kApps[];
extern const char *const kPlatforms[];
extern const char *const kLooks[];
extern const char *const kQualities[];
extern const char *const kUiScales[];
const char *UiScaleKey(int displayLayoutUiSize); // DisplayLayout::UiSize -> "auto", "1x", "1.5x", "2x", "3x"

// ------------------------------------------------------------------ sending
extern const char *const kBoardUrl;            // https://uareforged.pages.dev/api/board/report
// The board's address, or (test runs, UA_BOARD_URL) plain http to 127.0.0.1 / localhost with a port, or an
// https name under .invalid (never resolves: the "no such host" case).
bool UrlAllowed(const std::string &url);

enum Outcome
{
    OUT_SENT = 0,       // 201, or 200 (already received: a retry of the same reference)
    OUT_REFUSED,        // 400 / 411 / 415: the site does not take it as it is (do not send it unchanged again)
    OUT_TOO_LARGE,      // 413
    OUT_RATE_LIMITED,   // 429 (burst: 10 minutes; reports_per_day: until 00:00 UTC)
    OUT_CLOSED,         // 503 "closed": intake closed for now (switch, the day's total, queue full, busy)
    OUT_SITE_DOWN,      // 503 "offline", 500, and any other status or non-JSON answer: retry later, same reference
    OUT_TIMEOUT,        // no answer in time (-2 from the sender)
    OUT_NETWORK,        // no connection, DNS failure, refused (-1 from the sender)
};
Outcome Classify(int status);
// May "Try again" send the same body again? (network, timeout, 5xx, 429, closed: yes, the same reference, after
// retry_after where the board gave one; refused / too large: only after the player changed something)
bool RetrySame(Outcome o);

// The board's answer (status + JSON body, both from the sender).
struct Answer
{
    Outcome out = OUT_NETWORK;
    int status = -1;
    bool json = false;          // the body was a JSON object
    std::string error;          // "invalid", "rate_limited", "closed", "offline", "server_error", ...
    std::string limit;          // 429: "burst" | "reports_per_day"
    std::string reason;         // 503 closed: "switch" | "daily_total" | "queue_full" | "busy"
    std::string screenshot;     // 200 / 201: "stored" | "none" | "refused" | "failed" | "" (older board)
    std::string message;        // 400: "<field>: <reason>"
    long retryAfter = -1;       // seconds, -1 = not given
    bool duplicate = false;
    bool ShotLost() const { return out == OUT_SENT && (screenshot == "refused" || screenshot == "failed"); }
    bool Daily() const { return limit == "reports_per_day" || (out == OUT_CLOSED && reason == "daily_total"); }
};
// A 200 / 201 counts as sent only with a real receipt: a JSON object with "ok": true and, when expectedRef is given,
// "ref" equal to it; anything else (an HTML page, an empty or malformed body, another reference) is OUT_SITE_DOWN:
// not sent, try again later with the same reference.
// retryAfterHeader: the answer's Retry-After header in seconds (-1 = none); the larger of it and the body's retry_after is
// used (Answer::retryAfter).
Answer ParseAnswer(int status, const std::string &body, const std::string &expectedRef = std::string(),
                   long retryAfterHeader = -1);
// Seconds to wait before the same report may go again: the board's retry_after (to 00:00 UTC for daily limits and
// "closed"), else 600 for 429, 300 for closed / 500 / 503, 30 for a non-JSON page or no answer, 0 for no connection.
long WaitSeconds(const Answer &a);
// 413 too_large, or 400 naming the screenshot ("screenshot…: …"), with a screenshot in the body: the board stored
// nothing because of the picture; send the same report once more without it, same reference. Any other 400 is not
// about the picture and is never answered by dropping it.
bool DropShotAndResend(const Answer &a, bool shotSent);
// A top-level value of a small JSON object: the string's text (simple escapes undone) or the bare token
// (number, true, false, null); "" when the key is absent or the text is not an object.
std::string JsonValue(const std::string &json, const std::string &key);

// ------------------------------------------------------------------ screenshot size
// The size a w x h picture is scaled to before encoding: at most kShotMaxW wide, at most kShotMaxSide a side and
// kShotMaxPixels in all, aspect kept, even sizes. step > 0 shrinks further (each step about 3/4 of the last) when an encoding came out too large.
void ShotSize(int w, int h, int step, int *ow, int *oh);
// Box filter downscale of tightly packed top-down RGB.
void Downscale(const uint8_t *src, int sw, int sh, int dw, int dh, std::vector<uint8_t> *out);

} // namespace ReportLogic

#endif // REPORT_LOGIC_H_INCLUDED
