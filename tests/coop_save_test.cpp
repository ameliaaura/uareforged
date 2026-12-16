// A saved co-op game (src/coop_save.h): the co-op header line and its strict reading, the body's digest, where a save
// may be loaded (co-op or single player, the host's campaign, its data, rules and progress, the version), the lobby's
// list order, the offer in the host's manifest and when a resume may start. No engine.
//   c++ -std=c++14 -Wall -Isrc tests/coop_save_test.cpp -o coop_save_test
#include "coop_save.h"

#include <cstdio>
#include <string>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

using namespace CoopSave;

static Header Sample()
{
    Header h;
    h.version = "0.8.7";
    h.campaign = 0;
    h.content = 0x1234abcd;
    h.rules = 0x0badf00d;
    h.mission = 0x5eed1234;
    h.progress = 0x00c0ffee;
    h.level = 21;
    h.difficulty = 2;
    h.flags = 1;
    h.ff = 1;
    h.station = 1;
    h.flying = true;
    h.tx = 12345.6f;
    h.tz = -7200.0f;
    h.time = 123456;
    h.date = 1796600000u;
    return h;
}

static const std::string kBody = "\nbegin_levelnum\n    levelnum = 21\nend\n\nnew_user\n    beamenergy = 1500\nend\n";

static void Header_()
{
    const Header h = Sample();
    const std::string file = Compose(h, kBody);
    Check(HasTag(file) && file.compare(0, 16, "; UA co-op save ") == 0, "the file starts with the tag (a comment to the 1998 loader)");
    Check(file.find('\n') + 1 + kBody.size() == file.size(), "one header line, then the body unchanged");
    Header r;
    Check(Parse(file, &r) == PARSE_OK, "a whole save reads back");
    Check(r.version == "0.8.7" && r.campaign == 0 && r.content == 0x1234abcd && r.rules == 0x0badf00d && r.mission == 0x5eed1234 &&
          r.progress == 0x00c0ffee &&
          r.level == 21 && r.difficulty == 2 && r.flags == 1 && r.ff == 1 && r.station == 1 && r.flying && r.time == 123456 &&
          r.date == 1796600000u && r.body == BodyDigest(kBody), "every field reads back the same");
    Check(r.tx > 12345.5f && r.tx < 12345.7f && r.tz == -7200.0f, "the flight's leg to a tenth");
    Header late = h;
    late.date = 4000000000u;
    Check(Parse(Compose(late, kBody), &r) == PARSE_OK && r.date == 4000000000u, "a date past 2038 (unsigned seconds)");

    // the body is covered
    std::string bad = file;
    bad[bad.size() - 3] ^= 1;
    Check(Parse(bad, &r) == PARSE_BAD_BODY, "one changed byte in the body: damaged");
    Check(Parse(file.substr(0, file.size() - 1), &r) == PARSE_BAD_BODY, "a cut body: damaged");
    Check(Parse(file + "x", &r) == PARSE_BAD_BODY, "something after the body: damaged");
    std::string crlf = file;
    crlf.insert(crlf.find('\n'), "\r");
    Check(Parse(crlf, &r) == PARSE_OK, "a header line ending in CR LF (copied through Windows)");
    std::string win;
    for ( char c : file )
    {
        if ( c == '\n' )
            win += '\r';
        win += c;
    }
    Check(Parse(win, &r) == PARSE_OK, "a whole save written in text mode on Windows (CR LF everywhere)");
    std::string stray = file;
    stray.insert(stray.size() - 2, "\r");
    Check(Parse(stray, &r) == PARSE_BAD_BODY, "a CR that is not before a LF still counts");

    // no tag: a single-player save
    Check(Parse(kBody, &r) == PARSE_NO_TAG && !HasTag(kBody), "a 1998 save has no co-op header");
    Check(Parse(";UA co-op save 1 x\n", &r) == PARSE_NO_TAG, "a near miss of the tag is no tag");

    // the header line itself, strictly
    auto edit = [&](const std::string &from, const std::string &to) {
        std::string f = file;
        const size_t at = f.find(from);
        if ( at == std::string::npos || at > f.find('\n') )
            return std::string("(not found)");
        f.replace(at, from.size(), to);
        return f;
    };
    struct { const char *from, *to, *what; } cases[] = {
        {"save 2 ", "save 1 ", "format 1 (a test build's)"},
        {"mission=5eed1234", "mission=5eed1235", "an edited mission check (the header's own digest)"},
        {"level=21", "level=22", "an edited mission number (the header's own digest)"},
        {"date=1796600000", "date=1796600001", "an edited date (the header's own digest)"},
        {"version=0.8.7", "version=0..8", "a version with an empty part"},
        {"version=0.8.7", "version=0.8.7b", "a version with a letter"},
        {"campaign=0", "campaign=3", "campaign 3"},
        {"content=1234abcd", "content=00000000", "no content identity"},
        {"content=1234abcd", "content=1234ABCD", "upper-case hex"},
        {"rules=0badf00d", "rules=0badf00", "a short digest"},
        {"level=21", "level=0", "level 0"},
        {"level=21", "level=256", "level 256"},
        {"difficulty=2", "difficulty=3", "difficulty 3"},
        {"flags=1", "flags=2", "an unknown flag"},
        {"ff=1", "ff=-1", "a negative option"},
        {"station=1", "station=2", "an unknown movement"},
        {"flying=1", "flying=yes", "a word for a number"},
        {"tx=12345.6", "tx=12345.66", "two decimals"},
        {"tx=12345.6", "tx=1e5", "an exponent"},
        {"time=123456", "time=4294967296", "a time past 32 bits"},
        {"level=21 difficulty", "level=21  difficulty", "two spaces"},
        {"level=21 difficulty=2", "difficulty=2 level=21", "keys out of order"},
        {"ff=1 station", "ff=1 ff=1 station", "a key twice"},
        {"head=", "heads=", "the header digest's key"},
    };
    for ( const auto &c : cases )
    {
        const std::string f = edit(c.from, c.to);
        Check(f != "(not found)" && Parse(f, &r) == PARSE_BAD_HEADER, std::string("header refused: ") + c.what);
    }
    {
        std::string f = file;
        f.insert(f.find('\n'), " extra=1");
        Check(Parse(f, &r) == PARSE_BAD_HEADER, "header refused: a key after head=");
        std::string g = file;
        g.replace(g.find("save 2 "), 7, "save 3 ");
        Check(Parse(g, &r) == PARSE_NEWER_FORMAT, "a newer format: its keys are not read (refused as newer)");
        Header z = Sample();
        Check(CheckForCoop(true, PARSE_NEWER_FORMAT, z, Here()) == V_NEWER, "a newer format: refused as newer");
    }
    {
        std::string f = file;
        f.erase(f.find('\n'));
        Check(Parse(f, &r) == PARSE_BAD_HEADER, "header refused: no line end");
        Check(Parse(std::string(kTag) + std::string(600, '1') + "\n", &r) == PARSE_BAD_HEADER, "header refused: too long");
    }
    Check(FileName(21) == "coop_21.sgm" && FileName(1) == "coop_1.sgm", "one file per mission");
}

static void Versions()
{
    Check(VersionNewer("0.8.8", "0.8.7") && VersionNewer("0.10.0", "0.9.9") && VersionNewer("1", "0.9.9"), "newer versions");
    Check(!VersionNewer("0.8.7", "0.8.7") && !VersionNewer("0.8.6", "0.8.7") && !VersionNewer("0.8", "0.8.0"), "the same or older");
    Check(VersionNewer("0.8.7.1", "0.8.7") && !VersionNewer("0.8.7", "0.8.7.1"), "an extra part");
    Check(VersionNewer("0.8.12345678901", "0.8.999999998") && !VersionNewer("0.8.99999999999", "0.8.99999999998"),
          "parts past nine digits count as the largest (the same on every system)");
    Check(VersionOk("0.8.7") && !VersionOk("") && !VersionOk(".1") && !VersionOk("1.") && !VersionOk("1..2") && !VersionOk("1.a"),
          "a version is numbers and single dots");
}

static void Verdicts()
{
    const Header h = Sample();
    Here here;
    here.version = "0.8.7";
    here.campaign = 0;
    here.content = h.content;
    here.rules = h.rules;
    here.progress = h.progress;
    here.mission = h.mission;
    Check(CheckForCoop(true, PARSE_OK, h, here) == V_OK, "the host's own save of this campaign: loads");
    {
        Here m = here;
        m.mission ^= 1;
        Check(CheckForCoop(true, PARSE_OK, h, m) == V_OTHER_MISSION, "the mission's data changed since the save: refused");
        m.mission = 0;
        Check(CheckForCoop(true, PARSE_OK, h, m) == V_OTHER_MISSION, "the mission's data not known here: refused");
    }
    Check(CheckForCoop(false, PARSE_OK, h, here) == V_NOT_HOST, "a guest never loads one");
    Check(CheckForCoop(true, PARSE_NO_TAG, h, here) == V_SINGLE_IN_COOP, "a single-player save in co-op: refused");
    Check(CheckForCoop(true, PARSE_BAD_BODY, h, here) == V_DAMAGED && CheckForCoop(true, PARSE_BAD_HEADER, h, here) == V_DAMAGED,
          "a damaged one: refused");
    Header x = h;
    x.version = "0.8.8";
    Check(CheckForCoop(true, PARSE_OK, x, here) == V_NEWER, "from a newer version: refused");
    x.version = "0.8.6";
    Check(CheckForCoop(true, PARSE_OK, x, here) == V_OK, "from an older version: loads (the 1998 format is read as always)");
    x = h;
    x.format = kFormat + 1;
    Check(CheckForCoop(true, PARSE_OK, x, here) == V_NEWER, "a newer co-op save format: refused");
    x = h;
    x.campaign = 1;
    Check(CheckForCoop(true, PARSE_OK, x, here) == V_OTHER_CAMPAIGN, "another campaign's: refused");
    x = h;
    x.content ^= 1;
    Check(CheckForCoop(true, PARSE_OK, x, here) == V_OTHER_CONTENT, "other campaign data: refused");
    x = h;
    x.rules ^= 1;
    Check(CheckForCoop(true, PARSE_OK, x, here) == V_OTHER_RULES, "a changed rules digest: refused");
    x = h;
    x.progress ^= 1;
    Check(CheckForCoop(true, PARSE_OK, x, here) == V_PROGRESS, "the campaign moved on since: refused");
    Check(CheckForSingle(Compose(h, kBody)) == V_COOP_IN_SINGLE, "a co-op save in single player: refused");
    Check(CheckForSingle(kBody) == V_OK && CheckForSingle("") == V_OK, "a single-player save in single player: as always");
    Check(CheckForSingle("; UA co-op sav 2 version=0.8.7\n") == V_COOP_IN_SINGLE && CheckForSingle(";UA COOP save\n") == V_COOP_IN_SINGLE,
          "an edited or cut co-op marker is still refused in single player");
    Check(CheckForSingle("; a comment\n; coop gun 01010000 0 01010001 4000\n") == V_COOP_IN_SINGLE, "co-op records: refused in single player");
    Check(CheckForSingle(";------\nbegin_levelnum\n") == V_OK, "an ordinary comment line: a single-player save");
    for ( int v = 0; v < V_COUNT; v++ )
        Check(std::string(VerdictName(v)) != "?", "every verdict has a name");
}

static void List()
{
    std::vector<Entry> v = {{0, 0, V_SINGLE_IN_COOP}, {5, 100, V_OK}, {21, 300, V_OK}, {12, 300, V_OTHER_RULES}, {3, 200, V_OK}};
    Sort(&v);
    Check(v.size() == 5 && v[0].level == 12 && v[1].level == 21 && v[2].level == 3 && v[3].level == 5 && v[4].level == 0,
          "newest first (the same moment: the lower mission first), the single-player save last");
}

static void Offers()
{
    Header h;
    Parse(Compose(Sample(), kBody), &h);
    Offer o;
    o.id = OfferId(h);
    o.date = h.date;
    o.level = (uint16_t)h.level;
    Check(o.id != 0 && OfferValid(o) && OfferValid(Offer()), "an offer or none");
    Header later = Sample(), laterParsed;
    later.date++;
    Parse(Compose(later, kBody), &laterParsed);
    Check(OfferId(laterParsed) != o.id, "a newer save of the same mission is another offer");
    Header other;
    Parse(Compose(Sample(), kBody + "x\n"), &other);
    Check(OfferId(other) != o.id, "another body under the same header fields is another offer");
    Offer bad = o;
    bad.level = 0;
    Check(!OfferValid(bad), "an offer without a mission is refused");
    bad = Offer();
    bad.date = 5;
    Check(!OfferValid(bad), "no offer carries nothing else");
    Check(ResumeMayStart(o.id, o.id, 3, 3), "every guest ready on the manifest that carries it: the resume starts");
    Check(ResumeMayStart(o.id, o.id, 0, 0), "the host alone: the resume starts (friends may join it later)");
    Check(!ResumeMayStart(o.id, o.id, 3, 2), "a guest not ready: it waits");
    Check(!ResumeMayStart(o.id, o.id ^ 1, 1, 1), "READY on another offer: it waits");
    Check(!ResumeMayStart(0, 0, 1, 1), "no save chosen: no resume");
}

static void RecordsTest()
{
    Records r;
    r.guns = {{0x01010000, 0, 0x01010001, 4000}, {0x01010000, 3, 0x01010004, 1234}};
    r.targets = {{0x01010018, 2, 0x0601000d, 0, 0}, {0x0101001c, 2, 0x01010004, 2, 0x0601000a}};
    r.builds = {{10, 12, 3, 1, 4500, 12000}};
    r.sectors = {{237, 8, 0}, {38, 6, 1}};
    r.power = {0, 16, 32, 255};
    r.tech = {{12, 4, 2, 1}, {3, 7, 0, 1}};
    CoopSave::Stats st1;
    st1.owner = 1;
    st1.v[0] = 17; st1.v[4] = 4200;
    CoopSave::Stats st6;
    st6.owner = 6;
    st6.v[0] = 3;
    r.stats = {st1, st6};
    CoopSave::Layout lay;
    lay.index = 38; lay.model = 117; lay.building = 51;
    for ( int k = 0; k < 9; k++ )
        lay.health[k] = 10 * k;
    r.layouts = {lay};
    Header h = Sample();
    const std::string file = Compose(h, EncodeRecords(r) + kBody);
    Header back;
    Records got;
    Check(Parse(file, &back) == PARSE_OK && ParseRecords(file, &got), "records: a save with records reads back");
    Check(got.guns.size() == 2 && got.guns[1].mount == 3 && got.guns[1].id == 0x01010004 && got.guns[1].energy == 1234, "records: guns");
    Check(got.targets.size() == 2 && got.targets[1].prim == 0x01010004 && got.targets[1].secType == 2 && got.targets[1].sec == 0x0601000a,
          "records: targets (a gun mount, a station)");
    Check(got.builds.size() == 1 && got.builds[0].x == 10 && got.builds[0].time == 4500 && got.builds[0].total == 12000, "records: a construction");
    Check(got.sectors.size() == 2 && got.sectors[0].index == 237 && got.sectors[0].purpose == 8, "records: protected sectors");
    Check(got.power == r.power, "records: power");
    Check(got.tech.size() == 2 && got.tech[0].x == 12 && got.tech[1].x == 3, "records: the technology journal in its order");
    Check(got.stats.size() == 2 && got.stats[0].owner == 1 && got.stats[0].v[0] == 17 && got.stats[0].v[4] == 4200 && got.stats[1].owner == 6,
          "records: the faction totals");
    Check(got.layouts.size() == 1 && got.layouts[0].index == 38 && got.layouts[0].model == 117 && got.layouts[0].building == 51 &&
          got.layouts[0].health[8] == 80, "records: a protected sector's layout");
    Records none;
    Check(ParseRecords(Compose(h, EncodeRecords(none) + kBody), &got) && got.guns.empty() && got.power.empty(), "records: none of each");
    auto bad = [&](const std::string &from, const std::string &to, const char *what) {
        std::string body = EncodeRecords(r) + kBody;
        const size_t at = body.find(from);
        Check(at != std::string::npos, std::string("records case found: ") + what);
        body.replace(at, from.size(), to);
        Records x;
        Check(!ParseRecords(Compose(h, body), &x), std::string("records refused: ") + what);
    };
    bad("; coop end\n", "", "no end");
    bad("gun 01010000 3", "gun 01010000 64", "a mount past 63");
    bad("build 10 12 3 1", "build 10 12 3 9", "an owner past 7");
    bad("sector 237 8", "sector 237 9", "an unknown purpose");
    bad("power 4 0", "power 5 0", "a power count that does not fit");
    bad("tech 12 4 2 1\n", "tech 12 4 2 1\n; coop gun 01010000 0 01010001 4000\n", "a kind out of its order");
    bad("; coop sector 237", "; coop  sector 237", "two spaces");
    bad("; coop sector 237", "; coop field 237", "an unknown kind");
    bad("target 01010018 2", "target 01010018 7", "a target type past 6");
    bad("stats 6 3", "stats 1 3", "one faction's totals twice");
    bad("stats 6 3", "stats 8 3", "a faction past 7");
    bad("layout 38 117 51 0", "layout 38 256 51 0", "a layout model past 255");
    bad("layout 38 117 51 0 10 20 30 40 50 60 70 80\n", "layout 38 117 51 0 10 20 30 40 50 60 70\n", "a layout without nine health values");
    bad("stats 1 17", "layout 1 1 1 0 0 0 0 0 0 0 0 0\n; coop stats 1 17", "a layout before the totals");
}

int main()
{
    RecordsTest();
    Header_();
    Versions();
    Verdicts();
    List();
    Offers();
    printf("coop_save_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
