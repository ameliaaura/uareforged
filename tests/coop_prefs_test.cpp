// The player's co-op profile values (src/coop_prefs.h): what the profile writes reads back the same, a missing line
// keeps the default, and a damaged or unknown value keeps the field's declared default instead of turning a choice on
// or off (a typo in "coop_awards" no longer reads as Off, "hardly" no longer reads as Hard).
// No SDL, no engine.
//   c++ -std=c++14 -Wall -Isrc tests/coop_prefs_test.cpp -o coop_prefs_test
#include "coop_prefs.h"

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

using namespace CoopPrefs;

static void Defaults()
{
    const Values v;
    Check(v.awards && !v.hideCodes && v.seatColours == COLOURS_STANDARD && v.pings && v.hostLevel == 1 && v.hostScaling,
          "declared defaults: awards on, codes shown, standard colours, pings on, Normal, scaling on");
}

static void RoundTrip()
{
    // what the profile writes (src/yw_save.cpp) reads back as it was
    for ( int on = 0; on < 2; on++ )
        for ( int def = 0; def < 2; def++ )
            Check(FromOnOff(OnOff(on != 0), def != 0) == (on != 0), std::string("on/off round trip: ") + OnOff(on != 0));
    for ( int c = COLOURS_STANDARD; c <= COLOURS_SAFE; c++ )
        for ( int def = COLOURS_STANDARD; def <= COLOURS_SAFE; def++ )
            Check(FromColoursKey(ColoursKey(c), def) == c, std::string("colours round trip: ") + ColoursKey(c));
    for ( int l = 0; l <= 2; l++ )
        for ( int def = 0; def <= 2; def++ )
            Check(FromLevelKey(LevelKey(l), def) == l, std::string("level round trip: ") + LevelKey(l));
}

static void WrittenForms()
{
    const char *const yes[] = {"on", "ON", " On ", "yes", "1", "true", "TRUE", "on\r\n"};
    const char *const no[] = {"off", "OFF", " Off", "no", "0", "false", "False", "off\r"};
    for ( const char *k : yes )
        Check(FromOnOff(k, false) == true, std::string("true form '") + k + "' reads as on");
    for ( const char *k : no )
        Check(FromOnOff(k, true) == false, std::string("false form '") + k + "' reads as off");
    Check(FromLevelKey("Easy") == 0 && FromLevelKey(" HARD ") == 2 && FromLevelKey("normal", 2) == 1, "levels in any case");
    Check(FromColoursKey("Colour_Blind_Safe") == COLOURS_SAFE && FromColoursKey("color_blind_safe") == COLOURS_SAFE &&
              FromColoursKey("STANDARD", COLOURS_SAFE) == COLOURS_STANDARD,
          "colours in any case, either spelling");
}

static void Damaged()
{
    // the review's examples: each must keep the declared default
    Check(FromLevelKey("hardly") == 1, "'hardly' is not Hard: Normal");
    Check(FromLevelKey("easyish") == 1 && FromLevelKey("") == 1 && FromLevelKey("whatever") == 1, "other unknown levels: Normal");
    Check(FromLevelKey("hardly", 0) == 0, "an unknown level keeps the default given");
    Check(FromColoursKey("unsafe") == COLOURS_STANDARD, "'unsafe' is not the safe palette");
    Check(FromColoursKey("") == COLOURS_STANDARD && FromColoursKey("safe-ish") == COLOURS_STANDARD, "other unknown colours: standard");
    Check(FromColoursKey("unsafe", COLOURS_SAFE) == COLOURS_SAFE, "an unknown colour keeps the default given");
    const char *const typos[] = {"typo", "", "onn", "of", "2", "yes please", "nope", "o n x"};
    for ( const char *k : typos )
    {
        Check(FromOnOff(k, Values().awards) == true, std::string("coop_awards = '") + k + "': stays on");
        Check(FromOnOff(k, Values().hostScaling) == true, std::string("scaling = '") + k + "': stays on");
        Check(FromOnOff(k, Values().pings) == true, std::string("show_pings = '") + k + "': stays on");
        Check(FromOnOff(k, Values().hideCodes) == false, std::string("hide_invite_codes = '") + k + "': stays off");
    }
}

int main()
{
    Defaults();
    RoundTrip();
    WrittenForms();
    Damaged();
    printf("coop_prefs_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
