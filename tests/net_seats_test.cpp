// The four-seat registry of a shared-station session (src/net_seats.h): seats bound to connections, the admission
// state machine, the roster and seat messages, liveness. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/net_seats_test.cpp -o net_seats_test
#include "net_seats.h"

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

using namespace NetSeats;

static void Numbers()
{
    Check(kSeats == 4 && kHostSeat == 0, "four seats, the host is seat 0");
    Check(Valid(0) && Valid(3) && !Valid(4) && !Valid(-1), "seats 0..3");
    Check(!GuestSeat(0) && GuestSeat(1) && GuestSeat(3) && !GuestSeat(4), "guests 1..3");
    Check(WireSeat(0) == 1 && WireSeat(3) == 4 && WireSeat(4) == 0 && WireSeat(-1) == 0, "on the wire seat + 1, 0 = none");
    Check(SeatOfWire(1) == 0 && SeatOfWire(4) == 3 && SeatOfWire(0) == kNone && SeatOfWire(5) == kNone, "wire byte back to a seat");
}

static void States()
{
    Check(Transition(FREE, JOINING) && !Transition(FREE, LOBBY) && !Transition(FREE, MISSION), "free: only joining");
    Check(Transition(JOINING, LOBBY) && Transition(JOINING, LEAVING), "joining: checked, or gone");
    Check(!Transition(JOINING, MISSION) && !Transition(JOINING, LOADING), "joining: never straight into a running mission (no join in progress yet)");
    Check(Transition(LOBBY, LOADING) && !Transition(LOBBY, MISSION) && Transition(LOBBY, LEAVING), "lobby: the start, or gone");
    Check(Transition(LOADING, MISSION) && Transition(LOADING, LOBBY) && Transition(LOADING, LEAVING), "loading");
    Check(Transition(MISSION, LOBBY) && Transition(MISSION, LEAVING) && !Transition(MISSION, LOADING), "mission");
    Check(Transition(LEAVING, FREE) && !Transition(LEAVING, LOBBY) && !Transition(LEAVING, MISSION), "leaving: only freed");
    Check(!Transition(LOBBY, LOBBY) && !Transition(STATE_COUNT, LOBBY) && !Transition(LOBBY, STATE_COUNT), "no self moves, no unknown states");
}

static void Admission()
{
    Table t;
    Check(t.SeatOf(0) == kNone && t.SeatOf(5) == kNone, "empty table");
    Check(!t.BindHost(0, "HOST", 0), "no host without a connection");
    Check(t.BindHost(0xA0, "HOST", 100), "the host takes seat 0");
    Check(t.SeatOf(0xA0) == 0 && t.slots[0].state == LOBBY && t.slots[0].generation == 1, "seat 0 bound to the host's connection");
    Check(t.BindHost(0xA0, "HOST2", 110) && t.slots[0].name == "HOST2" && t.slots[0].generation == 1, "binding again: same seat, new name");

    // the second, third and fourth player
    AdmitResult a = t.Admit(0xB0, "PILOT", false, 200);
    AdmitResult b = t.Admit(0xC0, "PILOT", false, 210);   // the same callsign
    AdmitResult c = t.Admit(0xD0, "DELTA", false, 220);
    Check(a.seat == 1 && b.seat == 2 && c.seat == 3 && a.fresh && b.fresh && c.fresh, "players 2..4 take seats 1..3 in admission order");
    Check(t.slots[1].state == JOINING && t.slots[2].state == JOINING, "a new seat is joining until its checks pass");
    Check(t.SeatOf(0xB0) == 1 && t.SeatOf(0xC0) == 2, "two players with the same callsign: different seats");
    Check(t.slots[1].generation != t.slots[2].generation && t.slots[1].participant != t.slots[2].participant, "each binding its own generation and participant");
    Check(t.Count() == 4 && t.Guests() == 0, "four taken, none admitted yet");
    // a fifth
    AdmitResult e = t.Admit(0xE0, "ECHO", false, 230);
    Check(e.seat == kNone && e.refusal == REFUSE_FULL, "a fifth joiner is refused: full");
    Check(t.SeatOf(0xE0) == kNone, "the fifth gets no seat");
    // the same connection again (a repeated join event)
    const uint32_t genA = t.slots[1].generation;
    AdmitResult a2 = t.Admit(0xB0, "PILOT", false, 240);
    Check(a2.seat == 1 && !a2.fresh && a2.refusal == REFUSE_NONE && t.slots[1].generation == genA, "a repeated join keeps its seat and binding");
    Check(t.Admit(0, "ZERO", false, 0).refusal == REFUSE_NO_CONNECTION, "no connection id: refused");

    // checks pass: lobby
    Check(t.Move(1, LOBBY) && t.Move(2, LOBBY) && t.Move(3, LOBBY), "checked: in the lobby");
    Check(t.Guests() == 3 && t.AdmittedMask() == 0x0f, "three guests admitted");
    Check(!t.Move(1, MISSION), "lobby -> mission refused (it goes through loading)");

    // one guest leaves: only its seat; the others stay
    const uint32_t genB = t.slots[2].generation;
    Check(t.BeginLeave(0xC0, true) == 2 && t.slots[2].state == LEAVING && t.slots[2].leftClean, "seat 2 leaves cleanly");
    Check(t.SeatOf(0xC0) == 2, "a leaving seat still knows its connection (its lease and orders are released by seat)");
    Check(t.Admit(0xE0, "ECHO", false, 300).refusal == REFUSE_FULL, "a leaving seat is not free yet");
    Check(t.Release(2) && t.slots[2].state == FREE && t.SeatOf(0xC0) == kNone, "released");
    Check(t.slots[1].state == LOBBY && t.slots[3].state == LOBBY && t.slots[0].state == LOBBY, "the other seats untouched");
    // the freed seat reused: a new binding
    AdmitResult r = t.Admit(0xE0, "ECHO", false, 310);
    Check(r.seat == 2 && r.fresh && t.slots[2].generation != genB && t.slots[2].generation > genB, "the freed seat reused with a new generation");
    Check(!t.slots[2].leftClean && !t.slots[2].ready && t.slots[2].leaseId == 0, "nothing of the old player stays");
    // the old connection cannot speak for the seat any more
    Check(t.SeatOf(0xC0) == kNone, "the old connection has no seat");
    Check(t.BeginLeave(0xC0, false) == kNone, "a late leave of the old connection changes nothing");
    Check(t.slots[2].state == JOINING, "the new player's seat unharmed");

    // the mission
    Check(t.Move(2, LOBBY), "checked");
    for ( int s = 0; s < kSeats; s++ )
        Check(t.Move(s, LOADING) && t.Move(s, MISSION), "every seat: loading, mission");
    Check(t.Admit(0xF0, "LATE", true, 400).refusal == REFUSE_IN_MISSION, "a join while the mission runs is refused with its reason");
    t.slots[1].leaseId = 9; t.slots[1].leaseUnit = 0x1234; t.slots[1].drivenGid = 0x1234;
    Check(t.Move(1, LOBBY) && t.slots[1].leaseId == 0 && t.slots[1].drivenGid == 0, "back in the lobby: no lease, nothing driven");
    // a dropped guest in the mission: only its seat
    Check(t.BeginLeave(0xD0, false) == 3 && !t.slots[3].leftClean, "a drop is not a clean leave");
    Check(t.slots[0].state == MISSION && t.slots[2].state == MISSION, "the host and the others play on");
    const uint32_t rev = t.revision;
    t.SetReady(2, true);
    Check(t.revision == rev + 1 && t.slots[2].ready, "ready changes the revision (the roster goes out again)");
    t.SetReady(2, true);
    Check(t.revision == rev + 1, "the same ready again: no change");
}

static void Liveness()
{
    Slot s;
    s.state = LOBBY;
    s.lastHeardWall = 1000;
    Check(!Silent(s, 1000 + kLobbySilenceMs, kLobbySilenceMs), "at the limit: not silent");
    Check(Silent(s, 1001 + kLobbySilenceMs, kLobbySilenceMs), "past the limit: silent");
    s.lastHeardWall = 0xfffff000u;   // the wall clock wraps
    Check(!Silent(s, 0x00000100u, kLobbySilenceMs), "wall clock wrap: still within the limit");
    s.state = LEAVING;
    Check(!Silent(s, 0x7fffffffu, kLobbySilenceMs), "a leaving seat is not judged");
    s.state = FREE;
    Check(!Silent(s, 0x7fffffffu, kLobbySilenceMs), "a free seat is not judged");
    Table t;
    t.BindHost(1, "H", 0);
    t.Admit(2, "G", false, 0);
    t.Heard(1, 5000, 77);
    Check(t.slots[1].lastHeardWall == 5000 && t.slots[1].lastHeardGame == 77, "heard: the seat's clocks");
    t.Heard(9, 6000, 1);   // no such seat: nothing
    Check(kHeartbeatMs < kLobbySilenceMs && kLobbySilenceMs > 15000, "heartbeats come well within the silence limit, which is above the transport's");
}

static void Roster()
{
    Table t;
    t.BindHost(0xA0, "HOST", 0);
    t.Admit(0xB0, "Bravo", false, 0);
    t.Admit(0xC0, "Bravo", false, 0);
    t.Move(1, LOBBY);
    t.SetReady(1, true);
    uint8_t b[kRosterMax];
    const size_t n = EncodeRoster(t, b, sizeof(b));
    Check(n == kRosterHead + 3 * kRosterEntryHead + 4 + 5 + 5, "roster length: three entries");
    std::vector<RosterEntry> es;
    const char *why = "";
    Check(DecodeRoster(b, n, &es, &why) && es.size() == 3, "roster read back");
    Check(es[0].seat == 0 && (es[0].flags & RF_HOST) && es[0].name == "HOST", "the host's entry");
    Check(es[1].seat == 1 && es[1].state == LOBBY && (es[1].flags & RF_READY) && es[1].name == "Bravo", "a ready guest");
    Check(es[2].seat == 2 && es[2].state == JOINING && !(es[2].flags & RF_READY) && es[2].name == "Bravo", "a joining guest of the same name");
    Check(EncodeRoster(t, b, 10) == 0, "too small a buffer: nothing");
    Table empty;
    Check(EncodeRoster(empty, b, sizeof(b)) == 0, "an empty table: nothing");

    // every damaged roster is refused whole
    auto bad = [&](std::vector<uint8_t> v, const char *what) {
        std::vector<RosterEntry> o;
        const char *w = "";
        Check(!DecodeRoster(v.data(), v.size(), &o, &w) && o.empty(), what);
    };
    std::vector<uint8_t> good(b, b + n);
    for ( size_t cut = 0; cut < n; cut++ )
    {
        std::vector<RosterEntry> o;
        if ( DecodeRoster(good.data(), cut, &o, nullptr) )
            Check(false, "a roster cut short is refused");
    }
    std::vector<uint8_t> v = good; v.push_back(0); bad(v, "one byte extra: refused");
    v = good; v[0] = 0; bad(v, "count 0: refused");
    v = good; v[0] = 5; bad(v, "count 5: refused");
    // bytes 1..3: the table's revision (24 bits); a later roster has a newer one, an older one is recognised
    {
        uint32_t rev = 0;
        std::vector<RosterEntry> o;
        Check(DecodeRoster(good.data(), good.size(), &o, nullptr, &rev) && rev == (t.revision & 0xFFFFFFu) && rev != 0,
              "the roster carries the table's revision");
        const uint32_t before = rev;
        t.SetName(2, "Charlie");
        uint8_t b2[kRosterMax];
        const size_t n2 = EncodeRoster(t, b2, sizeof(b2));
        uint32_t rev2 = 0;
        Check(DecodeRoster(b2, n2, &o, nullptr, &rev2) && RosterNewer(rev2, before) && !RosterNewer(before, rev2),
              "a change: a newer revision; the earlier roster is older (a late one cannot undo the newer binding)");
        Check(RosterNewer(1, 0xFFFFFFu) && !RosterNewer(5, 5), "revisions wrap at 24 bits; the same one is not newer");
    }
    v = good; v[kRosterHead + 0] = 4; bad(v, "seat 4: refused");
    v = good; v[kRosterHead + kRosterEntryHead + 4 + 0] = 0; bad(v, "a duplicate seat: refused");
    v = good; v[kRosterHead + 1] = FREE; bad(v, "state free in a roster: refused");
    v = good; v[kRosterHead + 1] = LEAVING; bad(v, "state leaving in a roster: refused");
    v = good; v[kRosterHead + 2] = 0x80; bad(v, "an unknown flag: refused");
    v = good; v[kRosterHead + 2] = 0; bad(v, "the host entry without the host flag: refused");
    v = good; v[kRosterHead + kRosterEntryHead + 4 + 2] |= RF_HOST; bad(v, "a guest claiming the host flag: refused");
    v = good; v[kRosterHead + 3] = 0; bad(v, "an empty name: refused");
    v = good; v[kRosterHead + 3] = 32; bad(v, "a name over 31 bytes: refused");
    v = good; v[kRosterHead + kRosterEntryHead] = 1; bad(v, "a control byte in a name: refused");
    v = good; memset(&v[kRosterHead + 4], 0, 4); bad(v, "generation 0: refused");
    v = good; memcpy(&v[kRosterHead + kRosterEntryHead + 4 + 8], &v[kRosterHead + 8], 4); bad(v, "a duplicate participant: refused");
    Check(!DecodeRoster(nullptr, 0, &es, &why), "no bytes: refused");
}

static void SeatMessage()
{
    SeatMsg m;
    m.seat = 2;
    m.state = LOBBY;
    m.generation = 7;
    m.participant = 9;
    uint8_t b[kSeatMsgBytes];
    EncodeSeat(m, b);
    SeatMsg r;
    Check(DecodeSeat(b, sizeof(b), &r) && r.seat == 2 && r.state == LOBBY && r.generation == 7 && r.participant == 9, "seat message read back");
    Check(!DecodeSeat(b, sizeof(b) - 1, &r) && !DecodeSeat(nullptr, sizeof(b), &r), "short or missing: refused");
    uint8_t c[kSeatMsgBytes];
    memcpy(c, b, sizeof(c)); c[0] = 0;
    Check(!DecodeSeat(c, sizeof(c), &r), "seat 0 (the host's) is never given to a guest");
    memcpy(c, b, sizeof(c)); c[0] = 4;
    Check(!DecodeSeat(c, sizeof(c), &r), "seat 4: refused");
    memcpy(c, b, sizeof(c)); c[1] = LEAVING;
    Check(!DecodeSeat(c, sizeof(c), &r), "state leaving: refused");
    memcpy(c, b, sizeof(c)); c[2] = 1;
    Check(!DecodeSeat(c, sizeof(c), &r), "a reserved byte: refused");
    memcpy(c, b, sizeof(c)); memset(c + 4, 0, 4);
    Check(!DecodeSeat(c, sizeof(c), &r), "generation 0: refused");
}

static void Bindings()
{
    Table t;
    t.BindHost(0xA0, "H", 0);
    t.Admit(0xB0, "G", false, 0);
    const Binding b = t.BindingOf(1);
    Check(b.Valid() && b.conn == 0xB0 && b.generation == t.slots[1].generation, "a seat's binding: its connection and generation");
    Check(t.SeatOfBinding(b) == 1, "the binding finds its seat");
    t.BeginLeave(0xB0, true);
    Check(!t.BindingOf(1).Valid() && t.SeatOfBinding(b) == kNone, "a leaving seat holds no binding: work queued for it goes nowhere");
    t.Release(1);
    t.Admit(0xB0, "G", false, 0);   // even the same connection id again (the transport never reuses one; still)
    const Binding b2 = t.BindingOf(1);
    Check(b2 != b && b2.generation > b.generation && t.SeatOfBinding(b) == kNone && t.SeatOfBinding(b2) == 1,
          "a new admission is a new binding: the old one's queued work cannot reach it");
    Binding none;
    Check(!none.Valid() && t.SeatOfBinding(none) == kNone, "an empty binding finds nothing");
    // the start set: bindings, so a seat reused during loading is not counted for the old player
    std::vector<Binding> start = {b2};
    t.BeginLeave(0xB0, false);
    t.Release(1);
    t.Admit(0xC0, "N", false, 0);
    Check(t.SeatOfBinding(start[0]) == kNone, "a start set member that left is not taken for the seat's new player");
}

static void Ending()
{
    Check(Transition(MISSION, ENDING) && Transition(LOADING, ENDING) && Transition(ENDING, LOBBY) && Transition(ENDING, LEAVING),
          "mission / loading -> ending -> lobby, or leaving");
    Check(!Transition(LOBBY, ENDING) && !Transition(JOINING, ENDING) && !Transition(ENDING, MISSION), "no ending from the lobby; no way back into the mission");
    Slot s;
    s.state = ENDING;
    Check(s.Admitted() && s.Bound(), "an ending seat is still bound (its acknowledgement and leaving are taken)");
    Table t;
    t.BindHost(1, "H", 0);
    t.Admit(2, "G", false, 0);
    t.Move(1, LOBBY); t.Move(1, LOADING); t.Move(1, MISSION); t.Move(1, ENDING);
    uint8_t b[kRosterMax];
    std::vector<RosterEntry> es;
    const size_t n = EncodeRoster(t, b, sizeof(b));
    Check(DecodeRoster(b, n, &es, nullptr) && es.size() == 2 && es[1].state == ENDING, "a roster may show an ending seat");
}

// Joining a running mission (src/join_run.h): a late seat is bound to its connection with a new generation and is
// provisional (counted nowhere) until it entered play; a player who comes back gets its old debriefing number and, when
// A guest of the lobby that resumes the host's saved game: provisional from the start, then in play like a late joiner
static void Resume()
{
    Table t;
    t.BindHost(0xA0, "HOST", 0);
    AdmitResult a = t.Admit(0xB0, "ONE", false, 0);
    AdmitResult b = t.Admit(0xC0, "TWO", false, 0);
    Check(!t.MoveResume(a.seat), "resume: a seat still being checked does not resume");
    t.Move(a.seat, LOBBY);
    t.Move(b.seat, LOBBY);
    Check(!t.MoveResume(0), "resume: never the host's own seat");
    Check(t.MoveResume(a.seat) && t.slots[a.seat].state == LOADING && t.slots[a.seat].late && t.slots[a.seat].provisional,
          "resume: from the lobby, building the mission (late, provisional)");
    Check(!t.slots[a.seat].Counted() && t.Guests() == 1 && t.AdmittedMask() == (uint8_t)(1 | (1 << b.seat)),
          "resume: in no barrier and no world message while it builds and takes the state");
    Check(!t.MoveResume(a.seat), "resume: once");
    Check(!t.MoveLate(a.seat), "resume: it never takes the joiner's check step");
    Check(t.JoinedLate(a.seat) && t.slots[a.seat].state == MISSION && t.slots[a.seat].Counted() && t.Guests() == 2,
          "resume: in play, counted from now on");
    Check(t.Move(a.seat, LOBBY) && !t.slots[a.seat].provisional, "resume: back in the lobby an ordinary seat");
    t.BeginLeave(0xC0, false);
    Check(!t.MoveResume(b.seat), "resume: a seat that is leaving does not resume");
}

// free, its old seat, but always a new binding
static void LateJoin()
{
    Table t;
    t.BindHost(0xA0, "HOST", 0);
    AdmitResult a = t.Admit(0xB0, "ONE", false, 0);
    t.Move(a.seat, LOBBY);
    t.Move(a.seat, LOADING);
    t.Move(a.seat, MISSION);
    Check(t.Guests() == 1 && t.AdmittedMask() == 0x3, "one guest in the mission");
    // a friend joins while it runs
    AdmitResult late = t.AdmitLate(0xC0, "TWO", 100);
    Check(late.fresh && late.seat == 2 && t.slots[2].late && t.slots[2].provisional && t.slots[2].state == JOINING,
          "late: a seat, joining, provisional");
    Check(t.Guests() == 1 && t.AdmittedMask() == 0x3 && !t.slots[2].Counted(), "late: counted in no barrier while joining");
    Check(!t.Move(2, LOADING), "late: the ordinary moves never take it into the mission");
    Check(t.MoveLate(2) && t.slots[2].state == LOADING && t.slots[2].provisional, "late: checked, it builds the mission (provisional)");
    Check(t.slots[2].Admitted() && !t.slots[2].Counted() && t.Guests() == 1 && t.AdmittedMask() == 0x3,
          "late: loading, still in no barrier (start, END, restart, tally, world)");
    Check(!t.MoveLate(2), "late: the late move only once");
    Check(t.JoinedLate(2) && t.slots[2].state == MISSION && !t.slots[2].provisional && t.slots[2].Counted() && t.Guests() == 2 &&
          t.AdmittedMask() == 0x7, "late: in play, counted from now on");
    Check(!t.JoinedLate(2), "late: joined once");
    // an ordinary seat never takes the late moves
    Check(!t.MoveLate(1) && !t.JoinedLate(1), "an ordinary seat: no late move");
    // full: the fourth guest seat taken, a fifth player refused
    AdmitResult c = t.AdmitLate(0xD0, "THREE", 200);
    Check(c.fresh && c.seat == 3, "late: the last seat");
    Check(t.Seated() == 4, "four seated (a provisional one included)");
    Check(t.AdmitLate(0xE0, "FIVE", 300).refusal == REFUSE_FULL, "late: a fifth player refused (full)");
    Check(t.AdmitLate(0, "ZERO", 300).refusal == REFUSE_NO_CONNECTION, "late: no connection id refused");
    // a player drops and comes back: a fresh binding (new generation), its old number for the debriefing, its old seat
    const uint32_t gen = t.slots[2].generation, part = t.slots[2].participant;
    t.BeginLeave(0xC0, false);
    t.Release(2);
    AdmitResult back = t.AdmitLate(0xC1, "TWO", 400, 2, part);
    Check(back.fresh && back.seat == 2 && t.slots[2].generation != gen && t.slots[2].generation > gen, "rejoin: a new binding");
    Check(t.slots[2].participant == part, "rejoin: the same participant (one debriefing row)");
    Check(t.slots[2].provisional && t.slots[2].leaseId == 0 && t.slots[2].leaseUnit == 0 && t.slots[2].drivenGid == 0,
          "rejoin: provisional, nothing it held comes back");
    Binding old;
    old.conn = 0xC0;
    old.generation = gen;
    Check(t.SeatOfBinding(old) == kNone, "rejoin: work queued for the old binding never reaches the new one");
    // a number still in use is never given twice; a seat that is taken is not preferred
    t.BeginLeave(0xD0, false);
    t.Release(3);
    AdmitResult dup = t.AdmitLate(0xD1, "THREE", 500, 2, part);
    Check(dup.seat == 3 && t.slots[3].participant != part, "rejoin: a taken seat and a number in use are not given");
    // a late joiner back in the lobby (the mission ended) is an ordinary seat there
    Check(t.Move(3, LEAVING) && t.Release(3), "leave");
    AdmitResult l = t.AdmitLate(0xD2, "FOUR", 600);
    t.MoveLate(l.seat);
    Check(t.Move(l.seat, LOBBY) && !t.slots[l.seat].provisional && t.slots[l.seat].Counted(), "late: back in the lobby, counted there");
}

int main()
{
    LateJoin();
    Resume();
    Bindings();
    Ending();
    Numbers();
    States();
    Admission();
    Liveness();
    Roster();
    SeatMessage();
    printf("net_seats_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
