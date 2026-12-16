#ifndef UA_COOP_REPORT_H
#define UA_COOP_REPORT_H

// 2026-12-03: adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: a shared mission's end
// carries the host's history and each player's kill counts in history order, so every machine's debriefing tells the
// same story. Rewritten: one versioned, bounded, little-endian report with explicit counts, a per-kill credit keyed by
// the history's kill ordinal and checked before anything uses it.
//
// The shared mission report: what the host's debriefing shows, frozen when the mission
// ends, in a compact form a guest can check and show the same way. Built on the host from its history and its kill
// tally (src/kill_credit.h); encoded / decoded here; nothing here sends or receives (the network code carries the
// bytes: src/coop_report_net.h). No engine headers: tests/coop_report_test.cpp checks it on its own.
//
// Layout (version 2, little-endian, no padding; every count bounded; the whole report at most kMaxBytes):
//   0  u32 magic 'UAKR'     4 u8 version (2)      5 u8 flags (F_*)       6 u8 rowCount (1..25)  7 u8 stationOwner (1..7)
//   8  u32 level           12 u32 mission         16 u32 endTimeMs (the host's game time when it ended the mission,
//                                                        0..kMaxReplayMs)    20 u32 totalKills (history kill records)
//   24 u32 creditCount (0 for a summary, else min(totalKills, kMaxCredits))  28 u32 historyBytes (0..kMaxHistory)
//   32 u32 forces (station forces' kills)  36 u32 cascade  40 u32 friendly  44 u32 noRecord (deaths without a killer)
//   48 u8[16] zero
//   64 stats: 8 owners x 7 i32 (DestroyedUnits, DestroyedByUser, ElapsedTime, SectorsTaked, Score, Power, Upgrades)
//  288 rows: rowCount x { u8 slot (the seat it was last in, 0..3, shown only; 0xFF other players), u8 nameBytes (0..31),
//          u8 typeCount (0..kMaxTypes), u8 rowFlags (1 = left the session during the mission),
//          u32 participant (the row's key, unique, 0 only for other players), u32 kills, u32 losses, nameBytes UTF-8,
//          typeCount x { u16 victim type (vehicle id, 0x8000 = a station; 0xFFFF = other types), u16 count } }
//      credits: creditCount bytes, one per history kill record in order: a row index, 0xFE station forces, 0xFF nobody
//      history: historyBytes of the engine's own history records (src/world/history.h), checked record by record;
//          no frame time after endTimeMs
//
// Flags: F_HISTORY the history is in it, F_HISTORY_CUT the history was too long or did not check and is left out,
// F_CREDITS_PARTIAL more kill records than kMaxCredits (counts still exact), F_OTHERS the last row is "other players"
// (more than 24 participants), F_SUMMARY the END summary alone (rows, totals, stats, end time; no credits, no history).

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kill_credit.h"

namespace CoopReport
{
static const uint32_t kMagic = 0x524B4155;     // "UAKR"
static const uint8_t kVersion = 2;
static const int kMaxRows = KillCredit::Tally::kMaxRows;
static const int kMaxName = 31;
static const int kMaxTypes = 48;
static const uint32_t kMaxCredits = 8192;
static const uint32_t kMaxHistory = 196608;
static const size_t kHeaderBytes = 64;
static const size_t kStatsBytes = 8 * 7 * 4;
static const size_t kRowFixed = 16;
static const size_t kMaxBytes = kHeaderBytes + kStatsBytes + kMaxRows * (kRowFixed + kMaxName + kMaxTypes * 4) +
                                kMaxCredits + kMaxHistory;
static const uint32_t kMaxReplayMs = 86400000;   // the longest mission a debriefing replays (24 h of game time)
static const uint16_t kOtherTypes = 0xFFFF;

enum Flags : uint8_t
{
    F_HISTORY = 1,
    F_HISTORY_CUT = 2,
    F_CREDITS_PARTIAL = 4,
    F_OTHERS = 8,
    F_SUMMARY = 16,
    F_ALL = 31
};

struct TypeCount
{
    uint16_t type = 0;
    uint16_t count = 0;
};

struct Row
{
    uint8_t slot = 0;
    uint32_t participant = 0;
    std::string name;
    uint32_t kills = 0;
    uint32_t losses = 0;
    bool left = false;              // left the session during the mission
    std::vector<TypeCount> types;
};

struct OwnerStats
{
    int32_t v[7] = {0, 0, 0, 0, 0, 0, 0};   // the engine's TPlayerStatus fields, in its order
};

struct Report
{
    uint8_t flags = 0;
    uint8_t stationOwner = 1;
    uint32_t level = 0;
    uint32_t mission = 0;
    uint32_t endTimeMs = 0;         // the host's game time at the end (the debriefing's playing time)
    uint32_t totalKills = 0;
    uint32_t forces = 0;
    uint32_t cascade = 0;
    uint32_t friendly = 0;
    uint32_t noRecord = 0;
    std::array<OwnerStats, 8> stats;
    std::vector<Row> rows;
    std::vector<uint8_t> credits;   // one per history kill record (up to kMaxCredits)
    std::vector<uint8_t> history;
};

enum Error
{
    E_OK = 0,
    E_SHORT,        // fewer bytes than the layout needs
    E_LONG,         // more bytes than the layout says, or more than kMaxBytes
    E_MAGIC,
    E_VERSION,
    E_FLAGS,
    E_HEADER,       // a header field out of range, a reserved byte not 0
    E_STATS,
    E_ROW,          // a row's slot, participant, counts or types are not possible
    E_NAME,         // a name is not printable UTF-8 of 0..31 bytes
    E_CREDITS,      // a credit names no row, or the credits do not add up to the counts
    E_HISTORY,      // the history is not a well-formed run of the engine's records, or does not match the header
    E_COUNT
};
const char *ErrorName(int e);

// the history check: every record known and whole, frames never going back and never after maxFrameMs, owners and
// upgrade kinds in range, sectors inside mapW x mapH when given (0 = not checked); out: kill records, last frame time
bool CheckHistory(const uint8_t *h, size_t n, int mapW, int mapH, uint32_t maxFrameMs, uint32_t *kills, uint32_t *lastFrameMs);

// the report of a mission: the tally's rows (names, seats, who left) and credits, the history (left out past
// kMaxHistory or when it does not check against endTimeMs) and the owners' final stats; summary = the END summary alone
Report Build(const KillCredit::Tally &tally, const uint8_t *history, size_t historyBytes,
             const std::array<OwnerStats, 8> &stats, uint8_t stationOwner, uint32_t level, uint32_t mission,
             uint32_t endTimeMs, bool summary);
// the END summary of a full report (the same rows, totals, stats and end time)
Report SummaryOf(const Report &full);
// a full report tells the same totals as a summary (the only report that may follow a summary already shown)
bool SameTotals(const Report &summary, const Report &full);
// the players of the report were the same ones all mission, as far as the report can tell: nobody left, no "other
// players" row, no seat held by two participants. False: the enemy's player scale changed during the mission, so the
// debriefing names no single figure for it. (A friend who joined late and stayed is not marked in the report.)
bool SameSeatsThroughout(const Report &r);

// false = the report breaks a limit or a rule Decode checks (nothing written)
bool Encode(const Report &r, std::vector<uint8_t> *out);
// E_OK and *r filled, or an error and *r untouched
int Decode(const uint8_t *p, size_t n, Report *r);

// a name as the report keeps it: printable UTF-8, at most kMaxName bytes, cut on a character boundary
std::string CleanName(const std::string &s);
bool NameOk(const std::string &s);

// ---- a guest's presentation: which report the open debriefing shows ---------------------------------------------
// The key is (level, mission). The first good report of the key is kept; once a FULL report is shown nothing replaces
// it or starts its replay again; a repeat is ignored without any effect. A summary shown first may be followed by the
// full report of the same key with the same totals (its replay then starts). The key stays until Clear (the
// debriefing closed, a new mission, the session's end); Clear frees every buffer.
class Presentation
{
public:
    enum Result { STAGED = 0, REPEAT, OTHER_MISSION, CHANGED };
    // the report the host announced (ExpectOnGuest): only that key is taken
    void Expect(uint32_t level, uint32_t mission);
    // a decoded, checked report for the mission this machine is in (level, mission)
    Result Stage(Report &&r, uint32_t level, uint32_t mission);
    // the open debriefing (of level) takes the staged report: true = *out is it (shown from now on)
    bool Take(uint32_t debriefLevel, Report *out);
    bool Pending() const { return _pending; }
    bool Expected() const { return _expectSet; }
    int Shown() const { return _shown; }   // 0 none, 1 summary, 2 full
    void Clear();

private:
    bool KeyOk(uint32_t level, uint32_t mission) const;
    bool _expectSet = false, _keyed = false, _pending = false;
    uint32_t _expLevel = 0, _expMission = 0, _level = 0, _mission = 0;
    int _shown = 0, _pendingKind = 0;
    Report _staged;
    Report _summary;   // the summary shown (compared with a full report that follows it)
};

// ---- a guest's wait for the report, on the WALL clock (the replay clock runs at 60 times game speed) ------------
class Wait
{
public:
    // a guest that took the END waits this long for the host's totals: the debriefing shows "waiting" and does not close
    // before them (src/kill_credit_hooks.h HoldClose); after it the debriefing falls back to this machine's figures
    static const uint32_t kWaitMs = 10000;
    enum State { NONE = 0, WAITING, UNAVAILABLE };
    void Start(uint32_t nowMs, bool expecting) { _from = nowMs; _on = expecting; }
    void Stop() { _on = false; }
    // while no report is shown: waiting for kWaitMs of real time, then unavailable (a late report is still taken)
    State Now(uint32_t nowMs) const { return !_on ? NONE : (nowMs - _from < kWaitMs ? WAITING : UNAVAILABLE); }

private:
    uint32_t _from = 0;
    bool _on = false;
};

// ---- the shared replay: a cursor over the report's history, a bounded amount of work per drawn frame -------------
// Same timing as the engine's replay (src/yw_brif.cpp yw_DebriefRunDebrief): the records after a frame of time T are
// added (scored) at the first drawn frame whose replay time is past T (the records before the first frame at once),
// the replay ends once its time is past the last frame. Recent records are drawn again each frame (their markers
// fade); the history is read once, never from byte zero again.
class ReplayCursor
{
public:
    struct Event
    {
        uint8_t type;     // a history record type (never a frame)
        uint32_t frame;   // the time of the frame before it (0 before the first frame)
        uint32_t at;      // offset of its data (after the type byte) in the history
    };
    static const size_t kAddPerFrame = 512;     // records added (scored) per drawn frame at most
    static const size_t kDrawPerFrame = 2048;   // records drawn again per drawn frame at most (the latest ones)
    static const uint32_t kDrawWindowMs = 120000;   // the longest a record's marker is drawn (a kill)

    // false = not a checked history (CheckHistory)
    bool Load(const std::vector<uint8_t> &history, uint32_t maxFrameMs);
    void Restart() { _added = 0; _window = 0; }
    // the records to add this frame: [*from, return) (at most kAddPerFrame)
    size_t Advance(uint32_t replayMs, size_t *from);
    // the records to draw this frame: [*from, Added()) (recent ones, at most kDrawPerFrame)
    size_t DrawFrom(uint32_t replayMs);
    size_t Added() const { return _added; }
    bool Ended(uint32_t replayMs) const { return _added == _events.size() && (!_haveFrame || replayMs > _lastFrame); }
    // the frame time the engine's replay would show now (the first frame at or after replayMs, else the last)
    uint32_t ShownFrame(uint32_t replayMs) const;
    const std::vector<Event> &Events() const { return _events; }
    size_t Frames() const { return _frames.size(); }

private:
    std::vector<Event> _events;
    std::vector<uint32_t> _frames;
    bool _haveFrame = false;
    uint32_t _lastFrame = 0;
    size_t _added = 0, _window = 0, _preFrame = 0;
};
}

#endif
