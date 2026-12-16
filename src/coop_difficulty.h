#ifndef UA_COOP_DIFFICULTY_H
#define UA_COOP_DIFFICULTY_H

// 2026-12-06: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: a co-op
// campaign's difficulty (Easy, Normal, Hard) chosen by the host and run by the host's enemy commanders alone (station
// recharge, the waits between attacks, the size of a defence), the enemy forces growing with the number of players
// (x1 up to two, x1.25 at three, x1.5 at four), the enemy units' memory of who hurt them (four entries, halved every
// 3 s, a squad sharing half of it) and a station's defence sent against the group that hurts it most. What is done
// differently, and why:
//   - Normal is the co-op game as it was (their Normal already raised the enemy); Easy is gentler, Hard is their Normal;
//   - the player count is the seats that play the mission now (a friend still joining, a seat that left: not counted),
//     taken at each new force decision; a force already planned or launched keeps its size;
//   - the difficulty is fixed for a mission (taken at its start), travels in the campaign manifest every guest holds
//     before READY, and is never read from a guest; only the host's last lobby choice is kept, in its own profile;
//   - the waits run faster with the remainder carried from frame to frame (no lost milliseconds at high frame rates);
//   - the memory holds a unit only while it is the same live unit (its id checked), adds nothing per hit for its own
//     side or friends, and never allocates;
//   - a hostile unit holds a straight-flying rocket's barrel only when a building or the ground blocks it a short way
//     ahead of that barrel's muzzle, and at most for a moment (a bounded number of checks per frame); machine guns
//     already had their own check.
//
// Pure, no game headers: tests/coop_difficulty_test.cpp. The engine side is src/coop_difficulty_engine.cpp.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace CoopDifficulty
{

// ---- the session's options (carried in the campaign manifest, src/coop_manifest.h) -------------------------------
enum Level : uint8_t { EASY = 0, NORMAL = 1, HARD = 2, LEVEL_COUNT = 3 };
constexpr uint8_t kFlagScaling = 1;            // bit 0: the enemy forces grow with the number of players
constexpr uint8_t kKnownFlags = kFlagScaling;  // every other bit must be zero

inline bool ValidLevel(int d) { return d >= EASY && d < LEVEL_COUNT; }
inline bool ValidFlags(int f) { return f >= 0 && f <= 0xff && (f & ~kKnownFlags) == 0; }

struct Options
{
    uint8_t level = NORMAL;
    uint8_t flags = kFlagScaling;
    bool operator==(const Options &o) const { return level == o.level && flags == o.flags; }
    bool operator!=(const Options &o) const { return !(*this == o); }
    bool Scaling() const { return (flags & kFlagScaling) != 0; }
};

// the two bytes as options: false (and *out unchanged) for an unknown level or flag
inline bool Decode(int level, int flags, Options *out)
{
    if ( !ValidLevel(level) || !ValidFlags(flags) )
        return false;
    out->level = (uint8_t)level;
    out->flags = (uint8_t)flags;
    return true;
}

// the host's Left / Right on the lobby's row: the next level that way, stopping at the ends
inline uint8_t Step(uint8_t level, int dir)
{
    int d = (int)level + (dir < 0 ? -1 : 1);
    if ( d < EASY )
        d = EASY;
    if ( d > HARD )
        d = HARD;
    return (uint8_t)d;
}

inline const char *Name(int d)
{
    static const char *n[] = {"Easy", "Normal", "Hard"};
    return ValidLevel(d) ? n[d] : "?";
}

// ---- what a level does on the host -------------------------------------------------------------------------------
// All in thousandths. Normal is exactly the commander of the co-op game as it was.
struct Table
{
    int gain;      // an enemy station's recharge on its own sector (build, vehicle spare and energy)
    int speed;     // how fast its waits between conquer and defence decisions run out
    int share;     // a defence against a squad: this share of the squad's energy (before the player scale)
    int cap;       // ... and at most this (before the player scale; energy units)
};
inline const Table &Of(int d)
{
    static const Table t[LEVEL_COUNT] = {
        {1000, 750, 400, 30000},    // Easy: waits a third longer, smaller defences
        {1000, 1000, 500, 40000},   // Normal: as before (half the squad, 40000 at most)
        {1150, 1333, 750, 60000},   // Hard: 15 % more recharge, waits a quarter shorter, larger defences
    };
    return t[ValidLevel(d) ? d : NORMAL];
}

// The player scale in thousandths from the seats that play the mission now (the host's included): x1 up to two, x1.25
// at three, x1.5 at four; x1 when scaling is off
inline int PlayerScale(int seats, bool scaling)
{
    if ( !scaling || seats <= 2 )
        return 1000;
    if ( seats >= 4 )
        return 1500;
    return 1250;
}

// The plain words for the enemy forces (the lobby's description, the summary before a mission and the debriefing's):
// the usual size, a quarter larger, half as large again, or the usual size because scaling is off
enum Forces : uint8_t { FORCES_USUAL = 0, FORCES_QUARTER = 1, FORCES_HALF = 2, FORCES_OFF = 3 };
inline Forces ForcesFor(int seats, bool scaling)
{
    if ( !scaling )
        return FORCES_OFF;
    const int scale = PlayerScale(seats, true);
    return scale >= 1500 ? FORCES_HALF : scale > 1000 ? FORCES_QUARTER : FORCES_USUAL;
}

// The debriefing when its players were not the same all mission (src/coop_report.h SameSeatsThroughout): the scale
// changed while it ran, so no single figure is true for it; the line says the setting alone. Built from the texts the
// lobby already has: the row's name, the language's own separator from its "<row>: %s. ..." sentence (`setLine`,
// e.g. " : " in French) and On / Off. ": " when that sentence does not begin with the row's name.
inline std::string SettingWords(const std::string &row, const std::string &setLine, const std::string &value)
{
    std::string sep = ": ";
    if ( !row.empty() && setLine.compare(0, row.size(), row) == 0 )
    {
        const size_t v = setLine.find("%s", row.size());
        if ( v != std::string::npos && v > row.size() && v - row.size() <= 4 )
            sep = setLine.substr(row.size(), v - row.size());
    }
    return row + sep + value;
}

inline int64_t MulMilli(int64_t v, int milli) { return v * milli / 1000; }

// A defence force against a squad of `squadEnergy` (not against a gun: that keeps the station-sized force it had):
// the level's share of it times the player scale, at least `floor`, at most the level's cap times the player scale.
// At Normal and x1: (energy / 2) clamped to [floor, 40000], exactly the old rule. The squad's energy is summed wide by
// the caller (a squad of any size cannot overflow before the cap).
inline int DefenceBudget(int64_t squadEnergy, int level, int scale, int floor)
{
    const Table &t = Of(level);
    int64_t v = MulMilli(MulMilli(squadEnergy, t.share), scale);
    if ( v < floor )
        v = floor;
    const int64_t cap = MulMilli(t.cap, scale);
    if ( v > cap )
        v = cap;
    return (int)v;
}

// An attack on a station or a conquer: the force the commander computed (after the enemy's present strength) times the
// player scale (the level does not change it)
inline int ScaledForce(int force, int scale)
{
    const int64_t v = MulMilli(force, scale);
    return v > 2000000000 ? 2000000000 : (int)v;
}

// An enemy station's recharge on its own sector times the level's gain (a loss on another's sector never)
inline float Gain(float recharge, int level)
{
    return recharge > 0.0f ? recharge * (float)Of(level).gain / 1000.0f : recharge;
}

// The game time a wait runs down this frame: frame ms times the level's speed, the remainder (thousandths of a ms)
// kept for the next frame. At speed 1000: exactly the frame's ms, nothing carried.
inline int WaitStep(int frameMs, int level, int *carry)
{
    if ( frameMs <= 0 )
        return 0;
    const int64_t total = (int64_t)frameMs * Of(level).speed + *carry;
    *carry = (int)(total % 1000);
    return (int)(total / 1000);
}

// ---- the enemy units' memory of who hurt them -------------------------------------------------------------------
constexpr int kSlots = 4;
constexpr float kHalfLifeMs = 3000.0f;
constexpr float kForget = 1.0f;        // below this an entry is gone
constexpr float kReactMin = 3.0f;      // a gun or a station acts on an entry of at least this
constexpr float kSwitchFactor = 1.5f;  // a new attacker takes over from the current one at 1.5 x + 10
constexpr float kSwitchAdd = 10.0f;

// what one hit adds: a unit, 100 per whole of its energy (at least 1); a station, one per 50 energy (at least 1:
// a fast weak gun never outweighs heavy shots)
inline float HitThreat(int damage, int maxEnergy, bool station)
{
    if ( damage <= 0 )
        return 0.0f;
    if ( station )
        return std::fmax(1.0f, (float)damage / 50.0f);
    return std::fmax(1.0f, maxEnergy > 0 ? 100.0f * (float)damage / (float)maxEnergy : 1.0f);
}

// does a new attacker of `challenger` take the unit's attention from the current one of `current`?
inline bool TakesOver(float challenger, float current)
{
    return challenger >= kSwitchFactor * current + kSwitchAdd;
}

// Four entries per unit: who (an opaque reference the engine checks is still the same live unit by its id), its squad
// and how much. Halved every 3 s of game time, computed when read; nothing allocated.
template <class Ref>
struct Memory
{
    struct Slot
    {
        Ref ref = Ref();
        uint32_t id = 0;     // the attacker's unit id when it was noted (0: empty)
        uint32_t squad = 0;  // its squad's command id
        float threat = 0.0f;
    };
    Slot slot[kSlots];
    int64_t clock = 0;       // game ms of the last decay

    void Clear() { *this = Memory(); }
    bool Empty() const
    {
        for ( const Slot &s : slot )
            if ( s.id )
                return false;
        return true;
    }
    void Decay(int64_t now)
    {
        if ( now <= clock )
            return;
        if ( Empty() )
        {
            clock = now;
            return;
        }
        const float f = (float)std::pow(0.5, (double)(now - clock) / kHalfLifeMs);
        clock = now;
        for ( Slot &s : slot )
            if ( s.id )
            {
                s.threat *= f;
                if ( s.threat < kForget )
                    s = Slot();
            }
    }
    int Find(uint32_t id) const
    {
        for ( int i = 0; i < kSlots; i++ )
            if ( slot[i].id && slot[i].id == id )
                return i;
        return -1;
    }
    // add `amount` for the attacker (its entry, a free one, else the weakest is replaced); returns its slot
    int Add(Ref ref, uint32_t id, uint32_t squad, float amount, int64_t now)
    {
        if ( !id || !(amount > 0.0f) )
            return -1;
        Decay(now);
        int i = Find(id);
        if ( i < 0 )
        {
            int weakest = 0;
            for ( int k = 0; k < kSlots; k++ )
            {
                if ( !slot[k].id )
                {
                    weakest = k;
                    break;
                }
                if ( slot[k].threat < slot[weakest].threat )
                    weakest = k;
            }
            i = weakest;
            slot[i] = Slot();
            slot[i].ref = ref;
            slot[i].id = id;
        }
        slot[i].squad = squad;
        slot[i].threat += amount;
        return i;
    }
    // the entries whose unit is no longer that live unit (alive(ref, id) false) are dropped
    template <class Alive>
    void Prune(Alive alive)
    {
        for ( Slot &s : slot )
            if ( s.id && !alive(s.ref, s.id) )
                s = Slot();
    }
    float ThreatOf(uint32_t id) const
    {
        const int i = Find(id);
        return i < 0 ? 0.0f : slot[i].threat;
    }
    // the strongest entry (-1: none)
    int Strongest() const
    {
        int best = -1;
        for ( int k = 0; k < kSlots; k++ )
            if ( slot[k].id && (best < 0 || slot[k].threat > slot[best].threat) )
                best = k;
        return best;
    }
};

// ---- a station's defence against the group that hurts it --------------------------------------------------------
// The station's memory (attackers that are stations or guns left out by the engine): the strongest entry of at least
// kReactMin with a squad that no defence force targets yet. Its score for the commander's defence choice is
// 300 + threat, at most 499 (above an ordinary sighting, below an enemy next to the station: 500).
struct GroupPick
{
    int slot = -1;
    uint32_t squad = 0;
    int score = -1;
};
// `keep`: the group chosen before; it stays while it still qualifies unless another one hurts the station clearly more
// (TakesOver: 1.5 x + 10), so two groups of about the same weight do not take turns
template <class Ref, class Defended>
GroupPick PickGroup(const Memory<Ref> &m, Defended defended, uint32_t keep = 0)
{
    GroupPick p;
    float best = 0.0f;
    int kept = -1;
    for ( int k = 0; k < kSlots; k++ )
    {
        const typename Memory<Ref>::Slot &s = m.slot[k];
        if ( !s.id || !s.squad || s.threat < kReactMin || defended(s.squad) )
            continue;
        if ( keep && s.squad == keep && (kept < 0 || s.threat > m.slot[kept].threat) )
            kept = k;
        if ( s.threat <= best )
            continue;
        best = s.threat;
        p.slot = k;
        p.squad = s.squad;
    }
    if ( kept >= 0 && p.slot >= 0 && p.squad != keep && !TakesOver(best, m.slot[kept].threat) )
    {
        best = m.slot[kept].threat;
        p.slot = kept;
        p.squad = keep;
    }
    if ( p.slot >= 0 )
        p.score = std::min(499, 300 + (int)best);
    return p;
}
// a station's defence wait still runs: it looks again for an undefended group at most every 10 s (the choice is ready
// when the wait has run out; the wait itself is not cut short); a look that found nothing counts too
constexpr int64_t kReopenMs = 10000;
// a station scans its memory for the group at most this often (its answer kept in between; a dispatch always checks
// afresh)
constexpr int64_t kGroupScanMs = 250;
inline bool ScanDue(int64_t now, int64_t last)
{
    return now - last >= kGroupScanMs || now < last;
}
inline bool ReopenDue(int64_t now, int64_t last)
{
    return now - last > kReopenMs;
}

// ---- line of fire ------------------------------------------------------------------------------------------------
// A hostile unit's or gun's projectile at a unit target, judged as it is spawned and only for a weapon that flies on a
// straight line (the game's "direct" missile: not a bomb (flags 1), a homing missile (7), an obstacle-avoiding one (11)
// or a grenade (17)): a barrel is held only when a building or the ground blocks the first kAheadUnits straight ahead of
// its muzzle (or the stretch up to the target when that is nearer). Each barrel is judged on its own; the clear ones
// fire. When every barrel is held, the whole shot is held at most kHoldMs from the first held try, then it fires anyway
// (no unit sits on one aim for ever). At most kLofPerFrame traces a frame over all units; when they are used up a barrel
// counts as clear (the old behaviour). Nothing is kept from one shot to the next.
constexpr float kAheadUnits = 300.0f;   // about three tank lengths, a quarter of a sector
constexpr int64_t kHoldMs = 1500;
constexpr int kLofPerFrame = 48;

inline bool StraightWeapon(int weaponFlags)
{
    return weaponFlags != 1 && weaponFlags != 7 && weaponFlags != 11 && weaponFlags != 17;
}

// how far ahead of the muzzle a barrel is checked: kAheadUnits, or less when the target's sphere starts nearer
inline float AheadFor(float targetDistance, float targetRadius)
{
    const float d = targetDistance - targetRadius;
    return d < kAheadUnits ? (d > 0.0f ? d : 0.0f) : kAheadUnits;
}

// every barrel held (mask = all of `barrels`): hold while the hold is younger than kHoldMs (since = its first held try,
// 0 none yet), then fire anyway. Returns whether to hold; *since is the hold's start afterwards (0 when it fires).
inline uint32_t AllBarrels(int barrels)
{
    return barrels >= 32 ? 0xffffffffu : ((1u << barrels) - 1);
}
inline bool HoldShot(uint32_t held, int barrels, int64_t now, int64_t *since)
{
    if ( !held || held != AllBarrels(barrels) )
    {
        *since = 0;   // a barrel fires: no hold
        return false;
    }
    if ( *since == 0 || now < *since )
        *since = now ? now : 1;
    if ( now - *since < kHoldMs )
        return true;
    *since = 0;   // held long enough: it fires anyway
    return false;
}

struct FrameBudget
{
    uint32_t frame = 0;
    int used = 0;
    int refused = 0;
    bool Take(uint32_t frameNo, int cap = kLofPerFrame)
    {
        if ( frameNo != frame )
        {
            frame = frameNo;
            used = 0;
        }
        if ( used >= cap )
        {
            refused++;
            return false;
        }
        used++;
        return true;
    }
};

} // namespace CoopDifficulty

#endif
