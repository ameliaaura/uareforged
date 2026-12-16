#ifndef UA_JOIN_RUN_H
#define UA_JOIN_RUN_H

// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: a friend may join
// a shared mission that is already running; the host holds the game while it takes the world's state and sends it to
// that one friend in numbered pieces; the friend builds the mission from its own files, puts the host's state on top and
// enters play at the station; joins are served one at a time; a player who drops and comes back is treated as a new
// join. What is done differently, and why:
//   - no save file: the state is the host's existing full update of every station tree plus the shared world messages
//     (sectors, buildings, technology, the station's pools) as typed records in memory, never a file or a path; the
//     guest checks every record against its own mission before anything is applied, and applies all or nothing (theirs
//     wrote a save, read it back on the guest through the save parsers and applied it as it went);
//   - the pieces carry a stream number, the mission's start id, the level and a checksum; a piece is placed only at a
//     chunk boundary with its exact length, a repeat must be identical (theirs counted received bytes per offset, so
//     overlapping pieces could look complete, and a stream had no identity);
//   - the joiner is a seat from the moment it connects (bound to its connection, a new generation), but it counts for
//     nothing until its state is in: no barrier waits for it, no world message reaches it, it cannot order or drive
//     (theirs excluded the joining player from broadcasts by name and kept the others paused for up to two minutes);
//   - the hold that keeps the world still while the state is taken and applied has its own reason, apart from a
//     player's pause, and a stated wall-clock limit after which the joiner is dropped and the others play on;
//   - reconnect: a fresh free seat, a new binding, no rights carried over (theirs matched a returning player by name
//     and could hand it its old vehicle back; here the name only picks the debriefing row and, when free, the colour).
//
// The data side of joining a running shared mission (no engine types; tests/join_run_test.cpp). The engine side is
// src/join_run_engine.cpp (host and guest steps), src/yw_net.cpp (the world's records: capture, checks, apply) and
// src/coop_flow_engine.cpp (the transfer and the hold).
//
// The baseline: consecutive records, each `u8 type, u8 version (1), u16 0, u32 bytes` then exactly `bytes` of payload
// (little-endian, no padding). The first record is HEADER, the last END, each exactly once. Every other type has a fixed
// size or a stated range; a record of an unknown type, a wrong version, a reserved byte that is not 0, a length out of
// range or anything after END fails the whole baseline.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace JoinRun
{

// ---- stated limits (wall clock) ----
constexpr uint32_t kLoadLimitMs = 120000;   // a late joiner builds the mission and reports loaded within this (no hold
                                            // meanwhile: the others play on); else it is dropped with the reason
constexpr uint32_t kHoldLimitMs = 20000;    // the snapshot hold: from the capture until the joiner is in play; then the
                                            // joiner is dropped with the reason and the hold ends for everyone else
constexpr uint32_t kBeginResendMs = 250;    // BEGIN to the joiner again until it answers
constexpr uint32_t kMaxBaseline = 4u << 20; // bytes of one baseline (the transfer refuses more at its OPEN)
constexpr uint32_t kPartsPerTick = 96;      // baseline pieces to the joiner per send tick (a hold is running)
constexpr size_t kMaxRecords = 8192;

// ---- the start message of a late join ----
// The LOAD a late joiner gets names the running start (its id) and says in the top bit of its level word that this start
// needs a mission state before its BEGIN: the requirement arrives with the start itself and is taken when that start is
// accepted, so no separately delivered message can be missing or late. Every other start has the bit clear.
constexpr uint32_t kLoadLateBit = 0x80000000u;
inline uint32_t LoadLevelWord(uint32_t level, bool late) { return (level & ~kLoadLateBit) | (late ? kLoadLateBit : 0); }
inline uint32_t LoadLevel(uint32_t word) { return word & ~kLoadLateBit; }
inline bool LoadLate(uint32_t word) { return (word & kLoadLateBit) != 0; }
constexpr size_t kRecordHead = 8;
constexpr size_t kMaxMessageBytes = 65536;  // one embedded game message (the largest is a station's full update)
constexpr size_t kMaxStations = 64;
constexpr size_t kMaxMounts = 16;
constexpr size_t kMaxExtensionBytes = 16384;
constexpr uint32_t kMagic = 0x3242524Au;    // "JRB2"
constexpr size_t kMaxTreeRecords = 1022;    // a station tree in one full update (its end record has the last slot)
constexpr size_t kMaxCells = 65536;
constexpr size_t kMaxWaypoints = 32;
constexpr size_t kMaxTech = 1024;           // technology taken in one mission (more refuses a join, never drops one)

enum RecordType : uint8_t
{
    REC_HEADER = 1,      // the mission, the moment (the host's mission time), the pause, the regroup revision
    REC_MESSAGE = 2,     // one game message exactly as the host sends it in play: a station's full update (its station
                         // guns carry their mount; projectiles travel as their own records), its command ids, the
                         // station's pools; checked as in play
    REC_STATIONS = 3,    // the stations alive on the host (a station not listed is removed on the joiner)
    REC_UNUSED_4 = 4,    // (the first format's gun list: refused)
    REC_CONSTRUCT = 5,   // a building under construction: sector, building, owner, build number, time done / total
    REC_OCCUPANCY = 6,   // who drives what (the occupancy message's payload, src/shared_play.h EncodeTaken)
    REC_EXTENSION = 7,   // a later part's own state (u16 id, u16 0, bytes): presence, station log, gauges; required
    REC_END = 8,
    REC_CELL = 9,        // one sector: owner, sector type and model, purpose, building, power, the nine healths
    REC_POWER = 10,      // one power station of the host's registry: sector, power, effective power
    REC_TECH = 11,       // one technology taken, in the order taken (replayed without the "new technology" news)
    REC_ACTOR = 12,      // one actor's live state: targets, aggression, route and progress, motion, phase ages, maximum
    REC_LOOSE = 13,      // an actor of no station (the top level of the host's unit list)
    REC_BEAM = 14,       // a station beaming: its destination, the time left, its effect phase
    REC_SUPER = 15,      // one super item: state, activating owner, countdown, ages, blast radius
    REC_WATERMARK = 16,  // the build numbers per sector (src/shared_play.h BuildSeqs), seeded after the mission's own start
    REC_MISSILE = 17,    // a projectile in flight (or, exploding, an id to retire): its carrier, flight, timers and target
    REC_COUNT
};

inline const char *RecordName(uint8_t t)
{
    static const char *n[] = {"?", "header", "message", "stations", "unused", "construction", "occupancy", "extension", "end",
                              "sector", "power station", "technology", "actor", "loose actor", "beam", "super item",
                              "build numbers", "projectile"};
    return t < REC_COUNT ? n[t] : "?";
}

inline void PutU16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline void PutU32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint16_t GetU16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t GetU32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// ---- HEADER (44 bytes) ----
//   u32 magic, u32 level, u32 start id, u32 host game time (ms), u32 pause revision, u8 pause flags (bit 0 a player's
//   pause, bit 1 the snapshot hold), u8 pause actor seat (0..3), u16 0, u32 occupancy revision, u32 reorder revision,
//   u32 host fingerprint (src/join_run_engine.cpp Fingerprint), u32 shared station id, u32 record count (this one and END
//   included)
constexpr size_t kHeaderBytes = 44;
struct Header
{
    uint32_t level = 0, startId = 0, hostTime = 0, pauseRev = 0;
    uint8_t pauseFlags = 0, pauseActor = 0;
    uint32_t occupancyRev = 0, reorderRev = 0, fingerprint = 0, station = 0, records = 0;
};
inline void EncodeHeader(const Header &h, uint8_t *b)
{
    PutU32(b, kMagic);
    PutU32(b + 4, h.level);
    PutU32(b + 8, h.startId);
    PutU32(b + 12, h.hostTime);
    PutU32(b + 16, h.pauseRev);
    b[20] = h.pauseFlags;
    b[21] = h.pauseActor;
    b[22] = b[23] = 0;
    PutU32(b + 24, h.occupancyRev);
    PutU32(b + 28, h.reorderRev);
    PutU32(b + 32, h.fingerprint);
    PutU32(b + 36, h.station);
    PutU32(b + 40, h.records);
}
inline bool DecodeHeader(const uint8_t *b, size_t n, Header *h)
{
    if ( n != kHeaderBytes || GetU32(b) != kMagic || b[22] || b[23] || b[20] > 3 || b[21] > 3 )
        return false;
    h->level = GetU32(b + 4);
    h->startId = GetU32(b + 8);
    h->hostTime = GetU32(b + 12);
    h->pauseRev = GetU32(b + 16);
    h->pauseFlags = b[20];
    h->pauseActor = b[21];
    h->occupancyRev = GetU32(b + 24);
    h->reorderRev = GetU32(b + 28);
    h->fingerprint = GetU32(b + 32);
    h->station = GetU32(b + 36);
    h->records = GetU32(b + 40);
    return h->level >= 1 && h->level <= 255 && h->startId != 0 && h->station != 0 && h->records >= 2 && h->records <= kMaxRecords;
}

// ---- STATIONS: u16 count (1..64), u16 0, count x u32 station id (nonzero, unique) ----
inline bool DecodeStations(const uint8_t *b, size_t n, std::vector<uint32_t> *out)
{
    out->clear();
    if ( n < 4 || b[2] || b[3] )
        return false;
    const uint16_t count = GetU16(b);
    if ( count < 1 || count > kMaxStations || n != 4 + 4 * (size_t)count )
        return false;
    for ( uint16_t i = 0; i < count; i++ )
    {
        const uint32_t id = GetU32(b + 4 + 4 * i);
        if ( !id )
            return false;
        for ( uint32_t o : *out )
            if ( o == id )
                return false;
        out->push_back(id);
    }
    return true;
}

// ---- CONSTRUCT (16 bytes): u16 x, u16 y, u8 building, u8 owner (0..7), u16 build number, i32 time done, i32 total ----
constexpr size_t kConstructBytes = 16;
struct Construct
{
    uint16_t x = 0, y = 0;
    uint8_t building = 0, owner = 0;
    uint16_t seq = 0;
    int32_t time = 0, total = 0;
};
inline void EncodeConstruct(const Construct &c, uint8_t *b)
{
    PutU16(b, c.x);
    PutU16(b + 2, c.y);
    b[4] = c.building;
    b[5] = c.owner;
    PutU16(b + 6, c.seq);
    PutU32(b + 8, (uint32_t)c.time);
    PutU32(b + 12, (uint32_t)c.total);
}
inline bool DecodeConstruct(const uint8_t *b, size_t n, Construct *c)
{
    if ( n != kConstructBytes )
        return false;
    c->x = GetU16(b);
    c->y = GetU16(b + 2);
    c->building = b[4];
    c->owner = b[5];
    c->seq = GetU16(b + 6);
    c->time = (int32_t)GetU32(b + 8);
    c->total = (int32_t)GetU32(b + 12);
    // the total's cap first, so the sum below stays in range
    return c->owner <= 7 && c->total >= 0 && c->total <= 3600000 && c->time >= 0 && c->time <= c->total + 600000;
}

// ---- CELL (32 bytes): u16 index, u8 owner (0..7), u8 sector type (0..1: 3x3 / 1x1 as the engine names them), i32 model
//      (type id), u8 purpose (0..8), u8 building map entry, u16 0, i32 purpose index, i32 power, u8 health[9], u8[3] 0 ----
constexpr size_t kCellBytes = 32;
struct Cell
{
    uint16_t index = 0;
    uint8_t owner = 0, sectorType = 0, purpose = 0, building = 0;
    int32_t typeId = 0, purposeIndex = 0, power = 0;
    uint8_t health[9] = {0};
};
inline void EncodeCell(const Cell &c, uint8_t *b)
{
    memset(b, 0, kCellBytes);
    PutU16(b, c.index);
    b[2] = c.owner;
    b[3] = c.sectorType;
    PutU32(b + 4, (uint32_t)c.typeId);
    b[8] = c.purpose;
    b[9] = c.building;
    PutU32(b + 12, (uint32_t)c.purposeIndex);
    PutU32(b + 16, (uint32_t)c.power);
    memcpy(b + 20, c.health, 9);
}
inline bool DecodeCell(const uint8_t *b, size_t n, Cell *c)
{
    if ( n != kCellBytes || b[10] || b[11] || b[29] || b[30] || b[31] )
        return false;
    c->index = GetU16(b);
    c->owner = b[2];
    c->sectorType = b[3];
    c->typeId = (int32_t)GetU32(b + 4);
    c->purpose = b[8];
    c->building = b[9];
    c->purposeIndex = (int32_t)GetU32(b + 12);
    c->power = (int32_t)GetU32(b + 16);
    memcpy(c->health, b + 20, 9);
    return c->owner <= 7 && c->purpose <= 8 && c->typeId >= 0 && c->typeId < 256 && c->power >= 0 && c->power <= 1000000 &&
           c->purposeIndex >= -1 && c->purposeIndex < 65536;
}

// ---- POWER (12 bytes): u16 x, u16 y, i32 power, i32 effective power (both 0..1000000) ----
constexpr size_t kPowerBytes = 12;
struct Power
{
    uint16_t x = 0, y = 0;
    int32_t power = 0, effective = 0;
};
inline void EncodePower(const Power &p, uint8_t *b)
{
    PutU16(b, p.x);
    PutU16(b + 2, p.y);
    PutU32(b + 4, (uint32_t)p.power);
    PutU32(b + 8, (uint32_t)p.effective);
}
inline bool DecodePower(const uint8_t *b, size_t n, Power *p)
{
    if ( n != kPowerBytes )
        return false;
    p->x = GetU16(b);
    p->y = GetU16(b + 2);
    p->power = (int32_t)GetU32(b + 4);
    p->effective = (int32_t)GetU32(b + 8);
    return p->power >= 0 && p->power <= 1000000 && p->effective >= 0 && p->effective <= 1000000;
}

// ---- TECH (8 bytes): u16 x, u16 y, u16 technology (its index in the mission), u8 owner (0..7), u8 0 ----
constexpr size_t kTechBytes = 8;
struct Tech
{
    uint16_t x = 0, y = 0, upgrade = 0;
    uint8_t owner = 0;
};
inline void EncodeTech(const Tech &t, uint8_t *b)
{
    PutU16(b, t.x);
    PutU16(b + 2, t.y);
    PutU16(b + 4, t.upgrade);
    b[6] = t.owner;
    b[7] = 0;
}
inline bool DecodeTech(const uint8_t *b, size_t n, Tech *t)
{
    if ( n != kTechBytes || b[7] )
        return false;
    t->x = GetU16(b);
    t->y = GetU16(b + 2);
    t->upgrade = GetU16(b + 4);
    t->owner = b[6];
    return t->owner <= 7;
}

// ---- ACTOR (120 bytes + 12 per waypoint) ----
//   u32 id; u8 aggression (0..100), u8 primary target type (0..6), u8 secondary target type (0..6), u8 waypoints (0..32);
//   u32 primary target unit (0 none), u32 secondary target unit; i32 primary target sector (-1 none), i32 secondary target
//   sector; f32 primary target place[3], f32 secondary target place[3]; i16 current waypoint (-1..31); u8 status;
//   u8 effect mode (0..2); u32 status flags; f32 flight direction[3], f32 speed; i32 age since death (ms, -1 alive),
//   i32 age since its beam began (ms, -1 none); i32 scale time left, i32 scale duration, i32 scale position, f32 scale
//   start, f32 scale speed, f32 scale acceleration; i32 maximum energy; i32 delay before its beam-out starts (ms, a gate
//   departure's stagger); u32 the primary target's squad (its command id, remembered after the target itself is gone),
//   u32 the secondary target's; then waypoints x f32[3]
// Ages are durations: the joiner sets each actor's stamps from its own clock (so nothing ages at once on entry).
constexpr size_t kActorHead = 120;
struct Actor
{
    uint32_t id = 0;
    uint8_t aggr = 0, primType = 0, secType = 0, wpCount = 0;
    uint32_t primUnit = 0, secUnit = 0;
    int32_t primCell = -1, secCell = -1;
    float primPos[3] = {0, 0, 0}, secPos[3] = {0, 0, 0};
    int16_t curWp = -1;
    uint8_t status = 0, vpMode = 0;
    uint32_t flags = 0;
    float flyDir[3] = {0, 0, 0}, flyLen = 0;
    int32_t deadAge = -1, beamAge = -1;
    int32_t scaleTime = 0, scaleDuration = 0, scalePos = 0;
    float scaleStart = 0, scaleSpeed = 0, scaleAccel = 0;
    int32_t energyMax = 0;
    int32_t scaleDelay = 0;
    uint32_t primCmd = 0, secCmd = 0;
    float wp[kMaxWaypoints][3];
};
// The remembered target squads (primCmd, secCmd: command ids, never indexes; a remembered one may name a squad that is
// gone). Allowed: any value with no primary target (it outlived its target: the 1998 simulation looks for that squad
// again) or with a unit target; 0 with a primary target of a sector, a formation or a direction (the engine clears it
// whenever it sets one of those: src/ypabact.cpp SetTarget); any secondary value (set when a fight begins, kept after).
inline bool RememberedCmdsOk(uint8_t primType, uint32_t primCmd)
{
    return !primCmd || primType == 0 || primType == 2 || primType == 6;
}
inline void PutF32(uint8_t *p, float f) { uint32_t v; memcpy(&v, &f, 4); PutU32(p, v); }
inline float GetF32(const uint8_t *p) { uint32_t v = GetU32(p); float f; memcpy(&f, &v, 4); return f; }
inline bool Finite(float f) { return f == f && f < 1e9f && f > -1e9f; }
inline size_t EncodeActor(const Actor &a, std::vector<uint8_t> *out)
{
    const size_t n = kActorHead + 12 * (size_t)a.wpCount;
    out->assign(n, 0);
    uint8_t *b = out->data();
    PutU32(b, a.id);
    b[4] = a.aggr; b[5] = a.primType; b[6] = a.secType; b[7] = a.wpCount;
    PutU32(b + 8, a.primUnit);
    PutU32(b + 12, a.secUnit);
    PutU32(b + 16, (uint32_t)a.primCell);
    PutU32(b + 20, (uint32_t)a.secCell);
    for ( int i = 0; i < 3; i++ )
    {
        PutF32(b + 24 + 4 * i, a.primPos[i]);
        PutF32(b + 36 + 4 * i, a.secPos[i]);
        PutF32(b + 56 + 4 * i, a.flyDir[i]);
    }
    PutU16(b + 48, (uint16_t)a.curWp);
    b[50] = a.status;
    b[51] = a.vpMode;
    PutU32(b + 52, a.flags);
    PutF32(b + 68, a.flyLen);
    PutU32(b + 72, (uint32_t)a.deadAge);
    PutU32(b + 76, (uint32_t)a.beamAge);
    PutU32(b + 80, (uint32_t)a.scaleTime);
    PutU32(b + 84, (uint32_t)a.scaleDuration);
    PutU32(b + 88, (uint32_t)a.scalePos);
    PutF32(b + 92, a.scaleStart);
    PutF32(b + 96, a.scaleSpeed);
    PutF32(b + 100, a.scaleAccel);
    PutU32(b + 104, (uint32_t)a.energyMax);
    PutU32(b + 108, (uint32_t)a.scaleDelay);
    PutU32(b + 112, a.primCmd);
    PutU32(b + 116, a.secCmd);
    for ( int w = 0; w < a.wpCount; w++ )
        for ( int i = 0; i < 3; i++ )
            PutF32(b + kActorHead + 12 * w + 4 * i, a.wp[w][i]);
    return n;
}
inline bool DecodeActor(const uint8_t *b, size_t n, Actor *a)
{
    if ( n < kActorHead )
        return false;
    a->id = GetU32(b);
    a->aggr = b[4]; a->primType = b[5]; a->secType = b[6]; a->wpCount = b[7];
    if ( !a->id || a->aggr > 100 || a->primType > 6 || a->secType > 6 || a->wpCount > kMaxWaypoints ||
         n != kActorHead + 12 * (size_t)a->wpCount )
        return false;
    a->primUnit = GetU32(b + 8);
    a->secUnit = GetU32(b + 12);
    a->primCell = (int32_t)GetU32(b + 16);
    a->secCell = (int32_t)GetU32(b + 20);
    bool fin = true;
    for ( int i = 0; i < 3; i++ )
    {
        a->primPos[i] = GetF32(b + 24 + 4 * i);
        a->secPos[i] = GetF32(b + 36 + 4 * i);
        a->flyDir[i] = GetF32(b + 56 + 4 * i);
        fin = fin && Finite(a->primPos[i]) && Finite(a->secPos[i]) && Finite(a->flyDir[i]);
    }
    a->curWp = (int16_t)GetU16(b + 48);
    a->status = b[50];
    a->vpMode = b[51];
    a->flags = GetU32(b + 52);
    a->flyLen = GetF32(b + 68);
    a->deadAge = (int32_t)GetU32(b + 72);
    a->beamAge = (int32_t)GetU32(b + 76);
    a->scaleTime = (int32_t)GetU32(b + 80);
    a->scaleDuration = (int32_t)GetU32(b + 84);
    a->scalePos = (int32_t)GetU32(b + 88);
    a->scaleStart = GetF32(b + 92);
    a->scaleSpeed = GetF32(b + 96);
    a->scaleAccel = GetF32(b + 100);
    a->energyMax = (int32_t)GetU32(b + 104);
    a->scaleDelay = (int32_t)GetU32(b + 108);
    a->primCmd = GetU32(b + 112);
    a->secCmd = GetU32(b + 116);
    for ( int w = 0; w < a->wpCount; w++ )
        for ( int i = 0; i < 3; i++ )
        {
            a->wp[w][i] = GetF32(b + kActorHead + 12 * w + 4 * i);
            fin = fin && Finite(a->wp[w][i]);
        }
    return fin && Finite(a->flyLen) && Finite(a->scaleStart) && Finite(a->scaleSpeed) && Finite(a->scaleAccel) &&
           a->curWp >= -1 && a->curWp < (int)kMaxWaypoints && a->vpMode <= 2 && a->deadAge >= -1 && a->beamAge >= -1 &&
           a->deadAge <= 36000000 && a->beamAge <= 36000000 && a->energyMax >= 0 && a->energyMax <= 100000000 &&
           a->primCell >= -1 && a->secCell >= -1 && a->scaleDelay >= -60000 && a->scaleDelay <= 60000;
}

// ---- LOOSE (32 bytes): u32 id, u8 owner (0..7), u8 prototype, u8 status, u8 0, u32 status flags, i32 energy,
//      f32 place[3], i8 turn[3] (the full update's units), u8 0 ----
constexpr size_t kLooseBytes = 32;
struct Loose
{
    uint32_t id = 0;
    uint8_t owner = 0, proto = 0, status = 0;
    uint32_t flags = 0;
    int32_t energy = 0;
    float pos[3] = {0, 0, 0};
    int8_t rot[3] = {0, 0, 0};
};
inline void EncodeLoose(const Loose &l, uint8_t *b)
{
    memset(b, 0, kLooseBytes);
    PutU32(b, l.id);
    b[4] = l.owner; b[5] = l.proto; b[6] = l.status;
    PutU32(b + 8, l.flags);
    PutU32(b + 12, (uint32_t)l.energy);
    for ( int i = 0; i < 3; i++ )
    {
        PutF32(b + 16 + 4 * i, l.pos[i]);
        b[28 + i] = (uint8_t)l.rot[i];
    }
}
inline bool DecodeLoose(const uint8_t *b, size_t n, Loose *l)
{
    if ( n != kLooseBytes || b[7] || b[31] )
        return false;
    l->id = GetU32(b);
    l->owner = b[4]; l->proto = b[5]; l->status = b[6];
    l->flags = GetU32(b + 8);
    l->energy = (int32_t)GetU32(b + 12);
    bool fin = true;
    for ( int i = 0; i < 3; i++ )
    {
        l->pos[i] = GetF32(b + 16 + 4 * i);
        l->rot[i] = (int8_t)b[28 + i];
        fin = fin && Finite(l->pos[i]);
    }
    return fin && l->id && l->owner <= 7;
}

// ---- BEAM (28 bytes): u32 station, i32 time left (1..1500 ms), i32 effect phase (ms), f32 destination[3], u8 the
//      effect slot at the station (its flags: shown or not), u8 the effect slot at the destination, u16 0 ----
// The phase counts towards the next toggle of the two effect slots; the slots say what that toggle turns off or on.
constexpr size_t kBeamBytes = 28;
struct Beam
{
    uint32_t station = 0;
    int32_t left = 0, fx = 0;
    float pos[3] = {0, 0, 0};
    uint8_t slotFrom = 0, slotTo = 0;
};
inline void EncodeBeam(const Beam &m, uint8_t *b)
{
    PutU32(b, m.station);
    PutU32(b + 4, (uint32_t)m.left);
    PutU32(b + 8, (uint32_t)m.fx);
    for ( int i = 0; i < 3; i++ )
        PutF32(b + 12 + 4 * i, m.pos[i]);
    b[24] = m.slotFrom;
    b[25] = m.slotTo;
    b[26] = b[27] = 0;
}
inline bool DecodeBeam(const uint8_t *b, size_t n, Beam *m)
{
    if ( n != kBeamBytes || b[26] || b[27] || b[24] > 3 || b[25] > 3 )
        return false;
    m->slotFrom = b[24];
    m->slotTo = b[25];
    m->station = GetU32(b);
    m->left = (int32_t)GetU32(b + 4);
    m->fx = (int32_t)GetU32(b + 8);
    bool fin = true;
    for ( int i = 0; i < 3; i++ )
    {
        m->pos[i] = GetF32(b + 12 + 4 * i);
        fin = fin && Finite(m->pos[i]);
    }
    return fin && m->station && m->left > 0 && m->left <= 1500 && m->fx >= -1500 && m->fx <= 1500;
}

// ---- MISSILE (148 bytes): a projectile on its carrier's list ----
//   u32 id, u32 carrier (the unit whose list holds it), u32 launcher (the unit it names as its emitter), u16 weapon
//   prototype, u8 owner (0..7), u8 status; f32 place[3], f32 flight direction[3], f32 speed, f32 turn[9]; i32 energy,
//   i32 life left, i32 drive time left, i32 delay left, i32 flags; f32 start height; i32 live missile type; f32 drag,
//   f32 static drag; u8 target type (0 none, 1 sector, 2 unit, 4 direction), u8 0, u16 0; u32 target unit (0 none);
//   f32 target place[3], f32 heading[3]
// One with status `retired` (exploding on the host: its hit is dealt) is not built: its id is only known as gone, so a
// later message naming it changes nothing and asks for nothing.
constexpr size_t kMissileBytes = 148;
struct Missile
{
    uint32_t id = 0, carrier = 0, launcher = 0;
    uint16_t proto = 0;
    uint8_t owner = 0, status = 0;
    float pos[3] = {0, 0, 0}, dir[3] = {0, 0, 1}, speed = 0;
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    int32_t energy = 0, life = 0, drive = 0, delay = 0, flags = 0;
    float startHeight = 0;
    int32_t type = 0;
    float drag = 0, dragStatic = 0;
    uint8_t tgtType = 0;
    uint32_t tgtUnit = 0;
    float tgtPos[3] = {0, 0, 0}, tgtDir[3] = {0, 0, 0};
};
inline void EncodeMissile(const Missile &m, uint8_t *b)
{
    memset(b, 0, kMissileBytes);
    PutU32(b, m.id);
    PutU32(b + 4, m.carrier);
    PutU32(b + 8, m.launcher);
    PutU16(b + 12, m.proto);
    b[14] = m.owner;
    b[15] = m.status;
    for ( int i = 0; i < 3; i++ )
    {
        PutF32(b + 16 + 4 * i, m.pos[i]);
        PutF32(b + 28 + 4 * i, m.dir[i]);
        PutF32(b + 124 + 4 * i, m.tgtPos[i]);
        PutF32(b + 136 + 4 * i, m.tgtDir[i]);
    }
    PutF32(b + 40, m.speed);
    for ( int i = 0; i < 9; i++ )
        PutF32(b + 44 + 4 * i, m.rot[i]);
    const int32_t v[5] = {m.energy, m.life, m.drive, m.delay, m.flags};
    for ( int i = 0; i < 5; i++ )
        PutU32(b + 80 + 4 * i, (uint32_t)v[i]);
    PutF32(b + 100, m.startHeight);
    PutU32(b + 104, (uint32_t)m.type);
    PutF32(b + 108, m.drag);
    PutF32(b + 112, m.dragStatic);
    b[116] = m.tgtType;
    PutU32(b + 120, m.tgtUnit);
}
inline bool DecodeMissile(const uint8_t *b, size_t n, Missile *m)
{
    if ( n != kMissileBytes || b[117] || b[118] || b[119] )
        return false;
    m->id = GetU32(b);
    m->carrier = GetU32(b + 4);
    m->launcher = GetU32(b + 8);
    m->proto = GetU16(b + 12);
    m->owner = b[14];
    m->status = b[15];
    bool fin = true;
    for ( int i = 0; i < 3; i++ )
    {
        m->pos[i] = GetF32(b + 16 + 4 * i);
        m->dir[i] = GetF32(b + 28 + 4 * i);
        m->tgtPos[i] = GetF32(b + 124 + 4 * i);
        m->tgtDir[i] = GetF32(b + 136 + 4 * i);
        fin = fin && Finite(m->pos[i]) && Finite(m->dir[i]) && Finite(m->tgtPos[i]) && Finite(m->tgtDir[i]);
    }
    m->speed = GetF32(b + 40);
    for ( int i = 0; i < 9; i++ )
    {
        m->rot[i] = GetF32(b + 44 + 4 * i);
        fin = fin && Finite(m->rot[i]);
    }
    int32_t v[5];
    for ( int i = 0; i < 5; i++ )
        v[i] = (int32_t)GetU32(b + 80 + 4 * i);
    m->energy = v[0]; m->life = v[1]; m->drive = v[2]; m->delay = v[3]; m->flags = v[4];
    m->startHeight = GetF32(b + 100);
    m->type = (int32_t)GetU32(b + 104);
    m->drag = GetF32(b + 108);
    m->dragStatic = GetF32(b + 112);
    m->tgtType = b[116];
    m->tgtUnit = GetU32(b + 120);
    const bool unitTarget = m->tgtType == 2;
    return fin && Finite(m->speed) && Finite(m->startHeight) && Finite(m->drag) && Finite(m->dragStatic) && m->id && m->carrier &&
           m->owner <= 7 && (m->tgtType <= 2 || m->tgtType == 4) && (unitTarget || !m->tgtUnit) && m->life >= -60000 &&
           m->life <= 3600000 && m->drive >= -60000 && m->drive <= 3600000 && m->delay >= -60000 && m->delay <= 3600000 &&
           m->type >= 0 && m->type <= 16;
}

// ---- SUPER (44 bytes): u16 index, u8 state (0..3), u8 0, u32 activating owner (0..7), i32 countdown, i32 last ten
//      seconds shown, i32 last second shown, i32 age since active (-1), i32 age since triggered (-1), i32 blast radius, i32
//      last blast radius, i32 timer value ----
constexpr size_t kSuperBytes = 44;
struct Super
{
    uint16_t index = 0;
    uint8_t state = 0;
    uint32_t owner = 0;
    int32_t countDown = 0, lastTen = 0, lastSec = 0, activeAge = -1, triggerAge = -1, radius = 0, lastRadius = 0, timer = 0;
};
inline void EncodeSuper(const Super &s, uint8_t *b)
{
    PutU16(b, s.index);
    b[2] = s.state;
    b[3] = 0;
    PutU32(b + 4, s.owner);
    const int32_t v[9] = {s.countDown, s.lastTen, s.lastSec, s.activeAge, s.triggerAge, s.radius, s.lastRadius, s.timer, 0};
    for ( int i = 0; i < 8; i++ )
        PutU32(b + 8 + 4 * i, (uint32_t)v[i]);
    PutU32(b + 40, 0);
}
inline bool DecodeSuper(const uint8_t *b, size_t n, Super *s)
{
    if ( n != kSuperBytes || b[3] || GetU32(b + 40) )
        return false;
    s->index = GetU16(b);
    s->state = b[2];
    s->owner = GetU32(b + 4);
    int32_t v[8];
    for ( int i = 0; i < 8; i++ )
        v[i] = (int32_t)GetU32(b + 8 + 4 * i);
    s->countDown = v[0]; s->lastTen = v[1]; s->lastSec = v[2]; s->activeAge = v[3]; s->triggerAge = v[4];
    s->radius = v[5]; s->lastRadius = v[6]; s->timer = v[7];
    return s->state <= 3 && s->owner <= 7 && s->activeAge >= -1 && s->triggerAge >= -1 && s->activeAge <= 36000000 &&
           s->triggerAge <= 36000000 && s->radius >= 0 && s->lastRadius >= 0 && s->countDown >= -3600000 && s->countDown <= 36000000;
}

// ---- WATERMARK: u32 regroup revision, u16 count (0..8192), u16 0, count x {u16 sector, u16 build number} (sectors
//      ascending, unique) ----
struct Watermark
{
    uint32_t reorderRev = 0;
    std::vector<std::pair<uint16_t, uint16_t>> seqs;
};
inline bool DecodeWatermark(const uint8_t *b, size_t n, Watermark *w)
{
    w->seqs.clear();
    if ( n < 8 || b[6] || b[7] )
        return false;
    w->reorderRev = GetU32(b);
    const uint16_t count = GetU16(b + 4);
    if ( count > 8192 || n != 8 + 4 * (size_t)count )
        return false;
    for ( uint16_t i = 0; i < count; i++ )
    {
        const uint16_t c = GetU16(b + 8 + 4 * i), q = GetU16(b + 10 + 4 * i);
        if ( !w->seqs.empty() && c <= w->seqs.back().first )
            return false;
        w->seqs.push_back(std::make_pair(c, q));
    }
    return true;
}

// ---- the writer and the reader ----
struct Writer
{
    std::vector<uint8_t> bytes;
    uint32_t records = 0;
    bool overflow = false;
    void Add(uint8_t type, const void *payload, size_t n)
    {
        if ( n > 0xFFFFFFFFu || bytes.size() + kRecordHead + n > kMaxBaseline || records + 1 > kMaxRecords )
        {
            overflow = true;
            return;
        }
        uint8_t h[kRecordHead];
        h[0] = type;
        h[1] = 1;
        h[2] = h[3] = 0;
        PutU32(h + 4, (uint32_t)n);
        bytes.insert(bytes.end(), h, h + kRecordHead);
        if ( n )
            bytes.insert(bytes.end(), (const uint8_t *)payload, (const uint8_t *)payload + n);
        records++;
    }
};

struct Record
{
    uint8_t type = 0;
    const uint8_t *p = nullptr;
    size_t n = 0;
};

// the size rule of each type (min, max payload bytes)
inline bool RecordSizeOk(uint8_t type, size_t n)
{
    switch ( type )
    {
    case REC_HEADER: return n == kHeaderBytes;
    case REC_MESSAGE: return n >= 16 && n <= kMaxMessageBytes;
    case REC_STATIONS: return n >= 8 && n <= 4 + 4 * kMaxStations;
    case REC_CONSTRUCT: return n == kConstructBytes;
    case REC_CELL: return n == kCellBytes;
    case REC_POWER: return n == kPowerBytes;
    case REC_TECH: return n == kTechBytes;
    case REC_ACTOR: return n >= kActorHead && n <= kActorHead + 12 * kMaxWaypoints;
    case REC_LOOSE: return n == kLooseBytes;
    case REC_BEAM: return n == kBeamBytes;
    case REC_SUPER: return n == kSuperBytes;
    case REC_MISSILE: return n == kMissileBytes;
    case REC_WATERMARK: return n >= 8 && n <= 8 + 4 * 8192;
    case REC_OCCUPANCY: return n >= 8 && n <= 40;
    case REC_EXTENSION: return n >= 4 && n <= kMaxExtensionBytes;
    case REC_END: return n == 0;
    default: return false;
    }
}

enum ParseResult
{
    PARSE_OK = 0,
    PARSE_SHORT,          // a record head or payload past the end
    PARSE_TYPE,           // an unknown type or version, or a reserved byte set
    PARSE_SIZE,           // a payload length outside its type's rule
    PARSE_ORDER,          // HEADER not first, END not last, either twice, a STATIONS / OCCUPANCY / WATERMARK missing or twice
    PARSE_COUNT,          // more records than allowed, or not the count the header states
    PARSE_HEADER,         // the header does not decode
    PARSE_TRAILING        // bytes after END
};
inline const char *ParseWhy(int r)
{
    static const char *n[] = {"ok", "short", "unknown type or version", "length out of range", "records out of order",
                              "record count", "header", "bytes after the end"};
    return r >= 0 && r <= PARSE_TRAILING ? n[r] : "?";
}

// Splits a whole baseline into records and checks the frame of each (not what is inside: that is the engine's, against
// its own mission). Nothing is kept on failure.
inline int Parse(const uint8_t *b, size_t n, Header *h, std::vector<Record> *out)
{
    out->clear();
    size_t at = 0;
    bool head = false, end = false, stations = false, occupancy = false, watermark = false;
    while ( at < n )
    {
        if ( end )
            return out->clear(), PARSE_TRAILING;
        if ( n - at < kRecordHead )
            return out->clear(), PARSE_SHORT;
        Record r;
        r.type = b[at];
        if ( r.type == 0 || r.type >= REC_COUNT || b[at + 1] != 1 || b[at + 2] || b[at + 3] )
            return out->clear(), PARSE_TYPE;
        r.n = GetU32(b + at + 4);
        if ( !RecordSizeOk(r.type, r.n) )
            return out->clear(), PARSE_SIZE;
        if ( n - at - kRecordHead < r.n )
            return out->clear(), PARSE_SHORT;
        r.p = b + at + kRecordHead;
        if ( (r.type == REC_HEADER) != out->empty() )
            return out->clear(), PARSE_ORDER;
        if ( r.type == REC_HEADER )
        {
            if ( head )
                return out->clear(), PARSE_ORDER;
            head = true;
            if ( !DecodeHeader(r.p, r.n, h) )
                return out->clear(), PARSE_HEADER;
        }
        if ( r.type == REC_STATIONS )
        {
            if ( stations )
                return out->clear(), PARSE_ORDER;
            stations = true;
        }
        if ( r.type == REC_OCCUPANCY )
        {
            if ( occupancy )
                return out->clear(), PARSE_ORDER;
            occupancy = true;
        }
        if ( r.type == REC_WATERMARK )
        {
            if ( watermark )
                return out->clear(), PARSE_ORDER;
            watermark = true;
        }
        if ( r.type == REC_END )
            end = true;
        if ( out->size() >= kMaxRecords )
            return out->clear(), PARSE_COUNT;
        out->push_back(r);
        at += kRecordHead + r.n;
    }
    if ( !head || !end || !stations || !occupancy || !watermark )
        return out->clear(), PARSE_ORDER;   // the required singletons (sectors, trees and actors: the engine counts them)
    if ( h->records != out->size() )
        return out->clear(), PARSE_COUNT;
    return PARSE_OK;
}

// ---- admission while a mission runs ----
// The host's switch ("Friends may join a running mission"), the seats and the mission's state decide what a friend
// who connects gets: the lobby (no mission), a late join, or a refusal with its reason.
enum AdmitVerdict { ADMIT_LOBBY = 0, ADMIT_LATE = 1, REFUSE_CLOSED = 2, REFUSE_FULL = 3, REFUSE_ENDING = 4 };
inline AdmitVerdict AdmitDecide(bool missionRunning, bool missionEnding, bool allowLate, int seatsTaken)
{
    if ( seatsTaken >= 4 )
        return REFUSE_FULL;
    if ( !missionRunning )
        return ADMIT_LOBBY;
    if ( !allowLate )
        return REFUSE_CLOSED;
    if ( missionEnding )
        return REFUSE_ENDING;
    return ADMIT_LATE;
}
// what the host's transport should say to a new connection now (src/windp.h LOCK_*): 0 open, 1 started, 2 full
inline int LockFor(bool missionRunning, bool allowLate, int seatsTaken)
{
    if ( seatsTaken >= 4 )
        return 2;
    if ( !missionRunning )
        return 0;
    return allowLate ? 0 : 1;
}

// ---- a player who comes back in the same mission ----
// The host remembers, for the mission, the players that left it (only once their binding is gone: a departure records
// them): their name, the participant number of their debriefing row and the seat they had. A newcomer with exactly that
// name reserves the record for its own binding; the record is consumed only when that join commits (one debriefing row)
// and handed back on any failure (a later attempt can still take it). It gives the same participant and, if free, the
// same seat (its colour). Nothing else: a new binding, a new generation, no lease, no orders, no rights. The name is the
// only thing compared; it carries no authority, so a namesake gets the same row and nothing more.
// The name a player had before the network library told it apart from a namesake still connected ("NAME.1234": a
// reconnect that arrived before its old connection was gone); a name without that ending is returned as it is
inline std::string TransportBase(const std::string &name)
{
    const size_t n = name.size();
    if ( n < 6 || name[n - 5] != '.' )
        return name;
    for ( size_t i = n - 4; i < n; i++ )
        if ( name[i] < '0' || name[i] > '9' )
            return name;
    return name.substr(0, n - 5);
}

template <typename B> struct ReturnsT
{
    struct Departed
    {
        std::string name;
        uint32_t participant = 0;
        int seat = -1;
        bool reserved = false;
        B by;                      // the binding that holds the reservation
    };
    static constexpr size_t kMax = 16;
    std::vector<Departed> list;
    void Note(const std::string &name, uint32_t participant, int seat)
    {
        if ( name.empty() || !participant )
            return;
        for ( Departed &d : list )
            if ( d.name == name )
            {
                d.participant = participant;
                d.seat = seat;
                d.reserved = false;
                d.by = B();
                return;
            }
        if ( list.size() >= kMax )
            list.erase(list.begin());
        Departed d;
        d.name = name;
        d.participant = participant;
        d.seat = seat;
        list.push_back(d);
    }
    // a newcomer of that name reserves the record (false: none, or another binding holds it)
    bool Reserve(const std::string &name, const B &by, uint32_t *participant, int *seat)
    {
        for ( Departed &d : list )
            if ( d.name == name && !d.reserved )
            {
                d.reserved = true;
                d.by = by;
                *participant = d.participant;
                *seat = d.seat;
                return true;
            }
        return false;
    }
    // the join of `by` committed: its record is used up (true: it had one)
    bool Consume(const B &by)
    {
        for ( size_t i = 0; i < list.size(); i++ )
            if ( list[i].reserved && list[i].by == by )
            {
                list.erase(list.begin() + (long)i);
                return true;
            }
        return false;
    }
    // the join of `by` failed: its record is free again
    void Release(const B &by)
    {
        for ( Departed &d : list )
            if ( d.reserved && d.by == by )
            {
                d.reserved = false;
                d.by = B();
            }
    }
    bool Has(const std::string &name) const
    {
        for ( const Departed &d : list )
            if ( d.name == name )
                return true;
        return false;
    }
    void Clear() { list.clear(); }
};

// ---- the host-wide budget for snapshot holds ----
// Joins are served one at a time. A join may start its hold only when (wall clock, ms):
//   - the holds of the last kWindowMs plus a full hold limit stay within kBudgetMs (so a slow join can never push the
//     window past it: at most 30 s held in any five minutes),
//   - at least kPlayBetweenMs of play passed since the last hold ended (mission time that advanced, counted by the host
//     with Played: a pause, a load or the lobby between missions adds none),
//   - its player (by name) has no failed join within the last kRetryCooldownMs.
// A join outside the budget waits in the queue (its player is told it waits, with the seconds expected), never refused.
// The budget lasts the host's whole session: a restart or a return to the lobby keeps the holds of the window.
constexpr uint32_t kWindowMs = 300000;
constexpr uint32_t kBudgetMs = 30000;
constexpr uint32_t kPlayBetweenMs = 20000;
constexpr uint32_t kRetryCooldownMs = 30000;
constexpr uint32_t kQueueLimitMs = 300000;   // a loaded joiner waits at most this long for its turn, then it is told why
// a late joiner waits for its BEGIN at most this long after it loaded (its turn in the queue, then a full hold, then a
// margin); the host itself tells it why when its turn does not come
constexpr uint32_t LateBeginWaitMs() { return kQueueLimitMs + kHoldLimitMs + 30000; }
struct HoldBudget
{
    struct Span { uint32_t start = 0, end = 0; };
    std::vector<Span> spans;      // ended holds in the window
    bool holding = false;
    uint32_t holdStart = 0, lastEnd = 0;
    bool anyEnded = false;
    uint32_t played = 0;          // play since the last hold ended (ms, up to kPlayBetweenMs)
    void Begin(uint32_t now) { holding = true; holdStart = now; }
    void Played(uint32_t ms)
    {
        if ( !holding && anyEnded )
            played = ms >= kPlayBetweenMs - played ? kPlayBetweenMs : played + ms;
    }
    void End(uint32_t now)
    {
        if ( !holding )
            return;
        holding = false;
        Span s;
        s.start = holdStart;
        s.end = now;
        spans.push_back(s);
        lastEnd = now;
        anyEnded = true;
        played = 0;
    }
    uint32_t UsedIn(uint32_t now) const
    {
        uint32_t used = 0;
        for ( const Span &s : spans )
        {
            if ( (uint32_t)(now - s.end) >= kWindowMs )
                continue;
            const uint32_t from = (uint32_t)(now - s.start) > kWindowMs ? now - kWindowMs : s.start;
            used += s.end - from;
        }
        return used;
    }
    void Trim(uint32_t now)
    {
        for ( size_t i = 0; i < spans.size(); )
            if ( (uint32_t)(now - spans[i].end) >= kWindowMs )
                spans.erase(spans.begin() + (long)i);
            else
                i++;
    }
    // 0 = a hold of up to `limit` may start now; else the milliseconds to wait (at least 1)
    uint32_t WaitFor(uint32_t now, uint32_t limit) const
    {
        if ( holding )
            return limit;
        uint32_t wait = 0;
        if ( anyEnded && played < kPlayBetweenMs )
            wait = kPlayBetweenMs - played;
        // the window: wait until enough old hold time has aged out
        for ( uint32_t t = 0; t <= kWindowMs; t += 1000 )
            if ( UsedIn(now + t) + limit <= kBudgetMs )
            {
                if ( t > wait )
                    wait = t;
                return wait ? wait : 0;
            }
        return kWindowMs;
    }
};

// ---- a super item's transition, as the host made it (control kind 13, host -> active guests, 16 bytes) ----
//   u16 index, u8 new state (0 inactive, 1 active, 2 stopped, 3 triggered), u8 activating owner (0..7), i32 countdown,
//   u32 the host's mission time of the transition, u32 serial (per item, rising)
// In a shared mission a guest makes no transition of its own (its countdown, voice and blast picture run as before):
// each is taken from this message, with its model swap, in the order the host sent it; an older serial changes nothing.
constexpr uint8_t kSuperStateKind = 13;
constexpr size_t kSuperStateBytes = 16;
struct SuperState
{
    uint16_t index = 0;
    uint8_t state = 0, owner = 0;
    int32_t countDown = 0;
    uint32_t hostTime = 0, serial = 0;
};
inline void EncodeSuperState(const SuperState &m, uint8_t *b)
{
    PutU16(b, m.index);
    b[2] = m.state;
    b[3] = m.owner;
    PutU32(b + 4, (uint32_t)m.countDown);
    PutU32(b + 8, m.hostTime);
    PutU32(b + 12, m.serial);
}
inline bool DecodeSuperState(const uint8_t *b, size_t n, SuperState *m)
{
    if ( n != kSuperStateBytes )
        return false;
    m->index = GetU16(b);
    m->state = b[2];
    m->owner = b[3];
    m->countDown = (int32_t)GetU32(b + 4);
    m->hostTime = GetU32(b + 8);
    m->serial = GetU32(b + 12);
    return m->state <= 3 && m->owner <= 7 && m->serial != 0 && m->countDown >= -3600000 && m->countDown <= 3600000;
}

// ---- the queue of joiners waiting for their baseline (one served at a time, in the order they reported loaded) ----
template <typename B> struct Queue
{
    std::vector<B> items;
    bool Add(const B &b)
    {
        for ( const B &o : items )
            if ( o == b )
                return false;
        items.push_back(b);
        return true;
    }
    void Remove(const B &b)
    {
        for ( size_t i = 0; i < items.size(); )
            if ( items[i] == b )
                items.erase(items.begin() + (long)i);
            else
                i++;
    }
    bool Empty() const { return items.empty(); }
    const B &Front() const { return items.front(); }
    void Clear() { items.clear(); }
};

// ---- what a provisional joiner may send (by message id - UAMSG_BASE) ----
// until its baseline is in: its data checksum (37), its loaded receipt (15), chat (18), leaving (35), a ping answer (39)
// and the control channel (53: its kinds' own phases). No order, no lease, no state summary: it counts for nothing yet.
inline bool ProvisionalMayOriginate(uint32_t offset)
{
    return offset == 15 || offset == 18 || offset == 35 || offset == 37 || offset == 39 || offset == 53;
}

} // namespace JoinRun

#endif
