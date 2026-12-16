#ifndef UA_NET_SEATS_H
#define UA_NET_SEATS_H

// 2026-12-03: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the idea of a
// fixed four-slot player table with the host in slot 0, a slot reused only once its player has left (and what that
// player held released first), and a host roster sent on every change and again every few seconds. Their table is
// keyed by player name and filled from what clients report; this one is keyed by the transport connection and filled
// only by the host (see "Differences" below).
//
// The seat registry of a shared-station session (src/net_shared.h): four seats bound to TRANSPORT CONNECTIONS.
//   seat 0      the host (this game when hosting)
//   seats 1..3  guests, in the order the host admitted them; a seat keeps its player for the whole connection
// A seat is identified by the connection (the network library's 64-bit user id, unique for the life of the program:
// src/netlib/zndNet.cpp GenerateID), never by a name. Names are for display only: two players may share a callsign
// (the network library gives the second one a suffix, but nothing here relies on that).
// On the wire a seat travels as `seat + 1` (src/net_shared.h kSeatOffset; 0 there means "no seat", which every
// versus message carries); WireSeat / SeatOfWire convert. The 1998 lobby's per-player arrays are not seats.
//
// Only the host assigns seats. A guest learns its own seat from a message the host addresses to its connection
// (src/coop_control.h CK_SEAT) and the whole table from the host's roster (CK_ROSTER); a seat number a guest writes
// into a message is never believed (the host takes the seat from the connection the bytes came on).
//
// Differences from how UA-Coop-Edition does it, and why:
//   - connection, not name: their CoopSlotOf found a slot by name, case-insensitively; a second player with the same
//     name took the first one's slot, and a guest that read the roster before its own name was in it took slot 1 by
//     default. Here two connections never share a seat, and nobody's seat depends on what they call themselves.
//   - no slot by first packet: their slots went to whoever's first drive or view message reached the host first, so
//     colours swapped between missions (their 19-11 note). Here a seat is given at admission and kept until the
//     connection ends.
//   - the host's own record: their slot 0 was "the host by convention" and copied from the legacy owner entry; here
//     seat 0 is bound to the host's own connection id like any other seat.
//   - one state per seat (free, joining, in lobby, loading, in mission, leaving) instead of separate name lists for
//     ready, loaded and end acknowledgements; a later barrier asks the table, not a list of names.
//
// No engine headers: tests/net_seats_test.cpp checks it on its own.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace NetSeats
{

constexpr int kSeats = 4;
constexpr int kHostSeat = 0;
constexpr int kNone = -1;
constexpr size_t kNameMax = 31;        // display name bytes kept and sent (a callsign is at most 20, src/coop_campaign.h)

inline bool Valid(int seat) { return seat >= 0 && seat < kSeats; }
inline bool GuestSeat(int seat) { return seat >= 1 && seat < kSeats; }
// the header byte (src/net_shared.h kSeatOffset): seat + 1, 0 = none
inline uint8_t WireSeat(int seat) { return Valid(seat) ? (uint8_t)(seat + 1) : 0; }
inline int SeatOfWire(uint8_t b) { return (b >= 1 && b <= kSeats) ? (int)b - 1 : kNone; }

enum State : uint8_t
{
    FREE = 0,       // nobody
    JOINING = 1,    // a connection is here; its version and mission data are being checked (no game messages yet)
    LOBBY = 2,      // admitted, in the lobby (or the briefing)
    LOADING = 3,    // the mission is being built on that machine
    MISSION = 4,    // playing
    LEAVING = 5,    // said it leaves, or its connection is being closed; nothing of it is used any more
    ENDING = 6,     // the host sent the mission's end; the seat's acknowledgement is awaited (then the lobby)
    STATE_COUNT
};

inline const char *StateName(uint8_t s)
{
    static const char *n[] = {"free", "joining", "lobby", "loading", "mission", "leaving", "ending"};
    return s < STATE_COUNT ? n[s] : "?";
}

// Legal moves of one seat. Anything else is refused (and logged by the caller): a stale or forged message cannot jump
// a seat into the mission or back.
//   FREE -> JOINING (a connection is admitted)                JOINING -> LOBBY (checks passed)
//   LOBBY -> LOADING (the start)   LOADING -> MISSION         MISSION / LOADING -> LOBBY (the mission ended)
//   MISSION / LOADING -> ENDING (the host sent the end) -> LOBBY
//   any taken state -> LEAVING (a clean leave or a drop)      LEAVING -> FREE (released)
// JOINING -> LOADING is not among them: a friend that joins a running mission (src/join_run.h) takes it through
// TransitionLate / Table::MoveLate only, as a late, provisional seat; JOINING -> MISSION never exists.
inline bool Transition(uint8_t from, uint8_t to)
{
    if ( from >= STATE_COUNT || to >= STATE_COUNT || from == to )
        return false;
    switch ( from )
    {
    case FREE: return to == JOINING;
    case JOINING: return to == LOBBY || to == LEAVING;
    case LOBBY: return to == LOADING || to == LEAVING;
    case LOADING: return to == MISSION || to == LOBBY || to == ENDING || to == LEAVING;
    case MISSION: return to == LOBBY || to == ENDING || to == LEAVING;
    case ENDING: return to == LOBBY || to == LEAVING;
    case LEAVING: return to == FREE;
    default: return false;
    }
}

// The one extra move of a late joiner (admitted while the mission runs): its checks passed, it builds the mission
inline bool TransitionLate(uint8_t from, uint8_t to)
{
    return from == JOINING && to == LOADING;
}

// Why a connection did not get a seat (sent to it with a refusal before the host closes the connection)
enum Refusal : uint8_t
{
    REFUSE_NONE = 0,
    REFUSE_FULL = 1,          // all four seats are taken
    REFUSE_IN_MISSION = 2,    // the mission is already running and the host does not let friends join it
    REFUSE_VERSION = 3,       // another game version
    REFUSE_DATA = 4,          // its mission data differs from the host's
    REFUSE_NO_CONNECTION = 5, // no connection id (0): nothing to bind a seat to
    REFUSE_COUNT
};

inline const char *RefusalName(uint8_t r)
{
    static const char *n[] = {"none", "the session is full", "the mission is already running", "another game version",
                              "different mission data", "no connection"};
    return r < REFUSE_COUNT ? n[r] : "?";
}

// A binding: one connection in one seat, for one admission. Every asynchronous piece of work (a delayed kick, a
// queued order's result, a barrier's member) holds the binding, not the bare seat or connection, so work queued for
// an old occupant can never reach the next one: the generation is new on every admission and never reused within a
// session, and connection ids are never reused by the transport (src/netlib/zndNet.cpp GenerateID is monotonic).
struct Binding
{
    uint64_t conn = 0;
    uint32_t generation = 0;
    bool Valid() const { return conn != 0 && generation != 0; }
    bool operator==(const Binding &o) const { return conn == o.conn && generation == o.generation; }
    bool operator!=(const Binding &o) const { return !(*this == o); }
    bool operator<(const Binding &o) const { return conn != o.conn ? conn < o.conn : generation < o.generation; }
};

// One seat. Each group says which part of the programme owns it; the foundation declares every field so later parts
// add behaviour without changing the layout or the roster.
struct Slot
{
    // ---- identity (foundation: net_seats.h, src/yw_net.cpp admission) ----
    uint8_t state = FREE;
    uint64_t conn = 0;            // the transport connection (network library user id); 0 = none
    uint32_t generation = 0;      // this binding's number, new on every admission (never reused within a session)
    uint32_t participant = 0;     // the player's number for score and history (one per admission; a player who left
                                  // this mission and comes back gets its old number again: src/join_run.h Returns)
    std::string name;             // display only

    // ---- compatibility (foundation: admission checks) ----
    bool versionOk = false;       // the join's own version check passed (src/net_join.h)
    bool dataOk = false;          // its mission data checksum matched for dataLevel
    int dataLevel = 0;
    uint32_t dataSum = 0;

    // ---- liveness (foundation) ----
    uint32_t admittedWall = 0;    // wall-clock ms of the admission
    uint32_t lastHeardWall = 0;   // wall-clock ms of the last accepted message from this connection
    uint32_t lastHeardGame = 0;   // game time of the same (mission only)
    bool leftClean = false;       // it said it leaves (CK_LEAVE or the 1998 exit message) before it went
    bool seatAcked = false;       // it acknowledged its seat message for this generation (until then it is re-sent)
    uint32_t seatSentWall = 0;    // when the seat message last went out

    // ---- lobby and flow (the four-seat lobby and flow work owns; the foundation uses ready and briefAck only as
    //      far as today's lobby needs) ----
    bool ready = false;           // said READY for the current selection
    uint32_t readyRev = 0;        // the selection revision that READY was for (lobby and flow)
    uint32_t briefAck = 0;        // the briefing id its machine says it shows (0 = none)
    int briefAckLevel = 0;        // ... and that briefing's mission
    bool loaded = false;          // built the mission and said so (loaded-ready)
    uint32_t begunSerial = 0;     // the start (BEGIN) number this seat acknowledged
    uint32_t endAck = 0;          // the mission end id it acknowledged (lobby and flow; today SharedPlay::EndWait)

    // ---- control (the four-seat control work owns: src/remote_orders.*, src/shared_play.*) ----
    uint32_t orderSeq = 0;        // its order sequence space (the newest sequence accepted)
    uint32_t orderBudget = 0;     // orders it may still send in the current window
    uint32_t leaseId = 0;         // the drive lease it holds (0 = none; one per seat)
    uint32_t leaseUnit = 0;       // ... and its unit

    // ---- presence (the tactical presentation work owns) ----
    uint32_t viewGid = 0;         // the unit it looks through
    uint32_t drivenGid = 0;       // the unit it drives

    // ---- join in progress (src/join_run.h) ----
    bool late = false;            // admitted while the mission ran
    bool provisional = false;     // ... and its mission state is not in yet: it is in no barrier, no world message
                                  // reaches it and it cannot order or drive; cleared when it enters play

    bool Taken() const { return state != FREE; }
    bool Admitted() const { return state == LOBBY || state == LOADING || state == MISSION || state == ENDING; }
    // admitted and counted: what every barrier, the tally and the world's recipients use (a provisional joiner is not)
    bool Counted() const { return Admitted() && !provisional; }
    // a connection is bound here (joining, admitted or ending; not free, not leaving)
    bool Bound() const { return state != FREE && state != LEAVING; }
};

struct AdmitResult
{
    int seat = kNone;
    Refusal refusal = REFUSE_NONE;
    bool fresh = false;           // a new binding (false: this connection already had the seat)
};

// The table. The host owns the only authoritative one; a guest keeps a copy built from the roster (display) plus its
// own seat (from CK_SEAT).
struct Table
{
    Slot slots[kSeats];
    uint32_t nextGeneration = 1;
    uint32_t nextParticipant = 1;
    uint32_t revision = 0;        // bumped on every change a roster shows (seat, state, name, ready)

    void Reset() { *this = Table(); }

    // the seat of a connection (kNone: not seated); a free seat never matches, connection 0 never matches
    int SeatOf(uint64_t conn) const
    {
        if ( conn == 0 )
            return kNone;
        for ( int s = 0; s < kSeats; s++ )
            if ( slots[s].state != FREE && slots[s].conn == conn )
                return s;
        return kNone;
    }

    const Slot *At(int seat) const { return Valid(seat) ? &slots[seat] : nullptr; }

    // the binding of a seat (invalid when the seat is free or leaving)
    Binding BindingOf(int seat) const
    {
        Binding b;
        if ( Valid(seat) && slots[seat].Bound() )
        {
            b.conn = slots[seat].conn;
            b.generation = slots[seat].generation;
        }
        return b;
    }
    // the seat that still holds exactly this binding (kNone: it left, or the seat now has another player)
    int SeatOfBinding(const Binding &b) const
    {
        const int s = SeatOf(b.conn);
        return (s != kNone && slots[s].generation == b.generation && slots[s].Bound()) ? s : kNone;
    }
    Slot *At(int seat) { return Valid(seat) ? &slots[seat] : nullptr; }

    // Seat 0: the host's own connection (when hosting, the host binds itself before anybody joins)
    bool BindHost(uint64_t conn, const std::string &name, uint32_t nowWall)
    {
        if ( conn == 0 )
            return false;
        Slot &h = slots[kHostSeat];
        if ( h.state != FREE && h.conn == conn )
        {
            if ( h.name != Clip(name) )
            {
                h.name = Clip(name);
                revision++;
            }
            return true;
        }
        h = Slot();
        h.state = LOBBY;
        h.conn = conn;
        h.generation = nextGeneration++;
        h.participant = nextParticipant++;
        h.name = Clip(name);
        h.versionOk = h.dataOk = true;
        h.admittedWall = h.lastHeardWall = nowWall;
        revision++;
        return true;
    }

    // A new connection asks for a seat. `missionRunning`: the host's mission is loading or running (no joining then in
    // this version). A connection already seated keeps its seat (a repeated join event changes nothing). Otherwise the
    // first free guest seat; a seat whose player is LEAVING is not free until Release.
    AdmitResult Admit(uint64_t conn, const std::string &name, bool missionRunning, uint32_t nowWall)
    {
        AdmitResult r;
        if ( conn == 0 )
        {
            r.refusal = REFUSE_NO_CONNECTION;
            return r;
        }
        const int had = SeatOf(conn);
        if ( had != kNone )
        {
            r.seat = had;
            return r;
        }
        if ( missionRunning )
        {
            r.refusal = REFUSE_IN_MISSION;
            return r;
        }
        for ( int s = 1; s < kSeats; s++ )
        {
            Slot &g = slots[s];
            if ( g.state != FREE )
                continue;
            g = Slot();
            g.state = JOINING;
            g.conn = conn;
            g.generation = nextGeneration++;
            g.participant = nextParticipant++;
            g.name = Clip(name);
            g.admittedWall = g.lastHeardWall = nowWall;
            revision++;
            r.seat = s;
            r.fresh = true;
            return r;
        }
        r.refusal = REFUSE_FULL;
        return r;
    }

    // A connection asks for a seat while the mission runs and the host lets friends join it: the first free guest seat
    // (or `preferSeat` when that one is free), JOINING, late and provisional; `participant` nonzero: the number of the
    // debriefing row it had in this mission (src/join_run.h Returns), else a new one. Always a new generation.
    AdmitResult AdmitLate(uint64_t conn, const std::string &name, uint32_t nowWall, int preferSeat = kNone, uint32_t participant = 0)
    {
        AdmitResult r;
        if ( conn == 0 )
        {
            r.refusal = REFUSE_NO_CONNECTION;
            return r;
        }
        const int had = SeatOf(conn);
        if ( had != kNone )
        {
            r.seat = had;
            return r;
        }
        int seat = kNone;
        if ( GuestSeat(preferSeat) && slots[preferSeat].state == FREE )
            seat = preferSeat;
        for ( int s = 1; s < kSeats && seat == kNone; s++ )
            if ( slots[s].state == FREE )
                seat = s;
        if ( seat == kNone )
        {
            r.refusal = REFUSE_FULL;
            return r;
        }
        for ( const Slot &o : slots )
            if ( participant && o.state != FREE && o.participant == participant )
                participant = 0;   // that number is in use (never two rows for one number)
        Slot &g = slots[seat];
        g = Slot();
        g.state = JOINING;
        g.conn = conn;
        g.generation = nextGeneration++;
        g.participant = participant ? participant : nextParticipant++;
        g.name = Clip(name);
        g.admittedWall = g.lastHeardWall = nowWall;
        g.late = true;
        g.provisional = true;
        revision++;
        r.seat = seat;
        r.fresh = true;
        return r;
    }

    // A late joiner's checks passed: it builds the mission (JOINING -> LOADING, still provisional)
    bool MoveLate(int seat)
    {
        Slot *s = At(seat);
        if ( !s || !s->late || !s->provisional || !TransitionLate(s->state, LOADING) )
            return false;
        s->state = LOADING;
        revision++;
        return true;
    }

    // A guest of the lobby that resumes the host's saved game with it (src/coop_save_net.h): it enters the host's mission
    // as a friend joining it does, so from the start on it is a late, provisional seat that builds the mission (LOBBY ->
    // LOADING; in no barrier, no world message until its mission state is in, then JoinedLate)
    bool MoveResume(int seat)
    {
        Slot *s = At(seat);
        if ( !s || seat == kHostSeat || s->state != LOBBY || !s->Bound() )
            return false;
        s->state = LOADING;
        s->late = true;
        s->provisional = true;
        s->loaded = false;
        revision++;
        return true;
    }

    // A late joiner's mission state is in and it entered play: counted from now on (LOADING -> MISSION)
    bool JoinedLate(int seat)
    {
        Slot *s = At(seat);
        if ( !s || !s->late || !s->provisional || s->state != LOADING )
            return false;
        s->state = MISSION;
        s->provisional = false;
        revision++;
        return true;
    }

    // Moves a seat to `to` when the move is legal (Transition); false = refused, nothing changed
    bool Move(int seat, uint8_t to)
    {
        Slot *s = At(seat);
        if ( !s || !Transition(s->state, to) )
            return false;
        s->state = to;
        if ( to == LOBBY )
            s->provisional = false;   // a late joiner back in the lobby is an ordinary seat there
        if ( to == LOBBY )
        {
            // back in the lobby: nothing of a mission stays with it
            s->loaded = false;
            s->endAck = 0;
            s->leaseId = s->leaseUnit = 0;
            s->drivenGid = s->viewGid = 0;
        }
        revision++;
        return true;
    }

    // The player of `conn` leaves (clean: it said so; else its connection dropped or it was removed). Only that seat
    // is touched. Returns the seat (kNone: the connection had none). The seat is LEAVING until Release frees it, so a
    // caller can still release what it held (a lease, queued orders) by seat.
    int BeginLeave(uint64_t conn, bool clean)
    {
        const int s = SeatOf(conn);
        if ( s == kNone )
            return kNone;
        Slot &g = slots[s];
        if ( g.state != LEAVING )
        {
            g.state = LEAVING;
            revision++;
        }
        g.leftClean = g.leftClean || clean;
        return s;
    }

    // Frees a LEAVING seat (or any taken guest seat) for the next player; the generation is never reused
    bool Release(int seat)
    {
        Slot *s = At(seat);
        if ( !s || s->state == FREE )
            return false;
        *s = Slot();
        revision++;
        return true;
    }

    // Every message accepted from a connection keeps its seat alive
    void Heard(int seat, uint32_t nowWall, uint32_t gameTime)
    {
        if ( Slot *s = At(seat) )
        {
            s->lastHeardWall = nowWall;
            s->lastHeardGame = gameTime;
        }
    }

    int Count(uint8_t minState = JOINING) const
    {
        int n = 0;
        for ( const Slot &s : slots )
            if ( s.state >= minState && s.state != LEAVING && s.state != FREE )
                n++;
        return n;
    }

    // guests admitted and counted (lobby, loading or mission; a provisional joiner is not)
    int Guests() const
    {
        int n = 0;
        for ( int s = 1; s < kSeats; s++ )
            if ( slots[s].Counted() )
                n++;
        return n;
    }

    // bit s set for every admitted, counted seat (a provisional joiner is in no barrier)
    uint8_t AdmittedMask() const
    {
        uint8_t m = 0;
        for ( int s = 0; s < kSeats; s++ )
            if ( slots[s].Counted() )
                m |= (uint8_t)(1u << s);
        return m;
    }

    // every taken seat but leaving ones, provisional joiners included (what the transport's admission compares)
    int Seated() const
    {
        int n = 0;
        for ( const Slot &s : slots )
            if ( s.Bound() )
                n++;
        return n;
    }

    void SetName(int seat, const std::string &name)
    {
        Slot *s = At(seat);
        if ( s && s->name != Clip(name) )
        {
            s->name = Clip(name);
            revision++;
        }
    }

    void SetReady(int seat, bool ready)
    {
        Slot *s = At(seat);
        if ( s && s->ready != ready )
        {
            s->ready = ready;
            revision++;
        }
    }

    static std::string Clip(const std::string &n) { return n.size() > kNameMax ? n.substr(0, kNameMax) : n; }
};

// ---- liveness ----------------------------------------------------------------------------------------------------
// A seat whose connection said nothing for `limitMs` of wall-clock time is silent. Wall time, not game time: a
// paused or loading machine still pumps the network, and a guest's menu holds its own mission clock. The host sends
// a heartbeat to every guest (src/coop_control.h CK_HEARTBEAT) so an idle lobby still produces traffic.
inline bool Silent(const Slot &s, uint32_t nowWall, uint32_t limitMs)
{
    if ( s.state == FREE || s.state == LEAVING )
        return false;
    return (uint32_t)(nowWall - s.lastHeardWall) > limitMs;
}

constexpr uint32_t kHeartbeatMs = 2000;        // host -> each guest, every phase
constexpr uint32_t kLobbySilenceMs = 20000;    // a lobby seat silent this long is released (the transport's own
                                               // timeout is 15 s; this is the application's bound above it)
constexpr uint32_t kJoiningLimitMs = 30000;    // a connection that never finishes its checks is released

// ---- roster ------------------------------------------------------------------------------------------------------
// The host's complete table for display, sent to every guest (src/coop_control.h CK_ROSTER) on every change and every
// kRosterRepeatMs. Little-endian, no padding:
//   u8 count (1..4), u8[3] the table's revision (24 bits, little-endian; 0 = none: a guest refuses a roster older than
//   the last one it took, so a late one cannot undo a newer seat binding), then count entries: u8 seat (0..3, unique), u8 state (1..4: joining..mission),
//   u8 flags (bit 0 ready, bit 1 host; others 0), u8 nameBytes (1..31), u32 generation (nonzero),
//   u32 participant (nonzero, unique), nameBytes bytes (printable, no 0)
// Nothing in a roster grants anything: a guest uses it to draw the lobby and name players.
constexpr uint32_t kRosterRepeatMs = 5000;
constexpr size_t kRosterHead = 4;
constexpr size_t kRosterEntryHead = 12;
constexpr size_t kRosterMax = kRosterHead + kSeats * (kRosterEntryHead + kNameMax);

enum RosterFlags : uint8_t
{
    RF_READY = 1,
    RF_HOST = 2,
    RF_ALL = 3
};

struct RosterEntry
{
    uint8_t seat = 0;
    uint8_t state = 0;
    uint8_t flags = 0;
    uint32_t generation = 0;
    uint32_t participant = 0;
    std::string name;
};

inline void PutU32LE(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t GetU32LE(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// The roster of a table (seats JOINING, LOBBY, LOADING, MISSION; free and leaving seats are left out). Returns its
// length (0: nothing to send, or `cap` too small).
inline size_t EncodeRoster(const Table &t, uint8_t *out, size_t cap)
{
    if ( cap < kRosterHead )
        return 0;
    size_t at = kRosterHead;
    uint8_t count = 0;
    for ( int s = 0; s < kSeats; s++ )
    {
        const Slot &g = t.slots[s];
        if ( g.state == FREE || g.state == LEAVING )
            continue;
        std::string n = Table::Clip(g.name);
        for ( char &c : n )
            if ( (unsigned char)c < 32 || c == 127 )
                c = '?';
        if ( n.empty() )
            n = "?";
        if ( at + kRosterEntryHead + n.size() > cap )
            return 0;
        out[at] = (uint8_t)s;
        out[at + 1] = g.state;
        out[at + 2] = (uint8_t)((g.ready ? RF_READY : 0) | (s == kHostSeat ? RF_HOST : 0));
        out[at + 3] = (uint8_t)n.size();
        PutU32LE(out + at + 4, g.generation);
        PutU32LE(out + at + 8, g.participant);
        memcpy(out + at + kRosterEntryHead, n.data(), n.size());
        at += kRosterEntryHead + n.size();
        count++;
    }
    if ( count == 0 )
        return 0;
    out[0] = count;
    out[1] = (uint8_t)t.revision;
    out[2] = (uint8_t)(t.revision >> 8);
    out[3] = (uint8_t)(t.revision >> 16);
    return at;
}

// Reads a roster; every field is checked before anything is kept, and the whole roster is refused on any fault
// (false, *why says which). `len` is the exact payload length (the control check measured it).
// a roster's 24-bit revision is newer than b's (serial order; 0 is no revision)
inline bool RosterNewer(uint32_t a, uint32_t b)
{
    const uint32_t d = (a - b) & 0xFFFFFFu;
    return d != 0 && d < 0x800000u;
}

inline bool DecodeRoster(const uint8_t *p, size_t len, std::vector<RosterEntry> *out, const char **why, uint32_t *revision = nullptr)
{
    out->clear();
    auto fail = [&](const char *w) { if ( why ) *why = w; out->clear(); return false; };
    if ( !p || len < kRosterHead )
        return fail("short");
    const uint8_t count = p[0];
    if ( count < 1 || count > kSeats )
        return fail("count");
    if ( revision )
        *revision = (uint32_t)p[1] | ((uint32_t)p[2] << 8) | ((uint32_t)p[3] << 16);
    size_t at = kRosterHead;
    uint8_t seen = 0;
    for ( uint8_t i = 0; i < count; i++ )
    {
        if ( len - at < kRosterEntryHead )
            return fail("short entry");
        RosterEntry e;
        e.seat = p[at];
        e.state = p[at + 1];
        e.flags = p[at + 2];
        const uint8_t nb = p[at + 3];
        e.generation = GetU32LE(p + at + 4);
        e.participant = GetU32LE(p + at + 8);
        if ( e.seat >= kSeats || (seen & (1u << e.seat)) )
            return fail("seat");
        if ( !((e.state >= JOINING && e.state <= MISSION) || e.state == ENDING) )
            return fail("state");
        if ( e.flags & ~RF_ALL )
            return fail("flags");
        if ( ((e.flags & RF_HOST) != 0) != (e.seat == kHostSeat) )
            return fail("host flag");
        if ( nb < 1 || nb > kNameMax )
            return fail("name length");
        if ( e.generation == 0 || e.participant == 0 )
            return fail("generation");
        for ( const RosterEntry &o : *out )
            if ( o.participant == e.participant || o.generation == e.generation )
                return fail("duplicate participant");
        if ( len - at - kRosterEntryHead < nb )
            return fail("short name");
        e.name.assign((const char *)p + at + kRosterEntryHead, nb);
        for ( char c : e.name )
            if ( (unsigned char)c < 32 || c == 127 )
                return fail("name bytes");
        seen |= (uint8_t)(1u << e.seat);
        at += kRosterEntryHead + nb;
        out->push_back(e);
    }
    if ( at != len )
        return fail("trailing bytes");
    return true;
}

// ---- the guest's seat ------------------------------------------------------------------------------------------
// CK_SEAT (host -> one guest, addressed to its connection): u8 seat (1..3), u8 state (1..4), u16 0, u32 generation
// (nonzero), u32 participant (nonzero). A guest takes its seat only from this, only from the host's connection.
constexpr size_t kSeatMsgBytes = 12;

struct SeatMsg
{
    uint8_t seat = 0;
    uint8_t state = 0;
    uint32_t generation = 0;
    uint32_t participant = 0;
};

inline void EncodeSeat(const SeatMsg &m, uint8_t *out)
{
    out[0] = m.seat;
    out[1] = m.state;
    out[2] = out[3] = 0;
    PutU32LE(out + 4, m.generation);
    PutU32LE(out + 8, m.participant);
}

inline bool DecodeSeat(const uint8_t *p, size_t len, SeatMsg *m)
{
    if ( !p || len != kSeatMsgBytes || p[2] || p[3] )
        return false;
    m->seat = p[0];
    m->state = p[1];
    m->generation = GetU32LE(p + 4);
    m->participant = GetU32LE(p + 8);
    return GuestSeat(m->seat) && ((m->state >= JOINING && m->state <= MISSION) || m->state == ENDING) && m->generation != 0 &&
           m->participant != 0;
}

} // namespace NetSeats

#endif
