#ifndef UA_COOP_MANIFEST_H
#define UA_COOP_MANIFEST_H

// 2026-12-06: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the three
// Metropolis Dawn campaigns in one chain (Resistance, finale level 15, then Ghorkov, finale 79, then Taerkasten, finale
// 78), each with its own folder of settings and saves and its own station owner, and the host's campaign followed by
// every guest without a new connection. What is done differently, and why:
//   - the campaign is one of three known ids, never a folder name taken from the network; each machine maps the id to
//     its own installed folders and checks that they are there before anything changes;
//   - a guest never writes anything: no profile, no folder, no default-profile pointer, no "furthest campaign" marker
//     (theirs created a guest profile in the host's campaign and wrote its default pointer);
//   - a campaign is open to the host when the previous campaign's finale is won in the host's own profile of that
//     campaign; nothing is inferred from a folder being there, and nothing is wiped (theirs could wipe a commander's
//     later campaigns at a new game);
//   - the host's campaign state reaches the guests as a typed manifest (below), checked whole before it is used.
//
// The CO-OP CAMPAIGN MANIFEST (src/coop_page.h): what the host's campaign is at this moment, sent to every guest of a
// shared session so that every guest starts each mission with the host's state. No engine types:
// tests/coop_manifest_test.cpp. The engine side is src/coop_manifest_engine.cpp.
//
// Bytes (little-endian, no padding). A HEADER of kHeadBytes, then the sections in this order, each a count from the
// header times a fixed record:
//   HEADER   0 u32 magic 'UAMF'  4 u8 version (6)  5 u8 campaign (0..2)  6 u8 unlocked (bit per campaign)
//            7 u8 difficulty (0 Easy, 1 Normal, 2 Hard; src/coop_difficulty.h)
//            8 u32 manifest id (nonzero)  12 u32 content identity (the campaign's data, nonzero)
//           16 i32 station's top energy  20 i32 station's reload  24 i32 beam capacity  28 u8 contact flags [8] (0/1)
//           36 u16 levels  38 u16 vehicles  40 u16 weapons  42 u16 buildings  44 u16 buddies
//           46 u8 session flags (bit 0: the enemy forces grow with the number of players; others 0)
//           47 u8 the Host Station's movement (0 Teleports, 1 Flies; src/station_flight.h)
//           48 u32 rules (the campaign's rules as this computer's game runs them: world.ini's game values and the start
//                     script with everything it includes; nonzero)
//           52 u32 the saved game the host is about to resume (src/coop_save.h Offer: its id; 0 none)  56 u32 its date
//                     (seconds since 1970)  60 u16 its mission (1..255; 0 none) (all three 0, or a whole offer)
//           62 u8 the Host Station's turning (0 Off, 1 On; src/station_turn.h)  63 u8 0
//   LEVEL    1 byte   status of level i (0 none, 1 locked, 2 open, 3 won, 4 network-only), i = 0..levels-1
//   VEHICLE  32 bytes u16 id, u8 enable mask (owners 1..7), u8 flags (bit 0 hidden), i32 shield, i32 energy,
//                     i16 weapons count, i8 weapon, i8 radar, u32 fire x, y, z (float bits), i8 radar to unhide, u8[3] 0
//   WEAPON   16 bytes u16 id, u8 enable mask, u8 0, i32 shot time, i32 shot time (driven), i32 energy
//   BUILDING  4 bytes u16 id, u8 enable mask, u8 0
//   BUDDY    12 bytes i32 command id, i16 vehicle id, u16 0, i32 energy
// Ids of each table strictly increasing (no repeat), inside the table; every count within its limit; the total
// exactly the size the counts give. Nothing else may follow. A manifest that fails any check is refused whole.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "coop_difficulty.h"
#include "coop_save.h"
#include "station_flight.h"
#include "station_turn.h"

namespace CoopManifest
{

// ---- the campaigns ----------------------------------------------------------------------------------------------
enum Campaign : uint8_t { CAMP_RESISTANCE = 0, CAMP_GHORKOV = 1, CAMP_TAERKASTEN = 2, CAMP_COUNT = 3, CAMP_UNKNOWN = 0xff };

struct CampaignInfo
{
    const char *env;     // the folder of its settings (assign.txt, world.ini, levels.def)
    const char *save;    // its save folder (as its assign.txt names it)
    int owner;           // the player's station owner
    int finale;          // the level whose win opens the next campaign (0: the last one)
};

inline const CampaignInfo &Info(int c)
{
    static const CampaignInfo t[CAMP_COUNT] = {
        {"env", "save", 1, 15},          // Resistance: Parasite City
        {"Ghor_env", "Ghorsave", 6, 79}, // Ghorkov: Parasite Dome
        {"Taer_env", "Taersave", 4, 0},  // Taerkasten: The Fight for Liberation (78) ends the chain
    };
    return t[(c >= 0 && c < CAMP_COUNT) ? c : 0];
}

// The lobby can ask every frame. Cache even a missing campaign (id 0), and
// re-read on folder changes, world reload, or after five seconds.
struct ContentCache
{
    bool valid = false;
    uint32_t at = 0;
    uint32_t id = 0;
    std::string folder;

    template<class Read>
    uint32_t Get(uint32_t now, const std::string &path, Read read)
    {
        if ( !valid || folder != path || now - at >= 5000u )
        {
            id = read();
            folder = path;
            at = now;
            valid = true;
        }
        return id;
    }
};

inline bool ValidCampaign(int c) { return c >= 0 && c < CAMP_COUNT; }

inline bool IEq(const std::string &a, const std::string &b)
{
    if ( a.size() != b.size() )
        return false;
    for ( size_t i = 0; i < a.size(); i++ )
    {
        char x = a[i], y = b[i];
        if ( x >= 'A' && x <= 'Z' ) x = (char)(x - 'A' + 'a');
        if ( y >= 'A' && y <= 'Z' ) y = (char)(y - 'A' + 'a');
        if ( x != y )
            return false;
    }
    return true;
}

// the campaign a settings folder belongs to ("env" / "Ghor_env" / "Taer_env", any case); CAMP_UNKNOWN for any other
// (a modification's own folder: no chain, no switch)
inline int CampaignOfEnv(const std::string &env)
{
    for ( int c = 0; c < CAMP_COUNT; c++ )
        if ( IEq(env, Info(c).env) )
            return c;
    return CAMP_UNKNOWN;
}

// The campaign after `c` when `level` of it is won, or -1 (not its finale, or the last campaign)
inline int NextAfterWin(int c, int level)
{
    if ( !ValidCampaign(c) || c + 1 >= CAMP_COUNT || Info(c).finale == 0 || level != Info(c).finale )
        return -1;
    return c + 1;
}

// The campaigns open to the host (bit per campaign): the Resistance always, a later one when it is installed here and
// the finale of the one before is won in the host's own profile of that campaign (finaleWon[c]: level Info(c).finale
// has status 3 there). An installed campaign whose way is not won stays closed (no folder is taken as proof).
inline uint8_t Unlocked(const bool installed[CAMP_COUNT], const bool finaleWon[CAMP_COUNT])
{
    uint8_t m = installed[CAMP_RESISTANCE] ? 1 : 0;
    for ( int c = 1; c < CAMP_COUNT; c++ )
        if ( installed[c] && installed[c - 1] && (m & (1 << (c - 1))) && finaleWon[c - 1] )
            m |= (uint8_t)(1 << c);
    return m;
}

// The host's map key: the next open campaign after `cur` (wrapping), or `cur` when no other is open
inline int CycleCampaign(int cur, uint8_t unlocked)
{
    for ( int i = 1; i <= CAMP_COUNT; i++ )
    {
        const int c = (cur + i) % CAMP_COUNT;
        if ( unlocked & (1 << c) )
            return c;
    }
    return cur;
}

// A settings file as its content counts, as the engine's parsers read it: every line without its comment (after ';',
// but the engine's own ";#!" keys stay), spaces collapsed and none around '=', lower case, empty lines left out
// (editions of the game differ in comments and spacing only)
inline std::string Normalized(const std::string &bytes)
{
    std::string out, line;
    for ( size_t i = 0; i <= bytes.size(); i++ )
    {
        const char ch = i < bytes.size() ? bytes[i] : '\n';
        if ( ch != '\n' && ch != '\r' )
        {
            line += ch;
            continue;
        }
        size_t from = 0;
        while ( true )
        {
            const size_t semi = line.find(';', from);
            if ( semi == std::string::npos )
                break;
            if ( line.compare(semi, 3, ";#!") == 0 )
            {
                from = semi + 3;
                continue;
            }
            line.resize(semi);
            break;
        }
        std::string norm;
        bool space = false;
        for ( char c : line )
        {
            if ( c == ' ' || c == '\t' )
            {
                space = !norm.empty();
                continue;
            }
            if ( c == '=' )
                space = false;
            else if ( space && !norm.empty() && norm.back() != '=' )
                norm += ' ';
            space = false;
            norm += (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        }
        if ( !norm.empty() )
            out += norm + "\n";
        line.clear();
    }
    return out;
}

// the "<key> = <folder>" of an assign.txt (`def` when it names none): a plain folder name of the game's own, never a
// path out of it
inline std::string AssignOf(const std::string &assign, const char *key, const char *def)
{
    const std::string n = Normalized(assign), k = std::string(key) + "=";
    size_t at = 0;
    while ( at < n.size() )
    {
        const size_t end = n.find('\n', at);
        const std::string l = n.substr(at, end - at);
        at = end + 1;
        if ( l.compare(0, k.size(), k) == 0 )
        {
            std::string v = l.substr(k.size());
            v = v.substr(0, v.find(' '));
            if ( !v.empty() && v.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos )
                return v;
        }
    }
    return def;
}

// The assigns a start with this assign.txt ends up with (the engine's built-in ones, then the file's own), as one text:
// an install without the file and one whose file names the built-in folders are the same
inline std::string EffectiveAssigns(const std::string &assign)
{
    static const char *keys[][2] = {{"data", "data"}, {"save", "save"}, {"help", "help"}, {"mov", "data:mov"}, {"levels", "levels"},
                                    {"mbpix", "levels:mbpix"}, {"locale", "locale"}, {"scripts", "data:scripts"}, {"script", ""}};
    const std::string n = Normalized(assign);
    std::string out;
    for ( const auto &k : keys )
    {
        std::string v = k[1];
        const std::string key = std::string(k[0]) + "=";
        size_t at = 0;
        while ( at < n.size() )
        {
            const size_t end = n.find('\n', at);
            const std::string l = n.substr(at, end - at);
            at = end + 1;
            if ( l.compare(0, key.size(), key) == 0 )
                v = l.substr(key.size(), l.find(' ', key.size()) - key.size());
        }
        out += std::string(k[0]) + "=" + v + "\n";
    }
    return out;
}

// the start script a startup.def names (its first line without a comment; none: the game's default)
inline std::string StartScript(const std::string &def)
{
    std::string l = def.substr(0, def.find_first_of("\r\n;"));
    l.erase(0, std::min(l.size(), l.find_first_not_of(" \t")));
    l = l.substr(0, l.find_last_not_of(" \t") + 1);
    return l.empty() ? std::string("data:scripts/startup.scr") : l;
}

// that start script as a file of the campaign's data folder ("" when it names another place)
inline std::string ScriptFile(const std::string &path, const std::string &data)
{
    std::string low = path;
    for ( char &ch : low )
        ch = (ch >= 'A' && ch <= 'Z') ? (char)(ch - 'A' + 'a') : ch;
    if ( low.compare(0, 5, "data:") == 0 )
        return data + "/" + path.substr(5);
    if ( low.compare(0, 7, "script:") == 0 )
        return data + "/scripts/" + path.substr(7);
    if ( low.compare(0, 8, "scripts:") == 0 )
        return data + "/scripts/" + path.substr(8);
    return std::string();
}

// The campaigns open to the host for the rest of the session: what was open stays open, the one it plays is open, and
// the one this game started with stays open whatever was won (it was offered from the start)
inline uint8_t SessionOpen(uint8_t before, uint8_t earned, int current, int start, bool startInstalled)
{
    uint8_t m = (uint8_t)(before | earned);
    if ( ValidCampaign(current) )
        m |= (uint8_t)(1 << current);
    if ( ValidCampaign(start) && startInstalled )
        m |= (uint8_t)(1 << start);
    return m;
}

// After a host's won co-op mission: the next campaign opens only when the win is on disk and was no practice replay
// of a mission won before (its campaign progress stays as it was), and the next campaign is installed
inline int ChainAfterWin(int campaign, int level, bool practice, bool saved, const bool installed[CAMP_COUNT])
{
    const int next = NextAfterWin(campaign, level);
    return (next >= 0 && !practice && saved && installed[next]) ? next : -1;
}

// ---- limits -----------------------------------------------------------------------------------------------------
constexpr uint32_t kMagic = 0x464D4155;   // "UAMF"
constexpr uint8_t kVersion = 6;   // 3: the session's difficulty and flags in bytes 7 and 46; 4: the station's movement in 47;
                                  // 5: the saved game offered for a resume in 52..61; 6: the station's turning in 62
constexpr size_t kHeadBytes = 64;
constexpr size_t kVehicleBytes = 32, kWeaponBytes = 16, kBuildingBytes = 4, kBuddyBytes = 12;
constexpr int kMaxLevels = 256, kMaxVehicles = 256, kMaxWeapons = 128, kMaxBuildings = 128, kMaxBuddies = 512;
constexpr int32_t kMaxValue = 100000000;  // energies, shields, reloads, times: 0..this
constexpr float kMaxFire = 100000.0f;     // a gun's position on its vehicle: |x|,|y|,|z| below this
constexpr size_t kMaxBytes = kHeadBytes + kMaxLevels + kMaxVehicles * kVehicleBytes + kMaxWeapons * kWeaponBytes +
                             kMaxBuildings * kBuildingBytes + kMaxBuddies * kBuddyBytes;

struct Vehicle
{
    uint16_t id = 0;
    uint8_t mask = 0;
    bool hidden = false;
    int32_t shield = 0, energy = 0;
    int16_t numWeapons = 0;
    int8_t weapon = 0, radar = 0, unhideRadar = 0;
    float fx = 0, fy = 0, fz = 0;
    bool operator==(const Vehicle &o) const
    {
        return id == o.id && mask == o.mask && hidden == o.hidden && shield == o.shield && energy == o.energy &&
               numWeapons == o.numWeapons && weapon == o.weapon && radar == o.radar && unhideRadar == o.unhideRadar &&
               memcmp(&fx, &o.fx, sizeof(float)) == 0 && memcmp(&fy, &o.fy, sizeof(float)) == 0 && memcmp(&fz, &o.fz, sizeof(float)) == 0;
    }
};
struct Weapon
{
    uint16_t id = 0;
    uint8_t mask = 0;
    int32_t shotTime = 0, shotTimeUser = 0, energy = 0;
    bool operator==(const Weapon &o) const
    {
        return id == o.id && mask == o.mask && shotTime == o.shotTime && shotTimeUser == o.shotTimeUser && energy == o.energy;
    }
};
struct Building
{
    uint16_t id = 0;
    uint8_t mask = 0;
    bool operator==(const Building &o) const { return id == o.id && mask == o.mask; }
};
struct Buddy
{
    int32_t commandId = 0;
    int16_t type = 0;
    int32_t energy = 0;
    bool operator==(const Buddy &o) const { return commandId == o.commandId && type == o.type && energy == o.energy; }
};

struct Manifest
{
    uint8_t campaign = 0;
    uint8_t unlocked = 1;
    uint32_t id = 0;
    uint32_t content = 0;
    uint32_t rules = 0;
    int32_t maxRoboEnergy = 0, maxReloadConst = 0, beamEnergy = 0;
    uint8_t contact[8] = {0};
    CoopDifficulty::Options options;  // the session's difficulty and player scaling (fixed for a mission once it starts)
    uint8_t station = StationFlight::TELEPORTS;   // the Host Station's movement (fixed for a mission once it starts)
    uint8_t turning = StationTurn::OFF;           // the Host Station's turning (the same)
    CoopSave::Offer resume;           // the host's saved game the next start resumes (none: a fresh start)
    std::vector<uint8_t> levels;      // status per level id
    std::vector<Vehicle> vehicles;
    std::vector<Weapon> weapons;
    std::vector<Building> buildings;
    std::vector<Buddy> buddies;

    bool operator==(const Manifest &o) const
    {
        return campaign == o.campaign && unlocked == o.unlocked && id == o.id && content == o.content && rules == o.rules &&
               maxRoboEnergy == o.maxRoboEnergy && maxReloadConst == o.maxReloadConst && beamEnergy == o.beamEnergy &&
               memcmp(contact, o.contact, sizeof(contact)) == 0 && options == o.options && station == o.station && turning == o.turning &&
               resume == o.resume &&
               levels == o.levels && vehicles == o.vehicles &&
               weapons == o.weapons && buildings == o.buildings && buddies == o.buddies;
    }
};

// ---- little-endian ----------------------------------------------------------------------------------------------
inline void PutU16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline void PutU32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint16_t GetU16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t GetU32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline uint32_t FloatBits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
inline float BitsFloat(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

inline size_t SizeFor(size_t levels, size_t vehicles, size_t weapons, size_t buildings, size_t buddies)
{
    return kHeadBytes + levels + vehicles * kVehicleBytes + weapons * kWeaponBytes + buildings * kBuildingBytes + buddies * kBuddyBytes;
}

// The bytes of a manifest (false when a count is over its limit: nothing is sent)
inline bool Encode(const Manifest &m, std::vector<uint8_t> *out)
{
    if ( m.levels.size() > (size_t)kMaxLevels || m.vehicles.size() > (size_t)kMaxVehicles || m.weapons.size() > (size_t)kMaxWeapons ||
         m.buildings.size() > (size_t)kMaxBuildings || m.buddies.size() > (size_t)kMaxBuddies )
        return false;
    std::vector<uint8_t> &b = *out;
    b.assign(SizeFor(m.levels.size(), m.vehicles.size(), m.weapons.size(), m.buildings.size(), m.buddies.size()), 0);
    uint8_t *p = b.data();
    PutU32(p, kMagic);
    p[4] = kVersion;
    p[5] = m.campaign;
    p[6] = m.unlocked;
    p[7] = m.options.level;
    p[46] = m.options.flags;
    p[47] = m.station;
    p[62] = m.turning;
    PutU32(p + 8, m.id);
    PutU32(p + 12, m.content);
    PutU32(p + 48, m.rules);
    PutU32(p + 52, m.resume.id);
    PutU32(p + 56, m.resume.date);
    PutU16(p + 60, m.resume.level);
    PutU32(p + 16, (uint32_t)m.maxRoboEnergy);
    PutU32(p + 20, (uint32_t)m.maxReloadConst);
    PutU32(p + 24, (uint32_t)m.beamEnergy);
    memcpy(p + 28, m.contact, 8);
    PutU16(p + 36, (uint16_t)m.levels.size());
    PutU16(p + 38, (uint16_t)m.vehicles.size());
    PutU16(p + 40, (uint16_t)m.weapons.size());
    PutU16(p + 42, (uint16_t)m.buildings.size());
    PutU16(p + 44, (uint16_t)m.buddies.size());
    p += kHeadBytes;
    for ( uint8_t s : m.levels )
        *p++ = s;
    for ( const Vehicle &v : m.vehicles )
    {
        PutU16(p, v.id);
        p[2] = v.mask;
        p[3] = v.hidden ? 1 : 0;
        PutU32(p + 4, (uint32_t)v.shield);
        PutU32(p + 8, (uint32_t)v.energy);
        PutU16(p + 12, (uint16_t)v.numWeapons);
        p[14] = (uint8_t)v.weapon;
        p[15] = (uint8_t)v.radar;
        PutU32(p + 16, FloatBits(v.fx));
        PutU32(p + 20, FloatBits(v.fy));
        PutU32(p + 24, FloatBits(v.fz));
        p[28] = (uint8_t)v.unhideRadar;
        p += kVehicleBytes;
    }
    for ( const Weapon &w : m.weapons )
    {
        PutU16(p, w.id);
        p[2] = w.mask;
        PutU32(p + 4, (uint32_t)w.shotTime);
        PutU32(p + 8, (uint32_t)w.shotTimeUser);
        PutU32(p + 12, (uint32_t)w.energy);
        p += kWeaponBytes;
    }
    for ( const Building &d : m.buildings )
    {
        PutU16(p, d.id);
        p[2] = d.mask;
        p += kBuildingBytes;
    }
    for ( const Buddy &d : m.buddies )
    {
        PutU32(p, (uint32_t)d.commandId);
        PutU16(p + 4, (uint16_t)d.type);
        PutU32(p + 8, (uint32_t)d.energy);
        p += kBuddyBytes;
    }
    return true;
}

// ---- checking a whole manifest ----------------------------------------------------------------------------------
enum Refusal
{
    MR_OK = 0,
    MR_SIZE,        // shorter than a header, or not exactly the size its counts give
    MR_HEADER,      // magic, version, reserved bytes, a zero id or content identity, an unknown difficulty, flag or movement
    MR_CAMPAIGN,    // not one of the three campaigns, or not open in the manifest's own unlocked set
    MR_COUNT,       // a count over its limit
    MR_RANGE,       // a value out of its range (status, mask, energy, a non-finite or far gun position, contact flag)
    MR_ORDER,       // ids not strictly increasing (a repeat), or outside the table
    MR_BUDDY,       // a carried unit of an unknown vehicle, or without energy
    MR_IDENTITY     // a known campaign, but not the identity this machine has for it (other data)
};
inline const char *RefusalName(int r)
{
    static const char *n[] = {"ok", "size", "header", "campaign", "count", "range", "order", "carried unit", "identity"};
    return r >= 0 && r <= MR_IDENTITY ? n[r] : "?";
}

inline bool MaskOk(uint8_t m) { return (m & 1) == 0; }   // owners 1..7: bit 0 (no owner) never set
inline bool ValueOk(int32_t v) { return v >= 0 && v <= kMaxValue; }
inline bool FireOk(float f) { return std::isfinite(f) && std::fabs(f) < kMaxFire; }

// The bytes as a manifest, every field checked; *out is changed only when the whole manifest is good
inline int Decode(const uint8_t *b, size_t n, Manifest *out)
{
    if ( n < kHeadBytes || n > kMaxBytes )
        return MR_SIZE;
    if ( GetU32(b) != kMagic || b[4] != kVersion )
        return MR_HEADER;
    Manifest m;
    if ( !CoopDifficulty::Decode(b[7], b[46], &m.options) || !StationFlight::Decode(b[47], &m.station) )
        return MR_HEADER;
    m.campaign = b[5];
    m.unlocked = b[6];
    m.id = GetU32(b + 8);
    m.content = GetU32(b + 12);
    m.rules = GetU32(b + 48);
    if ( m.id == 0 || m.content == 0 || m.rules == 0 )
        return MR_HEADER;
    m.resume.id = GetU32(b + 52);
    m.resume.date = GetU32(b + 56);
    m.resume.level = GetU16(b + 60);
    if ( !StationTurn::Decode(b[62], &m.turning) || b[63] != 0 || !CoopSave::OfferValid(m.resume) )
        return MR_HEADER;
    if ( !ValidCampaign(m.campaign) || (m.unlocked & ~((1 << CAMP_COUNT) - 1)) || !(m.unlocked & (1 << m.campaign)) )
        return MR_CAMPAIGN;
    m.maxRoboEnergy = (int32_t)GetU32(b + 16);
    m.maxReloadConst = (int32_t)GetU32(b + 20);
    m.beamEnergy = (int32_t)GetU32(b + 24);
    if ( !ValueOk(m.maxRoboEnergy) || !ValueOk(m.maxReloadConst) || !ValueOk(m.beamEnergy) )
        return MR_RANGE;
    for ( int i = 0; i < 8; i++ )
    {
        if ( b[28 + i] > 1 )
            return MR_RANGE;
        m.contact[i] = b[28 + i];
    }
    const size_t nl = GetU16(b + 36), nv = GetU16(b + 38), nw = GetU16(b + 40), nb = GetU16(b + 42), nd = GetU16(b + 44);
    if ( nl > (size_t)kMaxLevels || nv > (size_t)kMaxVehicles || nw > (size_t)kMaxWeapons || nb > (size_t)kMaxBuildings || nd > (size_t)kMaxBuddies )
        return MR_COUNT;
    if ( SizeFor(nl, nv, nw, nb, nd) != n )
        return MR_SIZE;
    const uint8_t *p = b + kHeadBytes;
    for ( size_t i = 0; i < nl; i++ )
    {
        if ( p[i] > 4 )
            return MR_RANGE;
        m.levels.push_back(p[i]);
    }
    p += nl;
    int last = -1;
    for ( size_t i = 0; i < nv; i++, p += kVehicleBytes )
    {
        Vehicle v;
        v.id = GetU16(p);
        if ( (int)v.id <= last || v.id >= kMaxVehicles )
            return MR_ORDER;
        last = v.id;
        v.mask = p[2];
        if ( p[3] > 1 || p[29] || p[30] || p[31] || !MaskOk(v.mask) )
            return MR_RANGE;
        v.hidden = p[3] == 1;
        v.shield = (int32_t)GetU32(p + 4);
        v.energy = (int32_t)GetU32(p + 8);
        v.numWeapons = (int16_t)GetU16(p + 12);
        v.weapon = (int8_t)p[14];
        v.radar = (int8_t)p[15];
        v.fx = BitsFloat(GetU32(p + 16));
        v.fy = BitsFloat(GetU32(p + 20));
        v.fz = BitsFloat(GetU32(p + 24));
        v.unhideRadar = (int8_t)p[28];
        if ( !ValueOk(v.shield) || !ValueOk(v.energy) || v.numWeapons < 0 || v.numWeapons > 64 || v.weapon < -1 ||
             v.radar < 0 || v.unhideRadar < 0 || !FireOk(v.fx) || !FireOk(v.fy) || !FireOk(v.fz) )
            return MR_RANGE;
        m.vehicles.push_back(v);
    }
    last = -1;
    for ( size_t i = 0; i < nw; i++, p += kWeaponBytes )
    {
        Weapon w;
        w.id = GetU16(p);
        if ( (int)w.id <= last || w.id >= kMaxWeapons )
            return MR_ORDER;
        last = w.id;
        w.mask = p[2];
        w.shotTime = (int32_t)GetU32(p + 4);
        w.shotTimeUser = (int32_t)GetU32(p + 8);
        w.energy = (int32_t)GetU32(p + 12);
        if ( p[3] || !MaskOk(w.mask) || !ValueOk(w.shotTime) || !ValueOk(w.shotTimeUser) || !ValueOk(w.energy) )
            return MR_RANGE;
        m.weapons.push_back(w);
    }
    last = -1;
    for ( size_t i = 0; i < nb; i++, p += kBuildingBytes )
    {
        Building d;
        d.id = GetU16(p);
        if ( (int)d.id <= last || d.id >= kMaxBuildings )
            return MR_ORDER;
        last = d.id;
        d.mask = p[2];
        if ( p[3] || !MaskOk(d.mask) )
            return MR_RANGE;
        m.buildings.push_back(d);
    }
    for ( size_t i = 0; i < nd; i++, p += kBuddyBytes )
    {
        Buddy d;
        d.commandId = (int32_t)GetU32(p);
        d.type = (int16_t)GetU16(p + 4);
        d.energy = (int32_t)GetU32(p + 8);
        if ( p[6] || p[7] )
            return MR_RANGE;
        bool known = false;
        for ( const Vehicle &v : m.vehicles )
            known = known || v.id == (uint16_t)d.type;
        if ( d.type < 0 || !known || d.energy <= 0 || d.energy > kMaxValue || d.commandId < 0 )
            return MR_BUDDY;
        m.buddies.push_back(d);
    }
    *out = m;
    return MR_OK;
}

// A whole, good manifest against this machine's own campaign data: the campaign installed here with exactly the
// identity the host has (else the guest cannot play it: MR_IDENTITY, or MR_CAMPAIGN when it is not installed at all)
inline int CheckLocal(const Manifest &m, const bool installed[CAMP_COUNT], const uint32_t content[CAMP_COUNT])
{
    if ( !ValidCampaign(m.campaign) || !installed[m.campaign] )
        return MR_CAMPAIGN;
    if ( content[m.campaign] != m.content )
        return MR_IDENTITY;
    return MR_OK;
}

// ---- the transfer: an OPEN, pieces of at most kPiece bytes, an acknowledgement ----------------------------------
// OPEN (host -> guest, 20 bytes): u32 manifest id, u32 total bytes, u32 checksum (Sum below), u8 campaign, u8 pieces,
//   u16 piece size, u32 the session's selection revision it was built for
// PART (host -> guest, 8 + 1..kPiece): u32 manifest id, u16 piece index, u16 bytes, then the bytes
// ACK  (guest -> host, 20 bytes): u32 manifest id, u8 status (Status), u8 reason (Refusal), u16 0, u32 pieces held
//   (bit per piece; all set = complete), u32 level and u32 data check (HELD: the guest's check of the lobby's mission,
//   made in this manifest's campaign; 0 otherwise)
constexpr uint16_t kPiece = 1024;
constexpr size_t kOpenBytes = 20, kPartHead = 8, kAckBytes = 20;
constexpr uint32_t kMaxPieces = (uint32_t)((kMaxBytes + kPiece - 1) / kPiece);
static_assert(kMaxPieces <= 32, "the acknowledgement holds a bit per piece");
enum Status : uint8_t { ST_RECEIVING = 0, ST_HELD = 1, ST_REFUSED = 2, ST_MISSING = 3 };

inline uint32_t Sum(const uint8_t *b, size_t n)
{
    uint32_t h = 2166136261u;
    for ( size_t i = 0; i < n; i++ )
        h = (h ^ b[i]) * 16777619u;
    return h ? h : 1;
}

struct Open
{
    uint32_t id = 0, total = 0, sum = 0, selRev = 0;
    uint8_t campaign = 0, pieces = 0;
    uint16_t piece = kPiece;
};
inline void EncodeOpen(const Open &o, uint8_t *b)
{
    PutU32(b, o.id);
    PutU32(b + 4, o.total);
    PutU32(b + 8, o.sum);
    b[12] = o.campaign;
    b[13] = o.pieces;
    PutU16(b + 14, o.piece);
    PutU32(b + 16, o.selRev);
}
inline bool DecodeOpen(const uint8_t *b, size_t n, Open *o)
{
    if ( n != kOpenBytes )
        return false;
    Open x;
    x.id = GetU32(b);
    x.total = GetU32(b + 4);
    x.sum = GetU32(b + 8);
    x.campaign = b[12];
    x.pieces = b[13];
    x.piece = GetU16(b + 14);
    x.selRev = GetU32(b + 16);
    if ( x.id == 0 || x.total < kHeadBytes || x.total > kMaxBytes || x.piece != kPiece || !ValidCampaign(x.campaign) ||
         x.pieces != (x.total + kPiece - 1) / kPiece )
        return false;
    *o = x;
    return true;
}
struct Ack
{
    uint32_t id = 0;
    uint8_t status = ST_RECEIVING, reason = MR_OK;
    uint32_t held = 0;
    uint32_t level = 0, check = 0;   // HELD: the guest's data check of the lobby's mission, made in this manifest's campaign
};
inline void EncodeAck(const Ack &a, uint8_t *b)
{
    PutU32(b, a.id);
    b[4] = a.status;
    b[5] = a.reason;
    b[6] = b[7] = 0;
    PutU32(b + 8, a.held);
    PutU32(b + 12, a.level);
    PutU32(b + 16, a.check);
}
// every piece of a manifest of `pieces` pieces (what a HELD must name)
inline uint32_t FullMask(uint32_t pieces) { return pieces >= 32 ? 0xffffffffu : ((1u << pieces) - 1); }

// the host's reading of a HELD: only for the manifest sent to that seat, with every piece of it and no refusal reason
inline bool HeldValid(const Ack &a, uint32_t sentId, uint32_t sentPieces)
{
    return a.status == ST_HELD && a.id == sentId && a.reason == MR_OK && sentPieces && a.held == FullMask(sentPieces);
}

// The host's reading of a lobby seat's data check that differs from its own: not judged (and not kept) when the seat
// does not hold the current manifest yet (made in the last campaign), or when its HELD of the current manifest already
// carried the matching check of this mission (this one came late from before)
inline bool CheckNotJudged(bool holdsCurrent, uint32_t heldLevel, uint32_t heldCheck, uint32_t level, uint32_t hostCheck)
{
    return !holdsCurrent || (heldCheck != 0 && heldLevel == level && heldCheck == hostCheck);
}

inline bool DecodeAck(const uint8_t *b, size_t n, Ack *a)
{
    if ( n != kAckBytes || b[4] > ST_MISSING || b[5] > MR_IDENTITY || b[6] || b[7] || GetU32(b) == 0 )
        return false;
    a->id = GetU32(b);
    a->status = b[4];
    a->reason = b[5];
    a->held = GetU32(b + 8);
    a->level = GetU32(b + 12);
    a->check = GetU32(b + 16);
    return true;
}

// ---- a guest: receiving and holding -----------------------------------------------------------------------------
// Manifest ids are the host's, increasing (wrapping 32-bit). A guest receives the newest it was told of; an OPEN that is
// not newer than the newest seen (a late or repeated one) changes nothing. Only a received manifest that is complete,
// matches its checksum and decodes whole becomes the held one. Until the held manifest is the newest one seen this
// guest may not say READY: a lost or late manifest never leaves it ready on older state.
inline bool IdNewer(uint32_t a, uint32_t b) { return b == 0 ? a != 0 : (int32_t)(a - b) > 0; }

enum Step { STEP_NONE = 0, STEP_OPENED, STEP_REPEAT, STEP_STALE, STEP_PIECE, STEP_COMPLETE, STEP_FAILED };

struct Stage
{
    Open open;                 // the manifest being received (open.id = 0: none)
    std::vector<uint8_t> buf;
    uint32_t held = 0;         // bit per piece here
    bool failed = false;
    bool transfer = false;     // it failed in the transfer (a differing repeat, the checksum): the host sends it again
    uint8_t reason = MR_OK;
    uint32_t newest = 0;       // the newest manifest id this guest was told of
    Manifest have;             // the held manifest (have.id = 0: none)

    bool Complete() const { return open.id && open.pieces && held == ((open.pieces >= 32) ? 0xffffffffu : ((1u << open.pieces) - 1)); }

    int OnOpen(const Open &o)
    {
        if ( open.id == o.id && failed && o.total == open.total && o.sum == open.sum && o.campaign == open.campaign )
        {
            // the same manifest again after its pieces failed (a broken piece): received again from the start
            buf.assign(o.total, 0);
            held = 0;
            failed = false;
            transfer = false;
            reason = MR_OK;
            return STEP_OPENED;
        }
        if ( open.id == o.id )
        {
            if ( o.total != open.total || o.sum != open.sum || o.campaign != open.campaign )
            {
                failed = true;
                transfer = true;
                reason = MR_HEADER;
                return STEP_FAILED;
            }
            return STEP_REPEAT;
        }
        if ( o.id == have.id || !IdNewer(o.id, newest) )
            return STEP_STALE;   // late or repeated: the newer one stays
        open = o;
        buf.assign(o.total, 0);
        held = 0;
        failed = false;
        transfer = false;
        reason = MR_OK;
        newest = o.id;
        return STEP_OPENED;
    }
    // a piece; on the last one the whole is checked: *done = the manifest held now
    int OnPart(uint32_t id, uint16_t index, const uint8_t *data, size_t n)
    {
        if ( !open.id || id != open.id )
            return STEP_STALE;
        if ( failed )
            return STEP_FAILED;
        const size_t at = (size_t)index * open.piece;
        if ( index >= open.pieces || n != std::min<size_t>(open.piece, open.total - at) )
            return STEP_STALE;   // not a piece of this manifest (dropped; the host sends it again)
        if ( held & (1u << index) )
        {
            if ( memcmp(buf.data() + at, data, n) != 0 )
            {
                failed = true;
                transfer = true;
                reason = MR_HEADER;
                return STEP_FAILED;
            }
            return STEP_REPEAT;
        }
        memcpy(buf.data() + at, data, n);
        held |= 1u << index;
        if ( !Complete() )
            return STEP_PIECE;
        Manifest m;
        const bool sumOk = Sum(buf.data(), buf.size()) == open.sum;
        transfer = !sumOk;
        int r = sumOk ? Decode(buf.data(), buf.size(), &m) : (int)MR_SIZE;
        if ( r == MR_OK && (m.id != open.id || m.campaign != open.campaign) )
            r = MR_HEADER;
        if ( r != MR_OK )
        {
            failed = true;
            reason = (uint8_t)r;
            return STEP_FAILED;
        }
        have = m;
        return STEP_COMPLETE;
    }
    // this guest holds the newest manifest it was told of (whole and checked)
    bool Current() const { return have.id != 0 && have.id == newest; }
    void Reset() { *this = Stage(); }
};

// ---- the host: what every guest holds -----------------------------------------------------------------------------
// GO (and the READY wait) counts a guest as having the host's state only when its acknowledgement names the current
// manifest as held. A repeated or older acknowledgement changes nothing; a guest that reported the campaign missing
// sits out (it is told why and does not hold the others up).
struct SeatView
{
    uint32_t heldId = 0;       // the newest manifest this seat acknowledged as held
    uint32_t missingId = 0;    // the newest manifest this seat reported as not playable here
    uint8_t reason = MR_OK;
};
inline void NoteAck(SeatView *s, const Ack &a)
{
    if ( a.status == ST_HELD && IdNewer(a.id, s->heldId) )
    {
        s->heldId = a.id;
        if ( !IdNewer(s->missingId, a.id) )
            s->missingId = 0;   // it plays this one (and anything it could not play before it is past)
    }
    else if ( (a.status == ST_MISSING || a.status == ST_REFUSED) && IdNewer(a.id, s->missingId) )
    {
        s->missingId = a.id;
        s->reason = a.reason;
    }
}
inline bool SeatHolds(const SeatView &s, uint32_t current) { return current != 0 && s.heldId == current; }
inline bool SeatSitsOut(const SeatView &s, uint32_t current) { return current != 0 && s.missingId == current; }

} // namespace CoopManifest

#endif
