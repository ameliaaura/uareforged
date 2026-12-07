#ifndef UA_GUI_PLACE_H
#define UA_GUI_PLACE_H

// Where an in-mission window may sit on the interface (no engine, unit tested: tests/gui_place_test.cpp).
//
// The interface is W x H logical pixels with a top bar `up` rows high and a bottom bar `down` rows high; the room
// between them is the playfield. A window that fits there is kept inside it (the 1998 rule, unchanged). A window
// taller or wider than that room never starts above or left of the interface: it covers the bars instead, and what
// still does not fit runs off the bottom or right edge (drawing is clipped there).
//
// GuiList::SetRect and dragging a window by its title use the same rule.

namespace GuiPlace
{

// (x, y): the place asked for; changed to the place the w x h window gets.
inline void Clamp(int W, int H, int up, int down, int w, int h, int &x, int &y)
{
    if ( x < 0 )
        x = 0;
    if ( y < up )
        y = up;
    if ( w + x >= W )
        x = W - w;
    if ( h + y >= H - down )
        y = H - down - h;
    if ( x < 0 )
        x = 0;
    if ( y < 0 )
        y = 0;
}

// How many rows of rowH fit in the playfield under `fixed` rows of title and borders (0 when none do).
inline int RowsThatFit(int H, int up, int down, int fixed, int rowH)
{
    const int room = H - up - down - fixed;
    if ( rowH <= 0 || room < rowH )
        return 0;
    return room / rowH;
}

} // namespace GuiPlace

#endif
