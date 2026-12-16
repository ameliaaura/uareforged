#ifndef TEAMMATE_PROTO_H_INCLUDED
#define TEAMMATE_PROTO_H_INCLUDED

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// The computer teammate's line protocol, game side: what the game sends (hello, snapshot, chat, bye), how it reads
// and checks what comes back (ready, decision, say), and the game's own guards. No engine headers: unit tested
// alone (tests/teammate_proto_test.cpp). The link that uses it is src/teammate_link.cpp.
//
// Lines are one JSON object each, at most MAX_LINE bytes. The reader below takes plain JSON (objects, arrays,
// strings, whole numbers, true/false/null), at most 6 levels deep; anything else is refused. Nothing read is ever
// used as a path, a command line or code: ids and numbers select from the game's own tables, text is only shown.
namespace TeammateProto
{
enum
{
    MAX_LINE = 8192,
    SNAPSHOT_MAX = 6144,
    SNAPSHOT_EVERY_MS = 2000,
    STALE_MS = 6000,
    LINE_GAP_MS = 6000,
    SAY_MAX = 140,
    CHAT_MAX = 160,
    QUEUE_MAX = 3,
    BUILD_COOLDOWN_MS = 10000,
    BEAM_COOLDOWN_MS = 60000,
    PLAN_HOLD_MS = 8000,   // a plan stays at least this long unless the threat changed
    TABLES_KEPT = 4,
    RESULT_REPEATS = 2,
};

// ---------------------------------------------------------------- JSON
struct JVal
{
    enum Type { NUL, BOOL, INT, STR, ARR, OBJ } type = NUL;
    bool b = false;
    long long n = 0;
    std::string s;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;

    const JVal *Get(const char *key) const;          // object member or nullptr
    bool IsInt() const { return type == INT; }
    bool IsStr() const { return type == STR; }
};
bool ParseJson(const std::string &text, JVal *out, std::string *err);
std::string Quote(const std::string &s); // a JSON string, control characters escaped

// ---------------------------------------------------------------- the snapshot (INTERFACE.md §2.2)
struct Squad { int id = 0; std::string type; int n = 0; int x = 0, y = 0; int health = 100; std::string task = "idle";
               bool hasTarget = false; int tx = 0, ty = 0; bool byPlayer = false; };
struct Seen { int id = 0; std::string faction, kind; int x = 0, y = 0; uint32_t gid = 0; /* not sent */ };
struct Fact { int id = 0; std::string text; };
struct Cand { int id = 0; std::string act; int x = 0, y = 0; std::string label; std::vector<int> facts;
              int dist = -1, foes = -1, cost = -1; std::string kind; int buildType = -1;
              // not sent: what the target was when offered (checked again when an order for it runs)
              uint32_t gid = 0; int owner = -1, purpose = -1; };
struct Unit { int id = 0; std::string name; int cost = 0; int vtype = -1; };
struct ResultLine { int n = 0, sid = 0, i = 0; std::string cmd; bool ok = false; std::string why; int sent = 0; };
struct Side { int owner = 0; std::string faction; bool hasStation = false; int x = 0, y = 0; int energy = 0, reserve = 0;
              int sectors = 0; bool underAttack = false; };
struct Plan { bool set = false; std::string name; int sinceMs = 0; int target = 0; /* C id, 0 = none */ };

struct Snapshot
{
    int sid = 0, t = 0;
    Side me, player;
    std::string commander = "idle";
    bool fStationAttacked = false, fPowerLow = false, fEnemyStationSeen = false;
    Plan plan;
    std::vector<Squad> squads;
    std::vector<Seen> seen;
    std::vector<Fact> facts;
    std::vector<Cand> cands;
    std::vector<Unit> units;
    std::vector<ResultLine> results;
    int buildMs = 0, beamMs = 0;
};
// compact JSON, at most maxBytes: drops (in this order) seen enemies beyond 6, candidates from the end, facts no kept
// candidate cites from the end, squads beyond 6, until it fits. *dropped = how many items went.
std::string EncodeSnapshot(Snapshot s, size_t maxBytes, int *dropped, Snapshot *sent = nullptr);
std::string EncodeHello(const std::string &callsign, int owner, const std::string &faction, int playerOwner,
                        const std::string &playerFaction, const std::string &map, int decideMs);
std::string EncodeChat(int cid, int t, const std::string &text); // text cut to CHAT_MAX bytes (whole characters)

// ---------------------------------------------------------------- answers (INTERFACE.md §3, §5)
struct Cmd
{
    std::string cmd;       // send_squad new_squad build beam_station set_aggression
    int squad = 0;         // S id
    int target = 0;        // C id
    int unit = 0;          // V id
    int count = 0;
    std::string kind;      // power flak radar
    int site = 0;          // C id
    int level = -1;
};
// exact arg sets, ids by pattern [SCV][0-9]{1,3}, ints by range; false + why ("not_allowed")
bool ParseCommand(const JVal &v, Cmd *out, std::string *why);

struct Decision
{
    int sid = 0, t = 0;
    std::string plan;
    std::vector<JVal> commands;   // each checked alone (a bad one is refused, the rest still apply)
    std::vector<std::string> because;
    int replyTo = -1;
};
// exactly the keys type, sid, t, plan, commands, because (1-4 distinct fact ids), reply_to; each once
bool ParseDecision(const JVal &v, Decision *out, std::string *why);
bool KnownPlan(const std::string &p);   // attack defend expand build_up hold
bool IsStale(int nowT, int decidedT);   // nowT - decidedT > STALE_MS (and a decision from the future is stale too)
// whether this command kind (with its candidate's act) fits the plan (INTERFACE.md §5 "Plan fit")
bool FitsPlan(const std::string &plan, const std::string &cmd, const std::string &candAct);

// A shown line from the helper: canonical UTF-8 only (no overlong forms, surrogates or values past U+10FFFF), control
// and format characters removed (C0, C1, bidi controls, line/paragraph separators, zero-width), every remaining
// character one the game's fonts draw (FontDraws), at most SAY_MAX bytes, trimmed. "" = refused: the caller shows
// its own template line instead.
std::string CleanSay(const std::string &text);
bool DecodeUtf8(const std::string &s, std::vector<uint32_t> *cps); // strict; false on any malformed sequence
bool FontDraws(uint32_t cp);  // printable ASCII, Latin-1, Cyrillic, Japanese kana / common CJK, CJK and full-width punctuation
// every number in the line (a run of digits, so also both halves of a sector "x-y") is one the facts state
// (no snapshot sent yet, i.e. empty facts: no number at all is accepted)
bool OnlyKnownNumbers(const std::string &line, const std::string &factsText);

// Lines to the helper: one buffer of whole lines with a byte and a line cap; when full the oldest unstarted line goes
// (counted). The line being written is never cut.
struct OutQueue
{
    size_t maxBytes = 16384, maxLines = 8;
    std::vector<std::string> lines;   // [0] may be partly written
    std::vector<int> tags;            // the caller's tag per line (0 = none)
    std::vector<int> sentTags, droppedTags;   // tags of lines written completely / dropped unsent, since the caller took them
    size_t sentOfFront = 0;
    int dropped = 0;
    bool Push(const std::string &line, int tag = 0);   // false when it cannot fit at all (too long): dropped
    size_t Bytes() const;
    bool Empty() const { return lines.empty(); }
    const char *Data() const { return lines.front().data() + sentOfFront; }
    size_t Left() const { return lines.front().size() - sentOfFront; }
    void Wrote(size_t n);
};

// ---------------------------------------------------------------- the game's checks of a decision (INTERFACE.md §5)
// what a snapshot exposed, as sent (after trimming): its candidates, units, squad and fact ids, fact texts
struct Table { int sid = 0, t = 0; std::vector<Cand> cands; std::vector<Unit> units; std::vector<int> squadIds;
               std::vector<int> factIds; std::string factsText; };
Table TableOf(const Snapshot &sentSnapshot);
struct SquadRef { int id = 0; uint32_t gid = 0; bool byPlayer = false; };
struct GameState
{
    int now = 0;                    // game time
    int energy = 0, reserve = 0;    // what orders may spend: energy - reserve
    int buildReadyAt = 0, beamReadyAt = 0; // game time the cool-downs end
    int queueRoom = QUEUE_MAX;
    int buildPending = 0, beamPending = 0; // accepted builds / beams not finished yet (they hold the cool-down)
    bool underAttack = false;       // our own station
    bool playerHold = false;        // the player asked the ally to hold: no attack or expansion leaves
    std::vector<Table> tables;      // the last TABLES_KEPT snapshots sent, newest last (the newest is "now")
    std::vector<SquadRef> squads;   // our squads now (S ids are stable)
};
struct Checked
{
    int i = 0;                      // index in the decision
    Cmd cmd;                        // as parsed (cmd "" when it did not parse)
    bool ok = false;
    std::string why;                // energy cooldown unknown_id stale queue_full not_allowed blocked
    Cand cand;                      // the candidate NOW (target or site)
    Unit unit;                      // the vehicle type NOW (new_squad)
    uint32_t squadGid = 0;
    int cost = 0;
};
enum Verdict { V_OK, V_STALE, V_UNKNOWN_SID, V_BAD };
// The whole decision: dropped when stale or about a snapshot we no longer keep; else every command checked alone
// against the state now (ids looked up in the decision's own snapshot, then the same object now).
Verdict CheckDecision(const Decision &d, const GameState &g, std::vector<Checked> *out);

// ---------------------------------------------------------------- what this side can see
struct Thing { int owner = 0; std::string faction, kind; int x = 0, y = 0; uint8_t viewMask = 0; int dist = 0; uint32_t gid = 0;
               bool hidden = false; /* hidden from every owner of this side */ };
// the enemy things in a sector this side sees (viewMask & sightMask), never a friend's, nearest first, at most max
std::vector<Seen> PickSeen(const std::vector<Thing> &all, uint8_t sightMask, uint8_t friendMask, size_t max);

// A ticker line in rows that fit: at most maxWidth by `width` and at most maxBytes bytes each (the message log keeps
// 125 bytes a row), broken at spaces, a word longer than a row at a whole character; rows after the first start with
// two spaces
std::vector<std::string> WrapRows(const std::string &text, int maxWidth, size_t maxBytes,
                                  const std::function<int(const std::string &)> &width);

// ---------------------------------------------------------------- the game's own guards
// one line at most every gap ms (game time); a line that comes too soon is dropped, not queued
struct LineGate
{
    int last = -1;
    bool Ready(int now, int gap = LINE_GAP_MS) const { return last < 0 || now < last || now - last >= gap; }
    void Shown(int now) { last = now; }
};

// The two rules that a small model gets wrong (the helper's evidence, §5): our own station under attack comes before
// anything else, and a plan is not flipped within PLAN_HOLD_MS unless the threat changed.
struct PlanGuard
{
    std::string plan;          // in force ("" = none: the commander's own)
    int since = 0;             // game time it was set
    bool threatAtSet = false;  // our station was under attack when it was set

    // the plan that will be in force after a decision asks for `wanted`, at game time now
    std::string Decide(const std::string &wanted, int now, bool underAttack, bool *changed, const char **why);
    // a command against a candidate of this act is allowed while our station is under attack?
    static bool AllowedUnderAttack(const std::string &candAct) { return candAct == "defend"; }
};
}

#endif
