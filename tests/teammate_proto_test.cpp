// The computer teammate's line protocol, game side (src/teammate_proto.cpp): the JSON reader, the snapshot's size
// bound, the visibility rule, the checks of an answer and the game's own guards. No engine, no helper, no model.
#include "teammate_proto.h"

#include <cstdio>
#include <string>

using namespace TeammateProto;

static int g_fail = 0;
#define CHECK(c) do { if ( !(c) ) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while ( 0 )

static JVal J(const std::string &s)
{
    JVal v;
    std::string err;
    if ( !ParseJson(s, &v, &err) )
        printf("  (json refused: %s: %s)\n", err.c_str(), s.c_str());
    return v;
}
static bool Ok(const std::string &s)
{
    JVal v;
    return ParseJson(s, &v, nullptr);
}

static Snapshot Big(int n)
{
    Snapshot s;
    s.sid = 1001;
    s.t = 184000;
    s.me.owner = 6;
    s.me.faction = "Ghorkov";
    s.me.hasStation = true;
    s.me.x = 12, s.me.y = 3;
    s.player.owner = 1;
    s.player.faction = "Resistance";
    for ( int k = 1; k <= n; k++ )
    {
        Squad q;
        q.id = k;
        q.type = "tank";
        q.n = 4;
        s.squads.push_back(q);
        Seen e;
        e.id = k;
        e.faction = "Taerkasten";
        e.kind = "squad";
        s.seen.push_back(e);
        Fact f;
        f.id = k;
        f.text = std::string(150, 'x');
        s.facts.push_back(f);
        Cand c;
        c.id = k;
        c.act = "attack";
        c.label = std::string(100, 'y');
        c.facts = {k};
        s.cands.push_back(c);
        Unit u;
        u.id = k;
        u.name = "tank";
        u.cost = 6000;
        s.units.push_back(u);
        ResultLine r;
        r.n = k;
        r.cmd = "build";
        r.why = "energy";
        s.results.push_back(r);
    }
    return s;
}

static GameState State()
{
    GameState g;
    g.now = 186000;
    g.energy = 90000;
    g.reserve = 20000;
    Table t;
    t.sid = 1001;
    t.t = 184000;
    Cand a; a.id = 1; a.act = "attack"; a.x = 14; a.y = 7; t.cands.push_back(a);
    Cand d; d.id = 2; d.act = "defend"; d.x = 12; d.y = 3; t.cands.push_back(d);
    Cand b; b.id = 3; b.act = "build"; b.x = 11; b.y = 3; b.kind = "power"; b.cost = 30000; t.cands.push_back(b);
    Cand m; m.id = 4; m.act = "beam"; m.x = 9; m.y = 9; m.cost = 15000; t.cands.push_back(m);
    Cand e; e.id = 5; e.act = "expand"; e.x = 10; e.y = 2; t.cands.push_back(e);
    Unit u; u.id = 1; u.name = "tank"; u.cost = 6000; u.vtype = 3; t.units.push_back(u);
    t.squadIds = {1, 2, 3};
    t.factIds = {1, 4};
    t.factsText = "Our energy: 90000, reserve 20000.\nPower station at 14-7: no defenders seen, 2 sectors away.\n";
    g.tables.push_back(t);
    // the next snapshot: the same objects under other ids, the attack target gone
    Table n = t;
    n.sid = 1002;
    n.t = 186000;
    n.cands.erase(n.cands.begin());
    for ( Cand &c : n.cands )
        c.id += 10;
    g.tables.push_back(n);
    SquadRef s1; s1.id = 1; s1.gid = 501; g.squads.push_back(s1);
    SquadRef s2; s2.id = 2; s2.gid = 502; s2.byPlayer = true; g.squads.push_back(s2);
    SquadRef s3; s3.id = 3; s3.gid = 503; g.squads.push_back(s3);
    return g;
}

static Decision D(std::string json)
{
    if ( json.find("\"because\"") == std::string::npos )
        json.insert(json.find("\"commands\""), "\"because\":[\"F1\"],");
    Decision d;
    std::string why;
    if ( !ParseDecision(J(json), &d, &why) )
        printf("  (decision refused: %s)\n", why.c_str());
    return d;
}

int main()
{
    // ---- JSON reader
    CHECK(Ok("{\"type\":\"say\",\"t\":5,\"text\":\"a \\u00e9 b\",\"x\":[1,2,{\"y\":null}],\"z\":true}"));
    CHECK(J("{\"text\":\"a \\u00e9\"}").Get("text")->s == "a \xc3\xa9");
    CHECK(!Ok("{\"a\":1.5}"));                    // whole numbers only
    CHECK(!Ok("{\"a\":1e3}"));
    CHECK(!Ok("{\"a\":1}x"));                     // junk after the value
    CHECK(!Ok("{\"a\":\"line\nbreak\"}"));        // raw control character
    CHECK(!Ok("{\"a\":"));
    CHECK(!Ok("[[[[[[[[1]]]]]]]]"));              // too deep
    CHECK(!Ok(std::string(9000, ' ') + "{}"));    // over the line limit
    CHECK(!Ok("{'a':1}"));
    CHECK(!Ok(""));
    CHECK(Quote("a\"b\\c\n") == "\"a\\\"b\\\\c\\u000a\"");

    // ---- snapshot size bound
    for ( int n : {0, 1, 5, 12, 40} )
    {
        int dropped = -1;
        const std::string s = EncodeSnapshot(Big(n), SNAPSHOT_MAX, &dropped);
        CHECK(s.size() <= SNAPSHOT_MAX);
        CHECK(Ok(s));
        JVal v = J(s);
        CHECK(v.Get("sid") && v.Get("sid")->n == 1001);
        CHECK(v.Get("cands") && v.Get("cands")->a.size() <= 10);
        CHECK(v.Get("facts") && v.Get("facts")->a.size() <= 24);
        CHECK(v.Get("results") && v.Get("results")->a.size() <= 5);
        // every kept candidate's cited facts are still there
        for ( const JVal &c : v.Get("cands")->a )
            for ( const JVal &f : c.Get("facts")->a )
            {
                bool found = false;
                for ( const JVal &x : v.Get("facts")->a )
                    found = found || x.Get("id")->s == f.s;
                CHECK(found);
            }
        if ( n >= 12 )
            CHECK(dropped > 0);
    }
    {
        Snapshot s = Big(1);
        s.facts[0].text = "\xe6\x95\xb5" + std::string(200, 'a');          // cut on a whole character
        const std::string e = EncodeSnapshot(s, SNAPSHOT_MAX, nullptr);
        CHECK(Ok(e));
    }
    CHECK(Ok(EncodeHello("Co-Commander", 6, "Ghorkov", 1, "Resistance", "L8282", 4000)));
    {
        JVal c = J(EncodeChat(3, 640500, std::string(300, 'h')));
        CHECK(c.Get("text")->s.size() == CHAT_MAX && c.Get("cid")->n == 3);
        CHECK(J(EncodeChat(4, 1, "say \"hi\"\t\x01")).Get("text")->s == "say \"hi\"\t\x01");
    }

    // ---- visibility: only enemies in sectors this side sees
    {
        std::vector<Thing> all;
        Thing a; a.owner = 3; a.kind = "station"; a.viewMask = 1 << 6; a.dist = 5; all.push_back(a);   // seen by us
        Thing b; b.owner = 4; b.kind = "squad"; b.viewMask = 1 << 1; b.dist = 1; all.push_back(b);     // seen by the player (shared sight)
        Thing c; c.owner = 4; c.kind = "power"; c.viewMask = 1 << 4; c.dist = 2; all.push_back(c);     // only its owner sees it
        Thing d; d.owner = 1; d.kind = "squad"; d.viewMask = 0xFF; d.dist = 0; all.push_back(d);       // the player: a friend
        Thing e; e.owner = 0; e.kind = "power"; e.viewMask = 0xFF; e.dist = 0; all.push_back(e);       // neutral
        const uint8_t sight = (1 << 6) | (1 << 1), friends = (1 << 6) | (1 << 1);
        std::vector<Seen> s = PickSeen(all, sight, friends, 12);
        CHECK(s.size() == 2);
        CHECK(s.size() == 2 && s[0].kind == "squad" && s[1].kind == "station"); // nearest first
        CHECK(PickSeen(all, 1 << 6, friends, 12).size() == 1);                  // without the player's sight
        CHECK(PickSeen(all, sight, friends, 1).size() == 1);
        CHECK(PickSeen(all, 0, friends, 12).empty());
    }

    // ---- commands: whitelist and exact argument sets
    {
        Cmd c;
        CHECK(ParseCommand(J("{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C12\"}"), &c, nullptr) && c.squad == 1 && c.target == 12);
        CHECK(ParseCommand(J("{\"cmd\":\"new_squad\",\"unit\":\"V2\",\"count\":8,\"target\":\"C1\"}"), &c, nullptr));
        CHECK(ParseCommand(J("{\"cmd\":\"build\",\"kind\":\"flak\",\"site\":\"C3\"}"), &c, nullptr) && c.kind == "flak");
        CHECK(ParseCommand(J("{\"cmd\":\"beam_station\",\"site\":\"C4\"}"), &c, nullptr));
        CHECK(ParseCommand(J("{\"cmd\":\"set_aggression\",\"squad\":\"S999\",\"level\":0}"), &c, nullptr));
        CHECK(!ParseCommand(J("{\"cmd\":\"take_vehicle\",\"squad\":\"S1\"}"), &c, nullptr));            // not whitelisted
        CHECK(!ParseCommand(J("{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C1\",\"x\":1}"), &c, nullptr)); // extra key
        CHECK(!ParseCommand(J("{\"cmd\":\"send_squad\",\"squad\":\"S1\"}"), &c, nullptr));               // missing key
        CHECK(!ParseCommand(J("{\"cmd\":\"send_squad\",\"squad\":\"S1000\",\"target\":\"C1\"}"), &c, nullptr)); // 4 digits
        CHECK(!ParseCommand(J("{\"cmd\":\"send_squad\",\"squad\":\"P1\",\"target\":\"C1\"}"), &c, nullptr));
        CHECK(!ParseCommand(J("{\"cmd\":\"send_squad\",\"squad\":\"S1;rm\",\"target\":\"C1\"}"), &c, nullptr));
        CHECK(!ParseCommand(J("{\"cmd\":\"send_squad\",\"squad\":1,\"target\":\"C1\"}"), &c, nullptr));
        CHECK(!ParseCommand(J("{\"cmd\":\"new_squad\",\"unit\":\"V1\",\"count\":9,\"target\":\"C1\"}"), &c, nullptr));
        CHECK(!ParseCommand(J("{\"cmd\":\"new_squad\",\"unit\":\"V1\",\"count\":\"2\",\"target\":\"C1\"}"), &c, nullptr));
        CHECK(!ParseCommand(J("{\"cmd\":\"build\",\"kind\":\"/bin/sh\",\"site\":\"C3\"}"), &c, nullptr));
        CHECK(!ParseCommand(J("{\"cmd\":\"set_aggression\",\"squad\":\"S1\",\"level\":5}"), &c, nullptr));
        CHECK(!ParseCommand(J("[1]"), &c, nullptr));
    }

    // ---- decisions: shape
    {
        Decision d;
        CHECK(ParseDecision(J("{\"type\":\"decision\",\"sid\":1001,\"t\":184000,\"plan\":\"attack\",\"commands\":[],\"because\":[\"F4\"],\"reply_to\":null}"), &d, nullptr));
        CHECK(d.replyTo == -1);
        CHECK(!ParseDecision(J("{\"sid\":1001,\"t\":184000,\"plan\":\"conquer_world\",\"commands\":[]}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":1001,\"t\":184000,\"plan\":\"attack\",\"commands\":[{},{},{},{}]}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":\"1001\",\"t\":184000,\"plan\":\"attack\",\"commands\":[]}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":1001,\"plan\":\"attack\",\"commands\":[]}"), &d, nullptr));
        // the exact shape: no other key, none twice, 1-4 distinct fact ids
        CHECK(!ParseDecision(J("{\"sid\":1,\"t\":1,\"plan\":\"hold\",\"commands\":[],\"because\":[\"F1\"],\"x\":1}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":1,\"t\":1,\"plan\":\"hold\",\"plan\":\"attack\",\"commands\":[],\"because\":[\"F1\"]}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":1,\"t\":1,\"plan\":\"hold\",\"commands\":[]}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":1,\"t\":1,\"plan\":\"hold\",\"commands\":[],\"because\":[]}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":1,\"t\":1,\"plan\":\"hold\",\"commands\":[],\"because\":[\"F1\",\"F1\"]}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":1,\"t\":1,\"plan\":\"hold\",\"commands\":[],\"because\":[\"X1\"]}"), &d, nullptr));
        CHECK(!ParseDecision(J("{\"sid\":1,\"t\":1,\"plan\":\"hold\",\"commands\":[],\"because\":[\"F1\",\"F2\",\"F3\",\"F4\",\"F5\"]}"), &d, nullptr));
    }

    // ---- decisions: the game's checks
    {
        std::vector<Checked> r;
        GameState g = State();
        // stale: 6 s and a bit after the snapshot it was decided on; one from the future is stale too
        Decision d = D("{\"sid\":1001,\"t\":184000,\"plan\":\"defend\",\"commands\":[]}");
        g.now = 190001;
        CHECK(CheckDecision(d, g, &r) == V_STALE);
        g.now = 183000;
        CHECK(CheckDecision(d, g, &r) == V_STALE);
        g.now = 186000;
        CHECK(CheckDecision(d, g, &r) == V_OK && r.empty());
        // a snapshot we no longer keep
        CHECK(CheckDecision(D("{\"sid\":900,\"t\":184000,\"plan\":\"defend\",\"commands\":[]}"), g, &r) == V_UNKNOWN_SID);
        // a t that does not match the sid's snapshot
        CHECK(CheckDecision(D("{\"sid\":1001,\"t\":185000,\"plan\":\"defend\",\"commands\":[]}"), g, &r) == V_STALE);

        // ids looked up in the decision's own snapshot (C2 there is the defend point; now it is C12)
        CHECK(CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"defend\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C2\"}]}"), g, &r) == V_OK);
        CHECK(r.size() == 1 && r[0].ok && r[0].cand.id == 12 && r[0].cand.act == "defend" && r[0].squadGid == 501);
        // the target is gone since (C1 attack target is not in the newest snapshot)
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"attack\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C1\"}]}"), g, &r);
        CHECK(r.size() == 1 && !r[0].ok && r[0].why == "unknown_id");
        // an id that never existed; the player's squad; an unknown squad; the same squad twice
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"defend\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C99\"},"
                        "{\"cmd\":\"send_squad\",\"squad\":\"S2\",\"target\":\"C2\"},{\"cmd\":\"send_squad\",\"squad\":\"S7\",\"target\":\"C2\"}]}"), g, &r);
        CHECK(r.size() == 3 && r[0].why == "unknown_id" && r[1].why == "not_allowed" && r[2].why == "unknown_id");
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"defend\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C2\"},"
                        "{\"cmd\":\"set_aggression\",\"squad\":\"S1\",\"level\":3}]}"), g, &r);
        CHECK(r.size() == 2 && r[0].ok && !r[1].ok && r[1].why == "not_allowed");
        // a command that is not on the list is refused alone; the others still apply
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"defend\",\"commands\":[{\"cmd\":\"self_destruct\"},"
                        "{\"cmd\":\"send_squad\",\"squad\":\"S3\",\"target\":\"C2\"}]}"), g, &r);
        CHECK(r.size() == 2 && !r[0].ok && r[0].why == "not_allowed" && r[1].ok);
        // plan fit: an expand target under plan attack
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"attack\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C5\"}]}"), g, &r);
        CHECK(r.size() == 1 && r[0].why == "not_allowed");
        // a build of the wrong kind on a site; a build site used as a squad target
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"build_up\",\"commands\":[{\"cmd\":\"build\",\"kind\":\"radar\",\"site\":\"C3\"},"
                        "{\"cmd\":\"new_squad\",\"unit\":\"V1\",\"count\":1,\"target\":\"C3\"}]}"), g, &r);
        CHECK(r.size() == 2 && r[0].why == "not_allowed" && r[1].why == "not_allowed");
        // energy above the reserve: 90000 - 20000 = 70000; a power station (30000) and 7 tanks (42000) do not both fit
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"build_up\",\"commands\":[{\"cmd\":\"build\",\"kind\":\"power\",\"site\":\"C3\"},"
                        "{\"cmd\":\"new_squad\",\"unit\":\"V1\",\"count\":7,\"target\":\"C2\"}]}"), g, &r);
        CHECK(r.size() == 2 && r[0].ok && r[0].cost == 30000 && !r[1].ok && r[1].why == "energy");
        // cool-downs
        g.buildReadyAt = g.now + 1;
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"build_up\",\"commands\":[{\"cmd\":\"build\",\"kind\":\"power\",\"site\":\"C3\"}]}"), g, &r);
        CHECK(r.size() == 1 && r[0].why == "cooldown");
        g.buildReadyAt = 0;
        g.beamReadyAt = g.now + 50000;
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"expand\",\"commands\":[{\"cmd\":\"beam_station\",\"site\":\"C4\"}]}"), g, &r);
        CHECK(r.size() == 1 && r[0].why == "cooldown");
        g.beamReadyAt = 0;
        // the queue
        g.queueRoom = 1;
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"defend\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C2\"},"
                        "{\"cmd\":\"send_squad\",\"squad\":\"S3\",\"target\":\"C2\"}]}"), g, &r);
        CHECK(r.size() == 2 && r[0].ok && r[1].why == "queue_full");
        g.queueRoom = QUEUE_MAX;
        // our own station under attack: no expansion leaves, whatever the plan says; defending still works
        g.underAttack = true;
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"expand\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C5\"},"
                        "{\"cmd\":\"send_squad\",\"squad\":\"S3\",\"target\":\"C2\"}]}"), g, &r);
        CHECK(r.size() == 2 && r[0].why == "blocked" && r[1].ok);
        g.underAttack = false;
        // the player's hold: no attack leaves, defending still works
        g.playerHold = true;
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"expand\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S1\",\"target\":\"C5\"}]}"), g, &r);
        CHECK(r.size() == 1 && r[0].why == "blocked");
        g.playerHold = false;
        // a cited fact the named snapshot does not have: the whole decision is refused
        CHECK(CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"defend\",\"because\":[\"F9\"],\"commands\":[]}"), g, &r) == V_BAD);
        // a squad the named snapshot did not show (S4 exists now, not then)
        SquadRef s4; s4.id = 4; s4.gid = 504; g.squads.push_back(s4);
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"defend\",\"commands\":[{\"cmd\":\"send_squad\",\"squad\":\"S4\",\"target\":\"C2\"}]}"), g, &r);
        CHECK(r.size() == 1 && r[0].why == "unknown_id");
        // a build accepted earlier and not finished yet holds the cool-down (two decisions in one poll)
        g.buildPending = 1;
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"build_up\",\"commands\":[{\"cmd\":\"build\",\"kind\":\"power\",\"site\":\"C3\"}]}"), g, &r);
        CHECK(r.size() == 1 && r[0].why == "cooldown");
        g.buildPending = 0;
        g.beamPending = 1;
        CheckDecision(D("{\"sid\":1001,\"t\":184000,\"plan\":\"expand\",\"commands\":[{\"cmd\":\"beam_station\",\"site\":\"C4\"}]}"), g, &r);
        CHECK(r.size() == 1 && r[0].why == "cooldown");
    }

    // ---- the table of a snapshot is what was sent (after trimming)
    {
        Snapshot big = Big(40), sent;
        EncodeSnapshot(big, 2500, nullptr, &sent);
        Table t = TableOf(sent);
        CHECK(t.cands.size() == sent.cands.size() && t.cands.size() < big.cands.size());
        CHECK(t.factIds.size() == sent.facts.size());
    }

    // ---- hidden units are never seen
    {
        std::vector<Thing> all;
        Thing a; a.owner = 3; a.kind = "squad"; a.viewMask = 1 << 6; a.hidden = true; all.push_back(a);
        CHECK(PickSeen(all, 1 << 6, 1 << 6, 12).empty());
    }

    // ---- helper text: canonical UTF-8, drawable characters, no controls
    {
        std::vector<uint32_t> cp;
        CHECK(DecodeUtf8("a\xc3\xa9\xe6\x95\xb5", &cp) && cp.size() == 3 && cp[1] == 0xE9 && cp[2] == 0x6575);
        CHECK(!DecodeUtf8("\xc0\xaf", &cp));            // overlong '/'
        CHECK(!DecodeUtf8("\xe0\x80\xaf", &cp));        // overlong
        CHECK(!DecodeUtf8("\xed\xa0\x80", &cp));        // a surrogate half
        CHECK(!DecodeUtf8("\xf4\x90\x80\x80", &cp));    // past U+10FFFF
        CHECK(!DecodeUtf8("\xf5\x80\x80\x80", &cp));
        CHECK(!DecodeUtf8("\xe6\x95", &cp));             // cut short
        CHECK(CleanSay("Taking 14-7.\xc2\x85") == "Taking 14-7.");                 // C1 control removed
        CHECK(CleanSay("ab\xe2\x80\xae" "cd") == "abcd");                              // bidi override removed
        CHECK(CleanSay("a\xe2\x80\xa8" "b") == "ab");                                  // line separator removed
        CHECK(CleanSay("a\xe2\x80\x8b" "b") == "ab");                                  // zero-width space removed
        CHECK(CleanSay("smile \xf0\x9f\x98\x80").empty());                          // not in the game's fonts
        CHECK(CleanSay("\xd8\xa7").empty());                                         // Arabic: not drawn
        CHECK(CleanSay("\xd0\x9f\xd1\x80\xd0\xb8") == "\xd0\x9f\xd1\x80\xd0\xb8"); // Cyrillic kept
        CHECK(CleanSay("\x01\x02").empty());
        CHECK(OnlyKnownNumbers("Taking the power station at 14-7.", "station at 14-7: 2 sectors"));
        CHECK(!OnlyKnownNumbers("Taking 15-7 with 4 tanks.", "station at 14-7: 2 sectors"));
        CHECK(OnlyKnownNumbers("No numbers here.", ""));
        CHECK(!OnlyKnownNumbers("Taking 14-7.", ""));                                 // no snapshot yet: no numbers
        CHECK(CleanSay("Taking \xef\xbc\x91\xef\xbc\x94-7").empty());              // full-width digits
        CHECK(CleanSay("x\xc2\xb2").empty() && CleanSay("x\xc2\xbd").empty());        // superscript, fraction
    }

    // ---- lines to the helper: bounded in bytes and lines, the oldest unstarted line goes first
    {
        OutQueue q;
        q.maxBytes = 100;
        q.maxLines = 3;
        CHECK(q.Push(std::string(40, 'a')) && q.Push(std::string(40, 'b')));
        q.Wrote(10);                                       // the first line is being written
        CHECK(q.Push(std::string(40, 'c')));               // no room: 'b' (not started) goes, 'a' stays
        CHECK(q.dropped == 1 && q.lines.size() == 2 && q.lines[0][0] == 'a' && q.lines[1][0] == 'c');
        CHECK(!q.Push(std::string(101, 'x')) && q.dropped == 2);
        CHECK(q.Bytes() == 70);
        q.Wrote(30);
        CHECK(q.lines.size() == 1 && q.lines[0][0] == 'c' && q.sentOfFront == 0);
        for ( int k = 0; k < 10; k++ )
            q.Push("12345");
        CHECK(q.lines.size() <= 3 && q.Bytes() <= 100);
    }
    {
        // tagged lines: which were written completely, which were dropped unsent
        OutQueue q;
        q.maxLines = 2;
        q.Push("aaaa", 1);
        q.Push("bbbb", 2);
        q.Push("cccc", 3);                                 // full: line 1 (not started) goes
        CHECK(q.droppedTags.size() == 1 && q.droppedTags[0] == 1);
        q.Wrote(3);
        CHECK(q.sentTags.empty());
        q.Wrote(1);
        CHECK(q.sentTags.size() == 1 && q.sentTags[0] == 2);
        q.Wrote(4);
        CHECK(q.sentTags.size() == 2 && q.sentTags[1] == 3 && q.Empty());
    }

    // ---- shown lines
    CHECK(CleanSay("  Taking 14-7.  ") == "Taking 14-7.");
    CHECK(CleanSay("two\nlines") == "two lines");
    CHECK(CleanSay("bell\x07") == "bell");
    CHECK(CleanSay(std::string(141, 'a')).empty());
    CHECK(CleanSay(std::string(140, 'a')).size() == 140);
    CHECK(CleanSay("bad \xff utf8").empty());
    CHECK(CleanSay("cut \xe6\x95").empty());
    CHECK(CleanSay("\xe6\x95\xb5\xe3\x81\xaf") == "\xe6\x95\xb5\xe3\x81\xaf");
    CHECK(CleanSay("").empty());

    // ---- the line gate: one per 6 s
    {
        LineGate g;
        CHECK(g.Ready(0));
        g.Shown(1000);
        CHECK(!g.Ready(6999));
        CHECK(g.Ready(7000));
        CHECK(g.Ready(500));   // a new mission (time went back)
    }

    // ---- the plan guard
    {
        PlanGuard p;
        bool ch;
        const char *why;
        CHECK(p.Decide("attack", 10000, false, &ch, &why) == "attack" && ch);
        CHECK(p.Decide("expand", 14000, false, &ch, &why) == "attack" && !ch);   // 4 s later: kept
        CHECK(p.Decide("expand", 18000, false, &ch, &why) == "expand" && ch);    // 8 s later: changed
        CHECK(p.Decide("attack", 19000, true, &ch, &why) == "defend" && ch);     // under attack: defend at once
        CHECK(p.Decide("attack", 20000, true, &ch, &why) == "defend" && !ch);    // a request does not beat it
        CHECK(p.Decide("attack", 21000, false, &ch, &why) == "attack" && ch);    // the threat went: free again
        CHECK(p.Decide("hold", 22000, false, &ch, &why) == "attack" && !ch);
    }

    // ---- ticker rows: width and bytes
    {
        auto w = [](const std::string &r) { return (int)r.size() * 6; };   // 6 px a byte
        std::vector<std::string> rows = WrapRows("Computer ally: Sending a squad of 3 to take the power station at 14-7.", 200, 125, w);
        CHECK(rows.size() >= 2);
        for ( const std::string &r : rows )
            CHECK(r.size() * 6 <= 200 && r.size() <= 125);
        CHECK(rows[1].compare(0, 2, "  ") == 0);
        std::string ja;
        for ( int k = 0; k < 60; k++ )
            ja += "\xe6\x95\xb5";                                     // one long word of 3-byte characters
        rows = WrapRows(ja, 100000, 125, w);
        size_t total = 0;
        for ( const std::string &r : rows )
        {
            std::vector<uint32_t> cps;
            CHECK(r.size() <= 125 && DecodeUtf8(r, &cps));                 // never a cut character
            for ( uint32_t c : cps )
                total += c != ' ';
        }
        CHECK(total == 60);
        CHECK(WrapRows("short", 600, 125, w).size() == 1);
    }

    printf("teammate_proto_test: %s (%d failures)\n", g_fail ? "FAIL" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
