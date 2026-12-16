// 2026-12-03: adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: crediting the driver of the
// killer, leaving out the units that die with their station, and sending the host's history with the kill split so
// every machine's debriefing counts the same kills up as the replay runs. See src/kill_credit.h for what is different.
// 2026-12-04: the roster per mission, rows by participant, the guest's presentation key, the wall-clock wait, the
// host's end time, the cursor replay and the rows' own heading.
//
// The engine's side of the kill tally and of the shared debriefing (src/kill_credit_hooks.h, src/coop_report_net.h).
#include "coop_diag.h"
#include "kill_credit_hooks.h"
#include "coop_save_net.h"
#include "coop_awards.h"
#include "coop_difficulty_game.h"
#include "coop_prefs.h"
#include "coop_tactical.h"
#include "text_wrap.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "coop_report.h"
#include "coop_report_net.h"
#include "coop_report_text.h"
#include "fmtlib/printf.h"
#include "font.h"
#include "memstream.h"
#include "net_shared.h"
#include "relations.h"
#include "shared_play.h"
#include "yw.h"
#include "yw_net.h"
#include "ypabact.h"

namespace
{
// The owner's switch: hide the 1998 "Kills/Player" column (and its title) while a shared report is shown. Off: the
// column stays as it always was (it is the profile score's count of the host's own viewer kills, never changed).
const bool kHideLegacyKillsColumn = false;

// ---- the tally of this mission (host) ----
KillCredit::Tally s_tally;
bool s_active = false;          // this machine hosts a shared session in this mission: the tally is live
uint8_t s_stationOwner = 1;
uint32_t s_level = 0;
uint32_t s_mission = 0;
uint32_t s_endTick = 0;         // the host's game time of its last simulated frame (the mission's end time)
KillCredit::ShotScope *s_shot = nullptr;
KillCredit::LethalScope *s_lethal = nullptr;
int s_cascade = 0;

// ---- the roster: who took part (session-wide, by participant) ----
struct Person
{
    uint8_t slot = KillCredit::kNoSlot;
    std::string name;
    bool present = false;
};
std::map<uint32_t, Person> s_roster;
bool s_rosterFromAdapter = false;   // the session's registry gives it (CoopReportNet::NoteParticipant): no own polling
// the default roster until the registry is wired: the shared session's seats, polled on the host
struct SeatSeen
{
    bool occupied = false;
    std::string name;
    uint32_t participant = 0;
};
SeatSeen s_seats[KillCredit::kSlots];
uint32_t s_nextParticipant = 1;
int32_t s_lastPoll = 0;
bool s_polled = false;            // (no poll yet in this mission)

// ---- the adapter's resolvers ----
int DefaultLeaseSlot(const NC_STACK_ypabact *u)
{
    if ( !SharedPlay::DrivenByGuest(u) )
        return -1;
    for ( int s = 1; s < KillCredit::kSlots; s++ )   // today's one lease: the (first) guest in the session
        if ( s_seats[s].occupied )
            return s;
    return 1;
}
uint32_t DefaultParticipant(int slot)
{
    return slot >= 0 && slot < KillCredit::kSlots && s_seats[slot].occupied ? s_seats[slot].participant : 0;
}
CoopReportNet::LeaseSlotFn s_leaseSlot = DefaultLeaseSlot;
CoopReportNet::ParticipantFn s_participant = DefaultParticipant;

// ---- reports ----
CoopReport::Report s_frozen;          // host: frozen at the mission's end (EncodeOnHost)
bool s_haveFrozen = false;
CoopReport::Presentation s_present;   // guest: the key of the debriefing's report, the one staged

// ---- the debriefing ----
CoopReport::Report s_shown;
bool s_showing = false;
int s_shownKind = 0;                  // 1 summary, 2 full
CoopReport::ReplayCursor s_cursor;    // the shown report's history, read with a cursor (src/yw_brif.cpp)
std::vector<uint8_t> s_replayBytes;
bool s_replayOwn = false;             // the replay reads s_replayBytes (else this machine's own history)
CoopReport::Wait s_wait;
std::vector<CoopAwards::Award> s_awards;   // the shown report's awards (chosen when it is shown)
int s_awardPageLogged = -1;                 // the awards turn last written to the log (src/coop_awards.h PageAt)
uint32_t s_awardsFrom = 0;                  // when the awards were first drawn (their turns start there)
bool s_awardsDrawn = false;                 // ... and whether they have been yet
bool s_closeDeferred = false;     // the player asked to leave while the totals were awaited
bool s_closeDue = false;          // ... and that leave is due now (the shell takes it as the player's Esc)
uint32_t s_shownWall = 0;         // when the shown report came (a deferred close lets it show a moment)
KillCredit::ReplayCount s_replay;
bool s_testIn = false;                // UA_KILL_REPORT_IN: a report is expected from a file

bool HostsShared(NC_STACK_ypaworld *yw)
{
    return yw && yw->_isNetGame && yw->NetIsShared() && !yw->NetIsSharedGuest() && yw->_userRobo;
}

std::string DefaultName(int slot)
{
    if ( slot == 0 )
        return CoopText::Advanced(CoopText::PLAYER_HOST);
    return fmt::sprintf(CoopText::Advanced(CoopText::PLAYER_N), slot + 1);   // the session's seat number
}

// a participant of the session: kept in the roster and, during a mission, in its tally
void NoteRoster(uint32_t participant, int slot, const std::string &name, bool present)
{
    if ( participant == 0 )
        return;
    Person &p = s_roster[participant];
    if ( slot >= 0 && slot < KillCredit::kSlots )
        p.slot = (uint8_t)slot;
    if ( !name.empty() )
        p.name = CoopReport::CleanName(name);
    p.present = present;
    if ( s_active )
        s_tally.NoteParticipant(participant, p.slot, p.name, present);
}

// the default roster: who sits in the shared session's seats now (seat n = slot n - 1; the host is seat 1). A seat
// taken by someone new is a new participant; a callsign that left this mission and comes back (in any seat) is the
// same participant again, until the session's registry gives real participant numbers.
void PollSeats()
{
    if ( s_rosterFromAdapter )
        return;
    for ( int slot = 0; slot < KillCredit::kSlots; slot++ )
    {
        const int st = slot + 1;
        const NetShared::Seat &se = g_netShared.seats[st];
        const bool me = st == g_netShared.mySeat;
        const bool occupied = me || (!se.name.empty() && !se.gone);
        SeatSeen &was = s_seats[slot];
        if ( occupied && (!was.occupied || was.name != se.name) )
        {
            if ( was.occupied )
                NoteRoster(was.participant, slot, was.name, false);
            uint32_t id = 0;
            for ( const auto &r : s_roster )
                if ( !r.second.present && !se.name.empty() && r.second.name == CoopReport::CleanName(se.name) )
                    id = r.first;
            if ( !id )
                id = s_nextParticipant++;
            was.occupied = true;
            was.name = se.name;
            was.participant = id;
            NoteRoster(id, slot, se.name, true);
        }
        else if ( !occupied && was.occupied )
        {
            NoteRoster(was.participant, slot, was.name, false);
            was = SeatSeen();
        }
    }
}

void ResetDefaultRoster()
{
    if ( s_rosterFromAdapter )
        return;
    s_roster.clear();
    for ( SeatSeen &s : s_seats )
        s = SeatSeen();
    s_nextParticipant = 1;
    s_polled = false;
}

void Activate(NC_STACK_ypaworld *yw)
{
    if ( s_active )
        return;
    s_active = true;
    s_stationOwner = (uint8_t)yw->_userRobo->_owner;
    s_level = (uint32_t)yw->_levelInfo.LevelID;
    s_endTick = (uint32_t)yw->_timeStamp;
    PollSeats();
    // this mission's rows: everyone in the session now (a participant who left before it is not in it)
    for ( const auto &r : s_roster )
        if ( r.second.present )
            s_tally.NoteParticipant(r.first, r.second.slot, r.second.name, true);
    printf("[KILLS] tally on: level %u, station owner %d, %zu participant(s)\n", s_level, (int)s_stationOwner,
           s_tally.Rows().size());
    fflush(stdout);
}

bool DrivenByParticipant(const NC_STACK_ypabact *u, uint8_t *slot, uint32_t *participant)
{
    if ( u->_bact_type == BACT_TYPES_ROBO )
        return false;
    const int ls = s_leaseSlot(u);
    if ( ls >= 1 && ls < KillCredit::kSlots && s_participant(ls) )
    {
        *slot = (uint8_t)ls;
        *participant = s_participant(ls);
        return true;
    }
    // the host's own vehicle (a vehicle being destroyed keeps its viewer flag through Die)
    if ( (u->_oflags & (BACT_OFLAG_USERINPT | BACT_OFLAG_VIEWER)) && (int)u->_owner == (int)s_stationOwner && s_participant(0) )
    {
        *slot = 0;
        *participant = s_participant(0);
        return true;
    }
    return false;
}

std::array<CoopReport::OwnerStats, 8> StatsOf(const std::array<World::TPlayerStatus, World::CVFractionsCount> &g)
{
    std::array<CoopReport::OwnerStats, 8> s;
    for ( size_t i = 0; i < 8 && i < g.size(); i++ )
    {
        const World::TPlayerStatus &p = g[i];
        const int32_t v[7] = {p.DestroyedUnits, p.DestroyedByUser, p.ElapsedTime, p.SectorsTaked, p.Score, p.Power, p.Upgrades};
        for ( int k = 0; k < 7; k++ )
            s[i].v[k] = v[k];
    }
    return s;
}

CoopReport::Report BuildHost(NC_STACK_ypaworld *yw, uint32_t endTick, bool summary)
{
    Common::BlocksStream::Reader rd = yw->_history.GetReader();
    const Common::ByteArray h = rd.Read(yw->_history.Size());
    return CoopReport::Build(s_tally, h.data(), h.size(), StatsOf(yw->_gameplayStats), s_stationOwner, s_level, s_mission,
                             endTick, summary);
}

// a report's history against this machine's level: sectors inside the map, vehicle, weapon and building numbers known,
// no frame after the host's end
bool HistoryFitsLevel(NC_STACK_ypaworld *yw, const std::vector<uint8_t> &h, uint32_t endMs)
{
    uint32_t kills = 0, last = 0;
    if ( !CoopReport::CheckHistory(h.data(), h.size(), yw->_mapSize.x, yw->_mapSize.y, endMs, &kills, &last) )
        return false;
    const size_t nv = yw->_vhclProtos.size(), nw = yw->_weaponProtos.size(), nb = yw->_buildProtos.size();
    size_t at = 0;
    while ( at < h.size() )
    {
        const uint8_t t = h[at];
        const uint8_t *d = &h[at + 1];
        size_t len = t == 1 ? 4 : t == 2 || t == 6 ? 3 : t == 3 || t == 4 ? 5 : 11;
        if ( t == 3 || t == 4 )
        {
            const size_t vp = (size_t)((d[1] | (d[2] << 8)) & 0x7FFF);
            if ( vp >= nv )
                return false;
        }
        else if ( t == 7 )
        {
            const size_t v = (size_t)(d[5] | (d[6] << 8)), w = (size_t)(d[7] | (d[8] << 8)), b = (size_t)(d[9] | (d[10] << 8));
            if ( v >= nv || w >= nw || b >= nb )
                return false;
        }
        at += 1 + len;
    }
    return true;
}

void ReleaseShown()
{
    s_shown = CoopReport::Report();
    s_showing = false;
    s_shownKind = 0;
    s_cursor = CoopReport::ReplayCursor();
    std::vector<uint8_t>().swap(s_replayBytes);
    s_replayOwn = false;
    s_awards.clear();
}

void Show(NC_STACK_ypaworld *yw, TBriefengScreen *brf, CoopReport::Report &&r, const char *from)
{
    const int kind = (r.flags & CoopReport::F_SUMMARY) ? 1 : 2;
    ReleaseShown();
    s_shown = std::move(r);
    s_showing = true;
    s_shownKind = kind;
    s_shownWall = SDL_GetTicks();
    s_wait.Stop();
#ifdef UA_TEST_HOOKS
    {
        // the debriefing's report as this seat shows it: the faction totals (destroyed / sectors / score) and the rows' names
        std::string t, n;
        for ( int o = 1; o < 8; o++ )
            t += fmt::sprintf(" %d:%d/%d/%d", o, s_shown.stats[o].v[0], s_shown.stats[o].v[3], s_shown.stats[o].v[4]);
        for ( const CoopReport::Row &row : s_shown.rows )
            n += " " + row.name;
        printf("[SAVE-TEST] debriefing report (%s, %s): totals (owner:destroyed/sectors/score):%s; players:%s; heading %s\n", from,
               kind == 1 ? "summary" : "full", t.c_str(), n.c_str(), CoopSaveNet::ResumedShown() ? "since the resume" : "the mission");
        fflush(stdout);
    }
#endif
    if ( kind == 2 && (s_shown.flags & CoopReport::F_HISTORY) && HistoryFitsLevel(yw, s_shown.history, s_shown.endTimeMs) &&
         s_cursor.Load(s_shown.history, s_shown.endTimeMs) )
    {
        s_replayBytes = s_shown.history;
        s_replayOwn = true;
    }
    s_replay.Reset(s_shown.rows.size());
    // shown after the replay began (a late report): the replay starts over with it
    if ( brf && brf->Stage >= TBriefengScreen::STAGE_PLAYER_ST && brf->Stage <= TBriefengScreen::STAGE_PLAYER_END )
        brf->TimerStatus = TBriefengScreen::TIMER_RESTART;
    std::string rows;
    for ( const CoopReport::Row &w : s_shown.rows )
        rows += fmt::sprintf(" [participant %u seat %d \"%s\" kills %u losses %u%s]", w.participant,
                             w.slot == KillCredit::kNoSlot ? 0 : (int)w.slot + 1, w.name, w.kills, w.losses, w.left ? " left" : "");
    printf("[KILLS] debriefing shows the shared report (%s, %s): level %u mission %u, end %u ms, %u kill records, team %u, "
           "cascade %u, friendly %u, history %s%s;%s\n", from, kind == 1 ? "summary" : "full", s_shown.level, s_shown.mission,
           s_shown.endTimeMs, s_shown.totalKills, s_shown.forces, s_shown.cascade, s_shown.friendly,
           s_replayOwn ? "replayed" : "not used", (s_shown.flags & CoopReport::F_CREDITS_PARTIAL) ? ", credits partial" : "",
           rows.c_str());
    // the awards come from the report alone, so every seat logs the same lines for the same report
    if ( CoopPrefs::Current().awards )
    {
        s_awards = CoopAwards::Choose(s_shown);
        s_awardPageLogged = -1;
        s_awardsDrawn = false;
        printf("[AWARDS] level %u mission %u (%s): %d\n", s_shown.level, s_shown.mission, kind == 1 ? "summary" : "full", (int)s_awards.size());
        for ( const CoopAwards::Award &a : s_awards )
            printf("[AWARDS] %s\n", CoopAwards::LogText(a, s_shown).c_str());
    }
    {
        int players = 0;
        for ( const CoopReport::Row &w : s_shown.rows )
            players += w.slot != KillCredit::kNoSlot && w.participant != 0;
        const CoopDifficulty::Options o = CoopDifficultyGame::Mission();
        const bool steady = CoopReport::SameSeatsThroughout(s_shown);
        printf("[KILLS] the debriefing says: difficulty %s, enemy forces by players %s, %d player(s)%s\n", CoopDifficulty::Name(o.level),
               o.Scaling() ? "on" : "off", players, o.Scaling() && !steady ? " (players changed during the mission: the setting alone)" : "");
    }
    fflush(stdout);
}

#ifdef UA_TEST_HOOKS
std::vector<uint8_t> ReadFile(const char *path)
{
    std::vector<uint8_t> b;
    FILE *f = fopen(path, "rb");
    if ( !f )
        return b;
    uint8_t buf[8192];
    size_t n;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 && b.size() <= CoopReport::kMaxBytes + 1 )
        b.insert(b.end(), buf, buf + n);
    fclose(f);
    return b;
}

// UA_KILL_NAMES="<seat 1>,<seat 2>,...": fixed callsigns for the seats' participants (as the registry will give them)
void TestNames()
{
    const char *e = getenv("UA_KILL_NAMES");
    if ( !e )
        return;
    std::string s = e;
    int slot = 0;
    size_t p = 0;
    while ( slot < KillCredit::kSlots && p <= s.size() )
    {
        size_t q = s.find(',', p);
        if ( q == std::string::npos )
            q = s.size();
        if ( q > p && s_participant(slot) )
            NoteRoster(s_participant(slot), slot, s.substr(p, q - p), true);
        slot++;
        p = q + 1;
    }
}
#endif
}

namespace KillCredit
{
void LevelReset()
{
    CoopReportNet::Clear();   // the reports and the tally of the mission before
    ResetDefaultRoster();     // (the registry's roster stays until the session ends)
    s_polled = false;
    s_shot = nullptr;
    s_lethal = nullptr;
    s_cascade = 0;
}

void Frame(NC_STACK_ypaworld *yw)
{
#ifdef UA_TEST_HOOKS
    TestFrame(yw);
#endif
    if ( !HostsShared(yw) )
        return;
    Activate(yw);
    s_endTick = (uint32_t)yw->_timeStamp;
    if ( !s_polled || yw->_timeStamp >= s_lastPoll + 500 || yw->_timeStamp < s_lastPoll )
    {
        s_polled = true;
        s_lastPoll = yw->_timeStamp;
        PollSeats();
#ifdef UA_TEST_HOOKS
        TestNames();
#endif
    }
}

Origin ShotOrigin(const NC_STACK_ypabact *shooter, uint8_t kind)
{
    Origin none;
    none.kind = kind;
    NC_STACK_ypaworld *yw = shooter ? const_cast<NC_STACK_ypabact *>(shooter)->getBACT_pWorld() : nullptr;
    if ( !HostsShared(yw) )
        return none;
    Activate(yw);
    Shooter s;
    s.present = true;
    s.ours = (int)shooter->_owner == (int)s_stationOwner;
    s.station = shooter->_bact_type == BACT_TYPES_ROBO;
    s.gun = shooter->_bact_type == BACT_TYPES_GUN;
    // the host's player drives it: user input on it here (not "looked at", not the viewer flag alone: their notes of
    // 19/20-11 on a player who only sat in the station)
    s.hostDrives = (shooter->_oflags & BACT_OFLAG_USERINPT) != 0;
    s.leaseSlot = s_leaseSlot(shooter);
    s.leaseParticipant = s.leaseSlot >= 1 ? s_participant(s.leaseSlot) : 0;
    s.hostParticipant = s_participant(0);
    return OriginOf(s, kind);
}

ShotScope::ShotScope(const Origin &o, const NC_STACK_ypabact *t) : origin(o), target(t), prev(s_shot)
{
    s_shot = this;
}
ShotScope::~ShotScope()
{
    s_shot = prev;
}

LethalScope::LethalScope(NC_STACK_ypabact *v, const NC_STACK_ypabact *by) : victim(v), prev(s_lethal), on(false)
{
    if ( !v || !HostsShared(v->getBACT_pWorld()) )
        return;
    on = true;
    // the shot this damage call belongs to (its own target only), else the damage call's unit at this moment
    if ( s_shot && s_shot->target == v )
        origin = s_shot->origin;
    else
        origin = ShotOrigin(by, K_DIRECT);
    s_lethal = this;
}
LethalScope::~LethalScope()
{
    if ( on )
        s_lethal = prev;
}

void CascadeBegin()
{
    s_cascade++;
}
void CascadeEnd()
{
    if ( s_cascade > 0 )
        s_cascade--;
}

void OnDeath(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim)
{
    if ( !victim || !HostsShared(yw) )
        return;
    Activate(yw);
    uint8_t slot = kNoSlot;
    uint32_t part = 0;
    const bool lost = (int)victim->_owner == (int)s_stationOwner && DrivenByParticipant(victim, &slot, &part);
    if ( lost )
        s_tally.NoteLoss(part, slot);
    const NC_STACK_ypabact *k = victim->_killer;
    if ( !k )
    {
        s_tally.NoteNoRecord();
        if ( lost )
            printf("[KILLS] t=%d unit %u (owner %d) died with no killer; a loss of participant %u (seat %d)\n", yw->_timeStamp,
                   victim->_gid, (int)victim->_owner, part, (int)slot + 1);
        return;
    }
    Victim v;
    v.hostile = !Relations::Friendly((int)s_stationOwner, (int)victim->_owner);
    v.cascade = s_cascade > 0;
    v.hostPath = s_lethal && s_lethal->victim == victim;
    const Origin shot = v.hostPath ? s_lethal->origin : Origin();
    const Origin c = Resolve(v, shot);
    uint16_t vp = victim->_vehicleID;
    if ( victim->_bact_type == BACT_TYPES_ROBO )
        vp |= 0x8000;
    const uint32_t ord = s_tally.NoteKill(c, vp);
    printf("[KILLS] t=%d #%u unit %u (owner %d, type %d%s) by %u (owner %d) -> %s (%s, %s)%s\n", yw->_timeStamp, ord,
           victim->_gid, (int)victim->_owner, (int)victim->_vehicleID, victim->_bact_type == BACT_TYPES_ROBO ? ", station" : "",
           k->_gid, (int)k->_owner,
           c.cls == C_PLAYER ? fmt::sprintf("participant %u (seat %d)", c.participant, (int)c.slot + 1).c_str()
                             : c.cls == C_FORCES ? "station forces" : "nobody",
           WhyName(c.why), KindName(shot.kind), lost ? fmt::sprintf("; a loss of participant %u", part).c_str() : "");
    fflush(stdout);
}
}

#ifdef UA_TEST_HOOKS
namespace
{
// the nearest live unit of a side hostile to the station, not a station, not a missile
NC_STACK_ypabact *NearestEnemy(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *from)
{
    NC_STACK_ypabact *best = nullptr;
    double bd = 1e30;
    auto consider = [&](NC_STACK_ypabact *u) {
        if ( u->_status == BACT_STATUS_DEAD || u->_status == BACT_STATUS_CREATE || u->_status == BACT_STATUS_BEAM ||
             u->_bact_type == BACT_TYPES_ROBO || u->_bact_type == BACT_TYPES_MISSLE || u->_owner == 0 ||
             Relations::Friendly((int)s_stationOwner, (int)u->_owner) )
            return;
        const double d = (u->_position - from->_position).length();
        if ( d < bd )
        {
            bd = d;
            best = u;
        }
    };
    for ( NC_STACK_ypabact *r : yw->_unitsList )
        for ( NC_STACK_ypabact *c : r->_kidList )
        {
            consider(c);
            for ( NC_STACK_ypabact *k : c->_kidList )
                consider(k);
        }
    return best;
}

// the vehicle a participant drives now at the host: "host" (user input, not the station) or "guest" (the lease's copy)
NC_STACK_ypabact *Driven(NC_STACK_ypaworld *yw, const std::string &who)
{
    if ( who == "guestlast" )
    {
        // the last guest seat that drives something (with two drivers: the later seat)
        for ( int st = SharedPlay::kLeaseSeats; st >= 1; st-- )
            if ( SharedPlay::g_copies[st] )
                return SharedPlay::g_copies[st];
        return nullptr;
    }
    if ( who == "guest" )
    {
        // (adapter for several leases, src/shared_play.h: the first guest seat that drives something)
        for ( int st = 1; st <= SharedPlay::kLeaseSeats; st++ )
            if ( SharedPlay::g_copies[st] )
                return SharedPlay::g_copies[st];
        return nullptr;
    }
    NC_STACK_ypabact *u = yw->_userUnit;
    return u && u->_bact_type != BACT_TYPES_ROBO && (u->_oflags & BACT_OFLAG_USERINPT) ? u : nullptr;
}

struct Stage
{
    int at;                 // game ms of the mission
    std::string who, how;   // host|guest, mgun|inflight
    int phase = 0;          // inflight: 0 waiting, 1 fired (origin stamped), 2 hit
    KillCredit::Origin origin;
    uint32_t target = 0, launcher = 0;
};
std::vector<Stage> s_stages;

NC_STACK_ypabact *FindUnit(NC_STACK_ypaworld *yw, uint32_t gid)
{
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        if ( r->_gid == gid )
            return r;
        for ( NC_STACK_ypabact *c : r->_kidList )
        {
            if ( c->_gid == gid )
                return c;
            for ( NC_STACK_ypabact *k : c->_kidList )
                if ( k->_gid == gid )
                    return k;
        }
    }
    return nullptr;
}

// the staged hit, through the ordinary damage call (its lethal branch, the history record, the tally)
void StagedHit(NC_STACK_ypaworld *yw, NC_STACK_ypabact *victim, NC_STACK_ypabact *by, const KillCredit::Origin &o, const char *what)
{
    printf("[KILLS-TEST] t=%d staged %s: unit %u (owner %d) hit by %u (owner %d, user input %d, guest's lease %d)\n", yw->_timeStamp,
           what, victim->_gid, (int)victim->_owner, by ? by->_gid : 0, by ? (int)by->_owner : -1,
           by && (by->_oflags & BACT_OFLAG_USERINPT) ? 1 : 0, by && SharedPlay::DrivenByGuest(by) ? 1 : 0);
    fflush(stdout);
    KillCredit::ShotScope shot(o, victim);
    bact_arg84 a;
    a.energy = -(victim->_energy + 1000);
    a.unit = by;
    victim->ModifyEnergy(&a);
}
}

namespace KillCredit
{
// UA_KILL_STAGE="<s>:<host|guest|guestlast>:<mgun|inflight>[;...]" (game seconds of the mission, a shared session's host): at <s>
// the vehicle that participant drives makes a kill on the nearest enemy unit:
//   mgun      a machine-gun hit that destroys it, credited as the gun's per-victim damage is;
//   inflight  a projectile's origin taken at <s> from that vehicle as a launch takes it, and its hit 5 s later on the
//             same target (whoever drives the vehicle then): a shot still in flight after its player left
void TestFrame(NC_STACK_ypaworld *yw)
{
    static bool read = false;
    if ( !read )
    {
        read = true;
        if ( const char *e = getenv("UA_KILL_STAGE") )
        {
            std::string s = e;
            size_t p = 0;
            while ( p < s.size() )
            {
                size_t q = s.find(';', p);
                if ( q == std::string::npos )
                    q = s.size();
                const std::string item = s.substr(p, q - p);
                const size_t c1 = item.find(':'), c2 = item.find(':', c1 == std::string::npos ? 0 : c1 + 1);
                if ( c1 != std::string::npos && c2 != std::string::npos )
                {
                    Stage st;
                    st.at = atoi(item.substr(0, c1).c_str()) * 1000;
                    st.who = item.substr(c1 + 1, c2 - c1 - 1);
                    st.how = item.substr(c2 + 1);
                    s_stages.push_back(st);
                }
                p = q + 1;
            }
        }
    }
    if ( s_stages.empty() || !HostsShared(yw) )
        return;
    for ( Stage &st : s_stages )
    {
        if ( st.phase == 2 || yw->_timeStamp < st.at )
            continue;
        if ( st.phase == 0 )
        {
            NC_STACK_ypabact *u = Driven(yw, st.who);
            NC_STACK_ypabact *t = u ? NearestEnemy(yw, u) : nullptr;
            if ( !u || !t )
            {
                if ( yw->_timeStamp - st.at < 30000 )
                    continue;   // tried again each frame for 30 s
                printf("[KILLS-TEST] t=%d staged %s by %s: %s\n", yw->_timeStamp, st.how.c_str(), st.who.c_str(),
                       u ? "no enemy unit" : "nobody drives");
                st.phase = 2;
                continue;
            }
            if ( st.how == "inflight" )
            {
                st.origin = ShotOrigin(u, K_PROJECTILE);
                st.target = t->_gid;
                st.launcher = u->_gid;
                st.at = yw->_timeStamp + 5000;
                st.phase = 1;
                printf("[KILLS-TEST] t=%d staged projectile fired by %s's vehicle %u at unit %u (origin %s slot %d)\n",
                       yw->_timeStamp, st.who.c_str(), u->_gid, t->_gid, st.origin.cls == C_PLAYER ? "player" : "not a player",
                       st.origin.slot == kNoSlot ? -1 : (int)st.origin.slot);
                continue;
            }
            StagedHit(yw, t, u, ShotOrigin(u, K_MGUN), "machine-gun kill");
            st.phase = 2;
        }
        else
        {
            NC_STACK_ypabact *t = FindUnit(yw, st.target), *l = FindUnit(yw, st.launcher);
            if ( t && t->_status != BACT_STATUS_DEAD )
                StagedHit(yw, t, l, st.origin, "projectile hit after its player left");
            else
                printf("[KILLS-TEST] t=%d staged projectile: its target is gone\n", yw->_timeStamp);
            st.phase = 2;
        }
    }
}
}
#endif

namespace CoopReportNet
{
void SetResolvers(LeaseSlotFn leaseSlot, ParticipantFn participant)
{
    s_leaseSlot = leaseSlot ? leaseSlot : DefaultLeaseSlot;
    s_participant = participant ? participant : DefaultParticipant;
}

void NoteParticipant(int slot, uint32_t participant, const std::string &name, bool present)
{
    if ( participant == 0 )
        return;
    if ( !s_rosterFromAdapter )
    {
        s_rosterFromAdapter = true;   // the registry's roster from now on (the default seat polling stops)
        s_roster.clear();
    }
    NoteRoster(participant, slot, name, present);
}

void SetMission(uint32_t mission)
{
    s_mission = mission;
}

bool EncodeOnHost(NC_STACK_ypaworld *yw, std::vector<uint8_t> *out, bool summaryOnly)
{
    if ( HostsShared(yw) )
        Activate(yw);
    if ( !s_active )
        return false;
    if ( !s_haveFrozen )   // frozen once, at the first call (the end decision): the history and the end time as then
    {
        s_frozen = BuildHost(yw, (uint32_t)yw->_timeStamp, false);
        s_haveFrozen = true;
    }
    return CoopReport::Encode(summaryOnly ? CoopReport::SummaryOf(s_frozen) : s_frozen, out);
}

int DecodeOnGuest(const uint8_t *p, size_t n, uint32_t level, uint32_t mission)
{
    CoopReport::Report r;
    const int e = CoopReport::Decode(p, n, &r);
    if ( e != CoopReport::E_OK )
    {
        printf("[KILLS] a shared report was refused: %s (%zu bytes)\n", CoopReport::ErrorName(e), n);
        return e;
    }
    const bool summary = (r.flags & CoopReport::F_SUMMARY) != 0;
    const uint32_t kills = r.totalKills;
    const size_t rows = r.rows.size();
    switch ( s_present.Stage(std::move(r), level, mission) )
    {
    case CoopReport::Presentation::STAGED:
        printf("[KILLS] a shared %s was staged: %zu bytes, %zu rows, %u kill records\n", summary ? "summary" : "report", n,
               rows, kills);
        fflush(stdout);
        return CoopReport::E_OK;
    case CoopReport::Presentation::REPEAT:
        printf("[KILLS] a repeated shared %s was ignored\n", summary ? "summary" : "report");
        return CoopReport::E_OK;
    case CoopReport::Presentation::CHANGED:
        printf("[KILLS] a shared report that changes the summary's totals was refused\n");
        return CoopReport::E_CREDITS;
    default:
        printf("[KILLS] a shared report of another mission was refused (here level %u mission %u)\n", level, mission);
        return CoopReport::E_HEADER;
    }
}

int StageSummaryOnGuest(const uint8_t *p, size_t n, uint32_t level, uint32_t mission)
{
    CoopReport::Report r;
    const int e = CoopReport::Decode(p, n, &r);
    if ( e != CoopReport::E_OK )
        return e;
    if ( !(r.flags & CoopReport::F_SUMMARY) )
        return CoopReport::E_FLAGS;
    return DecodeOnGuest(p, n, level, mission);
}

void ExpectOnGuest(uint32_t level, uint32_t mission)
{
    s_present.Expect(level, mission);
}

bool ApplyToDebrief(NC_STACK_ypaworld *yw)
{
    TBriefengScreen *brf = yw ? &yw->_briefScreen : nullptr;
    if ( !yw || yw->_levelInfo.State != TLevelInfo::STATE_DEBRIEFING )
        return false;   // only an open debriefing takes a report (a staged one waits for it)
    CoopReport::Report r;
    if ( s_present.Take((uint32_t)yw->_levelInfo.LevelID, &r) )
    {
        Show(yw, brf, std::move(r), "the host's, received");
        return true;
    }
    if ( !s_showing && s_haveFrozen )
    {
        CoopReport::Report f = s_frozen;
        Show(yw, brf, std::move(f), "this host's, frozen at the end");
        return true;
    }
    if ( !s_showing && s_active )
    {
        Show(yw, brf, BuildHost(yw, s_endTick, false), "this host's");
        return true;
    }
    return s_showing;
}

void Clear()
{
    s_frozen = CoopReport::Report();
    s_haveFrozen = false;
    s_present.Clear();
    ReleaseShown();
    s_wait.Stop();
    s_closeDeferred = s_closeDue = false;
    s_tally.Reset();
    s_active = false;
    s_mission = 0;
}

void SessionEnd()
{
    Clear();
    s_rosterFromAdapter = false;
    ResetDefaultRoster();
}
}

namespace CoopDebrief
{
void Update(NC_STACK_ypaworld *yw, TBriefengScreen *brf)
{
    const uint32_t now = SDL_GetTicks();
    if ( brf->Stage == TBriefengScreen::STAGE_LOADED )
        s_closeDeferred = false;
    else if ( s_closeDeferred && ((s_showing && now - s_shownWall >= 1500) || (!s_showing && s_wait.Now(now) != CoopReport::Wait::WAITING)) )
    {
        // the leave the player asked for, now: the host's totals show (a moment), or the stated wait is over
        s_closeDeferred = false;
        s_closeDue = true;
        printf("[KILLS] the debriefing closes as asked: %s\n", s_showing ? "the host's totals are shown" : "they did not come in time");
        fflush(stdout);
    }
    if ( brf->Stage == TBriefengScreen::STAGE_LOADED )   // a new debriefing
    {
        CoopReportNet::ApplyToDebrief(yw);
#ifdef UA_TEST_HOOKS
        s_testIn = getenv("UA_KILL_REPORT_IN") != nullptr;
        // UA_KILL_REPORT_OUT=<file>: the host writes its report as it would be sent (<file>), and its END summary
        // alone (<file>.sum)
        if ( s_showing && s_active )
            if ( const char *out = getenv("UA_KILL_REPORT_OUT") )
                for ( int sum = 0; sum < 2; sum++ )
                {
                    std::vector<uint8_t> b;
                    const bool ok = CoopReport::Encode(sum ? CoopReport::SummaryOf(s_shown) : s_shown, &b);
                    const std::string path = std::string(out) + (sum ? ".sum" : "");
                    FILE *f = ok ? fopen(path.c_str(), "wb") : nullptr;
                    if ( f )
                    {
                        fwrite(b.data(), 1, b.size(), f);
                        fclose(f);
                    }
                    printf("[KILLS] %s written to %s: %zu bytes (%s)\n", sum ? "summary" : "report", path.c_str(), b.size(),
                           f ? "ok" : "FAILED");
                    fflush(stdout);
                }
#endif
        if ( !s_showing )
            s_wait.Start(now, s_present.Expected() || s_testIn);
    }
#ifdef UA_TEST_HOOKS
    // UA_KILL_REPORT_IN=<file>[,<file>...]: this machine takes reports from files (as the network will deliver them),
    // checked and staged as a guest's are; each file read every half second (wall clock) while the debriefing is open
    // (UA_KILL_REPORT_IN_AFTER=<ms>: not before that much real time of debriefing: a late report)
    static uint32_t lastTry = 0, opened = 0;
    if ( brf->Stage == TBriefengScreen::STAGE_LOADED )
        opened = now;
    if ( s_testIn && brf->Stage != TBriefengScreen::STAGE_LOADED && now - lastTry > 500 )
    {
        const char *after = getenv("UA_KILL_REPORT_IN_AFTER");
        if ( !after || now - opened >= (uint32_t)atoi(after) )
        {
            lastTry = now;
            std::string list = getenv("UA_KILL_REPORT_IN");
            size_t p = 0;
            while ( p <= list.size() )
            {
                size_t q = list.find(',', p);
                if ( q == std::string::npos )
                    q = list.size();
                const std::vector<uint8_t> b = ReadFile(list.substr(p, q - p).c_str());
                if ( !b.empty() )
                    CoopReportNet::DecodeOnGuest(b.data(), b.size(), (uint32_t)yw->_levelInfo.LevelID, s_mission);
                p = q + 1;
            }
        }
    }
#endif
    // a report staged while this debriefing is open (late, or a full report after its summary): shown now
    if ( s_present.Pending() )
        CoopReportNet::ApplyToDebrief(yw);
}

void ReplayReset()
{
    s_replay.Reset(s_shown.rows.size());
    s_cursor.Restart();
}

void ReplayKill()
{
    if ( s_showing && s_shownKind == 2 )
        s_replay.Kill(s_shown.credits);
}

bool Shown()
{
    return s_showing;
}

CoopReport::ReplayCursor *Cursor()
{
    return s_showing && s_replayOwn ? &s_cursor : nullptr;
}

const uint8_t *CursorHistory()
{
    return s_replayBytes.empty() ? nullptr : s_replayBytes.data();
}

int UpgradeLimit()
{
    return Cursor() ? kMaxUpgradeRows : -1;
}

bool HideLegacyColumn()
{
    return s_showing && kHideLegacyKillsColumn;
}

bool PlayTime(TBriefengScreen *brf, uint32_t *ms)
{
    if ( !s_showing || brf->Stage != TBriefengScreen::STAGE_PLAYER_END )
        return false;
    *ms = s_shown.endTimeMs;   // the host's end, also for a summary
    return true;
}

void DrawBlock(NC_STACK_ypaworld *yw, TBriefengScreen *brf, CmdStream *in, int width, int rows)
{
    int used = 0;   // the rows drawn under the block's leading blank line
    const CoopReport::Wait::State wait = s_showing ? CoopReport::Wait::NONE : s_wait.Now(SDL_GetTicks());
    if ( !s_showing && wait == CoopReport::Wait::NONE )
        return;
    const bool end = brf->Stage == TBriefengScreen::STAGE_PLAYER_END;
    auto row = [&](const std::string &a, const std::string &b, const std::string &c) {
        FontUA::ColumnItem e[3];
        e[0].txt = a;
        e[0].width = width * 0.4;
        e[1].txt = b;
        e[1].width = width * 0.3;
        e[2].txt = c;
        e[2].width = width * 0.3;
        for ( FontUA::ColumnItem &x : e )
        {
            x.fontID = 15;
            x.spaceChar = 32;
            x.prefixChar = 0;
            x.postfixChar = 0;
            x.flags = 36;
        }
        FormateColumnItem(yw, in, 3, e);
        FontUA::next_line(in);
        used++;
    };
    // a line of its own across the table (the replay's state)
    auto line = [&](const std::string &a) {
        FontUA::ColumnItem e;
        e.txt = a;
        e.width = width;
        e.fontID = 15;
        e.spaceChar = 32;
        e.prefixChar = 0;
        e.postfixChar = 0;
        e.flags = 36;
        FormateColumnItem(yw, in, 1, &e);
        FontUA::next_line(in);
        used++;
    };
    FontUA::next_line(in);
    // the rows' own heading (so they do not read as a split of the 1998 "Kills/Player" column above)
    FontUA::set_txtColor(in, yw->_iniColors[67].r, yw->_iniColors[67].g, yw->_iniColors[67].b);
    // a mission resumed from the host's save: the faction totals above are the whole mission's, these rows count from the
    // resume (src/coop_save_net.h); the heading says so
    row(CoopSaveNet::ResumedShown() ? Locale::Text::Advanced(Locale::ADV_SAVE_PLAYERS_SINCE) : CoopText::Advanced(CoopText::PLAYERS_HEADING),
        CoopText::Advanced(CoopText::COLUMN_KILLS),
        CoopText::Advanced(CoopText::COLUMN_LOSSES));
    const int clr = s_showing ? s_shown.stationOwner : (yw->_userOwnerIdWasInNetGame > 0 && yw->_userOwnerIdWasInNetGame < 8 ? yw->_userOwnerIdWasInNetGame : 1);
    FontUA::set_txtColor(in, yw->_iniColors[clr].r, yw->_iniColors[clr].g, yw->_iniColors[clr].b);
    if ( s_showing )
    {
        // as far as the replay has got; the totals at its end (and the totals only when the replay is not the report's)
        const bool totals = end || !s_replayOwn || s_shownKind != 2;
        // at most kShowRows players, then one line for everyone past them
        std::vector<std::string> names;
        std::vector<size_t> idx;
        uint32_t otherKills = 0, otherLosses = 0;
        bool other = false;
        for ( size_t i = 0; i < s_shown.rows.size(); i++ )
        {
            const CoopReport::Row &w = s_shown.rows[i];
            const uint32_t k = totals ? w.kills : s_replay.Row(i);
            if ( w.slot == KillCredit::kNoSlot || (int)idx.size() >= kShowRows )
            {
                other = true;
                otherKills += k;
                otherLosses += w.losses;
                continue;
            }
            idx.push_back(i);
            names.push_back(!w.name.empty() ? w.name : DefaultName(w.slot));
        }
        // names by measured width: an ellipsis, a short "#n" when two would look the same (the drawn font, with its
        // glyph fallback for a callsign the UI font cannot draw)
        const int maxW = (int)(width * 0.4) - 4;
        auto measure = [](const std::string &t) { const int w = GFX::Engine.TextWidth(t); return w < 0 ? (int)t.size() * 7 : w; };
        const std::string ell = GFX::Engine.TextNeedsFallback("\xE2\x80\xA6") ? "..." : "\xE2\x80\xA6";
        const std::vector<std::string> shown = CoopText::FitNames(names, maxW, measure, ell);
        for ( size_t j = 0; j < idx.size(); j++ )
        {
            const CoopReport::Row &w = s_shown.rows[idx[j]];
            row(shown[j], fmt::sprintf("%u", totals ? w.kills : s_replay.Row(idx[j])), fmt::sprintf("%u", w.losses));
        }
        if ( other )
            row(CoopText::Advanced(CoopText::OTHER_PLAYERS), fmt::sprintf("%u", otherKills), fmt::sprintf("%u", otherLosses));
        row(CoopText::Advanced(CoopText::TEAM_KILLS), fmt::sprintf("%u", totals ? s_shown.forces : s_replay.Forces()), "");
        if ( s_shownKind == 1 || !s_replayOwn )
            line(CoopText::Advanced(CoopText::REPLAY_NONE));
        else if ( s_shown.flags & CoopReport::F_CREDITS_PARTIAL )
            line(CoopText::Advanced(CoopText::REPLAY_PARTIAL));
        // the diagnostics line right under the table: the lines below it can run past the panel with four players
        if ( !CoopDiag::DebriefLine().empty() )
            line(CoopDiag::DebriefLine());
        // the mission's difficulty and enemy forces in words, for the players of this report
        int players = 0;
        for ( const CoopReport::Row &w : s_shown.rows )
            players += w.slot != KillCredit::kNoSlot && w.participant != 0;
        // (wrapped: one line runs past the panel; players who were not all there together: the setting alone, no figure)
        const std::string summary = CoopDifficultyGame::Summary(CoopDifficultyGame::Mission(), players, CoopReport::SameSeatsThroughout(s_shown));
        for ( const std::string &l : TextWrap::WrapLines(summary, measure, width - 4, 3) )
            line(l);
        // the awards once the count-up has ended (they would give the replay's ending away), names as the table fits
        // them, each line in its player's colour; only whole awards in the rows the panel has left under the heading, in
        // turns of a few seconds when they do not all fit (the heading then says which turn: "Awards 1/2")
        const int room = rows - used - 1;
        if ( end && !s_awards.empty() && CoopPrefs::Current().awards && room > 0 )
        {
            std::vector<std::string> all;
            for ( const CoopReport::Row &w : s_shown.rows )
                all.push_back(!w.name.empty() ? w.name : DefaultName(w.slot));
            const std::vector<std::string> fit = CoopText::FitNames(all, maxW, measure, ell);
            std::vector<std::vector<std::string>> texts;
            std::vector<int> heights;
            for ( const CoopAwards::Award &a : s_awards )
            {
                static const int kText[CoopAwards::T_COUNT] = {Locale::ADV_AWARD_TOP_GUN, Locale::ADV_AWARD_NECK, Locale::ADV_AWARD_CLEAN,
                                                               Locale::ADV_AWARD_STATION, Locale::ADV_AWARD_IRON, Locale::ADV_AWARD_SHARP,
                                                               Locale::ADV_AWARD_WINGMAN, Locale::ADV_AWARD_ALLROUND, Locale::ADV_AWARD_SCRAP};
                std::string s;
                if ( a.title < CoopAwards::T_COUNT )
                {
                    const std::string t = Locale::Text::Advanced(kText[a.title]);
                    const std::string n0 = a.row[0] >= 0 ? fit[a.row[0]] : std::string();
                    const std::string n1 = a.row[1] >= 0 ? fit[a.row[1]] : std::string();
                    switch ( a.title )
                    {
                    case CoopAwards::T_NECK_AND_NECK: s = fmt::sprintf(t, n0, n1, (int)a.value); break;
                    case CoopAwards::T_CLEAN_MISSION: s = t; break;
                    case CoopAwards::T_STATION_BREAKER:
                    case CoopAwards::T_IRON_HULL: s = fmt::sprintf(t, n0); break;
                    default: s = fmt::sprintf(t, n0, (int)a.value); break;
                    }
                }
                // (an award taller than the room is cut to it: a page of its own)
                texts.push_back(s.empty() ? std::vector<std::string>() : TextWrap::WrapLines(s, measure, width - 4, std::min(2, room)));
                heights.push_back(std::max(1, (int)texts.back().size()));
            }
            if ( !s_awardsDrawn )
            {
                s_awardsDrawn = true;
                s_awardsFrom = SDL_GetTicks();
            }
            const CoopAwards::Page page = CoopAwards::PageAt(heights, room, SDL_GetTicks() - s_awardsFrom);
            FontUA::set_txtColor(in, yw->_iniColors[67].r, yw->_iniColors[67].g, yw->_iniColors[67].b);
            const std::string head = Locale::Text::Advanced(Locale::ADV_AWARDS_HEAD);
            line(page.pages > 1 ? fmt::sprintf("%s %d/%d", head, page.page + 1, page.pages) : head);
            if ( page.pages > 1 && page.page != s_awardPageLogged )
            {
                s_awardPageLogged = page.page;
                printf("[AWARDS] the debriefing shows awards %d-%d of %d (turn %d of %d: %d rows left under the table)\n", page.first + 1,
                       page.end, (int)s_awards.size(), page.page + 1, page.pages, room);
                fflush(stdout);
            }
            for ( int i = page.first; i < page.end; i++ )
            {
                const CoopAwards::Award &a = s_awards[i];
                if ( a.row[0] >= 0 )
                {
                    const CoopTactical::Rgb c = CoopTactical::SeatColour(s_shown.rows[a.row[0]].slot);
                    FontUA::set_txtColor(in, c.r, c.g, c.b);
                }
                else
                    FontUA::set_txtColor(in, yw->_iniColors[clr].r, yw->_iniColors[clr].g, yw->_iniColors[clr].b);
                for ( const std::string &l : texts[i] )
                    line(l);
            }
            FontUA::set_txtColor(in, yw->_iniColors[clr].r, yw->_iniColors[clr].g, yw->_iniColors[clr].b);
        }
    }
    else if ( wait == CoopReport::Wait::WAITING )
        line(CoopText::Advanced(CoopText::REPLAY_WAIT));
    else
        line(CoopText::Advanced(CoopText::REPLAY_NONE));
    // the finished mission's co-op diagnostics: how to write them, or where they were written (src/coop_diag.h)
    const std::string &diag = CoopDiag::DebriefLine();
    if ( !diag.empty() && !s_showing )
        line(diag);
}

bool FinalStats(std::array<World::TPlayerStatus, 8> *stats)
{
    if ( !s_showing )
        return false;
    for ( size_t i = 0; i < 8; i++ )
    {
        const int32_t *v = s_shown.stats[i].v;
        World::TPlayerStatus &p = (*stats)[i];
        p.DestroyedUnits = v[0];
        p.DestroyedByUser = v[1];
        p.ElapsedTime = v[2];
        p.SectorsTaked = v[3];
        p.Score = v[4];
        p.Power = v[5];
        p.Upgrades = v[6];
    }
    return true;
}

bool TakeCloseDue()
{
    const bool due = s_closeDue;
    s_closeDue = false;
    return due;
}

bool HoldClose(NC_STACK_ypaworld *yw)
{
    (void)yw;
    if ( s_showing || s_wait.Now(SDL_GetTicks()) != CoopReport::Wait::WAITING )
        return false;
    if ( !s_closeDeferred )
    {
        printf("[KILLS] the debriefing waits up to %u s for the host's totals before it closes\n", CoopReport::Wait::kWaitMs / 1000);
        fflush(stdout);
    }
    s_closeDeferred = true;
    return true;
}

void Closed()
{
    CoopReportNet::Clear();   // the debriefing is gone: its report, key and the mission's tally with it
}
}
