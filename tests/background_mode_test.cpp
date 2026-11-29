// In background (src/background_mode.h): the IN BACKGROUND row's values, when the sound is muted and
// restored, when a mission is paused and when that pause is lifted (never the player's own pause, never
// in a network game). Expected values are written out here. No SDL:
//   c++ -std=c++14 -Wall -Isrc tests/background_mode_test.cpp -o background_mode_test && ./background_mode_test
#include "background_mode.h"

#include <cstdio>
#include <string>

using namespace BackgroundMode;

static int failures = 0, checks = 0;

#define CHECK(cond, what) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, std::string(what).c_str(), #cond); failures++; } } while (0)

int main()
{
    // stored values and the row
    CHECK(ParseStored("") == KEEP && ParseStored("0") == KEEP && ParseStored("x") == KEEP && ParseStored("3") == KEEP,
          "absent or unknown = keep running (what the game always did)");
    CHECK(ParseStored("1") == MUTE && ParseStored("2") == PAUSE, "stored values");
    CHECK(Next(KEEP) == MUTE && Next(MUTE) == PAUSE && Next(PAUSE) == KEEP, "one click = the next value, round");
    CHECK(!Mutes(KEEP) && Mutes(MUTE) && Mutes(PAUSE), "who mutes");
    CHECK(Pauses(PAUSE, false) && !Pauses(PAUSE, true) && !Pauses(MUTE, false) && !Pauses(KEEP, false),
          "only PAUSE AND MUTE pauses, never a network game");
    CHECK(std::string(Key(KEEP)) == "keep running" && std::string(Key(PAUSE)) == "pause and mute", "log keys");

    // the window: focus and minimised
    {
        Window w;
        CHECK(!w.Background(), "starts in the foreground");
        w.focus = false;
        CHECK(w.Background(), "focus lost");
        w.focus = true;
        w.minimized = true;
        CHECK(w.Background(), "minimised (still focused on some systems)");
        w.minimized = false;
        CHECK(!w.Background(), "restored");
    }

    // sound
    {
        Sound s;
        CHECK(SoundChange(s, true, KEEP) == 0 && SoundChange(s, false, KEEP) == 0, "keep running: never touched");
        CHECK(SoundChange(s, true, MUTE) == 1 && s.muted, "mute: muted on leaving");
        CHECK(SoundChange(s, true, MUTE) == 0, "a second background event: once only");
        CHECK(SoundChange(s, false, MUTE) == -1 && !s.muted, "restored on coming back");
        CHECK(SoundChange(s, false, MUTE) == 0, "restored once only");
        CHECK(SoundChange(s, true, PAUSE) == 1, "pause and mute mutes too");
        CHECK(SoundChange(s, false, KEEP) == -1, "restored even if the setting changed meanwhile");
        // the setting changes while away, or the window starts in the background: reconciled at once
        CHECK(SoundChange(s, true, MUTE) == 1, "away, MUTE: muted");
        CHECK(SoundChange(s, true, KEEP) == -1 && !s.muted, "still away, the setting set to KEEP RUNNING: sound back now");
        CHECK(SoundChange(s, true, KEEP) == 0, "and nothing more");
        CHECK(SoundChange(s, true, PAUSE) == 1, "still away, set to PAUSE AND MUTE: muted now (no new focus edge needed)");
        CHECK(SoundChange(s, false, PAUSE) == -1, "back in front: restored");
    }

    // the pause gate, frame by frame (what ypaworld_func64__sub4 runs)
    {
        // 1998 behaviour with KEEP RUNNING: Pause pauses, any key continues, the time stamp comes back
        Pause p;
        Gate g = {false, 0, 1000};
        int ev = 0;
        CHECK(GateFrame(p, g, false, KEEP, false, true, true, &ev) == 0 && g.paused && g.pausedStamp == 1000 && ev == EV_KEY_PAUSE,
              "the Pause key pauses, the frame runs");
        g.timeStamp = 5000;
        CHECK(GateFrame(p, g, false, KEEP, false, false, false, &ev) == 1 && g.paused && ev == EV_NONE, "paused frame");
        CHECK(GateFrame(p, g, false, KEEP, false, false, true, &ev) == 1 && !g.paused && g.timeStamp == 1000 && ev == EV_KEY_RESUME,
              "any key continues at the paused time");
        // KEEP RUNNING away: as 1998, a key still continues (nothing changes for players who never touch the row)
        g = {true, 1000, 5000};
        CHECK(GateFrame(p, g, true, KEEP, false, false, true, &ev) == 1 && !g.paused, "keep running: away input as before");
    }
    // hand pause, then away with PAUSE AND MUTE, a hit while away (queued with the focus change, a pad button)
    {
        Pause p;
        Gate g = {true, 1000, 4000};
        int ev = 0;
        CHECK(GateFrame(p, g, true, PAUSE, false, false, false, &ev) == 1 && !p.ours, "away: the player's pause, not ours");
        g.timeStamp = 4100;
        CHECK(GateFrame(p, g, true, PAUSE, false, false, true, &ev) == 1 && g.paused && ev == EV_HELD, "a hit while away is dropped");
        CHECK(g.pausedStamp == 1000 && !p.ours, "the pause keeps its owner and its time stamp");
        g.timeStamp = 4200;
        CHECK(GateFrame(p, g, true, PAUSE, false, true, true, &ev) == 1 && g.paused && !p.ours, "the Pause key too");
        g.timeStamp = 6000;
        CHECK(GateFrame(p, g, false, PAUSE, false, false, false, &ev) == 1 && g.paused && ev == EV_NONE,
              "back in front: still the player's pause");
        CHECK(GateFrame(p, g, false, PAUSE, false, false, true, &ev) == 1 && !g.paused && g.timeStamp == 1000,
              "a key now continues, at the time the player paused");
    }
    // automatic pause, a hit while away
    {
        Pause p;
        Gate g = {false, 0, 2000};
        int ev = 0;
        CHECK(GateFrame(p, g, true, PAUSE, false, false, true, &ev) == 1 && g.paused && p.ours && g.pausedStamp == 2000 &&
              ev == EV_AUTO_PAUSE, "away: paused at 2000, a hit in the same frame changes nothing");
        g.timeStamp = 2500;
        CHECK(GateFrame(p, g, true, PAUSE, false, false, true, &ev) == 1 && g.paused && p.ours && g.pausedStamp == 2000 &&
              ev == EV_HELD, "a later hit while away: dropped, still ours, still 2000");
        g.timeStamp = 3000;
        CHECK(GateFrame(p, g, true, PAUSE, false, false, false, &ev) == 1 && g.pausedStamp == 2000, "no new time stamp while away");
        g.timeStamp = 9000;
        CHECK(GateFrame(p, g, false, PAUSE, false, false, false, &ev) == 0 && !g.paused && g.timeStamp == 2000 && ev == EV_AUTO_LIFT && !p.ours,
              "back: lifted, the mission goes on from 2000");
    }

    // pause: single player
    {
        Pause p;
        CHECK(PauseChange(p, true, PAUSE, false, false) == 1 && p.ours, "paused on leaving");
        CHECK(PauseChange(p, true, PAUSE, false, true) == 0, "stays paused while away");
        CHECK(PauseChange(p, false, PAUSE, false, true) == -1 && !p.ours, "lifted on coming back");
        CHECK(PauseChange(p, false, PAUSE, false, false) == 0, "nothing more");
    }
    // the player's own pause stays
    {
        Pause p;
        CHECK(PauseChange(p, true, PAUSE, false, true) == 0 && !p.ours, "already paused by hand: not ours");
        CHECK(PauseChange(p, false, PAUSE, false, true) == 0, "coming back: the player's pause is kept");
    }
    // a network game is never paused; MUTE and KEEP never pause
    {
        Pause p;
        CHECK(PauseChange(p, true, PAUSE, true, false) == 0 && !p.ours, "network game: no pause");
        CHECK(PauseChange(p, true, MUTE, false, false) == 0 && PauseChange(p, true, KEEP, false, false) == 0, "mute / keep: no pause");
    }
    // our pause lifted some other way (the mission ended): nothing to undo later
    {
        Pause p;
        PauseChange(p, true, PAUSE, false, false);
        CHECK(PauseChange(p, true, PAUSE, false, false) == 1, "a new mission while away is paused too");
        CHECK(p.ours, "and that pause is ours");
        Pause q;
        PauseChange(q, true, PAUSE, false, false);
        q.ours = true;
        CHECK(PauseChange(q, false, PAUSE, false, false) == 0 && !q.ours, "already lifted: nothing done on return");
    }

    std::printf("background_mode_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
