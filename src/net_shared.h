#ifndef UA_NET_SHARED_H
#define UA_NET_SHARED_H

// Shared station: a network session in which every player is the SAME faction (one station, one energy pool, one set
// of squads). The host loads a single-player campaign mission and simulates the whole world exactly as solo play
// does; every guest loads the same mission from its own data files, simulates nothing (every station and unit there
// is a copy) and shows the host's world with the shared station as "mine".
//
// Two notions that a versus game keeps in one:
//   - owner: the faction (1 = Resistance ...). In a shared session every player has the same owner.
//   - seat:  the machine, bound to its transport connection (src/net_seats.h: seat 0 the host, 1..3 guests in the
//            order the host admitted them; on the wire and in Session::seats[] below a seat is written as seat + 1, so
//            1 = the host and 0 = none). Per-machine bookkeeping (who is ready, who left, who was heard from last,
//            message order, summaries) is kept per seat, never per owner, because several machines play one owner,
//            and never by name: two players may share a callsign.
// And one more rule split: which machine SIMULATES an owner's units (decides damage, deaths, creation):
//   - no network game: this machine, every owner;
//   - versus (1998): only this machine's own owner;
//   - shared station: the host every owner, a guest none.
//
// Wire format (only in a shared session; a versus game sends exactly what it sent before):
//   - every game message carries the sender's seat in byte kSeatOffset of its header (uamessage_base::p[0], a byte
//     that was always 0);
//   - the start message (UAMSG_LOAD) carries kModeShared in byte kModeOffset (p[1]);
//   - the session name is "S<level>|<host name>|<build date>" instead of "<level>|..." (a game that does not know
//     the mode reads no level from it: it joins nothing it cannot play).
//   - a station's death (UAMSG_HOSTDIE) and a building's guns (UAMSG_BUILDINGVHCL) carry their station's id in the
//     header's message counter (msgCnt, bytes 8..11, never used by the 1998 messages): a campaign mission can have
//     several stations of one owner;
//   - a full update of a station is followed by its units' full command ids (UAMSG_SHAREDCMDS, src/yw_net.h).
//   - byte 15 (p[2]) carries the sender's phase + 1 (src/net_msgcheck.h PutPhase);
//   - the co-op control message (UAMSG_COOP_CONTROL, src/coop_control.h) carries seats, the roster, heartbeats and
//     the later co-op parts' kinds, each registered with its size, phases and direction.
// The shared messages (UAMSG_SHARED, UAMSG_SHAREDCELLS, UAMSG_SHAREDCMDS, UAMSG_COOP_CONTROL) are known only while a
// shared session is active: in any other game they are unknown ids, as in every older version.
// Every other send clears bytes 13..14, so a versus game after a shared session sends exactly what it sent before.
// A message from a guest that speaks for the world (a new unit, a hit, a death, a sector change...) is refused by the
// host in every phase of the session (GuestMayOriginate): in this first version a guest only takes part in the lobby,
// says it is ready, talks (chat), answers pings, reports (state summary, leaving) and asks for a full update; in the
// mission it also sends orders, lease messages and its leased vehicle's state (src/shared_play.h).
//
// No engine headers: tests/net_shared_test.cpp checks it on its own.

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "net_seats.h"

namespace NetShared {

constexpr size_t kStationIdOffset = 8;   // uamessage_base::msgCnt (UAMSG_HOSTDIE in a shared session)
constexpr size_t kSeatOffset = 13;   // uamessage_base: msgID 0..3, tstamp 4..7, msgCnt 8..11, owner 12, p[0] 13
constexpr size_t kModeOffset = 14;   // p[1]
constexpr uint8_t kModeShared = 'S';
constexpr int kSeats = NetSeats::kSeats;   // the lobby's four places
constexpr uint32_t kMsgBase = 1000;  // UAMSG_BASE (src/yw_net.h)

enum Role : uint8_t
{
    ROLE_NONE = 0,   // not a shared session (single player, versus)
    ROLE_HOST = 1,
    ROLE_GUEST = 2
};

// Wire seat numbers (1..kSeats, 0 = none) from a registry seat (0..3): NetSeats::WireSeat. SeatOfIndex is kept for the
// lobby's list positions only (it names no machine).
inline uint8_t SeatOfIndex(int index)
{
    return (index >= 0 && index < kSeats) ? (uint8_t)(index + 1) : 0;
}

inline bool SeatValid(int seat)
{
    return seat >= 1 && seat <= kSeats;
}

inline void PutSeat(void *msg, uint8_t seat)
{
    ((uint8_t *)msg)[kSeatOffset] = seat;
}

inline uint8_t ReadSeat(const void *msg)
{
    return ((const uint8_t *)msg)[kSeatOffset];
}

inline void PutMode(void *msg, uint8_t mode)
{
    ((uint8_t *)msg)[kModeOffset] = mode;
}

inline bool ReadModeShared(const void *msg)
{
    return ((const uint8_t *)msg)[kModeOffset] == kModeShared;
}

// Does this machine simulate (decide for) the units of `owner`? myOwner = this machine's station owner.
inline bool Simulates(Role role, bool netGame, int owner, int myOwner)
{
    if ( !netGame )
        return true;
    if ( role == ROLE_HOST )
        return true;
    if ( role == ROLE_GUEST )
        return false;
    return owner == myOwner;
}

// A unit-removal message's tree check (UAMSG_DESTROYVHCL; 1998: the station's unit count drops by exactly one, else the
// copy is taken as broken and a full update is asked for). In a shared mission the tree counted is the removed unit's own
// station, so when the unit removed IS that station (an enemy station gone after its death) the count is of the very tree
// just taken out of the world: nothing to compare, and no full update is needed. Every other removal is checked as in 1998.
inline bool RemovalCountOk(bool removedTheStation, int before, int after)
{
    return removedTheStation || after == before - 1;
}

// After a full update from the host handed the guest's vehicle back: ask for the same unit again (once, by itself) when
// it is still there, alive, still a vehicle and the guest has a view to move from; the host still decides the grant.
// Otherwise the guest is told the vehicle is gone.
inline bool ReaskAfterUpdate(bool exists, bool alive, bool vehicle, bool haveView)
{
    return exists && alive && vehicle && haveView;
}

// The session name's first field: "<level>" (versus) or "S<level>" (shared station)
inline std::string LevelField(int level, bool shared)
{
    return (shared ? "S" : "") + std::to_string(level);
}

// Reads the first field of a session name (up to the first '|'). False = no level there (*level = 0).
inline bool ParseLevelField(const std::string &sessionName, int *level, bool *shared)
{
    *level = 0;
    *shared = false;
    const size_t bar = sessionName.find('|');
    if ( bar == std::string::npos )
        return false;
    std::string f = sessionName.substr(0, bar);
    bool s = false;
    if ( !f.empty() && f[0] == 'S' )
    {
        s = true;
        f.erase(0, 1);
    }
    if ( f.empty() || f.size() > 3 )
        return false;
    int n = 0;
    for (char c : f)
    {
        if ( c < '0' || c > '9' )
            return false;
        n = n * 10 + (c - '0');
    }
    if ( n <= 0 || n >= 256 )
        return false;
    *level = n;
    *shared = s;
    return true;
}

// The phases of a shared session as the host sees a guest: the lobby (joined, nothing loaded), loading (the mission is
// built, waiting for every "ready"), the mission (started). Teardown is the lobby again (the session is reset).
enum Phase : uint8_t
{
    PHASE_LOBBY = 0,
    PHASE_LOADING = 1,
    PHASE_MISSION = 2
};

// The messages a guest may send (by id - kMsgBase, src/yw_net.h), per phase:
//   lobby:   chat (18), its faction / welcome / ready (21, 22, 23), its data checksum (37)
//   loading: "ready to play" (15), chat (18), leaving (35), a ping answer (39); and what a guest that already started
//            sends a moment early: an update request (24), its state summary (45)
//   mission: chat (18), update request (24), leaving (35), ping answer (39), state summary (45); a late "ready" (15);
//            its orders (46), lease messages (48) and its leased vehicle's state (49) (src/shared_play.h: the host
//            checks each one against its own world)
//   every phase: the co-op control message (53: its kind's own direction and phases are checked, src/coop_control.h)
// Everything else speaks for the world, which only the host simulates.
inline bool GuestMayOriginate(uint32_t msgId, Phase phase)
{
    if ( msgId < kMsgBase )
        return false;
    const uint32_t m = msgId - kMsgBase;
    if ( m == 53 )
        return phase <= PHASE_MISSION;
    switch ( phase )
    {
    case PHASE_LOBBY:
        return m == 18 || m == 21 || m == 22 || m == 23 || m == 37;
    case PHASE_LOADING:
        return m == 15 || m == 18 || m == 24 || m == 35 || m == 39 || m == 45;
    case PHASE_MISSION:
        return m == 15 || m == 18 || m == 24 || m == 35 || m == 39 || m == 45 || m == 46 || m == 48 || m == 49;
    default:
        return false;
    }
}

// Ping answers per seat: only the answer to the last ping sent to that seat counts, once
struct PingWait
{
    uint32_t sentAt = 0;     // game time of the outstanding ping (0 = none)
    bool Answer(uint32_t echoed, uint32_t now, uint32_t *latency)
    {
        if ( sentAt == 0 || echoed != sentAt || now < echoed )
            return false;
        *latency = now - echoed;
        sentAt = 0;
        return true;
    }
};

// Per-machine bookkeeping of a shared session (one record per seat)
struct Seat
{
    std::string name;            // display only
    uint64_t conn = 0;           // the connection this record belongs to (src/net_seats.h); a new binding resets it
    uint32_t generation = 0;     // ... its binding's generation
    bool ready = false;          // loaded the mission and said so
    bool gone = false;           // left or was removed (nothing of the world goes with it)
    uint32_t lastHeard = 0;      // game time of the last message from it
    uint32_t lastHeardWall = 0;  // wall-clock ms of the same (the wait for "ready" spins without game time)
    uint32_t timeStamp = 0;      // newest message time stamp seen from it (message order, per seat)
    uint32_t messageCount = 0;   // next expected message counter from it (per seat)
    uint32_t digestSeq = 0, digestGameTime = 0, digestArrival = 0;   // its last state summary
    int32_t problemCountDown = 0;
    PingWait ping;               // the host's outstanding ping to it
    uint32_t latency = 0;        // its last answered ping (shared host: shown and logged; it holds nothing)
    uint8_t status = 0;          // as TNetPlayerData::Status: 1 playing, 2 problem, 3 left normally, 4 gone
};

struct Session
{
    Role role = ROLE_NONE;
    int level = 0;               // the campaign mission (single-player level id)
    uint8_t owner = 0;           // the shared station's owner (set when the mission is loaded)
    uint8_t mySeat = 0;
    bool levelMissing = false;   // a guest: this computer has no such single-player mission
    bool loaded = false;         // the mission is built here (loading phase until it starts)
    uint32_t loadedWall = 0;     // wall-clock ms when it was built (the wait for the host's ready is bounded from it)
    uint32_t loadWaitMs = 0;     // the host: the start deadline (net.waitstart, ms) counted on the wall clock from loadedWall
    struct EarlyReady { uint64_t conn = 0; uint32_t station = 0; uint32_t start = 0; };   // (start: the start id it names)
    std::vector<EarlyReady> earlyReady;    // "ready" receipts (connection, station id) that came before this machine
                                           // built the mission
    NetSeats::Table table;       // the seat registry (the host's is authoritative; a guest's is the roster's copy)
    uint32_t epoch = 0;          // this mission's number (src/shared_play.h; the host makes it, a guest learns it)
    uint32_t startId = 0;        // this start's id (src/coop_flow.h MakeStartId): the host makes it before LOAD, a guest
                                 // takes it from LOAD; echoed in loaded receipts and BEGIN, the mission number of the
                                 // mission it starts; its low byte is stamped on every shared message (header byte 14);
                                 // kept through the session (the next start's serial follows it)
    bool rosterSeen = false;     // a guest: a roster from the host arrived this session
    // the start (src/coop_page.cpp GO, src/yw_net.cpp the load barrier): the exact set of guest bindings GO checked;
    // only they may load, only their loaded receipts (with the right station id) count, and the host's BEGIN goes out
    // when every one of them has reported or was detached at the deadline
    std::vector<NetSeats::Binding> startSet;
    uint32_t startSerial = 0;    // the host: this start's BEGIN number (0 = BEGIN not sent yet); a guest: the one it took
    uint32_t beginSentWall = 0, beginLastWall = 0;   // the host: when BEGIN first / last went out
    bool beginSeen = false;      // a guest: the host's BEGIN came (it enters play only then)
    uint32_t beginStation = 0;   // ... and the station id it named
    uint32_t endSerial = 0;      // the host: the number its mission end carries (a guest echoes it in CK_END_ACK)
    bool myReady = false;        // a guest: its own READY in this lobby (its row; others' come from the roster)
    uint32_t selectionRev = 0;   // the host: the lobby selection's revision (each mission change a new one); a guest:
                                 // the newest it took (src/coop_campaign.h TakeSelection)
    uint32_t readyRev = 0;       // a guest: its READY messages' revision (each READY a new one)
    struct DataCheck { int level = 0; uint32_t checksum = 0; };
    std::map<uint64_t, DataCheck> dataByConnection;   // the host: each live connection's data checksum and its level
    bool endSent = false;        // the host: the mission's end was sent
    Seat seats[kSeats + 1];      // [1..kSeats]

    bool Active() const { return role != ROLE_NONE; }
    Phase PhaseNow(bool started) const { return !loaded ? PHASE_LOBBY : (started ? PHASE_MISSION : PHASE_LOADING); }
    bool Host() const { return role == ROLE_HOST; }
    bool Guest() const { return role == ROLE_GUEST; }

    void Reset() { *this = Session(); }

    // The per-seat records from the registry (the host's own table; a guest's copy from the roster plus the two
    // connections it knows: the host's and its own). A seat whose binding changed starts a fresh record; a seat that
    // is free or leaving keeps its record marked gone until the registry frees it.
    void SyncSeats()
    {
        for ( int s = 0; s < kSeats; s++ )
        {
            const NetSeats::Slot &g = table.slots[s];
            Seat &r = seats[s + 1];
            // a guest keeps records only for the host and itself: it takes no other guest's word for anything (the
            // roster's other entries are for display: table)
            if ( role == ROLE_GUEST && s != NetSeats::kHostSeat && NetSeats::WireSeat(s) != mySeat )
            {
                r = Seat();
                continue;
            }
            if ( g.state == NetSeats::FREE )
            {
                if ( !r.name.empty() || r.conn )
                {
                    r.gone = true;
                    if ( r.status != 3 )
                        r.status = 4;
                }
                continue;
            }
            if ( r.generation != g.generation || (g.conn && r.conn != g.conn) )
            {
                r = Seat();
                r.conn = g.conn;
                r.generation = g.generation;
                r.lastHeardWall = g.lastHeardWall;
            }
            r.name = g.name;
            if ( g.state == NetSeats::LEAVING )
                r.gone = true;
        }
    }

    // the wire seat (1..kSeats) of a connection; 0 = it has none. Never a name: two players may share one.
    uint8_t SeatOfConn(uint64_t conn) const
    {
        const int s = table.SeatOf(conn);
        return s == NetSeats::kNone ? 0 : NetSeats::WireSeat(s);
    }

    // a wire seat's record (nullptr: none, or the seat is free)
    Seat *SeatRec(uint8_t wireSeat) { return SeatValid(wireSeat) && table.slots[wireSeat - 1].state != NetSeats::FREE ? &seats[wireSeat] : nullptr; }
    uint64_t ConnOf(uint8_t wireSeat) const { return SeatValid(wireSeat) ? table.slots[wireSeat - 1].conn : 0; }

    // every seat with a player that is not gone has said "ready"
    bool AllReady() const
    {
        int players = 0;
        for (int s = 1; s <= kSeats; s++)
        {
            if ( (seats[s].name.empty() && !seats[s].conn) || seats[s].gone )
                continue;
            players++;
            if ( !seats[s].ready )
                return false;
        }
        return players > 0;
    }

    int PlayersIn() const
    {
        int n = 0;
        for (int s = 1; s <= kSeats; s++)
            if ( (!seats[s].name.empty() || seats[s].conn) && !seats[s].gone )
                n++;
        return n;
    }
};

// The host's start over the set GO started (src/yw_net.cpp), one entry per start-set binding, in two steps:
//   1. the load barrier: wait while a present member has not reported loaded; at the load deadline every present
//      member not loaded is removed;
//   2. BEGIN (numbered): sent to every loaded member and re-sent quickly until each acknowledges that number; at the
//      begin deadline every present member that has not acknowledged is removed.
// present = its seat still holds that binding AND the transport lists its connection this moment (a member that
// reported loaded and then went away is not counted). The host commits (enters play) only when no present member is
// left waiting and at least one has acknowledged; with nobody left it cancels. The caller resolves the members to
// remove from a copy of the set before removing anybody.
enum StartStep { START_WAIT = 0, START_SEND_BEGIN = 1, START_COMMIT = 2, START_CANCEL = 3 };
struct StartMember
{
    bool present = false;
    bool loaded = false;   // its loaded receipt (this station id) arrived
    bool begun = false;    // it acknowledged this start's BEGIN number
};
struct StartPlan
{
    StartStep step = START_WAIT;
    std::vector<size_t> remove;   // indexes into the member list as given (resolve them before removing anyone)
};
inline StartPlan StartDecide(const std::vector<StartMember> &m, bool beginSent, bool loadDeadline, bool beginDeadline)
{
    StartPlan p;
    int loaded = 0, begun = 0, waiting = 0;
    for ( size_t i = 0; i < m.size(); i++ )
    {
        if ( !m[i].present )
            continue;
        if ( !beginSent )
        {
            if ( m[i].loaded )
                loaded++;
            else if ( loadDeadline )
                p.remove.push_back(i);
            else
                waiting++;
        }
        else
        {
            if ( !m[i].loaded )
                p.remove.push_back(i);   // (cannot happen: BEGIN went only to loaded members) never waited for
            else if ( m[i].begun )
                begun++;
            else if ( beginDeadline )
                p.remove.push_back(i);
            else
                waiting++;
        }
    }
    if ( waiting > 0 )
        p.step = START_WAIT;
    else if ( !beginSent )
        p.step = loaded > 0 ? START_SEND_BEGIN : START_CANCEL;
    else
        p.step = begun > 0 ? START_COMMIT : START_CANCEL;
    return p;
}
constexpr uint32_t kBeginResendMs = 250;     // BEGIN again to members that have not acknowledged it
constexpr uint32_t kBeginDeadlineMs = 8000;  // ... and they are removed after this

// Message order per seat: returns 0 in order, 1 older than the newest seen (its time stamp went back), as the 1998
// per-owner check did; updates the seat's watermark when newer
inline int OrderCheck(Seat *s, uint32_t timeStamp)
{
    if ( timeStamp >= s->timeStamp )
    {
        s->timeStamp = timeStamp;
        return 0;
    }
    return 1;
}

}

#endif
