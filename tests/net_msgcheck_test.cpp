// Checks on received game messages (src/net_msgcheck.h): sizes against the packet, size and count fields, owner and
// level fields. Every malformed form must be refused before a byte of it is used. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/net_msgcheck_test.cpp -o net_msgcheck_test
#include "net_msgcheck.h"

#include <cstdio>
#include <cstring>
#include <vector>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

using namespace NetMsgCheck;

enum { ID_FIXED = 1001, ID_LEVEL = 1002, ID_COUNTED = 1003 };

static std::vector<uint8_t> Msg(uint32_t id, uint8_t owner, size_t size)
{
    std::vector<uint8_t> m(size, 0);
    memcpy(m.data(), &id, 4);
    m[kOwnerOffset] = owner;
    return m;
}

template <typename T> static void Put(std::vector<uint8_t> &m, size_t off, T v) { memcpy(m.data() + off, &v, sizeof(T)); }

// ---- shared sessions: the framing check and the co-op control message --------------------------------------------
enum { ID_CONTROL = 1053, ID_ORDER = 1046, ID_WORLD = 1050 };

static std::vector<uint8_t> Control(uint8_t kind, uint8_t version, const std::vector<uint8_t> &payload, uint32_t level,
                                    uint32_t mission, uint8_t wireSeat, int phase)
{
    std::vector<uint8_t> m(kControlHeader + payload.size(), 0);
    PutControlHeader(m.data(), ID_CONTROL, level, mission, kind, version, (uint16_t)payload.size());
    if ( !payload.empty() )
        memcpy(m.data() + kControlHeader, payload.data(), payload.size());
    m[13] = wireSeat;
    if ( phase >= 0 )
        PutPhase(m.data(), (uint8_t)phase);
    return m;
}

static void SharedFraming()
{
    // the registry: one place per kind, refused when not valid
    ControlRegistry reg;
    ControlKind seat; seat.kind = 1; seat.version = 1; seat.minPayload = seat.maxPayload = 12; seat.phases = PB_ANY; seat.direction = DIR_HOST_TO_GUEST;
    ControlKind ack;  ack.kind = 4; ack.version = 1; ack.minPayload = ack.maxPayload = 8; ack.phases = PB_ANY; ack.direction = DIR_GUEST_TO_HOST;
    ControlKind live; live.kind = 20; live.version = 2; live.minPayload = 4; live.maxPayload = 64; live.phases = PB_MISSION;
    live.direction = DIR_GUEST_TO_HOST; live.missionBound = true;
    ::Check(reg.Register(seat) && reg.Register(ack) && reg.Register(live), "kinds registered");
    ::Check(!reg.Register(seat), "a kind registered twice: refused");
    ControlKind k0 = seat; k0.kind = 0;
    ::Check(!reg.Register(k0), "kind 0: refused");
    ControlKind kBig = seat; kBig.kind = 64;
    ::Check(!reg.Register(kBig), "kind 64: refused");
    ControlKind kMax = seat; kMax.kind = 30; kMax.maxPayload = (uint16_t)(kControlMaxPayload + 1);
    ::Check(!reg.Register(kMax), "a size over the cap: refused");
    ControlKind kInv = seat; kInv.kind = 31; kInv.minPayload = 10; kInv.maxPayload = 9;
    ::Check(!reg.Register(kInv), "max under min: refused");
    ControlKind kDir = seat; kDir.kind = 32; kDir.direction = 0;
    ::Check(!reg.Register(kDir), "no direction: refused");
    ControlKind kPh = seat; kPh.kind = 33; kPh.phases = 0;
    ::Check(!reg.Register(kPh), "no phase: refused");
    ControlKind kVer = seat; kVer.kind = 34; kVer.version = 0;
    ::Check(!reg.Register(kVer), "version 0: refused");
    ::Check(reg.Find(1) && reg.Find(20) && !reg.Find(2) && !reg.Find(200), "find");

    // a guest receiving from the host (lobby)
    SharedContext g;
    g.receiverIsHost = false; g.senderIsHost = true; g.senderSeat = 0; g.senderAdmitted = true; g.senderPolicy = PB_LOBBY;
    g.level = 21; g.epoch = 0;
    // the host receiving from guest seat 2 (mission)
    SharedContext h;
    h.receiverIsHost = true; h.senderIsHost = false; h.senderSeat = 2; h.senderAdmitted = true; h.senderPolicy = PB_MISSION;
    h.level = 21; h.epoch = 0x55;

    auto ctx = [](SharedContext c, const std::vector<uint8_t> &m) {
        c.statedSeat = m[13] >= 1 && m[13] <= 4 ? m[13] - 1 : -1;
        c.statedPhase = ReadPhase(m.data());
        return c;
    };
    std::vector<uint8_t> pay12(12, 0), pay8(8, 0), pay4(4, 0);
    ControlView v;
    std::vector<uint8_t> m = Control(1, 1, pay12, 21, 0, 1, 0);
    Verdict r = CheckControl(m.data(), m.size(), reg, ctx(g, m), &v);
    ::Check(r.result == OK && r.size == 40 && v.kind == 1 && v.payloadBytes == 12 && v.payload == m.data() + 28, "host -> guest seat message accepted");
    // every truncation of header and payload
    int refused = 0;
    for ( size_t n = 0; n < m.size(); n++ )
        if ( CheckControl(m.data(), n, reg, ctx(g, m), &v).result != OK )
            refused++;
    ::Check(refused == (int)m.size(), "every byte cut off a control message: refused");
    // one byte extra in the payload: the length says 13, the kind takes 12
    m = Control(1, 1, std::vector<uint8_t>(13, 0), 21, 0, 1, 0);
    r = CheckControl(m.data(), m.size(), reg, ctx(g, m), &v);
    ::Check(r.result == BAD_SIZE_FIELD && r.size == m.size(), "one byte more than the kind takes: refused, measured (skipped exactly)");
    // a length past the packet
    m = Control(1, 1, pay12, 21, 0, 1, 0);
    m[26] = 200;
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(g, m), &v).result == TRUNCATED, "a length past the packet: refused");
    m[26] = 0xff; m[27] = 0xff;
    r = CheckControl(m.data(), m.size(), reg, ctx(g, m), &v);
    ::Check(r.result == BAD_SIZE_FIELD && r.size == 0, "a length over the cap: refused, not measured (the rest of the packet goes)");
    // unknown kind, bad version
    m = Control(2, 1, pay12, 21, 0, 1, 0);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(g, m), &v).result == UNKNOWN_KIND, "an unregistered kind: refused");
    m = Control(1, 2, pay12, 21, 0, 1, 0);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(g, m), &v).result == BAD_VERSION, "another version: refused");
    // wrong direction: a guest-only kind from the host, a host-only kind from a guest, guest to guest
    m = Control(4, 1, pay8, 21, 0, 1, 0);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(g, m), &v).result == WRONG_DIRECTION, "a guest's kind from the host: refused");
    m = Control(1, 1, pay12, 21, 0x55, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == WRONG_DIRECTION, "a host's kind (a seat) from a guest: refused");
    SharedContext peer = g; peer.senderIsHost = false; peer.senderSeat = -1; peer.senderAdmitted = false;
    m = Control(4, 1, pay8, 21, 0, 3, 0);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(peer, m), &v).result == WRONG_DIRECTION, "another guest's message on a guest: refused");
    // seats: the host takes the seat from the connection; the byte must agree
    m = Control(4, 1, pay8, 21, 0x55, 3, 2);   // seat 2 on the wire is 3
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == OK, "a guest's answer from its own seat: accepted");
    m = Control(4, 1, pay8, 21, 0x55, 1, 2);   // claims seat 0 (the host's)
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == WRONG_SEAT, "a guest claiming the host's seat: refused");
    m = Control(4, 1, pay8, 21, 0x55, 2, 2);   // claims seat 1 (another guest's)
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == WRONG_SEAT, "a guest claiming another guest's seat: refused");
    m = Control(4, 1, pay8, 21, 0x55, 0, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == WRONG_SEAT, "no seat byte: refused");
    SharedContext none = h; none.senderSeat = -1; none.senderAdmitted = false;
    m = Control(4, 1, pay8, 21, 0x55, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(none, m), &v).result == WRONG_SEAT, "a connection without a seat: refused");
    SharedContext gone = h; gone.senderAdmitted = false;
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(gone, m), &v).result == WRONG_SEAT, "a seat that is leaving: refused");
    // phase: the receiver's phase for the sender and the phase it states
    std::vector<uint8_t> p4(4, 0);
    m = Control(20, 2, p4, 21, 0x55, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == OK, "a mission kind in the mission: accepted");
    m = Control(20, 2, p4, 21, 0x55, 3, 0);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == WRONG_PHASE, "it says lobby: refused");
    m = Control(20, 2, p4, 21, 0x55, 3, -1);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == WRONG_PHASE, "it states no phase: refused");
    SharedContext lob = h; lob.senderPolicy = PB_LOBBY;
    m = Control(20, 2, p4, 21, 0x55, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(lob, m), &v).result == WRONG_PHASE, "the host has that seat in the lobby: refused");
    // policy phases: a joining or ending seat is accepted only by kinds that name that phase
    {
        ControlRegistry r2;
        ControlKind ackAll = ack; ackAll.phases = PB_ALL;              // e.g. heartbeat answers, leave, seat answer
        ControlKind admitted = ack; admitted.kind = 9; admitted.phases = PB_ANY;   // lobby, loading, mission only
        ControlKind endAck = ack; endAck.kind = 10; endAck.phases = PB_ANY | PB_ENDING;
        ControlKind badPh = ack; badPh.kind = 11; badPh.phases = 0x40;
        ::Check(r2.Register(ackAll) && r2.Register(admitted) && r2.Register(endAck) && !r2.Register(badPh), "kinds with policy phases; an unknown phase bit refused");
        SharedContext joining = h; joining.senderPolicy = PB_JOINING;
        SharedContext ending = h; ending.senderPolicy = PB_ENDING;
        SharedContext gone2 = h; gone2.senderPolicy = 0; gone2.senderAdmitted = false;
        std::vector<uint8_t> j = Control(4, 1, pay8, 21, 0, 3, 0);    // a joining guest states the lobby
        ::Check(CheckControl(j.data(), j.size(), r2, ctx(joining, j), &v).result == OK, "a joining seat: a kind that names joining is accepted");
        j = Control(9, 1, pay8, 21, 0, 3, 0);
        ::Check(CheckControl(j.data(), j.size(), r2, ctx(joining, j), &v).result == WRONG_PHASE, "a joining seat: an admitted-only kind is refused");
        j = Control(10, 1, pay8, 21, 0x55, 3, 2);
        ::Check(CheckControl(j.data(), j.size(), r2, ctx(ending, j), &v).result == OK, "an ending seat: the end answer is accepted");
        j = Control(9, 1, pay8, 21, 0x55, 3, 2);
        ::Check(CheckControl(j.data(), j.size(), r2, ctx(ending, j), &v).result == WRONG_PHASE, "an ending seat: a mission kind is refused");
        j = Control(4, 1, pay8, 21, 0x55, 3, 2);
        ::Check(CheckControl(j.data(), j.size(), r2, ctx(gone2, j), &v).result == WRONG_SEAT, "a leaving or free seat: nothing");
    }
    // mission and level
    m = Control(20, 2, p4, 21, 0x56, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == STALE_EPOCH, "another mission's number: refused");
    m = Control(20, 2, p4, 21, 0, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == STALE_EPOCH, "a mission-bound kind without a number: refused");
    m = Control(20, 2, p4, 22, 0x55, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == STALE_EPOCH, "another level: refused");
    m = Control(1, 1, pay12, 22, 0, 1, 0);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(g, m), &v).result == OK, "a lobby message naming another level (a selection ahead): accepted");
    m = Control(4, 1, pay8, 0, 0, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == OK, "a session-wide kind (level and mission 0): accepted");
    m = Control(4, 1, pay8, 21, 0x99, 3, 2);
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == STALE_EPOCH, "a session-wide kind with another mission's number: refused");
    // owner byte checked on the base as everywhere
    m = Control(4, 1, pay8, 21, 0x55, 3, 2);
    m[kOwnerOffset] = 9;
    ::Check(CheckControl(m.data(), m.size(), reg, ctx(h, m), &v).result == BAD_OWNER, "owner out of range: refused");

    // the shared-only legacy messages (CheckShared with the caller's rule)
    SharedRule ord; ord.id = ID_ORDER; ord.direction = DIR_GUEST_TO_HOST; ord.phases = PB_MISSION; ord.levelOff = 16; ord.epochOff = 20; ord.epochZeroOk = true;
    std::vector<uint8_t> o(72, 0);
    uint32_t id = ID_ORDER, lv = 21, ep = 0x55;
    memcpy(o.data(), &id, 4); memcpy(o.data() + 16, &lv, 4); memcpy(o.data() + 20, &ep, 4);
    o[13] = 3; PutPhase(o.data(), 2);
    ::Check(CheckShared(o.data(), o.size(), ord, ctx(h, o)) == OK, "an order from its seat, this mission: accepted");
    o[13] = 2;
    ::Check(CheckShared(o.data(), o.size(), ord, ctx(h, o)) == WRONG_SEAT, "an order whose header claims another seat: refused");
    o[13] = 3;
    ::Check(CheckShared(o.data(), o.size(), ord, ctx(g, o)) == WRONG_DIRECTION, "an order arriving at a guest: refused");
    ::Check(CheckShared(o.data(), o.size(), ord, ctx(lob, o)) == WRONG_PHASE, "an order from a seat in the lobby: refused");
    ep = 0x56; memcpy(o.data() + 20, &ep, 4);
    ::Check(CheckShared(o.data(), o.size(), ord, ctx(h, o)) == STALE_EPOCH, "an order of another mission: refused");
    ep = 0; memcpy(o.data() + 20, &ep, 4);
    ::Check(CheckShared(o.data(), o.size(), ord, ctx(h, o)) == OK, "mission number 0 (not known yet): passed to its handler, which decides");
    lv = 22; memcpy(o.data() + 16, &lv, 4);
    ::Check(CheckShared(o.data(), o.size(), ord, ctx(h, o)) == STALE_EPOCH, "an order of another level: refused");
    ::Check(CheckShared(o.data(), 18, ord, ctx(h, o)) == STALE_EPOCH, "a level field past the message: refused");
    SharedRule wr; wr.id = ID_WORLD; wr.direction = DIR_HOST_TO_GUEST; wr.phases = PB_ANY; wr.levelOff = 20;
    std::vector<uint8_t> w(40, 0);
    id = ID_WORLD; lv = 21; memcpy(w.data(), &id, 4); memcpy(w.data() + 20, &lv, 4);
    w[13] = 1; PutPhase(w.data(), 0);
    ::Check(CheckShared(w.data(), w.size(), wr, ctx(g, w)) == OK, "a world message from the host: accepted");
    ::Check(CheckShared(w.data(), w.size(), wr, ctx(peer, w)) == WRONG_DIRECTION, "a world message from another guest: refused");
    ::Check(CheckShared(w.data(), w.size(), wr, ctx(h, w)) == WRONG_DIRECTION, "a world message from a guest to the host: refused");
    ::Check(ReadPhase(w.data()) == 0 && (PutPhase(w.data(), 2), ReadPhase(w.data()) == 2) && (w[15] = 0, ReadPhase(w.data()) == -1),
            "the phase byte: phase + 1, 0 = none");
    ::Check(std::strlen(Why(WRONG_SEAT)) > 0 && std::strlen(Why(STALE_EPOCH)) > 0 && std::strlen(Why(UNKNOWN_KIND)) > 0, "new reasons have text");
}

int main()
{
    SharedFraming();

    std::vector<Layout> t(3);
    t[0].id = ID_FIXED; t[0].size = 24; t[0].ownerFields[0] = 20;            // u8 owner field at 20
    t[1].id = ID_LEVEL; t[1].size = 24; t[1].levelFields[0] = 16;            // u32 level id at 16
    t[2].id = ID_COUNTED; t[2].kind = COUNTED; t[2].size = 24;               // header 24, then 20-byte elements
    t[2].countOff = 16; t[2].countBytes = 2; t[2].sizeOff = 18; t[2].sizeBytes = 2;
    t[2].elemSize = 20; t[2].maxCount = 1024;

    auto check = [&](const std::vector<uint8_t> &m, size_t left) { return Check(m.data(), left, t.data(), t.size()); };

    std::vector<uint8_t> m = Msg(ID_FIXED, 3, 24);
    Verdict v = check(m, m.size());
    ::Check(v.result == OK && v.size == 24 && v.id == ID_FIXED, "a well-formed fixed message");
    ::Check(check(m, 15).result == SHORT_BASE, "fewer bytes than a header");
    ::Check(Check(nullptr, 100, t.data(), t.size()).result == SHORT_BASE, "no data");
    ::Check(check(m, 23).result == TRUNCATED, "packet ends inside the message");
    m[kOwnerOffset] = 8;
    ::Check(check(m, m.size()).result == BAD_OWNER, "owner 8 refused");
    m[kOwnerOffset] = 255;
    ::Check(check(m, m.size()).result == BAD_OWNER, "owner 255 refused (it indexes an 8-entry table)");
    m[kOwnerOffset] = 7;
    m[20] = 9;
    ::Check(check(m, m.size()).result == BAD_OWNER_FIELD, "killer/sector owner field out of range");
    m[20] = 0;
    ::Check(check(m, m.size()).result == OK, "owner 7 and field 0 accepted");

    std::vector<uint8_t> u = Msg(4242, 1, 64);
    ::Check(check(u, u.size()).result == UNKNOWN_ID, "unknown message id");

    std::vector<uint8_t> l = Msg(ID_LEVEL, 0, 24);
    ::Check(check(l, l.size()).result == BAD_LEVEL, "level 0 refused");
    Put<uint32_t>(l, 16, 256);
    ::Check(check(l, l.size()).result == BAD_LEVEL, "level 256 refused (table of 256)");
    Put<uint32_t>(l, 16, 999);
    ::Check(check(l, l.size()).result == BAD_LEVEL, "level 999 refused");
    Put<uint32_t>(l, 16, 255);
    ::Check(check(l, l.size()).result == OK, "level 255 accepted");
    Put<uint32_t>(l, 16, 1);
    ::Check(check(l, l.size()).result == OK, "level 1 accepted");
    // a flag bit in the level id, read as a flag only when the message's marker byte says so
    t[1].levelFlagMask = 0x80000000u; t[1].flagByteOff = 14; t[1].flagByte = 'S';
    Put<uint32_t>(l, 16, 0x80000015u);
    ::Check(check(l, l.size()).result == BAD_LEVEL, "a level with its flag bit and no marker: refused");
    l[14] = 'S';
    ::Check(check(l, l.size()).result == OK, "a level with its flag bit and the marker: accepted");
    Put<uint32_t>(l, 16, 0x80000000u);
    ::Check(check(l, l.size()).result == BAD_LEVEL, "the flag bit alone (level 0) refused");
    Put<uint32_t>(l, 16, 0x80000100u);
    ::Check(check(l, l.size()).result == BAD_LEVEL, "the flag bit with level 256 refused");
    Put<uint32_t>(l, 16, 0x40000015u);
    ::Check(check(l, l.size()).result == BAD_LEVEL, "another high bit is not a flag");
    l[14] = 0;
    t[1].levelFlagMask = 0; t[1].flagByteOff = 0; t[1].flagByte = 0;
    Put<uint32_t>(l, 16, 1);

    // counted: 3 elements -> 24 + 60 = 84 bytes
    std::vector<uint8_t> c = Msg(ID_COUNTED, 6, 84);
    Put<uint16_t>(c, 16, 3);
    Put<uint16_t>(c, 18, 84);
    v = check(c, c.size());
    ::Check(v.result == OK && v.size == 84, "a well-formed counted message");
    std::vector<uint8_t> c2 = c;
    c2.resize(200);
    v = check(c2, c2.size());
    ::Check(v.result == OK && v.size == 84, "its own size, not the packet's, when more follows");
    ::Check(check(c, 83).result == TRUNCATED, "the packet ends before its stated size");
    ::Check(check(c, 17).result == TRUNCATED, "the packet ends inside the count field");
    Put<uint16_t>(c, 18, 85);
    ::Check(check(c, c.size()).result == BAD_SIZE_FIELD, "size field one byte too long");
    Put<uint16_t>(c, 18, 10);
    ::Check(check(c, c.size()).result == BAD_SIZE_FIELD, "size field smaller than the header");
    Put<uint16_t>(c, 16, 2000);
    Put<uint16_t>(c, 18, 84);
    ::Check(check(c, c.size()).result == BAD_COUNT, "more elements than the message holds");
    {
        // a count inside the limit whose true size does not fit the 16-bit size field: 24 + 700 * 100 = 70024,
        // which reads 4488 in 16 bits; a size field of 4488 must not pass for 700 elements
        std::vector<Layout> w = t;
        w[2].elemSize = 100;
        std::vector<uint8_t> big = Msg(ID_COUNTED, 6, 70024);
        Put<uint16_t>(big, 16, 700);
        Put<uint16_t>(big, 18, (uint16_t)(24 + 700 * 100));
        ::Check((uint16_t)(24 + 700 * 100) == 4488, "the fixture really wraps");
        ::Check(Check(big.data(), big.size(), w.data(), w.size()).result == BAD_SIZE_FIELD, "a size that wraps around is refused");
    }
    Put<uint16_t>(c, 16, 0);
    Put<uint16_t>(c, 18, 24);
    ::Check(check(c, c.size()).result == OK, "zero elements: just the header");

    // the "at least" form for messages whose size field may be larger than the elements
    t[2].exactSize = false;
    Put<uint16_t>(c, 16, 3);
    Put<uint16_t>(c, 18, 84);
    ::Check(check(c, c.size()).result == OK, "at-least form: exact size accepted");
    Put<uint16_t>(c, 16, 4);
    ::Check(check(c, c.size()).result == BAD_SIZE_FIELD, "at-least form: too small for the count");

    // every byte length below a valid message is refused, never read past
    m = Msg(ID_FIXED, 1, 24);
    int refused = 0;
    for (size_t n = 0; n < 24; n++)
        if ( check(m, n).result != OK )
            refused++;
    ::Check(refused == 24, "every short length refused");

    // a length-prefixed layout (no total-size field: header + count bytes), as the co-op control message's
    {
        Layout lp;
        lp.id = 1060; lp.kind = COUNTED; lp.size = 28; lp.sizeBytes = 0; lp.countOff = 26; lp.countBytes = 2; lp.elemSize = 1; lp.maxCount = 100;
        std::vector<uint8_t> m = Msg(1060, 0, 28 + 5);
        Put<uint16_t>(m, 26, 5);
        Verdict lv = Check(m.data(), m.size(), &lp, 1);
        ::Check(lv.result == OK && lv.size == 33, "length-prefixed: measured from its length");
        ::Check(Check(m.data(), 32, &lp, 1).result == TRUNCATED, "length-prefixed: cut short");
        Put<uint16_t>(m, 26, 101);
        ::Check(Check(m.data(), m.size(), &lp, 1).result == BAD_COUNT, "length-prefixed: over its cap");
        ::Check(Check(m.data(), 27, &lp, 1).result == TRUNCATED, "length-prefixed: its length field cut");
    }

    Counters k;
    k.Add(OK);
    k.Add(BAD_OWNER);
    k.Add(TRUNCATED);
    k.Add(TRUNCATED);
    ::Check(k.total == 3 && k.dropped[TRUNCATED] == 2 && k.dropped[OK] == 0, "drop counters");
    ::Check(std::strlen(Why(WRONG_SENDER)) > 0 && std::strcmp(Why(OK), "ok") == 0, "reasons have text");

    // faction fields (FRACTION, WELCOME): exactly one of the four playable factions
    ::Check(OneFaction(1 << 1) && OneFaction(1 << 3) && OneFaction(1 << 4) && OneFaction(1 << 6), "each playable faction is one faction");
    ::Check(!OneFaction(0) && !OneFaction(-1) && !OneFaction(1 << 2) && !OneFaction((1 << 1) | (1 << 3)) && !OneFaction(1 << 31),
            "none, several, a neutral bit or the sign bit: not one faction");

    // a faction choice as a receiving lobby applies it (S8)
    {
        const int R = 1 << 1, M = 1 << 3, T = 1 << 4, G = 1 << 6;
        int freeMask = M | T;   // the map has R, M, T; this computer holds R; the sender nothing yet
        ::Check(TakeFaction(R | M | T, R, 0, M, &freeMask) && freeMask == T, "a free faction of the map is taken");
        freeMask = M | T;
        ::Check(!TakeFaction(R | M | T, R, 0, R, &freeMask) && freeMask == (M | T), "a faction another player holds is not taken");
        ::Check(!TakeFaction(R | M | T, R, 0, G, &freeMask) && freeMask == (M | T), "a faction not on this map is not taken");
        ::Check(!TakeFaction(R | M | T, R, 0, M | T, &freeMask) && !TakeFaction(R | M | T, R, 0, 1 << 2, &freeMask) && freeMask == (M | T),
                "several factions or a neutral bit: nothing changes");
        // the sender gives up what this lobby recorded for it (the message cannot free another player's faction)
        freeMask = T;   // R: this computer, M: the sender
        ::Check(TakeFaction(R | M | T, R, M, T, &freeMask) && freeMask == M, "a change frees the sender's recorded faction only");
        freeMask = T;
        ::Check(TakeFaction(R | M | T, R | M, M, T, &freeMask) && freeMask == 0,
                "a recorded faction another player also holds stays held (it is not freed)");
        freeMask = 0;
        ::Check(TakeFaction(0, R, 0, G, &freeMask) && freeMask == 0, "no map known yet: any playable faction nobody holds");
        freeMask = T;
        ::Check(TakeFaction(R | M | T, R, M, M, &freeMask) && freeMask == T, "the sender's own faction again: no change");
    }

    printf("net_msgcheck_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
