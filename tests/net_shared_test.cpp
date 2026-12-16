// Shared station (src/net_shared.h): seats, the header bytes, the session name, who simulates what, the guest's
// messages, per-seat order. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/net_shared_test.cpp -o net_shared_test
#include "net_shared.h"
#include "net_authority.h"
#include "net_digest.h"

#include <cstdio>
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

int main()
{
    using namespace NetShared;

    // seats
    Check(SeatOfIndex(0) == 1, "the host (index 0) is seat 1");
    Check(SeatOfIndex(3) == 4, "the fourth player is seat 4");
    Check(SeatOfIndex(4) == 0 && SeatOfIndex(-1) == 0, "no seat outside the lobby's four places");
    Check(SeatValid(1) && SeatValid(4) && !SeatValid(0) && !SeatValid(5), "valid seats are 1..4");

    // header bytes: the seat in p[0] (byte 13), the mode in p[1] (byte 14); owner (byte 12) untouched
    {
        uint8_t m[32] = {0};
        m[12] = 1;
        PutSeat(m, 2);
        Check(ReadSeat(m) == 2 && m[12] == 1 && m[14] == 0 && m[15] == 0, "seat written to byte 13 only");
        PutMode(m, kModeShared);
        Check(ReadModeShared(m) && m[13] == 2 && m[12] == 1, "mode written to byte 14 only");
        uint8_t v[16] = {0};
        Check(!ReadModeShared(v) && ReadSeat(v) == 0, "a versus message carries no seat and no mode (bytes stay 0)");
    }

    // the session name's level field
    {
        Check(LevelField(101, false) == "101", "versus: the level id alone (as before)");
        Check(LevelField(12, true) == "S12", "shared: S and the level id");
        int lv = 0;
        bool sh = true;
        Check(ParseLevelField("101|ALPHA|Dec  1 2026", &lv, &sh) && lv == 101 && !sh, "versus name read");
        Check(ParseLevelField("S12|ALPHA|Dec  1 2026", &lv, &sh) && lv == 12 && sh, "shared name read");
        Check(!ParseLevelField("S|ALPHA|x", &lv, &sh) && lv == 0 && !sh, "S without a level: none");
        Check(!ParseLevelField("256|A|x", &lv, &sh) && lv == 0, "level 256: none");
        Check(!ParseLevelField("0|A|x", &lv, &sh), "level 0: none");
        Check(!ParseLevelField("12", &lv, &sh), "no field separator: none");
        Check(!ParseLevelField("1x|A|x", &lv, &sh), "not a number: none");
        Check(!ParseLevelField("s12|A|x", &lv, &sh), "lower-case s is not the mode");
        Check(!ParseLevelField("1234|A|x", &lv, &sh), "four digits: none");
    }

    // who simulates what
    Check(Simulates(ROLE_NONE, false, 3, 1), "single player: every owner");
    Check(Simulates(ROLE_NONE, true, 1, 1) && !Simulates(ROLE_NONE, true, 3, 1), "versus: only this machine's own owner");
    Check(Simulates(ROLE_HOST, true, 1, 1) && Simulates(ROLE_HOST, true, 3, 1) && Simulates(ROLE_HOST, true, 6, 1),
          "shared host: every owner");
    Check(!Simulates(ROLE_GUEST, true, 1, 1) && !Simulates(ROLE_GUEST, true, 3, 1), "shared guest: none, not even the shared station");

    // what a guest may send, per phase of the session
    Check(GuestMayOriginate(kMsgBase + 45, PHASE_MISSION) && GuestMayOriginate(kMsgBase + 18, PHASE_MISSION) &&
          GuestMayOriginate(kMsgBase + 39, PHASE_MISSION) && GuestMayOriginate(kMsgBase + 35, PHASE_MISSION) &&
          GuestMayOriginate(kMsgBase + 24, PHASE_MISSION), "mission: summary, chat, ping answer, leaving, update request");
    Check(GuestMayOriginate(kMsgBase + 15, PHASE_LOADING) && GuestMayOriginate(kMsgBase + 39, PHASE_LOADING) &&
          GuestMayOriginate(kMsgBase + 35, PHASE_LOADING), "loading: ready, ping answer, leaving");
    Check(GuestMayOriginate(kMsgBase + 37, PHASE_LOBBY) && GuestMayOriginate(kMsgBase + 21, PHASE_LOBBY) &&
          GuestMayOriginate(kMsgBase + 22, PHASE_LOBBY) && GuestMayOriginate(kMsgBase + 23, PHASE_LOBBY) &&
          GuestMayOriginate(kMsgBase + 18, PHASE_LOBBY), "lobby: data checksum, faction, welcome, ready, chat");
    Check(!GuestMayOriginate(kMsgBase + 15, PHASE_LOBBY) && !GuestMayOriginate(kMsgBase + 45, PHASE_LOBBY) &&
          !GuestMayOriginate(kMsgBase + 37, PHASE_MISSION) && !GuestMayOriginate(kMsgBase + 21, PHASE_LOADING),
          "each message only in its phase");
    {
        const uint32_t world[] = {0, 1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14, 16, 19, 20, 25, 26, 28, 30, 31, 33, 34, 36,
                                  38, 40, 41, 43, 44, 50, 51};
        bool none = true;
        for (Phase ph : {PHASE_LOBBY, PHASE_LOADING, PHASE_MISSION})
            for (uint32_t w : world)
                none = none && !GuestMayOriginate(kMsgBase + w, ph);
        Check(none, "no world or host message in any phase (new unit, weapon, state, data, death, hit, sector, build, "
                    "station death, kick, upgrade, update, start, ping request, problem, score, refusal, shared state)");
    }
    Check(!GuestMayOriginate(45, PHASE_MISSION) && !GuestMayOriginate(0, PHASE_LOBBY), "an id below the base is nothing");
    {
        Session ph;
        Check(ph.PhaseNow(false) == PHASE_LOBBY && ph.PhaseNow(true) == PHASE_LOBBY, "nothing loaded: lobby");
        ph.loaded = true;
        Check(ph.PhaseNow(false) == PHASE_LOADING && ph.PhaseNow(true) == PHASE_MISSION, "loaded: loading, then mission");
    }

    // ping answers per seat
    {
        PingWait w;
        uint32_t lat = 0;
        Check(!w.Answer(100, 200, &lat), "no ping outstanding: an answer counts nothing");
        w.sentAt = 1000;
        Check(!w.Answer(999, 1500, &lat), "an answer to another ping time: ignored");
        Check(!w.Answer(1000, 900, &lat), "an answer from the future: ignored");
        Check(w.Answer(1000, 1250, &lat) && lat == 250 && w.sentAt == 0, "the matching answer: its latency, once");
        Check(!w.Answer(1000, 1300, &lat), "a second copy of it: ignored");
    }

    // the seat records follow the registry (src/net_seats.h): bound to connections, never to names
    {
        Session s;
        s.role = ROLE_HOST;
        Check(s.table.BindHost(0x100, "ALPHA", 1000), "the host binds seat 0 to its own connection");
        const NetSeats::AdmitResult b = s.table.Admit(0x200, "ALPHA", false, 1000);   // the same callsign as the host
        Check(b.seat == 1 && b.fresh, "a guest with the host's callsign gets seat 1 (a seat is the connection's)");
        const uint32_t oldGen = s.table.slots[1].generation;
        Check(s.table.Move(1, NetSeats::LOBBY), "the guest is checked: lobby");
        s.SyncSeats();
        Check(s.SeatOfConn(0x100) == 1 && s.SeatOfConn(0x200) == 2, "connections find their wire seats (1 the host, 2 the guest)");
        Check(s.SeatOfConn(0x300) == 0 && s.SeatOfConn(0) == 0, "unknown and empty connections have no seat");
        Check(s.seats[1].name == "ALPHA" && s.seats[2].name == "ALPHA", "two players may share a name: two seats");
        Check(s.ConnOf(2) == 0x200 && s.SeatRec(2) == &s.seats[2] && s.SeatRec(3) == nullptr, "a seat's connection and record");
        Check(s.PlayersIn() == 2, "two players in");
        s.seats[1].ready = true;
        Check(!s.AllReady(), "not all ready while the guest has not said so");
        s.seats[2].ready = true;
        Check(s.AllReady(), "all ready");
        // the guest leaves: its record is gone, the host's is untouched
        s.seats[1].messageCount = 7;
        Check(s.table.BeginLeave(0x200, true) == 1, "the guest leaves (seat 1)");
        s.SyncSeats();
        Check(s.seats[2].gone && s.AllReady() && s.PlayersIn() == 1, "a guest who is leaving is not waited for");
        Check(s.table.Release(1), "its seat is freed");
        s.SyncSeats();
        Check(s.seats[1].messageCount == 7 && !s.seats[1].gone, "the host's record kept");
        // a new connection takes the freed seat: a fresh record, never the old one's state
        const NetSeats::AdmitResult c = s.table.Admit(0x400, "CHARLIE", false, 2000);
        s.SyncSeats();
        Check(c.seat == 1 && s.seats[2].conn == 0x400 && !s.seats[2].gone && !s.seats[2].ready && s.seats[2].name == "CHARLIE",
              "a seat reused after a leave starts a fresh record");
        Check(s.seats[2].generation != oldGen && s.table.slots[1].generation > oldGen, "a new generation, never the old one's");
        Session e;
        Check(!e.AllReady(), "nobody in: not ready");
        s.Reset();
        Check(!s.Active() && s.level == 0 && s.seats[1].name.empty() && s.table.SeatOf(0x100) == NetSeats::kNone, "reset clears the session");
    }

    // a guest keeps records only for the host and itself (another guest's word counts for nothing there)
    {
        Session g;
        g.role = ROLE_GUEST;
        g.table.slots[0].state = NetSeats::LOBBY; g.table.slots[0].conn = 0x100; g.table.slots[0].name = "HOST"; g.table.slots[0].generation = 1;
        g.table.slots[1].state = NetSeats::LOBBY; g.table.slots[1].name = "OTHER"; g.table.slots[1].generation = 2;
        g.table.slots[2].state = NetSeats::LOBBY; g.table.slots[2].conn = 0x300; g.table.slots[2].name = "ME"; g.table.slots[2].generation = 3;
        g.mySeat = NetSeats::WireSeat(2);
        g.SyncSeats();
        Check(g.seats[1].name == "HOST" && g.seats[3].name == "ME" && g.seats[2].name.empty() && g.seats[2].conn == 0,
              "guest: the host's and its own records only");
        g.seats[1].ready = g.seats[3].ready = true;
        Check(g.AllReady() && g.PlayersIn() == 2, "guest: ready when the host and itself are (not another guest)");
    }

    // the host's start: load barrier, then a numbered BEGIN with answers
    {
        StartMember in, ld, gone, ack;
        in.present = true; ld.present = true; ld.loaded = true; ack = ld; ack.begun = true;
        StartPlan p = StartDecide({ld, in, ld}, false, false, false);
        Check(p.step == START_WAIT && p.remove.empty(), "a started guest not loaded yet: wait (nobody enters play)");
        p = StartDecide({ld, ld, ld}, false, false, false);
        Check(p.step == START_SEND_BEGIN, "every started guest loaded: BEGIN goes out");
        // two guests miss the load deadline (the crash case): both named once, by position in the list as given
        p = StartDecide({in, in, ld}, false, true, false);
        Check(p.step == START_SEND_BEGIN && p.remove.size() == 2 && p.remove[0] == 0 && p.remove[1] == 1,
              "two of three miss the deadline: both removed, the loaded one gets BEGIN");
        {
            // the caller resolves the bindings to remove from a copy BEFORE removing anybody: removing the first never
            // shifts the second onto a loaded guest, and nothing is read past the end
            std::vector<NetSeats::Binding> set(3);
            for ( int i = 0; i < 3; i++ ) { set[i].conn = 0x10 + i; set[i].generation = 1 + i; }
            const std::vector<NetSeats::Binding> copy = set;
            std::vector<NetSeats::Binding> gone2;
            for ( size_t i : p.remove )
                gone2.push_back(copy[i]);
            for ( const NetSeats::Binding &g : gone2 )
                for ( size_t i = 0; i < set.size(); i++ )
                    if ( set[i] == g ) { set.erase(set.begin() + i); break; }
            Check(set.size() == 1 && set[0].conn == 0x12, "removing by resolved binding keeps exactly the loaded guest");
        }
        p = StartDecide({in, in}, false, true, false);
        Check(p.step == START_CANCEL && p.remove.size() == 2, "both guests miss the deadline: removed, the start cancelled");
        p = StartDecide({gone, ld}, false, false, false);
        Check(p.step == START_SEND_BEGIN, "a guest that left (or loaded and then went away) is not counted");
        p = StartDecide({gone, gone}, false, false, false);
        Check(p.step == START_CANCEL, "every started guest gone: cancelled (the host never starts alone)");
        // BEGIN out: wait for the answers, resend in between, remove the silent at the begin deadline
        p = StartDecide({ack, ld}, true, true, false);
        Check(p.step == START_WAIT && p.remove.empty(), "BEGIN out, one answer missing: wait (the load deadline no longer matters)");
        p = StartDecide({ack, ack}, true, false, false);
        Check(p.step == START_COMMIT, "every starting guest answered: the host commits");
        p = StartDecide({ack, ld}, true, false, true);
        Check(p.step == START_COMMIT && p.remove.size() == 1 && p.remove[0] == 1, "begin deadline: the silent one removed, the others start");
        p = StartDecide({ld, ld}, true, false, true);
        Check(p.step == START_CANCEL && p.remove.size() == 2, "nobody answered BEGIN by its deadline: cancelled");
        p = StartDecide({gone, ack}, true, false, false);
        Check(p.step == START_COMMIT, "a guest that answered and then went away is not waited for; the other starts");
        p = StartDecide({}, false, false, false);
        Check(p.step == START_CANCEL, "an empty start set: cancelled");
    }

    // a guest may send the co-op control message in every phase (its kind's own rule is checked on arrival)
    Check(GuestMayOriginate(kMsgBase + 53, PHASE_LOBBY) && GuestMayOriginate(kMsgBase + 53, PHASE_LOADING) &&
          GuestMayOriginate(kMsgBase + 53, PHASE_MISSION), "control message in every phase");

    // message order per seat
    {
        Seat a;
        Check(OrderCheck(&a, 100) == 0 && a.timeStamp == 100, "newer: in order");
        Check(OrderCheck(&a, 100) == 0, "same time: in order");
        Check(OrderCheck(&a, 50) == 1 && a.timeStamp == 100, "older: flagged, watermark kept");
        Seat b;
        Check(OrderCheck(&b, 60) == 0, "another seat has its own watermark (two machines, one owner)");
    }

    // the authority rule in a shared mission (src/net_authority.h)
    {
        using namespace NetAuthority;
        Rule world;   // a message that speaks for a station (owner-bound)
        Context c;
        c.started = true;
        c.shared = true;
        c.senderOwner = 1;
        c.claimedOwner = 3;
        c.senderIsHost = true;
        Check(Authorize(world, c) == OK, "shared: the host speaks for any station");
        c.senderIsHost = false;
        c.claimedOwner = 1;
        c.guestMayOriginate = false;
        Check(Authorize(world, c) == GUEST_WORLD, "shared: a guest's world message is refused, even for the shared owner");
        c.guestMayOriginate = true;
        Check(Authorize(world, c) == OK, "shared: a guest's summary for the shared owner is fine");
        c.claimedOwner = 3;
        Check(Authorize(world, c) == WRONG_OWNER, "shared: a guest's summary for another owner is refused");
        Rule hostOnly;
        hostOnly.hostOnly = true;
        c.claimedOwner = 1;
        Check(Authorize(hostOnly, c) == NOT_HOST, "shared: host-only stays host-only");
        c.shared = false;
        c.guestMayOriginate = false;
        c.claimedOwner = 1;
        Check(Authorize(world, c) == OK, "versus: unchanged (own owner)");
        c.claimedOwner = 3;
        Check(Authorize(world, c) == WRONG_OWNER, "versus: unchanged (other owner)");
        c.started = false;
        c.shared = true;
        c.claimedOwner = 1;
        c.guestMayOriginate = false;
        Check(Authorize(world, c) == GUEST_WORLD, "shared lobby / loading: a guest's world message is refused too");
        c.guestMayOriginate = true;
        Check(Authorize(world, c) == OK, "shared lobby: what a guest may send there passes");
    }

    // summaries: a guest compares every owner with the host's, the host compares a guest's on sectors only
    {
        using namespace NetDigest;
        State host, guest;
        host.units[1] = 30; host.units[3] = 50; host.units[6] = 40;
        host.energy[1] = 300000; host.energy[3] = 200000; host.energy[6] = 150000;
        host.sectors[0] = 100; host.sectors[1] = 40; host.sectors[3] = 60;
        guest = host;
        Check(CompareMask(guest, host, 0xFE).InStep(), "same view: in step");
        guest.units[3] = 60;
        Result r = CompareMask(guest, host, 0xFE);
        Check(!r.InStep() && (r.diff & DIFF_UNITS) && r.unitOwner == 3, "another owner's units differ: seen, owner named");
        Check(CompareMask(guest, host, 0).InStep(), "a guest's summary: units are not its to decide (mask 0)");
        Check(Compare(guest, host, 1).InStep(), "versus rule unchanged: only the sender's own owner counts");
        guest.sectors[3] = 50;
        Check(CompareMask(guest, host, 0).diff == DIFF_SECTORS, "sectors always compared");
    }

    // a unit removal's tree check: a removed station is its own tree (no full update); every other removal as in 1998
    {
        Check(RemovalCountOk(false, 23, 22), "a unit removed: the count drops by one: fine");
        Check(!RemovalCountOk(false, 23, 21), "a unit removed with another: a real mismatch, a full update is asked for");
        Check(!RemovalCountOk(false, 23, 23), "nothing left the tree: a real mismatch too");
        Check(RemovalCountOk(true, 1, 1), "a dead enemy station removed (mission 5): counted on its own tree, not a mismatch");
        Check(RemovalCountOk(true, 4, 4), "... also with squads still listed under it");
    }

    // after a full update handed the guest's vehicle back: asked for again only when it is still there to drive
    {
        Check(ReaskAfterUpdate(true, true, true, true), "the same vehicle stands there: asked for again");
        Check(!ReaskAfterUpdate(false, false, false, true), "gone: not asked, the player is told");
        Check(!ReaskAfterUpdate(true, false, true, true), "destroyed meanwhile: not asked");
        Check(!ReaskAfterUpdate(true, true, false, true), "not a vehicle (a gun): not asked");
        Check(!ReaskAfterUpdate(true, true, true, false), "no view to move from: not asked");
    }

    printf("net_shared_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
