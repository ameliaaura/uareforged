// The engine side of a co-op campaign's difficulty and player scaling, the enemy's memory of who hurt it and the
// enemy's line of fire (src/coop_difficulty_game.h; rules src/coop_difficulty.h).
#include "coop_difficulty_game.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "coop_manifest_net.h"
#include "coop_prefs.h"
#include "aituning.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "log.h"
#include "mg_sight.h"
#include "net_seats.h"
#include "net_shared.h"
#include "relations.h"
#include "shared_play.h"
#include "yparobo.h"
#include "yw.h"
#include "yw_net.h"

using CoopDifficulty::Options;

namespace CoopDifficultyGame
{
namespace
{

// the proof lines, counters and scans exist in test builds only (a release build prints and counts nothing of this)
#ifdef UA_TEST_HOOKS
constexpr bool kProof = true;
#else
constexpr bool kProof = false;
#endif

Options s_host;                 // the host's choice in this session
Options s_mission;              // the running mission's (fixed at its start)
bool s_inMission = false;
int32_t s_missionT0 = 0;        // the mission's game clock at its start
CoopDifficulty::FrameBudget s_lof;

// what the host's enemy did this mission (the test lines)
struct Plans
{
    // forces sent (the dock took the order) and their final requested energy, by kind; tries the dock refused; the
    // energy of the vehicles the docks really produced
    int defence = 0, robo = 0, conquer = 0, recon = 0, refused = 0, group = 0, reopen = 0;
    int64_t defenceSum = 0, roboSum = 0, conquerSum = 0, docked = 0;
    int reactions = 0, support = 0, notes = 0, lofChecks = 0, lofBlocked = 0, lofHeldShots = 0, lofPartial = 0, lofAnyway = 0,
        lofSkipped = 0, lofWorst = 0;
    uint64_t lofTicks = 0;     // the checks' time
    double gainExtra = 0.0;    // recharge added by the difficulty
    int64_t waitExtra = 0;     // ms of waits run down beyond the frame's
};
Plans s_plans;
// decision lines logged this mission, by kind (capped per kind: a busy mission repeats the same few)
enum LineKind { D_REACT, D_SIZE, D_FORCE, D_DEFENCE, D_GROUP, D_HOLD, D_CLEAR, D_PLAYERS, D_KINDS };
int s_lines[D_KINDS] = {0};
constexpr int kMaxLines = 25;
constexpr int kMaxPlayerLines = 80;   // what concerns the players' squads (a station hit by them, a defence against them)
#ifdef UA_TEST_HOOKS
int s_testSeats = 0;           // test aid "seats <n>": the player scale counts n seats (0: the real ones)
#endif

void Log(const std::string &s)
{
#ifdef UA_TEST_HOOKS
    printf("[DIFF] %s\n", s.c_str());
    fflush(stdout);
    ypa_log_out("[DIFF] %s\n", s.c_str());
#else
    (void)s;
#endif
}

bool Decision(int kind)   // one more decision line of this kind this mission? (never in a release build)
{
    return kProof && s_lines[kind]++ < (kind == D_PLAYERS ? kMaxPlayerLines : kMaxLines);
}

int PlayerOwner(NC_STACK_ypaworld *yw)
{
    return yw && yw->_userRobo ? yw->_userRobo->_owner : 1;
}

bool HostOn(NC_STACK_ypaworld *yw)
{
    return s_inMission && yw && g_netShared.Host();
}

// a unit of the players' side (their station's owner or a friend of it)
bool PlayersSide(NC_STACK_ypaworld *yw, int owner)
{
    const int players = PlayerOwner(yw);
    return owner > 0 && (owner == players || Relations::Friendly(owner, players));
}

// the attacker counts for the memory: a live unit of a side that is not the victim's friend (no missiles: their
// launcher is the attacker)
bool LiveFoe(const NC_STACK_ypabact *victim, const NC_STACK_ypabact *a)
{
    return a && a != victim && a->_gid && a->_owner && a->_bact_type != BACT_TYPES_MISSLE && a->_status != BACT_STATUS_DEAD &&
           a->_status != BACT_STATUS_CREATE && a->_status != BACT_STATUS_BEAM && !(a->_status_flg & BACT_STFLAG_DEATH1) &&
           !Relations::Friendly(victim->_owner, a->_owner);
}

// the remembered unit is still that live unit (its object not used again for another unit: the id is checked)
bool StillThere(NC_STACK_ypabact *const &ref, uint32_t id)
{
    return ref && ref->_gid == id && ref->_status != BACT_STATUS_DEAD && ref->_status != BACT_STATUS_CREATE &&
           ref->_status != BACT_STATUS_BEAM && !(ref->_status_flg & BACT_STFLAG_DEATH1);
}

// a unit that may turn to an attacker on its own: normal or idle, no station, gun or missile, not driven or leased,
// not fleeing, aggressive enough (an enemy: to keep a target; the players' side: to engage on its own)
bool MayReact(const NC_STACK_ypabact *u, int minAggr)
{
    return (u->_status == BACT_STATUS_NORMAL || u->_status == BACT_STATUS_IDLE) && u->_bact_type != BACT_TYPES_ROBO &&
           u->_bact_type != BACT_TYPES_GUN && u->_bact_type != BACT_TYPES_MISSLE && !(u->_oflags & BACT_OFLAG_USERINPT) &&
           !(u->_status_flg & BACT_STFLAG_ESCAPE) && !SharedPlay::TakenByOther(u) && u->_aggr >= minAggr;
}

void React(NC_STACK_ypabact *u, NC_STACK_ypabact *attacker, int64_t now, int minAggr, bool support)
{
    if ( !MayReact(u, minAggr) )
        return;
    u->_coopThreat.Decay(now);
    const float challenger = u->_coopThreat.ThreatOf(attacker->_gid);
    float current = 0.0f;
    if ( u->_secndTtype == BACT_TGT_TYPE_UNIT && u->_secndT.pbact )
    {
        // fighting someone already: that one stays unless the attacker's remembered threat is clearly larger
        NC_STACK_ypabact *cur = u->_secndT.pbact;
        if ( cur == attacker )
            return;
        current = u->_coopThreat.ThreatOf(cur->_gid);
        if ( !CoopDifficulty::TakesOver(challenger, current) )
            return;
    }
    else if ( u->_secndTtype != BACT_TGT_TYPE_NONE && u->_secndTtype != BACT_TGT_TYPE_CELL && u->_secndTtype != BACT_TGT_TYPE_FRMT )
        return;
    u->_secndT_cmdID = attacker->_commandID;
    setTarget_msg arg67;
    arg67.tgt_type = BACT_TGT_TYPE_UNIT;
    arg67.priority = 1;
    arg67.tgt.pbact = attacker;
    u->SetTarget(&arg67);
    if ( kProof )
        (support ? s_plans.support : s_plans.reactions)++;
    if ( Decision(D_REACT) )
        Log(fmt::sprintf("host: %s unit %u (owner %d, type %d) turns to attacker %u (owner %d, squad %u): remembered threat %.1f (the "
                         "one it fought %.1f)", support ? "the players'" : "enemy", u->_gid, (int)u->_owner, u->_bact_type, attacker->_gid,
                         (int)attacker->_owner, attacker->_commandID, challenger, current));
}

#ifdef UA_TEST_HOOKS
// UA_DIFF_TEST="<s>:<cmd>;..." on the host, seconds of mission time: "set <0|1|2>" (the lobby row's change, as if the
// host pressed it now), "resend" (the current manifest again to every playing guest), "stats" (the strength line now),
// "keep" (the shared station takes no damage from then on: equal windows for the strength lines), "raid" (every squad
// of the players attacks the nearest hostile station), "place <d>" (every squad of the players is put <d> units from
// the nearest hostile station, on the side of the players' station), "kill first" (the first squad of the players is
// destroyed), "seats <n>" (the player scale counts n seats from then on), "keep squads" (the players' squads take no
// damage from then on but from "kill first"), "merge first" (the first squad of the players joins the second one),
// "lof shadow" (every launch as before, the shots the check would hold counted), "lof off" (no barrel is ever held:
// the launches as before)
struct Step
{
    int at = 0;
    std::string cmd, arg;
    bool done = false;
};
std::vector<Step> s_steps;
bool s_stepsRead = false;
bool s_keep = false;
bool s_keepSquads = false;
bool s_lofOff = false;       // "lof off": no barrel is ever held (the launch as before), for the launch-rate comparison
bool s_lofShadow = false;    // "lof shadow": every launch as before, the barrels traced and what would be held counted
int s_launches[256] = {0};   // the hostile units' fight launches this mission, by weapon

// the launches by weapon as a line ("weapon id: count, ...")
std::string Launches()
{
    std::string t;
    int all = 0;
    for ( int w = 0; w < 256; w++ )
        if ( s_launches[w] )
        {
            t += fmt::sprintf("%s%d: %d", t.empty() ? "" : ", ", w, s_launches[w]);
            all += s_launches[w];
        }
    return fmt::sprintf("launches %d (by weapon %s)", all, t.empty() ? "none" : t.c_str());
}   // "keep squads": the players' squads take no damage but from "kill first"
int s_nextStats = 0;

void ReadSteps()
{
    s_stepsRead = true;
    const char *e = getenv("UA_DIFF_TEST");
    if ( !e )
        return;
    std::string all = std::string(e) + ";", item;
    for ( char ch : all )
    {
        if ( ch != ';' )
        {
            item += ch;
            continue;
        }
        const size_t colon = item.find(':');
        if ( colon != std::string::npos )
        {
            Step s;
            s.at = atoi(item.c_str());
            std::string c = item.substr(colon + 1);
            const size_t sp = c.find(' ');
            s.cmd = c.substr(0, sp);
            s.arg = sp == std::string::npos ? "" : c.substr(sp + 1);
            s_steps.push_back(s);
        }
        item.clear();
    }
}

// the hostile stations' forces now: stations, their energy, squads, units and the units' energy
std::string Strength(NC_STACK_ypaworld *yw)
{
    int stations = 0, squads = 0, units = 0;
    int64_t stationEnergy = 0, unitEnergy = 0;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        if ( r->_bact_type != BACT_TYPES_ROBO || r->_status == BACT_STATUS_DEAD || !HostileAI(yw, r->_owner) )
            continue;
        stations++;
        stationEnergy += r->_energy;
        for ( NC_STACK_ypabact *lead : r->_kidList )
        {
            if ( lead->_status == BACT_STATUS_DEAD || lead->_bact_type == BACT_TYPES_GUN )
                continue;
            squads++;
            units++;
            unitEnergy += lead->_energy;
            for ( NC_STACK_ypabact *m : lead->_kidList )
                if ( m->_status != BACT_STATUS_DEAD )
                {
                    units++;
                    unitEnergy += m->_energy;
                }
        }
    }
    return fmt::sprintf("%d stations (energy %lld), %d squads, %d units (energy %lld)", stations, (long long)stationEnergy, squads, units,
                        (long long)unitEnergy);
}

std::string PlansText()
{
    const Plans &p = s_plans;
    return fmt::sprintf("forces sent: defence %d (sum %lld), station attack %d (sum %lld), conquer %d (sum %lld), recon %d, "
                        "refused by the dock %d; docked %lld; group defences chosen %d (reopened %d); reactions %d (the players' "
                        "side %d) of %d hits noted; barrels: %d traced, %d blocked, %d over budget; shots held %d (tries), fired "
                        "with a barrel held %d, fired anyway after a hold %d; "
                        "recharge added %.0f, waits ahead %lld ms; line checks: at most %d in a frame, %.2f ms in all",
                        p.defence, (long long)p.defenceSum, p.robo, (long long)p.roboSum, p.conquer, (long long)p.conquerSum, p.recon,
                        p.refused, (long long)p.docked, p.group, p.reopen, p.reactions, p.support, p.notes, p.lofChecks, p.lofBlocked,
                        p.lofSkipped, p.lofHeldShots, p.lofPartial, p.lofAnyway, p.gainExtra, (long long)p.waitExtra, p.lofWorst,
                        p.lofTicks * 1000.0 / SDL_GetPerformanceFrequency());
}

// the nearest live hostile station to the players' station
NC_STACK_ypabact *NearestHostileStation(NC_STACK_ypaworld *yw, float *dist)
{
    NC_STACK_ypabact *home = yw->_userRobo, *best = nullptr;
    float bd = 1e30f;
    for ( NC_STACK_ypabact *r : yw->_unitsList )
        if ( home && r->_bact_type == BACT_TYPES_ROBO && r->_status != BACT_STATUS_DEAD && HostileAI(yw, r->_owner) )
        {
            const float d = (r->_position - home->_position).length();
            if ( d < bd )
            {
                bd = d;
                best = r;
            }
        }
    *dist = bd;
    return best;
}

void PutAt(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u, const vec3d &p)
{
    yw_130arg si;
    si.pos_x = p.x;
    si.pos_z = p.z;
    if ( !yw->GetSectorInfo(&si) )
        return;
    bact_arg80 a;
    a.pos = vec3d(p.x, si.pcell->height - 150.0, p.z);
    a.field_C = 0;
    u->SetPosition(&a);
}
#endif

} // namespace

// ---- the session ----
void SessionReset()
{
    // the host's last lobby choices (Normal and scaling on until it chose otherwise)
    s_host = Options();
    if ( CoopDifficulty::ValidLevel(CoopPrefs::Current().hostLevel) )
        s_host.level = (uint8_t)CoopPrefs::Current().hostLevel;
    if ( !CoopPrefs::Current().hostScaling )
        s_host.flags = (uint8_t)(s_host.flags & ~CoopDifficulty::kFlagScaling);
    s_mission = Options();
    s_inMission = false;
}

Options HostOptions()
{
    return s_host;
}

bool HostSet(int level, const char *why)
{
    if ( !g_netShared.Host() || !CoopDifficulty::ValidLevel(level) )
        return false;
    if ( s_inMission )
    {
        Log(fmt::sprintf("host: difficulty %s asked during the mission (%s): refused, the mission keeps %s", CoopDifficulty::Name(level), why,
                         CoopDifficulty::Name(s_mission.level)));
        return false;
    }
    if ( level == s_host.level )
        return false;
    s_host.level = (uint8_t)level;
    Log(fmt::sprintf("host: difficulty %s (%s)", CoopDifficulty::Name(level), why));
    return true;
}

bool HostSetScaling(bool on, const char *why)
{
    if ( !g_netShared.Host() || s_inMission )
        return false;
    const uint8_t want = on ? (uint8_t)(s_host.flags | CoopDifficulty::kFlagScaling) : (uint8_t)(s_host.flags & ~CoopDifficulty::kFlagScaling);
    if ( want == s_host.flags )
        return false;
    s_host.flags = want;
    Log(fmt::sprintf("host: enemy scaling by players %s (%s)", on ? "on" : "off", why));
    return true;
}

Options Shown()
{
    if ( s_inMission )
        return s_mission;
    if ( g_netShared.Guest() && CoopManifestNet::GuestHeldId() )
        return CoopManifestNet::GuestHeld().options;
    return s_host;
}

bool ShownKnown()
{
    if ( s_inMission || !g_netShared.Guest() )
        return true;
    // a guest: the held manifest's, and none while a newer one is announced and not yet held (pending)
    return CoopManifestNet::GuestHeldId() != 0 && !CoopManifestNet::GuestNewerAnnounced();
}

std::string LevelText(int level)
{
    static const int ids[CoopDifficulty::LEVEL_COUNT] = {Locale::ADV_DIFF_EASY, Locale::ADV_DIFF_NORMAL, Locale::ADV_DIFF_HARD};
    return Locale::Text::Advanced(ids[CoopDifficulty::ValidLevel(level) ? level : CoopDifficulty::NORMAL]);
}

int LobbySeats()
{
    // the enemy forces are scaled for the seats that play (in the lobby: the seats there, but for a seat that sits out
    // the host's campaign: it is not in the start, src/coop_manifest_net.h SitsOutShown)
    int seats = 0;
    for ( int i = 0; i < NetSeats::kSeats; i++ )
    {
        const NetSeats::Slot &s = g_netShared.table.slots[i];
        seats += s.Admitted() && !s.provisional && !CoopManifestNet::SitsOutShown(i);
    }
    return seats;
}

std::string ScalingText(bool on)
{
    return Locale::Text::Advanced(on ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF);
}

std::string LevelWords(int level)
{
    static const int ids[CoopDifficulty::LEVEL_COUNT] = {Locale::ADV_DIFF_DESC_EASY, Locale::ADV_DIFF_DESC_NORMAL, Locale::ADV_DIFF_DESC_HARD};
    return Locale::Text::Advanced(ids[CoopDifficulty::ValidLevel(level) ? level : CoopDifficulty::NORMAL]);
}

std::string ForcesWords(int seats, bool scaling)
{
    static const int ids[] = {Locale::ADV_FORCES_USUAL, Locale::ADV_FORCES_QUARTER, Locale::ADV_FORCES_HALF, Locale::ADV_FORCES_OFF};
    return Locale::Text::Advanced(ids[CoopDifficulty::ForcesFor(seats, scaling)]);
}

std::string Summary(const Options &o, int seats, bool seatsSteady)
{
    const std::string forces = o.Scaling() && !seatsSteady
                                   ? CoopDifficulty::SettingWords(Locale::Text::Advanced(Locale::ADV_SCALE_ROW),
                                                                  Locale::Text::Advanced(Locale::ADV_SCALE_SET_HOST), ScalingText(true))
                                   : ForcesWords(seats, o.Scaling());
    std::string t = Locale::Text::Advanced(Locale::ADV_DIFF_SUMMARY);
    const size_t a = t.find("%s");
    if ( a != std::string::npos )
        t.replace(a, 2, LevelText(o.level));
    const size_t b = t.find("%s", a == std::string::npos ? 0 : a + LevelText(o.level).size());
    if ( b != std::string::npos )
        t.replace(b, 2, forces);
    return t;
}

std::string PanelLine()
{
    if ( !g_netShared.Active() || !ShownKnown() )
        return std::string();
    return Summary(Shown(), LobbySeats());
}

std::string Description()
{
    if ( !g_netShared.Active() || !ShownKnown() )
        return std::string();
    const Options o = Shown();
    return LevelWords(o.level) + " " + ForcesWords(LobbySeats(), o.Scaling());
}

// ---- a mission ----
void MissionStart(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    s_inMission = true;
    s_plans = Plans();
    for ( int &n : s_lines )
        n = 0;
    s_lof = CoopDifficulty::FrameBudget();
    s_missionT0 = yw ? yw->_timeStamp : 0;
    if ( g_netShared.Host() )
    {
        // the setting of the manifest the starting seats were admitted with (the same one every guest holds); the host's
        // own choice only when no manifest could be built
        s_mission = CoopManifestNet::HostCurrent() ? CoopManifestNet::HostCurrentOptions() : s_host;
#ifdef UA_TEST_HOOKS
        s_testSeats = 0;
        Log(fmt::sprintf("host: the mission plays at %s (manifest %u; the host's choice %s), player scaling %s, %d seat(s) playing "
                         "(x%.2f); enemy set-up: %s", CoopDifficulty::Name(s_mission.level), CoopManifestNet::HostCurrent(),
                         CoopDifficulty::Name(s_host.level), s_mission.Scaling() ? "on" : "off", SeatsPlaying(), Scale(yw) / 1000.0,
                         Strength(yw)));
#endif
    }
    else
    {
        // display only: the manifest this guest holds (the one the host started the mission with, or a joiner's)
        s_mission = CoopManifestNet::GuestHeldId() ? CoopManifestNet::GuestHeld().options : Options();
        Log(fmt::sprintf("guest: the mission plays at %s (manifest %u), player scaling %s; shown only, the host runs the enemy",
                         CoopDifficulty::Name(s_mission.level), CoopManifestNet::GuestHeldId(), s_mission.Scaling() ? "on" : "off"));
    }
#ifdef UA_TEST_HOOKS
    if ( !s_stepsRead )
        ReadSteps();
    for ( Step &s : s_steps )
        s.done = false;
    s_nextStats = 10;
    s_keep = false;
    s_keepSquads = false;
    s_lofOff = false;
    s_lofShadow = false;
    for ( int &n : s_launches )
        n = 0;
#endif
}

void MissionStop(NC_STACK_ypaworld *yw)
{
    if ( !s_inMission )
        return;
#ifdef UA_TEST_HOOKS
    if ( g_netShared.Host() && yw )
        Log(fmt::sprintf("host: mission over at %s: %s; %s", CoopDifficulty::Name(s_mission.level), PlansText(), Strength(yw)));
    else
        Log(fmt::sprintf("guest: mission over; it played at %s (shown only)", CoopDifficulty::Name(s_mission.level)));
#else
    (void)yw;
#endif
    s_inMission = false;
}

bool InMission()
{
    return s_inMission;
}

Options Mission()
{
    return s_mission;
}

// ---- the host's enemy ----
bool HostileAI(NC_STACK_ypaworld *yw, int owner)
{
    if ( !HostOn(yw) || owner <= 0 )
        return false;
    return !PlayersSide(yw, owner);
}

int SeatsPlaying()
{
#ifdef UA_TEST_HOOKS
    if ( s_testSeats > 0 )
        return s_testSeats;
#endif
    int n = 0;
    for ( const NetSeats::Slot &s : g_netShared.table.slots )
        n += s.Counted() && (s.state == NetSeats::LOADING || s.state == NetSeats::MISSION || s.state == NetSeats::ENDING);
    return n;
}

int Scale(NC_STACK_ypaworld *yw)
{
    if ( !HostOn(yw) )
        return 1000;
    return CoopDifficulty::PlayerScale(SeatsPlaying(), s_mission.Scaling());
}

float StationGain(NC_STACK_ypaworld *yw, int owner, float recharge)
{
    if ( !HostileAI(yw, owner) )
        return recharge;
    const float v = CoopDifficulty::Gain(recharge, s_mission.level);
    if ( kProof )
        s_plans.gainExtra += v - recharge;
    return v;
}

int WaitStep(NC_STACK_ypaworld *yw, int owner, int frameMs, int *carry)
{
    if ( !HostileAI(yw, owner) )
        return frameMs;
    const int step = CoopDifficulty::WaitStep(frameMs, s_mission.level, carry);
    if ( kProof )
        s_plans.waitExtra += step - frameMs;
    return step;
}

int DefenceForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, NC_STACK_ypabact *squad, int old, bool gunTarget)
{
    if ( !HostileAI(yw, robo->_owner) || gunTarget || !squad )
        return old;
    // the squad's energy summed wide (the commander's own sum is 32-bit)
    int64_t sum = 0;
    if ( squad->_status != BACT_STATUS_DEAD )
        sum += squad->_energy;
    for ( NC_STACK_ypabact *m : squad->_kidList )
        if ( m->_status != BACT_STATUS_DEAD )
            sum += m->_energy;
    const int k = Scale(yw);
    const int v = CoopDifficulty::DefenceBudget(sum, s_mission.level, k, AITune::g.ForceDefenseFloor);
    if ( v != old && Decision(D_SIZE) )
        Log(fmt::sprintf("host: station %d defence against a squad of %lld: %d (%s x%.2f; before %d)", (int)robo->_owner, (long long)sum, v,
                         CoopDifficulty::Name(s_mission.level), k / 1000.0, old));
    return v;
}

int RoboForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int old)
{
    if ( !HostileAI(yw, robo->_owner) )
        return old;
    const int k = Scale(yw);
    const int v = CoopDifficulty::ScaledForce(old, k);
    if ( v != old && Decision(D_SIZE) )
        Log(fmt::sprintf("host: station %d attack on a station: %d (x%.2f of %d)", (int)robo->_owner, v, k / 1000.0, old));
    return v;
}

int ConquerForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int old)
{
    if ( !HostileAI(yw, robo->_owner) )
        return old;
    const int k = Scale(yw);
    const int v = CoopDifficulty::ScaledForce(old, k);
    if ( v != old && Decision(D_SIZE) )
        Log(fmt::sprintf("host: station %d conquer: %d (x%.2f of %d; the dock's minimum still applies)", (int)robo->_owner, v, k / 1000.0,
                         old));
    return v;
}

void NoteHit(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim, NC_STACK_ypabact *attacker, int damage)
{
    if ( damage <= 0 || !HostOn(yw) || victim->_energy <= 0 || victim->_status == BACT_STATUS_DEAD ||
         victim->_bact_type == BACT_TYPES_MISSLE || !LiveFoe(victim, attacker) )
        return;
    const bool hostile = HostileAI(yw, victim->_owner);
    // the players' side: their units that nobody drives support each other at the players' engage threshold (their
    // station and guns are left to the players)
    const bool players = !hostile && PlayersSide(yw, victim->_owner) && victim->_bact_type != BACT_TYPES_ROBO &&
                         victim->_bact_type != BACT_TYPES_GUN;
    if ( !hostile && !players )
        return;
    const int64_t now = yw->_timeStamp;
    if ( kProof )
        s_plans.notes++;
    if ( victim->_bact_type == BACT_TYPES_ROBO )
    {
        // a station remembers which group hurts it (stations and guns as attackers carry no group: never sent against)
        const bool group = attacker->_bact_type != BACT_TYPES_ROBO && attacker->_bact_type != BACT_TYPES_GUN;
        victim->_coopThreat.Add(attacker, attacker->_gid, group ? attacker->_commandID : 0,
                                CoopDifficulty::HitThreat(damage, victim->_energy_max, true), now);
        if ( PlayersSide(yw, attacker->_owner) && Decision(D_PLAYERS) )
            Log(fmt::sprintf("host: station %d hit by the players' unit %u (squad %u) for %d: remembered threat %.1f", (int)victim->_owner,
                             attacker->_gid, attacker->_commandID, damage, victim->_coopThreat.ThreatOf(attacker->_gid)));
        return;
    }
    if ( victim->_bact_type == BACT_TYPES_GUN )
        return;
    const int minAggr = hostile ? AITune::g.AggrKeepPrimary : AITune::g.AggrEngageSecondary;
    const float t = CoopDifficulty::HitThreat(damage, victim->_energy_max, false);
    victim->_coopThreat.Add(attacker, attacker->_gid, attacker->_commandID, t, now);
    // the victim's squad: half of it for the leader and every other member; the victim and its leader may turn to the
    // attacker (the members follow their leader's fight as they always do)
    NC_STACK_ypabact *lead = victim->IsParentMyRobo() ? victim : victim->_parent;
    if ( lead && lead != victim && lead->_bact_type != BACT_TYPES_ROBO && lead->_owner == victim->_owner )
    {
        lead->_coopThreat.Add(attacker, attacker->_gid, attacker->_commandID, t * 0.5f, now);
        React(lead, attacker, now, minAggr, players);
    }
    if ( lead && lead->_bact_type != BACT_TYPES_ROBO )
        for ( NC_STACK_ypabact *m : lead->_kidList )
            if ( m != victim && m->_owner == victim->_owner && m->_status != BACT_STATUS_DEAD )
                m->_coopThreat.Add(attacker, attacker->_gid, attacker->_commandID, t * 0.5f, now);
    React(victim, attacker, now, minAggr, players);
}

Pick GroupDefence(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, bool (*defended)(NC_STACK_yparobo *, uint32_t), bool fresh)
{
    Pick p;
    if ( !HostileAI(yw, robo->_owner) || robo->_coopThreat.Empty() )
    {
        robo->_coopPickScore = -1;
        robo->_coopPickCmd = 0;
        return p;
    }
    const int64_t now = yw->_timeStamp;
    if ( !fresh && !CoopDifficulty::ScanDue(now, robo->_coopScanAt) )
    {
        // between scans: the last answer (its squad checked again when it is used for a dispatch)
        p.score = robo->_coopPickScore;
        p.cmd = robo->_coopPickCmd;
        p.cellX = robo->_coopPickX;
        p.cellY = robo->_coopPickY;
        p.adjacent = robo->_coopPickAdj;
        return p;
    }
    robo->_coopScanAt = now;   // every scan is stamped, also one that finds nothing
    CoopDifficulty::Memory<NC_STACK_ypabact *> &m = robo->_coopThreat;
    m.Decay(now);
    m.Prune(StillThere);
    // each remembered attacker's squad as it is now (a regrouped unit counts for its new squad)
    for ( auto &sl : m.slot )
        if ( sl.id && sl.squad && sl.ref )
            sl.squad = sl.ref->_commandID;
    const CoopDifficulty::GroupPick g = CoopDifficulty::PickGroup(m, [&](uint32_t sq) { return defended(robo, sq); }, robo->_coopGroupCmd);
    if ( g.slot >= 0 )
    {
        NC_STACK_ypabact *who = m.slot[g.slot].ref;
        p.score = g.score;
        p.cmd = g.squad;
        p.cellX = who->_cellId.x;
        p.cellY = who->_cellId.y;
        const Common::Point d = robo->_cellId.AbsDistance(who->_cellId);
        p.adjacent = d.x <= 2 && d.y <= 2;
    }
    robo->_coopPickScore = p.score;
    robo->_coopPickCmd = p.cmd;
    robo->_coopPickX = p.cellX;
    robo->_coopPickY = p.cellY;
    robo->_coopPickAdj = p.adjacent;
    return p;
}

bool ReopenDue(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int64_t last)
{
    return HostileAI(yw, robo->_owner) && !robo->_coopThreat.Empty() && CoopDifficulty::ReopenDue(yw->_timeStamp, last);
}

const char *WhyNot(NC_STACK_yparobo *robo, bool (*defended)(NC_STACK_yparobo *, uint32_t), uint32_t cmd)
{
    if ( defended(robo, cmd) )
        return "drops its choice (one of its own squads already fights it) of";
    bool there = false, enough = false;
    for ( const auto &sl : robo->_coopThreat.slot )
        if ( sl.id && sl.squad == cmd )
        {
            there = true;
            enough = enough || sl.threat >= CoopDifficulty::kReactMin;
        }
    if ( !there )
        return "drops its choice (its attackers are gone or in another squad now) of";
    if ( !enough )
        return "drops its choice (it hurts the station too little now) of";
    return "drops its choice (another group now hurts it clearly more) of";
}

uint32_t GroupAtDispatch(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, bool (*defended)(NC_STACK_yparobo *, uint32_t), uint32_t cmd)
{
    if ( !HostileAI(yw, robo->_owner) )
        return cmd;
    // afresh: does the chosen group still hurt the station (a live remembered attacker in that squad, at least the
    // reaction threshold) and is it still undefended? Else the best other group, or none
    const Pick p = GroupDefence(yw, robo, defended, true);
    for ( const auto &sl : robo->_coopThreat.slot )
        if ( sl.id && sl.squad == cmd && sl.threat >= CoopDifficulty::kReactMin && !defended(robo, cmd) )
            return cmd;
    if ( kProof )
        NoteGroup(yw, robo, WhyNot(robo, defended, cmd), cmd, 0);
    const uint32_t now = p.score > 0 ? p.cmd : 0;
    NoteGroup(yw, robo, now ? "the group it chose no longer qualifies at the dispatch: sent against" : "the group it chose no longer "
                              "qualifies at the dispatch and no other does: nothing sent", now, p.score, cmd);
    return now;
}

bool ShotChecked(NC_STACK_ypaworld *yw, NC_STACK_ypabact *shooter, int weaponFlags)
{
#ifdef UA_TEST_HOOKS
    if ( s_lofOff )
        return false;
#endif
    return HostileAI(yw, shooter->_owner) && shooter->_weapon != -1 && CoopDifficulty::StraightWeapon(weaponFlags) &&
           !shooter->getBACT_inputting() && !SharedPlay::TakenByOther(shooter);
}

bool BarrelBlocked(NC_STACK_ypaworld *yw, NC_STACK_ypabact *shooter, NC_STACK_ypabact *target, const vec3d &muzzle, const vec3d &dir)
{
    const double dl = dir.length();
    if ( !target || dl < 1e-6 )
        return false;
    const float ahead = CoopDifficulty::AheadFor((float)(target->_position - muzzle).length(), target->_radius);
    if ( ahead < 1.0f )
        return false;
    if ( !s_lof.Take(yw->_framesElapsed) )
    {
        if ( kProof )
            s_plans.lofSkipped++;
        return false;   // the frame's traces are used up: as before
    }
#ifdef UA_TEST_HOOKS
    if ( s_lof.used > s_plans.lofWorst )
        s_plans.lofWorst = s_lof.used;
    const uint64_t t0 = SDL_GetPerformanceCounter();
#endif
    // straight ahead of this barrel's muzzle along the shot's own direction, a short way only (forward: a muzzle inside
    // scenery is not judged)
    float at = 0.0f;
    const bool blocked = yw->SceneryTrace(muzzle, muzzle + dir * (ahead / dl), &at) && at < ahead;
#ifdef UA_TEST_HOOKS
    s_plans.lofTicks += SDL_GetPerformanceCounter() - t0;
    s_plans.lofChecks++;
    s_plans.lofBlocked += blocked;
#endif
    if ( blocked && Decision(D_HOLD) )
        Log(fmt::sprintf("host: unit %u (owner %d, type %d), a barrel at %u: scenery %.0f ahead of its muzzle (within %.0f)", shooter->_gid,
                         (int)shooter->_owner, shooter->_bact_type, target->_gid, at, ahead));
    return blocked;
}

bool HoldShot(NC_STACK_ypaworld *yw, NC_STACK_ypabact *shooter, uint32_t *held, int barrels)
{
#ifdef UA_TEST_HOOKS
    if ( s_lofShadow )
    {
        // as before: every barrel fires; the shots this check would hold whole (every barrel blocked) or in part
        if ( *held && *held == CoopDifficulty::AllBarrels(barrels) )
            s_plans.lofHeldShots++;
        else if ( *held )
            s_plans.lofPartial++;
        *held = 0;
        return false;
    }
#endif
    const bool all = *held && *held == CoopDifficulty::AllBarrels(barrels);
    const bool wasHeld = shooter->_lofHeldSince != 0;
    if ( CoopDifficulty::HoldShot(*held, barrels, yw->_timeStamp, &shooter->_lofHeldSince) )
    {
        if ( kProof )
            s_plans.lofHeldShots++;
        return true;
    }
    if ( all )
    {
        // held for kHoldMs: it fires anyway, every barrel
        *held = 0;
        if ( kProof )
            s_plans.lofAnyway++;
        if ( Decision(D_CLEAR) )
            Log(fmt::sprintf("host: unit %u (owner %d, type %d) fires anyway after a %lld ms hold", shooter->_gid, (int)shooter->_owner,
                             shooter->_bact_type, (long long)CoopDifficulty::kHoldMs));
    }
    else if ( *held && kProof )
        s_plans.lofPartial++;
    (void)wasHeld;
    return false;
}

void NoteLaunch(NC_STACK_ypaworld *yw, NC_STACK_ypabact *shooter, int weapon)
{
#ifdef UA_TEST_HOOKS
    if ( HostileAI(yw, shooter->_owner) && weapon >= 0 && weapon < (int)(sizeof(s_launches) / sizeof(s_launches[0])) )
        s_launches[weapon]++;
#else
    (void)yw, (void)shooter, (void)weapon;
#endif
}

// ---- test lines ----
void NoteForce(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int job, int energy, uint32_t targetSquad, bool sent)
{
#ifdef UA_TEST_HOOKS
    if ( !HostileAI(yw, robo->_owner) )
        return;
    const bool defence = job >= 2 && job <= 4;
    const bool chosen = defence && targetSquad && targetSquad == robo->_coopGroupCmd;
    if ( !sent )
    {
        s_plans.refused++;
        if ( chosen && Decision(D_GROUP) )
            Log(fmt::sprintf("host: station %d could not send its defence against group %u, the group it chose as hurting it most: the "
                             "dock has no vehicle for it now", (int)robo->_owner, targetSquad));
        return;
    }
    const char *kind = "recon";
    switch ( job )
    {
    case 1:
        s_plans.robo++;
        s_plans.roboSum += energy;
        kind = "station attack";
        break;
    case 2:
    case 3:
    case 4:
        s_plans.defence++;
        s_plans.defenceSum += energy;
        kind = "defence";
        break;
    case 6:
        s_plans.conquer++;
        s_plans.conquerSum += energy;
        kind = "conquer";
        break;
    default:
        s_plans.recon++;
        break;
    }
    if ( defence )
    {
        if ( (chosen || PlayersSide(yw, (int)(targetSquad >> 24))) ? Decision(D_PLAYERS) : Decision(D_DEFENCE) )
            Log(fmt::sprintf("host: station %d sends a defence force of %d against group %u%s (%s, %d seat(s) playing)", (int)robo->_owner,
                             energy, targetSquad, chosen ? ", the group it chose as hurting it most" : "",
                             CoopDifficulty::Name(s_mission.level), SeatsPlaying()));
    }
    else if ( Decision(D_FORCE) )
        Log(fmt::sprintf("host: station %d sends a %s force of %d (final request; %s, %d seat(s) playing)", (int)robo->_owner, kind, energy,
                         CoopDifficulty::Name(s_mission.level), SeatsPlaying()));
#else
    (void)yw, (void)robo, (void)job, (void)energy, (void)targetSquad, (void)sent;
#endif
}

void NoteDocked(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int energy)
{
#ifdef UA_TEST_HOOKS
    if ( HostileAI(yw, robo->_owner) )
        s_plans.docked += energy;
#else
    (void)yw, (void)robo, (void)energy;
#endif
}

void NoteGroup(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const char *what, uint32_t cmd, int score, uint32_t other)
{
#ifdef UA_TEST_HOOKS
    if ( !HostileAI(yw, robo->_owner) )
        return;
    if ( !strncmp(what, "chooses", 7) )
        s_plans.group++;
    else if ( !strncmp(what, "looks again", 11) )
        s_plans.reopen++;
    if ( Decision(D_GROUP) )
        Log(fmt::sprintf("host: station %d %s group %u (score %d%s; %s)", (int)robo->_owner, what, cmd, score,
                         other ? fmt::sprintf(", before: group %u", other) : std::string(), CoopDifficulty::Name(s_mission.level)));
#else
    (void)yw, (void)robo, (void)what, (void)cmd, (void)score, (void)other;
#endif
}

#ifdef UA_TEST_HOOKS
bool TestKeepStation(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim, int energy)
{
    if ( !HostOn(yw) )
        return false;
    if ( s_keep && victim == yw->_userRobo )
        return true;
    return s_keepSquads && energy > -5000000 && victim->_bact_type != BACT_TYPES_ROBO && PlayersSide(yw, victim->_owner);
}
#endif

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !HostOn(yw) )
        return;
#ifdef UA_TEST_HOOKS
    const int secs = (yw->_timeStamp - s_missionT0) / 1000;
    if ( secs >= s_nextStats )
    {
        s_nextStats = secs + 10;
        Log(fmt::sprintf("host: at %d s, %s, %d seat(s) playing (x%.2f): %s; %s; %s", secs, CoopDifficulty::Name(s_mission.level),
                         SeatsPlaying(), Scale(yw) / 1000.0, Strength(yw), PlansText(), Launches()));
    }
    for ( Step &s : s_steps )
    {
        if ( s.done || secs < s.at )
            continue;
        s.done = true;
        NC_STACK_ypabact *home = yw->_userRobo;
        if ( s.cmd == "set" )
        {
            HostSet(atoi(s.arg.c_str()), "test aid: the lobby row's change during the mission");
            Log(fmt::sprintf("host: after the change asked during the mission: the mission plays at %s, the host's choice is %s",
                             CoopDifficulty::Name(s_mission.level), CoopDifficulty::Name(s_host.level)));
        }
        else if ( s.cmd == "resend" )
            Log(fmt::sprintf("host: test aid: the current manifest again to %d playing guest(s)", CoopManifestNet::TestResendPlaying(yw)));
        else if ( s.cmd == "seats" )
        {
            s_testSeats = atoi(s.arg.c_str());
            Log(fmt::sprintf("host: test aid: the player scale counts %d seat(s) from now on (x%.2f)", SeatsPlaying(), Scale(yw) / 1000.0));
        }
        else if ( s.cmd == "raid" || s.cmd == "place" )
        {
            float bd = 0.0f;
            NC_STACK_ypabact *best = NearestHostileStation(yw, &bd);
            const float d = (float)atof(s.arg.c_str());
            int n = 0;
            if ( best && home )
            {
                vec3d dir = home->_position - best->_position;
                dir.y = 0.0;
                const double l = dir.length();
                dir = l > 1.0 ? dir / l : vec3d(1.0, 0.0, 0.0);
                for ( NC_STACK_ypabact *lead : home->_kidList )
                {
                    if ( lead->_bact_type == BACT_TYPES_GUN || lead->_status == BACT_STATUS_DEAD || SharedPlay::TakenByOther(lead) )
                        continue;
                    if ( s.cmd == "place" )
                    {
                        // side by side across the line to the station, the members beside their leader
                        const vec3d side(-dir.z, 0.0, dir.x);
                        const vec3d at = best->_position + dir * d + side * ((n - 1) * 400.0);
                        PutAt(yw, lead, at);
                        int k = 0;
                        for ( NC_STACK_ypabact *mb : lead->_kidList )
                            PutAt(yw, mb, at + dir * (120.0 * (++k)));
                    }
                    setTarget_msg m;
                    m.tgt_type = BACT_TGT_TYPE_UNIT;
                    m.priority = 0;
                    m.tgt.pbact = best;
                    lead->SetTarget(&m);
                    Log(fmt::sprintf("host: test aid: the players' squad %u (%d unit(s)) attacks station %u (owner %d)%s", lead->_commandID,
                                     1 + (int)lead->_kidList.size(), best->_gid, (int)best->_owner,
                                     s.cmd == "place" ? fmt::sprintf(", put %.0f from it", d).c_str() : ""));
                    n++;
                }
            }
            Log(fmt::sprintf("host: test aid: %d squad(s) of the players attack station %u (owner %d, %.0f away)", n, best ? best->_gid : 0,
                             best ? (int)best->_owner : 0, bd));
        }
        else if ( s.cmd == "merge" && home )
        {
            // the first squad of the players joins the second one whole (as the squad list's drag of its leader does)
            NC_STACK_ypabact *first = nullptr, *second = nullptr;
            for ( NC_STACK_ypabact *lead : home->_kidList )
                if ( lead->_bact_type != BACT_TYPES_GUN && lead->_status != BACT_STATUS_DEAD )
                {
                    if ( !first )
                        first = lead;
                    else if ( !second )
                        second = lead;
                }
            if ( first && second )
            {
                const uint32_t from = first->_commandID, to = second->_commandID;
                bact_arg109 a;
                a.field_0 = 1;
                a.field_4 = second;
                first->ReorganizeGroup(&a);
                Log(fmt::sprintf("host: test aid: the players' squad %u joins squad %u (unit %u is now in squad %u)", from, to, first->_gid,
                                 first->_commandID));
            }
        }
        else if ( s.cmd == "kill" && home )
        {
            // the first squad of the players is destroyed (as by enemy fire), the others keep fighting
            for ( NC_STACK_ypabact *lead : home->_kidList )
            {
                if ( lead->_bact_type == BACT_TYPES_GUN || lead->_status == BACT_STATUS_DEAD )
                    continue;
                const uint32_t cmd = lead->_commandID;
                std::vector<NC_STACK_ypabact *> all(lead->_kidList.begin(), lead->_kidList.end());
                all.push_back(lead);
                for ( NC_STACK_ypabact *u : all )
                {
                    bact_arg84 a;
                    a.energy = -10000000;
                    a.unit = nullptr;
                    u->ModifyEnergy(&a);
                }
                Log(fmt::sprintf("host: test aid: the players' squad %u (%d unit(s)) is destroyed", cmd, (int)all.size()));
                break;
            }
        }
        else if ( s.cmd == "lof" )
        {
            s_lofOff = s.arg == "off";
            s_lofShadow = s.arg == "shadow";
            Log(fmt::sprintf("host: test aid: the line-of-fire check is %s", s_lofOff ? "off (every launch as before)"
                             : s_lofShadow ? "a shadow (every launch as before; what it would hold is counted)" : "on"));
        }
        else if ( s.cmd == "keep" )
        {
            if ( s.arg == "squads" )
                s_keepSquads = true;
            else
                s_keep = true;
            Log(fmt::sprintf("host: test aid: %s no damage from now on", s.arg == "squads" ? "the players' squads take" : "the shared station takes"));
        }
        else if ( s.cmd == "stats" )
            Log(fmt::sprintf("host: at %d s: %s; %s", secs, Strength(yw), PlansText()));
    }
#endif
}

} // namespace CoopDifficultyGame
