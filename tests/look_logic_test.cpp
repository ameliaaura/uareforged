// Look switch hint, compare screenshot composition and the Cinema list (src/look_logic.cpp).
// No game data, no SDL:
//   c++ -std=c++14 -Wall -Isrc tests/look_logic_test.cpp src/look_logic.cpp src/profile_patch.cpp -o /tmp/llt && /tmp/llt
#include "look_logic.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace LookLogic;

static int checks = 0, failures = 0;

#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static std::string TempPath(const char *name)
{
    const char *t = std::getenv("TMPDIR");
    if ( !t || !t[0] )
        t = std::getenv("TEMP");
    std::string dir = (t && t[0]) ? t : ".";
    if ( dir.back() != '/' && dir.back() != '\\' )
        dir += "/";
    return dir + name;
}

// one mission's hint: counted on its first frame on screen, never when it found no room (the profile keeps the show)
// the look key latch: a press from before a mission's entry is stale, a fresh one counts on any frame
static void TestLookPress()
{
    using LookLogic::LookKeyLatch;
    bool stale = false;
    {   // carried over: pressed on the last frame of the mission before, read after the next one was entered
        LookKeyLatch l;
        l.MissionEntered(1000, false);
        l.Key(1, 74000);
        l.MissionEntered(76500, false);
        l.MissionStarted();                        // the mission start work has run
        CHECK(l.Take(&stale) == 0 && stale);
        CHECK(l.Take() == 0);                      // taken once
    }
    {   // the same with Shift (compare screenshot)
        LookKeyLatch l;
        l.Key(2, 500);
        l.MissionEntered(900, false);
        l.MissionStarted();                        // the mission start work has run
        CHECK(l.Take(&stale) == 0 && stale);
    }
    {   // fresh F10 polled after the entry, read on the mission's first frame
        LookKeyLatch l;
        l.Key(1, 500);
        l.MissionEntered(900, false);
        l.Key(1, 905);
        l.MissionStarted();                        // the mission start work has run
        CHECK(l.Take(&stale) == 1 && !stale);
    }
    {   // fresh Shift+F10 at the very millisecond of the entry
        LookKeyLatch l;
        l.MissionEntered(900, false);
        l.Key(2, 900);
        l.MissionStarted();                        // the mission start work has run
        CHECK(l.Take(&stale) == 2 && !stale);
    }
    {   // a look switch's reload keeps a press made before it
        LookKeyLatch l;
        l.MissionEntered(100, false);
        l.Key(1, 2000);
        l.MissionEntered(2500, true);
        l.MissionStarted();                        // the mission start work has run
        CHECK(l.Take() == 1);
    }
    {   // tick wrap: entry just before the wrap, press just after
        LookKeyLatch l;
        l.MissionEntered(0xFFFFFF00u, false);
        l.Key(1, 0x20u);
        l.MissionStarted();                        // the mission start work has run
        CHECK(l.Take() == 1);
    }
    {   // nothing before any mission was entered
        LookKeyLatch l;
        l.Key(1, 5);
        CHECK(l.Take() == 1);
        CHECK(l.Take() == 0);
    }
}

// the order at a mission's entry: a fresh press waiting before the start work is kept, then handed out once
static void TestLookPressOrder()
{
    using LookLogic::LookKeyLatch;
    bool stale = true;
    {   // F10 pressed while the mission loads: not acted on in the frame before the start work, kept, then used
        LookKeyLatch l;
        l.MissionEntered(1000, false);
        l.Key(1, 1200);
        CHECK(l.Take(&stale) == 0 && !stale);      // frame 0: the start work has not run
        CHECK(l.press == 1);                       // still latched
        l.MissionStarted();
        CHECK(l.Take(&stale) == 1 && !stale);      // frame 1, after the start work
        CHECK(l.Take() == 0);
    }
    {   // Shift+F10 the same way: the compare begins only after the start (and its cleanup)
        LookKeyLatch l;
        l.MissionEntered(1000, false);
        l.Key(2, 1000);
        CHECK(l.Take() == 0);
        l.MissionStarted();
        CHECK(l.Take() == 2);
    }
    {   // carried over: still dropped, after the start work
        LookKeyLatch l;
        l.Key(1, 900);
        l.MissionEntered(1000, false);
        CHECK(l.Take(&stale) == 0 && !stale);      // kept until the start ...
        l.MissionStarted();
        CHECK(l.Take(&stale) == 0 && stale);       // ... then found stale
    }
    {   // a look switch's reload is not a new start: a press is handed out at once
        LookKeyLatch l;
        l.MissionEntered(1000, false);
        l.MissionStarted();
        l.MissionEntered(5000, true);
        l.Key(1, 5100);
        CHECK(l.Take() == 1);
    }
    {   // a press made after the start counts at once
        LookKeyLatch l;
        l.MissionEntered(1000, false);
        l.MissionStarted();
        l.Key(2, 3000);
        CHECK(l.Take() == 2);
    }
}

// the reload marker: taken by the reloaded mission, never left armed by a failed reload
static void TestReloadMark()
{
    using LookLogic::ReloadMark;
    using LookLogic::LookKeyLatch;
    {   // target load (or the second attempt) succeeds: the reloaded mission's start takes it once
        ReloadMark m;
        m.Arm();
        m.Arm();                                   // the second attempt arms again
        CHECK(m.Take());
        CHECK(!m.Take());
    }
    {   // both attempts fail: cleared, the next mission is a new start
        ReloadMark m;
        m.Arm();
        m.Arm();
        m.Clear();
        CHECK(!m.Take());
    }
    {   // the failed reload, then a stale press and an unrelated mission: the press is dropped
        ReloadMark m;
        LookKeyLatch l;
        l.MissionEntered(1000, false);
        m.Arm();
        l.MissionEntered(30000, m.armed);          // the reload attempts load the level (no new entry)
        m.Clear();                                 // no attempt loaded
        l.Key(1, 31000);                           // pressed in the menu after the lost mission
        l.MissionEntered(40000, m.armed);          // the next mission: a new entry
        bool stale = false;
        l.MissionStarted();                        // the mission start work has run
        CHECK(l.Take(&stale) == 0 && stale);
        CHECK(!m.Take());
    }
    {   // without the clear (the defect): the next mission would wrongly keep the stale press
        ReloadMark m;
        LookKeyLatch l;
        m.Arm();
        l.Key(1, 31000);
        l.MissionEntered(40000, m.armed);
        CHECK(l.Take() == 1);                      // shows why the marker must be cleared
    }
}

static void TestHintRun()
{
    Prefs p;
    // three missions where it never got on screen (big windows open the whole time): nothing counted
    for (int mission = 0; mission < 3; mission++)
    {
        CHECK(HintDue(p, true, true));
        HintRun r;
        HintStart(&r, 1000);
        int counted = 0;
        HintStep last = HINT_KEEP;
        for (uint32_t t = 1000; t <= 1000 + kHintWaitMs + 100 && r.due; t += 16)
        {
            if ( HintOnDraw(&r, false, t) == HINT_COUNT )
                counted++;
            last = HintOnFrame(&r, t);
        }
        CHECK(counted == 0 && last == HINT_GIVEUP && !r.due);
    }
    CHECK(p.hintShown == 0);
    // room after 5 s: counted once, at that moment, then on screen for its full 12 s
    {
        HintRun r;
        HintStart(&r, 0);
        int counted = 0;
        uint32_t countedAt = 0, hiddenAt = 0;
        for (uint32_t t = 0; t <= 40000 && r.due; t += 16)
        {
            if ( HintOnDraw(&r, t >= 5000, t) == HINT_COUNT )
            {
                counted++;
                countedAt = t;
                NoteHintShown(&p);
            }
            if ( HintOnFrame(&r, t) == HINT_HIDE )
                hiddenAt = t;
        }
        CHECK(counted == 1 && p.hintShown == 1);
        CHECK(countedAt >= 5000 && countedAt < 5016);
        CHECK(hiddenAt >= countedAt + kHintMs && hiddenAt < countedAt + kHintMs + 16);
    }
    // on screen at once, then a frame without room now and then: still one count, 12 s from the first frame
    {
        HintRun r;
        HintStart(&r, 0);
        int counted = 0;
        uint32_t hiddenAt = 0;
        for (uint32_t t = 0; t <= 20000 && r.due; t += 16)
        {
            counted += HintOnDraw(&r, (t / 16) % 7 != 3, t) == HINT_COUNT;
            if ( HintOnFrame(&r, t) == HINT_HIDE )
                hiddenAt = t;
        }
        CHECK(counted == 1 && hiddenAt >= kHintMs && hiddenAt < kHintMs + 16);
    }
    // not due: nothing happens
    {
        HintRun r;
        CHECK(HintOnDraw(&r, true, 5) == HINT_KEEP && HintOnFrame(&r, 99999) == HINT_KEEP);
    }
}

static void TestPrefsAndHint()
{
    // defaults: hint on, never shown
    Prefs p;
    CHECK(p.hintOn && p.hintShown == 0 && p.seen.empty());

    // shown at most kHintMaxShows times, then never; only in the Reforged look, only where it can switch
    int shown = 0;
    for (int mission = 0; mission < 10; mission++)
        if ( HintDue(p, true, true) )
        {
            NoteHintShown(&p);
            shown++;
        }
    CHECK(shown == kHintMaxShows);
    Prefs q;
    CHECK(!HintDue(q, false, true)); // multiplayer / VR / no pack
    CHECK(!HintDue(q, true, false)); // already in the 1998 look
    q.hintOn = false;
    CHECK(!HintDue(q, true, true));  // turned off

    // persistence: the counter, the switch and the watched videos survive a save + load
    const std::string path = TempPath("look_logic_test_look.txt");
    std::remove(path.c_str());
    Prefs none;
    CHECK(!LoadPrefs(path, &none) && none.hintOn && none.hintShown == 0);
    Prefs a;
    NoteHintShown(&a);
    NoteHintShown(&a);
    a.hintOn = false;
    CHECK(MarkSeen(&a, "win"));
    CHECK(!MarkSeen(&a, "win")); // once
    CHECK(MarkSeen(&a, MovieKey("mov:lose.mpg")));
    CHECK(SavePrefs(path, a));
    Prefs b;
    CHECK(LoadPrefs(path, &b));
    CHECK(b.hintShown == 2 && !b.hintOn);
    CHECK(Seen(b, "win") && Seen(b, "lose") && !Seen(b, "intro") && b.seen.size() == 2);
    // a later start goes on counting from the file (3rd start shows it, 4th does not)
    CHECK(HintDue(Prefs(b), true, true) == false); // off
    b.hintOn = true;
    CHECK(HintDue(b, true, true));
    NoteHintShown(&b);
    CHECK(SavePrefs(path, b));
    Prefs c;
    CHECK(LoadPrefs(path, &c) && c.hintShown == 3 && !HintDue(c, true, true));
    std::remove(path.c_str());
    // the .tmp file never stays behind
    FILE *t = std::fopen((path + ".tmp").c_str(), "rb");
    CHECK(t == nullptr);
    if ( t )
        std::fclose(t);

    // hand-edited / damaged files: unknown lines ignored, bad numbers = default, comments
    Prefs d;
    ParsePrefs("; comment\r\nHINT = OFF\r\nhint_shown = banana\r\nseen = Win.MPG, ,DATA/MOV/tut1.mpg ; x\r\nfoo = 1\r\n", &d);
    CHECK(!d.hintOn && d.hintShown == 0);
    CHECK(Seen(d, "win") && Seen(d, "tut1") && d.seen.size() == 2);
    Prefs e;
    ParsePrefs("hint_shown = -4\nhint = on\n", &e);
    CHECK(e.hintOn && e.hintShown == 0);
    // round trip of the text form
    Prefs f;
    ParsePrefs(SerializePrefs(d), &f);
    CHECK(f.hintOn == d.hintOn && f.hintShown == d.hintShown && f.seen == d.seen);

    CHECK(MovieKey("mov:intro.mpg") == "intro");
    CHECK(MovieKey("DATA\\MOV\\Black.MPG") == "black");
    CHECK(MovieKey("hd-fmv/kyt-43.mkv") == "kyt-43");
    CHECK(MovieKey("") == "");
}

static std::vector<uint8_t> Solid(int w, int h, uint8_t r, uint8_t g, uint8_t b)
{
    std::vector<uint8_t> v((size_t)w * h * 3);
    for (size_t i = 0; i < v.size(); i += 3)
    {
        v[i] = r;
        v[i + 1] = g;
        v[i + 2] = b;
    }
    return v;
}

static const uint8_t *Px(const std::vector<uint8_t> &img, int W, int x, int y)
{
    return img.data() + ((size_t)y * W + x) * 3;
}

static void TestCompose()
{
    const int w = 320, h = 200;
    std::vector<uint8_t> L = Solid(w, h, 200, 10, 10), R = Solid(w, h, 10, 10, 200);
    // a marker pixel in each frame: must land at the same place in its half
    L[((size_t)20 * w + 30) * 3 + 1] = 255;
    R[((size_t)20 * w + 30) * 3 + 1] = 254;
    std::vector<uint8_t> out;
    int W = 0, H = 0;
    CHECK(ComposeSideBySide(L.data(), R.data(), w, h, "1998", "Reforged", &out, &W, &H));
    const int gap = CompareGap(h);
    CHECK(W == 2 * w + gap && H == h && out.size() == (size_t)W * H * 3);
    // halves: left frame left, right frame right, untouched away from the labels
    CHECK(Px(out, W, 5, 5)[0] == 200 && Px(out, W, 5, 5)[2] == 10);
    CHECK(Px(out, W, w + gap + 5, 5)[2] == 200 && Px(out, W, w + gap + 5, 5)[0] == 10);
    CHECK(Px(out, W, 30, 20)[1] == 255);
    CHECK(Px(out, W, w + gap + 30, 20)[1] == 254);
    // the divider is dark grey
    CHECK(Px(out, W, w, h / 2)[0] == 24 && Px(out, W, w + gap - 1, h / 2)[2] == 24);
    // labels: lower left of each half, dark box with light letters
    const int s = LabelScale(h), margin = 4 * s, ly = h - margin - LabelHeight(s);
    CHECK(s == 1);
    bool lightLeft = false, lightRight = false, boxDark = true;
    for (int y = ly; y < ly + LabelHeight(s); y++)
        for (int x = margin; x < margin + LabelWidth("1998", s); x++)
        {
            const uint8_t *p = Px(out, W, x, y);
            lightLeft = lightLeft || (p[0] > 230 && p[1] > 220);
            boxDark = boxDark && (p[0] <= 236 && (p[0] > 200 ? p[1] > 200 : p[0] < 70)); // box or letter, never raw red
        }
    for (int y = ly; y < ly + LabelHeight(s); y++)
        for (int x = w + gap + margin; x < w + gap + margin + LabelWidth("REFORGED", s); x++)
            lightRight = lightRight || (Px(out, W, x, y)[2] > 210 && Px(out, W, x, y)[0] > 230);
    CHECK(lightLeft && lightRight && boxDark);
    // label width follows the text; unknown characters are skipped, not drawn as boxes
    CHECK(LabelWidth("1998", 1) == (4 * 6 - 1 + 6));
    CHECK(LabelWidth("1998", 2) == 2 * LabelWidth("1998", 1));
    CHECK(LabelWidth("\x01\x02", 1) == 0);
    CHECK(LabelWidth("REFORGED", 1) == LabelWidth("reforged", 1));
    // 1080p / 4K frames get bigger letters
    CHECK(LabelScale(1080) == 2 && LabelScale(2160) == 4 && LabelScale(480) == 1);
    // bad input
    CHECK(!ComposeSideBySide(nullptr, R.data(), w, h, "a", "b", &out, &W, &H));
    CHECK(!ComposeSideBySide(L.data(), R.data(), 0, h, "a", "b", &out, &W, &H));
    // labels clip at the image edge (no write outside the buffer)
    std::vector<uint8_t> tiny = Solid(8, 8, 0, 0, 0);
    DrawLabel(tiny.data(), 8, 8, 5, 5, "REFORGED", 3);
    DrawLabel(tiny.data(), 8, 8, -40, -40, "1998", 3);
    CHECK(tiny.size() == 8 * 8 * 3);
}

static void TestCinema()
{
    // the movie keywords as the shipped level files write them (tabs, comments, other keys)
    const LevelMovies l01 = ParseLevelMovies("begin_level\r\n    title_default = Training\r\n    movie\t= mov:tut3.mpg ; trn\r\nend\r\n");
    CHECK(l01.movie == "mov:tut3.mpg" && l01.win.empty() && l01.lose.empty());
    const LevelMovies l15 = ParseLevelMovies(";---- win / lose movie keywords\n    win_movie = mov:win.mpg\n    lose_movie = mov:lose.mpg\n");
    CHECK(l15.win == "mov:win.mpg" && l15.lose == "mov:lose.mpg" && l15.movie.empty());
    CHECK(ParseLevelMovies("movie =\n").movie.empty());
    CHECK(ParseLevelMovies("moviefoo = x\n").movie.empty());

    Sources s;
    s.intro = "mov:intro.mpg";
    s.contact[2] = "mov:sulg.mpg";
    s.contact[3] = "mov:myk.mpg";
    s.contact[4] = "mov:taer.mpg";
    s.contact[5] = "mov:black.mpg";
    s.contact[6] = "mov:kyt.mpg";
    Sources::Level a, b, c, fin, plain;
    a.id = 1;  a.m.movie = "mov:tut3.mpg";
    b.id = 25; b.m.movie = "mov:tut1.mpg";
    c.id = 26; c.m.movie = "mov:tut2.mpg";
    fin.id = 15; fin.m.win = "mov:win.mpg"; fin.m.lose = "mov:lose.mpg";
    plain.id = 2;
    s.levels = {a, fin, b, plain, c};

    // a new player: everything the game shows unasked, no ending yet
    Prefs fresh;
    std::vector<Entry> v = BuildCinema(s, fresh);
    CHECK(v.size() == 11);
    std::string order;
    for (const Entry &e : v)
        order += e.key + (e.unlocked ? "+" : "-") + " ";
    CHECK(order == "intro+ tut1+ tut2+ tut3+ sulg+ myk+ taer+ black+ kyt+ win- lose- ");
    CHECK(v[1].kind == KIND_BRIEFING && v[1].level == 25);
    CHECK(v[4].kind == KIND_CONTACT && v[4].owner == 2 && v[8].owner == 6);
    CHECK(v[9].kind == KIND_WIN && v[9].level == 15 && v[10].kind == KIND_LOSE);

    // won the last mission (profile) -> victory unlocked; the defeat only once watched
    s.levels[1].completed = true;
    v = BuildCinema(s, fresh);
    CHECK(v[9].unlocked && !v[10].unlocked);
    Prefs watched;
    MarkSeen(&watched, "lose");
    v = BuildCinema(s, watched);
    CHECK(v[9].unlocked && v[10].unlocked);
    s.levels[1].completed = false;
    v = BuildCinema(s, watched);
    CHECK(!v[9].unlocked && v[10].unlocked); // another profile: watched the defeat only

    // a file listed twice shows once; missing files are skipped
    Sources d;
    d.intro = "mov:intro.mpg";
    d.intro2 = "mov:INTRO.MPG";
    Sources::Level dup;
    dup.id = 3;
    dup.m.movie = "mov:intro.mpg";
    d.levels = {dup};
    v = BuildCinema(d, fresh);
    CHECK(v.size() == 1 && v[0].kind == KIND_INTRO);
    // world.ini endings (win_extro / lose_extro) count as endings too
    Sources w;
    w.winExtro = "mov:end1.mpg";
    Prefs sw;
    MarkSeen(&sw, "end1");
    v = BuildCinema(w, sw);
    CHECK(v.size() == 1 && v[0].kind == KIND_WIN && v[0].unlocked);
    CHECK(BuildCinema(Sources(), fresh).empty());
}

static void TestReadback()
{
    // a 1002-pixel-wide frame: 3006 bytes of RGB per row, GL pads rows to 3008 at pack alignment 4
    const int w = 1002, h = 3;
    for (size_t stride : {(size_t)3006, (size_t)3008})
    {
        std::vector<uint8_t> src(stride * h, 0xEE); // padding bytes = 0xEE
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                uint8_t *p = src.data() + (size_t)y * stride + (size_t)x * 3;
                p[0] = (uint8_t)y;              // bottom-up row index
                p[1] = (uint8_t)(x & 0xFF);
                p[2] = (uint8_t)(x >> 8);
            }
        std::vector<uint8_t> dst;
        CHECK(FlipRows(src.data(), w, h, stride, &dst));
        CHECK(dst.size() == (size_t)w * h * 3);
        bool ok = true;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                const uint8_t *p = dst.data() + ((size_t)y * w + x) * 3;
                ok = ok && p[0] == (uint8_t)(h - 1 - y) && p[1] == (uint8_t)(x & 0xFF) && p[2] == (uint8_t)(x >> 8);
            }
        CHECK(ok); // no padding byte (0xEE) leaked in, rows flipped, last pixel of each row intact
    }
    std::vector<uint8_t> dst;
    uint8_t one[3] = {1, 2, 3};
    CHECK(!FlipRows(one, 2, 1, 3, &dst)); // stride shorter than a row
    CHECK(!FlipRows(nullptr, 1, 1, 3, &dst));
}

static void TestSnapshot()
{
    const std::string body = "\nbegin_levelnum\n    levelnum = 7\nend\n\nbegin_robo 56\n    energy = 1\nend\n";
    CHECK(SnapshotTextValid(body + "\n; look-snapshot-end 7\n", 7));
    CHECK(SnapshotTextValid(body + "\r\n; look-snapshot-end 7\r\n\r\n", 7));
    CHECK(!SnapshotTextValid(body, 7));                                   // cut short (no end marker)
    CHECK(!SnapshotTextValid(body + "\n; look-snapshot-end 8\n", 7));     // another mission's marker
    CHECK(!SnapshotTextValid(body.substr(0, 20) + "\n; look-snapshot-end 7\n", 7)); // marker but no level block
    CHECK(!SnapshotTextValid("\nbegin_levelnum\n    levelnum = 9\nend\n; look-snapshot-end 7\n", 7));
    CHECK(!SnapshotTextValid("", 7));

    Ext e;
    e.level = 7;
    ExtBuild b;
    b.x = 12; b.y = 30; b.time = 1450; b.endTime = 3000; b.owner = 1; b.buildId = 18;
    e.builds.push_back(b);
    ExtRobo r;
    r.ident = 65537; r.reloadPS = 14;
    e.robos.push_back(r);
    ExtUnit t;
    t.key = "g65537.2"; t.owner = 1; t.type = 9; t.weaponAge = 340; t.mgunAge = 75; t.salve = 2; t.gunFire = 60; t.gunDownAge = 512;
    e.units.push_back(t);
    ExtMissile m;
    m.weapon = 41; m.launcher = "g65537.2"; m.launcherOwner = 1; m.launcherType = 9; m.owner = 1;
    m.pos[0] = 1234.5f; m.pos[1] = -310.25f; m.pos[2] = -2201.125f;
    m.dir[0] = 0.6f; m.dir[1] = -0.1f; m.dir[2] = 0.79372f; m.speed = 412.75f;
    m.rot[4] = 0.5f; m.energy = 9000; m.life = 3120; m.drive = -16; m.delay = 0; m.flags = 2;
    m.startHeight = -305.5f; m.type = 1; m.drag = 10.0f; m.dragStatic = 10.0f; // burnt out: a bomb with drag 10
    m.tgtType = 2; m.tgt = "u65544"; m.tgtOwner = 6; m.tgtBactType = 2; m.tgtPos[0] = 1300; m.tgtPos[2] = -2100;
    m.tgtDir[0] = 0.25f;
    e.missiles.push_back(m);
    const std::string text = SerializeExt(e);
    Ext f;
    CHECK(ParseExt(text, &f));
    CHECK(f.level == 7 && f.builds.size() == 1 && f.robos.size() == 1 && f.missiles.size() == 1 && f.units.size() == 1);
    CHECK(f.builds[0].x == 12 && f.builds[0].time == 1450 && f.builds[0].endTime == 3000 && f.builds[0].buildId == 18);
    CHECK(f.robos[0].ident == 65537 && f.robos[0].reloadPS == 14);
    const ExtUnit &tu = f.units[0];
    CHECK(tu.key == "g65537.2" && tu.weaponAge == 340 && tu.mgunAge == 75 && tu.salve == 2 && tu.gunFire == 60 && tu.gunDownAge == 512);
    const ExtMissile &n = f.missiles[0];
    CHECK(n.weapon == 41 && n.launcher == "g65537.2" && n.launcherType == 9 && n.owner == 1 && n.energy == 9000 && n.life == 3120);
    CHECK(n.drive == -16 && n.flags == 2 && n.type == 1 && n.drag == 10.0f && n.dragStatic == 10.0f);
    CHECK(n.pos[0] == m.pos[0] && n.pos[1] == m.pos[1] && n.pos[2] == m.pos[2] && n.speed == m.speed); // exact (%.9g)
    CHECK(n.dir[2] == m.dir[2] && n.rot[4] == 0.5f && n.startHeight == m.startHeight && n.tgtDir[0] == 0.25f);
    CHECK(n.tgt == "u65544" && n.tgtType == 2 && n.tgtOwner == 6 && n.tgtBactType == 2);
    ExtMissile none = m;
    none.launcher = ""; none.tgt = "";
    Ext g = e;
    g.missiles = {none};
    CHECK(ParseExt(SerializeExt(g), &f) && f.missiles[0].launcher == "-" && f.missiles[0].tgt == "-");
    // incomplete or damaged sidecars are refused (and an older sidecar format is not read as the current one)
    CHECK(!ParseExt(text.substr(0, text.size() - 6), &f));
    CHECK(!ParseExt(text.substr(0, text.rfind("end")), &f));
    std::string bad = text;
    bad.replace(bad.find("missile 41"), 10, "missile x1");
    CHECK(!ParseExt(bad, &f));
    CHECK(!ParseExt("ua-look-ext 2\nlevel 7\nend 8\n", &f));
    CHECK(!ParseExt("ua-look-ext 1\nlevel 7\nend 7\n", &f));
    CHECK(ParseExt("ua-look-ext 2\nlevel 7\nend 7\n", &f) && f.missiles.empty());

    // round-trip comparison: every field counts
    WorldState s1;
    StateUnit u;
    u.key = "u65537"; u.owner = 1; u.status = 1; u.energy = 300000; u.pos[0] = 10.004f; u.pos[2] = -20.0f;
    u.timing = t;
    u.timing.key = "u65537";
    s1.units.push_back(u);
    s1.missiles.push_back(m);
    s1.builds.push_back(b);
    s1.cellOwners = {0, 1, 1, 6};
    WorldState s2 = s1;
    s2.units[0].pos[0] = 10.0f; // the save's 2 decimals
    CHECK(CompareStates(s1, s2, 0.01f).empty());
    WorldState s3 = s1;
    s3.missiles.clear();       // the old defect: missiles gone after a switch
    CHECK(CompareStates(s1, s3, 0.01f) == "missiles 1 -> 0");
    WorldState s4 = s1;
    s4.builds.clear();         // construction queue lost
    CHECK(CompareStates(s1, s4, 0.01f) == "constructions 1 -> 0");
    WorldState s5 = s1;
    s5.units[0].energy = 1;
    CHECK(!CompareStates(s1, s5, 0.01f).empty());
    // review case: a burnt-out missile back under thrust, its drag reset, its launcher or target rebound
    WorldState m1 = s1;
    m1.missiles[0].type = 3; m1.missiles[0].drag = 0.5f;
    CHECK(CompareStates(s1, m1, 0.01f).compare(0, 15, "missile changed") == 0);
    WorldState m2 = s1;
    m2.missiles[0].launcher = "g65537.0";
    CHECK(!CompareStates(s1, m2, 0.01f).empty());
    WorldState m3 = s1;
    m3.missiles[0].tgt = "u65599";
    CHECK(!CompareStates(s1, m3, 0.01f).empty());
    WorldState m4 = s1;
    m4.missiles[0].delay = 5;
    CHECK(!CompareStates(s1, m4, 0.01f).empty());
    // weapon cooldown / salvo reset by a load
    WorldState c1 = s1;
    c1.units[0].timing.weaponAge = kNeverFired; c1.units[0].timing.salve = 0;
    CHECK(CompareStates(s1, c1, 0.01f).compare(0, 12, "unit timing:") == 0);
    WorldState c2 = s1;
    c2.units[0].timing.gunFire = 0;
    CHECK(!CompareStates(s1, c2, 0.01f).empty());
    WorldState w1 = s1, w2 = s1;  // a wreck: the loader resets its energy to -10000
    w1.units[0].status = 2; w1.units[0].energy = -10498;
    w2.units[0].status = 2; w2.units[0].energy = -10000;
    CHECK(CompareStates(w1, w2, 0.01f).empty());
    w2.units[0].energy = 5;   // but never alive-looking energy
    CHECK(!CompareStates(w1, w2, 0.01f).empty());
    WorldState s6 = s1;
    s6.cellOwners[2] = 6;
    CHECK(CompareStates(s1, s6, 0.01f) == "sector owners changed");
    WorldState m5 = s1;          // a unit target's position: re-taken from the unit each frame, not compared
    m5.missiles[0].tgtPos[0] += 50.0f;
    CHECK(CompareStates(s1, m5, 0.01f).empty());
    WorldState m6 = s1;          // a cell target's position is compared
    m6.missiles[0].tgtType = 1; WorldState m7 = m6; m7.missiles[0].tgtPos[0] += 50.0f;
    CHECK(!CompareStates(m6, m7, 0.01f).empty());
    CHECK(DescribeMissile(m).find("type 1 drag 10.00/10.00") != std::string::npos);
    CHECK(DescribeTiming(t).find("weapon age 340 ms") != std::string::npos);
}

static void TestPictures()
{
    const std::string home = "/home/player";
    CHECK(PicturesFromUserDirs("# comment\nXDG_DESKTOP_DIR=\"$HOME/Desktop\"\nXDG_PICTURES_DIR=\"$HOME/Bilder\"\n", home) == "/home/player/Bilder");
    CHECK(PicturesFromUserDirs("XDG_PICTURES_DIR=\"/data/pics\"\n", home) == "/data/pics");
    CHECK(PicturesFromUserDirs("XDG_PICTURES_DIR=\"$HOME/\"\n", home).empty()); // = not set
    CHECK(PicturesFromUserDirs("XDG_MUSIC_DIR=\"$HOME/Music\"\n", home).empty());
    CHECK(PicturesFromUserDirs("", home).empty());

    // the prefs file is replaced atomically: a failed write leaves the old one as it was
    Prefs p;
    p.hintShown = 2;
    CHECK(!SavePrefs(TempPath("no_such_dir_look_logic/look.txt"), p));
    const std::string path = TempPath("look_logic_test_atomic.txt");
    CHECK(SavePrefs(path, p));
    Prefs q;
    q.hintShown = 3;
    CHECK(SavePrefs(path, q));
    Prefs r;
    CHECK(LoadPrefs(path, &r) && r.hintShown == 3);
    std::remove(path.c_str());
}

static void TestShortPath()
{
    CHECK(ShortPath("/home/player/Pictures/UA Reforged", "/", "compare_0001.png", 120) == "/home/player/Pictures/UA Reforged/compare_0001.png");
    const std::string dir = "C:\\Users\\Somebody With A Long Name\\OneDrive - Some Company Name Ltd\\Pictures\\Screenshots\\Games\\UA Reforged";
    const std::string r = ShortPath(dir, "\\", "compare_0123.png", 60);
    CHECK(r.size() <= 60);
    CHECK(r.size() >= 16 + 1 + 16 && r.compare(r.size() - 16, 16, "compare_0123.png") == 0); // the file name whole, at the end
    CHECK(r.find("...") != std::string::npos && r.compare(0, 3, "C:\\") == 0);              // the folder's start kept
    CHECK(ShortPath(dir, "\\", "compare_0123.png", 10) == "...\\compare_0123.png");          // no room: the name only
    // never cut inside a UTF-8 character
    const std::string u = "/home/\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9/Bilder/UA Reforged";
    for (size_t m = 20; m < 60; m++)
    {
        const std::string s = ShortPath(u, "/", "compare_0001.png", m);
        bool ok = s.size() <= std::max(m, (size_t)20);
        for (size_t i = 0; i + 1 < s.size(); i++)
            if ( (unsigned char)s[i] == 0xC3 && ((unsigned char)s[i + 1] & 0xC0) != 0x80 )
                ok = false;
        if ( !s.empty() && (unsigned char)s[0] >= 0x80 && ((unsigned char)s[0] & 0xC0) == 0x80 )
            ok = false;
        CHECK(ok);
    }
}

static void TestWinTip()
{
    WinTipContext c;
    c.won = c.desktop = c.packPresent = c.keyFree = true;

    // once per profile: due until the profile's file says it was shown; recorded for a real player
    CHECK(WinTipDue(false, c));
    CHECK(!WinTipDue(true, c));
    CHECK(WinTipRecord(c));

    // only after a won single-player mission, on the desktop, with the pack, F10 free
    WinTipContext x = c;
    x.won = false;                CHECK(!WinTipDue(false, x));
    x = c; x.desktop = false;     CHECK(!WinTipDue(false, x));
    x = c; x.packPresent = false; CHECK(!WinTipDue(false, x));
    x = c; x.netGame = true;      CHECK(!WinTipDue(false, x));
    x = c; x.keyFree = false;     CHECK(!WinTipDue(false, x));

    // a harness / scripted run: never shown, never recorded; a forced preview is shown but never recorded
    x = c; x.harness = true;      CHECK(!WinTipDue(false, x)); CHECK(!WinTipRecord(x));
    x.forced = true;              CHECK(WinTipDue(false, x));  CHECK(!WinTipRecord(x));
    CHECK(!WinTipDue(true, x));   // a profile that saw it: not even the preview

    // the profile file
    CHECK(std::string(WinTipFileName()) == "wintip.txt");
    CHECK(WinTipFileSeen(WinTipFileText()));
    CHECK(WinTipFileSeen("win_tip=SHOWN"));
    CHECK(!WinTipFileSeen(""));
    CHECK(!WinTipFileSeen("; win_tip = shown\n"));
    CHECK(!WinTipFileSeen("win_tip = no\nother = shown\n"));

    // look.txt no longer carries anything about the tip (it is per profile now): the rest round-trips
    Prefs p;
    p.hintOn = false;
    p.hintShown = 2;
    Prefs back;
    ParsePrefs(SerializePrefs(p) + "win_tip = Player\n", &back);
    CHECK(back.hintOn == p.hintOn && back.hintShown == p.hintShown && back.seen == p.seen);
    CHECK(SerializePrefs(back).find("win_tip") == std::string::npos);
}

// The mission kept across a restart: the practice-replay flags come back as they were (a won mission replayed from
// the start must not turn into a campaign run after RESTART NOW)
static void TestResumeInfo()
{
    ResumeInfo r;
    r.user = "SDU7";
    r.level = 12;
    r.practice = true;
    r.offerReplay = false;
    r.wonState = false;
    ResumeInfo b;
    CHECK(ParseResume(SerializeResume(r), &b));
    CHECK(b.user == "SDU7" && b.level == 12 && b.practice && !b.wonState && !b.offerReplay);
    r.practice = false;
    r.wonState = r.offerReplay = true;
    r.user = "Player One";
    CHECK(ParseResume(SerializeResume(r), &b) && b.user == "Player One" && !b.practice && b.wonState && b.offerReplay);
    // a record from before the flags existed (or with Windows line ends): flags off, still usable
    CHECK(ParseResume("user = SDU7\r\nlevel = 2\r\n", &b) && b.level == 2 && !b.practice);
    CHECK(!ParseResume("level = 2\n", &b) && !ParseResume("user = x\n", &b) && !ParseResume("", &b));
}

int main()
{
    TestWinTip();
    TestShortPath();
    TestResumeInfo();
    TestReadback();
    TestSnapshot();
    TestPictures();
    TestPrefsAndHint();
    TestHintRun();
    TestLookPress();
    TestReloadMark();
    TestLookPressOrder();
    TestCompose();
    TestCinema();
    std::printf("look_logic_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
