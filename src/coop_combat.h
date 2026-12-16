#ifndef UA_COOP_COMBAT_H
#define UA_COOP_COMBAT_H

// 2026-12-06: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: in a co-op
// mission a direct hit (a projectile's or the machine gun's) from one player-driven unit on another player-driven unit
// of the same side does no damage. What is done differently, and why:
//   - it is the host's lobby option "Direct friendly fire" (Off by default: the rule above; On: such hits do damage as
//     any hit does), shown to every player, fixed when the mission starts and carried to a friend who joins it; only
//     the host's value decides, on the host, where every hit is applied (a guest's copy is for display only);
//   - a "driven" victim is one a player really drives now (the host player's input, or a guest's drive lease at the
//     host), never one a player only looks from (theirs also counted a remote viewer mark);
//   - a projectile counts as a player's shot when a player drove its launcher when it left (fixed at launch, the kill
//     tally's origin), so a missile whose pilot left the vehicle afterwards is still a player's shot;
//   - a guest's shots meet friendly units as the host player's shots do (on the host a guest-driven vehicle's missiles
//     and machine gun passed through friendly units before), so the rule is the same for every seat.
// Unchanged, whatever the option (as theirs): the station itself, units nobody drives, explosions on a sector (splash),
// knockback, a unit hitting itself, and every rule of single player, Skirmish and versus.
//
// The data side, no engine types: tests/coop_combat_test.cpp. The engine side is src/coop_combat.cpp.
//
// Control kind (src/coop_control.h numbering, this part's block 48..51):
//   CK_COMBAT_OPTION 48  host -> guest  16 bytes  Option: the host's friendly-fire option, or its value for a start
//   CK_COMBAT_ACK    49  guest -> host   8 bytes  the revision and start this guest holds (the host's BEGIN waits for
//                                                 every starting seat's answer for its start)
// Join baseline extension (src/join_run_net.h RegisterExtension): kJoinExt, kExtBytes: the mission's fixed value.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "net_seats.h"

namespace CoopCombat
{

enum : uint8_t
{
    CK_COMBAT_OPTION = 48,
    CK_COMBAT_ACK = 49
};
constexpr uint16_t kJoinExt = 48;

enum FriendlyFire : uint8_t
{
    FF_OFF = 0,   // the default: direct hits between player-driven units of the side do no damage
    FF_ON = 1,    // they do damage, as every other hit
    FF_COUNT = 2
};
inline bool ValidFF(int v) { return v >= 0 && v < FF_COUNT; }
inline const char *FFName(int v) { return v == FF_ON ? "on" : v == FF_OFF ? "off" : "?"; }

inline void Put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t Get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline bool Newer(uint32_t a, uint32_t b) { return b == 0 ? a != 0 : (int32_t)(a - b) > 0; }

// ---- CK_COMBAT_OPTION (version 2) ---------------------------------------------------------------------------------
// payload: 0 u32 revision (nonzero, rising with every change of the host's lobby value)  4 u8 friendly fire (0 off,
// 1 on)  5 u8 stage (0 the lobby: may still change; 1 a start: fixed for it)  6 u16 0  8 u32 the start's level (stage 1,
// nonzero, = the envelope's level) or 0  12 u32 the start's id (stage 1, nonzero: the id the host's LOAD and BEGIN
// carry) or 0
constexpr size_t kOptionBytes = 16;
enum Stage : uint8_t { STAGE_LOBBY = 0, STAGE_START = 1 };
struct Option
{
    uint32_t revision = 0;
    uint8_t ff = FF_OFF;
    uint8_t stage = STAGE_LOBBY;
    uint32_t level = 0;
    uint32_t start = 0;
};
inline bool OptionOk(const Option &o)
{
    if ( o.revision == 0 || !ValidFF(o.ff) )
        return false;
    if ( o.stage == STAGE_LOBBY )
        return o.level == 0 && o.start == 0;
    if ( o.stage == STAGE_START )
        return o.level != 0 && o.level < 256 && o.start != 0;
    return false;
}
inline size_t EncodeOption(const Option &o, uint8_t *out)
{
    memset(out, 0, kOptionBytes);
    Put32(out, o.revision);
    out[4] = o.ff;
    out[5] = o.stage;
    Put32(out + 8, o.level);
    Put32(out + 12, o.start);
    return kOptionBytes;
}
// false: not exactly this layout, or a value out of range (nothing is taken)
inline bool DecodeOption(const uint8_t *p, size_t n, Option *o)
{
    if ( !p || n != kOptionBytes || p[6] || p[7] )
        return false;
    Option x;
    x.revision = Get32(p);
    x.ff = p[4];
    x.stage = p[5];
    x.level = Get32(p + 8);
    x.start = Get32(p + 12);
    if ( !OptionOk(x) )
        return false;
    *o = x;
    return true;
}

// ---- CK_COMBAT_ACK (guest -> host) --------------------------------------------------------------------------------------
// payload: 0 u32 the revision this guest holds  4 u32 the start whose value it holds (0: the lobby's value)
constexpr size_t kAckBytes = 8;
inline size_t EncodeAck(uint32_t revision, uint32_t start, uint8_t *out)
{
    Put32(out, revision);
    Put32(out + 4, start);
    return kAckBytes;
}
inline bool DecodeAck(const uint8_t *p, size_t n, uint32_t *revision, uint32_t *start)
{
    if ( !p || n != kAckBytes || Get32(p) == 0 )
        return false;
    *revision = Get32(p);
    *start = Get32(p + 4);
    return true;
}

// ---- the host's value ------------------------------------------------------------------------------------------
// The lobby value the host chose (its page) and, from the moment a start is made (its id, before LOAD) to the end of
// that mission, the value fixed for it. Only the fixed value decides a hit; the lobby value cannot change meanwhile.
struct HostValue
{
    uint8_t lobby = FF_OFF;
    uint32_t revision = 1;        // the lobby value's revision (rises with every change; never 0)
    bool fixed = false;           // a start is made: `mission` is its value
    uint8_t mission = FF_OFF;
    uint32_t level = 0;
    uint32_t start = 0;           // the start it is fixed for

    // the host's page: false = refused (a start is made, or not a value); the revision rises only on a real change
    bool Set(int v)
    {
        if ( fixed || !ValidFF(v) )
            return false;
        if ( lobby != (uint8_t)v )
        {
            lobby = (uint8_t)v;
            revision = revision + 1 ? revision + 1 : 1;
        }
        return true;
    }
    void Fix(uint32_t lvl, uint32_t startId)
    {
        fixed = true;
        mission = lobby;
        level = lvl ? lvl : 1;
        start = startId ? startId : 1;
    }
    void Release()
    {
        fixed = false;
        level = 0;
        start = 0;
    }
    // the value a hit is decided with (the lobby value outside a start)
    uint8_t Deciding() const { return fixed ? mission : lobby; }
    Option Message() const
    {
        Option o;
        o.revision = revision;
        o.ff = fixed ? mission : lobby;
        o.stage = fixed ? STAGE_START : STAGE_LOBBY;
        o.level = fixed ? level : 0;
        o.start = fixed ? start : 0;
        return o;
    }
};

// ---- a guest's copy (display only) -----------------------------------------------------------------------------
// The newest lobby value (shown in the lobby) and the host's value for a start (staged as it comes, before or after
// this computer's LOAD). The mission's value is fixed only by the host's value for exactly this start and level (or by
// the mission state of a running mission it joins), never by a lobby value it held: a start-tied value that comes late
// is still taken, a lobby value or another start's value in a mission is refused.
struct GuestCopy
{
    // the lobby's value
    bool known = false;
    uint32_t revision = 0;
    uint8_t ff = FF_OFF;
    // the newest start-tied value
    Option staged;
    // fixed for the running mission
    bool fixed = false;
    uint8_t fixedFF = FF_OFF;
    uint32_t level = 0, start = 0;

    enum Take { T_TAKEN = 0, T_SAME, T_OLD, T_FIXED, T_BAD, T_STAGED, T_FIXED_NOW };
    // inMission: this computer is in a mission now (curStart, curLevel: its start and level)
    Take Offer(const Option &o, bool inMission, uint32_t curStart, uint32_t curLevel)
    {
        if ( !OptionOk(o) )
            return T_BAD;
        if ( o.stage == STAGE_LOBBY )
        {
            if ( inMission || fixed )
                return T_FIXED;   // the lobby's value never changes a mission
            if ( known && !Newer(o.revision, revision) )
                return (o.revision == revision && o.ff == ff) ? T_SAME : T_OLD;
            known = true;
            revision = o.revision;
            ff = o.ff;
            return T_TAKEN;
        }
        if ( fixed )
            return (o.start == start && o.ff == fixedFF) ? T_SAME : T_FIXED;
        if ( staged.start == o.start && staged.revision == o.revision && staged.ff == o.ff && staged.level == o.level )
            ;   // the same again
        else if ( staged.revision && staged.start == curStart && curStart && o.start != curStart )
            return T_OLD;   // the value for the start this computer loaded stays (a late copy of an earlier start's)
        else
            staged = o;
        if ( inMission && o.start == curStart && o.level == curLevel )
        {
            FixWith(o.ff, o.level, o.start);
            return T_FIXED_NOW;
        }
        return T_STAGED;
    }
    void FixWith(uint8_t v, uint32_t lvl, uint32_t st)
    {
        fixed = true;
        fixedFF = v;
        level = lvl;
        start = st;
    }
    // this computer's mission started (its start and level): fixed if the host's value for exactly it is here
    bool Fix(uint32_t curStart, uint32_t curLevel)
    {
        if ( !fixed && staged.revision && staged.start == curStart && staged.level == curLevel )
            FixWith(staged.ff, staged.level, staged.start);
        return fixed;
    }
    // a friend joining a running mission: the mission state's value (checked by DecodeExt) fixes it
    void FixFrom(uint8_t v, uint32_t rev, uint32_t lvl, uint32_t st)
    {
        (void)rev;
        FixWith(v, lvl, st);
    }
    // the mission ended here: the lobby's value shows again
    void Release()
    {
        fixed = false;
        level = start = 0;
    }
    // what this computer shows (the mission's value when fixed, else the lobby's)
    uint8_t Shown() const { return fixed ? fixedFF : ff; }
    static const char *TakeName(Take t)
    {
        static const char *const n[] = {"taken", "the same", "older than the one held", "refused: a mission runs with its own value",
                                        "malformed", "kept for its start", "fixed for this mission"};
        return t <= T_FIXED_NOW ? n[t] : "?";
    }
};

// ---- the join baseline's extension ---------------------------------------------------------------------------------
// 0 u8 version (1)  1 u8 friendly fire  2 u16 0  4 u32 revision (nonzero)
constexpr size_t kExtBytes = 8;
inline size_t EncodeExt(uint8_t ff, uint32_t revision, uint8_t *out)
{
    memset(out, 0, kExtBytes);
    out[0] = 1;
    out[1] = ff;
    Put32(out + 4, revision);
    return kExtBytes;
}
inline bool DecodeExt(const uint8_t *p, size_t n, uint8_t *ff, uint32_t *revision)
{
    if ( !p || n != kExtBytes || p[0] != 1 || !ValidFF(p[1]) || p[2] || p[3] || Get32(p + 4) == 0 )
        return false;
    *ff = p[1];
    *revision = Get32(p + 4);
    return true;
}

// ---- the rule, on the host at the moment of a hit ------------------------------------------------------------------
enum HitKind : uint8_t
{
    HIT_PROJECTILE = 0,   // a missile, rocket or bomb hitting the unit itself (src/ypamissile.cpp)
    HIT_MGUN,             // the machine gun's damage on the unit (src/ypabact.cpp)
    HIT_BLAST,            // the rock sled's blast (an explosion: never spared)
    HIT_SECTOR            // a sector's explosion damage (splash: never spared)
};
struct Hit
{
    bool shared = false;          // this machine hosts a shared co-op mission (else: never spared)
    uint8_t setting = FF_OFF;     // the mission's fixed value
    uint8_t kind = HIT_PROJECTILE;
    bool shooterPlayer = false;   // a player drove the shooter (the machine gun: now; a projectile: when it left)
    bool victimDriven = false;    // a player drives the victim now (the host player's input or a guest's lease)
    bool victimStation = false;   // the victim is a Host Station
    bool sameSide = false;        // the victim is of the shared station's side
    bool self = false;            // the victim is the shooter itself
};
enum Verdict : uint8_t
{
    V_DAMAGE = 0,       // the hit does its damage (every case but the one below)
    V_SPARED            // a direct hit between player-driven units of the side, with the option Off: no damage
};
inline Verdict Decide(const Hit &h)
{
    if ( !h.shared || h.setting != FF_OFF )
        return V_DAMAGE;
    if ( h.kind != HIT_PROJECTILE && h.kind != HIT_MGUN )
        return V_DAMAGE;   // explosions follow the normal rules
    if ( !h.shooterPlayer || !h.victimDriven || h.victimStation || !h.sameSide || h.self )
        return V_DAMAGE;
    return V_SPARED;
}

} // namespace CoopCombat

// ---- the engine side (src/coop_combat.cpp): inert outside a shared co-op session -----------------------------------
class NC_STACK_ypaworld;
class NC_STACK_ypabact;
namespace KillCredit { struct Origin; }
namespace CoopCombat
{
void RegisterKinds();
// the host's page: the lobby value (false: refused, a mission runs); the value shown on any machine (a guest: the
// host's as last received; *fixed: fixed for the running mission)
bool HostSet(NC_STACK_ypaworld *yw, int ff);
int Shown(bool *fixed = nullptr);
// every network frame (the host: a start made fixes the value; the value to every seat that does not have it yet)
void Frame(NC_STACK_ypaworld *yw);
// the host's start: the value fixed and sent for a start just made (before its members are judged), and whether a
// member's current binding answered for this start and revision (a member without it is not loaded: the start's load
// deadline releases it)
void HostStartPrepare(NC_STACK_ypaworld *yw);
bool HostSeatConfirmed(const NetSeats::Binding &b);
// the mission started / is being taken down on this machine (src/yw.cpp, with the session flow's hooks)
void MissionStarted(NC_STACK_ypaworld *yw);
void MissionStopped(NC_STACK_ypaworld *yw);
void SessionEnd();
// the host, at a direct hit in a shared mission (projectile or machine gun): true = spared by the rule (the caller does
// not apply the damage). `shooter` is the unit the shot came from (a projectile: its launcher, may be gone: nullptr)
bool SpareHit(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *shooter, const NC_STACK_ypabact *victim, const KillCredit::Origin &o,
              uint8_t kind);
// counters for the diagnostics (hits spared, direct hits between players that did damage)
uint32_t Spared();
uint32_t PlayerHits();
// join baseline extension (src/join_run_net.h)
std::vector<uint8_t> JoinCapture(NC_STACK_ypaworld *yw);
bool JoinCheck(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
void JoinApply(NC_STACK_ypaworld *yw, const uint8_t *p, size_t n);
}

#endif
