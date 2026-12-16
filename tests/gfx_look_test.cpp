// Graphics LOOK + QUALITY (src/gfx_look.cpp) and the settings that use them (src/gfxsettings.cpp built with
// GFX_SETTINGS_TEST: the engine calls are stubbed). No game data, no SDL:
//   c++ -std=c++14 -Wall -DGFX_SETTINGS_TEST -Isrc tests/gfx_look_test.cpp src/gfx_look.cpp src/gfxsettings.cpp \
//       src/save_safety.cpp -o /tmp/glt && (cd /tmp && ./glt)
// Run in a temporary folder: the earlier-player cases create and remove SAVE/<profile>/ there.
// With a path argument (tests/gfx_legacy_roundtrip.sh): also the round trip through the released 0.8.5 writer.
#include "gfx_look.h"
#include "gfxsettings.h"
#include "save_safety.h"
#include "render_scale.h"

#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <stdlib.h>
static void SetEnv(const char *k, const char *v) { _putenv_s(k, v ? v : ""); }
#else
static void SetEnv(const char *k, const char *v)
{
    if ( v )
        setenv(k, v, 1);
    else
        unsetenv(k);
}
#endif

namespace GfxSettings { void TestBench(const std::vector<float> &ms); }

using namespace GfxLook;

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

static const std::string kFile = TempPath("gfx_look_test_gfx.txt");
static const std::string kMarker = TempPath("gfx_look_test_gfx.bench");
static const std::string kSide = TempPath("gfx_look_test_gfx-look.txt");
static const std::string kPackDir = TempPath("gfx_look_test_pack");

static void WriteFile(const std::string &path, const std::string &text)
{
    FILE *f = std::fopen(path.c_str(), "w");
    if ( f )
    {
        std::fputs(text.c_str(), f);
        std::fclose(f);
    }
}

static std::string ReadFile(const std::string &path)
{
    std::string r;
    FILE *f = std::fopen(path.c_str(), "r");
    if ( !f )
        return r;
    char buf[1024];
    size_t n;
    while ( (n = std::fread(buf, 1, sizeof(buf), f)) > 0 )
        r.append(buf, n);
    std::fclose(f);
    return r;
}

static bool Has(const std::string &text, const char *line)
{
    return text.find(line) != std::string::npos;
}

static const char *kEnv[] = {"UA_GFX_PRESET", "UA_GFX_DEFAULT", "UA_GFX_BENCH", "UA_GFX_LOOK", "UA_GFX_QUALITY",
                             "UA_LOOK_CHOICE", "UA_AUTOSTART_LEVEL", "UA_WINDOW_HIDDEN", "UA_GFX_UI", "UA_GFX_UISTYLE",
                             "UA_GFX_SHADOWS", "UA_GFX_HDMODELS", "UA_HDMODELS_DIR", "UA_RENDER_V2", "UA_FX",
                             "UA_SHOW_OPTIONS", "UA_VR", "UA_LOOK_AT", "UA_FIRST_SETUP", "UA_GFX_RSCALE"};

// A clean start: no env knobs, the given file (or none), the pack present or not, a player (not a harness)
// unless harness = true.
static void Start(const char *fileText, bool pack, bool harness = false)
{
    for (const char *k : kEnv)
        SetEnv(k, nullptr);
    SetEnv("UA_GFX_FILE", kFile.c_str());
    std::remove(kFile.c_str());
    std::remove(kMarker.c_str());
    std::remove(kSide.c_str());
    SaveSafety::SetTestFault(SaveSafety::TF_NONE);
    if ( fileText )
        WriteFile(kFile, fileText);
    SetEnv("UA_HDMODELS_DIR", pack ? kPackDir.c_str() : (kPackDir + "_missing").c_str());
    if ( harness )
        SetEnv("UA_WINDOW_HIDDEN", "1");
    GfxSettings::ResetForTest();
}

static int Lv(const char *name) { return gfxLevel(name, 0); }

static void TestMapping()
{
    CHECK(PresetFor(LOOK_1998, P_LOW) == P_ORIGINAL);
    CHECK(PresetFor(LOOK_1998, P_ULTRA) == P_ORIGINAL);
    CHECK(PresetFor(LOOK_1998, QUALITY_UNSET) == P_ORIGINAL);
    for (int q = P_LOW; q <= P_ULTRA; q++)
        CHECK(PresetFor(LOOK_REFORGED, q) == q);
    CHECK(PresetFor(LOOK_REFORGED, QUALITY_UNSET) == P_HIGH);
    CHECK(PresetFor(LOOK_UNSET, P_MEDIUM) == P_MEDIUM);    // not chosen yet = REFORGED (the caller resolves unset)
    CHECK(UiFor(LOOK_1998, P_ULTRA) == 0 && UiStyleFor(LOOK_1998) == 0);
    CHECK(UiFor(LOOK_REFORGED, P_LOW) == 2 && UiFor(LOOK_REFORGED, P_HIGH) == 2 && UiFor(LOOK_REFORGED, QUALITY_UNSET) == 2);
    CHECK(UiFor(LOOK_REFORGED, P_ULTRA) == 3 && UiStyleFor(LOOK_REFORGED) == 1);
    CHECK(NextQuality(P_LOW) == P_MEDIUM && NextQuality(P_ULTRA) == P_LOW && NextQuality(QUALITY_UNSET) == P_LOW);
    bool ask = false;
    CHECK(ParseLook("1998", &ask) == LOOK_1998 && !ask);
    CHECK(ParseLook("Reforged", &ask) == LOOK_REFORGED);
    CHECK(ParseLook("ask", &ask) == LOOK_UNSET && ask);
    CHECK(ParseLook("junk", &ask) == LOOK_UNSET && !ask);
    CHECK(ParseQuality("ULTRA") == P_ULTRA && ParseQuality("original") == QUALITY_UNSET);
    for (int q = P_LOW; q <= P_ULTRA; q++)
        CHECK(ParseQuality(QualityKey(q)) == q);
}

static void TestMigratePure()
{
    // every older preset value
    FileState f;
    f.preset = P_ORIGINAL;
    Settings s = Migrate(f);
    CHECK(s.lookMode && s.look == LOOK_1998 && s.quality == QUALITY_UNSET && !s.choicePending && s.preset == P_ORIGINAL);
    f.bench = "level 75 mean 30.1 ms p50 29.0 p90 41.2 over 800 frames at high 1920x1080 -> original";
    s = Migrate(f);
    CHECK(s.look == LOOK_1998 && s.quality == P_LOW && s.preset == P_ORIGINAL); // old "nothing fits": quality Low, look kept
    f.bench = "level 75 mean 9.1 ms p50 9.0 p90 11.2 over 800 frames at high 1920x1080 -> medium";
    s = Migrate(f);
    CHECK(s.look == LOOK_1998 && s.quality == P_MEDIUM);
    for (int p = P_LOW; p <= P_ULTRA; p++)
    {
        FileState g;
        g.preset = p;
        s = Migrate(g);
        CHECK(s.lookMode && s.look == LOOK_REFORGED && s.quality == p && s.preset == p && !s.choicePending);
    }
    for (int p : {P_VR, P_VRCLASSIC, P_NONE})
    {
        FileState g;
        g.preset = p;
        s = Migrate(g);
        CHECK(!s.lookMode && s.preset == p);
    }
    // 0.8.6 files: as saved
    FileState n;
    n.preset = P_ORIGINAL;
    n.lookLine = true;
    n.look = LOOK_REFORGED;
    n.quality = P_ULTRA;
    s = Migrate(n);
    CHECK(s.lookMode && s.look == LOOK_REFORGED && s.quality == P_ULTRA && s.preset == P_ULTRA);
    n.lookAsk = true;
    n.look = LOOK_UNSET;
    s = Migrate(n);
    CHECK(s.lookMode && s.look == LOOK_UNSET && s.choicePending && s.quality == P_ULTRA);
    CHECK(QualityFromBench("") == QUALITY_UNSET && QualityFromBench("-> ultra") == P_ULTRA);
}

static void TestBenchPickPure()
{
    double same[P_COUNT];
    for (double &r : same)
        r = 1.0;
    CHECK(BenchPick(8.0, 7.0, same) == P_ULTRA);
    CHECK(BenchPick(40.0, 35.0, same) == P_LOW);     // misses everywhere: LOW, never the 1998 look
    double r[P_COUNT] = {0.4, 0.4, 0.6, 1.0, 1.2, 0.3, 0.3};
    CHECK(BenchPick(20.0, 14.0, r) == P_MEDIUM);     // 12.0 / 8.4 at Medium
    CHECK(BenchPick(1000.0, 1000.0, r) == P_LOW);
    for (double p90 = 1; p90 < 200; p90 *= 1.7)
        CHECK(BenchPick(p90, p90 * 0.8, r) != P_ORIGINAL);
}

// The real settings module: migration of SAVE/gfx.txt, overrides kept, interface rows, saved file.
static void TestSettingsMigration()
{
    // preset = original (+ a skies override): LOOK 1998, every row the original column, overrides kept, no choice
    Start("preset = original\nskies = new\nSHADOWS = 2\nviewshape = round\n", true);
    CHECK(GfxSettings::LookMode() && GfxSettings::GetLook() == LOOK_1998);
    CHECK(GfxSettings::GetPreset() == P_ORIGINAL && GfxSettings::GetQuality() == QUALITY_UNSET);
    CHECK(!GfxSettings::LookChoiceDue());
    CHECK(GfxSettings::BenchLevelId() == 0);          // a 1998 player is not measured behind their back
    CHECK(Lv("HDMODELS") == 0 && Lv("V2") == 0 && Lv("UI") == 0 && Lv("UISTYLE") == 0);
    CHECK(Lv("SHADOWS") == 2);                         // advanced override kept
    CHECK(Lv("SKY") >= 2);                             // skies = new kept
    CHECK(GfxSettings::Save());
    std::string t = ReadFile(kFile);
    CHECK(Has(t, "look = 1998\n") && Has(t, "preset = original\n") && Has(t, "SHADOWS = 2\n") && Has(t, "skies = new\n"));
    CHECK(!Has(t, "\nquality ="));

    // preset = low: REFORGED + LOW; the Reforged interface (3x pack, modern), not Low's old UI 0
    Start("preset = low\nFX = 3\n", true);
    CHECK(GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::GetQuality() == P_LOW && GfxSettings::GetPreset() == P_LOW);
    CHECK(Lv("UI") == 2 && Lv("UISTYLE") == 1);
    CHECK(Lv("SHADOWS") == 0 && Lv("HDMODELS") == 1 && Lv("FX") == 3);
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::BenchLevelId() == 0);

    for (const char *p : {"medium", "high", "ultra"})
    {
        Start((std::string("preset = ") + p + "\n").c_str(), true);
        CHECK(GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::GetQuality() == GfxSettings::GetPreset());
        CHECK(!strcmp(GfxSettings::PresetKey(GfxSettings::GetPreset()), p));
        CHECK(Lv("UI") == (GfxSettings::GetPreset() == P_ULTRA ? 3 : 2) && Lv("UISTYLE") == 1);
    }

    // the Ultra column is still Ultra under the look rules (only the interface rows follow the look)
    Start("preset = high\n", true);
    const int highShadows = Lv("SHADOWS"), highDraw = Lv("DRAWDIST");
    CHECK(highShadows == GfxSettings::PresetLevel(P_HIGH, GfxSettings::FeatureIndex("SHADOWS")));
    CHECK(highDraw == GfxSettings::PresetLevel(P_HIGH, GfxSettings::FeatureIndex("DRAWDIST")));

    // an advanced UI override still wins over the look
    Start("look = reforged\nquality = low\npreset = low\nUI = 1\n", true);
    CHECK(Lv("UI") == 1 && Lv("UISTYLE") == 1);
    // set from the menu: UI 0 under REFORGED + LOW is an override (Low's old column value is not the look's)
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_LOW);
    GfxSettings::SetOverride(GfxSettings::FeatureIndex("UI"), 0);
    CHECK(GfxSettings::GetOverride(GfxSettings::FeatureIndex("UI")) == 0 && Lv("UI") == 0);
    GfxSettings::SetOverride(GfxSettings::FeatureIndex("UI"), 2);   // = the look's: no override
    CHECK(GfxSettings::GetOverride(GfxSettings::FeatureIndex("UI")) == -1 && Lv("UI") == 2);
    CHECK(GfxSettings::RowLevel(P_LOW, LOOK_REFORGED, GfxSettings::FeatureIndex("UI")) == 2);
    CHECK(GfxSettings::RowLevel(P_ULTRA, LOOK_REFORGED, GfxSettings::FeatureIndex("UI")) == 3);
    CHECK(GfxSettings::RowLevel(P_LOW, LOOK_UNSET, GfxSettings::FeatureIndex("UI")) == 0);

    // VR presets: the preset rules, unchanged
    Start("preset = vr\n", true);
    CHECK(!GfxSettings::LookMode() && GfxSettings::GetPreset() == P_VR);
    CHECK(Lv("UI") == GfxSettings::PresetLevel(P_VR, GfxSettings::FeatureIndex("UI")));
    Start("preset = vrclassic\n", true);
    CHECK(!GfxSettings::LookMode() && GfxSettings::GetPreset() == P_VRCLASSIC);

    // 0.8.6 file read back
    Start("look = reforged\nquality = medium\npreset = medium\n", true);
    CHECK(GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::GetQuality() == P_MEDIUM && !GfxSettings::LookChoiceDue());
}

// What an older version (0.8.5) reads from the new file: its parser keeps "preset" and feature lines and ignores
// every other key. This is that parser's rule, applied to a file written now.
static void TestOldReaderCompat()
{
    Start("preset = original\nGLOW = 1\n", true);
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_ULTRA);
    GfxSettings::SetOverride(GfxSettings::FeatureIndex("GLOW"), 0);
    CHECK(GfxSettings::Save());
    const std::string t = ReadFile(kFile);
    std::string preset;
    int lines = 0;
    for (size_t a = 0; a < t.size();)
    {
        size_t e = t.find('\n', a);
        std::string l = t.substr(a, e == std::string::npos ? std::string::npos : e - a);
        a = e == std::string::npos ? t.size() : e + 1;
        if ( l.empty() || l[0] == ';' )
            continue;
        lines++;
        size_t eq = l.find('=');
        CHECK(eq != std::string::npos);    // every line is "key = value" (0.8.5 skips anything else anyway)
        std::string k = l.substr(0, eq);
        while ( !k.empty() && k.back() == ' ' )
            k.pop_back();
        if ( k == "preset" )
            preset = l.substr(eq + 1);
    }
    CHECK(preset == " ultra");             // 0.8.5 sees Ultra, as before
    CHECK(Has(t, "GLOW = 0\n") && Has(t, "look = reforged\n") && Has(t, "quality = ultra\n"));
    CHECK(lines >= 4);
}

static void TestFirstLaunch()
{
    // new player, pack, not a harness: the look is asked FIRST (REFORGED until then); the benchmark is armed
    // but waits for the answer
    Start(nullptr, true);
    CHECK(GfxSettings::LookMode() && GfxSettings::GetLook() == LOOK_UNSET && GfxSettings::EffectiveLook() == LOOK_REFORGED);
    CHECK(GfxSettings::GetPreset() == P_HIGH && Lv("UI") == 2 && Lv("UISTYLE") == 1);
    CHECK(GfxSettings::BenchLevelId() > 0 && !GfxSettings::BenchRunning());
    CHECK(GfxSettings::LookChoiceDue());
    CHECK(GfxSettings::BenchTake() == 0);              // not before the look is chosen
    CHECK(ReadFile(kMarker).empty());                 // nothing marked as started
    // closing the game at the choice: next start asks again, no "benchmark died" fallback
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::LookChoiceDue() && GfxSettings::BenchLevelId() > 0 && GfxSettings::GetQuality() == QUALITY_UNSET);
    GfxSettings::ChooseLook(LOOK_REFORGED);
    CHECK(!GfxSettings::LookChoiceDue());
    CHECK(Has(ReadFile(kFile), "look = reforged\n") && !Has(ReadFile(kFile), "\nquality ="));
    const int lvl = GfxSettings::BenchTake();
    CHECK(lvl > 0 && GfxSettings::BenchRunning() && Has(ReadFile(kMarker), "pending"));
    CHECK(GfxSettings::BenchTake() == 0);              // once
    // a slow machine: quality LOW, the look stays REFORGED (the benchmark never sets the look)
    std::vector<float> slow(200, 60.0f);
    GfxSettings::TestBench(slow);
    CHECK(GfxSettings::GetQuality() == P_LOW && GfxSettings::GetPreset() == P_LOW && GfxSettings::GetLook() == LOOK_REFORGED);
    CHECK(Lv("UI") == 2 && Lv("UISTYLE") == 1);         // the same interface art (3x pack, modern)
    std::string t = ReadFile(kFile);
    CHECK(Has(t, "look = reforged\n") && Has(t, "quality = low\n") && Has(t, "-> low"));
    CHECK(ReadFile(kMarker).empty());
    GfxSettings::ResetForTest();
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::BenchLevelId() == 0 && GfxSettings::GetPreset() == P_LOW);

    // the 1998 answer: no benchmark (nothing to measure), the quality stays AUTO for a later REFORGED
    Start(nullptr, true);
    GfxSettings::ChooseLook(LOOK_1998);
    CHECK(GfxSettings::BenchTake() == 0 && GfxSettings::BenchLevelId() == 0);
    CHECK(GfxSettings::GetPreset() == P_ORIGINAL && Lv("UI") == 0 && Lv("HDMODELS") == 0);
    t = ReadFile(kFile);
    CHECK(Has(t, "look = 1998\n") && Has(t, "preset = original\n") && !Has(t, "\nquality ="));
    GfxSettings::ResetForTest();
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::GetLook() == LOOK_1998 && GfxSettings::BenchLevelId() == 0);

    // a fast machine
    Start(nullptr, true);
    GfxSettings::ChooseLook(LOOK_REFORGED);
    CHECK(GfxSettings::BenchTake() > 0);
    std::vector<float> fast(200, 4.0f);
    GfxSettings::TestBench(fast);
    CHECK(GfxSettings::GetQuality() == P_ULTRA && GfxSettings::GetLook() == LOOK_REFORGED);
    CHECK(GfxSettings::GetPreset() == P_ULTRA && Lv("UI") == 3);
    // left early (Esc): nothing saved, measured again at the next start, at most twice
    Start("look = reforged\npreset = high\n", true);
    CHECK(GfxSettings::BenchTake() > 0);
    GfxSettings::TestBench(std::vector<float>(5, 10.0f));
    CHECK(GfxSettings::GetQuality() == QUALITY_UNSET && Has(ReadFile(kMarker), "aborted 1"));
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::BenchTake() > 0);
    GfxSettings::TestBench(std::vector<float>(5, 10.0f));
    CHECK(Has(ReadFile(kMarker), "aborted 2"));
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::BenchLevelId() == 0 && GfxSettings::GetPreset() == P_HIGH);

    // no gfx.txt but a benchmark marker (an 0.8.5 player whose benchmark crashed): an earlier player, not a new one:
    // no question, REFORGED (what 0.8.5 gave every pack install), the crash fallback quality MEDIUM
    Start(nullptr, true);
    WriteFile(kMarker, "pending 1\n");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::BenchLevelId() == 0 && GfxSettings::GetQuality() == P_MEDIUM && GfxSettings::GetPreset() == P_MEDIUM);
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::GetLook() == LOOK_REFORGED && Lv("UI") == 2);
    // left early twice in 0.8.5: earlier player, no question, no more benchmarks
    Start(nullptr, true);
    WriteFile(kMarker, "aborted 2\n");
    GfxSettings::ResetForTest();
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::BenchLevelId() == 0);
    // saved games in a profile folder (the 1998 game or an earlier version played here): no question; the
    // benchmark still measures the quality
    Start(nullptr, true);
    std::system("mkdir -p SAVE/TESTPLAYER");
    WriteFile("SAVE/TESTPLAYER/3.fin", "x");
    GfxSettings::ResetForTest();
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::BenchLevelId() > 0);
    // ... unless the launcher says this is the start straight after its first setup (saves from an old game folder)
    SetEnv("UA_FIRST_SETUP", "1");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::LookChoiceDue() && GfxSettings::GetLook() == LOOK_UNSET);
    SetEnv("UA_FIRST_SETUP", nullptr);
    // the same with a benchmark marker from an earlier 0.8.5 setup in that folder
    WriteFile(kMarker, "aborted 1\n");
    SetEnv("UA_FIRST_SETUP", "1");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::LookChoiceDue());
    SetEnv("UA_FIRST_SETUP", nullptr);
    std::remove(kMarker.c_str());
    std::remove("SAVE/TESTPLAYER/3.fin");
    WriteFile("SAVE/TESTPLAYER/user.txt", "x");   // a profile with no saved game yet: still a new player
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::LookChoiceDue());
    std::remove("SAVE/TESTPLAYER/user.txt");
    std::system("rmdir SAVE/TESTPLAYER SAVE");

    // first setup without the pack: the 1998 game, no question; the pack installed later, nobody played yet: the question
    // then (a new player); after playing (saves) and then the pack: Reforged, no question, the benchmark measures once
    Start(nullptr, false);
    SetEnv("UA_FIRST_SETUP", "1");
    GfxSettings::ResetForTest();
    CHECK(!GfxSettings::LookChoiceDue() && !GfxSettings::Active());
    Start(nullptr, true);
    CHECK(GfxSettings::LookChoiceDue());
    Start(nullptr, true);
    std::system("mkdir -p SAVE/TESTPLAYER");
    WriteFile("SAVE/TESTPLAYER/1.rst", "x");
    GfxSettings::ResetForTest();
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::BenchTake() > 0);
    std::remove("SAVE/TESTPLAYER/1.rst");
    std::system("rmdir SAVE/TESTPLAYER SAVE");

    // the menu / screenshot dev aids and the desktop VR session: no question, no benchmark behind their back
    for (const char *k : {"UA_SHOW_OPTIONS", "UA_VR", "UA_LOOK_AT"})
    {
        Start(nullptr, true);
        SetEnv(k, k[3] == 'V' ? "sim" : "1");
        GfxSettings::ResetForTest();
        CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::BenchLevelId() == 0 && !GfxSettings::Active());
    }
    // a headset session never shows it, even when a new player's choice is pending
    Start(nullptr, true);
    GfxSettings::SetStereo(true);
    CHECK(!GfxSettings::LookChoiceDue());
    GfxSettings::SetStereo(false);
    CHECK(GfxSettings::LookChoiceDue());

    // no Reforge pack: no choice screen, no benchmark, the 1998 game as before (no preset in force)
    Start(nullptr, false);
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::BenchLevelId() == 0 && !GfxSettings::Active());

    // a harness never sees the choice screen or the benchmark (unless it asks for them)
    Start(nullptr, true, true);
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::BenchLevelId() == 0 && !GfxSettings::Active());
    CHECK(Lv("SHADOWS") == 0 && gfxLevel("UI", 3) == 3); // exactly the legacy defaults
    Start("look = ask\npreset = high\n", true, true);
    CHECK(!GfxSettings::LookChoiceDue());
    SetEnv("UA_LOOK_CHOICE", "1");
    CHECK(GfxSettings::LookChoiceDue());

    // a 1998 player who picks REFORGED with quality AUTO is measured at the next start
    Start("preset = original\n", true);
    GfxSettings::SetLookQuality(LOOK_REFORGED, QUALITY_UNSET);
    CHECK(GfxSettings::Save());
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::BenchLevelId() > 0 && GfxSettings::GetPreset() == P_HIGH && GfxSettings::BenchTake() > 0);
}

// Esc in the benchmark: nothing saved however much it measured; measured again at the next start
static void TestBenchSkip()
{
    Start("look = reforged\npreset = high\n", true);
    CHECK(GfxSettings::BenchTake() > 0);
    GfxSettings::BenchSkip();
    GfxSettings::TestBench(std::vector<float>(500, 5.0f));       // plenty of frames
    CHECK(GfxSettings::GetQuality() == QUALITY_UNSET && Has(ReadFile(kMarker), "aborted 1"));
    CHECK(!Has(ReadFile(kFile), "quality ="));
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::BenchTake() > 0);                         // asked again
}

// A save that cannot be written keeps the old file (and the benchmark marker) and says so
static void TestSaveFailure()
{
    Start("look = 1998\nquality = medium\npreset = original\nSHADOWS = 2\n", true);
    const std::string before = ReadFile(kFile);
    for (int fault : {SaveSafety::TF_TEMP_FAIL, SaveSafety::TF_SHORT_WRITE, SaveSafety::TF_SYNC, SaveSafety::TF_RENAME})
    {
        SaveSafety::SetTestFault(fault);
        GfxSettings::SetLookQuality(LOOK_REFORGED, P_ULTRA);
        const int failsBefore = SaveSafety::FailureCount();
        CHECK(!GfxSettings::Save());
        CHECK(ReadFile(kFile) == before);                        // old file exactly as it was
        CHECK(SaveSafety::FailureCount() == failsBefore + 1);    // the on-screen notice
    }
    SaveSafety::SetTestFault(SaveSafety::TF_NONE);
    // the first-start choice and KEEP THIS LOOK report it (the callers then offer no restart)
    Start(nullptr, true);
    SaveSafety::SetTestFault(SaveSafety::TF_RENAME);
    CHECK(!GfxSettings::ChooseLook(LOOK_1998));
    CHECK(ReadFile(kFile).empty());
    Start("look = 1998\npreset = original\n", true);
    GfxSettings::SetLookPeek(GfxSettings::ReforgedPreset());
    SaveSafety::SetTestFault(SaveSafety::TF_TEMP_FAIL);
    CHECK(GfxSettings::KeepLook() == GfxSettings::KEEP_NOT_SAVED);
    CHECK(Has(ReadFile(kFile), "look = 1998\n"));
    SaveSafety::SetTestFault(SaveSafety::TF_NONE);
    // a failed save stays unsaved until a save works or the files already say the same (the player put it back)
    Start("look = 1998\nquality = medium\npreset = original\n", true);
    CHECK(GfxSettings::Save() && !GfxSettings::UnsavedChanges());          // written in the 0.8.6 form
    const std::string saved = ReadFile(kFile);
    SaveSafety::SetTestFault(SaveSafety::TF_RENAME);
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_MEDIUM);
    CHECK(!GfxSettings::Save() && GfxSettings::UnsavedChanges());
    SaveSafety::SetTestFault(SaveSafety::TF_RENAME);                       // (the fault is one write; the folder stays bad)
    CHECK(!GfxSettings::Save() && GfxSettings::UnsavedChanges());          // OK again without a change: still unsaved
    GfxSettings::SetLookQuality(LOOK_1998, P_MEDIUM);                      // put back
    CHECK(GfxSettings::Save() && !GfxSettings::UnsavedChanges() && ReadFile(kFile) == saved);
    SaveSafety::SetTestFault(SaveSafety::TF_NONE);
    // the side file cannot be written: the whole save failed (gfx.txt untouched)
    Start("look = 1998\nquality = medium\npreset = original\n", true);
    CHECK(GfxSettings::Save());
    const std::string before2 = ReadFile(kFile);
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_HIGH);
    SaveSafety::SetTestFault(SaveSafety::TF_TEMP_FAIL);   // the first write (the side file) fails
    CHECK(!GfxSettings::Save() && GfxSettings::UnsavedChanges() && ReadFile(kFile) == before2);
    SaveSafety::SetTestFault(SaveSafety::TF_NONE);
    // the benchmark's save fails: the marker stays (no "it was measured" without a saved result)
    Start("look = reforged\npreset = high\n", true);
    CHECK(GfxSettings::BenchTake() > 0);
    SaveSafety::SetTestFault(SaveSafety::TF_SHORT_WRITE);
    GfxSettings::TestBench(std::vector<float>(200, 5.0f));
    CHECK(Has(ReadFile(kMarker), "pending"));
    SaveSafety::SetTestFault(SaveSafety::TF_NONE);
}

// The side file: an older version rewrote gfx.txt without the 0.8.6-only lines
static void TestSideFile()
{
    // written next to gfx.txt
    Start("look = 1998\npreset = original\n", true);
    GfxSettings::SetLookQuality(LOOK_1998, P_ULTRA);
    GfxSettings::SetVideos(GfxSettings::VIDEOS_HD);
    CHECK(GfxSettings::Save());
    const std::string side = ReadFile(kSide);
    CHECK(Has(side, "look = 1998\n") && Has(side, "quality = ultra\n") && Has(side, "videos = hd\n") && Has(side, "preset = original\n"));
    // as 0.8.5 rewrites it (only its keys): the choices come back from the side file
    WriteFile(kFile, "; 0.8.5\npreset = original\nviewshape = round\n");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetLook() == LOOK_1998 && GfxSettings::GetQuality() == P_ULTRA && GfxSettings::GetVideos() == GfxSettings::VIDEOS_HD);
    // 0.8.5 picked Low: that wins (REFORGED + LOW), the cutscene choice stays
    WriteFile(kFile, "preset = low\n");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::GetQuality() == P_LOW && GfxSettings::GetVideos() == GfxSettings::VIDEOS_HD);
    // view shape and the own draw distance (an older writer drops both) come back too; the draw distance only while the
    // older version left the preset alone
    Start("look = reforged\nquality = high\npreset = high\n", true);
    GfxSettings::SetViewShape(GfxSettings::VIEWSHAPE_WIDE);
    GfxSettings::SetDrawOwn(4);
    CHECK(GfxSettings::Save() && Has(ReadFile(kSide), "viewshape = wide\n") && Has(ReadFile(kSide), "drawdist_own = 4\n"));
    WriteFile(kFile, "preset = high\n");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetViewShape() == GfxSettings::VIEWSHAPE_WIDE && GfxSettings::GetDrawOwn() == 4);
    WriteFile(kFile, "preset = low\n");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetViewShape() == GfxSettings::VIEWSHAPE_WIDE && GfxSettings::GetDrawOwn() == -1);
    // REFORGED + AUTO survives a rewrite (the column High is the same)
    Start("look = reforged\npreset = high\n", true);
    CHECK(GfxSettings::Save());
    WriteFile(kFile, "preset = high\n");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::GetQuality() == QUALITY_UNSET);
    // a new player's open question survives too
    Start(nullptr, true);
    CHECK(GfxSettings::Save());
    WriteFile(kFile, "preset = high\n");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::LookChoiceDue());
}

// The released 0.8.5 writer itself (tests/gfx_legacy_roundtrip.sh): 0.8.6 saves, 0.8.5 opens + saves, 0.8.6 reads
static void TestLegacyWriter(const char *tool)
{
    auto legacy = [&](const char *preset) {
        std::string cmd = std::string("\"") + tool + "\" \"" + kFile + "\"" + (preset ? std::string(" ") + preset : std::string());
        return std::system(cmd.c_str()) == 0;
    };
    Start("look = 1998\npreset = original\n", true);
    GfxSettings::SetLookQuality(LOOK_1998, P_ULTRA);
    GfxSettings::SetVideos(GfxSettings::VIDEOS_HD);
    GfxSettings::SetOverride(GfxSettings::FeatureIndex("SHADOWS"), 2);
    GfxSettings::SetViewShape(GfxSettings::VIEWSHAPE_WIDE);
    GfxSettings::SetDrawOwn(3);
    CHECK(GfxSettings::Save());
    CHECK(legacy(nullptr));                                      // 0.8.5: start + OK
    const std::string t = ReadFile(kFile);
    CHECK(!Has(t, "look =") && !Has(t, "quality =") && !Has(t, "videos =") && Has(t, "preset = original"));  // it dropped them
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetLook() == LOOK_1998 && GfxSettings::GetQuality() == P_ULTRA);
    CHECK(GfxSettings::GetVideos() == GfxSettings::VIDEOS_HD && Lv("SHADOWS") == 2);
    CHECK(GfxSettings::GetViewShape() == GfxSettings::VIEWSHAPE_WIDE && GfxSettings::GetDrawOwn() == 3);
    CHECK(legacy("low"));                                        // the player picks Low in 0.8.5
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::GetQuality() == P_LOW && GfxSettings::GetVideos() == GfxSettings::VIDEOS_HD);
    Start("look = reforged\npreset = high\n", true);           // REFORGED + AUTO
    CHECK(GfxSettings::Save() && legacy(nullptr));
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetLook() == LOOK_REFORGED && GfxSettings::GetQuality() == QUALITY_UNSET);
}

// The art rows follow the look, not the quality: interface pack + style, the 3D cloud sky
static void TestArtFollowsLook()
{
    for (int q = P_LOW; q <= P_ULTRA; q++)
    {
        Start("look = reforged\npreset = high\n", true);
        GfxSettings::SetLookQuality(LOOK_REFORGED, q);
        CHECK(Lv("SKY3D") == 1 && Lv("UISTYLE") == 1 && Lv("SKY") == GfxSettings::PresetLevel(q, GfxSettings::FeatureIndex("SKY")));
    }
    Start("look = 1998\npreset = original\n", true);
    CHECK(Lv("SKY3D") == 0);
    GfxSettings::SetLookPeek(GfxSettings::ReforgedPreset());     // the peek shows what KEEP gives
    CHECK(Lv("SKY3D") == 1);
    // the preset rules (UA_GFX_PRESET) keep the table: Low has no 3D clouds there
    Start(nullptr, true, true);
    SetEnv("UA_GFX_PRESET", "low");
    GfxSettings::ResetForTest();
    CHECK(Lv("SKY3D") == 0);
}

// Cutscenes follow the look unless the player chose; harness / VR presets keep the profile's tick box.
static void TestVideos()
{
    Start("look = 1998\npreset = original\n", true);
    CHECK(GfxSettings::GetVideos() == GfxSettings::VIDEOS_LOOK && !GfxSettings::VideosHd(true));
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_HIGH);
    CHECK(GfxSettings::VideosHd(false));
    GfxSettings::SetVideos(GfxSettings::VIDEOS_1998);
    CHECK(!GfxSettings::VideosHd(true) && GfxSettings::Save() && Has(ReadFile(kFile), "videos = 1998\n"));
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetVideos() == GfxSettings::VIDEOS_1998);
    Start("preset = vr\n", true);
    CHECK(GfxSettings::VideosHd(true) && !GfxSettings::VideosHd(false));
    Start(nullptr, true, true);
    CHECK(GfxSettings::VideosHd(true) && !GfxSettings::VideosHd(false));
}

// Every env knob and harness rule as before.
static void TestEnv()
{
    // UA_GFX_PRESET: the preset table exactly (Low keeps its old UI 0), saved overrides ignored, no look rules
    Start("look = reforged\nquality = ultra\npreset = ultra\nSHADOWS = 0\n", true, true);
    SetEnv("UA_GFX_PRESET", "low");
    GfxSettings::ResetForTest();
    CHECK(!GfxSettings::LookMode() && GfxSettings::GetPreset() == P_LOW);
    for (int f = 0; f < GfxSettings::FeatureCount(); f++)
        if ( strcmp(GfxSettings::FeatureName(f), "SKY") && strcmp(GfxSettings::FeatureName(f), "SKY3D") )
            CHECK(Lv(GfxSettings::FeatureName(f)) == std::min(GfxSettings::PresetLevel(P_LOW, f), GfxSettings::MaxLevel(f)));
    CHECK(Lv("UI") == 0 && Lv("UISTYLE") == 0);
    for (const char *p : {"original", "medium", "high", "ultra", "vr", "vrclassic"})
    {
        SetEnv("UA_GFX_PRESET", p);
        GfxSettings::ResetForTest();
        const int pi = GfxSettings::GetPreset();
        CHECK(!strcmp(GfxSettings::PresetKey(pi), p) && !GfxSettings::LookMode());
        CHECK(Lv("UI") == GfxSettings::PresetLevel(pi, GfxSettings::FeatureIndex("UI")));
        CHECK(Lv("UISTYLE") == GfxSettings::PresetLevel(pi, GfxSettings::FeatureIndex("UISTYLE")));
        CHECK(Lv("SHADOWS") == GfxSettings::PresetLevel(pi, GfxSettings::FeatureIndex("SHADOWS")));
    }
    // UA_GFX_<NAME> wins over everything (look rules, preset rules, saved overrides)
    SetEnv("UA_GFX_PRESET", nullptr);
    SetEnv("UA_GFX_UI", "1");
    SetEnv("UA_GFX_SHADOWS", "3");
    GfxSettings::ResetForTest();
    CHECK(Lv("UI") == 1 && Lv("SHADOWS") == 3);
    CHECK(GfxSettings::EnvLocked(GfxSettings::FeatureIndex("UI")));
    SetEnv("UA_GFX_LOOK", "1998");
    GfxSettings::ResetForTest();
    CHECK(Lv("UI") == 1 && Lv("SHADOWS") == 3);
    SetEnv("UA_GFX_UI", nullptr);
    SetEnv("UA_GFX_SHADOWS", nullptr);
    // UA_GFX_LOOK / UA_GFX_QUALITY: the look rules for tests, saved overrides ignored
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::LookMode() && GfxSettings::GetPreset() == P_ORIGINAL && Lv("UI") == 0 && Lv("SHADOWS") == 0);
    SetEnv("UA_GFX_LOOK", "reforged");
    SetEnv("UA_GFX_QUALITY", "low");
    GfxSettings::ResetForTest();
    CHECK(GfxSettings::GetPreset() == P_LOW && Lv("UI") == 2 && Lv("UISTYLE") == 1 && Lv("SHADOWS") == 0);
    CHECK(!GfxSettings::LookChoiceDue() && GfxSettings::BenchLevelId() == 0);
    // legacy env switches still win
    SetEnv("UA_GFX_LOOK", nullptr);
    SetEnv("UA_GFX_QUALITY", nullptr);
    SetEnv("UA_RENDER_V2", "0");
    SetEnv("UA_FX", "1");
    GfxSettings::ResetForTest();
    CHECK(Lv("V2") == 0 && Lv("FX") == 1);
    // UA_GFX_DEFAULT (the Quest app's launcher): the preset rules, as before
    Start(nullptr, true, false);
    SetEnv("UA_GFX_DEFAULT", "vr");
    SetEnv("UA_GFX_BENCH", "0");
    GfxSettings::ResetForTest();
    CHECK(!GfxSettings::LookMode() && GfxSettings::GetPreset() == P_VR && !GfxSettings::LookChoiceDue());
}

static void TestLookSwitchKeep()
{
    // a 1998 player peeks REFORGED and keeps it: the look is saved, the quality stays theirs
    Start("look = 1998\nquality = medium\npreset = original\n", true);
    CHECK(GfxSettings::ReforgedPreset() == P_MEDIUM);
    CHECK(!GfxSettings::KeepLook());                  // nothing peeked
    GfxSettings::SetLookPeek(GfxSettings::ReforgedPreset());
    CHECK(GfxSettings::LookPreset() == P_MEDIUM && Lv("HDMODELS") > 0);
    CHECK(Lv("UI") == 0);                             // the peek never touches the interface rows (read once per run)
    CHECK(GfxSettings::KeepLook());
    CHECK(GfxSettings::LookPeek() == GfxSettings::PRESET_NONE && GfxSettings::GetLook() == LOOK_REFORGED);
    CHECK(GfxSettings::GetPreset() == P_MEDIUM && Lv("UI") == 2);
    CHECK(Has(ReadFile(kFile), "look = reforged\n"));
    // and back
    GfxSettings::SetLookPeek(P_ORIGINAL);
    CHECK(GfxSettings::KeepLook() && GfxSettings::GetLook() == LOOK_1998 && GfxSettings::GetQuality() == P_MEDIUM);
    // changing the look puts the skies back to the look's own
    Start("look = 1998\npreset = original\nskies = new3d\n", true);
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_HIGH);
    CHECK(GfxSettings::GetSkies() == GfxSettings::SKIES_FOLLOW);
    // a quality change alone keeps them
    Start("look = reforged\nquality = high\npreset = high\nskies = original\n", true);
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_LOW);
    CHECK(GfxSettings::GetSkies() == GfxSettings::SKIES_ORIGINAL);
}

// Render scale (RSCALE, src/render_scale.h): 0 (100 %) in every preset, a file without the line = 100 %; the
// player's level is a device choice: kept through LOOK / QUALITY / preset changes and look-switch peeks, saved,
// read back; levels clamp to 0..4; a headset session holds it at 0; the env knob wins.
#if UA_RSCALE_ROW
static void TestRenderScale()
{
    const int f = GfxSettings::FeatureIndex("RSCALE");
    CHECK(f >= 0 && GfxSettings::MaxLevel(f) == 4 && GfxSettings::DeviceRow(f));
    CHECK(!GfxSettings::DeviceRow(GfxSettings::FeatureIndex("SHADOWS")));
    for (int p = 0; p < GfxSettings::PRESET_COUNT; p++)
        CHECK(GfxSettings::PresetLevel(p, f) == 0);
    // an older file (no RSCALE line): 100 %
    Start("look = reforged\nquality = high\npreset = high\nSHADOWS = 1\n", true);
    CHECK(Lv("RSCALE") == 0);
    // set, saved, read back at the next start
    GfxSettings::SetOverride(f, 2);
    CHECK(Lv("RSCALE") == 2);
    CHECK(GfxSettings::Save() && Has(ReadFile(kFile), "RSCALE = 2\n"));
    GfxSettings::ResetForTest();
    CHECK(Lv("RSCALE") == 2 && Lv("SHADOWS") == 1);
    // a QUALITY change and a LOOK change keep it (the other rows go back to the quality's)
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_LOW);
    CHECK(Lv("RSCALE") == 2 && GfxSettings::GetOverride(GfxSettings::FeatureIndex("SHADOWS")) == -1);
    GfxSettings::SetLookQuality(LOOK_1998, P_LOW);
    CHECK(Lv("RSCALE") == 2 && Lv("HDMODELS") == 0);   // the 1998 look draws at the chosen scale too
    GfxSettings::SetPreset(P_MEDIUM);
    CHECK(Lv("RSCALE") == 2);
    // look-switch peeks keep it, the kept look keeps it (a 1998 player peeks REFORGED)
    GfxSettings::SetLookQuality(LOOK_1998, P_MEDIUM);
    GfxSettings::SetLookPeek(GfxSettings::ReforgedPreset());
    CHECK(GfxSettings::LookPeek() != GfxSettings::PRESET_NONE && Lv("RSCALE") == 2);
    CHECK(GfxSettings::KeepLook() && Lv("RSCALE") == 2);
    // back to 100 %: the override is cleared (the preset's 0), the line leaves the file
    GfxSettings::SetOverride(f, 0);
    CHECK(GfxSettings::GetOverride(f) == -1 && Lv("RSCALE") == 0);
    CHECK(GfxSettings::Save() && !Has(ReadFile(kFile), "RSCALE"));
    // clamped levels from a hand-edited file
    Start("look = reforged\nquality = high\npreset = high\nRSCALE = 9\n", true);
    CHECK(Lv("RSCALE") == 4);
    Start("look = reforged\nquality = high\npreset = high\nRSCALE = -3\n", true);
    CHECK(Lv("RSCALE") == 0);
    // a headset session: always 100 % (the VR runtime owns the eye targets)
    Start("look = reforged\nquality = high\npreset = high\nRSCALE = 3\n", true);
    CHECK(Lv("RSCALE") == 3);
    GfxSettings::SetStereo(true);
    CHECK(Lv("RSCALE") == 0);
    GfxSettings::SetStereo(false);
    // the env knob (tests) wins over the file; harness runs without a file: 0 unless the knob says otherwise
    SetEnv("UA_GFX_RSCALE", "4");
    CHECK(Lv("RSCALE") == 4 && GfxSettings::EnvLocked(f));
    Start(nullptr, true, true);
    CHECK(Lv("RSCALE") == 0);
}
#else
// A build without the render scale (Android, GLES, VR builds incl. a VR build played flat; built here with
// -DUA_VR_ENABLED=1): a desktop gfx.txt's level is inert end to end and written back unchanged.
static void TestRenderScale()
{
    const int f = GfxSettings::FeatureIndex("RSCALE");
    CHECK(f >= 0);
    Start("look = reforged\nquality = high\npreset = high\nRSCALE = 2\n", true);
    CHECK(Lv("RSCALE") == 0);                          // never resolved
    CHECK(GfxSettings::EffectiveLevel(f) == 0);
    CHECK(GfxSettings::GetOverride(f) == -1);          // the menu sees nothing: Advanced is not marked custom
    CHECK(!GfxSettings::EnvLocked(f));
    GfxSettings::SetOverride(f, -1);                   // what OK sends after "Reset to quality defaults"
    GfxSettings::SetOverride(f, 4);                    // and any other level: ignored
    GfxSettings::SetLookQuality(LOOK_REFORGED, P_LOW); // the OK path's look + quality
    GfxSettings::SetOverride(GfxSettings::FeatureIndex("SHADOWS"), 1);
    CHECK(Lv("RSCALE") == 0 && GfxSettings::GetOverride(f) == -1);
    CHECK(GfxSettings::Save());
    const std::string t = ReadFile(kFile);
    CHECK(Has(t, "RSCALE = 2\n") && Has(t, "SHADOWS = 1\n"));   // written back unchanged
    GfxSettings::ResetForTest();
    CHECK(Lv("RSCALE") == 0 && Has(ReadFile(kFile), "RSCALE = 2\n"));
    SetEnv("UA_GFX_RSCALE", "4");                      // not even the env knob
    CHECK(Lv("RSCALE") == 0 && !GfxSettings::EnvLocked(f));
    SetEnv("UA_GFX_RSCALE", nullptr);
    Start(nullptr, true, true);
    CHECK(Lv("RSCALE") == 0);
}
#endif

// The menus' Aspect AUTO follows the look the run started with (GfxSettings::StartLookReforged), never the interface
// sharpness rows (UI, UISTYLE: Advanced graphics overrides), a look peek (F10) or a look changed for the next start.
static void TestStartLook()
{
    for (const char *look : {"1998", "reforged"})
        for (const char *rows : {"", "UI = 0\n", "UI = 1\n", "UI = 2\nUISTYLE = 0\n", "UI = 2\nUISTYLE = 1\n", "UI = 3\n"})
            for (const char *quality : {"low", "high", "ultra"})
            {
                Start((std::string("look = ") + look + "\nquality = " + quality + "\n" + rows).c_str(), true);
                const bool reforged = !strcmp(look, "reforged");
                CHECK(GfxSettings::StartLookReforged() == reforged);
                // later changes in this run do not move it
                GfxSettings::SetLookPeek(reforged ? P_ORIGINAL : P_HIGH);
                CHECK(GfxSettings::StartLookReforged() == reforged);
                GfxSettings::SetLookPeek(GfxSettings::PRESET_NONE);
                GfxSettings::SetLookQuality(reforged ? LOOK_1998 : LOOK_REFORGED, P_HIGH);
                CHECK(GfxSettings::StartLookReforged() == reforged);
            }
    // the sharpness rows really were in force (the look alone decides, not UI)
    Start("look = 1998\nUI = 2\nUISTYLE = 0\n", true);
    CHECK(Lv("UI") == 2 && !GfxSettings::StartLookReforged());
    Start("look = reforged\nquality = high\nUI = 0\n", true);
    CHECK(Lv("UI") == 0 && GfxSettings::StartLookReforged());
    // no file yet: the pack decides the look (EffectiveLook), and so this
    Start(nullptr, true);
    CHECK(GfxSettings::StartLookReforged() == (GfxSettings::BasePreset() != P_ORIGINAL));
    Start(nullptr, false);
    CHECK(!GfxSettings::StartLookReforged());
    // the VR presets: VRCLASSIC is the 1998 column (AUTO in VR is STRETCH anyway: gfx.cpp AspectMode)
    Start("preset = vrclassic\n", true);
    CHECK(!GfxSettings::StartLookReforged());
}

int main(int argc, char **argv)
{
    // the "pack" folder
#ifdef _WIN32
    std::system(("mkdir \"" + kPackDir + "\" 2>nul").c_str());
#else
    std::system(("mkdir -p '" + kPackDir + "'").c_str());
#endif
    TestMapping();
    TestMigratePure();
    TestBenchPickPure();
    TestSettingsMigration();
    TestOldReaderCompat();
    TestFirstLaunch();
    TestEnv();
    TestLookSwitchKeep();
    TestVideos();
    TestBenchSkip();
    TestSaveFailure();
    TestSideFile();
    TestArtFollowsLook();
    TestRenderScale();
    TestStartLook();
    if ( argc > 1 )
        TestLegacyWriter(argv[1]);
    std::remove(kSide.c_str());
    std::remove(kFile.c_str());
    std::remove(kMarker.c_str());
    std::printf("gfx_look_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
