// Shared station, playing together (src/shared_play.h): the lease and state bodies, the mission check, the host's lease
// decision, the move and rate budgets, the end-of-mission wait; and the guest message list (src/net_shared.h). No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/shared_play_test.cpp -o shared_play_test
#include "shared_play.h"
#include "net_shared.h"
#include "net_authority.h"

#include <cstdio>
#include <string>
#include <cmath>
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

using namespace SharedPlay;

static State GoodState()
{
    State s;
    s.unit = 0x01000123;
    s.lease = 7;
    s.seq = 3;
    s.ms = 300;
    s.pos[0] = 12000.5f; s.pos[1] = -350.25f; s.pos[2] = -8000.0f;
    s.vel[0] = 40.0f; s.vel[2] = -10.0f;
    // a rotation about y by 30 degrees
    const float c = 0.8660254f, n = 0.5f;
    float r[9] = {c, 0, -n, 0, 1, 0, n, 0, c};
    for ( int i = 0; i < 9; i++ )
        s.rot[i] = r[i];
    s.flags = STF_LAND;
    return s;
}

static bool RoundTrip(const State &s, State *out, StateError *err)
{
    uint8_t b[kStateBody];
    Envelope e;
    e.level = 10;
    e.mission = 0xABCD1234;
    EncodeState(e, s, b);
    Envelope back;
    *err = DecodeState(b, &back, out);
    return back.level == 10 && back.mission == 0xABCD1234;
}

int main()
{
    // ---- a report's pause revision (the host takes only its current one) ----
    {
        State s = GoodState(), back;
        s.pauseRev = 0x01020304;
        StateError err;
        Check(RoundTrip(s, &back, &err) && err == ST_OK && back.pauseRev == 0x01020304, "the pause revision rides on the report");
        uint8_t b[kStateBody];
        Envelope e;
        e.level = 10;
        e.mission = 1;
        s.shots = 0;
        EncodeState(e, s, b);
        Check(b[kStateShotsEnd] == 4 && b[kStateBody - 1] == 1 && DecodeState(b, &e, &back) == ST_OK,
              "after the last shot slot, not inside the zero check of unused slots");
    }
    // ---- envelope and mission ----
    {
        Envelope e;
        e.level = 12;
        e.mission = 99;
        uint8_t b[8];
        PutEnvelope(b, e);
        Check(b[0] == 12 && b[4] == 99, "envelope little-endian");
        Envelope g = GetEnvelope(b);
        Check(SameMission(g, 12, 99), "same level and mission number: this mission");
        Check(!SameMission(g, 13, 99), "another level: dropped");
        Check(!SameMission(g, 12, 98), "another mission number (an earlier mission of the same level): dropped");
        Check(!SameMission(g, 12, 0), "no mission number known yet: nothing matches");
        Envelope z;
        Check(!SameMission(z, 0, 0), "a zero envelope matches nothing");
    }

    // ---- lease messages ----
    {
        Envelope e;
        e.level = 10;
        e.mission = 5;
        uint8_t b[kLeaseBody];
        Lease l, o;
        Envelope eo;
        l.kind = LK_ASK;
        l.unit = 0x01000050;
        EncodeLease(e, l, b);
        Check(!DecodeLease(b, &eo, &o), "an ask without a request number: malformed");
        l.request = 77;
        EncodeLease(e, l, b);
        Check(DecodeLease(b, &eo, &o) && o.kind == LK_ASK && o.unit == 0x01000050 && eo.mission == 5 && o.request == 77, "ask round trip (request number)");
        l.lease = 3;
        EncodeLease(e, l, b);
        Check(!DecodeLease(b, &eo, &o), "an ask that names a lease number: malformed");
        l = Lease();
        l.kind = LK_GRANT;
        l.unit = 9;
        l.lease = 4;
        l.request = 77;
        EncodeLease(e, l, b);
        Check(DecodeLease(b, &eo, &o) && o.lease == 4 && o.request == 77, "grant round trip (the ask's request number)");
        l.lease = 0;
        EncodeLease(e, l, b);
        Check(!DecodeLease(b, &eo, &o), "a grant without a lease number: malformed");
        l = Lease();
        l.kind = LK_REFUSE;
        l.unit = 9;
        l.request = 78;
        EncodeLease(e, l, b);
        Check(!DecodeLease(b, &eo, &o), "a refusal without a reason: malformed");
        l.why = LW_STATION;
        EncodeLease(e, l, b);
        Check(DecodeLease(b, &eo, &o) && o.why == LW_STATION, "refusal (the station) round trip");
        b[9] = LW_COUNT;
        Check(!DecodeLease(b, &eo, &o), "an unknown reason: malformed");
        l = Lease();
        l.kind = LK_END;
        l.unit = 9;
        l.lease = 4;
        l.why = LW_DIED;
        l.request = 5;
        EncodeLease(e, l, b);
        Check(!DecodeLease(b, &eo, &o), "an end carrying a request number: malformed (only asks and their answers carry one)");
        l.request = 0;
        EncodeLease(e, l, b);
        Check(DecodeLease(b, &eo, &o) && o.why == LW_DIED, "end (destroyed) round trip");
        b[10] = 1;
        Check(!DecodeLease(b, &eo, &o), "a reserved byte not 0: malformed");
        l = Lease();
        l.kind = LK_END_ACK;
        EncodeLease(e, l, b);
        Check(DecodeLease(b, &eo, &o), "end confirmation round trip");
        l.unit = 1;
        EncodeLease(e, l, b);
        Check(!DecodeLease(b, &eo, &o), "an end confirmation naming a unit: malformed");
        l = Lease();
        l.kind = LK_MISSION;
        EncodeLease(e, l, b);
        Check(DecodeLease(b, &eo, &o), "mission number round trip");
        Envelope e0;
        e0.level = 10;
        EncodeLease(e0, l, b);
        Check(!DecodeLease(b, &eo, &o), "a mission number of 0: malformed");
        b[8] = 99;
        Check(!DecodeLease(b, &eo, &o), "an unknown kind: malformed");
        Check(KindFromGuest(LK_ASK) && KindFromGuest(LK_LEAVE) && KindFromGuest(LK_END_ACK), "a guest's kinds");
        Check(!KindFromGuest(LK_GRANT) && !KindFromGuest(LK_END) && !KindFromGuest(LK_MISSION) && !KindFromGuest(LK_REFUSE),
              "the host's kinds are not a guest's (a guest cannot grant itself a lease)");
    }

    // ---- the leased vehicle's state ----
    {
        State s = GoodState(), o;
        StateError err;
        Check(RoundTrip(s, &o, &err) && err == ST_OK, "state round trip");
        Check(o.pos[0] == s.pos[0] && o.pos[1] == s.pos[1] && o.pos[2] == s.pos[2] && o.rot[2] == s.rot[2], "state numbers exact");
        s.shots = 2;
        s.shot[0].weapon = 31;
        s.shot[0].targetKind = 2;
        s.shot[0].target = 0x03000010;
        s.shot[0].dir[2] = 1.0f;
        s.shot[1].weapon = 31;
        s.shot[1].targetKind = 1;
        s.shot[1].targetPos[0] = 5000.0f;
        s.shot[1].flags = 2;
        Check(RoundTrip(s, &o, &err) && err == ST_OK && o.shots == 2 && o.shot[0].target == 0x03000010 &&
              o.shot[1].targetPos[0] == 5000.0f && o.shot[1].flags == 2, "two shots round trip");
        State t = s;
        t.shot[1].targetKind = 2;   // a unit target without a unit
        Check(RoundTrip(t, &o, &err) && err == ST_FIELD, "a unit shot without a unit: refused");
        t = s;
        t.shot[0].targetKind = 1;   // a sector shot naming a unit
        Check(RoundTrip(t, &o, &err) && err == ST_FIELD, "a sector shot naming a unit: refused");
        t = s;
        t.shot[1].targetKind = 4;   // straight along a direction (a player's aimed shot)
        t.shot[1].targetPos[0] = 0.0f;
        t.shot[1].targetPos[2] = 1.0f;
        Check(RoundTrip(t, &o, &err) && err == ST_OK && o.shot[1].targetKind == 4, "a direction shot round trip");
        t.shot[1].targetKind = 3;
        Check(RoundTrip(t, &o, &err) && err == ST_FIELD, "a formation target is no shot's: refused");
        t.shot[1].targetKind = 5;
        Check(RoundTrip(t, &o, &err) && err == ST_FIELD, "an unknown target kind: refused");
        t = s;
        t.shot[0].flags = 8;
        Check(RoundTrip(t, &o, &err) && err == ST_FIELD, "unknown shot flags: refused");
        t = s;
        t.shot[0].start[0] = 1e6f;
        Check(RoundTrip(t, &o, &err) && err == ST_NUMBER, "a shot starting far from its launcher: refused");

        t = GoodState();
        t.shots = kMaxShots + 1;
        {
            uint8_t b[kStateBody];
            Envelope e;
            EncodeState(e, t, b);   // writes kMaxShots slots at most
            b[85] = kMaxShots + 1;
            Envelope eo;
            Check(DecodeState(b, &eo, &o) == ST_FIELD, "more shots than slots: refused");
        }
        {
            uint8_t b[kStateBody];
            Envelope e, eo;
            State g = GoodState();
            EncodeState(e, g, b);
            b[104 + 5] = 1;   // bytes in a shot slot past the count
            Check(DecodeState(b, &eo, &o) == ST_FIELD, "hidden bytes past the shot count: refused");
            g.mount = 0x1234;
            EncodeState(e, g, b);
            Check(DecodeState(b, &eo, &o) == ST_OK && o.mount == 0x1234, "a gun report's mount number round trip");
        }
        t = GoodState();
        t.flags = 8;
        Check(RoundTrip(t, &o, &err) && err == ST_FIELD, "unknown state flags: refused");
        t = GoodState();
        t.lease = 0;
        Check(RoundTrip(t, &o, &err) && err == ST_FIELD, "no lease number: refused");
        t = GoodState();
        t.pos[0] = NAN;
        Check(RoundTrip(t, &o, &err) && err == ST_NUMBER, "a position that is not a number: refused");
        t = GoodState();
        t.pos[2] = 2e7f;
        Check(RoundTrip(t, &o, &err) && err == ST_NUMBER, "a position beyond 1e7: refused");
        t = GoodState();
        t.vel[1] = INFINITY;
        Check(RoundTrip(t, &o, &err) && err == ST_NUMBER, "an endless speed: refused");
        t = GoodState();
        t.rot[0] = 2.0f;
        Check(RoundTrip(t, &o, &err) && err == ST_NUMBER, "a rotation entry beyond 1: refused");
        t = GoodState();
        t.rot[0] = 0.5f;   // first row no longer unit length
        Check(RoundTrip(t, &o, &err) && err == ST_ROTATION, "a scaled rotation: refused");
        t = GoodState();
        for ( int i = 0; i < 3; i++ )
            t.rot[3 + i] = t.rot[i];   // two equal rows: not at right angles
        Check(RoundTrip(t, &o, &err) && err == ST_ROTATION, "a skewed rotation: refused");
        t = GoodState();
        t.flags |= STF_MGUN;
        t.mgun = 0.5f;
        t.mgunDir[2] = 1.0f;
        Check(RoundTrip(t, &o, &err) && err == ST_OK && o.mgun == 0.5f, "machine gun round trip");
        t.mgunDir[2] = 0.2f;
        Check(RoundTrip(t, &o, &err) && err == ST_NUMBER, "machine gun direction not unit length: refused");
        t.mgunDir[2] = 1.0f;
        t.mgun = -1.0f;
        Check(RoundTrip(t, &o, &err) && err == ST_NUMBER, "negative machine gun amount: refused");
        t.mgun = 50.0f;
        Check(RoundTrip(t, &o, &err) && err == ST_NUMBER, "machine gun amount beyond 10: refused");
    }

    // ---- the host's lease decision ----
    {
        LeaseFacts f;
        f.mission = f.exists = f.ours = f.vehicle = f.alive = true;
        Check(LeaseDecide(f) == LW_OK, "a live tank of the shared station: granted");
        LeaseFacts g = f;
        g.mission = false;
        Check(LeaseDecide(g) == LW_NO_MISSION, "no mission: refused");
        g = f;
        g.ours = false;
        Check(LeaseDecide(g) == LW_NOT_OURS, "another faction's unit: refused");
        g = f;
        g.exists = false;
        Check(LeaseDecide(g) == LW_NOT_OURS, "an unknown id: refused");
        g = f;
        g.station = true;
        Check(LeaseDecide(g) == LW_STATION, "the station itself: refused");
        g = f;
        g.vehicle = false;
        Check(LeaseDecide(g) == LW_NOT_VEHICLE, "a missile or a loose gun: refused");
        g.gun = true;
        Check(LeaseDecide(g) == LW_OK, "one of the shared station's mounted guns: drivable");
        g.otherSeat = true;
        Check(LeaseDecide(g) == LW_TAKEN, "a station gun another seat drives: refused");
        g.otherSeat = false;
        g.hostDrives = true;
        Check(LeaseDecide(g) == LW_TAKEN, "a station gun the host player sits in: refused");
        g = f;
        g.alive = false;
        Check(LeaseDecide(g) == LW_STATE, "a dead unit: refused");
        g = f;
        g.busy = true;
        Check(LeaseDecide(g) == LW_STATE, "a unit being made or beaming: refused");
        g = f;
        g.hostDrives = true;
        Check(LeaseDecide(g) == LW_TAKEN, "the host player sits in it: refused");
        g = f;
        g.otherSeat = true;
        Check(LeaseDecide(g) == LW_TAKEN, "another seat drives it: refused");
        g = f;
        g.station = true;
        g.ours = false;
        Check(LeaseDecide(g) == LW_NOT_OURS, "an enemy station: not ours before 'the station'");
    }

    // ---- move budget ----
    {
        const double v = MaxSpeed(300.0, 50.0);   // top 6 -> 6*6*2+300 = 372 -> at least kMinSpeed
        Check(v == kMinSpeed, "a slow vehicle still gets the minimum speed");
        const double fast = MaxSpeed(5000.0, 10.0);   // top 500 -> 6300
        Check(fast > 6000.0 && fast < 6500.0, "a fast flyer's bound follows its drive");
        Check(MaxSpeed(100.0, 0.0) == kMinSpeed, "no air constant: the minimum");
        Budget b;
        b.Start(1000, v / 1000.0, MoveCap(v), MoveCap(v));
        Check(b.Take(1500.0, 1000), "the first state may be a sector off (grant slack)");
        Check(!b.Take(20000.0, 1100), "a jump across the map: refused");
        Check(b.Take(50.0, 1200), "a normal step: taken");
        // after the bucket is spent, it refills at top speed per host time only
        Budget c;
        c.Start(0, 1.0, 2000.0, 0.0);   // 1 unit per ms
        Check(!c.Take(150.0, 100), "150 after 100 ms at 1/ms: too far");
        Check(c.Take(90.0, 100), "90 after 100 ms: fine");
        Check(c.Take(100.0, 200), "100 more after another 100 ms: fine");
        Check(!c.Take(50.0, 150), "a clock that goes back adds nothing");
        Check(c.Take(10.0, 160), "and counts again from there");
        Check(!c.Take(-1.0, 300), "a negative amount: refused");
        Check(!c.Take(NAN, 300), "not a number: refused");
        Budget d;
        Check(!d.Take(1.0, 0), "a budget never started gives nothing");
        // the cap: a long pause never saves more than the cap
        Budget e;
        e.Start(0, 1.0, 500.0, 0.0);
        Check(!e.Take(600.0, 100000), "a long pause saves at most the cap");
        Check(e.Take(500.0, 100000), "the cap itself is there");
    }

    // ---- rate bucket ----
    {
        Bucket b;
        Check(!b.Take(0), "a bucket never started gives nothing");
        b.Start(0, 3, 100);
        Check(b.Take(0) && b.Take(0) && b.Take(0), "three at once");
        Check(!b.Take(50), "the fourth within 100 ms: refused");
        Check(b.Take(100), "one more after 100 ms");
        Check(!b.Take(150), "not two");
        Check(b.Take(1000) && b.Take(1000) && b.Take(1000) && !b.Take(1000), "refills up to the burst only");
        Check(!b.Take(500), "a clock that goes back gives nothing");
    }

    // ---- the host's own checks of a report ----
    {
        int sx = -1, sy = -1;
        Check(SectorOf(1300.0, -2500.0, 10, 10, &sx, &sy) && sx == 1 && sy == 2, "a position's sector");
        Check(!SectorOf(-1.0, -100.0, 10, 10, &sx, &sy), "left of the map: no sector");
        Check(!SectorOf(100.0, 50.0, 10, 10, &sx, &sy), "above the map's top edge: no sector");
        Check(!SectorOf(12000.0, -100.0, 10, 10, &sx, &sy), "right of a 10-wide map: no sector");
        Check(!SectorOf(NAN, -100.0, 10, 10, &sx, &sy), "not a number: no sector");
        Check(CapSpeed(50.0, 600.0) == 50.0, "a speed below the top: kept");
        Check(CapSpeed(5000.0, 600.0) == 100.0, "a speed above the top: capped (600/s = 100 engine units)");
        Check(CapSpeed(NAN, 600.0) == 0.0 && CapSpeed(-3.0, 600.0) == 0.0, "no speed from nonsense");
        Check(AimOk(AIM_FORWARD, 0.0, 0.0, 1.0), "an aircraft along its nose");
        Check(!AimOk(AIM_FORWARD, 0.5, 0.0, 1.0), "an aircraft firing sideways: refused");
        Check(AimOk(AIM_PITCH, 0.0, -0.6, 1.0), "a car's gun tilted up");
        Check(!AimOk(AIM_PITCH, 0.6, 0.0, 1.0), "a car firing sideways: refused");
        Check(AimOk(AIM_TURRET, 1.2, -0.5, 1.0), "a tank's turret turned and raised");
        Check(!AimOk(AIM_TURRET, 3.0, 0.0, 1.0), "past the turret's side range: refused");
        Check(!AimOk(AIM_TURRET, 0.0, 1.0, 1.0), "far below the gun's lowest angle: refused");
        Check(!AimOk(AIM_TURRET, 0.0, 0.0, -1.0), "backwards: refused");
        Check(!AimOk(AIM_TURRET, 0.0, 0.0, 0.0), "no direction: refused");
        Check(!AimOk(AIM_TURRET, NAN, 0.0, 1.0), "not a number: refused");
        Check(SeqAccept(0, 1) && SeqAccept(10, 11) && SeqAccept(10, 10 + kSeqAhead), "the next numbers are taken");
        Check(!SeqAccept(10, 10), "a report counts once");
        Check(!SeqAccept(10, 9), "an older report than the highest accepted is not used (it fires nothing)");
        Check(!SeqAccept(10, 11 + kSeqAhead), "a number far ahead of the highest accepted: not taken");
        Check(!SeqAccept(0xFFFFFFF0u, 3), "a wrapped number is not taken (no replay through the wrap)");
        Check(!SeqAccept(5, 0), "number 0 never counts");
        // a spent number never comes back, however many newer ones followed
        {
            uint32_t hi = 0;
            for ( uint32_t q = 1; q <= 1000; q++ )
                if ( SeqAccept(hi, q) )
                    hi = q;
            Check(hi == 1000 && !SeqAccept(hi, 5) && !SeqAccept(hi, 1000 - 64), "old numbers stay spent");
        }
        HeldOrders held;
        const uint8_t rec[4] = {1, 2, 3, 4};
        int offered = 0;
        for ( int k = 0; k < 20; k++ )
            offered += held.Offer(rec, 4) ? 1 : 0;
        Check(offered == HeldOrders::kHeldMax, "the waiting queue takes 16 orders");
        Check(!held.Offer(rec, 4), "a full queue refuses the order (before it counts as sent)");
        Check(held.Drain().size() == HeldOrders::kHeldMax && held.items.empty(), "the waiting orders go out once, in order");
        Check(held.Offer(rec, 4), "after that the queue takes orders again");
        OutcomeLatch latch;
        int lvl = -1;
        Check(latch.Peek(&lvl) == OUTCOME_NONE, "no result before an end");
        latch.Set(12, OUTCOME_WON);
        Check(latch.Peek(&lvl) == OUTCOME_WON && lvl == 12, "the host's win is kept, with its level");
        latch.Set(12, OUTCOME_HOST_LEFT);
        Check(latch.Peek(nullptr) == OUTCOME_WON, "the connection closing after the end does not change the result");
        Check(latch.Take(&lvl) == OUTCOME_WON && latch.Peek(nullptr) == OUTCOME_NONE, "a reader takes it once (cleared)");
        latch.Set(5, OUTCOME_LOST);
        latch.Clear();
        Check(latch.Peek(nullptr) == OUTCOME_NONE, "cleared (the next mission's start)");
        latch.Set(5, 9);
        Check(latch.Peek(nullptr) == OUTCOME_NONE, "an unknown result is not kept");
        latch.Set(7, OUTCOME_HOST_LEFT);
        Check(latch.Peek(&lvl) == OUTCOME_HOST_LEFT && lvl == 7, "the host leaving is a result too");
        latch.Clear();
        latch.Set(25, OUTCOME_HOST_ENDED);
        Check(latch.Peek(&lvl) == OUTCOME_HOST_ENDED && lvl == 25, "the host ending the mission from its menu is kept");
        latch.Set(25, OUTCOME_HOST_LEFT);
        Check(latch.Peek(nullptr) == OUTCOME_HOST_ENDED, "the session closing after it does not turn it into 'host left'");
        // the host's end message: Exit Mission (aborted) is not a lost connection; a window closed mid-mission is
        Check(EndResultFor(true, false, false) == END_RESULT_WON, "completed: won");
        Check(EndResultFor(false, true, true) == END_RESULT_LOST, "the station destroyed: lost (also when the level ends aborted)");
        Check(EndResultFor(false, false, true) == END_RESULT_ENDED, "Exit Mission on the host: ended by the host");
        Check(EndResultFor(false, false, false) == END_RESULT_QUIT, "the host's game closed mid-mission: the host left");
        Check(OutcomeOfEnd(END_RESULT_WON) == OUTCOME_WON && OutcomeOfEnd(END_RESULT_LOST) == OUTCOME_LOST, "won, lost kept");
        Check(OutcomeOfEnd(END_RESULT_ENDED) == OUTCOME_HOST_ENDED, "ended by the host: kept as such");
        Check(OutcomeOfEnd(END_RESULT_QUIT) == OUTCOME_HOST_LEFT && OutcomeOfEnd(0) == OUTCOME_HOST_LEFT &&
              OutcomeOfEnd(77) == OUTCOME_HOST_LEFT, "the host left, or a value this game does not know: the host left");
        // the host's menu: restart and return to the lobby are results of their own (the session goes on)
        Check(OutcomeOfEnd(END_RESULT_RESTART) == OUTCOME_RESTART && OutcomeOfEnd(END_RESULT_RETURN) == OUTCOME_RETURN,
              "restart and return kept as such");
        latch.Clear();
        latch.Set(25, OUTCOME_RESTART);
        latch.Set(25, OUTCOME_HOST_LEFT);
        Check(latch.Peek(&lvl) == OUTCOME_RESTART && lvl == 25, "a restart is kept; the connection closing after it changes nothing");
        latch.Clear();
        latch.Set(25, OUTCOME_RETURN);
        Check(latch.Peek(nullptr) == OUTCOME_RETURN, "a return to the lobby is kept");
        latch.Clear();
        latch.Set(25, 7);
        Check(latch.Peek(nullptr) == OUTCOME_NONE, "a value past the return is not kept");
        {
            // a car turned 30 degrees between firing and the host's next pose: its own-frame aim is still ahead
            const double c = 0.8660254, n = 0.5;
            const double ax[3] = {c, 0, -n}, ay[3] = {0, 1, 0}, az[3] = {n, 0, c};
            const double w[3] = {n, -0.2, c};   // fired along its nose, tilted a little
            float l[3];
            ToLocal(ax, ay, az, w, l);
            Check(std::fabs(l[0]) < 1e-5 && AimOk(AIM_PITCH, l[0], l[1], l[2]), "a shot in the vehicle's frame: no sideways part");
        }
        Check(LeaseDecide(LeaseFacts()) == LW_NO_MISSION && std::string(WhyName(LW_BEAM)) == "beaming", "beaming is a known end");
    }

    // ---- end-of-mission wait ----
    {
        EndWait w;
        const EndWait::Key g2(0x20, 2), g3(0x30, 3);
        w.Start({g2});
        Check(!w.Done(), "waits for the guest");
        w.Ack(g3);
        Check(!w.Done(), "an answer from another binding does not count");
        w.Ack(g2);
        Check(w.Done(), "the guest confirmed");
        w.Start({g2, g3});
        w.Gone(g3);
        w.Ack(g2);
        Check(w.Done(), "a guest that left is not waited for");
        w.Start({});
        Check(w.Done(), "no guest: nothing to wait for");

        // how long the end wait holds for a guest that has not answered: its link's round trips, bounded both ways
        Check(EndQuietFor(20) == kEndQuietMs && EndQuietFor(100) == kEndQuietMs, "a quick link: 1 s, as before");
        Check(EndQuietFor(0) == kEndQuietUnknownMs, "no round trip measured: 2.5 s");
        Check(EndQuietFor(1000) == 3700, "a 1 s round trip: 3.7 s (three round trips and a margin)");
        Check(EndQuietFor(1800) == kEndWaitMs && EndQuietFor(1700) == 5800 && EndQuietFor(0xFFFFFFFFu) == kEndWaitMs, "never past the whole wait (no overflow)");
        uint32_t last = 0;
        bool rising = true;
        for ( uint32_t r = 0; r <= 10000; r += 50 )
        {
            const uint32_t q = EndQuietFor(r);
            rising = rising && q >= kEndQuietMs && q <= kEndWaitMs && (r == 0 || q >= last);
            last = r == 0 ? 0 : q;
        }
        Check(rising, "between 1 s and the whole wait, never shorter for a slower link");
        Check(kEndWaitMs == 6000, "the end wait: at most 6 s in all");
    }

    // ---- the guest's messages (src/net_shared.h) ----
    {
        using NetShared::GuestMayOriginate;
        using NetShared::PHASE_MISSION;
        using NetShared::PHASE_LOADING;
        using NetShared::PHASE_LOBBY;
        Check(GuestMayOriginate(1046, PHASE_MISSION) && GuestMayOriginate(1048, PHASE_MISSION) &&
              GuestMayOriginate(1049, PHASE_MISSION), "orders, lease messages and the leased state in the mission");
        Check(!GuestMayOriginate(1047, PHASE_MISSION), "an order result is the host's");
        Check(!GuestMayOriginate(1046, PHASE_LOADING) && !GuestMayOriginate(1049, PHASE_LOADING) &&
              !GuestMayOriginate(1046, PHASE_LOBBY) && !GuestMayOriginate(1048, PHASE_LOBBY), "not before the mission runs");
        Check(!GuestMayOriginate(1001, PHASE_MISSION) && !GuestMayOriginate(1010, PHASE_MISSION) &&
              !GuestMayOriginate(1006, PHASE_MISSION), "new units, hits and unit data are still the host's");
        // the authority rule for a guest's lease message in a shared mission
        NetAuthority::Rule r;
        NetAuthority::Context c;
        c.shared = true;
        c.started = true;
        c.senderOwner = 1;
        c.claimedOwner = 1;
        c.guestMayOriginate = GuestMayOriginate(1048, PHASE_MISSION);
        Check(NetAuthority::Authorize(r, c) == NetAuthority::OK, "a guest's lease message passes the authority check");
        r.hostOnly = true;
        c.guestMayOriginate = GuestMayOriginate(1047, PHASE_MISSION);
        Check(NetAuthority::Authorize(r, c) == NetAuthority::NOT_HOST, "a result from a guest: refused (host only)");
    }

    // ---- retries: orders at most once, lease asks answered once ----
    {
        OrderRecord L;
        const uint8_t *r = nullptr;
        uint8_t res[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
        Check(L.Check(7, 0x55, 1, &r) == OrderRecord::NEW, "order 1: new (in flight)");
        Check(L.Check(7, 0x55, 1, &r) == OrderRecord::PENDING, "the same order again while in flight: dropped, not queued twice");
        Check(L.Done(7, 0x55, 1, res, true), "its answer is kept");
        Check(L.Check(7, 0x55, 1, &r) == OrderRecord::DONE && r && memcmp(r, res, 12) == 0, "after its answer: the same answer, not executed");
        Check(!L.Done(7, 0x55, 1, res, true), "a second answer for it: not in flight");
        // retired even after its answer left the kept answers: 70 newer answered orders
        for ( uint32_t q = 2; q <= 71; q++ )
        {
            Check(L.Check(7, 0x55, q, &r) == OrderRecord::NEW, "a newer order: new");
            L.Done(7, 0x55, q, res, true);
        }
        Check(L.kept.size() == OrderRecord::kKeep, "the kept answers are bounded");
        Check(L.Check(7, 0x55, 1, &r) == OrderRecord::RETIRED, "order 1 again after 70 newer: retired (no second squad)");
        // in-flight records are never pushed out by answers
        Check(L.Check(7, 0x55, 100, &r) == OrderRecord::NEW, "order 100 in flight");
        for ( uint32_t q = 101; q < 101 + 100; q++ )
        {
            L.Check(7, 0x55, q, &r);
            L.Done(7, 0x55, q, res, true);
        }
        Check(L.InFlight(100) && L.Check(7, 0x55, 100, &r) == OrderRecord::PENDING, "an order in flight stays in flight through 100 newer answers");
        Check(L.Done(7, 0x55, 100, res, true), "its answer still finds it");
        // a refusal for "too many" is not kept: its retry stays retired, unanswered
        Check(L.Check(7, 0x55, 300, &r) == OrderRecord::NEW && L.Done(7, 0x55, 300, res, false), "a rate-refused order answered");
        Check(L.Check(7, 0x55, 300, &r) == OrderRecord::RETIRED, "its retry: retired (not kept, not executed)");
        // older than the window
        Check(L.Check(7, 0x55, 300 + OrderRecord::kWindow + 5, &r) == OrderRecord::NEW, "far ahead: new");
        Check(L.Check(7, 0x55, 302, &r) == OrderRecord::RETIRED, "older than the window: retired");
        // another mission, the seat's next binding, another seat: independent
        Check(L.Check(7, 0x56, 1, &r) == OrderRecord::NEW, "the same number in another mission: a new order");
        Check(L.Check(8, 0x56, 1, &r) == OrderRecord::NEW, "the same number from the seat's next binding: a new order");
        OrderRecord other;
        Check(other.Check(7, 0x55, 1, &r) == OrderRecord::NEW, "equal numbers of another seat: independent");
        Check(!L.Done(9, 0x56, 1, res, true), "an answer for a binding the record does not hold: not kept, not sent");
        // wrap: numbers run past 0xFFFFFFFF (0 is never used)
        OrderRecord W;
        Check(W.Check(1, 1, 0xFFFFFFFEu, &r) == OrderRecord::NEW && W.Check(1, 1, 0xFFFFFFFFu, &r) == OrderRecord::NEW, "near the top: new");
        Check(W.Check(1, 1, 1, &r) == OrderRecord::NEW && W.Check(1, 1, 2, &r) == OrderRecord::NEW, "after the wrap: new (newer)");
        Check(W.Check(1, 1, 0xFFFFFFFFu, &r) == OrderRecord::PENDING, "the number before the wrap is still known");
        W.Done(1, 1, 0xFFFFFFFEu, res, false);
        Check(W.Check(1, 1, 0xFFFFFFFEu, &r) == OrderRecord::RETIRED, "an answered number before the wrap: retired");
        Check(W.Check(1, 1, 0, &r) == OrderRecord::INVALID, "0 is never a valid number");
        L.Clear();
        Check(L.kept.empty() && L.inFlight.empty() && L.high == 0, "cleared when the seat is freed");

        // lease requests: a watermark per binding and mission, and the recent answers
        LeaseReplay R;
        Lease got, a, b2;
        a.kind = LK_GRANT; a.unit = 9; a.lease = 4; a.request = 3;
        b2.kind = LK_GRANT; b2.unit = 10; b2.lease = 5; b2.request = 4;
        Check(R.Check(5, 1, 3, &got) == LeaseReplay::NEW, "request 3: new");
        R.Note(3, a);
        Check(R.Check(5, 1, 3, &got) == LeaseReplay::REPLAY && got.lease == 4, "request 3 again: the earlier grant, no new lease");
        Check(R.Check(5, 1, 4, &got) == LeaseReplay::NEW, "request 4: new (it may replace the lease, as asked)");
        R.Note(4, b2);
        Check(R.Check(5, 1, 3, &got) == LeaseReplay::REPLAY && got.lease == 4, "request 3 late after 4: its own old answer, never a new decision");
        LeaseReplay R2;
        Check(R2.Check(5, 1, 7, &got) == LeaseReplay::NEW, "request 7 first (the older 6 still on its way)");
        Check(R2.Check(5, 1, 6, &got) == LeaseReplay::DROP, "request 6 arriving after 7 with no kept answer: dropped (never changes who drives)");
        Check(R2.Check(6, 1, 6, &got) == LeaseReplay::NEW, "the seat's next binding: its own numbers");
        Check(R2.Check(6, 2, 1, &got) == LeaseReplay::NEW, "a new mission: its own numbers");
        Check(R2.Check(6, 2, 0, &got) == LeaseReplay::DROP, "request 0 never counts");
        LeaseReplay R3;
        Check(R3.Check(1, 1, 0xFFFFFFFFu, &got) == LeaseReplay::NEW && R3.Check(1, 1, 1, &got) == LeaseReplay::NEW, "request numbers wrap");

        // the end wait by binding
        EndWait E;
        E.Start({{0xB0, 2}, {0xC0, 3}});
        E.Ack({0xB0, 1});
        Check(E.Waiting({0xB0, 2}), "an answer from an old binding of the same connection does not count");
        E.Ack({0xB0, 2});
        E.Ack({0xB0, 2});
        Check(!E.Waiting({0xB0, 2}) && !E.Done(), "a repeated answer is harmless; the other is still waited for");
        E.Gone({0xC0, 3});
        Check(E.Done(), "the other left: settled");

        // the guest: a duplicate grant of the lease it holds stays; a grant it moved on from is handed back
        Check(GuestReplyUse(LK_GRANT, 3, 4, 9, false, true, 3, 4, 9) == REPLY_DUPLICATE, "a grant arriving twice: ignored, the lease stays");
        Check(GuestReplyUse(LK_GRANT, 3, 4, 9, true, false, 3, 0, 9) == REPLY_TAKE, "the grant for the ask in flight: taken");
        Check(GuestReplyUse(LK_GRANT, 2, 3, 9, true, false, 3, 0, 9) == REPLY_UNWANTED, "a grant for an older ask: handed back");
        Check(GuestReplyUse(LK_REFUSE, 2, 0, 9, true, false, 3, 0, 9) == REPLY_STALE, "a refusal of an older ask: ignored");
        Check(GuestReplyUse(LK_REFUSE, 3, 0, 9, true, false, 3, 0, 9) == REPLY_TAKE, "the refusal of the ask in flight: taken");
        Check(GuestReplyUse(LK_GRANT, 3, 5, 9, false, true, 3, 4, 9) == REPLY_UNWANTED, "a grant of another lease number while driving: handed back");
    }

    // ---- four-seat control: several leases at once ----
    {
        LeaseTable t;
        Check(t.Count() == 0 && t.HolderOf(0x100) == 0, "an empty table holds nothing");
        Check(t.Grant(2, 0x100, 1, 7, false), "seat 2 drives unit 0x100");
        Check(t.Grant(3, 0x200, 2, 9, false), "seat 3 drives unit 0x200 at the same time (two leases)");
        Check(t.Count() == 2 && t.HolderOf(0x100) == 2 && t.HolderOf(0x200) == 3, "two leases, each looked up by its unit");
        Check(t.Grant(4, 0x300, 3, 4, true), "seat 4 drives a station gun (three leases)");
        Check(t.Count() == 3 && t.Of(4).gun && t.Of(4).unit == 0x300 && t.Of(3).generation == 9, "three leases, each by seat");
        Check(t.Occupied(4, 0x100, 0) == LW_TAKEN, "a unit seat 2 drives is taken for seat 4");
        Check(!t.Grant(4, 0x100, 4, 4, false) && t.Of(4).unit == 0x300 && t.HolderOf(0x100) == 2,
              "the same unit twice: refused, both leases unchanged");
        Check(t.Occupied(2, 0x100, 0) == LW_OK, "a seat's own unit is no obstacle (asking again replaces it)");
        Check(t.Occupied(2, 0x400, 0x400) == LW_TAKEN, "the unit the host player sits in: taken");
        Check(t.Occupied(2, 0x400, 0x500) == LW_OK, "a free unit: free");
        Check(t.Grant(2, 0x400, 5, 7, false) && t.HolderOf(0x100) == 0 && t.HolderOf(0x400) == 2 && t.Count() == 3,
              "asking for another unit replaces the seat's own lease only");
        Check(t.End(3) && t.Count() == 2 && t.HolderOf(0x200) == 0 && t.HolderOf(0x400) == 2 && t.HolderOf(0x300) == 4,
              "one holder drops: only its lease ends, the others keep theirs");
        Check(!t.End(3), "ending a lease twice changes nothing");
        Check(t.Grant(3, 0x200, 6, 10, false) && t.Of(3).generation == 10, "a new player in the freed seat: a new lease, new generation");
        Check(!t.Grant(0, 0x600, 7, 1, false) && !t.Grant(5, 0x600, 7, 1, false) && !t.Grant(2, 0, 7, 1, false) &&
              !t.Grant(2, 0x600, 0, 1, false), "seat out of range, unit 0 or lease 0: refused");
        // rebind: the guest's full update keeps the host's lease as it is (the guest binds again by unit id)
        const LeaseRow before = t.Of(2);
        Check(t.HolderOf(before.unit) == 2 && t.Of(2).lease == before.lease, "a repair on a guest leaves the host's row alone");
        Check(t.Grant(2, before.unit, before.lease, before.generation, false) && t.Count() == 3 && t.Of(3).unit == 0x200,
              "the same lease again on the same unit (a rebind) disturbs no other seat");
        // four guests racing for one unit: the first in arrival order wins, every later one is refused
        LeaseTable r;
        int won = 0;
        for ( int st = 1; st <= kLeaseSeats; st++ )
            if ( r.Occupied(st, 0x900, 0) == LW_OK && r.Grant(st, 0x900, 10 + st, 1, false) )
                won++;
        Check(won == 1 && r.HolderOf(0x900) == 1, "four requests for one unit: exactly one lease");
        r.Clear();
        Check(r.Count() == 0, "cleared at the mission's end");
    }

    // ---- orders per seat: each binding its own sequence space, answers and in-flight orders ----
    {
        OrderRecord a, b;   // two guest seats
        const uint8_t ra[OrderRecord::kResultBytes] = {1, 2, 3}, rb[OrderRecord::kResultBytes] = {9, 9, 9};
        Check(a.Check(11, 7, 5, nullptr) == OrderRecord::NEW && b.Check(22, 7, 5, nullptr) == OrderRecord::NEW,
              "the same number from two seats: two new orders");
        Check(a.Done(11, 7, 5, ra, true) && b.Done(22, 7, 5, rb, true), "each answered under its own binding");
        const uint8_t *got = nullptr;
        Check(a.Check(11, 7, 5, &got) == OrderRecord::DONE && got && got[0] == 1, "seat A's retry gets seat A's answer");
        Check(b.Check(22, 7, 5, &got) == OrderRecord::DONE && got && got[0] == 9, "seat B's retry gets seat B's answer");
        Check(!a.Done(22, 7, 6, rb, true), "an answer under another binding never lands in a seat's record");
        for ( uint32_t q = 6; q < 6 + OrderRecord::kInFlightMax; q++ )
            a.Check(11, 7, q, nullptr);
        Check(a.Check(11, 7, 9000, nullptr) == OrderRecord::PENDING && b.Check(22, 7, 6, nullptr) == OrderRecord::NEW,
              "one seat with every slot in flight does not block another seat");
        Check(a.Check(33, 7, 5, nullptr) == OrderRecord::NEW, "a new player in seat A starts a new record");
    }

    // ---- who drives what (CK_TAKEN) ----
    {
        Occupancy o;
        o.revision = 7;
        Check(o.Add(1, OK_VEHICLE, 0x10) && o.Add(2, OK_GUN, 0x20) && o.Add(4, OK_VEHICLE, 0x40), "three drivers");
        Check(!o.Add(3, OK_VEHICLE, 0x10), "one unit, two drivers: refused");
        Check(!o.Add(2, OK_VEHICLE, 0x50), "one seat, two units: refused");
        Check(!o.Add(5, OK_VEHICLE, 0x50) && !o.Add(3, OK_COUNT, 0x50) && !o.Add(3, OK_VEHICLE, 0), "bad seat, kind or unit");
        uint8_t b[kTakenMax];
        const uint16_t n = EncodeTaken(o, b);
        Check(n == kTakenHead + 3 * kTakenEntry, "the message's length follows the count");
        Occupancy back;
        Check(DecodeTaken(b, n, &back) && back.SameAs(o) && back.revision == 7 && back.SeatOf(0x20) == 2 && back.SeatOf(0x99) == 0,
              "round trip");
        Check(!DecodeTaken(b, n - 1, &back) && !DecodeTaken(b, n + 8, &back), "a length that does not fit the count");
        uint8_t c[kTakenMax];
        memcpy(c, b, sizeof(c));
        c[5] = 1;
        Check(!DecodeTaken(c, n, &back), "a reserved byte");
        memcpy(c, b, sizeof(c));
        c[kTakenHead + kTakenEntry + 2] = 1;
        Check(!DecodeTaken(c, n, &back), "an entry's reserved byte");
        memcpy(c, b, sizeof(c));
        c[kTakenHead + kTakenEntry] = 1;   // seat 2 -> 1 (listed twice)
        Check(!DecodeTaken(c, n, &back), "a seat listed twice");
        memcpy(c, b, sizeof(c));
        PutU32(c + kTakenHead + kTakenEntry + 4, 0x10);
        Check(!DecodeTaken(c, n, &back), "a unit listed twice");
        memcpy(c, b, sizeof(c));
        c[4] = 5;
        Check(!DecodeTaken(c, kTakenMax, &back), "a count over four");
        memcpy(c, b, sizeof(c));
        PutU32(c, 0);
        Check(!DecodeTaken(c, n, &back), "revision 0");
        Occupancy none;
        none.revision = 1;
        Check(EncodeTaken(none, b) == kTakenHead && DecodeTaken(b, kTakenHead, &back) && back.count == 0, "nobody drives");
        Check(SerialNewer(8, 7) && !SerialNewer(7, 8) && SerialNewer(1, 0xFFFFFFFFu), "revisions: newer, also across the wrap");
    }

    // ---- the station's guns ----
    {
        const double rott[3] = {0, 1, 0}, basis[3] = {0, 0, 1};   // mounted upright, facing +z (y grows downwards)
        const double up = 0.8, down = 0.3, side = 1.0;
        const double ahead[3] = {0, 0, 1};
        Check(GunAimOk(ahead, rott, basis, up, down, side), "straight ahead");
        const double raised[3] = {0, -std::sin(0.7), std::cos(0.7)};
        Check(GunAimOk(raised, rott, basis, up, down, side), "raised within its range");
        const double tooHigh[3] = {0, -std::sin(1.2), std::cos(1.2)};
        Check(!GunAimOk(tooHigh, rott, basis, up, down, side), "raised past its range: refused");
        const double tooLow[3] = {0, std::sin(0.6), std::cos(0.6)};
        Check(!GunAimOk(tooLow, rott, basis, up, down, side), "lowered past its range: refused");
        const double sideOk[3] = {std::sin(0.9), 0, std::cos(0.9)};
        Check(GunAimOk(sideOk, rott, basis, up, down, side), "turned within its range");
        const double behind[3] = {0, 0, -1};
        Check(!GunAimOk(behind, rott, basis, up, down, side), "turned to its back: refused");
        const double notUnit[3] = {0, 0, 2};
        Check(!GunAimOk(notUnit, rott, basis, up, down, side), "not a direction: refused");
        const double nan[3] = {0, std::nan(""), 1};
        Check(!GunAimOk(nan, rott, basis, up, down, side), "not a number: refused");
        Check(GunTurnOk(ahead, sideOk, 1.0, 400) && !GunTurnOk(ahead, sideOk, 1.0, 100), "turn rate: 0.9 rad in 400 ms yes, in 100 ms no");
        Check(GunTurnOk(ahead, ahead, 1.0, 0), "no turn at all is always possible");
    }

    // ---- switches, rebinds, gun mounts, squad ids after a regroup, next squad past taken leaders ----
    {
        // (6) a switch: the old lease and controls stay until the host answers; a refusal keeps them
        PendingSwitch p;
        Check(p.OnReply(LK_GRANT, 5, 0x20) == PendingSwitch::NOT_IT, "no switch pending: a grant is not its answer");
        p.Start(0x20, 6);
        Check(p.OnReply(LK_REFUSE, 6, 0x20) == PendingSwitch::STAY, "the switch refused: the guest keeps its vehicle");
        Check(p.OnReply(LK_GRANT, 6, 0x20) == PendingSwitch::MOVE, "the switch granted: it moves over");
        Check(p.OnReply(LK_GRANT, 5, 0x20) == PendingSwitch::NOT_IT && p.OnReply(LK_GRANT, 6, 0x21) == PendingSwitch::NOT_IT,
              "an answer to another request or unit is not the switch's");
        // the host: the loser of a race keeps its own lease (it is replaced only after the new one passes)
        LeaseTable t;
        t.Grant(2, 0x100, 1, 7, false);
        t.Grant(3, 0x200, 2, 8, false);
        t.Grant(2, 0x300, 3, 7, false);                       // seat 2 switched to the free 0x300 first
        Check(t.Occupied(3, 0x300, 0) == LW_TAKEN, "seat 3's switch to the same vehicle: refused");
        Check(t.Of(3).unit == 0x200 && t.Of(3).lease == 2, "the refused seat keeps its current lease");
        // (7) during a rebind the guest holds the same lease: its END ends it, a second GRANT copy is ignored
        Check(HoldsLease(G_REBIND) && HoldsLease(G_HELD) && !HoldsLease(G_ASKED) && !HoldsLease(G_NONE), "who holds a lease");
        Check(EndIsMine(LK_END, 9, G_REBIND, 9), "END of the lease being bound again: it ends");
        Check(!EndIsMine(LK_END, 8, G_REBIND, 9) && !EndIsMine(LK_END, 9, G_ASKED, 9), "END of another lease or while asking: not it");
        Check(GuestReplyUse(LK_GRANT, 4, 9, 0x40, false, HoldsLease(G_REBIND), 4, 9, 0x40) == REPLY_DUPLICATE,
              "a GRANT copy during the rebind: the lease stays (not handed back)");
        // (8) a driven gun on a turned mount: the aim keeps its place relative to the mount and passes the host's check
        const float ob[3] = {0, 0, 1}, oa[3] = {0, 1, 0};
        const double turn = -0.6;  // the station turned 0.6 rad about its up axis, away from the aim
        const float nb[3] = {(float)std::sin(turn), 0, (float)std::cos(turn)}, na[3] = {0, 1, 0};
        const double side = 0.9;   // aimed 0.9 rad to the side, at the edge of a 1.0 rad arc
        float rows[9] = {(float)std::cos(side), 0, (float)-std::sin(side), 0, 1, 0, (float)std::sin(side), 0, (float)std::cos(side)};
        const double nose0[3] = {rows[6], rows[7], rows[8]}, ob0[3] = {0, 0, 1}, oa0[3] = {0, 1, 0};
        Check(GunAimOk(nose0, oa0, ob0, 0.8, 0.3, 1.0), "the aim before the turn: in range");
        RemountAim(rows, ob, oa, nb, na);
        const double nose1[3] = {rows[6], rows[7], rows[8]}, nb1[3] = {nb[0], nb[1], nb[2]}, na1[3] = {0, 1, 0};
        Check(GunAimOk(nose1, na1, nb1, 0.8, 0.3, 1.0), "re-mounted aim: in range of the turned mount");
        const double rel0 = nose0[0] * ob0[0] + nose0[2] * ob0[2], rel1 = nose1[0] * nb1[0] + nose1[2] * nb1[2];
        Check(std::fabs(rel0 - rel1) < 1e-5, "the aim's angle to its mount is kept");
        Check(!GunAimOk(nose0, na1, nb1, 0.8, 0.3, 1.0), "the stale aim would be out of the turned mount's range");
        Mount m;
        m.unit = 0x55;
        m.lease = 7;
        m.seq = 3;
        for ( int i = 0; i < 3; i++ ) { m.basis[i] = nb[i]; m.axis[i] = na[i]; }
        uint8_t mb[kMountBytes];
        EncodeMount(m, mb);
        Mount back;
        Check(DecodeMount(mb, kMountBytes, &back) && back.unit == 0x55 && back.lease == 7 && back.seq == 3 &&
              std::fabs(back.basis[0] - nb[0]) < 1e-6 && back.aim[8] == 1.0f, "mount round trip (lease, number, seed aim)");
        Check(!DecodeMount(mb, kMountBytes - 1, &back), "mount: wrong length");
        uint8_t mc[kMountBytes];
        memcpy(mc, mb, kMountBytes);
        for ( int i = 0; i < 3; i++ )
            PutF32(mc + 24 + 4 * i, nb[i]);   // the axis along the basis
        Check(!DecodeMount(mc, kMountBytes, &back), "mount: axis not at right angles to the basis refused");
        memcpy(mc, mb, kMountBytes);
        PutF32(mc + 36, 2.0f);
        Check(!DecodeMount(mc, kMountBytes, &back), "mount: a seed aim that is not a rotation refused");
        memcpy(mc, mb, kMountBytes);
        PutU32(mc + 8, 0);
        Check(!DecodeMount(mc, kMountBytes, &back), "mount: number 0 refused");
        memcpy(mc, mb, kMountBytes);
        PutU32(mc, 0);
        Check(!DecodeMount(mc, kMountBytes, &back), "mount: unit 0 refused");
        // (5) squad ids after a regroup: every moved member takes the host's id on a shared mirror, the driver's too
        Check(MemberSquadAfterReorder(true, 0x0100000B, 0x0100000A) == 0x0100000B, "a moved member: the host's squad id");
        Check(MemberSquadAfterReorder(false, 0x0100000B, 0x0100000A) == 0x0100000A, "versus: the 1998 behaviour");
        Check(DriverSquadAfterReorder(true, true, 0x0100000B, 0x0100000A) == 0x0100000B, "the driver moved: its squad follows");
        Check(DriverSquadAfterReorder(true, false, 0x0100000B, 0x0100000A) == 0x0100000A, "the driver not moved: kept");
        // (9) next squad's fallback never stops on a taken leader
        const std::vector<int> leaders = {10, 11, 12, 13};
        auto taken = [](int c) { return c == 11 || c == 12; };
        Check(FirstFree(leaders, 1, taken, -1) == 13, "from a taken leader: the next free one");
        Check(FirstFree(leaders, 3, taken, -1) == 13, "a free leader: itself");
        Check(FirstFree(leaders, 2, [](int) { return true; }, -1) == -1, "all taken: none (the station)");
        Check(FirstFree(leaders, 99, taken, -1) == 10, "an unknown start: from the front");
        Check(FirstFree(std::vector<int>(), 0, taken, -1) == -1, "no leaders: none");
    }

    // ---- final fixes ----
    {
        // (1) one build number per sector for starts and finishes
        BuildSeqs host, g;
        const uint16_t st = host.Next(7), fin = host.Next(7);
        Check(st == 1 && fin == 2 && host.Next(8) == 1, "the host numbers starts and finishes per sector");
        Check(g.Take(7, st) && g.Take(7, fin), "start then finish: both applied");
        Check(!g.Take(7, fin) && !g.Take(7, st), "a repeated finish or a late start: ignored");
        BuildSeqs g2;
        Check(g2.Take(7, 2) && !g2.Take(7, 1), "the finish first: applied; its start arriving late: ignored (no reopening)");
        BuildSeqs g3;
        Check(g3.Take(7, 3) && !g3.Take(7, 2), "a newer start, then an older finish: the older finish is ignored");
        Check(g3.Take(7, 4), "the finish of that start: applied, its start had been taken");
        Check(!g3.Take(7, 0), "number 0: never applied");
        BuildSeqs w;
        Check(w.Take(9, 65535) && w.Take(9, 1), "numbers wrap (1 after 65535 is newer)");
        // (2) the host's build check sees leased units where they stand now
        std::vector<std::pair<int, int>> cells = {{10, 12}, {4, 4}};
        Check(AnyLeaseAt(cells, 10, 12) && !AnyLeaseAt(cells, 10, 13), "a leased unit's current sector counts");
        // (4) one pending switch, retried with the same number, kept apart from the lease
        PendingSwitch p;
        p.Start(0x30, 11, 1000);
        Check(!p.Retry(2000) && p.Retry(2600) && p.request == 11 && p.tries == 2, "a retry after 1.5 s, same request number");
        for ( int t = 4100; t <= 9000; t += 1500 )
            p.Retry(t);
        Check(p.tries == kSwitchTries && !p.Retry(20000) && p.GaveUp(20000), "at most five tries, then it gives up");
        LeaseReplay r;
        Lease grant;
        grant.kind = LK_GRANT;
        grant.unit = 0x30;
        grant.lease = 5;
        grant.request = 11;
        Check(r.Check(1, 1, 11, nullptr) == LeaseReplay::NEW, "the first request");
        r.Note(11, grant);
        Lease prev;
        Check(r.Check(1, 1, 11, &prev) == LeaseReplay::REPLAY && prev.kind == LK_GRANT, "its retry: the kept answer");
        Lease lapsed = grant;
        lapsed.kind = LK_REFUSE;
        lapsed.why = LW_GONE;
        lapsed.lease = 0;
        r.Note(11, lapsed);   // the host found that grant lapsed: the kept answer is replaced, not appended
        Check(r.Check(1, 1, 11, &prev) == LeaseReplay::REPLAY && prev.kind == LK_REFUSE && prev.why == LW_GONE,
              "a retry after the grant lapsed: refused from the live lease");
        // (5) regroup revisions
        Check(ReorderMode(ReorderWord(4, 77)) == 4 && ReorderRev(ReorderWord(4, 77)) == 77, "revision in the mode word");
        Check(ReorderRev(14) == 0, "a 1998 mode word carries no revision");
        PlacementRevs pr;
        Check(pr.Take(0x99, 5) && pr.Take(0x99, 6), "newer placements: applied");
        Check(!pr.Take(0x99, 5), "an older placement arriving late: skipped");
        Check(pr.Take(0x99, 6) && pr.Take(0x99, 0), "the same revision again, or unnumbered: applied");
        Check(pr.Take(0x98, 3), "another unit: its own revision");
        // (6) a mount ahead of its grant is kept for its lease
        Mount kept, m;
        m.lease = 9;
        m.seq = 1;
        Check(KeepEarlyMount(kept, m), "a mount for a lease not held yet: kept");
        kept = m;
        Mount older = m;
        older.seq = 1;
        Check(!KeepEarlyMount(kept, older), "not newer for the same lease: the kept one stays");
        Mount newer = m;
        newer.seq = 2;
        Check(KeepEarlyMount(kept, newer), "newer for the same lease: kept instead");
        // (7) each gun report against the very mount it names
        MountHistory hist;
        const double side = 0.95;   // near the edge of a 1.0 rad arc
        for ( uint32_t k = 1; k <= 40; k++ )
        {
            // a gradual turn: 0.02 rad per mount, 40 mounts
            const double a = -0.02 * (k - 1);
            Mount mk;
            mk.unit = 0x55;
            mk.lease = 9;
            mk.seq = k;
            mk.basis[0] = (float)std::sin(a);
            mk.basis[2] = (float)std::cos(a);
            hist.Add(mk);
        }
        // the guest is still on mount 10 (lagging 30 mounts), aimed 0.95 rad to the side of that mount
        const double a10 = -0.02 * 9;
        float rows[9] = {(float)std::cos(a10 + side), 0, (float)-std::sin(a10 + side), 0, 1, 0,
                         (float)std::sin(a10 + side), 0, (float)std::cos(a10 + side)};
        const float last10[3] = {rows[6], rows[7], rows[8]};
        float r1[9];
        memcpy(r1, rows, sizeof(r1));
        Check(GunCheck(r1, 10, hist, last10, 10, 0.8, 0.3, 1.0, 1.0, 100) == GC_OK, "a lagging report on its own mount: taken");
        const double aCur = -0.02 * 39;
        Check(std::fabs((double)r1[6] - std::sin(aCur + side)) < 1e-4, "... turned onto the current mount before use");
        memcpy(r1, rows, sizeof(r1));
        Check(GunCheck(r1, 999, hist, last10, 10, 0.8, 0.3, 1.0, 1.0, 100) == GC_MISSING, "a mount not held here: no aim");
        Check(GunCheck(r1, 0, hist, last10, 10, 0.8, 0.3, 1.0, 1.0, 100) == GC_MISSING, "no mount yet: no aim");
        float out[9] = {(float)std::cos(a10 + 1.3), 0, (float)-std::sin(a10 + 1.3), 0, 1, 0, (float)std::sin(a10 + 1.3), 0,
                        (float)std::cos(a10 + 1.3)};
        Check(GunCheck(out, 10, hist, last10, 10, 0.8, 0.3, 1.0, 10.0, 100) == GC_BAD, "outside its own mount's range: refused");
        MountHistory empty;
        memcpy(r1, rows, sizeof(r1));
        Check(GunCheck(r1, 10, empty, last10, 10, 0.8, 0.3, 1.0, 1.0, 100) == GC_MISSING, "before any mount: no aim");
        for ( uint32_t k = 41; k <= 41 + MountHistory::kMountKeep; k++ )
        {
            Mount mk;
            mk.unit = 0x55;
            mk.lease = 9;
            mk.seq = k;
            hist.Add(mk);
        }
        Check(hist.Find(10) == nullptr && hist.Find(41 + MountHistory::kMountKeep) != nullptr, "the history keeps the newest 64");
        // (7) the turn-rate time between two reports: the guest's report clock (bunched arrival), bounded by the host's
        Check(ReportGapMs(0, 100) == 100, "two reports arriving in one frame: 100 ms apart by the guest's clock");
        Check(ReportGapMs(100, 5000) == 600, "a guest clock far ahead: at most 0.5 s beyond the host's time");
        Check(ReportGapMs(300, 100) == 300 && ReportGapMs(300, -1) == 300, "never less than the host's own elapsed time");
        Check(ReportGapMs(-5, 50) == 50, "a host clock that went back counts as 0");
        // (8) the host's view check asks the live lease table: a lease granted this frame counts at once
        LeaseTable lt;
        lt.Grant(2, 0x77, 1, 3, false);
        Check(lt.HolderOf(0x77) == 2, "a lease is in the table the moment it is granted");
    }

    printf("shared_play_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
