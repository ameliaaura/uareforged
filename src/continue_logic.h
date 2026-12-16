#ifndef CONTINUE_LOGIC_H_INCLUDED
#define CONTINUE_LOGIC_H_INCLUDED

// CONTINUE on the title: a returning player's way back to the campaign in one click. No game headers, so
// tests/continue_logic_test.cpp builds it on its own.
//
// It reads nothing but the profile's campaign state as the game already holds it (the status of each mission on the
// campaign map) and it loads nothing: it opens the campaign map exactly as the single-player entry does, with one open
// mission chosen, so that mission's briefing is one click away. No file is read, written or kept for it: mission
// saves, restart files, the first-start benchmark and the look restart have no influence.
//
//   campaign mission: a level the campaign map shows (it has an area in the map's own mask picture); the special
//            levels (the unit showroom, the demo levels) and the network levels never count;
//   shown:   the profile has won at least one campaign mission (else the title is exactly as before);
//   chosen:  the open campaign mission furthest along: among the open (playable, not won) ones that are not training
//            missions, the one with the highest level number (the campaign's level numbers grow from area to area);
//            when only training missions are open, the first of them in training order; none open (all won): no
//            mission, the map alone.
namespace ContinueLogic
{
// the campaign state of a level, the same numbers as TMapRegionInfo::STATUS_*
enum Status { ST_NONE = 0, ST_LOCKED = 1, ST_OPEN = 2, ST_WON = 3, ST_NETWORK = 4 };

struct Facts
{
    bool allowed = true;            // the desktop title (not the Quest, not a VR session, not a network game)
    const int *status = nullptr;    // campaign state per level id (index = level id), Status
    int count = 0;                  // entries in status
    const int *training = nullptr;  // the training missions, in training order
    int trainingCount = 0;
    const unsigned char *onMap = nullptr; // per level id: on the campaign map (nullptr: not known, every level counts)
};

inline bool OnMap(const Facts &f, int level)
{
    return !f.onMap || f.onMap[level] != 0;
}

struct Choice
{
    bool shown = false;     // CONTINUE is on the title
    int mission = 0;        // the open mission chosen on the map (0 = none open: the map alone)
};

inline bool IsTraining(const Facts &f, int level)
{
    for ( int i = 0; i < f.trainingCount; i++ )
        if ( f.training[i] == level )
            return true;
    return false;
}

inline Choice Decide(const Facts &f)
{
    Choice c;
    if ( !f.allowed || !f.status || f.count <= 1 )
        return c;
    for ( int i = 1; i < f.count; i++ )
        c.shown = c.shown || (f.status[i] == ST_WON && OnMap(f, i));
    if ( !c.shown )
        return c;
    for ( int i = f.count - 1; i >= 1; i-- )
        if ( f.status[i] == ST_OPEN && OnMap(f, i) && !IsTraining(f, i) )
        {
            c.mission = i;
            return c;
        }
    for ( int t = 0; t < f.trainingCount; t++ )
    {
        const int i = f.training[t];
        if ( i >= 1 && i < f.count && f.status[i] == ST_OPEN && OnMap(f, i) )
        {
            c.mission = i;
            return c;
        }
    }
    return c;
}

// ---- the chosen mission on the map: it stays chosen (highlighted and named; a left click opens its briefing) until the
// pointer has moved and points at a mission (from then on the map is the player's, as always); over a button nothing
// is selected (the click is the button's). underPointer: the mission under the pointer (0 = none); pointerMoved: the
// pointer moved since the map opened. Returns the mission the map selects this frame; *pending is the choice kept.
inline int MapSelection(int *pending, int underPointer, bool overButton, bool pointerMoved)
{
    if ( overButton )
        return 0;
    if ( *pending > 0 && !pointerMoved )
        return *pending;
    if ( underPointer > 0 )
    {
        *pending = 0;
        return underPointer;
    }
    return *pending > 0 ? *pending : 0;
}

// ---- a fresh press only ----
// CONTINUE answers only a press that starts on the uncovered title: armed once the title is up with nothing over it
// and neither Enter nor a mouse / pointer button is held; disarmed whenever something covers the title. A held Enter
// (key repeat), a held button, or the click or key that closed a box, page or prompt never presses it.
struct Arm
{
    bool armed = false;
};
// checked before ArmFrame on the same frame: does this frame's press count?
inline bool Fires(const Arm &a, bool interactive, bool freshPress)
{
    return a.armed && interactive && freshPress;
}
inline void ArmFrame(Arm &a, bool interactive, bool held)
{
    if ( !interactive )
        a.armed = false;
    else if ( !held )
        a.armed = true;
}

} // namespace ContinueLogic

#endif
