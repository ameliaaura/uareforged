// Enemy commanders (src/aituning.h): the precedence rule (multiplayer > tuning file > Options switch), the
// parser on broken files, the values put back in range, making the file for "Edit tuning file" and putting it
// aside for "Use the switch instead". No SDL, no game data. POSIX (throw-away files in the given folder).
//   c++ -std=c++14 -Wall -Isrc tests/ai_tuning_test.cpp src/aituning.cpp -o ai_tuning_test
//   ./ai_tuning_test <temp dir> [docs/ai-tuning.example.txt]
#include "aituning.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>

using namespace AITune;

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

static std::string ReadAll(const std::string &p)
{
    std::ifstream f(p.c_str(), std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void WriteAll(const std::string &p, const std::string &t)
{
    std::ofstream f(p.c_str(), std::ios::binary);
    f << t;
}

static int Parse(const std::string &text, Values &v)
{
    std::istringstream in(text);
    return ParseText(in, v, "test");
}

int main(int argc, char **argv)
{
    if ( argc < 2 )
    {
        printf("usage: %s <temp dir> [ai-tuning.example.txt]\n", argv[0]);
        return 2;
    }
    const std::string tmp = std::string(argv[1]) + "/ai_tuning_test." + std::to_string((long)getpid());
    if ( system(("rm -rf '" + tmp + "' && mkdir -p '" + tmp + "'").c_str()) != 0 )
        return 2;

    const Values d;

    // ---- precedence: multiplayer > file > switch ----
    Check(Decide(false, false, CHOICE_1998) == SOURCE_1998, "no file, switch 1998 -> 1998");
    Check(Decide(false, false, CHOICE_SMARTER) == SOURCE_SMARTER, "no file, Smarter -> smarter");
    Check(Decide(true, false, CHOICE_1998) == SOURCE_FILE, "file + 1998 -> the file wins");
    Check(Decide(true, false, CHOICE_SMARTER) == SOURCE_FILE, "file + Smarter -> the file wins");
    Check(Decide(false, true, CHOICE_SMARTER) == SOURCE_NET, "multiplayer + Smarter -> 1998 for everyone");
    Check(Decide(true, true, CHOICE_1998) == SOURCE_NET, "multiplayer + file -> 1998 for everyone");
    Check(Decide(true, true, CHOICE_SMARTER) == SOURCE_NET, "multiplayer + file + Smarter -> 1998 for everyone");
    Check(Decide(false, false, 7) == SOURCE_1998, "an unknown switch value -> 1998");

    // ---- the switch's profile text ----
    Check(ChoiceFromKey("smarter") == CHOICE_SMARTER && ChoiceFromKey(" SMARTER ") == CHOICE_SMARTER, "smarter read");
    Check(ChoiceFromKey("1998") == CHOICE_1998 && ChoiceFromKey("") == CHOICE_1998 && ChoiceFromKey("yes") == CHOICE_1998,
          "anything else reads as 1998");
    Check(ChoiceFromKey(ChoiceKey(CHOICE_SMARTER)) == CHOICE_SMARTER && ChoiceFromKey(ChoiceKey(CHOICE_1998)) == CHOICE_1998,
          "key round trip");
    SetChoice(42);
    Check(Choice() == CHOICE_1998, "SetChoice: an unknown value is 1998");
    Check(d.CommanderMode == COMMANDER_CLASSIC, "built-in commander = classic");

    // ---- the parser ----
    {
        Values v;
        Check(Parse("", v) == 0 && v.CommanderMode == COMMANDER_INFLUENCE, "an empty file = influence, built-in values");
        Values w = d;
        w.CommanderMode = COMMANDER_INFLUENCE;
        Check(Equal(v, w), "an empty file keeps every built-in value");
    }
    {
        Values v;
        Parse("commander = classic\n", v);
        Check(v.CommanderMode == COMMANDER_CLASSIC, "commander = classic");
        Check(Equal(v, d), "commander = classic alone = the built-in values");
    }
    {
        // garbage of every kind: no crash, warnings, nothing out of range
        std::string junk = "\xEF\xBB\xBF" "aggr.recon = 30\r\n"            // byte order mark + CRLF: still read
                           "no equals sign here\n"
                           "= 5\n"
                           "aggr.conquer =\n"
                           "aggr.conquer = 12abc\n"
                           "aggr.defense = 99999999999999999999\n"
                           "force.conquer_min = 1e5\n"
                           "morale.fight_ratio = nan\n"
                           "morale.rally_ratio = inf\n"
                           "influence.spread = 1e999\n"
                           "desire.radar.coverage_div = 0\n"
                           "influence.threat_norm = -3\n"
                           "influence.threat_decay = 2\n"
                           "commander.delay_scale = 500\n"
                           "desire.conquer.base = 1e300\n"
                           "cadence.layer1_ms = -50\n"
                           "commander = sideways\n"
                           "some.unknown.key = 1\n";
        junk += std::string("\x01\x02\xff\xfe = \x80\n", 9);
        junk += std::string(100000, 'x') + "\n";
        Values v;
        const int warn = Parse(junk, v);
        Check(warn >= 15, "garbage: warned");
        Check(v.AggrRecon == 30, "a byte order mark and CRLF do not hide the first key");
        Check(v.AggrConquer == d.AggrConquer, "bad whole numbers keep the built-in value");
        Check(v.AggrDefense == d.AggrDefense, "an overflowing number keeps the built-in value");
        Check(v.ForceConquerMin == d.ForceConquerMin, "1e5 is not a whole number");
        Check(v.MoraleFightRatio == d.MoraleFightRatio && v.MoraleRallyRatio == d.MoraleRallyRatio, "nan / inf refused");
        Check(v.InfluenceSpread == d.InfluenceSpread, "1e999 refused");
        Check(v.DesireRadarCoverageDiv == 1, "a zero divisor becomes 1");
        Check(v.InfluenceThreatNorm == d.InfluenceThreatNorm, "threat_norm <= 0 back to the built-in value");
        Check(v.InfluenceThreatDecay == 1.0, "threat_decay above 1 clamped");
        Check(v.DelayScale == 100.0, "delay_scale clamped");
        Check(v.DesireConquerBase == d.DesireConquerBase, "an absurd size back to the built-in value");
        Check(v.CadenceLayer1Ms == 0, "a negative tick clamped to 0");
        Check(v.CommanderMode == COMMANDER_INFLUENCE, "a bad commander value keeps influence");
    }

    // ---- the built-in values written out, and the shipped example: both read back as the built-in values ----
    {
        Values v;
        Check(Parse(DefaultsText(), v) == 0, "DefaultsText reads back without a warning");
        Values w = d;
        w.CommanderMode = COMMANDER_INFLUENCE;
        Check(Equal(v, w), "DefaultsText = the built-in values + influence");
    }
    if ( argc > 2 )
    {
        Values v;
        std::ifstream f(argv[2]);
        Check(f.is_open(), "the shipped example opens");
        Check(ParseText(f, v, argv[2]) == 0, "the shipped example reads without a warning");
        Values w = d;
        w.CommanderMode = COMMANDER_INFLUENCE;
        Check(Equal(v, w), "the shipped example = the built-in values + influence (Smarter)");
    }

    // ---- making the file (Edit tuning file) ----
    const std::string path = tmp + "/ai-tuning.txt";
    {
        const std::string ex = tmp + "/example.txt";
        WriteAll(ex, "# example\ncommander = influence\naggr.recon = 26\n");
        Check(EnsureFile(path, {tmp + "/missing.txt", ex}) == ENSURE_FROM_EXAMPLE, "made from the first example found");
        Check(ReadAll(path) == ReadAll(ex), "a byte copy of the example");
        WriteAll(path, "aggr.recon = 33\n"); // the player's edit
        Check(EnsureFile(path, {ex}) == ENSURE_EXISTED, "an existing file is left alone");
        Check(ReadAll(path) == "aggr.recon = 33\n", "... and its edits kept");
        remove(path.c_str());
        Check(EnsureFile(path, {tmp + "/missing.txt"}) == ENSURE_FROM_DEFAULTS, "no example: the built-in values");
        Check(ReadAll(path) == DefaultsText(), "... with their comments");
        Check(EnsureFile(tmp + "/no/such/dir/ai-tuning.txt", {}) == ENSURE_FAILED, "an unwritable place fails");
    }

    // ---- putting it aside (Use the switch instead) ----
    {
        WriteAll(path, "aggr.recon = 33\n");
        Check(OffPath(path) == tmp + "/ai-tuning.off.txt", "aside name");
        const std::string off = TurnOff(path);
        Check(off == tmp + "/ai-tuning.off.txt", "renamed to ai-tuning.off.txt");
        Check(!FileExists(path) && ReadAll(off) == "aggr.recon = 33\n", "moved, edits intact");
        WriteAll(path, "aggr.recon = 44\n");
        const std::string off2 = TurnOff(path);
        Check(off2 == tmp + "/ai-tuning.off-2.txt", "an existing aside file is never overwritten");
        Check(ReadAll(off) == "aggr.recon = 33\n" && ReadAll(off2) == "aggr.recon = 44\n", "both kept");
        Check(TurnOff(path).empty(), "nothing to put aside: nothing happens");
        // Edit tuning file afterwards gives the player's own file back
        Check(EnsureFile(path, {}) == ENSURE_RESTORED, "the put-aside file comes back");
        Check(ReadAll(path) == "aggr.recon = 33\n" && !FileExists(off), "... with its edits");
    }

    // ---- what the system opener gets, where the example is looked for ----
    Check(FileUrl("/srv/a b/UA Reforged/ai-tuning.txt") == "file:///srv/a%20b/UA%20Reforged/ai-tuning.txt", "file URL");
    Check(FileUrl("C:\\Games\\x y\\ai-tuning.txt") == "file:///C:/Games/x%20y/ai-tuning.txt", "file URL, Windows path");
    Check(FileUrl("/t/caf\xc3\xa9#1.txt") == "file:///t/caf%C3%A9%231.txt", "file URL, non-ASCII and #");
    {
        const std::vector<std::string> c = ExampleCandidates("/A/UA Reforged.app/Contents/MacOS/");
        Check(c.size() >= 3 && c[0] == "/A/UA Reforged.app/Contents/MacOS/../Resources/ai-tuning.example.txt", "macOS place");
        const std::vector<std::string> w = ExampleCandidates("C:\\UA Reforged\\engine\\");
        Check(w[1] == "C:\\UA Reforged\\engine\\../ai-tuning.example.txt", "Windows place");
        const std::vector<std::string> l = ExampleCandidates("/tmp/.mount/usr/bin");
        Check(l[2] == "/tmp/.mount/usr/bin/../share/ua-reforged/ai-tuning.example.txt", "Linux place");
    }

    // ---- every mission start ----
    {
        setenv("UA_AI_TUNING", path.c_str(), 1);
        Check(FilePath() == path, "UA_AI_TUNING names the file");
        WriteAll(path, "aggr.recon = 31\n");
        SetChoice(CHOICE_1998);
        Check(Apply(false) == SOURCE_FILE && g.CommanderMode == COMMANDER_INFLUENCE && g.AggrRecon == 31, "file present: the file");
        WriteAll(path, "aggr.recon = 32\ncommander = classic\n");
        Check(Apply(false) == SOURCE_FILE && g.AggrRecon == 32 && g.CommanderMode == COMMANDER_CLASSIC,
              "the file is read again at the next mission");
        Check(Apply(true) == SOURCE_NET && Equal(g, d), "multiplayer: the built-in values, classic, file not used");
        remove(path.c_str());
        Check(Apply(false) == SOURCE_1998 && Equal(g, d), "no file, 1998: exactly the built-in values");
        SetChoice(CHOICE_SMARTER);
        Values w = d;
        w.CommanderMode = COMMANDER_INFLUENCE;
        Check(Apply(false) == SOURCE_SMARTER && Equal(g, w), "no file, Smarter: influence with the built-in values");
        SetChoice(CHOICE_1998);
        Check(Apply(false) == SOURCE_1998 && Equal(g, d), "back to 1998");
        unsetenv("UA_AI_TUNING");
    }

    system(("rm -rf '" + tmp + "'").c_str());
    printf("ai tuning: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
