// Shared station, playing together (src/shared_play.h): the guest's orders over the network, the drive lease, the
// confirmed mission end and the guest's own view from the station. Nothing here runs outside a shared session.
#include "shared_play.h"
#include "coop_flow_net.h"
#include "coop_ping.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "log.h"
#include "coop_control.h"
#include "coop_tactical.h"
#include "coop_targets.h"
#include "coop_difficulty_game.h"
#include "station_flight_game.h"
#include "station_turn_game.h"
#include "coop_save_net.h"
#if defined(__has_include)
#if __has_include("coop_report_net.h")
#include "coop_report_net.h"   // per-player kill credit (when that part is in this build): the adapter below
#endif
#endif
#include "net_msgcheck.h"
#include "order_queue.h"
#include "relations.h"
#include "remote_orders.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "windp.h"
#include "ypabact.h"
#include "ypagun.h"
#include "ypamissile.h"
#include "yparobo.h"
#include "world/tools.h"

void sb_0x4c66f8(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact1, NC_STACK_ypabact *bact2);   // yw_game_ui.cpp
NC_STACK_ypabact *ypaworld_func64__sub7__sub2__sub4(NC_STACK_ypaworld *yw);   // yw_game_ui.cpp: the squad's next unit
NC_STACK_ypabact *ypaworld_func64__sub7__sub2__sub5(NC_STACK_ypaworld *yw);   // yw_game_ui.cpp: the station's next gun

namespace SharedPlay
{
NC_STACK_ypabact *g_leased = nullptr;
NC_STACK_ypabact *g_copies[kLeaseSeats + 1] = {};
int g_copyCount = 0;
int g_takenCount = 0;
OutcomeLatch g_guestOutcome;

namespace
{
NC_STACK_ypaworld *s_yw = nullptr;
bool s_on = false;              // a shared mission runs (bound)
uint32_t s_mission = 0;         // the host's number for this mission (the host makes it; a guest learns it)
uint32_t s_leaseCount = 0;      // the host's lease numbers
OrderRecord s_orders[NetShared::kSeats + 1];        // the host: each wire seat's orders (retries answered once)
LeaseReplay s_leaseReplay[NetShared::kSeats + 1];   // the host: each wire seat's last lease answer
uint32_t s_requestCount = 0;    // the guest: its lease request numbers
int s_lastAnnounce = INT_MIN;   // the host: last time the mission number went out (game ms)

// ---- the host's leases: one per guest seat, each with its own checks and counts ----
struct HostLease
{
    bool on = false;
    int seat = 0;               // the wire seat (2.. = guests)
    bool gun = false;           // a station gun: aim and fire only (no movement taken from the guest)
    double lastNose[3] = {0, 0, 1};   // a gun: the nose of the last accepted report (its turn rate is checked)
    int lastNoseMs = 0;
    MountHistory mounts;              // a gun: its recent mounts by number (reports are checked against the one they name)
    uint32_t mountSeq = 0;            // the last mount number given (1..65535)
    int mountSentMs = INT_MIN;        // when a mount last went to its driver
    uint32_t lastNoseSeq = 0;         // the mount lastNose is in
    int lastNoseGuestMs = -1;         // the guest's report clock of that report (-1: none yet)
    uint32_t missingAim = 0;          // reports without a usable mount (no aim taken, not held against the lease)
    uint32_t unit = 0;
    uint32_t lease = 0;
    uint32_t lastSeq = 0;
    int lastState = 0;          // host game ms of the last state used or refused
    int grantedAt = 0;
    double maxSpeed = 0.0;
    Budget move;
    Budget mgun;
    Bucket rate;
    Bucket shots;
    int brokenInRow = 0;
    // counts for the log
    uint32_t used = 0, refusedMove = 0, refusedRate = 0, refusedField = 0, shotsFired = 0, shotsRefused = 0, aimRefused = 0;
    uint32_t pauseStale = 0;    // reports of another shared pause revision (dropped whole)
    uint32_t late = 0;   // reports not newer than the highest accepted (or far ahead of it): not used, nothing fired
    int muzzle = 0;
    int lastApplied = 0;        // host game ms of the last state applied (the copy is carried on kCarryMs at most)
    vec3d lastPos;              // where the last applied state put it (movement is measured from here)
    double maxDiff = 0.0;       // the largest distance between the copy (carried on by its speed) and a new state
    double sumDiff = 0.0;       // ... summed, for the mean
};
HostLease s_hl[kLeaseSeats + 1];   // by wire seat
LeaseTable s_leases;               // who holds which unit (the same rows, for the lookups)
// who drives what: the host's last view sent (and when), a guest's last view taken
Occupancy s_occSent;
int s_occLastSend = INT_MIN;
uint32_t s_occRevision = 0;
struct DeferredLease
{
    NetSeats::Binding b;
    int seat = 0;
    uint8_t body[kLeaseBody];
};
std::vector<DeferredLease> s_deferredLeases;   // the host: lease asks and leaves during a snapshot hold
Occupancy s_occTaken;

// ---- the guest's lease ----
// (the steps G_NONE .. G_REBIND: src/shared_play.h GuestStep)
struct GuestLease
{
    GuestStep step = G_NONE;
    uint32_t unit = 0;
    uint32_t lease = 0;
    uint32_t request = 0;   // the request number of the ask this guest waits for (or drives under)
    uint32_t seq = 0;
    int startMs = 0;
    int lastSend = INT_MIN;
    std::vector<Shot> shots;
    float mgun = 0.0f;
    float mgunDir[3] = {0, 0, 1};
    // test aid: the next states moved by this much (a teleport)
    int teleports = 0;
    uint32_t sent = 0;
    int lastLog = INT_MIN;
    int rebindAt = 0;       // G_REBIND: game ms from which the rebuilt unit is looked for
    bool mountReady = false; // a station gun: aim and axes seeded from the host for this lease (reports only then)
    Mount mount;             // ... the mount the aim is on
    bool resumeWait = false; // after a shared pause: no report until the host's fresh drivers' view (and gun mount) came
    bool holdSeen = false;   // ... the pause's start was seen here (its drivers' view and mount number noted)
    uint32_t resumeOcc = 0;  // ... the drivers' view revision this guest had when the pause began
    uint16_t resumeMount = 0;// ... and the mount number (the host sends newer ones of both just before the resume)
    int resumeAt = 0;        // ... game ms of the resume (the wait is bounded)
};
PendingSwitch s_pend;       // the one switch to another vehicle in flight (kept apart from the lease: it survives its end)
Mount s_earlyMount;         // the newest mount heard for a lease this machine does not hold (yet)
bool s_switching = false;   // the guest's own move into a granted switch: the view switch is not asked again
BuildSeqs s_buildSeqs;           // the host's numbers / a guest's last applied, per sector (this mission)
PlacementRevs s_placements;      // a guest: the revision that placed each unit last (this mission)
uint32_t s_reorderRev = 0;       // the host's last reorganisation revision (this mission)
uint32_t CellIndex(int x, int y) { return (x < 0 || y < 0 || x > 255 || y > 255) ? 70000u : (uint32_t)(y * 256 + x); }
GuestLease s_gl;

// the guest's vehicle handed back for a full update from the host: asked for again once, by itself, when the update
// is in (the same unit, if it still stands there and the host still grants it); else the player is told why not
struct Reask
{
    uint32_t unit = 0;
    int at = 0;   // game ms: not before (the update's records are taken in the same frame; one more frame is enough)
};
Reask s_reask;

HeldOrders s_held;   // the guest's orders made before the mission number came
EndWait s_endWait;
#ifdef UA_TEST_HOOKS
int s_deafUntil = 0;   // test aid "latenumber <s>": the host's mission number is not taken before then
#endif
bool s_ackSent = false;
bool s_seatNoted[NetShared::kSeats + 1] = {};

int Now(NC_STACK_ypaworld *yw) { return yw ? (int)yw->_timeStamp : 0; }

bool Alive(const NC_STACK_ypabact *u)
{
    return u && u->_status != BACT_STATUS_DEAD && !(u->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2));
}

// a unit of the shared station's tree (the station, its squads and their units), else nullptr
NC_STACK_ypabact *OurUnit(NC_STACK_ypaworld *yw, uint32_t gid)
{
    NC_STACK_ypabact *st = yw->_userRobo;
    if ( !st || !gid )
        return nullptr;
    if ( st->_gid == gid )
        return st;
    for ( NC_STACK_ypabact *c : st->_kidList )
    {
        if ( c->_gid == gid )
            return c;
        for ( NC_STACK_ypabact *k : c->_kidList )
            if ( k->_gid == gid )
                return k;
    }
    return nullptr;
}

NC_STACK_ypabact *AnyUnit(NC_STACK_ypaworld *yw, uint32_t gid)
{
    if ( !gid )
        return nullptr;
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

bool IsVehicle(const NC_STACK_ypabact *u)
{
    return u->_bact_type != BACT_TYPES_ROBO && u->_bact_type != BACT_TYPES_MISSLE && u->_bact_type != BACT_TYPES_GUN;
}

const char *KindName(const NC_STACK_ypabact *u)
{
    switch ( u->_bact_type )
    {
    case BACT_TYPES_TANK: return "tank";
    case BACT_TYPES_CAR: return "car";
    case BACT_TYPES_FLYER: return "aircraft";
    case BACT_TYPES_UFO: return "ufo";
    case BACT_TYPES_BACT: return "helicopter";
    case BACT_TYPES_HOVER: return "hover";
    default: return "unit";
    }
}

std::string Adv(int id) { return Locale::Text::Advanced(id); }

void Line(NC_STACK_ypaworld *yw, const std::string &t)
{
    sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), t);
}

int LeaseText(uint8_t why)
{
    switch ( why )
    {
    case LW_STATION: return Locale::ADV_PLAY_LEASE_STATION;
    case LW_TAKEN: return Locale::ADV_PLAY_LEASE_TAKEN;
    case LW_STATE: return Locale::ADV_PLAY_LEASE_STATE;
    case LW_NOT_OURS: return Locale::ADV_PLAY_LEASE_NOT_OURS;
    case LW_NOT_VEHICLE: return Locale::ADV_PLAY_LEASE_NOT_VEHICLE;
    case LW_NO_MISSION: return Locale::ADV_PLAY_LEASE_NO_MISSION;
    case LW_DIED: return Locale::ADV_PLAY_LEASE_DIED;
    case LW_BROKEN: return Locale::ADV_PLAY_LEASE_BROKEN;
    case LW_GONE: return Locale::ADV_PLAY_LEASE_GONE;
    case LW_BEAM: return Locale::ADV_PLAY_LEASE_BEAM;
    default: return -1;
    }
}

Envelope Env()
{
    Envelope e;
    e.level = (uint32_t)g_netShared.level;
    e.mission = s_mission;
    return e;
}

// where a message goes: every player (the host's mission number), the host (a guest's messages), or one seat (the
// host's replies; a wire seat 1..4, sent to that seat's connection, never by name)
enum : int { kToAll = 0, kToHost = -1 };

template <uint32_t N>
bool SendBody(NC_STACK_ypaworld *yw, uint32_t id, const uint8_t *body, int to, bool guaranteed)
{
    uamessage_sharedBody<N> m;
    m.msgID = id;
    m.owner = g_netShared.owner;
    memcpy(m.body, body, N);   // the caller's bytes live only during this call (src/remote_orders.h)
    if ( to == kToAll )
        return yw->NetBroadcastMessage(&m, sizeof(m), guaranteed);
    if ( to == kToHost )
        return CoopControl::MessageToHost(yw, &m, sizeof(m), guaranteed);
    return CoopControl::MessageToSeat(yw, NetSeats::SeatOfWire((uint8_t)to), &m, sizeof(m), guaranteed);
}

std::string HostName(NC_STACK_ypaworld *yw) { return yw->_netDriver ? yw->_netDriver->HostName() : std::string(); }   // test aids only

// the seat still has a player (a reply to a seat that left goes nowhere)
bool SeatHere(int seat)
{
    return NetShared::SeatValid(seat) && g_netShared.ConnOf((uint8_t)seat) != 0 && !g_netShared.seats[seat].gone;
}

void SendLease(NC_STACK_ypaworld *yw, const Lease &l, int to)
{
    uint8_t b[kLeaseBody];
    EncodeLease(Env(), l, b);
    SendBody<kLeaseBody>(yw, UAMSG_LEASE, b, to, true);
}

// ---- the guest's orders (src/remote_orders.h binding) ----
// guest: an order record to the host; the record carries no seat, the host takes it from this connection
bool OrderSend(const uint8_t *data, size_t len, void *)
{
    if ( !s_yw || len != RemoteOrders::ORDER_BYTES )
        return false;
    if ( s_mission == 0 )
    {
        // the host's mission number is not here yet (it comes at the start): the order waits for it, then goes out; a
        // full queue refuses it before it counts as sent (a line says so)
        if ( s_held.Offer(data, len) )
        {
            printf("[PLAY] t=%d guest: an order waits for the host's mission number (%zu waiting)\n", Now(s_yw), s_held.items.size());
            return true;
        }
        printf("[PLAY] t=%d guest: an order refused: %d already wait for the host's mission number\n", Now(s_yw),
               (int)HeldOrders::kHeldMax);
        Line(s_yw, Adv(Locale::ADV_RORD_TOO_MANY));
        return false;
    }
    uint8_t b[kOrderBody];
    PutEnvelope(b, Env());
    memcpy(b + 8, data, len);
    SendBody<kOrderBody>(s_yw, UAMSG_GORDER, b, kToHost, true);
    return true;   // handed to the network
}

// host: a result to that guest's seat only (order seats: 1 = the first guest = session seat 2)
void ResultReply(int orderSeat, const uint8_t *data, size_t len, void *)
{
    if ( !s_yw || len != RemoteOrders::RESULT_BYTES )
        return;
    const int to = orderSeat + 1;   // the wire seat of this order seat
    if ( !SeatHere(to) )
        return;
    // the answer goes to the binding and mission the order was taken under (the record captured them): an answer for
    // an order the record has no flight of (its seat changed hands, another mission) goes nowhere. It is kept for a
    // retry unless it is a "too many" refusal.
    RemoteOrders::Result r;
    if ( RemoteOrders::DecodeResult(data, len, &r) != RemoteOrders::DEC_OK || !NetShared::SeatValid(to) )
        return;
    const NetSeats::Binding b = g_netShared.table.BindingOf(NetSeats::SeatOfWire((uint8_t)to));
    if ( !b.Valid() || !s_orders[to].Done(b.generation, s_mission, r.seq, data, r.why != RemoteOrders::WHY_TOO_MANY) )
    {
        printf("[PLAY] host: a result for seq %u of seat %d has no order in flight for that binding and mission: not sent\n", r.seq, to);
        return;
    }
    uamessage_gresult m;
    m.msgID = UAMSG_GRESULT;
    m.owner = g_netShared.owner;
    PutEnvelope(m.body, Env());
    memcpy(m.body + 8, data, len);
    CoopControl::MessageToBinding(s_yw, b, &m, sizeof(m), true);
}

// ---- lease bookkeeping ----
// a guest: the vehicle this machine drives
void SetLeased(NC_STACK_ypabact *u)
{
    g_leased = u;
}

// the host: the copy a seat's guest drives (nullptr: none)
void SetCopy(int seat, NC_STACK_ypabact *u)
{
    if ( !LeaseTable::SeatOk(seat) )
        return;
    g_copies[seat] = u;
    g_copyCount = 0;
    for ( int s = 1; s <= kLeaseSeats; s++ )
        g_copyCount += g_copies[s] ? 1 : 0;
}

void ClearCopies()
{
    for ( NC_STACK_ypabact *&c : g_copies )
        c = nullptr;
    g_copyCount = 0;
}

// the seat's record for the presentation (src/net_seats.h Slot.leaseId / leaseUnit / drivenGid)
void NoteSeatLease(int seat, uint32_t lease, uint32_t unit)
{
    const int ts = NetSeats::SeatOfWire((uint8_t)seat);
    if ( ts == NetSeats::kNone )
        return;
    NetSeats::Slot &sl = g_netShared.table.slots[ts];
    sl.leaseId = lease;
    sl.leaseUnit = unit;
    sl.drivenGid = unit;
}

// host: a seat's lease ends; the host's own update drives the vehicle again from where the guest left it. No other
// seat's lease changes.
void HostEnd(NC_STACK_ypaworld *yw, int seat, uint8_t why, bool tell)
{
    if ( !LeaseTable::SeatOk(seat) || !s_hl[seat].on )
        return;
    HostLease &h = s_hl[seat];
    NC_STACK_ypabact *u = g_copies[seat];
    if ( u )
    {
        u->_old_pos = u->_position;
        u->_netDRot = mat3x3();   // nothing left to turn by
        u->_netDSpeed = vec3d(0.0, 0.0, 0.0);
    }
    printf("[PLAY] t=%d host: lease %u of %s 0x%08x (seat %d) ended: %s; states used %u, refused move %u, rate %u, "
           "field %u, without aim %u; shots fired %u, refused %u; copy vs new state: largest %.0f, mean %.1f; leases now %d; "
           "of another pause revision %u\n",
           Now(yw), h.lease, h.gun ? "station gun" : "unit", h.unit, seat, WhyName(why), h.used, h.refusedMove, h.refusedRate,
           h.refusedField, h.missingAim, h.shotsFired, h.shotsRefused, h.maxDiff, h.used ? h.sumDiff / h.used : 0.0, s_leases.Count() - 1,
           h.pauseStale);
    fflush(stdout);
    if ( tell && yw && why != LW_LEFT && why != LW_REPLACED )
    {
        Lease l;
        l.kind = LK_END;
        l.why = why;
        l.unit = h.unit;
        l.lease = h.lease;
        if ( SeatHere(seat) )
            SendLease(yw, l, seat);
    }
    h = HostLease();
    s_leases.End(seat);
    SetCopy(seat, nullptr);
    NoteSeatLease(seat, 0, 0);
}

void HostEndAll(NC_STACK_ypaworld *yw, uint8_t why)
{
    for ( int st = 1; st <= kLeaseSeats; st++ )
        HostEnd(yw, st, why, false);
    s_leases.Clear();
    ClearCopies();
}

// guest: back in the station's view, the vehicle a copy again
void GuestEnd(NC_STACK_ypaworld *yw, const char *why, bool tellHost, int lineText, bool restoreView = true)
{
    if ( s_gl.step == G_NONE )
        return;
    NC_STACK_ypabact *u = OurUnit(yw, s_gl.unit);
    if ( tellHost && s_gl.lease )
    {
        Lease l;
        l.kind = LK_LEAVE;
        l.unit = s_gl.unit;
        l.lease = s_gl.lease;
        SendLease(yw, l, kToHost);
    }
    printf("[PLAY] t=%d guest: lease %u of unit 0x%08x ended: %s (%u states sent)\n", Now(yw), s_gl.lease, s_gl.unit, why, s_gl.sent);
    fflush(stdout);
    const uint32_t unit = s_gl.unit;
    s_gl = GuestLease();
    SetLeased(nullptr);
    // the view goes back to the station when the player still sits in that vehicle (or in nothing alive)
    if ( restoreView && yw->_userRobo && (yw->_viewerBact == u || (u == nullptr && yw->_viewerBact && yw->_viewerBact->_gid == unit) ||
                           !yw->_viewerBact) )
    {
        NC_STACK_ypabact *from = yw->_viewerBact ? yw->_viewerBact : yw->_userRobo;
        if ( from != yw->_userRobo )
        {
            from->setBACT_viewer(false);
            from->setBACT_inputting(false);
            yw->_userRobo->setBACT_viewer(true);
            yw->_userRobo->setBACT_inputting(true);
        }
    }
    if ( lineText >= 0 )
        Line(yw, Adv(lineText));
}

// a station gun of the shared station, mounted on it now (the guns the host player can sit in)
bool StationGun(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u)
{
    if ( !u || u->_bact_type != BACT_TYPES_GUN || !yw->_userRobo || u->_parent != yw->_userRobo )
        return false;
    NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(u);
    NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    if ( !g || !r || !g->IsRoboGun() )
        return false;
    for ( const World::TRoboGun &rg : r->GetGuns() )
        if ( rg.gun_obj == u )
            return true;
    return false;
}

// the unit the host player drives now (its vehicle or gun; looking through one of its own missiles counts as its
// launcher), nullptr when it sits in the station
NC_STACK_ypabact *HostPlayerUnit(NC_STACK_ypaworld *yw)
{
    NC_STACK_ypabact *u = yw->_userUnit ? yw->_userUnit : yw->_viewerBact;
    if ( u && u->_bact_type == BACT_TYPES_MISSLE )
    {
        NC_STACK_ypamissile *m = dynamic_cast<NC_STACK_ypamissile *>(u);
        u = m ? m->GetLauncherBact() : nullptr;
    }
    if ( !u || u == yw->_userRobo )
        return nullptr;
    return u;
}

void HostSendMount(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact *u, bool force = false);   // below, with the control kinds

// ---- host: one lease request ----
void HostAsk(NC_STACK_ypaworld *yw, int seat, const Lease &l)
{
    // a request at or below this binding's newest one in this mission is a retry: the kept answer again, or nothing;
    // it never reaches the decision below (an old request cannot change who holds a vehicle)
    const uint32_t gen = g_netShared.table.BindingOf(NetSeats::SeatOfWire((uint8_t)seat)).generation;
    {
        Lease prev;
        const LeaseReplay::Verdict v = s_leaseReplay[seat].Check(gen, s_mission, l.request, &prev);
        if ( v != LeaseReplay::NEW )
        {
            printf("[PLAY] t=%d host: lease request %u of seat %d is not newer than %u: %s\n", Now(yw), l.request, seat,
                   s_leaseReplay[seat].watermark, v == LeaseReplay::REPLAY ? "its earlier answer again" : "dropped (no answer kept)");
            fflush(stdout);
            if ( v == LeaseReplay::REPLAY )
            {
                // a retry: answered from the live lease (a grant that lapsed meanwhile is not given again: the seat's
                // earlier lease went with it)
                if ( prev.kind == LK_GRANT && !(LeaseTable::SeatOk(seat) && s_hl[seat].on && s_hl[seat].lease == prev.lease) )
                {
                    Lease lapsed;
                    lapsed.kind = LK_REFUSE;
                    lapsed.why = LW_GONE;
                    lapsed.unit = prev.unit;
                    lapsed.request = prev.request;
                    prev = lapsed;
                    s_leaseReplay[seat].Note(l.request, lapsed);
                    printf("[PLAY] t=%d host: the grant of request %u (seat %d) has lapsed: refused now\n", Now(yw), l.request, seat);
                }
                SendLease(yw, prev, seat);
            }
            return;
        }
    }
    if ( !LeaseTable::SeatOk(seat) )
        return;
    // one lease each: asking again (another vehicle, or the same one) replaces this seat's own; the other seats'
    // leases stay as they are. Requests are taken one at a time in arrival order (the message loop): of two guests
    // asking for one unit in the same frame, the first is granted and the second finds it taken.
    // (the seat's current lease is kept until this request passed every check: a refusal leaves it as it is)
    NC_STACK_ypabact *u = OurUnit(yw, l.unit);
    NC_STACK_ypabact *hostUnit = HostPlayerUnit(yw);
    LeaseFacts f;
    f.mission = s_on && yw->_isNetGameStarted && yw->_levelInfo.State == TLevelInfo::STATE_PLAYING && yw->_userRobo;
    f.exists = u != nullptr || AnyUnit(yw, l.unit) != nullptr;
    f.ours = u != nullptr;
    const int holder = s_leases.HolderOf(l.unit);
    if ( u )
    {
        f.station = u == yw->_userRobo;
        f.gun = StationGun(yw, u);
        f.vehicle = IsVehicle(u);
        f.alive = Alive(u);
        f.busy = u->_status == BACT_STATUS_CREATE || u->_status == BACT_STATUS_BEAM;
        f.hostDrives = u == hostUnit || u == yw->_userUnit || u == yw->_viewerBact;
        f.otherSeat = holder != 0 && holder != seat;
    }
    const uint8_t why = LeaseDecide(f);
    Lease a;
    a.unit = l.unit;
    a.request = l.request;
    const int to = seat;
    if ( why != LW_OK )
    {
        a.kind = LK_REFUSE;
        a.why = why;
        if ( why == LW_TAKEN )
            printf("[PLAY] t=%d host: lease for unit 0x%08x (seat %d) refused: %s (%s)\n", Now(yw), l.unit, seat, WhyName(why),
                   holder ? fmt::sprintf("seat %d drives it", holder).c_str() : "the host player is in it");
        else
            printf("[PLAY] t=%d host: lease for unit 0x%08x (seat %d) refused: %s\n", Now(yw), l.unit, seat, WhyName(why));
        fflush(stdout);
        s_leaseReplay[seat].Note(l.request, a);
        SendLease(yw, a, to);
        return;
    }
    if ( s_hl[seat].on )
        HostEnd(yw, seat, LW_REPLACED, false);   // the new lease replaces the seat's old one only now
    HostLease &h = s_hl[seat];
    h = HostLease();
    h.on = true;
    h.seat = seat;
    h.unit = l.unit;
    h.gun = f.gun;
    h.lease = ++s_leaseCount;
    if ( !h.lease )
        h.lease = ++s_leaseCount;
    if ( !s_leases.Grant(seat, h.unit, h.lease, gen, h.gun) )
    {
        h = HostLease();   // cannot happen (checked above): kept as a guard against two leases on one unit
        return;
    }
    const int now = Now(yw);
    h.grantedAt = h.lastState = now;
    h.maxSpeed = h.gun ? 0.0 : MaxSpeed(u->_force, u->_airconst_static);
    h.move.Start(now, h.maxSpeed / 1000.0, MoveCap(h.maxSpeed), MoveCap(h.maxSpeed));
    h.mgun.Start(now, 1.25 / 1000.0, 1.0, 0.5);
    h.rate.Start(now, kStateBurst, kStateRefillMs);
    {
        // its weapon's own reload, as a player's shot is timed (a salvo's shots at once), never faster than 50 ms
        int refill = 1000, burst = 2;
        if ( u->_weapon >= 0 && (size_t)u->_weapon < yw->GetWeaponsProtos().size() )
        {
            const World::TWeapProto &w = yw->GetWeaponsProtos().at(u->_weapon);
            refill = std::max(50, (int)(w.shot_time_user * 0.8));
            burst = std::max(2, (int)w.salve_shots + 1) * std::max(1, (int)u->_num_weapons);
        }
        h.shots.Start(now, burst, refill);
    }
    SetCopy(seat, u);
    NoteSeatLease(seat, h.lease, h.unit);
    u->_fly_dir_length = 0.0;   // still until the guest's first state (the copy's own update carries the speed on)
    h.lastPos = u->_position;
    h.lastApplied = now;
    {
        const vec3d z = u->_rotation.AxisZ();
        h.lastNose[0] = z.x;
        h.lastNose[1] = z.y;
        h.lastNose[2] = z.z;
        h.lastNoseMs = now;
    }
    u->_old_pos = u->_position;
    u->_netRotation = u->_rotation;
    u->_netDRot = mat3x3();
    u->_lastFrmStamp = now;
    a.kind = LK_GRANT;
    a.lease = h.lease;
    printf("[PLAY] t=%d host: lease %u granted to seat %d: %s 0x%08x at %.0f,%.0f,%.0f (top speed bound %.0f/s); leases now %d\n", now,
           h.lease, seat, h.gun ? "station gun" : KindName(u), u->_gid, u->_position.x, u->_position.y, u->_position.z, h.maxSpeed,
           s_leases.Count());
    fflush(stdout);
    s_leaseReplay[seat].Note(l.request, a);
    SendLease(yw, a, to);
    g_takenCount = s_leases.Count();   // (taken at once, not only at the next frame)
#ifdef UA_TEST_HOOKS
    if ( getenv("UA_TEST_F7_ON_GRANT") )   // test aid: the host's free-look view tried on the unit in the grant's frame
        printf("[PLAY-TEST] t=%d host: F7 view into 0x%08x in the grant's frame: %s\n", now, u->_gid,
               ViewRefused(yw, u) ? "refused" : "ALLOWED");
#endif
    if ( h.gun )
    {
        h.mounts.Clear();
        h.mountSeq = 0;
        h.mountSentMs = INT_MIN;
        HostSendMount(yw, seat, u);   // mount 1 with the gun's aim: its driver is seeded from it
        h.lastNoseSeq = h.mountSeq;
    }
}

// host: how this vehicle aims when a player drives it (its own user layer)
int AimKindOf(const NC_STACK_ypabact *u)
{
    if ( u->_bact_type == BACT_TYPES_TANK || u->_bact_type == BACT_TYPES_HOVER )
        return AIM_TURRET;
    if ( u->_bact_type == BACT_TYPES_CAR )
        return AIM_PITCH;
    return AIM_FORWARD;
}

// host: a reported aim (the vehicle's own frame at firing), checked against its firing geometry; the world direction to
// fire along (its own nose for vehicles that only fire ahead). False = not a direction this gun can fire along.
bool HostAim(const NC_STACK_ypabact *u, const float d[3], vec3d *out)
{
    const int kind = AimKindOf(u);
    const vec3d nose = u->_rotation.AxisZ();
    if ( kind == AIM_FORWARD )
    {
        *out = nose;
        return true;   // the nose is the aim; nothing the guest says about it is used
    }
    // the aim in the vehicle's own frame at the moment it fired (ToLocal), turned back with the host's own pose
    const double l = std::sqrt((double)d[0] * d[0] + (double)d[1] * d[1] + (double)d[2] * d[2]);
    if ( !(l > 0.001) || !AimOk(kind, d[0] / l, d[1] / l, d[2] / l) )
        return false;
    *out = (u->_rotation.AxisX() * (d[0] / l) + u->_rotation.AxisY() * (d[1] / l) + nose * (d[2] / l));
    return true;
}

// host: a target unit a player's sight could have picked: alive, not a missile, an enemy, seen by the station's side
NC_STACK_ypabact *HostTarget(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u, uint32_t gid)
{
    NC_STACK_ypabact *t = AnyUnit(yw, gid);
    if ( !Alive(t) || t->_bact_type == BACT_TYPES_MISSLE || t->_status == BACT_STATUS_CREATE ||
         t->_status == BACT_STATUS_BEAM || Relations::Friendly(u->_owner, t->_owner) || !Orders::SideSees(yw, t, u->_owner) )
        return nullptr;
    return t;
}

// host: a shot of the leased vehicle, fired here from the host's own vehicle (every hit it makes is decided here):
// the weapon must be its own, the reload its own (player's) rate, the aim within its firing geometry; the muzzle,
// the launch flags and the target's eligibility are the host's
// a station gun on its mount as the station's hull is now (its own aim kept); test builds: where it fired from
void PlaceOnMount(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u, const char *why)
{
    NC_STACK_yparobo *r = yw ? dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo) : nullptr;
    if ( !r || u->_parent != r )
        return;
    for ( const World::TRoboGun &rg : r->GetGuns() )
        if ( rg.gun_obj == u )
        {
            const vec3d at = r->_position + r->_rotation.Transpose().Transform(rg.pos);
#ifdef UA_TEST_HOOKS
            if ( why )
                printf("[FLY] t=%d host: gun 0x%08x (%s) fires from its mount as the hull is now: %.1f %.1f %.1f (it stood %.2f "
                       "away before), station heading %.3f\n", Now(yw), u->_gid, why, at.x, at.y, at.z, (at - u->_position).length(),
                       std::atan2(-r->_rotation.m20, r->_rotation.m22));
#else
            (void)why;
#endif
            u->_position = at;
            u->_old_pos = at;
            return;
        }
}

void HostShot(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact *u, const Shot &h)
{
    HostLease &s_hl1 = s_hl[seat];
    if ( (int)h.weapon != u->_weapon || u->_weapon < 0 || (size_t)u->_weapon >= yw->GetWeaponsProtos().size() )
    {
        s_hl1.shotsRefused++;
        printf("[PLAY] t=%d host: shot with weapon %d refused (the vehicle carries %d)\n", Now(yw), (int)h.weapon, u->_weapon);
        return;
    }
    vec3d aim;
    if ( !HostAim(u, h.dir, &aim) )
    {
        s_hl1.shotsRefused++;
        s_hl1.aimRefused++;
        if ( s_hl1.aimRefused <= 3 )
            printf("[PLAY] t=%d host: shot refused: its aim (%.2f %.2f %.2f) is not one this vehicle's gun can fire along\n",
                   Now(yw), h.dir[0], h.dir[1], h.dir[2]);
        return;
    }
    if ( !s_hl1.shots.Take(Now(yw)) )
    {
        s_hl1.shotsRefused++;
        return;
    }
    bact_arg79 a;
    a.weapon = u->_weapon;
    if ( s_hl1.gun )
    {
        // a station that flies: the gun stands on its mount as the hull is now, before it fires
        if ( StationFlightGame::Flies() )
            PlaceOnMount(yw, u, "the host's shot");
        // a station gun: as its own user layer fires it (src/ypagun.cpp User_layer): along its nose from its muzzle
        a.direction = u->_rotation.AxisZ();
        a.start_point = u->_fire_pos;
        a.flags = 2;
        a.g_time = u->_clock;
        a.target.pbact = nullptr;
        NC_STACK_ypabact *gt = h.targetKind == BACT_TGT_TYPE_UNIT ? HostTarget(yw, u, h.target) : nullptr;
        if ( gt )
        {
            a.tgType = BACT_TGT_TYPE_UNIT;
            a.target.pbact = gt;
            a.tgt_pos = gt->_position;
        }
        else
        {
            a.tgType = BACT_TGT_TYPE_CELL;
            a.tgt_pos = u->_position + u->_rotation.AxisZ() * (World::CVSectorLength * 3.0);
        }
        const int gwt = u->_weapon_time;
        u->_weapon_time = 0;   // the reload was checked above, at the player's rate
        if ( u->LaunchMissile(&a) )
            s_hl1.shotsFired++;
        else
            u->_weapon_time = gwt;
        return;
    }
    const int kind = AimKindOf(u);
    a.direction = kind == AIM_FORWARD ? vec3d(0.0, 0.0, 0.0) : aim;   // 0 = along the nose, as the aircraft's own layer
    if ( u->_bact_type == BACT_TYPES_UFO )
        a.direction = aim;
    // the vehicle's own muzzles, left and right in turn (as its user layer alternates them)
    s_hl1.muzzle ^= 1;
    a.start_point = vec3d(s_hl1.muzzle ? u->_fire_pos.x : -u->_fire_pos.x, u->_fire_pos.y, u->_fire_pos.z);
    a.flags = u->_bact_type == BACT_TYPES_UFO ? 0 : 2;   // the user layers' own flags; never "ignore buildings"
    a.g_time = u->_clock;
    a.target.pbact = nullptr;
    NC_STACK_ypabact *t = h.targetKind == BACT_TGT_TYPE_UNIT ? HostTarget(yw, u, h.target) : nullptr;
    if ( t )
    {
        a.tgType = BACT_TGT_TYPE_UNIT;
        a.target.pbact = t;
        a.tgt_pos = t->_position;
    }
    else if ( u->_bact_type == BACT_TYPES_UFO )
    {
        a.tgType = BACT_TGT_TYPE_NONE;
        a.tgt_pos = aim;
    }
    else
    {
        a.tgType = BACT_TGT_TYPE_DRCT;   // straight along the aim
        a.tgt_pos = aim;
    }
    const int wt = u->_weapon_time;
    u->_weapon_time = 0;   // the reload was checked above, at the player's rate
    if ( u->LaunchMissile(&a) )
        s_hl1.shotsFired++;
    else
        u->_weapon_time = wt;
}

// host: the leased vehicle's machine gun, aimed as its gun can aim, an amount within its budget
void HostMinigun(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact *u, const State &s)
{
    vec3d aim;
    HostLease &h = s_hl[seat];
    // a station gun's machine gun fires along its nose (its own user layer); a vehicle's needs a machine gun
    if ( (u->_mgun == -1 && !h.gun) || !HostAim(u, s.mgunDir, &aim) || !h.mgun.Take(s.mgun, Now(yw)) )
    {
        h.shotsRefused++;
        return;
    }
    bact_arg105 a;
    a.field_0 = aim;
    a.field_C = s.mgun;
    a.field_10 = u->_clock;
    u->FireMinigun(&a);
}

// host: a guest drives a squad leader: its followers keep their formation on it, or join its fight, as a leader a player
// drives at the host would lead them (the leader's own update does this only for the viewer; this one is a copy here)
void HostLeadFollowers(NC_STACK_yparobo *station, NC_STACK_ypabact *u)
{
    // (the copy's own status is not kept up by a user layer here: alive and not being made or beaming is enough)
    if ( u->_parent != station || u->_kidList.empty() || !Alive(u) || u->_status == BACT_STATUS_CREATE ||
         u->_status == BACT_STATUS_BEAM || u->_primTtype == BACT_TGT_TYPE_NONE )
        return;
    vec3d tv = u->_primTtype == BACT_TGT_TYPE_UNIT && u->_primT.pbact ? u->_primT.pbact->_position - u->_position
                                                                       : u->_primTpos - u->_position;
    if ( tv.length() > 2000.0 )
        tv.y = 0;
    const bool doFight = tv.length() < 800.0;
    int unitId = 0;
    setTarget_msg t;
    for ( NC_STACK_ypabact *node : u->_kidList )
    {
        if ( node->_status != BACT_STATUS_DEAD )
        {
            if ( doFight )
            {
                t.tgt_type = u->_primTtype;
                t.priority = 0;
                t.tgt.pbact = u->_primT.pbact;
                t.tgt_pos = u->_primTpos;
            }
            else
            {
                bact_arg94 f;
                f.field_0 = unitId;
                u->GetFormationPosition(&f);
                t.tgt_type = BACT_TGT_TYPE_FRMT;
                t.priority = 0;
                t.tgt_pos = f.pos1;
            }
            node->SetTarget(&t);
        }
        unitId++;
    }
}

// host: apply one state of the leased vehicle to its copy (the copy's own update carries it on between states)
void HostApply(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact *u, const State &s)
{
    HostLease &h = s_hl[seat];
    mat3x3 r;
    if ( h.gun )
    {
        // a station gun: only its aim (checked); where it stands is its mount on the host's station
        r.m00 = s.rot[0]; r.m01 = s.rot[1]; r.m02 = s.rot[2];
        r.m10 = s.rot[3]; r.m11 = s.rot[4]; r.m12 = s.rot[5];
        r.m20 = s.rot[6]; r.m21 = s.rot[7]; r.m22 = s.rot[8];
        u->_rotation = r;
        u->_netRotation = r;
        u->_netDRot = mat3x3();
        u->_fly_dir_length = 0.0;
        h.lastApplied = yw->_timeStamp;
        u->_lastFrmStamp = yw->_timeStamp;
        return;
    }
    const vec3d p(s.pos[0], s.pos[1], s.pos[2]);
    const vec3d v(s.vel[0], s.vel[1], s.vel[2]);
    u->_position = p;
    u->_old_pos = p;
    const double len = v.length();
    u->_fly_dir_length = CapSpeed(len, h.maxSpeed);   // the copy is carried on at the vehicle's top speed at most
    h.lastPos = p;
    h.lastApplied = yw->_timeStamp;
    if ( len > 0.0001 )
        u->_fly_dir = v / len;
    r.m00 = s.rot[0]; r.m01 = s.rot[1]; r.m02 = s.rot[2];
    r.m10 = s.rot[3]; r.m11 = s.rot[4]; r.m12 = s.rot[5];
    r.m20 = s.rot[6]; r.m21 = s.rot[7]; r.m22 = s.rot[8];
    u->_rotation = r;
    u->_netRotation = r;
    u->_netDRot = mat3x3();
    if ( s.flags & STF_LAND )
        u->_status_flg |= BACT_STFLAG_LAND;
    else
        u->_status_flg &= ~BACT_STFLAG_LAND;
    if ( s.flags & STF_NORENDER )
        u->_status_flg |= BACT_STFLAG_NORENDER;
    else
        u->_status_flg &= ~BACT_STFLAG_NORENDER;
    u->_lastFrmStamp = yw->_timeStamp;
}

// ---- who drives what: the host tells every guest (CK_TAKEN) ----
// what the host knows now: its own player's unit (a vehicle or a gun; the station is nobody's) and every lease
Occupancy HostDrivers(NC_STACK_ypaworld *yw)
{
    Occupancy o;
    if ( NC_STACK_ypabact *mine = HostPlayerUnit(yw) )
        if ( Alive(mine) && OurUnit(yw, mine->_gid) )
            o.Add(g_netShared.mySeat, mine->_bact_type == BACT_TYPES_GUN ? OK_GUN : OK_VEHICLE, mine->_gid);
    for ( int st = 1; st <= kLeaseSeats; st++ )
        if ( s_leases.Holds(st) )
            o.Add((uint8_t)st, s_leases.row[st].gun ? OK_GUN : OK_VEHICLE, s_leases.row[st].unit);
    return o;
}

// on every change at once (reliable), and the same view every kTakenResendMs (unreliable): a guest that missed one
// has the current view within two seconds
void HostOccupancy(NC_STACK_ypaworld *yw, bool force = false)
{
    if ( !yw->_isNetGameStarted )
        return;
    const int now = Now(yw);
    Occupancy o = HostDrivers(yw);
    // force: a new revision even when the set looks the same (an empty set after the last driver left during a hold
    // would otherwise keep the old revision, which every guest rejects as not newer)
    const bool changed = force || !o.SameAs(s_occSent) || s_occRevision == 0;
    if ( !changed && s_occLastSend != INT_MIN && now - s_occLastSend < kTakenResendMs && now >= s_occLastSend )
        return;
    if ( changed )
    {
        s_occRevision = s_occRevision + 1 ? s_occRevision + 1 : 1;
        std::string t;
        for ( int i = 0; i < o.count; i++ )
            t += fmt::sprintf(" seat %d %s 0x%08x;", o.who[i].seat, o.who[i].kind == OK_GUN ? "gun" : "unit", o.who[i].unit);
        printf("[PLAY] t=%d host: drivers now (revision %u):%s\n", now, s_occRevision, t.empty() ? " none" : t.c_str());
        fflush(stdout);
    }
    o.revision = s_occRevision;
    s_occSent = o;
    s_occLastSend = now;
    uint8_t b[kTakenMax];
    const uint16_t n = EncodeTaken(o, b);
    CoopControl::SendToActive(yw, kTakenKind, b, n, changed);   // (a friend still joining gets it once it is in)
}

// a guest: the host's view (only a newer revision of this mission counts)
bool OnTaken(const CoopControl::Inbound &in)
{
    if ( !s_on || !g_netShared.Guest() || in.msg.mission != s_mission || !s_mission )
        return false;
    Occupancy o;
    if ( !DecodeTaken(in.msg.payload, in.msg.payloadBytes, &o) )
        return false;
    if ( s_occTaken.revision && !SerialNewer(o.revision, s_occTaken.revision) )
        return true;   // an older or repeated view: heard, nothing changes
    const bool changed = !o.SameAs(s_occTaken);
    s_occTaken = o;
    g_takenCount = 0;
    for ( int i = 0; i < o.count; i++ )
        g_takenCount += o.who[i].seat != g_netShared.mySeat ? 1 : 0;
    if ( changed )
    {
        std::string t;
        for ( int i = 0; i < o.count; i++ )
            t += fmt::sprintf(" seat %d %s 0x%08x;", o.who[i].seat, o.who[i].kind == OK_GUN ? "gun" : "unit", o.who[i].unit);
        printf("[PLAY] t=%d guest: drivers (revision %u):%s\n", Now(in.yw), o.revision, t.empty() ? " none" : t.c_str());
        fflush(stdout);
    }
    return true;
}

// ---- a driven station gun's mount: host -> the driving seat (CK_MOUNT) ----
Mount MountOf(NC_STACK_ypabact *u)
{
    Mount m;
    m.unit = u ? u->_gid : 0;
    if ( NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(u) )
    {
        const float b[3] = {(float)g->_gunBasis.x, (float)g->_gunBasis.y, (float)g->_gunBasis.z};
        const float a[3] = {(float)g->_gunRott.x, (float)g->_gunRott.y, (float)g->_gunRott.z};
        for ( int i = 0; i < 3; i++ )
        {
            m.basis[i] = b[i];
            m.axis[i] = a[i];
        }
        const mat3x3 &r = g->_rotation;
        const float aim[9] = {(float)r.m00, (float)r.m01, (float)r.m02, (float)r.m10, (float)r.m11, (float)r.m12,
                              (float)r.m20, (float)r.m21, (float)r.m22};
        for ( int i = 0; i < 9; i++ )
            m.aim[i] = aim[i];
    }
    return m;
}

bool SameMount(const Mount &a, const Mount &b)
{
    if ( a.unit != b.unit )
        return false;
    for ( int i = 0; i < 3; i++ )
        if ( std::fabs(a.basis[i] - b.basis[i]) > 1e-4f || std::fabs(a.axis[i] - b.axis[i]) > 1e-4f )
            return false;
    return true;
}

void SetRows(NC_STACK_ypabact *u, const float rows[9])
{
    u->_rotation.m00 = rows[0]; u->_rotation.m01 = rows[1]; u->_rotation.m02 = rows[2];
    u->_rotation.m10 = rows[3]; u->_rotation.m11 = rows[4]; u->_rotation.m12 = rows[5];
    u->_rotation.m20 = rows[6]; u->_rotation.m21 = rows[7]; u->_rotation.m22 = rows[8];
    u->_viewer_rotation = u->_rotation;
}

constexpr int kMountResendMs = 1000;   // the current mount (with the gun's aim here) again to its driver

// the host: a gun lease's mount to its driver: a new number on every change (at most every kMountSendMs, reliable),
// the current one again every kMountResendMs (unreliable); each carries the gun's aim here for seeding
void HostSendMount(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact *u, bool force)
{
    HostLease &h = s_hl[seat];
    const int now = Now(yw);
    Mount m = MountOf(u);
    const Mount *cur = h.mounts.Current();
    // force (the end of a shared pause): a new number, guaranteed, even when the gun did not move
    const bool changed = force || !cur || !SameMount(m, *cur);
    const bool recent = h.mountSentMs != INT_MIN && now - h.mountSentMs >= 0;
    if ( changed )
    {
        if ( !force && cur && recent && now - h.mountSentMs < kMountSendMs )
            return;   // a turn in progress: the next number a moment later
        h.mountSeq = h.mountSeq >= 65535 ? 1 : h.mountSeq + 1;
        m.seq = h.mountSeq;
        m.lease = h.lease;
        h.mounts.Add(m);
        if ( cur )
            printf("[PLAY] t=%d host: mount %u of gun 0x%08x (seat %d): basis %.3f %.3f %.3f\n", now, m.seq, m.unit, seat,
                   m.basis[0], m.basis[1], m.basis[2]);
    }
    else
    {
        if ( recent && now - h.mountSentMs < kMountResendMs )
            return;
        m.seq = cur->seq;
        m.lease = h.lease;
    }
    if ( !SeatHere(seat) )
        return;
    uint8_t b[kMountBytes];
    EncodeMount(m, b);
    CoopControl::SendToSeat(yw, NetSeats::SeatOfWire((uint8_t)seat), kMountKind, b, kMountBytes, changed);
    h.mountSentMs = now;
}

// a guest: its gun on the host's mount. Not yet seeded for this lease: aim and axes both from the host's message (a
// replicated aim is never paired with stale axes); seeded: its own aim keeps its place relative to the mount
void GuestApplyMount(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u, const Mount &m)
{
    NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(u);
    if ( !g )
        return;
    if ( s_gl.mountReady && !SerialNewer(m.seq, s_gl.mount.seq) )
        return;   // not newer than the mount the aim is on
    if ( !s_gl.mountReady )
        SetRows(u, m.aim);
    else
    {
        float rows[9] = {(float)g->_rotation.m00, (float)g->_rotation.m01, (float)g->_rotation.m02,
                         (float)g->_rotation.m10, (float)g->_rotation.m11, (float)g->_rotation.m12,
                         (float)g->_rotation.m20, (float)g->_rotation.m21, (float)g->_rotation.m22};
        if ( StationFlightGame::Flies() )
        {
            // (the aim is on the gun's live axes, which turned with the hull since the last mount)
            const float lb[3] = {(float)g->_gunBasis.x, (float)g->_gunBasis.y, (float)g->_gunBasis.z};
            const float la[3] = {(float)g->_gunRott.x, (float)g->_gunRott.y, (float)g->_gunRott.z};
            RemountAim(rows, lb, la, m.basis, m.axis);
        }
        else
            RemountAim(rows, s_gl.mount.basis, s_gl.mount.axis, m.basis, m.axis);
        SetRows(u, rows);
    }
    g->_gunBasis = vec3d(m.basis[0], m.basis[1], m.basis[2]);
    g->_gunRott = vec3d(m.axis[0], m.axis[1], m.axis[2]);
    printf("[PLAY] t=%d guest: gun 0x%08x %s mount %u of lease %u (basis %.3f %.3f %.3f)\n", Now(yw), u->_gid,
           s_gl.mountReady ? "re-mounted on" : "seeded (aim and axes) from", m.seq, m.lease, m.basis[0], m.basis[1], m.basis[2]);
    fflush(stdout);
    s_gl.mount = m;
    s_gl.mountReady = true;
}

bool OnMount(const CoopControl::Inbound &in)
{
    if ( !s_on || !g_netShared.Guest() || in.msg.mission != s_mission || !s_mission )
        return false;
    Mount m;
    if ( !DecodeMount(in.msg.payload, in.msg.payloadBytes, &m) )
        return false;
    if ( s_gl.step == G_HELD && m.unit == s_gl.unit && m.lease == s_gl.lease )
    {
        if ( NC_STACK_ypabact *u = OurUnit(in.yw, m.unit) )
            GuestApplyMount(in.yw, u, m);
        return true;
    }
    // a mount ahead of its grant (or during a rebind): kept for that lease, taken when it holds it
    if ( KeepEarlyMount(s_earlyMount, m) )
        s_earlyMount = m;
    return true;
}

// a guest that now holds a gun lease (grant, switch, rebind): seeded from a mount kept for that lease, if any
void GuestSeedFromKept(NC_STACK_ypaworld *yw, NC_STACK_ypabact *u)
{
    s_gl.mountReady = false;
    if ( u && u->_bact_type == BACT_TYPES_GUN && s_earlyMount.lease == s_gl.lease && s_earlyMount.unit == u->_gid )
        GuestApplyMount(yw, u, s_earlyMount);
}

// the four-seat control kinds of the co-op control channel (src/coop_control.h, 28..31): registered once, before the
// first shared mission; the checker measures each message (size, direction, seat, phase, mission) before OnTaken runs
void RegisterControlKinds()
{
    static bool done = false;
    if ( done )
        return;
    done = true;
    NetMsgCheck::ControlKind k;
    k.kind = kTakenKind;
    k.version = 1;
    k.minPayload = kTakenHead;
    k.maxPayload = kTakenMax;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = true;   // on change; the periodic repeat goes unreliable
    k.name = "drivers";
    if ( !CoopControl::Register(k, OnTaken) )
        printf("[PLAY] the drivers control kind %d could not be registered\n", (int)kTakenKind);
    k = NetMsgCheck::ControlKind();
    k.kind = kMountKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kMountBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = true;   // on change; the periodic repeat goes unreliable
    k.name = "gun mount";
    if ( !CoopControl::Register(k, OnMount) )
        printf("[PLAY] the gun mount control kind %d could not be registered\n", (int)kMountKind);
}

// ---- ADAPTER for per-player kill credit (the kill credit's src/coop_report_net.h, when it is in this build) ----
// The kill credit asks, when a shot is fired on the host, whose lease drove the unit: slot 1..3 (the guest's table
// seat) or -1 (its default knew one lease only). Built with or without that part: without it, nothing here is
// compiled in.
#if defined(__has_include)
#if __has_include("coop_report_net.h")
#define UA_CONTROL_HAS_COOP_REPORT 1
#endif
#endif
#ifdef UA_CONTROL_HAS_COOP_REPORT
int CreditLeaseSlot(const NC_STACK_ypabact *u)
{
    // the live lease table: the guest seat that drives this unit (vehicle or station gun) now
    const int seat = u ? NetSeats::SeatOfWire((uint8_t)DriverSeatOf(u->_gid)) : NetSeats::kNone;
    return NetSeats::GuestSeat(seat) ? seat : -1;   // table seat 1..3 = the report's slot
}
// the participant in a report slot: the session registry's own number for that seat (the same numbers the session
// flow gives the kill tally's roster, src/coop_flow_net.h), 0 when the seat is empty
uint32_t CreditParticipant(int slot)
{
    if ( !NetSeats::Valid(slot) )
        return 0;
    const NetSeats::Slot &sl = g_netShared.table.slots[slot];
    return (slot == NetSeats::kHostSeat ? sl.Bound() : sl.Admitted()) ? sl.participant : 0;
}
#endif
void CreditAdapterBind()
{
#ifdef UA_CONTROL_HAS_COOP_REPORT
    // the one kill-credit adapter: who drove a unit from the live leases, the participant from the registry
    CoopReportNet::SetResolvers(CreditLeaseSlot, CreditParticipant);
    printf("[PLAY] host: kill credit asks the leases who drove a unit\n");
#endif
}

#ifdef UA_TEST_HOOKS
void TestFrame(NC_STACK_ypaworld *yw);
void TestInput(NC_STACK_ypaworld *yw);
void TestHostLine(NC_STACK_ypaworld *yw);
#endif
}

// ---- the unit's update ----------------------------------------------------------------------------------------------
bool SimulatedHere(const NC_STACK_ypabact *u)
{
    // the guest drives it; once it is dead or dying its end comes from the host (a copy again)
    return u && g_leased == u && s_gl.step == G_HELD && Alive(u);
}

// the host has copies (g_copyCount), a guest its own vehicle (g_leased); never both on one machine
bool CopyHereSlow(const NC_STACK_ypabact *u)
{
    if ( g_copyCount )
        return IsCopy(u);
    if ( u->_bact_type == BACT_TYPES_MISSLE )
        return false;
    return u != g_leased || !SimulatedHere(u);
}

bool UpdateHereSlow(const NC_STACK_ypabact *u)
{
    if ( g_copyCount )
        return !IsCopy(u);
    return SimulatedHere(u);
}

bool TakenSlow(const NC_STACK_ypabact *u)
{
    if ( !u || !s_on )
        return false;
    if ( g_netShared.Host() )
        return s_leases.HolderOf(u->_gid) != 0;
    const int seat = s_occTaken.SeatOf(u->_gid);
    return seat != 0 && seat != g_netShared.mySeat;
}

// ---- binding ------------------------------------------------------------------------------------------------------
void MissionStart(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() || s_on )
        return;
    s_yw = yw;
    s_on = true;
    for ( HostLease &h : s_hl )
        h = HostLease();
    s_leases.Clear();
    ClearCopies();
    s_occSent = Occupancy();
    s_occTaken = Occupancy();
    s_occLastSend = INT_MIN;
    s_occRevision = 0;
    g_takenCount = 0;
    RegisterControlKinds();
    s_gl = GuestLease();
    s_pend.Clear();
    s_earlyMount = Mount();
    s_buildSeqs.Clear();
    s_placements.Clear();
    s_reorderRev = 0;
    s_reask = Reask();
    s_ackSent = false;
    s_deferredLeases.clear();
    g_guestOutcome.Clear();   // a new mission: the last one's result is gone
    for ( bool &n : s_seatNoted )
        n = false;
    SetLeased(nullptr);
    CoopTactical::MissionStart(yw);   // players' marks, station gauges and messages (src/coop_tactical.h)
    CoopTargets::MissionStart(yw);    // the shared squads' targets and routes on the guests (src/coop_targets.h)
    CoopDifficultyGame::MissionStart(yw);   // the mission's difficulty, fixed until its end (src/coop_difficulty_game.h)
    StationFlightGame::MissionStart(yw);    // ... and its station movement (src/station_flight_game.h)
    StationTurnGame::MissionStart(yw);      // ... and its station turning (src/station_turn_game.h)
    CoopPing::MissionStart(yw);             // the players' pings (src/coop_ping.h)
    if ( g_netShared.Host() )
    {
        CreditAdapterBind();   // per-player kill credit asks the leases who drove a unit (src/coop_report_net.h)
        // the start's id (src/coop_flow.h, made before LOAD); else a number no earlier mission is likely to have had
        s_mission = g_netShared.startId ? g_netShared.startId
                                        : (SDL_GetTicks() * 2654435761u) ^ ((uint32_t)g_netShared.level << 24) ^ (uint32_t)(uintptr_t)yw;
        if ( !s_mission )
            s_mission = 1;
        s_lastAnnounce = INT_MIN;
        RemoteOrders::BindHost(ResultReply, nullptr);
        printf("[PLAY] host: guests' orders and drive leases taken (level %d, mission number %08x); leases %d, occupants %d, "
               "build sectors %zu, regroup revision %u\n", g_netShared.level, s_mission, s_leases.Count(), (int)g_takenCount,
               s_buildSeqs.last.size(), s_reorderRev);
    }
    else
    {
        s_mission = g_netShared.startId;   // the start's id from LOAD (the host's announcement says the same)
        RemoteOrders::BindGuest(OrderSend, nullptr);
        printf("[PLAY] guest: orders go to the host (level %d)\n", g_netShared.level);
    }
    fflush(stdout);
}

void MissionStop(NC_STACK_ypaworld *yw)
{
    if ( !s_on )
        return;
    printf("[PLAY] %s: mission over: leases %d, occupants %d, build sectors %zu, placed units %zu, regroup revision %u; "
           "all cleared\n", g_netShared.Host() ? "host" : "guest", s_leases.Count(), (int)g_takenCount, s_buildSeqs.last.size(),
           s_placements.rev.size(), s_reorderRev);
    CoopTactical::MissionStop(yw);
    CoopTargets::MissionStop(yw);
    CoopDifficultyGame::MissionStop(yw);
    StationFlightGame::MissionStop(yw);
    StationTurnGame::MissionStop(yw);
    CoopPing::MissionStop(yw);
    CoopSaveNet::MissionStopped(yw);
    HostEndAll(yw, LW_END);
    s_deferredLeases.clear();
    s_occSent = Occupancy();
    s_occTaken = Occupancy();
    g_takenCount = 0;
    if ( s_gl.step != G_NONE )
        GuestEnd(yw, "mission end", false, -1, false);   // the world is taken down: no view switch
    s_pend.Clear();
    s_earlyMount = Mount();
    s_buildSeqs.Clear();
    s_placements.Clear();
    s_reorderRev = 0;
    s_reask = Reask();
    RemoteOrders::UnbindHost();
    RemoteOrders::UnbindGuest();
    s_held.Clear();
    if ( g_netShared.Guest() )
    {
        int lvl = 0;
        static const char *names[] = {"none", "won", "lost", "host left", "ended by the host", "restart", "return to the lobby"};
        const uint8_t o = g_guestOutcome.Peek(&lvl);
        printf("[PLAY] guest: the mission's result kept after the mission: %s (level %d)\n", o <= 6 ? names[o] : "?", lvl);
        fflush(stdout);
    }
    s_on = false;
    s_mission = 0;
    s_yw = nullptr;
    SetLeased(nullptr);
    ClearCopies();
}

uint8_t HostStillDrivable(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact **out);   // below, with the reports

// ---- each frame -----------------------------------------------------------------------------------------------------
// the host, when a shared pause ends (src/coop_flow_net.h): every gun driver gets its mount again and every guest the
// drivers' view, at once and guaranteed, before the play after the pause is taken; the leases and their bindings stay
// (their expiry runs on game time, which the pause held). The counters say what was refused up to now.
void HostSnapshotEnded(NC_STACK_ypaworld *yw)
{
    if ( !s_on || !g_netShared.Host() )
    {
        s_deferredLeases.clear();
        return;
    }
    // the lease messages that came during the snapshot hold, in arrival order, from bindings still in their seats
    std::vector<DeferredLease> todo;
    todo.swap(s_deferredLeases);
    for ( const DeferredLease &d : todo )
        if ( g_netShared.table.SeatOfBinding(d.b) == NetSeats::SeatOfWire((uint8_t)d.seat) )
            OnLease(yw, d.seat, d.body);
    if ( !todo.empty() )
        printf("[PLAY] t=%d host: %zu lease message(s) held during the snapshot taken now\n", Now(yw), todo.size());
}

void HostPublishOccupancy(NC_STACK_ypaworld *yw)
{
    if ( !s_on || !g_netShared.Host() )
        return;
    s_occLastSend = INT_MIN;
    HostOccupancy(yw, true);
    yw->_netDriver->FlushBroadcastBuffer();
}

std::vector<std::pair<uint16_t, uint16_t>> BuildSeqsSnapshot()
{
    std::vector<std::pair<uint16_t, uint16_t>> out;
    for ( size_t i = 0; i < s_buildSeqs.last.size() && i < 65536; i++ )
        if ( s_buildSeqs.last[i] )
            out.push_back(std::make_pair((uint16_t)i, s_buildSeqs.last[i]));
    return out;
}

void SeedReplication(NC_STACK_ypaworld *yw, const std::vector<std::pair<uint16_t, uint16_t>> &seqs, uint32_t reorderRev,
                     const std::vector<uint32_t> &units)
{
    if ( !s_on || !g_netShared.Guest() )
        return;
    for ( const auto &q : seqs )
        s_buildSeqs.Take(q.first, q.second);
    if ( reorderRev )
        for ( uint32_t gid : units )
            s_placements.Take(gid, reorderRev);
    printf("[PLAY] t=%d guest: build numbers of %zu sector(s) and regroup revision %u for %zu unit(s) as the host had them\n", Now(yw),
           seqs.size(), reorderRev, units.size());
    fflush(stdout);
}

uint16_t BuildSeqOf(uint32_t cell)
{
    return cell < s_buildSeqs.last.size() ? s_buildSeqs.last[cell] : 0;
}

uint32_t PlacementOf(uint32_t gid)
{
    for ( const auto &e : s_placements.rev )
        if ( e.first == gid )
            return e.second;
    return 0;
}

void HostResumed(NC_STACK_ypaworld *yw)
{
    if ( !s_on || !g_netShared.Host() )
        return;
    for ( int st = 1; st <= kLeaseSeats; st++ )
    {
        HostLease &h = s_hl[st];
        if ( !h.on )
            continue;
        printf("[PLAY] t=%d host: resume: lease %u (%s 0x%08x, seat %d) kept; so far %u reports used, %u moves refused, %u aims "
               "without a mount, %u shots refused\n", Now(yw), h.lease, h.gun ? "station gun" : "unit", h.unit, st, h.used, h.refusedMove,
               h.missingAim, h.shotsRefused);
        if ( h.gun )
        {
            NC_STACK_ypabact *u = OurUnit(yw, h.unit);
            h.mountSentMs = INT_MIN;
            if ( u )
                HostSendMount(yw, st, u, true);
        }
    }
    s_occSent = Occupancy();   // the drivers' view again as a change (a new revision, guaranteed, also when empty)
    s_occLastSend = INT_MIN;
    HostOccupancy(yw, true);
    yw->_netDriver->FlushBroadcastBuffer();
    fflush(stdout);
}

void GuestPauseBoundary(NC_STACK_ypaworld *yw, bool resumed)
{
    if ( !s_on || !g_netShared.Guest() )
        return;
    const size_t dropped = s_gl.shots.size();
    s_gl.shots.clear();   // nothing fired before the boundary is sent after it
    s_gl.mgun = 0.0f;
    if ( !resumed )
    {
        // what this guest has as the pause begins: the host's fresh view and mount at its end are newer than these
        s_gl.holdSeen = true;
        s_gl.resumeOcc = s_occTaken.revision;
        s_gl.resumeMount = (uint16_t)s_gl.mount.seq;
    }
    else if ( s_gl.step == G_HELD && s_gl.holdSeen )
    {
        s_gl.resumeWait = true;
        s_gl.resumeAt = Now(yw);
    }
    if ( resumed )
        s_gl.holdSeen = false;
    printf("[PLAY] t=%d guest: pause %s: %zu queued shot(s) dropped%s\n", Now(yw), resumed ? "ended" : "began", dropped,
           resumed && s_gl.resumeWait ? "; reports wait for the host's fresh drivers' view and mount" : "");
    fflush(stdout);
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !s_on )
        return;
    s_yw = yw;
    const int now = Now(yw);
#ifdef UA_TEST_HOOKS
    TestFrame(yw);
#endif
    CoopTactical::Frame(yw);
    CoopTargets::Frame(yw);
    CoopPing::Frame(yw);
    if ( g_netShared.Host() )
    {
        // the mission number: at once, then every 2 s (a guest that missed it can still order)
        if ( yw->_isNetGameStarted && (s_lastAnnounce == INT_MIN || now - s_lastAnnounce >= 2000 || now < s_lastAnnounce) )
        {
            s_lastAnnounce = now;
            Lease l;
            l.kind = LK_MISSION;
            SendLease(yw, l, kToAll);
        }
        for ( int st = 1; st <= NetShared::kSeats; st++ )
            if ( st != g_netShared.mySeat && g_netShared.seats[st].gone && !s_seatNoted[st] )
            {
                s_seatNoted[st] = true;
                SeatGone(yw, st);   // its queued orders and its lease end
            }
        // each guest's lease by itself: one ending never touches another's
        for ( int st = 1; st <= kLeaseSeats; st++ )
        {
            HostLease &h = s_hl[st];
            if ( !h.on )
                continue;
            NC_STACK_ypabact *u = nullptr;
            const uint8_t still = HostStillDrivable(yw, st, &u);
            if ( still != LW_OK )
                HostEnd(yw, st, still, true);   // destroyed or gone (the host decided it), beaming (the gate takes it), ...
            else if ( !NetShared::SeatValid(st) || g_netShared.seats[st].gone )
                HostEnd(yw, st, LW_GONE, true);
            else if ( now - h.lastState > kSilentMs )
                HostEnd(yw, st, LW_GONE, true);
            else if ( u == yw->_viewerBact || u == HostPlayerUnit(yw) )
                HostEnd(yw, st, LW_TAKEN, true);   // cannot happen through the interface (refused), kept as a guard
            else
            {
                // between reports the copy is carried on by its last (capped) speed, for kCarryMs at most
                if ( now - h.lastApplied > kCarryMs )
                    u->_fly_dir_length = 0.0;
                if ( !h.gun )
                {
                    u->EnergyInteract(&yw->_updateMessage);   // the sector's recharge or drain, as its own update gives it
                    HostLeadFollowers(static_cast<NC_STACK_yparobo *>(yw->_userRobo), u);
                }
                else
                    HostSendMount(yw, st, u);   // the gun's mount follows the station's turns
            }
        }
        g_takenCount = s_leases.Count();
        HostOccupancy(yw);
#ifdef UA_TEST_HOOKS
        TestHostLine(yw);
        TestInput(yw);   // the host's own scripted drive (no lease: its vehicle is simulated here anyway)
#endif
        return;
    }

    // guest
    if ( s_reask.unit && s_gl.step == G_NONE && now >= s_reask.at )
    {
        const uint32_t unit = s_reask.unit;
        s_reask = Reask();
        NC_STACK_ypabact *v = OurUnit(yw, unit);
        NC_STACK_ypabact *from = yw->_viewerBact ? yw->_viewerBact : yw->_userRobo;
        if ( NetShared::ReaskAfterUpdate(v != nullptr, v && Alive(v) && v->_status != BACT_STATUS_CREATE &&
                                         v->_status != BACT_STATUS_BEAM, v && IsVehicle(v), from != nullptr) )
        {
            printf("[PLAY] t=%d guest: after the full update, asks again for %s 0x%08x\n", now, KindName(v), unit);
            fflush(stdout);
            sb_0x4c66f8(yw, v, from);   // as the player's own click: the view moves in, the host grants or refuses
        }
        else
        {
            printf("[PLAY] t=%d guest: after the full update, unit 0x%08x is %s: not asked again\n", now, unit,
                   !v ? "not there" : "not drivable");
            fflush(stdout);
            Line(yw, Adv(Locale::ADV_PLAY_LEASE_RESYNC));
        }
    }
    // the one pending switch: the same request again until answered (the host answers from its live lease)
    if ( s_pend.Retry(now) )
    {
        Lease ask;
        ask.kind = LK_ASK;
        ask.unit = s_pend.unit;
        ask.request = s_pend.request;
        SendLease(yw, ask, kToHost);
        printf("[PLAY] t=%d guest: switch request %u for 0x%08x sent again (try %d)\n", now, s_pend.request, s_pend.unit, s_pend.tries);
    }
    else if ( s_pend.GaveUp(now) )
    {
        printf("[PLAY] t=%d guest: no answer to switch request %u for 0x%08x: given up\n", now, s_pend.request, s_pend.unit);
        s_pend.Clear();
    }
    if ( s_gl.step == G_NONE )
        return;
    if ( s_gl.step == G_REBIND )
    {
        // the host's full update is in: the same lease on the rebuilt unit (same id), if it is still there and
        // drivable; else it goes back to the host, by this guest alone (no other lease is touched)
        if ( now < s_gl.rebindAt )
            return;
        NC_STACK_ypabact *v = OurUnit(yw, s_gl.unit);
        const bool ok = v && Alive(v) && v->_status != BACT_STATUS_CREATE && v->_status != BACT_STATUS_BEAM &&
                        (IsVehicle(v) || StationGun(yw, v)) && yw->_userRobo;
        if ( !ok )
        {
            printf("[PLAY] t=%d guest: after the full update, unit 0x%08x is %s: lease %u handed back\n", now, s_gl.unit,
                   !v ? "not there" : "not drivable", s_gl.lease);
            fflush(stdout);
            const uint32_t lease = s_gl.lease;
            s_gl.step = G_HELD;   // (GuestEnd tells the host about a held lease)
            s_gl.lease = lease;
            GuestEnd(yw, "not there after the full update", true, Locale::ADV_PLAY_LEASE_RESYNC);
            return;
        }
        NC_STACK_ypabact *from = yw->_viewerBact ? yw->_viewerBact : yw->_userRobo;
        if ( from && from != v )
        {
            from->setBACT_viewer(false);
            from->setBACT_inputting(false);
        }
        v->setBACT_viewer(true);
        v->setBACT_inputting(true);
        s_gl.step = G_HELD;
        s_gl.lastSend = INT_MIN;
        s_gl.shots.clear();   // nothing aimed in the old tree is sent from the new one
        s_gl.mgun = 0.0f;
        SetLeased(v);
        // a rebuilt gun reports again only once aim and axes are seeded together (the host's next mount, within a second)
        if ( v->_bact_type == BACT_TYPES_GUN )
            GuestSeedFromKept(yw, v);   // (a mount heard during the rebind is a whole host pair: taken; else the next)
        printf("[PLAY] t=%d guest: after the full update, lease %u bound again to %s 0x%08x (by its id)\n", now, s_gl.lease,
               KindName(v), v->_gid);
        fflush(stdout);
        Line(yw, Adv(Locale::ADV_CTRL_REBOUND));
        return;
    }
    NC_STACK_ypabact *u = OurUnit(yw, s_gl.unit);
    if ( !u )
    {
        GuestEnd(yw, "the vehicle is gone", false, Locale::ADV_PLAY_LEASE_DIED);
        return;
    }
    if ( !Alive(u) )
    {
        // destroyed on the host (its death came first); the host's lease end follows
        GuestEnd(yw, "destroyed", false, Locale::ADV_PLAY_LEASE_DIED);
        return;
    }
    if ( s_gl.step == G_HELD )
    {
        if ( g_leased != u )
            SetLeased(u);
#ifdef UA_TEST_HOOKS
        TestInput(yw);
        if ( s_gl.step != G_HELD )
            return;   // the scripted drive just ended (back at the station)
#endif
        // after a shared pause: the first report goes once the host's fresh drivers' view (and a gun's fresh mount) is
        // here (bounded: 3 s of play, then it goes anyway and the host judges it)
        if ( s_gl.resumeWait )
        {
            const bool occOk = SerialNewer(s_occTaken.revision, s_gl.resumeOcc) || (s_occTaken.revision && !s_gl.resumeOcc);
            const bool mountOk = u->_bact_type != BACT_TYPES_GUN || SerialNewer((uint16_t)s_gl.mount.seq, s_gl.resumeMount);
            if ( (occOk && mountOk) || now - s_gl.resumeAt >= 3000 || now < s_gl.resumeAt )
            {
                s_gl.resumeWait = false;
                printf("[PLAY] t=%d guest: reports go again after the pause (drivers' view %u, mount %u)%s\n", now, s_occTaken.revision,
                       (unsigned)s_gl.mount.seq, occOk && mountOk ? "" : " (not both came in 3 s)");
            }
        }
        // a station gun reports only once its aim and axes are seeded together for this lease
        const bool gunWaits = (u->_bact_type == BACT_TYPES_GUN && !s_gl.mountReady) || s_gl.resumeWait;
        const bool due = !gunWaits && (s_gl.lastSend == INT_MIN || now - s_gl.lastSend >= kStateMs || now < s_gl.lastSend ||
                                       s_gl.shots.size() >= kMaxShots);
        if ( due )
        {
            s_gl.lastSend = now;
            State s;
            s.unit = u->_gid;
            s.lease = s_gl.lease;
            s.seq = ++s_gl.seq;
            s.ms = (uint32_t)std::max(0, now - s_gl.startMs);
            s.pos[0] = u->_position.x;
            s.pos[1] = u->_position.y;
            s.pos[2] = u->_position.z;
#ifdef UA_TEST_HOOKS
            if ( s_gl.teleports > 0 )
            {
                s_gl.teleports--;
                s.pos[0] += 20000.0f;   // a hostile guest: five sectors at once
            }
#endif
            const vec3d v = u->_bact_type == BACT_TYPES_GUN ? vec3d(0.0, 0.0, 0.0) : u->_fly_dir * u->_fly_dir_length;
            s.vel[0] = v.x;
            s.vel[1] = v.y;
            s.vel[2] = v.z;
            const mat3x3 &r = u->_rotation;
            const float rot[9] = {(float)r.m00, (float)r.m01, (float)r.m02, (float)r.m10, (float)r.m11, (float)r.m12,
                                  (float)r.m20, (float)r.m21, (float)r.m22};
            for ( int i = 0; i < 9; i++ )
                s.rot[i] = rot[i];
            // a station that flies: the gun's live axes have turned with the hull since its numbered mount; its aim goes
            // back onto that mount's axes, the ones the report names
            if ( u->_bact_type == BACT_TYPES_GUN && s_gl.mountReady && StationFlightGame::Flies() )
                if ( NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(u) )
                {
                    const float lb[3] = {(float)g->_gunBasis.x, (float)g->_gunBasis.y, (float)g->_gunBasis.z};
                    const float la[3] = {(float)g->_gunRott.x, (float)g->_gunRott.y, (float)g->_gunRott.z};
                    RemountAim(s.rot, lb, la, s_gl.mount.basis, s_gl.mount.axis);
                }
            s.flags = (u->_status_flg & BACT_STFLAG_LAND ? STF_LAND : 0) | (u->_status_flg & BACT_STFLAG_NORENDER ? STF_NORENDER : 0);
            if ( s_gl.mgun > 0.0f )
            {
                s.flags |= STF_MGUN;
                s.mgun = std::min(s_gl.mgun, 10.0f);
                for ( int i = 0; i < 3; i++ )
                    s.mgunDir[i] = s_gl.mgunDir[i];
            }
            s.pauseRev = CoopFlowNet::PauseRevision();   // the pause revision it is made under (the host takes only its own)
            s.shots = (uint8_t)std::min<size_t>(s_gl.shots.size(), kMaxShots);
            s.mount = u->_bact_type == BACT_TYPES_GUN ? (uint16_t)s_gl.mount.seq : 0;   // the mount its aim is on
            for ( int k = 0; k < s.shots; k++ )
                s.shot[k] = s_gl.shots[k];
            s_gl.shots.erase(s_gl.shots.begin(), s_gl.shots.begin() + s.shots);
            s_gl.mgun = 0.0f;
            uint8_t b[kStateBody];
            EncodeState(Env(), s, b);
            // every report goes guaranteed and in order: the host takes only rising numbers, and a shot rides on one
            SendBody<kStateBody>(yw, UAMSG_LEASESTATE, b, kToHost, true);
            s_gl.sent++;
            if ( s_gl.lastLog == INT_MIN || now - s_gl.lastLog >= 10000 )
            {
                s_gl.lastLog = now;
                printf("[PLAY] t=%d guest: drives %s 0x%08x at %.0f,%.0f,%.0f speed %.1f energy %d (%u states sent)\n", now,
                       KindName(u), u->_gid, u->_position.x, u->_position.y, u->_position.z, u->_fly_dir_length,
                       u->_energy, s_gl.sent);
                fflush(stdout);
            }
        }
    }
}

// ---- messages -------------------------------------------------------------------------------------------------------
void OnOrder(NC_STACK_ypaworld *yw, int seat, const uint8_t *body)
{
    if ( !s_on || !g_netShared.Host() || !NetShared::SeatValid(seat) || seat == g_netShared.mySeat )
        return;
    const Envelope e = GetEnvelope(body);
    if ( !SameMission(e, (uint32_t)g_netShared.level, s_mission) )
    {
        static uint32_t stale = 0;
        if ( ++stale <= 5 || stale % 100 == 0 )
            printf("[PLAY] t=%d host: an order from seat %d of another mission dropped (level %u, number %08x; %u so far)\n",
                   Now(yw), seat, e.level, e.mission, stale);
        return;
    }
    // at most once per binding, mission and sequence: a retry of a queued order is dropped, a retry of an answered
    // one gets the same answer again (a transport retry can deliver the same order twice)
    RemoteOrders::Order o;
    if ( RemoteOrders::DecodeOrder(body + 8, RemoteOrders::ORDER_BYTES, &o) == RemoteOrders::DEC_OK )
    {
        const uint32_t gen = g_netShared.table.BindingOf(NetSeats::SeatOfWire((uint8_t)seat)).generation;
        const uint8_t *done = nullptr;
        const OrderRecord::Verdict v = s_orders[seat].Check(gen, e.mission, o.seq, &done);
        if ( v != OrderRecord::NEW )
        {
            static uint32_t again = 0;
            if ( ++again <= 20 || again % 100 == 0 )
                printf("[PLAY] t=%d host: order seq %u from seat %d arrived again: %s (%u so far)\n", Now(yw), o.seq, seat,
                       v == OrderRecord::DONE ? "answered again, not executed"
                       : v == OrderRecord::PENDING ? "still queued, dropped"
                       : v == OrderRecord::RETIRED ? "already retired, dropped (not executed)" : "invalid number, dropped", again);
            if ( v == OrderRecord::DONE )
            {
                uint8_t b[kResultBody] = {0};
                PutEnvelope(b, Env());
                memcpy(b + 8, done, RemoteOrders::RESULT_BYTES);
                SendBody<kResultBody>(yw, UAMSG_GRESULT, b, seat, true);
            }
            return;
        }
    }
    RemoteOrders::DeliverOrder(seat - 1, body + 8, RemoteOrders::ORDER_BYTES);   // the seat of this connection
}

void OnResult(NC_STACK_ypaworld *yw, const uint8_t *body)
{
    if ( !s_on || !g_netShared.Guest() )
        return;
    const Envelope e = GetEnvelope(body);
    if ( !SameMission(e, (uint32_t)g_netShared.level, s_mission) )
        return;
    RemoteOrders::DeliverResult(yw, body + 8, RemoteOrders::RESULT_BYTES);
}

void OnLease(NC_STACK_ypaworld *yw, int seat, const uint8_t *body)
{
    if ( !s_on )
        return;
    Envelope e;
    Lease l;
    if ( !DecodeLease(body, &e, &l) )
    {
        static uint32_t bad = 0;
        if ( ++bad <= 5 || bad % 100 == 0 )
            printf("[PLAY] t=%d a malformed lease message from seat %d dropped (%u so far)\n", Now(yw), seat, bad);
        return;
    }
    if ( g_netShared.Host() )
    {
        if ( !KindFromGuest(l.kind) || seat == g_netShared.mySeat || !NetShared::SeatValid(seat) )
            return;   // a guest cannot grant, refuse or end
        if ( !SameMission(e, (uint32_t)g_netShared.level, s_mission) )
        {
            printf("[PLAY] t=%d host: a lease message (kind %d) from seat %d of another mission dropped\n", Now(yw), l.kind, seat);
            return;
        }
        if ( l.kind == LK_END_ACK )
            return;   // the end is acknowledged with CK_END_ACK through the control channel (src/coop_control.h)
        // while a friend's mission state is being taken and applied, nobody's drive changes: asks and leaves wait for the
        // end of that hold (src/join_run_net.h), so the drivers' view a joiner is seeded with is the one it enters with
        if ( CoopFlowNet::SnapshotHeld() && (l.kind == LK_ASK || l.kind == LK_LEAVE) )
        {
            if ( s_deferredLeases.size() < 16 )
            {
                DeferredLease d;
                d.b = g_netShared.table.BindingOf(NetSeats::SeatOfWire((uint8_t)seat));
                d.seat = seat;
                memcpy(d.body, body, kLeaseBody);
                s_deferredLeases.push_back(d);
                printf("[PLAY] t=%d host: a lease %s of seat %d waits for the end of the snapshot hold\n", Now(yw),
                       l.kind == LK_ASK ? "request" : "leave", seat);
            }
            return;
        }
        if ( l.kind == LK_ASK )
            HostAsk(yw, seat, l);
        else if ( l.kind == LK_LEAVE && LeaseTable::SeatOk(seat) && s_hl[seat].on && s_hl[seat].lease == l.lease )
            HostEnd(yw, seat, LW_LEFT, false);
        return;
    }
    // guest: only the host's kinds, from the host
    if ( KindFromGuest(l.kind) )
        return;
    if ( l.kind == LK_MISSION )
    {
#ifdef UA_TEST_HOOKS
        if ( Now(yw) < s_deafUntil )
            return;   // test aid: the mission number reaches this guest late
#endif
        // the start id from LOAD is the mission number: an announcement of any other number (an old one) is dropped
        if ( g_netShared.startId && e.mission != g_netShared.startId )
        {
            printf("[PLAY] t=%d guest: a mission number %08x that is not this start's (%08x) dropped\n", Now(yw), e.mission,
                   g_netShared.startId);
            return;
        }
        if ( e.level == (uint32_t)g_netShared.level && e.mission != s_mission )
        {
            s_mission = e.mission;
            printf("[PLAY] t=%d guest: mission number %08x from the host\n", Now(yw), s_mission);
            fflush(stdout);
            const std::vector<std::vector<uint8_t>> held = s_held.Drain();
            for ( const std::vector<uint8_t> &o : held )
                OrderSend(o.data(), o.size(), nullptr);   // the orders that waited for it go out now, in order
            if ( !held.empty() )
                printf("[PLAY] t=%d guest: %zu waiting orders sent\n", Now(yw), held.size());
        }
        return;
    }
    if ( !SameMission(e, (uint32_t)g_netShared.level, s_mission) )
        return;
    // the answer to the one pending switch (kept apart from the lease: it also counts when that lease ended meanwhile):
    // a grant moves over (the host ended the old lease when it granted this one), checked against this machine's live
    // (possibly refreshed) tree first; a refusal leaves the current vehicle as it is, unless the host says the grant it
    // gave lapsed (that grant had replaced the old lease)
    switch ( s_pend.OnReply(l.kind, l.request, l.unit) )
    {
    case PendingSwitch::MOVE:
    {
        NC_STACK_ypabact *nu = OurUnit(yw, l.unit);
        const uint32_t oldUnit = s_gl.unit, oldLease = s_gl.lease;
        s_pend.Clear();
        const bool ok = nu && Alive(nu) && nu->_status != BACT_STATUS_CREATE && nu->_status != BACT_STATUS_BEAM &&
                        (IsVehicle(nu) || StationGun(yw, nu));
        if ( !ok )
        {
            Lease back;   // not drivable here now: the new lease back; the old one ended on the host with the grant
            back.kind = LK_LEAVE;
            back.unit = l.unit;
            back.lease = l.lease;
            SendLease(yw, back, kToHost);
            printf("[PLAY] t=%d guest: switch granted to 0x%08x, but it is %s here: handed back\n", Now(yw), l.unit,
                   !nu ? "not there" : "not drivable");
            if ( s_gl.step != G_NONE )
                GuestEnd(yw, "the vehicle switched to is not drivable here", false, Locale::ADV_PLAY_LEASE_DIED);
            return;
        }
        NC_STACK_ypabact *from = yw->_viewerBact ? yw->_viewerBact : yw->_userRobo;
        s_gl = GuestLease();
        s_gl.unit = l.unit;
        s_gl.lease = l.lease;
        s_gl.request = l.request;
        s_gl.step = G_HELD;
        s_gl.startMs = Now(yw);
        SetLeased(nu);
        if ( from != nu )
        {
            s_switching = true;
            sb_0x4c66f8(yw, nu, from);   // the interface's own switch, now that the host granted it
            s_switching = false;
        }
        GuestSeedFromKept(yw, nu);
        printf("[PLAY] t=%d guest: switch granted: lease %u of 0x%08x replaced by lease %u of %s 0x%08x\n", Now(yw), oldLease,
               oldUnit, l.lease, KindName(nu), nu->_gid);
        fflush(stdout);
        Line(yw, Adv(Locale::ADV_PLAY_LEASE_GRANTED));
        return;
    }
    case PendingSwitch::STAY:
        s_pend.Clear();
        printf("[PLAY] t=%d guest: switch to unit 0x%08x refused: %s; %s 0x%08x (lease %u)\n", Now(yw), l.unit, WhyName(l.why),
               l.why == LW_GONE ? "the grant had lapsed, and with it" : "still driving", s_gl.unit, s_gl.lease);
        fflush(stdout);
        if ( l.why == LW_GONE && HoldsLease(s_gl.step) )
        {
            GuestEnd(yw, "a lapsed switch had replaced it on the host", false, Locale::ADV_PLAY_LEASE_GONE);
            return;
        }
        if ( LeaseText(l.why) >= 0 )
            Line(yw, Adv(LeaseText(l.why)));
        return;
    default:
        break;
    }
    // a reply to a lease request: the one this guest waits for, a second copy of the grant it holds (ignored: the lease
    // stays, also while it is being bound again after a full update), or a grant it moved on from (handed back)
    const ReplyUse use = (l.kind == LK_GRANT || l.kind == LK_REFUSE)
                       ? GuestReplyUse(l.kind, l.request, l.lease, l.unit, s_gl.step == G_ASKED, HoldsLease(s_gl.step),
                                       s_gl.request, s_gl.lease, s_gl.unit)
                       : REPLY_TAKE;
    if ( use == REPLY_DUPLICATE || use == REPLY_STALE )
    {
        printf("[PLAY] t=%d guest: lease reply (kind %d, request %u, lease %u) %s\n", Now(yw), (int)l.kind, l.request, l.lease,
               use == REPLY_DUPLICATE ? "arrived again: the lease stays" : "is for an older request: ignored");
        return;
    }
    if ( l.kind == LK_GRANT && use == REPLY_UNWANTED )
    {
        // a grant this machine no longer wants (the player went back, or asked for another one meanwhile): back at once
        Lease back;
        back.kind = LK_LEAVE;
        back.unit = l.unit;
        back.lease = l.lease;
        SendLease(yw, back, kToHost);
        printf("[PLAY] t=%d guest: lease %u for unit 0x%08x no longer wanted: handed back\n", Now(yw), l.lease, l.unit);
        return;
    }
    if ( l.kind == LK_GRANT && s_gl.step == G_ASKED && l.unit == s_gl.unit && use == REPLY_TAKE )
    {
        NC_STACK_ypabact *u = OurUnit(yw, l.unit);
        if ( !u || !Alive(u) )
        {
            // gone on this machine meanwhile: hand it back at once
            s_gl.lease = l.lease;
            GuestEnd(yw, "gone before the grant", true, Locale::ADV_PLAY_LEASE_DIED);
            return;
        }
        s_gl.step = G_HELD;
        s_gl.lease = l.lease;
        s_gl.startMs = Now(yw);
        s_gl.lastSend = INT_MIN;
        SetLeased(u);
        GuestSeedFromKept(yw, u);   // a gun: aim and axes from a mount that came ahead of this grant, if any
        printf("[PLAY] t=%d guest: lease %u granted: driving %s 0x%08x\n", Now(yw), l.lease, KindName(u), u->_gid);
        fflush(stdout);
        Line(yw, Adv(Locale::ADV_PLAY_LEASE_GRANTED));
        return;
    }
    if ( l.kind == LK_REFUSE && s_gl.step == G_ASKED && l.unit == s_gl.unit && use == REPLY_TAKE )
    {
        printf("[PLAY] t=%d guest: lease for unit 0x%08x refused: %s\n", Now(yw), l.unit, WhyName(l.why));
        GuestEnd(yw, "refused", false, LeaseText(l.why));
        return;
    }
    if ( EndIsMine(l.kind, l.lease, s_gl.step, s_gl.lease) )   // (also while being bound again: the rebind ends too)
    {
        printf("[PLAY] t=%d guest: the host ended lease %u: %s\n", Now(yw), l.lease, WhyName(l.why));
        GuestEnd(yw, WhyName(l.why), false, LeaseText(l.why));
    }
}

// host: the leased vehicle may still be driven: in the station's tree, alive, the station's own, not being made or
// beaming. Checked before any report or shot is used (the reports arrive before the frame's own lease check).
uint8_t HostStillDrivable(NC_STACK_ypaworld *yw, int seat, NC_STACK_ypabact **out)
{
    NC_STACK_ypabact *u = OurUnit(yw, s_hl[seat].unit);
    *out = u;
    if ( !u || u != g_copies[seat] || !Alive(u) || u->_energy <= 0 )
        return LW_DIED;
    if ( s_hl[seat].gun && !StationGun(yw, u) )
        return LW_DIED;   // no longer mounted on the shared station
    if ( !yw->_userRobo || u->_owner != yw->_userRobo->_owner || u->_host_station != yw->_userRobo )
        return LW_DIED;   // no longer the shared station's: the lease cannot go on
    if ( u->_status == BACT_STATUS_BEAM )
        return LW_BEAM;
    if ( u->_status == BACT_STATUS_CREATE )
        return LW_STATE;
    return LW_OK;
}

void OnState(NC_STACK_ypaworld *yw, int seat, const uint8_t *body)
{
    if ( !s_on || !g_netShared.Host() )
        return;
    Envelope e;
    State s;
    const StateError err = DecodeState(body, &e, &s);
    const int now = Now(yw);
    if ( !SameMission(e, (uint32_t)g_netShared.level, s_mission) )
        return;
    // only the seat that holds this lease moves this vehicle; anything else changes nothing (another seat's report
    // never touches this seat's lease, nor this seat's another's)
    if ( !LeaseTable::SeatOk(seat) || !s_hl[seat].on || s.unit != s_hl[seat].unit || s.lease != s_hl[seat].lease ||
         !g_copies[seat] )
    {
        static uint32_t foreign = 0;
        if ( ++foreign <= 5 || foreign % 100 == 0 )
            printf("[PLAY] t=%d host: a vehicle state from seat %d for unit 0x%08x (lease %u) without its lease dropped (%u so far)\n",
                   now, seat, s.unit, s.lease, foreign);
        return;
    }
    HostLease &h = s_hl[seat];
    // a report made under another pause revision (from before a pause or its end) moves nothing and fires nothing
    if ( s.pauseRev != CoopFlowNet::PauseRevision() )
    {
        h.pauseStale++;
        if ( h.pauseStale <= 3 || h.pauseStale % 50 == 0 )
            printf("[PLAY] t=%d host: state %u of lease %u (seat %d) from pause revision %u dropped (now %u; %u so far, %u shot(s) in it)\n",
                   now, s.seq, s.lease, seat, s.pauseRev, CoopFlowNet::PauseRevision(), h.pauseStale, (unsigned)s.shots);
        return;
    }
    // the vehicle as it is now, before anything of the report is used
    NC_STACK_ypabact *u = nullptr;
    const uint8_t still = HostStillDrivable(yw, seat, &u);
    if ( still != LW_OK )
    {
        HostEnd(yw, seat, still, true);
        return;
    }
    h.lastState = now;
    auto broken = [&](const char *what) {
        h.brokenInRow++;
        if ( h.brokenInRow <= 3 || h.brokenInRow == kBrokenInRow )
            printf("[PLAY] t=%d host: state %u of lease %u (seat %d) refused: %s (%d in a row)\n", now, s.seq, s.lease, seat, what,
                   h.brokenInRow);
        if ( h.brokenInRow >= kBrokenInRow )
            HostEnd(yw, seat, LW_BROKEN, true);
    };
    if ( err != ST_OK )
    {
        h.refusedField++;
        broken(StateErrorName(err));
        return;
    }
    if ( !h.rate.Take(now) )
    {
        h.refusedRate++;   // faster than the guest's own rate: not used, not counted as broken
        return;
    }
    // a report is used only when it is newer than the highest accepted and within kSeqAhead of it (once, never after a
    // newer one, no spent number again); an older or far one changes nothing and fires nothing
    if ( !SeqAccept(h.lastSeq, s.seq) )
    {
        h.late++;
        return;
    }
    if ( h.gun )
    {
        // a station gun: no movement is taken from the guest (it stands on its mount); its aim must be one the gun
        // can turn to (its mount's range), at a speed the gun can turn
        NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(u);
        float rows[9];
        for ( int i = 0; i < 9; i++ )
            rows[i] = s.rot[i];
        const float lastNose[3] = {(float)h.lastNose[0], (float)h.lastNose[1], (float)h.lastNose[2]};
        const int gap = ReportGapMs(now - h.lastNoseMs, h.lastNoseGuestMs < 0 ? -1 : (int)s.ms - h.lastNoseGuestMs);
        const int fit = g ? GunCheck(rows, s.mount, h.mounts, lastNose, h.lastNoseSeq, g->_gunMaxUp, g->_gunMaxDown,
                                     g->_gunMaxSide, u->_maxrot, gap)
                          : GC_MISSING;
        if ( fit == GC_MISSING )
        {
            // the mount it names is not (or no longer) known here, or none yet: a report without aim; nothing of it is
            // used or fired, and it never counts towards ending the lease
            h.missingAim++;
            h.lastSeq = s.seq;
            if ( h.missingAim <= 3 || h.missingAim % 50 == 0 )
                printf("[PLAY] t=%d host: state %u of lease %u (seat %d) names mount %u: not usable here, no aim taken (%u so far)\n",
                       now, s.seq, s.lease, seat, (unsigned)s.mount, h.missingAim);
            return;
        }
        if ( fit == GC_BAD )
        {
            h.aimRefused++;
            h.refusedMove++;
            broken(fmt::sprintf("a gun aim outside mount %u's range or turned faster than it can (%.2f %.2f %.2f)",
                                (unsigned)s.mount, s.rot[6], s.rot[7], s.rot[8]).c_str());
            return;
        }
        // a station that flies turns between published mounts: the aim was checked on the numbered mount it names (its
        // axes never change once published); only now is it moved from those axes onto the gun's actual mount, for
        // firing, and the check's history stays on the numbered axes (src/station_flight_game.h)
        const Mount *named = StationFlightGame::Flies() ? h.mounts.Find(s.mount) : nullptr;
        if ( named )
        {
            const Mount live = MountOf(u);
            for ( int i = 0; i < 9; i++ )
                rows[i] = s.rot[i];
            RemountAim(rows, named->basis, named->axis, live.basis, live.axis);
        }
        State used = s;
        for ( int i = 0; i < 9; i++ )
            used.rot[i] = rows[i];   // on the current mount (Flies: on the actual one)
        for ( int i = 0; i < 3; i++ )
            h.lastNose[i] = named ? s.rot[6 + i] : rows[6 + i];
        h.lastNoseSeq = named ? named->seq : h.mounts.Current() ? h.mounts.Current()->seq : 0;
        h.lastNoseMs = now;
        h.lastNoseGuestMs = (int)s.ms;
        h.lastSeq = s.seq;
        h.brokenInRow = 0;
        h.used++;
        HostApply(yw, seat, u, used);
    }
    else
    {
        // its position must be a playable place, and the way there from the last applied one (whatever the copy was
        // carried on meanwhile) must fit the vehicle's move budget; otherwise nothing of this report is used
        const vec3d p(s.pos[0], s.pos[1], s.pos[2]);
        int sx = 0, sy = 0;
        const bool playable = SectorOf(p.x, p.z, yw->_mapSize.x, yw->_mapSize.y, &sx, &sy) &&
                              yw->IsGamePlaySector(Common::Point(sx, sy)) && std::fabs(p.y) <= 100000.0;
        const double step = (p - h.lastPos).length();
        if ( !playable )
        {
            h.refusedMove++;
            broken(fmt::sprintf("not a playable place (%.0f,%.0f,%.0f)", p.x, p.y, p.z).c_str());
            return;
        }
        if ( !h.move.Take(step, now) )
        {
            h.refusedMove++;
            broken(fmt::sprintf("moved %.0f (bound %.0f now)", step, h.move.avail).c_str());
            return;
        }
        h.lastSeq = s.seq;
        h.brokenInRow = 0;
        h.used++;
        const double diff = (p - u->_position).length();   // the copy as carried on vs the new report
        h.maxDiff = std::max(h.maxDiff, diff);
        h.sumDiff += diff;
        HostApply(yw, seat, u, s);
    }
    // shots and machine gun last, only from this accepted report, from the host's own vehicle where it stands now
    for ( int k = 0; k < s.shots && s_hl[seat].on; k++ )
        HostShot(yw, seat, u, s.shot[k]);
    if ( s_hl[seat].on && (s.flags & STF_MGUN) && s.mgun > 0.0f )
        HostMinigun(yw, seat, u, s);
}

uint32_t MissionNumber()
{
    return s_mission;
}

int DriverSeatOf(uint32_t gid)
{
    if ( !s_on || !gid )
        return 0;
    if ( g_netShared.Host() )
    {
        if ( const int h = s_leases.HolderOf(gid) )
            return h;
        NC_STACK_ypabact *mine = s_yw ? HostPlayerUnit(s_yw) : nullptr;
        return mine && mine->_gid == gid ? g_netShared.mySeat : 0;
    }
    if ( (s_gl.step == G_HELD || s_gl.step == G_REBIND) && s_gl.unit == gid )
        return g_netShared.mySeat;
    return s_occTaken.SeatOf(gid);
}

bool ViewRefused(NC_STACK_ypaworld *yw, NC_STACK_ypabact *to)
{
    // the host asks its live lease table (a lease granted earlier in this frame counts), a guest the host's occupancy
    if ( !s_on || !to || !(g_netShared.Host() ? s_leases.HolderOf(to->_gid) != 0 : TakenSlow(to)) )
        return false;
    Line(yw, Adv(to->_bact_type == BACT_TYPES_GUN ? Locale::ADV_CTRL_GUN_TAKEN : Locale::ADV_PLAY_LEASE_TAKEN));
    printf("[PLAY] t=%d %s: the view into unit 0x%08x refused: seat %d drives it\n", Now(yw), g_netShared.Host() ? "host" : "guest",
           to->_gid, DriverSeatOf(to->_gid));
    fflush(stdout);
    return true;
}

Occupancy Drivers()
{
    if ( !s_on )
        return Occupancy();
    if ( g_netShared.Host() )
    {
        Occupancy o = s_yw ? HostDrivers(s_yw) : Occupancy();
        o.revision = s_occRevision;
        return o;
    }
    return s_occTaken;
}

void GuestSeedDrivers(NC_STACK_ypaworld *yw, const Occupancy &o)
{
    if ( !s_on || !g_netShared.Guest() || !o.revision )
        return;
    if ( s_occTaken.revision && !SerialNewer(o.revision, s_occTaken.revision) )
        return;
    s_occTaken = o;
    g_takenCount = 0;
    for ( int i = 0; i < o.count; i++ )
        g_takenCount += o.who[i].seat != g_netShared.mySeat ? 1 : 0;
    std::string t;
    for ( int i = 0; i < o.count; i++ )
        t += fmt::sprintf(" seat %d %s 0x%08x;", o.who[i].seat, o.who[i].kind == OK_GUN ? "gun" : "unit", o.who[i].unit);
    printf("[PLAY] t=%d guest: drivers as the host had them when this computer joined (revision %u):%s\n", Now(yw), o.revision,
           t.empty() ? " none" : t.c_str());
    fflush(stdout);
}

std::vector<std::pair<int, int>> LeaseCells()
{
    std::vector<std::pair<int, int>> cells;
    for ( int st = 1; st <= kLeaseSeats; st++ )
        if ( g_copies[st] )
        {
            const Common::Point c = World::PositionToSectorID(g_copies[st]->_position);
            cells.push_back(std::make_pair((int)c.x, (int)c.y));
        }
    return cells;
}

uint16_t NextBuildSeq(int x, int y)
{
    return CellIndex(x, y) > 65535 ? 0 : s_buildSeqs.Next(CellIndex(x, y));
}

bool TakeBuildSeq(int x, int y, uint16_t seq)
{
    return s_buildSeqs.Take(CellIndex(x, y), seq);
}

uint32_t ReorderModeWord(uint32_t mode)
{
    if ( !s_on || !g_netShared.Host() )
        return mode;
    s_reorderRev = (s_reorderRev + 1) & 0xFFFFFF ? (s_reorderRev + 1) & 0xFFFFFF : 1;
    return ReorderWord(mode, s_reorderRev);
}

uint32_t CurrentReorderRev()
{
    return s_on && g_netShared.Host() ? s_reorderRev : 0;
}

bool TakePlacement(uint32_t gid, uint32_t rev)
{
    return !s_on || s_placements.Take(gid, rev);
}

uint32_t LeasedUnitOf(int seat)
{
    if ( !s_on )
        return 0;
    if ( g_netShared.Host() )
        return s_leases.Of(seat).unit;
    return (s_gl.step == G_HELD || s_gl.step == G_REBIND) ? s_gl.unit : 0;
}

void SeatGone(NC_STACK_ypaworld *yw, int seat)
{
    if ( NetShared::SeatValid(seat) )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[NetSeats::SeatOfWire((uint8_t)seat)];
        s_endWait.Gone(EndWait::Key(sl.conn, sl.generation));   // (its binding: the seat is leaving, not yet free)
    }
    if ( NetShared::SeatValid(seat) )
    {
        s_orders[seat].Clear();          // a later player in this seat starts with no record of this one's orders
        s_leaseReplay[seat] = LeaseReplay();
    }
    HostEnd(yw, seat, LW_GONE, false);   // this seat's lease only: the others drive on
    if ( seat >= 2 )
        RemoteOrders::SeatGone(seat - 1);
}

void GuestBeforeResync(NC_STACK_ypaworld *yw, NC_STACK_ypabact *station)
{
    CoopTactical::BeforeWorldRefresh(yw);   // no old unit stays in the speech player; gauges fall back (src/coop_tactical.h)
    CoopTargets::BeforeWorldRefresh(yw);    // targets and routes kept by unit id; a fresh keyframe asked for
    StationFlightGame::GuestViewReset();    // the view's turn is seeded again from the refreshed station
    if ( !s_on || !g_netShared.Guest() || !station || station != yw->_userRobo )
        return;
    // the host's full update replaces every squad of the shared station here (on this machine only): no pointer into
    // the old tree stays and the view goes back to the station. A held lease is kept by its unit id and bound again
    // to the rebuilt unit once the update is in (Frame, G_REBIND); the host's lease never ended, so nothing changes for
    // the other guests. A lease still being asked for is asked for again once, as before.
    if ( s_gl.step == G_HELD || s_gl.step == G_REBIND )
    {
        if ( s_gl.step == G_HELD )
            printf("[PLAY] t=%d guest: lease %u of 0x%08x kept through the host's full update (bound again by its id)\n",
                   Now(yw), s_gl.lease, s_gl.unit);
        s_gl.step = G_REBIND;
        s_gl.rebindAt = Now(yw) + 1;   // the update's records are taken in this frame; the next frame binds
        s_gl.shots.clear();
        s_gl.mgun = 0.0f;
        SetLeased(nullptr);
    }
    else if ( s_gl.step == G_ASKED )
    {
        s_reask.unit = s_gl.unit;   // asked for again once the update is in (Frame)
        s_reask.at = Now(yw) + 300;
        GuestEnd(yw, "the host's full update rebuilds the squads", false, -1, true);
    }
    NC_STACK_ypabact *v = yw->_viewerBact;
    if ( v && v != yw->_userRobo )
    {
        printf("[PLAY] t=%d guest: the view (unit 0x%08x, type %d) goes back to the station before the full update\n", Now(yw),
               v->_gid, v->_bact_type);
        v->setBACT_viewer(false);
        v->setBACT_inputting(false);
        yw->_userRobo->setBACT_viewer(true);
        yw->_userRobo->setBACT_inputting(true);
    }
    fflush(stdout);
}

void UnitGone(NC_STACK_ypabact *u)
{
    if ( CoopTactical::g_on )
        CoopTactical::UnitGone(s_yw, u);   // the speech player keeps no pointer to it (src/coop_tactical.h)
    CoopTargets::UnitGone(u);              // nor the targets' lookup (src/coop_targets.h)
    if ( !u || !AnyLease() )
        return;
    // the object goes away: no pointer to it is kept; the next frame ends the lease by its id
    if ( u == g_leased )
        SetLeased(nullptr);
    for ( int st = 1; st <= kLeaseSeats; st++ )
        if ( g_copies[st] == u )
            SetCopy(st, nullptr);
}

// ---- the interface's view switch ---------------------------------------------------------------------------------------
bool ViewSwitch(NC_STACK_ypaworld *yw, NC_STACK_ypabact *to, NC_STACK_ypabact *from)
{
    if ( !s_on || !to || s_switching )
        return false;
    if ( g_netShared.Host() )
    {
        const int holder = s_leases.HolderOf(to->_gid);
        if ( holder )
        {
            Line(yw, Adv(to->_bact_type == BACT_TYPES_GUN ? Locale::ADV_CTRL_GUN_TAKEN : Locale::ADV_PLAY_LEASE_TAKEN));
            printf("[PLAY] t=%d host: the host cannot take unit 0x%08x: the guest in seat %d drives it\n", Now(yw), to->_gid, holder);
            return true;
        }
        return false;
    }
    // guest
    if ( to == yw->_userRobo )
    {
        if ( s_pend.Active() )
        {
            printf("[PLAY] t=%d guest: back to the station: the switch to 0x%08x is cancelled\n", Now(yw), s_pend.unit);
            s_pend.Clear();   // (a grant for it still coming is handed back: unwanted)
        }
        if ( s_gl.step != G_NONE )
        {
            const bool held = s_gl.step == G_HELD || s_gl.step == G_REBIND;
            GuestEnd(yw, "left the vehicle", held, -1);
            (void)from;
            return true;   // GuestEnd put the view back on the station
        }
        return false;
    }
    // what the host would refuse anyway is refused here at once (another faction, missiles, a gun not on the
    // station, a unit another player drives as the host's last occupancy view says)
    uint8_t local = LW_OK;
    const bool gun = StationGun(yw, to);
    if ( !OurUnit(yw, to->_gid) )
        local = LW_NOT_OURS;
    else if ( !IsVehicle(to) && !gun )
        local = LW_NOT_VEHICLE;
    else if ( s_mission == 0 )
        local = LW_NO_MISSION;
    else if ( TakenByOther(to) )
        local = LW_TAKEN;
    if ( local != LW_OK )
    {
        Line(yw, Adv(local == LW_TAKEN && gun ? (int)Locale::ADV_CTRL_GUN_TAKEN : LeaseText(local)));
        printf("[PLAY] t=%d guest: cannot drive unit 0x%08x: %s%s\n", Now(yw), to->_gid, WhyName(local),
               local == LW_TAKEN ? fmt::sprintf(" (seat %d drives it)", s_occTaken.SeatOf(to->_gid)).c_str() : "");
        return true;
    }
    if ( HoldsLease(s_gl.step) )
    {
        // driving one vehicle and asking for another: this one (vehicle, view, lease) stays until the host answers; a
        // grant moves over, a refusal changes nothing (PendingSwitch)
        if ( s_gl.unit == to->_gid )
            return true;   // already in it
        if ( s_pend.Active() )
        {
            printf("[PLAY] t=%d guest: a switch to 0x%08x is still waiting for the host: 0x%08x not asked for\n", Now(yw),
                   s_pend.unit, to->_gid);
            return true;   // one switch at a time
        }
        const uint32_t req = ++s_requestCount ? s_requestCount : ++s_requestCount;
        s_pend.Start(to->_gid, req, Now(yw));
        Lease ask;
        ask.kind = LK_ASK;
        ask.unit = to->_gid;
        ask.request = req;
        SendLease(yw, ask, kToHost);
        printf("[PLAY] t=%d guest: asks to switch from 0x%08x to %s 0x%08x (still driving it until the answer)\n", Now(yw),
               s_gl.unit, gun ? "station gun" : KindName(to), to->_gid);
        fflush(stdout);
        return true;
    }
    if ( s_gl.step != G_NONE )
    {
        if ( s_gl.unit == to->_gid )
            return true;   // already asked
        // a request in flight for another one: replaced by this one (the host takes the newest request)
        printf("[PLAY] t=%d guest: from the request for 0x%08x to 0x%08x\n", Now(yw), s_gl.unit, to->_gid);
        s_gl = GuestLease();
        SetLeased(nullptr);
    }
    s_gl.step = G_ASKED;
    s_gl.unit = to->_gid;
    s_gl.request = ++s_requestCount ? s_requestCount : ++s_requestCount;   // never 0
    Lease l;
    l.kind = LK_ASK;
    l.unit = to->_gid;
    l.request = s_gl.request;
    SendLease(yw, l, kToHost);
    printf("[PLAY] t=%d guest: asks to drive %s 0x%08x\n", Now(yw), gun ? "station gun" : KindName(to), to->_gid);
    fflush(stdout);
    return false;   // the view moves in now; it drives once the host grants it
}

// a world direction in the vehicle's own frame (x right, y the engine's up/down, z ahead): ToLocal
static void LocalAim(const NC_STACK_ypabact *u, const vec3d &w, float out[3])
{
    const vec3d x = u->_rotation.AxisX(), y = u->_rotation.AxisY(), z = u->_rotation.AxisZ();
    const double ax[3] = {x.x, x.y, x.z}, ay[3] = {y.x, y.y, y.z}, az[3] = {z.x, z.y, z.z}, ww[3] = {w.x, w.y, w.z};
    ToLocal(ax, ay, az, ww, out);
}

// ---- the guest's shots ---------------------------------------------------------------------------------------------------
void GuestShot(NC_STACK_ypabact *launcher, const bact_arg79 *arg)
{
    if ( !s_on || !SimulatedHere(launcher) || arg->weapon < 0 || arg->weapon >= 0xFFFF )
        return;
    if ( s_gl.shots.size() >= 16 )
        return;   // a guest firing faster than it sends: the host's reload would refuse them anyway
    Shot h;
    h.weapon = (uint16_t)arg->weapon;
    h.flags = (uint8_t)(arg->flags & 7);
    h.start[0] = arg->start_point.x;
    h.start[1] = arg->start_point.y;
    h.start[2] = arg->start_point.z;
    // the aim in the vehicle's own frame now (a zero direction is the engine's "along the nose")
    const vec3d d = arg->direction.length() > 0.001 ? arg->direction : launcher->_rotation.AxisZ();
    LocalAim(launcher, d, h.dir);
    h.targetPos[0] = arg->tgt_pos.x;
    h.targetPos[1] = arg->tgt_pos.y;
    h.targetPos[2] = arg->tgt_pos.z;
    h.targetKind = (uint8_t)arg->tgType;
    if ( arg->tgType == BACT_TGT_TYPE_UNIT && arg->target.pbact )
        h.target = arg->target.pbact->_gid;
    else if ( arg->tgType == BACT_TGT_TYPE_UNIT )
        h.targetKind = BACT_TGT_TYPE_NONE;
    if ( h.targetKind == BACT_TGT_TYPE_FRMT || h.targetKind > BACT_TGT_TYPE_DRCT )
        h.targetKind = BACT_TGT_TYPE_NONE;
    s_gl.shots.push_back(h);
}

void GuestMinigun(NC_STACK_ypabact *launcher, const bact_arg105 *arg)
{
    if ( !s_on || !SimulatedHere(launcher) || !(arg->field_C > 0.0f) )
        return;
    s_gl.mgun += arg->field_C;
    const double l = arg->field_0.length();
    if ( l > 0.001 )
        LocalAim(launcher, arg->field_0 / l, s_gl.mgunDir);   // in the vehicle's own frame now
}

bool GuestDropsWeapon(uint32_t launcher)
{
    return s_on && g_netShared.Guest() && s_gl.step == G_HELD && launcher == s_gl.unit;
}

void GuestPlaceDrivenGun(NC_STACK_ypabact *u)
{
    static uint32_t gid = 0;
    static float last = 0.0f;
    if ( !s_on || !s_yw || !StationFlightGame::Flies() || u->_bact_type != BACT_TYPES_GUN || !g_netShared.Guest() )
        return;
    NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(s_yw->_userRobo);
    NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(u);
    if ( !r || !g || u->_parent != r )
        return;
    // its place: the mount as the station's hull is now (the hull's update ran before this gun's in this frame)
    for ( const World::TRoboGun &rg : r->GetGuns() )
        if ( rg.gun_obj == u )
        {
            u->_position = r->_position + r->_rotation.Transpose().Transform(rg.pos);
            u->_old_pos = u->_position;
        }
    // its aim turns with the hull (as the host's turn does to its guns): the gun's live axes turn, the numbered mount it
    // reports on never changes (src/station_flight_game.h: the report is put back onto those numbered axes)
    const float yaw = std::atan2(-r->_rotation.m20, r->_rotation.m22);
    if ( gid == u->_gid && s_gl.mountReady )
    {
        float d = yaw - last;
        if ( d > C_PI )
            d -= C_2PI;
        else if ( d < -C_PI )
            d += C_2PI;
        if ( d != 0.0f )
            g->ypagun_func129(vec3d::OY(1.0), -d);
    }
    gid = u->_gid;
    last = yaw;
}

bool GuestKeepsOwnState(NC_STACK_ypabact *u, int hostEnergy)
{
    if ( !SimulatedHere(u) )
        return false;
    // the host decides its energy; its death comes as the host's own message (never decided here)
    u->_energy = std::max(1, hostEnergy);
    // a station gun: this machine turns it, but it stands on its mount of the station as the host moves it
    if ( u->_bact_type == BACT_TYPES_GUN && s_yw && s_yw->_userRobo && u->_parent == s_yw->_userRobo )
        if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(s_yw->_userRobo) )
            for ( const World::TRoboGun &rg : r->GetGuns() )
                if ( rg.gun_obj == u )
                {
                    u->_position = r->_position + r->_rotation.Transpose().Transform(rg.pos);
                    u->_old_pos = u->_position;
                }
    return true;
}

// ---- the end of the mission ---------------------------------------------------------------------------------------------
void HostEndWait(NC_STACK_ypaworld *yw)
{
    CoopTactical::EndOfMission(yw);   // nothing of this start is shown or sent any more (src/coop_tactical.h)
    if ( !g_netShared.Host() || !yw->_netDriver )
        return;
    // every guest binding in the ending state is waited for, with the same numbered END sent again every
    // kEndResendMs to those that have not answered; one that has said nothing since the END for longer than its link
    // needs (EndQuietFor: three of its round trips, at least kEndQuietMs) is not waited for any longer, and nobody past
    // kEndWaitMs (the others never wait for it at all: each answers by itself)
    const uint32_t t0 = SDL_GetTicks();
    std::set<EndWait::Key> guests;
    for ( int st = 1; st <= NetShared::kSeats; st++ )
    {
        const NetSeats::Slot *sl = g_netShared.table.At(NetSeats::SeatOfWire((uint8_t)st));
        if ( st == g_netShared.mySeat || !sl || sl->state != NetSeats::ENDING )
            continue;
        guests.insert(EndWait::Key(sl->conn, sl->generation));
    }
    s_endWait.Start(guests);
    yw->_netDriver->FlushBroadcastBuffer();
    uint32_t lastSend = t0;
    std::string quiet;
    int resent = 0;
    while ( !s_endWait.Done() && SDL_GetTicks() - t0 < kEndWaitMs )
    {
        if ( !yw_NetEndWaitPump(yw) )
            SDL_Delay(10);
        const uint32_t now = SDL_GetTicks();
        for ( const EndWait::Key &k : std::set<EndWait::Key>(s_endWait.pending) )
        {
            NetSeats::Binding b;
            b.conn = k.first;
            b.generation = k.second;
            const int seat = g_netShared.table.SeatOfBinding(b);
            const NetSeats::Slot *sl = g_netShared.table.At(seat);
            if ( !sl || !yw->_netDriver->Connected(b.conn) )
            {
                s_endWait.Gone(k);   // left (its seat freed) or its connection is gone
                continue;
            }
            const uint32_t heard = SharedPlay::SerialNewer(sl->lastHeardWall, t0) ? sl->lastHeardWall : t0;
            if ( now - heard > EndQuietFor(CoopControl::RoundTrip(seat)) )
            {
                quiet += fmt::sprintf(" seat %d", seat);
                s_endWait.Gone(k);
                continue;
            }
            if ( now - lastSend >= kEndResendMs )
            {
                yw_NetSharedResendEnd(yw, b);
                resent++;
            }
        }
        if ( now - lastSend >= kEndResendMs )
            lastSend = now;
    }
    printf("[PLAY] host: mission end %s after %u ms (END sent again %d time(s))%s%s\n", s_endWait.Done() ? "settled for every guest" :
           "not confirmed in time", SDL_GetTicks() - t0, resent, quiet.empty() ? "" : "; not waited for (quiet):", quiet.c_str());
    fflush(stdout);
}

void EndAcked(uint64_t conn, uint32_t generation)
{
    s_endWait.Ack(EndWait::Key(conn, generation));
}

void GuestEndAck(NC_STACK_ypaworld *yw, uint32_t serial)
{
    CoopTactical::EndOfMission(yw);   // nothing of this start is shown any more (src/coop_tactical.h)
    // every copy of the END is answered (the host re-sends it until it hears this); sent at once and flushed, also
    // while this guest's mission is being taken down
    if ( !g_netShared.Guest() || !yw->_netDriver || serial == 0 )
        return;
    uint8_t b[4];
    PutU32(b, serial);
    CoopControl::SendToHost(yw, CoopControl::CK_END_ACK, b, sizeof(b), true);
    yw->_netDriver->FlushBroadcastBuffer();
    if ( !s_ackSent )
        printf("[PLAY] guest: the mission end confirmed to the host\n");
    else
        printf("[PLAY] guest: the mission end arrived again: confirmed again\n");
    s_ackSent = true;
    fflush(stdout);
}

// ---- the guest's own view from the station ------------------------------------------------------------------------
void GuestStationView(NC_STACK_ypaworld *yw)
{
    NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    // a station that flies and turns: this machine's view keeps looking at the same place (src/station_flight_game.h)
    // (with station turning on, the view turns with the station: src/station_turn_game.h)
    const bool turning = StationTurnGame::InForce(yw);
    StationFlightGame::GuestKeepView(yw, r, r && yw->_viewerBact == r && !turning);
    TInputState *in = yw->_updateMessage.inpt;
    const bool viewing = r && yw->_viewerBact == r && in;
    if ( turning && r && StationTurnGame::GuestFrame(yw, r, viewing ? in->Sliders[0] : 0.0f, viewing) )
    {
        // the steer went to the host's station: it does not turn this view as well
        const float steer = in->Sliders[0];
        in->Sliders[0] = 0.0f;
        r->TurnViewByInput(&yw->_updateMessage);
        in->Sliders[0] = steer;
    }
    else if ( viewing )
        // the station's own turret controls, applied to this machine's view only (the host turns its own)
        r->TurnViewByInput(&yw->_updateMessage);
    if ( !viewing )
        return;
    r->_viewer_rotation = r->_rotation;
    r->_viewer_rotation = mat3x3::RotateY(r->_viewer_horiz_angle) * r->_viewer_rotation;
    r->_viewer_rotation = mat3x3::RotateX(r->_viewer_vert_angle) * r->_viewer_rotation;
}

// ---- test aids ----------------------------------------------------------------------------------------------------------
#ifdef UA_TEST_HOOKS
namespace
{
// UA_SHARED_PLAY="<s>:<cmd> [arg];..." (game seconds of the mission). Guest commands:
//   drive tank|air [secs] [hunt]  sit in a live tank (car, hover) or aircraft (helicopter, ufo) of the shared station
//                          by the interface's own switch and drive it with a scripted stick (thrust, turns, fire) for
//                          secs; "hunt": towards the nearest enemy, firing when facing it
//   leave                  back to the station by the interface's switch
//   askstation             a lease request for the station itself (past the local refusal)
//   askenemy               a lease request for another faction's unit
//   teleport [n]           the next n states of the leased vehicle 20000 further (a hostile guest)
//   enemyorder             a move order for another faction's squad (past the interface)
//   forgeseat              a move order whose header says seat 1 (the host's), sent past this game's filter
//   stale                  an order and a lease request with another mission number, and one with another level
//   badlease               a malformed lease message
//   dupsquad               one New Squad order sent twice with the same sequence number (the host makes one squad)
//   squadretry             a New Squad order, 70 newer orders, then the same New Squad again (one squad)
//   askpair                lease requests for two vehicles in quick succession (the host grants the newer one)
//   view <deg>             turn this machine's station view by <deg> (the station's own controls)
//   latenumber <s>         the host's mission number is ignored for <s> seconds (orders made meanwhile wait)
// "drive" and "leave" work on the host too (its own vehicle, no lease); "takeleased [seat]" tries the vehicle a guest
// drives. Four-seat control: "drive tank|air|gun[#n]" (the n-th; without #n the first one nobody else drives),
// "nextunit", "nextsquad", "nextgun" (the interface's keys, with what they picked), "who" (who drives what), "cell"
// (the sectors around the station), host "enablebuild <id>..." (the station may build those types).
// The host: "status" prints the lease and the leased vehicle once; "killlease" destroys the vehicle a guest drives (a
// hit decided on the host); "gate" makes the station's sector an open gate (the station beams out with what stands
// there); "menuquit" does what the menu's quit button does; "hurtlease <e>" leaves the guest's vehicle with energy e;
// "die" (either side) ends the process at once; UA_TEST_EVERY_MISSION=1 runs the plan again in every new mission; "drop <h>" (guest) lifts its vehicle h up to fall. "drive ... still": sit without moving; "drive air ... crash": dive and
// climb at full thrust.
struct Item
{
    int at;
    std::string cmd;
};
std::vector<Item> s_plan;
size_t s_next = 0;
bool s_read = false;
int s_t0 = 0;
int s_driveUntil = 0;
int s_driveKind = 0;    // 1 tank, 2 air
bool s_hunt = false;    // steer towards the nearest enemy and fire when facing it
bool s_still = false;   // sit in it without moving or firing
bool s_edge = false;    // a station gun: turned as far as it goes one way and held there, firing
// "beamafterlanding": on the first frame the station stands on an open gate after a beam, a beam click and a guest's
// beam order (seat 2's, through the guest order path) to this sector are tried at once
bool s_landArm = false;
int s_landX = 0, s_landY = 0;
bool s_wasMoving = false;
// "turnslow": the station turns this many degrees in total, spread over this many game ms
double s_turnLeft = 0.0;
int s_turnUntil = 0, s_turnLast = 0;
bool s_crash = false;   // full thrust, nose down and up in turn (hard crashes into the ground)
float s_huntSign = 1.0f;
double s_huntLast = -1.0;
int s_huntCheck = 0;
int s_viewTurn = 0;     // ms of turning left
int s_lastHostLine = INT_MIN;

std::vector<std::string> Words(const std::string &s)
{
    std::vector<std::string> w;
    size_t p = 0;
    while ( p < s.size() )
    {
        size_t q = s.find(' ', p);
        if ( q == std::string::npos )
            q = s.size();
        if ( q > p )
            w.push_back(s.substr(p, q - p));
        p = q + 1;
    }
    return w;
}

bool KindMatches(const NC_STACK_ypabact *u, int kind)
{
    if ( kind == 1 )
        return u->_bact_type == BACT_TYPES_TANK || u->_bact_type == BACT_TYPES_CAR || u->_bact_type == BACT_TYPES_HOVER;
    return u->_bact_type == BACT_TYPES_FLYER || u->_bact_type == BACT_TYPES_BACT || u->_bact_type == BACT_TYPES_UFO;
}

// the index-th live vehicle of that kind (1 ground, 2 air, 3 a station gun) of the shared station; free = skip the
// ones another player drives (the scripted drives of several guests pick different vehicles)
NC_STACK_ypabact *FindVehicle(NC_STACK_ypaworld *yw, int kind, int index = 0, bool free = false)
{
    if ( !yw->_userRobo )
        return nullptr;
    int n = 0;
    auto fits = [&](NC_STACK_ypabact *u) {
        if ( !Alive(u) || u->_status == BACT_STATUS_CREATE || u->_status == BACT_STATUS_BEAM || (free && TakenByOther(u)) )
            return false;
        return kind == 3 ? StationGun(yw, u) : (IsVehicle(u) && KindMatches(u, kind));
    };
    for ( NC_STACK_ypabact *c : yw->_userRobo->_kidList )
    {
        if ( fits(c) && n++ == index )
            return c;
        for ( NC_STACK_ypabact *k : c->_kidList )
            if ( fits(k) && n++ == index )
                return k;
    }
    return nullptr;
}

// test aids: the copy of the guest in wire seat w[i] (or of the first seat that drives something)
NC_STACK_ypabact *TestCopy(const std::vector<std::string> &w, size_t i)
{
    if ( w.size() > i )
    {
        const int st = atoi(w[i].c_str());
        return LeaseTable::SeatOk(st) ? g_copies[st] : nullptr;
    }
    for ( int st = 1; st <= kLeaseSeats; st++ )
        if ( g_copies[st] )
            return g_copies[st];
    return nullptr;
}

NC_STACK_ypabact *EnemySquad(NC_STACK_ypaworld *yw)
{
    for ( NC_STACK_ypabact *r : yw->_unitsList )
        if ( r != yw->_userRobo && r->_owner != yw->_userRobo->_owner )
            for ( NC_STACK_ypabact *c : r->_kidList )
                if ( IsVehicle(c) && Alive(c) )
                    return c;
    return nullptr;
}

void RawOrder(NC_STACK_ypaworld *yw, const RemoteOrders::Order &o, const Envelope &e, uint8_t seatByte)
{
    std::vector<uint8_t> rec;
    if ( !RemoteOrders::EncodeOrder(o, &rec) )
        return;
    uamessage_gorder m;
    m.msgID = UAMSG_GORDER;
    m.owner = g_netShared.owner;
    PutEnvelope(m.body, e);
    memcpy(m.body + 8, rec.data(), rec.size());
    NetShared::PutSeat(&m, seatByte);
    NetMsgCheck::PutPhase(&m, g_netShared.PhaseNow(yw->_isNetGameStarted));
    yw->_netDriver->SendLowLevel(&m, sizeof(m), HostName(yw), true);   // past this game's own filter
}

void RawLease(NC_STACK_ypaworld *yw, const Envelope &e, const Lease &l, bool malformed)
{
    uamessage_lease m;
    m.msgID = UAMSG_LEASE;
    m.owner = g_netShared.owner;
    EncodeLease(e, l, m.body);
    if ( malformed )
        m.body[10] = 0x7F;
    NetShared::PutSeat(&m, g_netShared.mySeat);
    NetMsgCheck::PutPhase(&m, g_netShared.PhaseNow(yw->_isNetGameStarted));
    yw->_netDriver->SendLowLevel(&m, sizeof(m), HostName(yw), true);
}

void Run(NC_STACK_ypaworld *yw, const std::string &line)
{
    const std::vector<std::string> w = Words(line);
    if ( w.empty() )
        return;
    const std::string &c = w[0];
    const int now = Now(yw);
    printf("[PLAY-TEST] t=%d %s: %s\n", now, g_netShared.Host() ? "host" : "guest", line.c_str());
    if ( c == "drive" && w.size() >= 2 )
    {
        // drive tank|air|gun[#n] ...: the n-th of that kind (none given: the first one nobody else drives)
        const size_t hash = w[1].find('#');
        const std::string kindWord = w[1].substr(0, hash);
        const int index = hash == std::string::npos ? 0 : atoi(w[1].c_str() + hash + 1);
        s_driveKind = kindWord == "air" ? 2 : kindWord == "gun" ? 3 : 1;
        NC_STACK_ypabact *u = FindVehicle(yw, s_driveKind, index, hash == std::string::npos);
        if ( w.size() >= 4 && w[3] == "crash" && yw->_userRobo )
            for ( NC_STACK_ypabact *c : yw->_userRobo->_kidList )   // a crash test wants a fixed-wing aircraft if there is one
                if ( c->_bact_type == BACT_TYPES_FLYER && Alive(c) && c->_status != BACT_STATUS_CREATE )
                {
                    u = c;
                    break;
                }
        if ( !u )
        {
            printf("[PLAY-TEST] no live %s of the shared station\n", w[1].c_str());
            return;
        }
        s_driveUntil = now + 1000 * (w.size() >= 3 ? atoi(w[2].c_str()) : 120);
        s_hunt = w.size() >= 4 && w[3] == "hunt";
        s_still = w.size() >= 4 && w[3] == "still";
        s_edge = w.size() >= 4 && w[3] == "edge";
        s_crash = w.size() >= 4 && w[3] == "crash";
        printf("[PLAY-TEST] switching into %s 0x%08x (squad of 0x%08x)\n", KindName(u), u->_gid, u->_parent ? u->_parent->_gid : 0);
        if ( yw->_viewerBact != u )
            sb_0x4c66f8(yw, u, yw->_viewerBact);
    }
    else if ( c == "leave" )
    {
        s_driveUntil = 0;
        if ( yw->_viewerBact != yw->_userRobo )
            sb_0x4c66f8(yw, yw->_userRobo, yw->_viewerBact);
    }
    else if ( c == "askstation" || c == "askenemy" )
    {
        Lease l;
        l.kind = LK_ASK;
        l.request = ++s_requestCount;
        NC_STACK_ypabact *e = c == "askenemy" ? EnemySquad(yw) : yw->_userRobo;
        l.unit = e ? e->_gid : 0;
        if ( l.unit )
            RawLease(yw, Env(), l, false);
    }
    else if ( c == "teleport" )
        s_gl.teleports = w.size() >= 2 ? atoi(w[1].c_str()) : 1;
    else if ( c == "enemyorder" || c == "forgeseat" || c == "stale" )
    {
        RemoteOrders::Order o;
        o.action = RemoteOrders::ACT_MOVE;
        o.seq = 900000 + (uint32_t)s_next;
        NC_STACK_ypabact *sq = c == "enemyorder" ? EnemySquad(yw) : (yw->_userRobo && !yw->_userRobo->_kidList.empty() ? yw->_userRobo->_kidList.front() : nullptr);
        if ( !sq || !yw->_userRobo )
            return;
        o.squad = sq->_gid;
        o.sx = (uint16_t)yw->_userRobo->_cellId.x;
        o.sy = (uint16_t)yw->_userRobo->_cellId.y;
        o.px = (o.sx + 0.5) * 1200.0;
        o.pz = -(o.sy + 0.5) * 1200.0;
        if ( c == "stale" )
        {
            Envelope e = Env();
            e.mission ^= 0x5A5A5A5A;
            RawOrder(yw, o, e, g_netShared.mySeat);
            Lease l;
            l.kind = LK_ASK;
            l.unit = sq->_gid;
            l.request = ++s_requestCount;
            RawLease(yw, e, l, false);
            e = Env();
            e.level += 1;
            o.seq++;
            RawOrder(yw, o, e, g_netShared.mySeat);
        }
        else
            RawOrder(yw, o, Env(), c == "forgeseat" ? 1 : g_netShared.mySeat);
    }
    else if ( c == "dupsquad" )
    {
        // one New Squad order sent twice with the same sequence number (a transport retry): the host must make one squad
        NC_STACK_ypabact *r = yw->_userRobo;
        if ( !r )
            return;
        NC_STACK_ypabact *kid = nullptr;
        for ( NC_STACK_ypabact *k : r->_kidList )
            if ( k->_bact_type != BACT_TYPES_GUN && k->_bact_type != BACT_TYPES_ROBO )
            {
                kid = k;
                break;
            }
        if ( !kid )
            return;
        RemoteOrders::Order o;
        o.action = RemoteOrders::ACT_NEW_SQUAD;
        o.seq = 800000 + (uint32_t)s_next;
        o.type = kid->_vehicleID;
        o.px = r->_position.x + 600.0;
        o.py = r->_position.y;
        o.pz = r->_position.z - 600.0;
        RawOrder(yw, o, Env(), g_netShared.mySeat);
        RawOrder(yw, o, Env(), g_netShared.mySeat);
        printf("[PLAY-TEST] t=%d guest: New Squad seq %u (vehicle %d) sent twice\n", now, o.seq, (int)o.type);
    }
    else if ( c == "squadretry" )
    {
        // a New Squad order, 70 newer orders, then the very same New Squad again (a transport retry that comes after
        // its answer has left the host's kept answers): the host must not make a second squad
        NC_STACK_ypabact *r = yw->_userRobo;
        if ( !r )
            return;
        NC_STACK_ypabact *kid = nullptr;
        for ( NC_STACK_ypabact *k : r->_kidList )
            if ( k->_bact_type != BACT_TYPES_GUN && k->_bact_type != BACT_TYPES_ROBO )
            {
                kid = k;
                break;
            }
        if ( !kid )
            return;
        RemoteOrders::Order sq;
        sq.action = RemoteOrders::ACT_NEW_SQUAD;
        sq.seq = 810000 + (uint32_t)s_next;
        sq.type = kid->_vehicleID;
        sq.px = r->_position.x + 600.0;
        sq.py = r->_position.y;
        sq.pz = r->_position.z - 600.0;
        RawOrder(yw, sq, Env(), g_netShared.mySeat);
        for ( uint32_t i = 1; i <= 70; i++ )
        {
            RemoteOrders::Order mv;
            mv.action = RemoteOrders::ACT_MOVE;
            mv.seq = sq.seq + i;
            mv.squad = kid->_gid;
            mv.sx = (uint16_t)r->_cellId.x;
            mv.sy = (uint16_t)r->_cellId.y;
            mv.px = (mv.sx + 0.5) * 1200.0;
            mv.pz = -(mv.sy + 0.5) * 1200.0;
            RawOrder(yw, mv, Env(), g_netShared.mySeat);
        }
        RawOrder(yw, sq, Env(), g_netShared.mySeat);
        printf("[PLAY-TEST] t=%d guest: New Squad seq %u, 70 newer orders, then seq %u again\n", now, sq.seq, sq.seq);
    }
    else if ( c == "askpair" )
    {
        // two lease requests in quick succession for two vehicles (the player switched on): the host must end up with
        // the newer one, whatever order the requests arrive in
        NC_STACK_ypabact *r = yw->_userRobo;
        std::vector<NC_STACK_ypabact *> v;
        if ( r )
            for ( NC_STACK_ypabact *k : r->_kidList )
                if ( k->_bact_type == BACT_TYPES_TANK || k->_bact_type == BACT_TYPES_CAR || k->_bact_type == BACT_TYPES_HOVER )
                    v.push_back(k);
        if ( v.size() < 2 )
        {
            printf("[PLAY-TEST] t=%d guest: askpair needs two ground squads (%zu)\n", now, v.size());
            return;
        }
        Lease a;
        a.kind = LK_ASK;
        a.unit = v[0]->_gid;
        a.request = ++s_requestCount;
        SendLease(yw, a, kToHost);
        Lease b;
        b.kind = LK_ASK;
        b.unit = v[1]->_gid;
        b.request = ++s_requestCount;
        s_gl = GuestLease();
        s_gl.step = G_ASKED;
        s_gl.unit = b.unit;
        s_gl.request = b.request;
        SendLease(yw, b, kToHost);
        yw->_netDriver->FlushBroadcastBuffer();
        printf("[PLAY-TEST] t=%d guest: asked for 0x%08x (request %u), then 0x%08x (request %u): wants the second\n", now,
               a.unit, a.request, b.unit, b.request);
    }
    else if ( c == "badlease" )
    {
        Lease l;
        l.kind = LK_ASK;
        l.unit = 1;
        RawLease(yw, Env(), l, true);
    }
    else if ( c == "latenumber" && w.size() >= 2 )
    {
        s_deafUntil = now + 1000 * atoi(w[1].c_str());
        s_mission = 0;   // as if it had not come yet
    }
    else if ( c == "view" && w.size() >= 2 )
        s_viewTurn = std::abs(atoi(w[1].c_str())) * 10;
    else if ( c == "status" )
        s_lastHostLine = INT_MIN;
    else if ( c == "gate" && g_netShared.Host() && yw->_userRobo && yw->_userRobo->_pSector )
    {
        // the station's sector becomes an open gate: the station's own update beams it and its units there out (the
        // mission is won once every non-viewer unit of it finished beaming)
        yw->_userRobo->_pSector->PurposeType = cellArea::PT_GATEOPENED;
        printf("[PLAY-TEST] t=%d host: the station's sector %d,%d is an open gate now\n", now, yw->_userRobo->_cellId.x,
               yw->_userRobo->_cellId.y);
    }
    else if ( c == "hurtlease" && w.size() >= 2 && g_netShared.Host() && TestCopy(w, 2) )
    {
        // the host decides a hit that leaves the guest's vehicle with this much energy
        NC_STACK_ypabact *cp = TestCopy(w, 2);
        bact_arg84 a;
        a.unit = nullptr;
        a.energy = -(cp->_energy - std::max(1, atoi(w[1].c_str())));
        cp->ModifyEnergy(&a);
        printf("[PLAY-TEST] t=%d host: the guest's vehicle 0x%08x left with energy %d\n", now, cp->_gid, cp->_energy);
    }
    else if ( c == "drop" && w.size() >= 2 && g_netShared.Guest() && g_leased )
    {
        // the vehicle this guest drives, lifted this high: it falls and lands hard (the engine's own landing and crash)
        g_leased->_position.y -= atof(w[1].c_str());   // y grows downwards
        g_leased->_old_pos = g_leased->_position;
        g_leased->_status_flg &= ~BACT_STFLAG_LAND;
        printf("[PLAY-TEST] t=%d guest: 0x%08x lifted %s up (energy %d)\n", now, g_leased->_gid, w[1].c_str(), g_leased->_energy);
    }
    else if ( c == "die" )
    {
        printf("[PLAY-TEST] t=%d %s: the process ends at once (no end message, no goodbye)\n", now, g_netShared.Host() ? "host" : "guest");
        fflush(stdout);
        std::_Exit(7);
    }
    else if ( c == "menuquit" && g_netShared.Host() )
    {
        // what the menu's quit button does (src/yw_game_ui.cpp, the exit menu's case 8)
        yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
        yw->NetSendExitMsg(1);
    }
    else if ( c == "takeleased" && g_netShared.Host() && TestCopy(w, 1) )
        sb_0x4c66f8(yw, TestCopy(w, 1), yw->_viewerBact);   // must be refused: a guest drives it
    else if ( c == "killlease" && g_netShared.Host() && TestCopy(w, 1) )
    {
        // the host decides a hit that destroys the vehicle a guest drives
        NC_STACK_ypabact *cp = TestCopy(w, 1);
        bact_arg84 a;
        a.unit = nullptr;
        a.energy = -(cp->_energy + 1000);
        cp->ModifyEnergy(&a);
    }
    else if ( c == "nextunit" || c == "nextsquad" || c == "nextgun" )
    {
        // the interface's own "next" keys (the squad's next unit, the next squad leader, the station's next gun): what
        // they pick here, and whether another player drives it; then the switch (a taken pick is refused)
        NC_STACK_ypabact *n = c == "nextsquad" ? yw->GetNextSquad()
                            : c == "nextgun" ? ypaworld_func64__sub7__sub2__sub5(yw) : ypaworld_func64__sub7__sub2__sub4(yw);
        printf("[PLAY-TEST] t=%d %s: %s picks %s 0x%08x (%s); taken units here: %d\n", now, g_netShared.Host() ? "host" : "guest",
               c.c_str(), n ? KindName(n) : "nothing", n ? n->_gid : 0,
               !n ? "-" : TakenByOther(n) ? fmt::sprintf("TAKEN by seat %d", DriverSeatOf(n->_gid)).c_str() : "free",
               g_takenCount);
        if ( n && n != yw->_viewerBact && yw->_viewerBact )
            sb_0x4c66f8(yw, n, yw->_viewerBact);
    }
    else if ( c == "enablebuild" && g_netShared.Host() && yw->_userRobo )
    {
        // the host's station may build these building types from now on (as a captured technology upgrade gives it)
        for ( size_t i = 1; i < w.size(); i++ )
        {
            const int b = atoi(w[i].c_str());
            if ( b >= 0 && (size_t)b < yw->_buildProtos.size() )
            {
                yw->_buildProtos[b].EnableMask |= 1 << yw->_userRobo->_owner;
                printf("[PLAY-TEST] t=%d host: building %d enabled for owner %d (energy %d)\n", now, b, yw->_userRobo->_owner,
                       (int)yw->_buildProtos[b].Energy);
            }
        }
    }
    else if ( (c == "park" || c == "hostbuild" || c == "hostbeam") && yw->_userRobo && w.size() >= 2 )
    {
        // a sector "x-y" or "r<dx>,<dy>" from the station's
        int sx = 0, sy = 0;
        const std::string &sw = c == "hostbuild" && w.size() >= 3 ? w[2] : w[1];
        bool ok = false;
        if ( !sw.empty() && sw[0] == 'r' )
            ok = sscanf(sw.c_str() + 1, "%d,%d", &sx, &sy) == 2 && ((sx += yw->_userRobo->_cellId.x), (sy += yw->_userRobo->_cellId.y), true);
        else
            ok = sscanf(sw.c_str(), "%d-%d", &sx, &sy) == 2;
        if ( !ok || !yw->IsGamePlaySector(Common::Point(sx, sy)) )
            return;
        cellArea &cell = yw->SectorAt(sx, sy);
        NC_STACK_yparobo *robo = static_cast<NC_STACK_yparobo *>(yw->_userRobo);
        if ( c == "park" && g_netShared.Guest() && g_leased )
        {
            // the vehicle this guest drives, moved to that sector's centre (within its move budget: one sector)
            const vec3d to = World::SectorIDToCenterPos3(cell.CellId);
            g_leased->_position.x = to.x;
            g_leased->_position.z = to.z;
            g_leased->_old_pos = g_leased->_position;
            printf("[PLAY-TEST] t=%d guest: 0x%08x parked in sector %d,%d\n", now, g_leased->_gid, sx, sy);
        }
        else if ( c == "hostbuild" && g_netShared.Host() )
        {
            // the host's own build click there (the station's click path and the world's placement check)
            const int type = atoi(w[1].c_str());
            if ( type < 0 || (size_t)type >= yw->_buildProtos.size() )
                return;
            update_msg m = yw->_updateMessage;
            m.user_action = World::DOACTION_6;
            m.protoID = type;
            m.energy = (int)std::lround(yw->sub_4498F4() * yw->_buildProtos[type].Energy);
            m.target_Sect = &cell;
            m.target_point = World::SectorIDToCenterPos3(cell.CellId);
            const int before = robo->_roboEnergyLife;
            robo->QueuedCommand(&m);
            printf("[PLAY-TEST] t=%d host: own build click %d at %d,%d: %s (station energy %d -> %d)\n", now, type, sx, sy,
                   cell.PurposeType == cellArea::PT_CONSTRUCTING ? "started" : "not started", before, robo->_roboEnergyLife);
        }
        else if ( c == "hostbeam" && g_netShared.Host() )
        {
            // the host's own beam click there (the station's click path)
            update_msg m = yw->_updateMessage;
            m.user_action = World::DOACTION_10;
            m.energy = 0;
            m.target_Sect = &cell;
            m.target_point = World::SectorIDToCenterPos3(cell.CellId);
            m.target_point.y = cell.height - robo->_height;
            const bool was = (robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE) != 0;
            robo->QueuedCommand(&m);
            printf("[PLAY-TEST] t=%d host: own beam click to %d,%d: %s (gate countdown %s)\n", now, sx, sy,
                   !was && (robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE) ? "beaming" : "not beaming",
                   robo->_beam_time ? "running" : "none");
        }
    }
    else if ( (c == "opengate" || c == "beamafterlanding") && g_netShared.Host() && yw->_userRobo && w.size() >= 2 )
    {
        int sx = 0, sy = 0;
        if ( w[1].size() > 1 && w[1][0] == 'r' && sscanf(w[1].c_str() + 1, "%d,%d", &sx, &sy) == 2 )
        {
            sx += yw->_userRobo->_cellId.x;
            sy += yw->_userRobo->_cellId.y;
        }
        else if ( sscanf(w[1].c_str(), "%d-%d", &sx, &sy) != 2 )
            return;
        if ( !yw->IsGamePlaySector(Common::Point(sx, sy)) )
            return;
        if ( c == "opengate" )
        {
            yw->SectorAt(sx, sy).PurposeType = cellArea::PT_GATEOPENED;   // an open gate there (the station may beam onto it)
            printf("[PLAY-TEST] t=%d host: sector %d,%d is an open gate now\n", now, sx, sy);
        }
        else
        {
            s_landArm = true;
            s_landX = sx;
            s_landY = sy;
            printf("[PLAY-TEST] t=%d host: armed: beams to %d,%d on the first frame after landing on an open gate\n", now, sx, sy);
        }
    }
    else if ( c == "turnslow" && g_netShared.Host() && yw->_userRobo && w.size() >= 3 )
    {
        s_turnLeft = atof(w[1].c_str()) * M_PI / 180.0;
        s_turnUntil = now + std::max(1, atoi(w[2].c_str())) * 1000;
        s_turnLast = now;
        printf("[PLAY-TEST] t=%d host: the station turns %s degrees over %s s\n", now, w[1].c_str(), w[2].c_str());
    }
    else if ( c == "turnstation" && g_netShared.Host() && yw->_userRobo && w.size() >= 2 )
    {
        // the station turns about its up axis, its guns with it (as yparobo.cpp sub_4A1014 / sub_4A1270)
        NC_STACK_yparobo *robo = static_cast<NC_STACK_yparobo *>(yw->_userRobo);
        const float a = (float)(atof(w[1].c_str()) * M_PI / 180.0);
        robo->_rotation = mat3x3::RotateY(a) * robo->_rotation;
        for ( const World::TRoboGun &rg : robo->GetGuns() )
            if ( NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(rg.gun_obj) )
                g->ypagun_func129(robo->_rotation.AxisY(), -a);
        printf("[PLAY-TEST] t=%d host: the station turned %s degrees\n", now, w[1].c_str());
    }
    else if ( c == "cell" && yw->_userRobo )
    {
        // the station's sector and the 3 x 3 around it as this machine has them (purpose/owner): a building started
        // on the host shows on every machine
        const int cx = yw->_userRobo->_cellId.x, cy = yw->_userRobo->_cellId.y;
        std::string t;
        for ( int dy = -1; dy <= 1; dy++ )
            for ( int dx = -1; dx <= 1; dx++ )
                if ( cx + dx >= 0 && cy + dy >= 0 && cx + dx < yw->_mapSize.x && cy + dy < yw->_mapSize.y )
                {
                    const cellArea &ce = yw->SectorAt(cx + dx, cy + dy);
                    t += fmt::sprintf(" %d,%d:%d/%d", cx + dx, cy + dy, (int)ce.PurposeType, (int)ce.owner);
                }
        printf("[PLAY-TEST] t=%d %s: station at sector %d,%d (pos %.0f,%.0f); sectors purpose/owner:%s\n", now,
               g_netShared.Host() ? "host" : "guest", cx, cy, yw->_userRobo->_position.x, yw->_userRobo->_position.z, t.c_str());
    }
    else if ( c == "who" )
    {
        const Occupancy o = Drivers();
        std::string t;
        for ( int i = 0; i < o.count; i++ )
            t += fmt::sprintf(" seat %d %s 0x%08x;", o.who[i].seat, o.who[i].kind == OK_GUN ? "gun" : "unit", o.who[i].unit);
        printf("[PLAY-TEST] t=%d %s: drivers (revision %u):%s\n", now, g_netShared.Host() ? "host" : "guest", o.revision,
               t.empty() ? " none" : t.c_str());
    }
}

void TestFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_read )
    {
        s_read = true;
        s_t0 = Now(yw);
        if ( const char *e = getenv("UA_SHARED_PLAY") )
        {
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
                    s_plan.push_back({atoi(item.c_str()), item.substr(colon + 1)});
                item.clear();
            }
            printf("[PLAY-TEST] %zu scripted items\n", s_plan.size());
        }
    }
    static uint32_t planMission = 0;
    const bool newMission = planMission && s_mission && s_mission != planMission;
    if ( s_mission )
        planMission = s_mission;
    if ( newMission && getenv("UA_TEST_EVERY_MISSION") )
    {
        // a new mission's clock (restart, next mission): the plan runs again from its start
        s_t0 = Now(yw);
        s_next = 0;
        s_driveUntil = 0;
        printf("[PLAY-TEST] new mission: %zu scripted items again\n", s_plan.size());
    }
    while ( s_next < s_plan.size() && Now(yw) - s_t0 >= s_plan[s_next].at * 1000 )
        Run(yw, s_plan[s_next++].cmd);
    NC_STACK_yparobo *robo = g_netShared.Host() ? dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo) : nullptr;
    if ( robo && s_turnLeft != 0.0 )
    {
        // the gradual turn: this frame's share, the guns with the station (as yparobo.cpp sub_4A1014 / sub_4A1270)
        const int now = Now(yw);
        const int left = s_turnUntil - s_turnLast;
        double a = left <= 0 ? s_turnLeft : s_turnLeft * std::min(1.0, (double)(now - s_turnLast) / left);
        s_turnLeft -= a;
        if ( std::fabs(s_turnLeft) < 1e-6 || now >= s_turnUntil )
        {
            a += s_turnLeft;
            s_turnLeft = 0.0;
        }
        s_turnLast = now;
        robo->_rotation = mat3x3::RotateY((float)a) * robo->_rotation;
        for ( const World::TRoboGun &rg : robo->GetGuns() )
            if ( NC_STACK_ypagun *g = dynamic_cast<NC_STACK_ypagun *>(rg.gun_obj) )
                g->ypagun_func129(robo->_rotation.AxisY(), (float)-a);
        if ( s_turnLeft == 0.0 )
            printf("[PLAY-TEST] t=%d host: the gradual turn is done\n", now);
    }
    if ( robo && s_landArm )
    {
        const bool moving = (robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE) != 0;
        const bool onGate = robo->_pSector && robo->_pSector->PurposeType == cellArea::PT_GATEOPENED;
        if ( s_wasMoving && !moving && onGate )
        {
            s_landArm = false;
            printf("[PLAY-TEST] t=%d host: first frame after landing on the open gate %d,%d (gate countdown %s)\n", Now(yw),
                   robo->_cellId.x, robo->_cellId.y, robo->_beam_time ? "running" : "not started yet");
            cellArea &cell = yw->SectorAt(s_landX, s_landY);
            update_msg m = yw->_updateMessage;
            m.user_action = World::DOACTION_10;
            m.energy = 0;
            m.target_Sect = &cell;
            m.target_point = World::SectorIDToCenterPos3(cell.CellId);
            m.target_point.y = cell.height - robo->_height;
            robo->QueuedCommand(&m);
            printf("[PLAY-TEST] t=%d host: own beam click on that frame: %s\n", Now(yw),
                   (robo->_roboState & NC_STACK_yparobo::ROBOSTATE_MOVE) ? "BEAMING" : "not beaming");
            RemoteOrders::Order o;
            o.action = RemoteOrders::ACT_BEAM;
            o.sx = (uint16_t)s_landX;
            o.sy = (uint16_t)s_landY;
            const vec3d c = World::SectorIDToCenterPos3(cell.CellId);
            o.px = c.x;
            o.pz = c.z;
            RemoteOrders::TestRunNow(yw, 1, o);
        }
        s_wasMoving = moving;
    }
    // the station view turned by the station's own control (this machine only)
    if ( s_viewTurn > 0 && yw->_updateMessage.inpt && yw->_viewerBact == yw->_userRobo )
    {
        yw->_updateMessage.inpt->Sliders[0] = -1.0f;
        s_viewTurn -= std::max<int>(1, yw->_updateMessage.frameTime);
        if ( s_viewTurn <= 0 )
        {
            NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
            printf("[PLAY-TEST] t=%d guest: station view turned to %.1f degrees (the host's station heading unchanged here)\n",
                   Now(yw), r ? r->_viewer_horiz_angle * 180.0 / M_PI : 0.0);
        }
    }
}

// the scripted stick while the guest drives: thrust, slow turns one way then the other, the weapon every 1.5 s, the
// machine gun every other second
void TestInput(NC_STACK_ypaworld *yw)
{
    const int now = Now(yw);
    if ( !s_driveUntil || !yw->_updateMessage.inpt )
        return;
    if ( now >= s_driveUntil )
    {
        s_driveUntil = 0;
        printf("[PLAY-TEST] t=%d %s: scripted drive over, back to the station\n", now, g_netShared.Host() ? "host" : "guest");
        if ( yw->_viewerBact != yw->_userRobo )
            sb_0x4c66f8(yw, yw->_userRobo, yw->_viewerBact);
        return;
    }
    TInputState *in = yw->_updateMessage.inpt;
    const double ph = (now % 20000) / 20000.0 * 2.0 * M_PI;
    float turn = (float)(0.6 * std::sin(ph));
    bool facing = false;
    NC_STACK_ypabact *me = yw->_viewerBact;
    if ( s_hunt && me && yw->_userRobo )
    {
        // the nearest live enemy unit; turn towards it (the turn's sign is learnt: flipped when the angle grows)
        NC_STACK_ypabact *best = nullptr;
        double bd = 1e30;
        for ( NC_STACK_ypabact *r : yw->_unitsList )
        {
            if ( r->_owner == yw->_userRobo->_owner || r->_owner == 0 )
                continue;
            auto look = [&](NC_STACK_ypabact *x) {
                if ( !Alive(x) || x->_bact_type == BACT_TYPES_MISSLE || x->_bact_type == BACT_TYPES_ROBO )
                    return;
                const double d = (x->_position - me->_position).length();
                if ( d < bd ) { bd = d; best = x; }
            };
            for ( NC_STACK_ypabact *c : r->_kidList )
            {
                look(c);
                for ( NC_STACK_ypabact *k : c->_kidList )
                    look(k);
            }
        }
        if ( best )
        {
            vec3d d = best->_position - me->_position;
            d.y = 0.0;
            const double l = d.length();
            vec3d f = me->_rotation.AxisZ();
            f.y = 0.0;
            const double fl = f.length();
            if ( l > 1.0 && fl > 0.01 )
            {
                const double c = std::max(-1.0, std::min(1.0, d.dot(f) / (l * fl)));
                const double ang = std::acos(c);
                if ( now >= s_huntCheck )
                {
                    if ( s_huntLast >= 0.0 && ang > s_huntLast + 0.05 && ang > 0.3 )
                        s_huntSign = -s_huntSign;
                    s_huntLast = ang;
                    s_huntCheck = now + 1500;
                }
                turn = (float)(s_huntSign * std::min(1.0, ang));
                facing = ang < 0.25 && l < 2500.0;
            }
        }
    }
    if ( s_edge )
    {
        in->Buttons = Common::BitMan<32>();
        in->Sliders[0] = 1.0f;   // as far as the mount lets it turn, and held there
        in->Sliders[1] = 0.0f;
        if ( now % 1500 < 40 )
            in->Buttons.Set(0);
        return;
    }
    if ( s_still )
    {
        in->Buttons = Common::BitMan<32>();
        return;
    }
    if ( s_crash )
    {
        in->Buttons = Common::BitMan<32>();
        in->Sliders[0] = 0.0f;
        in->Sliders[1] = (now / 3000) % 2 ? 1.0f : -1.0f;   // dive, climb, dive ...
        in->Sliders[2] = 1.0f;
        in->Sliders[3] = 0.0f;
        in->Sliders[4] = 1.0f;
        return;
    }
    if ( s_driveKind == 1 )
    {
        in->Sliders[3] = turn;    // steering
        in->Sliders[4] = 1.0f;    // full ahead
    }
    else
    {
        in->Sliders[0] = turn * 0.5f;   // a wide turn
        in->Sliders[1] = (now / 4000) % 2 ? 0.15f : -0.1f;   // a little up and down
        in->Sliders[2] = 1.0f;
    }
    in->Buttons = Common::BitMan<32>();
    if ( s_hunt ? (facing && now % 600 < 40) : now % 1500 < 40 )
        in->Buttons.Set(0);   // the weapon
    if ( s_hunt ? facing : (now / 1000) % 2 == 0 )
        in->Buttons.Set(2);   // the machine gun
}

}

void TestNoteCrash(NC_STACK_ypabact *u, double cost)
{
    static uint32_t n = 0;
    if ( !s_on || !GuestDrives(u) )
        return;
    if ( ++n <= 10 || n % 50 == 0 )
    {
        printf("[PLAY] t=%d guest: crash touch %u of 0x%08x at speed %.1f: %.0f energy not taken here (energy %d, the host decides)\n",
               Now(s_yw), n, u->_gid, u->_fly_dir_length, cost, u->_energy);
        fflush(stdout);
    }
}

void TestNoteHit(NC_STACK_ypabact *by, NC_STACK_ypabact *victim, int energy, bool kills)
{
    if ( !s_on || !g_netShared.Host() )
        return;
    // the vehicle the host player drives itself: its hits taken, for comparison with a guest-driven one
    if ( s_yw && victim == s_yw->_viewerBact && victim != s_yw->_userRobo && IsVehicle(victim) )
    {
        static uint32_t hostTaken = 0;
        if ( ++hostTaken <= 40 || kills )
            printf("[PLAY] t=%d host: hit on the host-driven vehicle: %s 0x%08x from %s 0x%08x energy %d%s\n", Now(s_yw),
                   KindName(victim), victim->_gid, by ? KindName(by) : "?", by ? by->_gid : 0, energy, kills ? ", destroyed" : "");
        return;
    }
    if ( !g_copyCount )
        return;
    const bool dealt = IsCopy(by), taken = IsCopy(victim);
    if ( !dealt && !taken )
        return;
    static uint32_t dealtN = 0, takenN = 0, killsN = 0;
    (dealt ? dealtN : takenN)++;
    if ( dealt && kills )
        killsN++;
    if ( kills || (dealt ? dealtN : takenN) <= 40 || (dealt ? dealtN : takenN) % 25 == 0 )
    {
        printf("[PLAY] t=%d host: hit %s the guest's vehicle: %s 0x%08x (owner %d) energy %d%s; hits dealt %u, taken %u, kills %u\n",
               Now(s_yw), dealt ? "by" : "on", dealt ? KindName(victim) : (by ? KindName(by) : "?"),
               dealt ? victim->_gid : (by ? by->_gid : 0), dealt ? victim->_owner : (by ? by->_owner : 0), energy,
               kills ? (dealt ? ", destroyed" : ", the guest's vehicle destroyed") : "", dealtN, takenN, killsN);
        fflush(stdout);
    }
}

namespace
{
// the host's view of the lease every 10 s (position agreement: compare with the guest's "drives" lines)
void TestHostLineOf(NC_STACK_ypaworld *yw, int st);
void TestHostLine(NC_STACK_ypaworld *yw)
{
    const int now = Now(yw);
    if ( !g_copyCount )
        return;
    if ( s_lastHostLine != INT_MIN && now - s_lastHostLine < 10000 && now >= s_lastHostLine )
        return;
    s_lastHostLine = now;
    for ( int st = 1; st <= kLeaseSeats; st++ )
        if ( s_hl[st].on && g_copies[st] )
            TestHostLineOf(yw, st);
}

void TestHostLineOf(NC_STACK_ypaworld *yw, int st)
{
    const int now = Now(yw);
    const HostLease &s_hl1 = s_hl[st];
    NC_STACK_ypabact *const lv = g_copies[st];
    std::string followers;
    if ( !lv->_kidList.empty() )
    {
        double sum = 0.0, mx = 0.0;
        int n = 0;
        for ( NC_STACK_ypabact *k : lv->_kidList )
            if ( Alive(k) )
            {
                followers += fmt::sprintf(" [0x%08x status %d targets %d/%d to %.0f,%.0f]", k->_gid, (int)k->_status, (int)k->_primTtype,
                                          (int)k->_secndTtype, k->_primTpos.x, k->_primTpos.z);
                const double d = (k->_position - lv->_position).length();
                sum += d;
                mx = std::max(mx, d);
                n++;
            }
        followers += fmt::sprintf("; %d followers %.0f from it on average, %.0f at most (target type %d, status %d)", n,
                                 n ? sum / n : 0.0, mx, (int)lv->_primTtype, (int)lv->_status);
    }
    printf("[PLAY] t=%d host: seat %d lease %u: %s 0x%08x at %.0f,%.0f,%.0f energy %d (states used %u, refused %u; shots %u)%s\n", now,
           st, s_hl1.lease, KindName(lv), lv->_gid, lv->_position.x, lv->_position.y, lv->_position.z,
           lv->_energy, s_hl1.used, s_hl1.refusedMove + s_hl1.refusedField, s_hl1.shotsFired, followers.c_str());
    fflush(stdout);
}
}
#endif
}
