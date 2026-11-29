#ifndef BACKGROUND_MODE_H_INCLUDED
#define BACKGROUND_MODE_H_INCLUDED

// What the game does while its window is in the background (another window has the focus, or the
// game is minimised): the IN BACKGROUND row of Options > Display and compatibility. Header only, no
// game or SDL headers, so tests/background_mode_test.cpp can check every rule.
//
// KEEP RUNNING (the default, and what the game always did): nothing changes. MUTE: the sound goes
// silent (OpenAL's master gain to 0) and comes back at exactly its previous gain. PAUSE AND MUTE: muted,
// and a single-player mission is paused with the game's own pause; a network game is never paused
// (muted only). When the window comes back, the sound returns and only a pause made here is lifted:
// a mission the player had paused by hand stays paused. Videos are muted with the rest (their sound
// goes through the same OpenAL output); they are not held.
//
// Stored in the settings folder's display.txt ("background = 0 / 1 / 2"); absent = KEEP RUNNING.
// Desktop flat builds only: the VR runtime owns focus in VR builds.

#include <string>
#include <cstdint>

#if !defined(__ANDROID__) && !defined(UA_VR_ENABLED)
#define UA_BACKGROUND_ROW 1
#else
#define UA_BACKGROUND_ROW 0
#endif

namespace BackgroundMode
{
enum Mode { KEEP = 0, MUTE = 1, PAUSE = 2, COUNT = 3 };

// display.txt "background": "0", "1", "2"; anything else (absent, empty, garbage) = KEEP
inline int ParseStored(const std::string &s)
{
    if ( s == "1" )
        return MUTE;
    if ( s == "2" )
        return PAUSE;
    return KEEP;
}

inline int Normalize(int m)
{
    return (m == MUTE || m == PAUSE) ? m : KEEP;
}

// one click on the row
inline int Next(int m)
{
    return (Normalize(m) + 1) % COUNT;
}

inline bool Mutes(int m)
{
    return Normalize(m) != KEEP;
}

// the mission is paused while in the background (single player only)
inline bool Pauses(int m, bool netGame)
{
    return Normalize(m) == PAUSE && !netGame;
}

// The window is in the background: no input focus, or minimised. SDL reports the two separately.
struct Window
{
    bool focus = true;
    bool minimized = false;
    bool Background() const { return !focus || minimized; }
};

// The sound side, for one change of the window between foreground and background (the caller keeps it).
struct Sound
{
    bool muted = false;   // muted here (the gain to restore is kept by the audio device)
};

// what the window's state (or a changed setting) means for the sound: +1 mute now, -1 restore now, 0 nothing.
// Called on every change of the window, when the setting changes and when the window is made (it can start in
// the background); repeated calls with the same state do nothing.
inline int SoundChange(Sound &s, bool background, int mode)
{
    if ( background && !s.muted && Mutes(mode) )
    {
        s.muted = true;
        return 1;
    }
    if ( s.muted && (!background || !Mutes(mode)) )
    {
        s.muted = false;   // back in front, or the setting no longer mutes
        return -1;
    }
    return 0;
}

// The pause side, checked every mission frame (the game's pause is taken and lifted in the frame).
struct Pause
{
    bool ours = false;    // the mission is paused because the window went to the background
};

// +1 pause the mission now, -1 lift the pause now, 0 nothing. paused = the game's pause flag this frame.
inline int PauseChange(Pause &p, bool background, int mode, bool netGame, bool paused)
{
    if ( p.ours && !paused )
        p.ours = false;   // lifted some other way (the mission ended, a key): nothing more to undo
    if ( background && !paused && Pauses(mode, netGame) )
    {
        p.ours = true;
        return 1;
    }
    if ( !background && p.ours )
    {
        p.ours = false;
        return -1;
    }
    return 0;
}

// While away with PAUSE AND MUTE (single player), input never lifts a pause, the player's own or ours: a hit
// queued with the focus change or a controller button pressed while away is dropped, and the pause keeps its
// owner and its time stamp until the window is back.
inline bool HoldsPause(bool background, int mode, bool netGame)
{
    return background && Pauses(mode, netGame);
}

// The mission's pause gate, one frame (ypaworld_func64__sub4 runs it; a network game never gets here). paused,
// pausedStamp and timeStamp are the game's own pause flag, the time it was paused at and this frame's time.
struct Gate
{
    bool paused;
    uint32_t pausedStamp;
    uint32_t timeStamp;
};

enum Event { EV_NONE = 0, EV_AUTO_PAUSE, EV_AUTO_LIFT, EV_KEY_PAUSE, EV_KEY_RESUME, EV_HELD };

// pauseKey: the Pause key / hotkey this frame; anyKey: any key hit this frame. Returns 0 when the mission frame
// runs, 1 when this frame is the pause's (as the 1998 code: the resuming frame too); *ev = what happened.
inline int GateFrame(Pause &p, Gate &g, bool background, int mode, bool netGame, bool pauseKey, bool anyKey, int *ev)
{
    *ev = EV_NONE;
    const int pc = PauseChange(p, background, mode, netGame, g.paused);
    if ( pc > 0 )
    {
        g.paused = true;
        g.pausedStamp = g.timeStamp;
        *ev = EV_AUTO_PAUSE;
    }
    else if ( pc < 0 )
    {
        g.paused = false;
        g.timeStamp = g.pausedStamp;
        *ev = EV_AUTO_LIFT;
    }
    if ( !g.paused )
    {
        if ( pauseKey )
        {
            g.paused = true;
            g.pausedStamp = g.timeStamp;
            *ev = EV_KEY_PAUSE;
        }
        return 0;
    }
    if ( anyKey )
    {
        if ( HoldsPause(background, mode, netGame) )
        {
            if ( *ev == EV_NONE )
                *ev = EV_HELD;   // dropped: nothing lifts a pause while away
        }
        else
        {
            g.paused = false;
            g.timeStamp = g.pausedStamp;
            p.ours = false;
            *ev = EV_KEY_RESUME;
        }
    }
    return 1;
}

inline const char *Key(int m)
{
    switch ( Normalize(m) )
    {
    case MUTE:  return "mute";
    case PAUSE: return "pause and mute";
    default:    return "keep running";
    }
}
}

#endif
