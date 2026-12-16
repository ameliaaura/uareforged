#ifndef UA_NET_MSGCHECK_H
#define UA_NET_MSGCHECK_H

// Checks one game message inside a received packet BEFORE anything in it is used: is the packet long enough for the
// message its id names, do its size and count fields fit, are its owner fields players (0-7) and its level ids
// levels. A message that fails is dropped (and counted); the rest of that packet is dropped with it, because the
// next message's start can no longer be trusted.
//
// The layout table (sizes and field offsets) comes from the caller (src/yw_net.cpp fills it from the real message
// structs), so this header has no engine dependencies: tests/net_msgcheck_test.cpp checks it on its own.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace NetMsgCheck {

// Every game message starts with: u32 id, u32 time stamp, u32 count, u8 owner, 3 bytes padding.
constexpr size_t kBaseSize = 16;
constexpr size_t kOwnerOffset = 12;
constexpr uint8_t kOwnerMax = 7;          // owners are 0 (nobody / lobby) .. 7
constexpr uint32_t kLevelMax = 255;       // level ids index a table of 256
// The versus lobby's faction fields (FRACTION, WELCOME) hold owner bits: the four playable factions are owners 1
// (Resistance), 3 (Mykonian), 4 (Taerkasten) and 6 (Ghorkov)
constexpr int kFactionBits = (1 << 1) | (1 << 3) | (1 << 4) | (1 << 6);
// exactly one playable faction (0, several, or any other bit: no)
inline bool OneFaction(int v) { return v > 0 && (v & ~kFactionBits) == 0 && (v & (v - 1)) == 0; }

// A versus player's faction choice (FRACTION, and the faction in a WELCOME) as a receiving lobby applies it: the faction
// taken must be one faction of this map (`mapBits`; none known yet: any playable one) that no other player holds
// (`othersHeld`: every other player's recorded faction, this computer's own choice among them). The faction the sender
// gives up is the one this lobby recorded for it (`senderHeld`), never a bit the message names, and it is freed only if
// nobody else holds it. False: the choice is not applied (the message changes nothing here). `freeMask` is the lobby's
// set of free factions, updated on success.
inline bool TakeFaction(int mapBits, int othersHeld, int senderHeld, int newfrac, int *freeMask)
{
    const int onMap = (mapBits & kFactionBits) ? (mapBits & kFactionBits) : kFactionBits;
    if ( !OneFaction(newfrac) || !(newfrac & onMap) || (newfrac & othersHeld) )
        return false;
    const int released = senderHeld & onMap & ~othersHeld;
    *freeMask = ((*freeMask | released) & ~newfrac) & onMap;
    return true;
}

enum Kind : uint8_t
{
    FIXED = 0,      // always `size` bytes
    COUNTED = 1     // a header of `size` bytes, then `count` elements of `elemSize`; a size field gives the total
};

constexpr int kExtraFields = 4;

struct Layout
{
    uint32_t id = 0;
    Kind kind = FIXED;
    uint32_t size = 0;            // FIXED: the message size; COUNTED: the header size (offset of the first element)
    uint16_t sizeOff = 0;         // COUNTED: offset of the total-size field
    uint8_t sizeBytes = 0;        //          its width (2 or 4); 0 = no total-size field: the total is the header
                                  //          plus count * elemSize (a length-prefixed payload, as the co-op control's)
    uint16_t countOff = 0;        // COUNTED: offset of the element count
    uint8_t countBytes = 0;       //          its width (2 or 4)
    uint32_t elemSize = 0;
    uint32_t maxCount = 0;
    bool exactSize = true;        // COUNTED: the size field must be exactly header + count * elemSize (else at least)
    uint16_t ownerFields[kExtraFields] = {0, 0, 0, 0};  // offsets of u8 owner fields (0 = none) that must be 0-7
    uint16_t levelFields[kExtraFields] = {0, 0, 0, 0};  // offsets of u32 level ids (0 = none) that must be 1-255
    // bits of the level ids read as flags, not checked, only when the message's byte flagByteOff equals flagByte (a
    // shared start's late-join bit, src/join_run.h kLoadLateBit); 0 = none: every bit is the level
    uint32_t levelFlagMask = 0;
    uint16_t flagByteOff = 0;
    uint8_t flagByte = 0;
};

enum Result : uint8_t
{
    OK = 0,
    SHORT_BASE,       // fewer bytes left than a message header
    UNKNOWN_ID,       // an id this game does not know (another version, or garbage)
    BAD_OWNER,        // owner field outside 0-7
    TRUNCATED,        // the packet ends inside the message
    BAD_SIZE_FIELD,   // the message's own size field does not fit its count, its header or the packet
    BAD_COUNT,        // more elements than the message can hold
    BAD_OWNER_FIELD,  // another owner field (killer, sector owner, target owner) outside 0-7
    BAD_LEVEL,        // a level id outside 1-255
    BAD_FIELD,        // a field checked by the game itself (prototype or upgrade id, sector) is out of range
    WRONG_SENDER,     // the message speaks for another player than the one who sent it
    // shared session framing (CheckShared / CheckControl below)
    WRONG_DIRECTION,  // a host-only message from a guest, or a guest-only message from the host (or another guest)
    WRONG_PHASE,      // not accepted in the phase the sender's seat (or this machine) is in
    WRONG_SEAT,       // the sending connection has no admitted seat, or the header's seat byte is not its seat
    STALE_EPOCH,      // another mission's (or another level's) message
    UNKNOWN_KIND,     // a control kind nobody registered
    BAD_VERSION,      // a control kind's version this game does not read
    BAD_RESERVED,     // a reserved byte that must be 0 is not
    RESULT_COUNT
};

inline const char *Why(Result r)
{
    switch ( r )
    {
    case OK: return "ok";
    case SHORT_BASE: return "shorter than a message header";
    case UNKNOWN_ID: return "unknown message id";
    case BAD_OWNER: return "owner out of range";
    case TRUNCATED: return "packet ends inside the message";
    case BAD_SIZE_FIELD: return "size field does not fit";
    case BAD_COUNT: return "element count too large";
    case BAD_OWNER_FIELD: return "owner field out of range";
    case BAD_LEVEL: return "level id out of range";
    case BAD_FIELD: return "field out of range";
    case WRONG_SENDER: return "owner does not match the sender";
    case WRONG_DIRECTION: return "wrong direction (host / guest)";
    case WRONG_PHASE: return "not in this phase";
    case WRONG_SEAT: return "the connection has no such seat";
    case STALE_EPOCH: return "another mission's message";
    case UNKNOWN_KIND: return "unknown control kind";
    case BAD_VERSION: return "unknown control version";
    case BAD_RESERVED: return "reserved byte not zero";
    default: return "?";
    }
}

inline uint32_t ReadU(const uint8_t *p, int bytes)
{
    if ( bytes == 1 )
        return p[0];
    if ( bytes == 2 )
    {
        uint16_t v;
        memcpy(&v, p, 2);
        return v;
    }
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

struct Verdict
{
    Result result = OK;
    uint32_t id = 0;
    size_t size = 0;      // the message's own size (valid when result == OK)
};

inline const Layout *Find(uint32_t id, const Layout *table, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if ( table[i].id == id )
            return &table[i];
    return nullptr;
}

// p points at the message, `left` bytes remain in the packet from there.
inline Verdict Check(const uint8_t *p, size_t left, const Layout *table, size_t n)
{
    Verdict v;
    if ( !p || left < kBaseSize )
    {
        v.result = SHORT_BASE;
        return v;
    }
    v.id = ReadU(p, 4);
    const Layout *l = Find(v.id, table, n);
    if ( !l )
    {
        v.result = UNKNOWN_ID;
        return v;
    }
    if ( p[kOwnerOffset] > kOwnerMax )
    {
        v.result = BAD_OWNER;
        return v;
    }
    if ( l->kind == FIXED )
    {
        if ( left < l->size )
        {
            v.result = TRUNCATED;
            return v;
        }
        v.size = l->size;
    }
    else
    {
        const size_t need = (size_t)l->countOff + l->countBytes > (size_t)l->sizeOff + l->sizeBytes
                          ? (size_t)l->countOff + l->countBytes : (size_t)l->sizeOff + l->sizeBytes;
        if ( left < need || left < l->size )
        {
            v.result = TRUNCATED;
            return v;
        }
        const uint32_t count = ReadU(p + l->countOff, l->countBytes);
        const uint32_t total = l->sizeBytes ? ReadU(p + l->sizeOff, l->sizeBytes)
                                            : (uint32_t)std::min<uint64_t>((uint64_t)l->size + (uint64_t)count * l->elemSize, 0xffffffffu);
        if ( count > l->maxCount )
        {
            v.result = BAD_COUNT;
            return v;
        }
        const uint64_t want = (uint64_t)l->size + (uint64_t)count * l->elemSize;
        if ( total < l->size || (l->exactSize ? total != want : total < want) )
        {
            v.result = BAD_SIZE_FIELD;
            return v;
        }
        if ( total > left )
        {
            v.result = TRUNCATED;
            return v;
        }
        v.size = total;
    }
    for (int i = 0; i < kExtraFields; i++)
    {
        const uint16_t o = l->ownerFields[i];
        if ( o && (o >= v.size || p[o] > kOwnerMax) )
        {
            v.result = BAD_OWNER_FIELD;
            return v;
        }
        const uint16_t lo = l->levelFields[i];
        if ( lo )
        {
            uint32_t lvl = (size_t)lo + 4 <= v.size ? ReadU(p + lo, 4) : 0;
            if ( l->levelFlagMask && l->flagByteOff < v.size && p[l->flagByteOff] == l->flagByte )
                lvl &= ~l->levelFlagMask;
            if ( lvl < 1 || lvl > kLevelMax )
            {
                v.result = BAD_LEVEL;
                return v;
            }
        }
    }
    return v;
}

// Counts of dropped messages, by reason (shown in the network log and the state summary lines).
struct Counters
{
    uint32_t dropped[RESULT_COUNT] = {0};
    uint32_t total = 0;

    void Add(Result r)
    {
        if ( r != OK && r < RESULT_COUNT )
        {
            dropped[r]++;
            total++;
        }
    }
};

// ================================================================================================================
// Shared-station sessions (src/net_shared.h). Every message of a shared session is checked here BEFORE its handler
// runs, after Check above measured it: who may send it (direction), in which phase, from which seat, and for which
// mission. The caller supplies what it knows about the sender (src/yw_net.cpp: from the connection the bytes came on,
// never from the bytes).

// phase bits (a set of the phases a message is accepted in)
// The policy phases: what the receiver knows about the sender's seat (the host: the seat's state; a guest receiving
// from the host: its own phase). A kind lists the policy phases it is accepted in; nothing is accepted from a seat
// "because it is joining" unless the kind names PB_JOINING.
enum PhaseBits : uint8_t
{
    PB_LOBBY = 1,       // in the lobby or the briefing (nothing loaded)
    PB_LOADING = 2,     // the mission is built, waiting for the start
    PB_MISSION = 4,     // the mission runs
    PB_ANY = 7,         // lobby, loading or mission (the three phases a sender can state)
    PB_JOINING = 8,     // a seat whose version and data checks are not finished
    PB_ENDING = 16,     // a seat that was sent the mission's end and has not acknowledged it
    PB_ALL = 31
};
inline uint8_t PhaseBit(uint8_t phase) { return phase <= 2 ? (uint8_t)(1u << phase) : 0; }   // NetShared::Phase

enum Direction : uint8_t
{
    DIR_HOST_TO_GUEST = 1,
    DIR_GUEST_TO_HOST = 2,
    DIR_EITHER = 3
};

// The phase a shared-session sender states (header byte 15, uamessage_base::p[2]): its phase + 1, 0 = not stated
constexpr size_t kPhaseOffset = 15;
inline void PutPhase(void *msg, uint8_t phase) { ((uint8_t *)msg)[kPhaseOffset] = phase <= 2 ? (uint8_t)(phase + 1) : 0; }
inline int ReadPhase(const void *msg) { const uint8_t b = ((const uint8_t *)msg)[kPhaseOffset]; return (b >= 1 && b <= 3) ? b - 1 : -1; }

// What the receiver knows when a shared-session message arrives
struct SharedContext
{
    bool receiverIsHost = false;
    bool senderIsHost = false;     // the bytes came on the host's connection (a guest: the only peer it believes)
    int senderSeat = -1;           // the sender connection's seat (NetSeats), -1 = none
    bool senderAdmitted = false;   // ... and that seat is bound (joining, lobby, loading, mission or ending)
    uint8_t senderPolicy = 0;      // the policy phase this machine has for the sender (one PB_* bit, see above)
    int statedSeat = -1;           // the seat the header claims (NetSeats::SeatOfWire), -1 = none
    int statedPhase = -1;          // the phase the header states (ReadPhase), -1 = none
    uint32_t level = 0;            // this machine's session level (0 = none)
    uint32_t epoch = 0;            // this machine's mission number (0 = none known yet)
};

// The rule of one shared-session message id (the caller's table: src/yw_net.cpp)
struct SharedRule
{
    uint32_t id = 0;
    uint8_t direction = DIR_EITHER;
    uint8_t phases = PB_ANY;
    uint16_t levelOff = 0;         // offset of a u32 level that must be this session's (0 = none)
    uint16_t epochOff = 0;         // offset of a u32 mission number that must be this mission's (0 = none)
    bool epochZeroOk = false;      // ... a 0 there is accepted (before the mission number is known)
};

inline const SharedRule *FindShared(uint32_t id, const SharedRule *table, size_t n)
{
    for ( size_t i = 0; i < n; i++ )
        if ( table[i].id == id )
            return &table[i];
    return nullptr;
}

// One shared-session message of `size` bytes (already measured by Check). Order: direction, seat, phase, then the
// level and mission fields; nothing past `size` is read.
inline Result CheckShared(const uint8_t *p, size_t size, const SharedRule &r, const SharedContext &c)
{
    // direction: the host speaks to guests; a guest speaks only to the host (a guest never takes a peer's word)
    const bool fromHostSide = c.senderIsHost;
    if ( fromHostSide && !(r.direction & DIR_HOST_TO_GUEST) )
        return WRONG_DIRECTION;
    if ( !fromHostSide && !(r.direction & DIR_GUEST_TO_HOST) )
        return WRONG_DIRECTION;
    if ( !fromHostSide && !c.receiverIsHost )
        return WRONG_DIRECTION;          // guest to guest: nothing
    // seat: on the host, the sender must hold an admitted seat; the seat byte it writes must be that seat
    if ( c.receiverIsHost )
    {
        if ( c.senderSeat < 0 || !c.senderAdmitted )
            return WRONG_SEAT;
        if ( c.statedSeat != c.senderSeat )
            return WRONG_SEAT;
    }
    // phase: the policy phase this machine has for the sender, and the phase it states, must both be allowed
    if ( !(r.phases & c.senderPolicy) )
        return WRONG_PHASE;
    if ( c.statedPhase < 0 || !(r.phases & PhaseBit((uint8_t)c.statedPhase)) )
        return WRONG_PHASE;
    if ( r.levelOff )
    {
        if ( (size_t)r.levelOff + 4 > size || ReadU(p + r.levelOff, 4) != c.level )
            return STALE_EPOCH;
    }
    if ( r.epochOff )
    {
        if ( (size_t)r.epochOff + 4 > size )
            return STALE_EPOCH;
        const uint32_t e = ReadU(p + r.epochOff, 4);
        if ( !(e == c.epoch && e != 0) && !(r.epochZeroOk && (e == 0 || c.epoch == 0)) )
            return STALE_EPOCH;
    }
    return OK;
}

// ---- the co-op control message (UAMSG_COOP_CONTROL, src/coop_control.h) --------------------------------------
// Known only while a shared session is active (never in ordinary versus). Layout, little-endian, no padding:
//   0  the 16-byte base (u32 id, u32 time stamp, u32 count, u8 owner, u8 seat+1, u8 mode, u8 phase+1)
//   16 u32 level (the session's selected level; 0 none)   20 u32 mission (this mission's number; 0 = before a mission)
//   24 u8 kind   25 u8 version   26 u16 payload bytes     28 the payload (exactly that many bytes)
constexpr size_t kControlHeader = 28;
constexpr size_t kControlMaxPayload = 1172;   // 1,200 bytes a message at most (the transport packs into 1,024-byte
                                              // sends, src/windp.h CONF_SEND_SIZE; larger ones go out on their own)
constexpr uint8_t kControlMaxKinds = 64;

struct ControlKind
{
    uint8_t kind = 0;             // 1..63 (0 is none)
    uint8_t version = 1;
    uint16_t minPayload = 0;
    uint16_t maxPayload = 0;
    uint8_t phases = PB_ANY;      // the policy phases it is accepted in (PB_*, the sender's as the receiver sees it)
    uint8_t direction = DIR_HOST_TO_GUEST;
    bool missionBound = false;    // its mission field must be this mission's number (else 0 or this one)
    bool reliable = true;         // sent guaranteed (the sender's choice; for the record)
    bool liveness = true;         // a message that applied counts as hearing from its sender (false: display only, it
                                  // never keeps a silent sender alive)
    const char *name = "";
};

// The kinds this game reads. Each later co-op part registers its kind with its sizes, phases and direction in one place
// (src/coop_control.h CoopControl::Register); the checker refuses everything else before any handler runs.
struct ControlRegistry
{
    ControlKind kinds[kControlMaxKinds];
    bool used[kControlMaxKinds] = {false};

    // false: kind 0 or out of range, already registered, max under min, max over the cap, or no direction
    bool Register(const ControlKind &k)
    {
        if ( k.kind == 0 || k.kind >= kControlMaxKinds || used[k.kind] || k.maxPayload < k.minPayload ||
             k.maxPayload > kControlMaxPayload || (k.direction & DIR_EITHER) == 0 || (k.phases & PB_ANY) == 0 || k.version == 0 ||
             (k.phases & ~PB_ALL) != 0 )
            return false;
        kinds[k.kind] = k;
        used[k.kind] = true;
        return true;
    }
    const ControlKind *Find(uint8_t kind) const { return (kind < kControlMaxKinds && used[kind]) ? &kinds[kind] : nullptr; }
};

struct ControlView
{
    uint8_t kind = 0, version = 0;
    uint32_t level = 0, mission = 0;
    uint16_t payloadBytes = 0;
    const uint8_t *payload = nullptr;
    const ControlKind *spec = nullptr;
};

// The whole message: length first (nothing is read that is not there), then the registered kind's version, size,
// direction, seat, phase and mission. `left` = bytes left in the packet from p.
inline Verdict CheckControl(const uint8_t *p, size_t left, const ControlRegistry &reg, const SharedContext &c, ControlView *out)
{
    Verdict v;
    if ( !p || left < kBaseSize )
    {
        v.result = SHORT_BASE;
        return v;
    }
    v.id = ReadU(p, 4);
    if ( left < kControlHeader )
    {
        v.result = TRUNCATED;
        return v;
    }
    const uint16_t bytes = (uint16_t)ReadU(p + 26, 2);
    if ( bytes > kControlMaxPayload )
    {
        v.result = BAD_SIZE_FIELD;
        return v;
    }
    if ( left < kControlHeader + bytes )
    {
        v.result = TRUNCATED;
        return v;
    }
    v.size = kControlHeader + bytes;     // measured: a refusal below skips exactly this message
    if ( p[kOwnerOffset] > kOwnerMax )
    {
        v.result = BAD_OWNER;
        return v;
    }
    const ControlKind *k = reg.Find(p[24]);
    if ( !k )
    {
        v.result = UNKNOWN_KIND;
        return v;
    }
    if ( p[25] != k->version )
    {
        v.result = BAD_VERSION;
        return v;
    }
    if ( bytes < k->minPayload || bytes > k->maxPayload )
    {
        v.result = BAD_SIZE_FIELD;
        return v;
    }
    SharedRule r;
    r.id = v.id;
    r.direction = k->direction;
    r.phases = k->phases;
    r.levelOff = 0;
    r.epochOff = 20;
    r.epochZeroOk = !k->missionBound;
    // the level is checked for a mission-scoped message (it names a mission number); a lobby message (mission 0) is
    // not held to this machine's level: the selection itself moves the level, and a guest a selection behind must
    // still take it (lobby kinds carry their own revisions, src/coop_control.h CK_SELECTION)
    const uint32_t level = ReadU(p + 16, 4);
    const uint32_t missionField = ReadU(p + 20, 4);
    if ( level != 0 && level != c.level && (missionField != 0 || k->missionBound) )
    {
        v.result = STALE_EPOCH;
        return v;
    }
    const Result sr = CheckShared(p, v.size, r, c);
    if ( sr != OK )
    {
        v.result = sr;
        return v;
    }
    if ( out )
    {
        out->kind = p[24];
        out->version = p[25];
        out->level = level;
        out->mission = ReadU(p + 20, 4);
        out->payloadBytes = bytes;
        out->payload = p + kControlHeader;
        out->spec = k;
    }
    return v;
}

// Writes a control header (the base's id and the envelope, kind, version, length); the caller copies the payload
// behind it. The seat, mode and phase bytes are the sender's outgoing path's (src/yw.cpp yw_netSharedOutgoing).
inline void PutControlHeader(uint8_t *m, uint32_t msgId, uint32_t level, uint32_t mission, uint8_t kind, uint8_t version, uint16_t bytes)
{
    memset(m, 0, kControlHeader);
    for ( int i = 0; i < 4; i++ ) m[i] = (uint8_t)(msgId >> (8 * i));
    for ( int i = 0; i < 4; i++ ) m[16 + i] = (uint8_t)(level >> (8 * i));
    for ( int i = 0; i < 4; i++ ) m[20 + i] = (uint8_t)(mission >> (8 * i));
    m[24] = kind;
    m[25] = version;
    m[26] = (uint8_t)bytes;
    m[27] = (uint8_t)(bytes >> 8);
}

}

#endif
