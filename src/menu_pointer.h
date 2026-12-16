#ifndef MENU_POINTER_H_INCLUDED
#define MENU_POINTER_H_INCLUDED

// The mouse (and the VR laser) on a page of rows (the co-op campaign page, src/coop_page.cpp), as in a modern game menu:
//   - the row under the pointer is chosen when the pointer MOVES onto it (a still pointer never takes the choice back
//     from the keys or the controller);
//   - off every row (a gap, beside the rows, the status lines) the last chosen row stays chosen;
//   - rows that cannot be chosen (information, headings, blank) are passed over: the choice does not move;
//   - a click is the row pressed: it acts when the button comes up on that same row (a press and its release in the
//     same frame, as a fast click or a tap gives, acts too); a press on no row, or a release on another row, does
//     nothing.
// The caller gives the row under each of the frame's three pointer positions (-1: none, or a row that cannot be chosen).
// Header only, no engine (tests/menu_pointer_test.cpp).
namespace MenuPointer
{
struct State
{
    bool seen = false;      // a pointer position was taken (the first one after Reset is not a move)
    int lastX = 0, lastY = 0;
    int pressRow = -1;      // the row the left button went down on (-1: none, or the button is up)
};

struct Frame
{
    int x = 0, y = 0;       // where the pointer is now
    int rowAt = -1;         // the choosable row under it
    bool held = false;      // the left button is down now
    bool down = false;      // ... went down this frame (at rowDown)
    bool up = false;        // ... came up this frame (at rowUp)
    int rowDown = -1, rowUp = -1;
};

// a Frame from the event code's left-button state (TClickBoxInf): `hold` = FLAG_LM_HOLD (the button is down at this
// poll), `down` / `up` = FLAG_LM_DOWN / FLAG_LM_UP (it went down / came up since the last poll, at ldw_pos / lup_pos:
// the caller hit-tests those two positions on their own, as rowDown / rowUp). A tap between two polls gives DOWN and UP
// with HOLD clear: held is HOLD alone (with DOWN taken as held, a tap would wait for a release that already came)
inline Frame FromButtons(int x, int y, int rowAt, bool hold, bool down, bool up, int rowDown, int rowUp)
{
    Frame f;
    f.x = x;
    f.y = y;
    f.rowAt = rowAt;
    f.held = hold;
    f.down = down;
    f.up = up;
    f.rowDown = down ? rowDown : -1;
    f.rowUp = up ? rowUp : -1;
    return f;
}

struct Result
{
    int select = -1;        // the row to choose now (-1: the choice stays)
    int activate = -1;      // the row clicked (-1: none)
};

inline void Reset(State *s)
{
    *s = State();
}

inline Result Step(State *s, const Frame &f)
{
    Result r;
    const bool moved = s->seen && (f.x != s->lastX || f.y != s->lastY);
    s->seen = true;
    s->lastX = f.x;
    s->lastY = f.y;
    if ( !f.held && !f.up && !f.down )
        s->pressRow = -1;   // (a release that never came, e.g. the window lost the pointer: the press is over)
    auto release = [&](int at) {
        if ( s->pressRow >= 0 && at == s->pressRow )
            r.activate = s->pressRow;
        s->pressRow = -1;
    };
    // the release of an earlier press first (a release and a new press in one frame: the button is held again)
    if ( f.up && (!f.down || f.held) )
        release(f.rowUp);
    if ( f.down )
    {
        s->pressRow = f.rowDown;
        if ( f.rowDown >= 0 )
            r.select = f.rowDown;
        if ( f.up && !f.held )
            release(f.rowUp);   // pressed and let go in the same frame
    }
    else if ( moved && !f.held && f.rowAt >= 0 )
        r.select = f.rowAt;     // hover (not while the button is held: the pressed row keeps the choice)
    if ( r.activate >= 0 )
        r.select = r.activate;
    return r;
}
}

#endif
