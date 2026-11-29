// Frame rate limit (src/frame_limit.h): what the FRAME RATE LIMIT row shows for every gfx.maxfps
// value, its cycle, what OK stores, when a stored choice applies and when a hand edit of NUCLEUS.INI
// wins, and how screen sync bounds the rate. Expected values are written out here, never taken from
// the code under test. No SDL:
//   c++ -std=c++14 -Wall -Isrc tests/frame_limit_test.cpp -o frame_limit_test && ./frame_limit_test
#include "frame_limit.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace FrameLimit;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, std::string(what).c_str(), #cond); failures++; } } while (0)

// one start: NUCLEUS.INI says ini, display.txt holds (stored, storedIni); the player leaves the row
// or clicks it `clicks` times and presses OK. Returns the value in force and what display.txt holds.
struct After
{
    int value;
    int stored;
    int storedIni;
};

static After Session(int ini, int stored, int storedIni, int clicks)
{
    const int shown = Effective(ini, stored, storedIni);
    if ( !StoredApplies(ini, stored, storedIni) )
        stored = storedIni = NONE;   // a stale choice is dropped at start
    int row = shown;
    for (int i = 0; i < clicks; i++)
        row = Next(row, ini);
    int value = shown;
    const int req = OkRequest(shown, row);
    if ( req != NONE )
    {
        value = req;
        if ( NeedsStore(ini, req) )
        {
            stored = req;
            storedIni = ini;
        }
        else
            stored = storedIni = NONE;
    }
    return {value, stored, storedIni};
}

int main()
{
    // gfx.maxfps on the row
    CHECK(FromIni(60) == SCREEN, "60 = the screen's rate (the package's value)");
    CHECK(FromIni(-1) == SCREEN && FromIni(-30) == SCREEN, "negative = the screen's rate");
    CHECK(FromIni(0) == UNLIMITED, "0 = unlimited");
    CHECK(FromIni(30) == 30 && FromIni(120) == 120, "30 and 120 are row steps");
    CHECK(FromIni(144) == 144 && FromIni(75) == 75, "other numbers kept");
    CHECK(FromIni(5000) == 1000, "never above 1000");
    CHECK(Normalize(60) == 60, "a row value of 60 is a real 60");
    CHECK(Normalize(-7) == SCREEN && Normalize(0) == UNLIMITED, "row value forms");

    // stored values
    CHECK(ParseStored("") == NONE && ParseStored("x") == NONE && ParseStored("-") == NONE && ParseStored("1e3") == NONE,
          "garbage = nothing stored");
    CHECK(ParseStored("-1") == -1 && ParseStored("0") == 0 && ParseStored("120") == 120, "numbers read");
    CHECK(ParseStored("-2") == -2 && ParseStored("-2") != NONE, "-2 is a real gfx.maxfps, not the nothing-stored marker");
    CHECK(ParseStored("2147483647") == 2147483647 && ParseStored("-2147483648") == NONE && ParseStored("99999999999") == NONE,
          "range: the marker itself and overflow are not values");

    // a choice made against gfx.maxfps = -2 (SCREEN by a negative number) is kept while the INI says -2
    {
        After a = Session(-2, NONE, NONE, 1);
        CHECK(a.value == 30 && a.stored == 30 && a.storedIni == -2, "30 stored against -2");
        CHECK(StoredApplies(-2, a.stored, a.storedIni) && Effective(-2, a.stored, a.storedIni) == 30, "and applies at the next start");
        CHECK(!StoredApplies(-1, a.stored, a.storedIni), "-2 -> -1 is an edit");
    }

    // the cycle
    {
        const std::vector<int> c = Cycle(SCREEN, 60);
        CHECK(c == std::vector<int>({SCREEN, 30, 60, 120, UNLIMITED}), "the row's own five steps");
        CHECK(Next(SCREEN, 60) == 30 && Next(30, 60) == 60 && Next(60, 60) == 120 && Next(120, 60) == UNLIMITED &&
              Next(UNLIMITED, 60) == SCREEN, "one click = the next step, round");
        const std::vector<int> c144 = Cycle(144, 144);
        CHECK(c144 == std::vector<int>({SCREEN, 30, 60, 120, 144, UNLIMITED}), "the INI's 144 joins the cycle in order");
        CHECK(Next(144, 144) == UNLIMITED && Next(120, 144) == 144, "and can be stepped back to");
        const std::vector<int> c75 = Cycle(SCREEN, 75);
        CHECK(c75 == std::vector<int>({SCREEN, 30, 60, 75, 120, UNLIMITED}), "75 sits between 60 and 120");
        CHECK(Next(45, 60) == 60, "an unlisted current value (stored by hand) steps on to the next number");
        CHECK(Listed(SCREEN) && Listed(30) && Listed(60) && Listed(120) && Listed(UNLIMITED) && !Listed(144), "listed steps");
    }

    // nothing touched: never a change or a store
    for (int ini : {60, -1, 0, 30, 120, 144, 2000})
    {
        const After a = Session(ini, NONE, NONE, 0);
        CHECK(a.value == FromIni(ini) && a.stored == NONE && a.storedIni == NONE, "untouched row, ini " + std::to_string(ini));
    }

    // choices against the package's 60
    {
        After a = Session(60, NONE, NONE, 2);   // SCREEN -> 30 -> 60
        CHECK(a.value == 60 && a.stored == 60 && a.storedIni == 60, "a real 60 is stored (the INI's 60 is SCREEN)");
        After b = Session(60, a.stored, a.storedIni, 0);
        CHECK(b.value == 60 && b.stored == 60, "kept at the next start");
        After c = Session(60, a.stored, a.storedIni, 3);   // 60 -> 120 -> UNLIMITED -> SCREEN
        CHECK(c.value == SCREEN && c.stored == NONE && c.storedIni == NONE, "back to SCREEN: nothing stored");
        After d = Session(60, NONE, NONE, 4);
        CHECK(d.value == UNLIMITED && d.stored == 0 && d.storedIni == 60, "UNLIMITED stored as 0");
    }

    // a hand-set unlisted value is shown and kept
    {
        After a = Session(144, NONE, NONE, 0);
        CHECK(a.value == 144 && a.stored == NONE, "144 shown and kept, nothing stored");
        After b = Session(144, NONE, NONE, 1);
        CHECK(b.value == UNLIMITED && b.stored == 0 && b.storedIni == 144, "a step from 144 is the player's choice");
        After c = Session(144, b.stored, b.storedIni, 5);   // UNLIMITED -> SCREEN -> 30 -> 60 -> 120 -> 144
        CHECK(c.value == 144 && c.stored == NONE, "stepping back to the INI's 144 clears the choice");
    }

    // a hand edit of gfx.maxfps after a choice wins
    {
        After a = Session(60, NONE, NONE, 1);   // 30 chosen against 60
        CHECK(a.stored == 30 && a.storedIni == 60, "30 stored against 60");
        CHECK(!StoredApplies(-1, a.stored, a.storedIni) && Effective(-1, a.stored, a.storedIni) == SCREEN,
              "60 -> -1 by hand (SCREEN on purpose): the edit wins over the stored 30");
        After e = Session(-1, a.stored, a.storedIni, 0);
        CHECK(e.value == SCREEN && e.stored == NONE && e.storedIni == NONE, "and the stored 30 is dropped");
        CHECK(!StoredApplies(120, a.stored, a.storedIni) && Effective(120, a.stored, a.storedIni) == 120, "edited to 120: the edit wins");
        After b = Session(120, a.stored, a.storedIni, 0);
        CHECK(b.value == 120 && b.stored == NONE, "and the old choice is dropped");
        CHECK(Effective(0, 120, 0) == 120 && Effective(30, 120, 0) == 30, "a choice made against 0 lasts while the INI says 0");
    }

    // what goes to fpsLimitter and the rate in effect with screen sync
    CHECK(Cap(SCREEN) == -1 && Cap(UNLIMITED) == 0 && Cap(60) == 60 && Cap(120) == 120, "the cap given exactly");
    CHECK(RateInEffect(SCREEN, true, 60) == 60 && RateInEffect(SCREEN, false, 144) == 144, "SCREEN = the refresh rate");
    CHECK(RateInEffect(120, true, 60) == 60, "120 with sync on a 60 Hz screen: 60");
    CHECK(RateInEffect(120, false, 60) == 120, "120 without sync: 120");
    CHECK(RateInEffect(UNLIMITED, true, 144) == 144, "unlimited with sync: the screen's 144");
    CHECK(RateInEffect(UNLIMITED, false, 144) == 0, "unlimited without sync: no limit");
    CHECK(RateInEffect(30, true, 144) == 30, "30 stays 30 with sync");
    CHECK(RateInEffect(SCREEN, true, 0) == 60, "an unknown refresh rate counts as 60");

    // OK
    CHECK(OkRequest(SCREEN, SCREEN) == NONE && OkRequest(NONE, 30) == NONE, "untouched / not shown: nothing asked");
    CHECK(OkRequest(SCREEN, 120) == 120 && OkRequest(144, UNLIMITED) == UNLIMITED, "changed: the row's value");

    // movies: a chosen number limits how often frames are presented, SCREEN / UNLIMITED never
    {
        CHECK(MovieCap(SCREEN) == 0 && MovieCap(UNLIMITED) == 0 && MovieCap(30) == 30 && MovieCap(144) == 144, "movie caps");
        auto run = [](double srcFps, int cap, int seconds, int *skipped) {
            MoviePacer m;
            const int n = (int)(srcFps * seconds);
            for (int i = 0; i < n; i++)
                m.Present((uint32_t)(i * 1000.0 / srcFps), cap);   // whole ms, rounded down as the player has them
            *skipped = m.skipped;
            return m.shown;
        };
        int sk = 0;
        CHECK(run(60, 30, 10, &sk) == 300 && sk == 300, "a 60 fps clip at 30: every other frame, 30 a second");
        CHECK(run(60, 60, 10, &sk) == 600 && sk == 0, "a 60 fps clip at 60: every frame");
        CHECK(run(60, 0, 10, &sk) == 600 && sk == 0, "SCREEN / UNLIMITED: every frame, as before");
        CHECK(run(25, 30, 10, &sk) == 250 && sk == 0, "a 25 fps clip at 30: every frame");
        CHECK(run(30000.0 / 1001, 30, 10, &sk) == 299 && sk == 0, "a 29.97 fps clip at 30: every frame");
        CHECK(run(30, 30, 10, &sk) == 300 && sk == 0, "a 30 fps clip at 30: every frame");
        const int s120 = run(120, 30, 10, &sk);
        CHECK(s120 >= 299 && s120 <= 301, "a 120 fps clip at 30: 30 a second");
        const int s50 = run(50, 30, 10, &sk);
        CHECK(s50 >= 299 && s50 <= 301, "a 50 fps clip at 30: 30 a second");
        CHECK(s50 <= 301, "never above the cap");
        // a jump in the stream does not let frames bunch up or stall
        MoviePacer m;
        CHECK(m.Present(0, 30) && !m.Present(10, 30) && m.Present(5000, 30) && !m.Present(5010, 30) && m.Present(5034, 30),
              "after a jump the slots start afresh");
    }

    // waiting for the next frame: tests/frame_pacer_test.cpp

    CHECK(Key(SCREEN) == "screen" && Key(UNLIMITED) == "unlimited" && Key(144) == "144", "log keys");

    std::printf("frame_limit_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
