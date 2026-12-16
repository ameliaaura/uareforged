#ifndef UA_COOP_DIAG_H
#define UA_COOP_DIAG_H

// The local co-op diagnostics: a plain-text file a player writes on their own computer, by their own action (the
// in-mission menu's "Export co-op diagnostics"), to look at or to hand on themselves. Nothing is uploaded, sent, queued
// or opened, ever (the third-party edition this co-op follows sent its players' logs to the host on its own; that is
// not done here).
//
// What the file holds is built from typed values only (numbers, fixed words of this file, this game's own build
// label): the build and capability, this computer's role and seat, the seats by number with their state and connection
// figures, the mission by its number, the friendly-fire option and its counters, the chat's counters, and the last
// co-op events as codes with numbers. Never: chat text, a player's name (other players are seat numbers), a network
// address, a path outside the game folder, a profile's contents. The events are kept in a fixed ring in memory, for
// this session only (cleared when it ends), and the file is capped at kMaxFileBytes.
//
// The data side, no engine types: tests/coop_diag_test.cpp. The engine side is src/coop_diag.cpp.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace CoopDiag
{

enum Code : uint16_t
{
    EV_NONE = 0,
    EV_SESSION,          // a = 1 host, 2 guest
    EV_SEAT_IN,          // a = seat, b = 1 joining a running mission
    EV_SEAT_OUT,         // a = seat, b = 1 a clean leave
    EV_MISSION_START,    // a = level
    EV_MISSION_END,      // a = level
    EV_PAUSE,            // a = 1 held, 0 resumed
    EV_REFUSED,          // a control message refused before its handler: a = kind, b = reason
    EV_CHAT_SENT,        // a = bytes
    EV_CHAT_LINE,        // a = author seat, b = bytes
    EV_CHAT_HELD,        // a line the host held back: a = 1 too soon, 2 refused
    EV_CHAT_REPEAT,      // a line seen again (shown once)
    EV_FF_SET,           // a = value, b = revision
    EV_FF_TAKEN,         // a = value, b = stage
    EV_FF_FIXED,         // a = value, b = level
    EV_FF_LATE,          // a late option message refused in a mission: a = its value, b = its revision
    EV_FF_BAD,           // a malformed option message
    EV_FF_SPARED,        // a = hit kind, b = the shooter's seat
    EV_JOIN,             // a = seat, b = 1 committed, 0 failed
    EV_EXPORT,           // a = 1 written, 0 failed
    EV_COUNT
};

inline const char *CodeName(uint16_t c)
{
    static const char *const n[EV_COUNT] = {"none", "session", "seat-in", "seat-out", "mission-start", "mission-end", "pause",
                                            "refused", "chat-sent", "chat-line", "chat-held", "chat-repeat", "ff-set", "ff-taken",
                                            "ff-fixed", "ff-late", "ff-bad", "ff-spared", "join", "export"};
    return c < EV_COUNT ? n[c] : "?";
}
inline bool IsError(uint16_t c) { return c == EV_REFUSED || c == EV_CHAT_HELD || c == EV_FF_LATE || c == EV_FF_BAD; }

struct Record
{
    uint32_t ms = 0;     // wall ms since the session began
    uint16_t code = EV_NONE;
    int32_t a = 0, b = 0;
};

// the last kRing events (oldest dropped), and how many there were in all
constexpr int kRing = 128;
struct Ring
{
    Record e[kRing];
    int count = 0, first = 0;
    uint32_t total = 0, errors = 0;
    void Clear() { *this = Ring(); }
    void Add(uint32_t ms, uint16_t code, int32_t a, int32_t b)
    {
        int at;
        if ( count < kRing )
            at = (first + count++) % kRing;
        else
        {
            at = first;
            first = (first + 1) % kRing;
        }
        Record &y = e[at];
        y.ms = ms;
        y.code = code < EV_COUNT ? code : (uint16_t)EV_NONE;
        y.a = a;
        y.b = b;
        total++;
        if ( IsError(code) )
            errors++;
    }
    const Record &At(int i) const { return e[(first + i) % kRing]; }
};

// ---- what the file says ------------------------------------------------------------------------------------------
constexpr int kSeats = 4;
constexpr size_t kMaxFileBytes = 64 * 1024;
struct SeatFacts
{
    uint8_t state = 0;        // 0 free, 1 joining, 2 in the lobby or the mission, 3 leaving
    bool me = false;
    bool host = false;
    bool provisional = false; // joining a running mission, not in yet
    int dataCheck = -1;       // the host: its mission data check (1 matched, 0 not (yet)), -1 not known here
    uint32_t rttMs = 0;       // the host: the last heartbeat round trip (0 = none)
    uint32_t heardAgoMs = 0;  // since the last message from it (the host's view; a guest: the host's seat)
    uint64_t bytesTo = 0;     // what this computer sent to it
    uint32_t messagesTo = 0;
};
struct Facts
{
    std::string version;      // this game's version (sanitised: Label)
    std::string build;        // its build label (sanitised: Label)
    std::string capability;   // the shared capability (sanitised)
    std::string platform;     // a fixed word of this build ("macOS", "Windows", "Linux", "Android")
    uint8_t role = 0;         // 1 host, 2 guest
    int mySeat = -1;
    SeatFacts seat[kSeats];
    int level = 0;
    int campaign = -1;
    uint32_t manifest = 0;    // the campaign state's revision this computer holds (the host: sends; a guest: holds)
    uint32_t dataIdentity = 0; // the campaign data's identity checked against the host's (a number, no names)
    uint32_t selection = 0;   // the lobby selection's revision
    uint32_t missionMs = 0;   // the mission's game time (0: no mission)
    bool inMission = false, paused = false;
    uint8_t ff = 0;
    bool ffFixed = false;
    uint32_t ffSpared = 0, ffPlayerHits = 0;
    uint32_t chatSent = 0, chatLines = 0, chatHeld = 0, chatRepeats = 0, chatScrollback = 0;
    uint32_t frameMsAvg = 0, frameMsMax = 0;   // the mission's frame times (0 = none measured)
    uint32_t sessionMs = 0;
};

// a word of the game's own making (a version, a build label, a capability): its first run of letters, digits and
// . _ - + (cut at the first other character), at most 24 of them and at most two dots (more could be an address).
// Nothing else can reach the file through it: no path separator, no space, no address.
inline std::string Label(const std::string &s)
{
    std::string o;
    int dots = 0;
    for ( char c : s )
    {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '+';
        if ( !ok || o.size() >= 24 )
            break;
        dots += c == '.';
        o += c;
    }
    if ( dots > 2 )
        return "-";
    return o.empty() ? std::string("-") : o;
}

inline const char *SeatStateName(uint8_t s)
{
    static const char *const n[] = {"free", "joining", "in", "leaving"};
    return s < 4 ? n[s] : "?";
}

// the whole file; never longer than kMaxFileBytes (the oldest events go first when it would be)
inline std::string Format(const Facts &f, const Ring &r)
{
    std::string out;
    char line[256];
    auto put = [&](const char *fmt, auto... v) {
        snprintf(line, sizeof(line), fmt, v...);
        out += line;
    };
    out += "UA Reforged co-op diagnostics (format 1)\n";
    out += "Written on this computer by its player. Nothing in it was sent anywhere. It holds no chat text, no player\n";
    out += "names (seats are numbers), no network addresses and no paths.\n\n";
    put("version: %s, build %s\n", Label(f.version).c_str(), Label(f.build).c_str());
    put("capability: %s\n", Label(f.capability).c_str());
    put("platform: %s\n", Label(f.platform).c_str());
    put("role: %s, seat %d\n", f.role == 1 ? "host" : f.role == 2 ? "guest" : "none", f.mySeat + 1);
    put("session time: %u s\n\n", f.sessionMs / 1000);
    out += "seats:\n";
    for ( int s = 0; s < kSeats; s++ )
    {
        const SeatFacts &x = f.seat[s];
        put("  seat %d: %s%s%s%s", s + 1, SeatStateName(x.state), x.host ? ", host" : "", x.me ? ", this computer" : "",
            x.provisional ? ", joining the running mission" : "");
        // connection figures where this computer has them: the host for every guest, a guest for the host
        if ( x.state != 0 && !x.me && (f.role == 1 || x.host) )
        {
            if ( f.role == 1 )
            {
                if ( x.rttMs )
                    put("; round trip %u ms", x.rttMs);
                else
                    out += "; round trip unavailable";
                if ( x.dataCheck >= 0 )
                    out += x.dataCheck ? "; data check matched" : "; data check not matched";
            }
            put("; last heard %u ms ago; sent %llu bytes in %u messages", x.heardAgoMs, (unsigned long long)x.bytesTo, x.messagesTo);
        }
        out += "\n";
    }
    out += "\n";
    if ( f.inMission )
        put("mission: %d (campaign %d), game time %u s%s\n", f.level, f.campaign, f.missionMs / 1000, f.paused ? ", paused" : "");
    else
        put("mission: none running (last %d, campaign %d)\n", f.level, f.campaign);
    put("campaign state: revision %08x, data identity %08x, selection revision %u\n", f.manifest, f.dataIdentity, f.selection);
    if ( f.frameMsAvg )
        put("frame time: %u ms average, %u ms longest\n", f.frameMsAvg, f.frameMsMax);
    put("direct friendly fire: %s%s; hits spared %u, direct hits between players with damage %u\n", f.ff ? "on" : "off",
        f.ffFixed ? " (fixed for the mission)" : "", f.ffSpared, f.ffPlayerHits);
    put("chat: %u sent, %u received, %u held back, %u repeats shown once, %u kept for scrolling back (counts only)\n\n", f.chatSent,
        f.chatLines, f.chatHeld, f.chatRepeats, f.chatScrollback);
    put("events: %u in all, %u of them errors; the last %d:\n", r.total, r.errors, r.count);
    std::string tail = "end\n";
    // the events, newest kept when the cap is near
    int from = 0;
    const size_t perEvent = 64;
    while ( from < r.count && out.size() + (size_t)(r.count - from) * perEvent + tail.size() > kMaxFileBytes )
        from++;
    for ( int i = from; i < r.count; i++ )
    {
        const Record &e = r.At(i);
        put("  %7u.%03u %s%s %d %d\n", e.ms / 1000, e.ms % 1000, CodeName(e.code), IsError(e.code) ? " (error)" : "", (int)e.a, (int)e.b);
    }
    out += tail;
    if ( out.size() > kMaxFileBytes )
        out.resize(kMaxFileBytes);
    return out;
}

// the file's name in the game's own folder: coop-diagnostics-YYYYMMDD-HHMMSS.txt (the local time of the export)
inline std::string FileName(int y, int mo, int d, int h, int mi, int s, int n = 1)
{
    char b[80];
    if ( n > 1 )   // a second file of the same second: -2, -3, ...
        snprintf(b, sizeof(b), "coop-diagnostics-%04d%02d%02d-%02d%02d%02d-%d.txt", y, mo, d, h, mi, s, n);
    else
        snprintf(b, sizeof(b), "coop-diagnostics-%04d%02d%02d-%02d%02d%02d.txt", y, mo, d, h, mi, s);
    return b;
}

} // namespace CoopDiag

// ---- the engine side (src/coop_diag.cpp) -------------------------------------------------------------------------------
class NC_STACK_ypaworld;
struct TInputState;
namespace CoopDiag
{
// a co-op event (no text): kept in this session's ring; nothing outside a shared co-op session
void Event(uint16_t code, int32_t a = 0, int32_t b = 0);
void SessionStart(bool host);
void SessionEnd();
// each shared mission frame: its frame time (the file's averages) and whether the shared pause holds it (an event when
// that changes); nothing outside a shared session
void Frame(uint32_t ms, bool held);
// the in-mission menu's row: shown in a shared co-op session only; the click starts writing the file (on a worker, never
// on the frame) and the message lines say where it is once written
bool MenuRowShown();
std::string MenuRowLabel();
void MenuRowClicked(NC_STACK_ypaworld *yw);
// The finished mission's report, frozen when the mission ends (or the session ends after one): kept, bounded, through
// the debriefing and the screen a disconnect returns to, until it is exported and that screen is left, or a new session
// begins. HasFrozen: one is kept; ExportFrozen: write it (EXPORT_NONE: none kept; EXPORT_BUSY: a write is under way or
// its result was not shown yet, that one is kept)
enum { EXPORT_NONE = 0, EXPORT_STARTED, EXPORT_BUSY };
void FreezeMission(NC_STACK_ypaworld *yw);
bool HasFrozen();
int ExportFrozen();
// the game is closing: a write under way is waited for
void Shutdown();
void Dismiss();   // the screen that offered it was left after an export
// the debriefing: E (or a pad's Y) writes the kept report; the line the co-op block shows for it ("" = none)
void DebriefInput(NC_STACK_ypaworld *yw, const TInputState *in);
const std::string &DebriefLine();
// a write that finished since the last call: true and its line for the player (where it is, or that it failed)
bool TakeResult(std::string *line);
// every frame of a shared mission's world (yw.cpp): a finished write is said in the message lines
void MissionPoll(NC_STACK_ypaworld *yw);
}

#endif
