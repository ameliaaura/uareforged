#ifndef UA_KILL_CREDIT_H
#define UA_KILL_CREDIT_H

// 2026-12-03: adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the idea of crediting a
// shared station's kills to the player who drove the killer, and of not counting the units that die only because
// their own station died. Rewritten for this engine: the credit is fixed when the shot leaves (not looked up when
// the victim dies), and it names a participant, not a slot.
//
// Kill tally of a shared-station session. Kept on the HOST only, filled only from
// the host's own damage and death path (src/kill_credit_hooks.h): for every unit destroyed in the mission, who gets
// the credit:
//   a PLAYER   one participant: the host's player (slot 0) or a guest (slots 1-3), with its participant number (a
//              seat used again by someone else is another participant, never merged with the first);
//   FORCES     the shared station's own forces: its squads under the computer's control, its guns, the station;
//   NOBODY     another side's kill, no killer, a unit that died only because its own station died (cascade), a
//              friendly or allied casualty, or a death that did not come through the host's own damage path.
//
// The rules (OriginOf, Resolve) are pure functions of a few facts, so tests/kill_credit_test.cpp checks every case
// without the engine. No engine headers.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace KillCredit
{
enum Class : uint8_t
{
    C_PLAYER = 0,
    C_FORCES = 1,
    C_NOBODY = 2
};

// why a credit is what it is (logs, tests, the report's team counters)
enum Why : uint8_t
{
    W_NONE = 0,
    W_DRIVEN,         // a player drove the shooter when the shot hit (machine gun, sled blast, any direct hit)
    W_PROJECTILE,     // a projectile (missile, rocket, bomb) a player fired: fixed when it left the launcher
    W_FORCES_AI,      // a unit of the station nobody drove
    W_FORCES_STATION, // the station itself or one of its guns, not driven (a player only sitting in the station)
    W_ENEMY,          // the killer is not of the shared station's side
    W_NO_KILLER,      // no killer (a crash, a building falling, the level's own destruction)
    W_CASCADE,        // the unit died only because its own station died
    W_FRIENDLY,       // the victim is the station's own side or an ally
    W_OTHER_PATH,     // the death did not come through the host's own damage path (never credited)
    W_COUNT
};

enum Kind : uint8_t
{
    K_DIRECT = 0,      // a hit with no shot object (the damage call's own unit)
    K_PROJECTILE,      // a missile, rocket or bomb
    K_MGUN,            // the machine gun's per-victim damage
    K_BLAST            // the rock sled's blast
};

const char *WhyName(uint8_t why);
const char *KindName(uint8_t kind);

static const uint8_t kNoSlot = 0xFF;
static const int kSlots = 4;            // slot 0 the host's player, 1..3 guests

struct Origin
{
    uint8_t cls = C_NOBODY;
    uint8_t why = W_NONE;
    uint8_t kind = K_DIRECT;
    uint8_t slot = kNoSlot;             // C_PLAYER: 0..3
    uint32_t participant = 0;           // C_PLAYER: the participant (never 0)
};

// what the host knows about the unit a shot came from, at the moment the shot left (projectile) or hit (others)
struct Shooter
{
    bool present = false;       // there is a killer unit at all
    bool ours = false;          // it belongs to the shared station's side (the host's station owner)
    bool station = false;       // it is the station itself
    bool gun = false;           // it is a gun (a station gun or a gun building)
    bool hostDrives = false;    // the host's player drives it (user input on it at the host); never the station
    int leaseSlot = -1;         // a guest drives it through a lease held at the host: that guest's slot (1..3)
    uint32_t leaseParticipant = 0;
    uint32_t hostParticipant = 1;
};

// the shot's origin: who gets a kill this shot makes
Origin OriginOf(const Shooter &s, uint8_t kind);

struct Victim
{
    bool hostile = true;    // an enemy of the shared station's side (not its own, not an ally)
    bool cascade = false;   // dying in its own station's death
    bool hostPath = true;   // the death came through the host's own damage path (a damage call on the host)
};

// the credit of a death: the shot's origin, unless the victim's facts say it is nobody's
Origin Resolve(const Victim &v, const Origin &shot);

// ---- the tally -------------------------------------------------------------------------------------------------
// One row per PARTICIPANT of the mission (the seat is only shown: a player who comes back in another seat keeps one
// row). Rows are made when a participant is seen in the mission's roster (even one who never fires) or credited;
// a participant who leaves keeps the row for this mission. kMaxRows - 1 participants get a row of their own (the END
// summary's 24); past that the last row is "other players".
struct Row
{
    uint8_t slot = kNoSlot;     // the seat it was last seen in (0..3), shown only; kNoSlot = the "other players" row
    uint32_t participant = 0;   // the key (never 0); 0 = the "other players" row
    std::string name;
    bool present = true;        // still in the session (false: left during the mission)
    uint32_t kills = 0;
    uint32_t losses = 0;        // vehicles this participant was driving when they were destroyed
    std::map<uint16_t, uint32_t> byType;   // victim type (vehicle id; 0x8000 = a station) -> kills
};

struct Entry
{
    uint8_t cls = C_NOBODY;
    uint8_t why = W_NONE;
    uint8_t row = 0xFF;         // C_PLAYER: the row
    uint16_t vp = 0;            // victim type (0x8000 = a station)
};

class Tally
{
public:
    static const int kIndividual = 24;               // participants with a row of their own (the END summary's limit)
    static const int kMaxRows = kIndividual + 1;     // ... and the "other players" row
    static const uint32_t kMaxEntries = 65536;       // per-kill detail kept (the counters go on past it)

    void Reset();

    // the row of a participant (made on first use; the seat and name are updated, never the key); past kIndividual
    // participants the "other players" row
    int RowOf(uint32_t participant, uint8_t slot);
    // the roster: a participant of this mission (made a row even with no kill), its seat, name and whether it is
    // still in the session
    void NoteParticipant(uint32_t participant, uint8_t slot, const std::string &name, bool present);

    // a kill written to the history (its ordinal = its place among the history's kill records, from 0)
    uint32_t NoteKill(const Origin &credit, uint16_t victimType);
    // a death that wrote no kill record (no killer): only counted
    void NoteNoRecord() { _noRecord++; }
    // a vehicle a participant was driving was destroyed
    void NoteLoss(uint32_t participant, uint8_t slot);

    const std::vector<Row> &Rows() const { return _rows; }
    const std::vector<Entry> &Entries() const { return _entries; }
    uint32_t Kills() const { return _ordinal; }          // kill records so far
    uint32_t Count(uint8_t why) const { return why < W_COUNT ? _why[why] : 0; }
    uint32_t Forces() const { return _forces; }
    uint32_t NoRecord() const { return _noRecord; }
    bool Partial() const { return _ordinal > _entries.size(); }

private:
    std::vector<Row> _rows;
    std::vector<Entry> _entries;
    uint32_t _ordinal = 0;
    uint32_t _forces = 0;
    uint32_t _noRecord = 0;
    uint32_t _why[W_COUNT] = {0};
};

// ---- the debriefing's count-up: the kills of each row as far as the replay has got -------------------------------
// The credit of one history kill record, as the report carries it: a row index (0..kMaxRows-1), or one of these
static const uint8_t kCreditForces = 0xFE;
static const uint8_t kCreditNobody = 0xFF;
uint8_t CreditCode(const Entry &e);

// credits: one value per history kill record in order (Report::credits); rows: how many rows
class ReplayCount
{
public:
    void Reset(size_t rows) { _seen = 0; _rows.assign(rows, 0); _forces = 0; }
    // one more history kill record was replayed
    void Kill(const std::vector<uint8_t> &credits);
    uint32_t Row(size_t r) const { return r < _rows.size() ? _rows[r] : 0; }
    uint32_t Forces() const { return _forces; }
    uint32_t Seen() const { return _seen; }

private:
    uint32_t _seen = 0;
    std::vector<uint32_t> _rows;
    uint32_t _forces = 0;
};
}

#endif
