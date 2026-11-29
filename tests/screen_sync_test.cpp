// Screen sync (src/screen_sync.h): what the SCREEN SYNC row shows for every gfx.vsync value,
// what OK makes of a switched or untouched row, when the row's stored choice applies and when a
// hand edit of NUCLEUS.INI wins. Expected values are written out here, never taken from the code
// under test. No SDL:
//   c++ -std=c++14 -Wall -Isrc tests/screen_sync_test.cpp -o screen_sync_test && ./screen_sync_test
#include "screen_sync.h"

#include <cstdio>
#include <string>

using namespace ScreenSync;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, std::string(what).c_str(), #cond); failures++; } } while (0)

// one start: NUCLEUS.INI says ini, display.txt holds (stored, storedIni); the player leaves the row
// as shown or switches it once and clicks OK. Returns the value in force afterwards and what
// display.txt holds then (-1, -1 = nothing).
struct After
{
    int value;
    int stored;
    int storedIni;
};

static After Session(int ini, int stored, int storedIni, bool toggle)
{
    const int now = Effective(ini, stored, storedIni);
    if ( !StoredApplies(ini, stored, storedIni) )
        stored = storedIni = -1;   // a stale choice is dropped at start
    const bool row = RowOn(now) != toggle;
    const int v = AfterOk(now, row);
    if ( v != now )
    {
        if ( NeedsStore(ini, v) )
        {
            stored = v;
            storedIni = Normalize(ini);
        }
        else
            stored = storedIni = -1;
    }
    return {v, stored, storedIni};
}

int main()
{
    // gfx.vsync as the engine has always applied it: 0, 1, 2; anything else is 1
    CHECK(Normalize(0) == 0, "0 off");
    CHECK(Normalize(1) == 1, "1 on");
    CHECK(Normalize(2) == 2, "2 adaptive");
    CHECK(Normalize(3) == 1, "3 counts as on");
    CHECK(Normalize(-1) == 1, "-1 counts as on");
    CHECK(Normalize(99) == 1, "99 counts as on");

    // the row: ON for 1 and 2, OFF for 0
    CHECK(!RowOn(0), "0 shows OFF");
    CHECK(RowOn(1), "1 shows ON");
    CHECK(RowOn(2), "2 shows ON");
    CHECK(RowOn(7), "7 shows ON");

    // OK: unchanged unless switched; OFF -> 0, ON (again) -> 1; 2 kept while the row stays ON
    CHECK(AfterOk(1, true) == 1, "1 untouched");
    CHECK(AfterOk(0, false) == 0, "0 untouched");
    CHECK(AfterOk(2, true) == 2, "2 untouched stays adaptive");
    CHECK(AfterOk(1, false) == 0, "1 switched off");
    CHECK(AfterOk(2, false) == 0, "2 switched off");
    CHECK(AfterOk(0, true) == 1, "0 switched on");

    // stored values in display.txt
    CHECK(ParseStored("0") == 0, "stored 0");
    CHECK(ParseStored("1") == 1, "stored 1");
    CHECK(ParseStored("2") == 2, "stored 2");
    CHECK(ParseStored("") == -1, "cleared");
    CHECK(ParseStored("3") == -1, "3 is not a stored value");
    CHECK(ParseStored("on") == -1, "words are not stored values");

    // the value in force
    CHECK(Effective(1, -1, -1) == 1, "nothing stored: the default 1");
    CHECK(Effective(0, -1, -1) == 0, "nothing stored: a hand-set 0 stays 0");
    CHECK(Effective(2, -1, -1) == 2, "nothing stored: a hand-set 2 stays 2");
    CHECK(Effective(1, 0, 1) == 0, "row OFF stored against 1, ini still 1: off");
    CHECK(Effective(0, 0, 1) == 0, "row OFF stored against 1, ini edited to 0: 0 (the edit)");
    CHECK(Effective(2, 0, 1) == 2, "row OFF stored against 1, ini edited to 2: 2 (the edit wins)");
    CHECK(Effective(0, 1, 0) == 1, "row ON stored against 0, ini still 0: on");
    CHECK(Effective(1, 1, 0) == 1, "row ON stored against 0, ini edited to 1: 1");
    CHECK(Effective(2, 0, 2) == 0, "row OFF stored against 2: off");
    CHECK(Effective(5, 0, 1) == 0, "ini 5 counts as 1: the choice made against 1 applies");
    CHECK(Effective(1, 0, -1) == 1, "a value without its ini value does not apply");
    CHECK(Effective(1, -1, 1) == 1, "an ini value without a value does not apply");

    // whether a value is stored
    CHECK(!NeedsStore(1, 1), "same as ini: not stored");
    CHECK(NeedsStore(1, 0), "off against 1: stored");
    CHECK(NeedsStore(2, 1), "on (1) against 2: stored");
    CHECK(!NeedsStore(7, 1), "1 against 7 (= 1): not stored");

    // whole starts
    {
        // the default player never touches the row: sync on, nothing stored
        After a = Session(1, -1, -1, false);
        CHECK(a.value == 1 && a.stored == -1 && a.storedIni == -1, "default untouched");
        // switches it off: 0, stored against 1; next start: still off
        a = Session(1, -1, -1, true);
        CHECK(a.value == 0 && a.stored == 0 && a.storedIni == 1, "default switched off");
        CHECK(Effective(1, a.stored, a.storedIni) == 0, "off kept at the next start");
        // and on again: 1 = ini, the stored choice is cleared
        a = Session(1, a.stored, a.storedIni, true);
        CHECK(a.value == 1 && a.stored == -1 && a.storedIni == -1, "on again clears the choice");
    }
    {
        // a hand-set 0: shows OFF, never flipped back by an OK that leaves the row alone
        After a = Session(0, -1, -1, false);
        CHECK(a.value == 0 && a.stored == -1, "hand-set 0 untouched");
        a = Session(0, -1, -1, true);
        CHECK(a.value == 1 && a.stored == 1 && a.storedIni == 0, "hand-set 0 switched on: 1, stored");
    }
    {
        // a hand-set 2: shows ON and stays 2; OFF gives 0; ON again gives 1
        After a = Session(2, -1, -1, false);
        CHECK(a.value == 2 && a.stored == -1, "hand-set 2 untouched stays 2");
        a = Session(2, -1, -1, true);
        CHECK(a.value == 0 && a.stored == 0 && a.storedIni == 2, "hand-set 2 switched off: 0");
        a = Session(2, a.stored, a.storedIni, true);
        CHECK(a.value == 1 && a.stored == 1 && a.storedIni == 2, "then on again: 1 (not 2)");
        CHECK(Effective(2, a.stored, a.storedIni) == 1, "1 kept at the next start");
    }
    {
        // a stored OFF, then the player edits gfx.vsync by hand: the edit wins, the old choice is dropped
        After a = Session(2, 0, 1, false);
        CHECK(a.value == 2 && a.stored == -1 && a.storedIni == -1, "edit to 2 wins over a stored off");
        // editing back to 1 later does not bring the dropped choice back
        CHECK(Effective(1, a.stored, a.storedIni) == 1, "the dropped choice stays dropped");
    }

    // applying a value: the request, the adaptive fallback, the read-back interval
    CHECK(Request(0) == 0 && Request(1) == 1 && Request(2) == -1 && Request(9) == 1, "requests");
    CHECK(NeedsFallback(2, -1), "adaptive refused: retry with 1");
    CHECK(!NeedsFallback(2, 0), "adaptive accepted: no retry");
    CHECK(!NeedsFallback(0, -1) && !NeedsFallback(1, -1), "only adaptive falls back");
    CHECK(FromInterval(0) == 0 && FromInterval(1) == 1 && FromInterval(2) == 1 && FromInterval(-1) == 2, "read-back intervals");
    {
        // OFF accepted
        Applied a = Resolve(false, 0, 0, 0, 0);
        CHECK(a.inEffect == 0 && !a.refused && !a.sdlError, "off accepted");
        // OFF refused (GLX with only SGI swap control: 0 is rejected, 1 stays)
        a = Resolve(false, 0, -1, 0, 1);
        CHECK(a.inEffect == 1 && a.refused && a.sdlError, "off refused: on stays in effect, error logged");
        // OFF "accepted" but the driver forces sync (read back 1): what is in effect counts
        a = Resolve(false, 0, 0, 0, 1);
        CHECK(a.inEffect == 1 && a.refused && !a.sdlError, "driver override: read-back wins");
        // ON refused, read back 0
        a = Resolve(false, 1, -1, 0, 0);
        CHECK(a.inEffect == 0 && a.refused && a.sdlError, "on refused");
        // adaptive refused, plain sync accepted: ON, not a refusal
        a = Resolve(false, 2, -1, 0, 1);
        CHECK(a.inEffect == 1 && !a.refused && !a.sdlError, "adaptive falls back to on");
        // adaptive and the fallback both refused, interval 0 stays
        a = Resolve(false, 2, -1, -1, 0);
        CHECK(a.inEffect == 0 && a.refused && a.sdlError, "adaptive and fallback refused");
        // adaptive accepted
        a = Resolve(false, 2, 0, 0, -1);
        CHECK(a.inEffect == 2 && !a.refused, "adaptive accepted");
        // hidden window: always unsynced on purpose; the value asked for counts, nothing refused
        a = Resolve(true, 1, 0, 0, 0);
        CHECK(a.inEffect == 1 && !a.refused && !a.sdlError, "hidden: on counts as in effect");
        a = Resolve(true, 0, 0, 0, 0);
        CHECK(a.inEffect == 0 && !a.refused, "hidden: off");
    }

    // Options OK: an untouched row never asks or stores, whatever happened meanwhile
    CHECK(OkRequest(true, true, 1) == -1, "untouched ON");
    CHECK(OkRequest(false, false, 0) == -1, "untouched OFF");
    CHECK(OkRequest(true, true, 0) == -1, "untouched, though gfx.vsync became 0 after Options opened");
    CHECK(OkRequest(false, false, 1) == -1, "untouched, though the setting became 1 after Options opened");
    CHECK(OkRequest(true, false, 2) == 0, "switched off from adaptive");
    CHECK(OkRequest(false, true, 0) == 1, "switched on");
    // what OK stores
    CHECK(OkStore(1, 0, 0) == STORE_SET, "off accepted against 1: stored");
    CHECK(OkStore(1, 1, 1) == STORE_CLEAR, "on accepted against 1: cleared");
    CHECK(OkStore(1, 0, 1) == STORE_KEEP, "off refused: nothing stored");
    CHECK(OkStore(0, 1, 0) == STORE_KEEP, "on refused against 0: nothing stored");
    CHECK(OkStore(2, 1, 1) == STORE_SET, "on against 2 accepted: 1 stored");
    CHECK(OkStore(2, 0, 2) == STORE_KEEP, "off refused, adaptive stays: nothing stored");

    // a stored choice is checked against gfx.vsync each time pacing is resolved
    {
        int stored = 0, storedIni = 1;   // OFF chosen against 1
        CHECK(Effective(1, stored, storedIni) == 0, "start: the choice applies");
        // the INI is read again with 2 while the game runs (a mission start), then the benchmark ends
        CHECK(!StoredApplies(2, stored, storedIni) && Effective(2, stored, storedIni) == 2, "benchmark end: the INI's 2 wins");
        stored = storedIni = -1;         // the choice is dropped
        CHECK(Effective(1, stored, storedIni) == 1, "the INI changed back: the dropped choice stays dropped");
        // no stored choice: whatever the INI was read with last applies (as before the row existed)
        CHECK(Effective(0, -1, -1) == 0 && Effective(2, -1, -1) == 2, "no choice: the latest INI value");
    }

    std::printf("screen_sync_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
