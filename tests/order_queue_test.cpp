// The order queue's text form and shape checks (src/order_queue_parse.cpp). No engine.
#include "order_queue.h"

#include <cstdio>
#include <string>

static int g_fail = 0;
#define CHECK(c) do { if ( !(c) ) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while ( 0 )

static bool P(const char *s, Orders::Order *o = nullptr)
{
    Orders::Order tmp;
    std::string err;
    return Orders::Parse(s, o ? o : &tmp, &err);
}

int main()
{
    using namespace Orders;
    Order o;
    CHECK(P("6:move 1234 12-7", &o));
    CHECK(o.owner == 6 && o.act == A_MOVE && o.squad == 1234 && o.sx == 12 && o.sy == 7 && o.unit == 0);
    CHECK(Format(o) == "6:move 1234 12-7");
    CHECK(P(" 6 :  move   first   3-4", &o));
    CHECK(o.squadFirst && o.sx == 3 && o.sy == 4);
    CHECK(P("1:attack 55 unit 777", &o));
    CHECK(o.owner == 1 && o.act == A_MOVE && o.unit == 777 && o.sx == -1);
    CHECK(Format(o) == "1:attack 55 unit 777");
    CHECK(P("6:new 12 3 14-6", &o));
    CHECK(o.act == A_NEW && o.type == 12 && o.count == 3 && o.sx == 14 && o.sy == 6);
    CHECK(P("6:build 5 9-9", &o) && o.act == A_BUILD && o.type == 5);
    CHECK(P("6:beam 2-3", &o) && o.act == A_BEAM && o.sx == 2);
    CHECK(P("6:aggr first 4", &o) && o.act == A_AGGR && o.level == 4);
    CHECK(AggrLevelValue(0) == 0 && AggrLevelValue(4) == 100 && AggrLevelValue(9) == 100 && AggrLevelValue(-1) == 0);

    // refused: shape, ranges, junk, injection attempts
    CHECK(!P(""));
    CHECK(!P("move 1 2-3"));                 // no station
    CHECK(!P("0:move 1 2-3"));               // owner 0 (neutral)
    CHECK(!P("8:move 1 2-3"));               // owner out of range
    CHECK(!P("-6:move 1 2-3"));
    CHECK(!P("6:move 0 2-3"));               // squad 0
    CHECK(!P("6:move -4 2-3"));
    CHECK(!P("6:move 1 2"));                 // no sector
    CHECK(!P("6:move 1 2-"));
    CHECK(!P("6:move 1 1000-3"));            // sector out of range
    CHECK(!P("6:move 1 2-3 extra"));
    CHECK(!P("6:new 12 0 1-1"));             // count 0
    CHECK(!P("6:new 12 9 1-1"));             // count 9
    CHECK(!P("6:aggr 1 5"));                 // level 5
    CHECK(!P("6:fly 1 2-3"));                // unknown action
    CHECK(!P("6:move 1 2-3; rm -rf /"));     // words beyond the form
    CHECK(!P("6:move 1\n 2-3"));             // control character
    CHECK(!P("6:move 1e3 2-3"));
    CHECK(!P("6:move 0x10 2-3"));
    CHECK(!P("6:attack 1 unit 0"));
    CHECK(!P(std::string(200, '6').c_str()));

    // shape check on hand-made orders (the link builds them from ids, not text)
    Order m;
    m.owner = 6;
    m.act = A_MOVE;
    m.squad = 3;
    m.sx = 1, m.sy = 1;
    m.unit = 9;
    CHECK(!ShapeOk(m, nullptr));             // both a sector and a unit
    m.unit = 0;
    CHECK(ShapeOk(m, nullptr));
    m.act = A_NONE;
    CHECK(!ShapeOk(m, nullptr));

    CHECK(std::string(WhyName(WHY_ENERGY)) == "energy");
    CHECK(std::string(WhyName(WHY_NO_SQUAD)) == "unknown_id");
    CHECK(std::string(WhyName(WHY_QUEUE_FULL)) == "queue_full");
    CHECK(std::string(WhyName(WHY_NOT_ALLOWED)) == "not_allowed");

    // the click's build rules, for one station
    CHECK(BuildRule(0, 6, 1, 0, PURPOSE_NONE, false, false, false) == WHY_OK);
    CHECK(BuildRule(6, 6, 1, 1, PURPOSE_POWERSTATION, false, false, false) == WHY_OK);   // over an own building: as a click
    CHECK(BuildRule(3, 6, 1, 0, PURPOSE_NONE, false, false, false) == WHY_TARGET);      // someone else's sector
    CHECK(BuildRule(6, 6, 0, 0, PURPOSE_NONE, false, false, false) == WHY_BLOCKED);     // under the station
    CHECK(BuildRule(6, 6, 2, 0, PURPOSE_NONE, false, false, false) == WHY_BLOCKED);     // too far
    CHECK(BuildRule(6, 6, 1, 0, PURPOSE_NONE, true, false, false) == WHY_BLOCKED);      // a build running
    CHECK(BuildRule(6, 6, 1, 0, PURPOSE_NONE, true, true, false) == WHY_OK);            // several allowed
    CHECK(BuildRule(6, 6, 1, 0, PURPOSE_CONSTRUCTING, false, true, false) == WHY_BLOCKED);
    CHECK(BuildRule(6, 6, 1, 0, PURPOSE_GATECLOSED, false, false, false) == WHY_BLOCKED);
    CHECK(BuildRule(6, 6, 1, 0, PURPOSE_TECHDEACTIVE, false, false, false) == WHY_OK);
    CHECK(BuildRule(6, 6, 1, 0, PURPOSE_TECHDEACTIVE, false, false, true) == WHY_BLOCKED);
    // the click's beam rules, in its order
    CHECK(BeamCost(480.0f, PURPOSE_NONE, 0, 6) == 1000);
    CHECK(BeamCost(480.0f, PURPOSE_POWERSTATION, 6, 6) == 0 && BeamCost(480.0f, PURPOSE_GATEOPENED, 0, 6) == 0);
    CHECK(BeamRule(true, PURPOSE_NONE, 500, 100, 1000, 0, false, 100, 5000, -5000, 20000, 20000) == WHY_OK);
    CHECK(BeamRule(false, PURPOSE_NONE, 500, 100, 1000, 0, false, 100, 5000, -5000, 20000, 20000) == WHY_TARGET);
    CHECK(BeamRule(true, PURPOSE_NONE, 50, 0, 1000, 0, false, 100, 5000, -5000, 20000, 20000) == WHY_BLOCKED);
    CHECK(BeamRule(true, PURPOSE_NONE, 500, 900, 1000, 200, false, 100, 5000, -5000, 20000, 20000) == WHY_ENERGY);
    CHECK(BeamRule(true, PURPOSE_NONE, 500, 100, 1000, 0, true, 100, 5000, -5000, 20000, 20000) == WHY_BLOCKED);
    CHECK(BeamRule(true, PURPOSE_NONE, 500, 100, 1000, 0, false, 801, 5000, -5000, 20000, 20000) == WHY_BLOCKED);
    CHECK(BeamRule(true, PURPOSE_NONE, 500, 100, 1000, 0, false, 100, 1000, -5000, 20000, 20000) == WHY_BLOCKED);
    CHECK(BeamRule(true, PURPOSE_NONE, 500, 100, 1000, 0, false, 100, 5000, -19000, 20000, 20000) == WHY_BLOCKED);
    // the target is still what the order was for
    CHECK(StillFits(I_ATTACK, false, 3) && !StillFits(I_ATTACK, true, 6) && !StillFits(I_ATTACK, false, 0));
    CHECK(StillFits(I_DEFEND, true, 6) && !StillFits(I_DEFEND, false, 3));
    CHECK(StillFits(I_EXPAND, false, 0) && StillFits(I_EXPAND, false, 3) && !StillFits(I_EXPAND, true, 1));
    // stale when it comes to run
    Order st;
    st.decidedT = 10000;
    st.maxAgeMs = 6000;
    CHECK(!Expired(st, 16000) && Expired(st, 16001) && Expired(st, 9000));
    st.maxAgeMs = 0;
    CHECK(!Expired(st, 99999));
    // the new squad leader: exactly the one new id, never an older unit
    CHECK(NewLeader({11, 12, 13}, {99, 11, 12, 13}) == 99);
    CHECK(NewLeader({11, 12}, {11, 12}) == 0);
    CHECK(NewLeader({11}, {11, 98, 99}) == 0);
    CHECK(NewLeader({}, {7}) == 7);
    CHECK(std::string(WhyName(WHY_STALE)) == "stale");
    // what was offered is still there
    Order t;
    t.targetGid = 77;
    CHECK(TargetStill(t, 3, PURPOSE_NONE, true) && !TargetStill(t, 3, PURPOSE_NONE, false));
    t.targetGid = 0;
    t.targetOwner = 3;
    t.targetPurpose = PURPOSE_POWERSTATION;
    CHECK(TargetStill(t, 3, PURPOSE_POWERSTATION, false));
    CHECK(!TargetStill(t, 4, PURPOSE_POWERSTATION, false));   // the power station changed hands
    CHECK(!TargetStill(t, 3, PURPOSE_NONE, false));           // it is gone
    Order site;
    site.targetOwner = 0;
    site.targetPurpose = PURPOSE_NONE;                        // a free build site
    CHECK(TargetStill(site, 0, PURPOSE_NONE, false) && !TargetStill(site, 6, PURPOSE_BUILDINGS, false));
    // the player's hold
    Order at;
    at.source = SRC_TEAMMATE;
    at.intent = I_ATTACK;
    CHECK(HeldBack(at, true) && !HeldBack(at, false));
    at.intent = I_DEFEND;
    CHECK(!HeldBack(at, true));
    at.intent = I_EXPAND;
    CHECK(HeldBack(at, true));
    at.intent = I_NONE;
    at.act = A_BEAM;
    CHECK(HeldBack(at, true));
    at.source = SRC_SCRIPT;
    CHECK(!HeldBack(at, true));
    Order nw;
    CHECK(P("6:move newest 3-4", &nw) && nw.squadNewest && Format(nw) == "6:move newest 3-4");

    printf("order_queue_test: %s (%d failures)\n", g_fail ? "FAIL" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
