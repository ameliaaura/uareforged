#ifndef SCREEN_SYNC_H_INCLUDED
#define SCREEN_SYNC_H_INCLUDED

// Screen sync (vertical sync): NUCLEUS.INI's gfx.vsync and the SCREEN SYNC row of Options >
// Display and compatibility. Header only, no game or SDL headers, so
// tests/screen_sync_test.cpp can check every rule.
//
// gfx.vsync: 0 = off, 1 = on (the default), 2 = adaptive (late frames are shown at once;
// on where the driver has no adaptive sync); any other number counts as 1, as it always did.
// The row shows ON for 1 and 2 and OFF for 0. OK changes the value only when the row was
// switched: ON -> OFF gives 0, OFF -> ON gives 1, so an adaptive 2 stays 2 until the player
// turns the row off.
//
// The row's choice is kept in the app's settings folder (display.txt, beside HIGH-DPI) together
// with the gfx.vsync value it was made against. While NUCLEUS.INI still says that value, the
// choice applies; once gfx.vsync has been edited by hand since, the edit wins and the old choice
// is dropped. A choice that equals NUCLEUS.INI's value is not stored at all, so a player who
// never touches the row (or switches it back) runs exactly on gfx.vsync.
//
// Options shows what is really in effect (the interval SDL reads back): a request the driver refuses
// leaves the row as it was and stores nothing.
//
// Desktop flat builds only: the VR runtime owns frame pacing in VR builds (the Quest app and the
// desktop VR simulator), which keep gfx.vsync alone. A hidden window always runs unsynced
// (GFXEngine::ApplyFramePacing), whatever the setting says.

#include <string>

#if !defined(__ANDROID__) && !defined(UA_VR_ENABLED)
#define UA_SYNC_ROW 1
#else
#define UA_SYNC_ROW 0
#endif

namespace ScreenSync
{
enum Value { OFF = 0, ON = 1, ADAPTIVE = 2 };

// a gfx.vsync number as the engine applies it
inline int Normalize(int v)
{
    return (v == OFF || v == ADAPTIVE) ? v : ON;
}

// a stored display.txt value: 0, 1 or 2; anything else (absent, empty, cleared) = -1, nothing stored
inline int ParseStored(const std::string &s)
{
    if ( s == "0" )
        return OFF;
    if ( s == "1" )
        return ON;
    if ( s == "2" )
        return ADAPTIVE;
    return -1;
}

// a stored choice still applies: one was stored, and NUCLEUS.INI says what it said when it was made
inline bool StoredApplies(int ini, int stored, int storedIni)
{
    return stored >= 0 && storedIni >= 0 && Normalize(storedIni) == Normalize(ini);
}

// the value in force: the stored choice where it applies, else NUCLEUS.INI's
inline int Effective(int ini, int stored, int storedIni)
{
    return StoredApplies(ini, stored, storedIni) ? Normalize(stored) : Normalize(ini);
}

// what the row shows
inline bool RowOn(int value)
{
    return Normalize(value) != OFF;
}

// the value after OK with the row at rowOn: unchanged unless the row was switched
inline int AfterOk(int current, bool rowOn)
{
    if ( RowOn(current) == rowOn )
        return Normalize(current);
    return rowOn ? ON : OFF;
}

// a value has to be stored (it differs from NUCLEUS.INI's); else the stored choice is cleared
inline bool NeedsStore(int ini, int value)
{
    return Normalize(value) != Normalize(ini);
}

// --- Applying a value (GFXEngine::SetScreenSync) ---
// The swap interval asked for a value: 0 off, 1 on, -1 adaptive.
inline int Request(int value)
{
    switch ( Normalize(value) )
    {
    case OFF:      return 0;
    case ADAPTIVE: return -1;
    default:       return 1;
    }
}

// SDL_GL_SetSwapInterval returns 0 on success. A refused adaptive request is retried as plain sync (1).
inline bool NeedsFallback(int value, int requestResult)
{
    return Normalize(value) == ADAPTIVE && requestResult != 0;
}

// the value a swap interval read back from SDL means (what is really in effect)
inline int FromInterval(int interval)
{
    return interval == 0 ? OFF : (interval < 0 ? ADAPTIVE : ON);
}

// the value in effect after the attempt: the read-back interval. A hidden window always runs unsynced
// on purpose (never composited); that is not a refusal, so there the value asked for counts as in effect.
inline int InEffect(bool hidden, int value, int readback)
{
    return hidden ? Normalize(value) : FromInterval(readback);
}

// a request was refused when what is in effect shows differently on the row (adaptive falling back to
// plain sync is still ON, so it is not a refusal)
inline bool Refused(int value, int inEffect)
{
    return RowOn(value) != RowOn(inEffect);
}

// One attempt, all together: the request's result code, the fallback's (adaptive only; ignored
// otherwise), the interval read back afterwards.
struct Applied
{
    int inEffect;   // the value really in effect (InEffect)
    bool refused;   // the row's state was not reached (Refused)
    bool sdlError;  // SDL refused a call: its error is logged
};

inline Applied Resolve(bool hidden, int value, int requestResult, int fallbackResult, int readback)
{
    Applied a;
    a.inEffect = InEffect(hidden, value, readback);
    a.refused = Refused(value, a.inEffect);
    a.sdlError = !hidden && (NeedsFallback(value, requestResult) ? fallbackResult != 0 : requestResult != 0);
    return a;
}

// --- Options OK ---
// The row as Options showed it (shownOn, from what was in effect) and as it is at OK (rowOn). Untouched:
// -1, nothing is asked or stored, whatever happened to NUCLEUS.INI meanwhile. Switched: the value to ask for.
inline int OkRequest(bool shownOn, bool rowOn, int current)
{
    if ( shownOn == rowOn )
        return -1;
    return AfterOk(current, rowOn);
}

// what OK does with display.txt after asking for `requested` and finding `inEffect`
enum Store { STORE_KEEP = 0, STORE_SET = 1, STORE_CLEAR = 2 };

inline int OkStore(int ini, int requested, int inEffect)
{
    if ( Refused(requested, inEffect) )
        return STORE_KEEP;   // refused: no new choice, the old one (if any) left as it was
    return NeedsStore(ini, requested) ? STORE_SET : STORE_CLEAR;
}

inline const char *Key(int value)
{
    switch ( Normalize(value) )
    {
    case OFF:      return "off";
    case ADAPTIVE: return "adaptive";
    default:       return "on";
    }
}
}

#endif
