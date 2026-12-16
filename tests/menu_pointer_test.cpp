// The mouse on a page of rows (src/menu_pointer.h): hover chooses, a still pointer never takes the choice from the keys,
// off the rows the choice stays, rows that cannot be chosen are passed over, a click acts on the row pressed (a press
// and release in one frame too), a drag off the rows neither moves the choice nor clicks. No SDL, no engine.
//   c++ -std=c++14 -Wall -Isrc tests/menu_pointer_test.cpp -o menu_pointer_test
#include "menu_pointer.h"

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

// a pointer at y on a page whose choosable rows are 16 high from y=100: rows 0, 2, 4, 6, 7 (the others are information)
static int RowAt(int y)
{
    if ( y < 100 || y >= 100 + 10 * 16 )
        return -1;
    const int r = (y - 100) / 16;
    return r == 0 || r == 2 || r == 4 || r == 6 || r == 7 ? r : -1;
}

static int Mid(int row)
{
    return 100 + row * 16 + 8;
}

static MenuPointer::Frame At(int x, int y)
{
    MenuPointer::Frame f;
    f.x = x;
    f.y = y;
    f.rowAt = RowAt(y);
    return f;
}

// a page: the chosen row and the rows clicked, driven frame by frame
struct Page
{
    MenuPointer::State s;
    int sel = 0;
    int clicked = -1;
    void Run(const MenuPointer::Frame &f)
    {
        const MenuPointer::Result r = MenuPointer::Step(&s, f);
        if ( r.select >= 0 )
            sel = r.select;
        clicked = r.activate;
    }
};

int main()
{
    // the first position after the page opens is not a move: the page's own first row stays chosen
    {
        Page p;
        p.Run(At(300, Mid(4)));
        Check(p.sel == 0, "the pointer already on row 4 when the page opens does not choose it");
        p.Run(At(300, Mid(4)));
        Check(p.sel == 0, "... nor while it stays still");
        p.Run(At(301, Mid(4)));
        Check(p.sel == 4, "a move on row 4 chooses it");
    }
    // hover top to bottom: each choosable row in turn; information rows and the space off the rows keep the choice
    {
        Page p;
        p.Run(At(300, 50));
        const int want[10] = {0, 0, 2, 2, 4, 4, 6, 7, 7, 7};
        for ( int row = 0; row < 10; row++ )
        {
            p.Run(At(300, Mid(row)));
            Check(p.sel == want[row], "hover row " + std::to_string(row) + ": row " + std::to_string(p.sel) + " chosen, want " +
                                      std::to_string(want[row]));
        }
        p.Run(At(300, 400));
        Check(p.sel == 7, "below the rows: the last chosen row stays");
        p.Run(At(300, 20));
        Check(p.sel == 7, "above the rows (the status lines): it stays");
        MenuPointer::Frame beside = At(20, Mid(2));
        beside.rowAt = -1;   // beside the rows: no row under the pointer
        p.Run(beside);
        Check(p.sel == 7, "beside the rows: it stays");
    }
    // the keys move the choice; a still pointer on another row never takes it back
    {
        Page p;
        p.Run(At(300, 20));
        p.Run(At(300, Mid(2)));
        Check(p.sel == 2, "hover row 2");
        p.sel = 6;   // Down, Down from the keys
        p.Run(At(300, Mid(2)));
        p.Run(At(300, Mid(2)));
        Check(p.sel == 6, "the keys' row 6 stays while the pointer rests on row 2");
        p.Run(At(300, Mid(2) + 1));
        Check(p.sel == 2, "the pointer moved: row 2 again");
    }
    // a click: press and release on row 4 acts on row 4, on the release
    {
        Page p;
        p.Run(At(300, 20));
        MenuPointer::Frame f = At(300, Mid(4));
        f.down = true;
        f.held = true;
        f.rowDown = 4;
        p.Run(f);
        Check(p.sel == 4 && p.clicked < 0, "the press chooses row 4, nothing acts yet");
        f = At(300, Mid(4));
        f.up = true;
        f.rowUp = 4;
        p.Run(f);
        Check(p.clicked == 4, "the release on row 4 clicks it");
    }
    // a fast click: press and release in the same frame (the 1998 list lost it)
    {
        Page p;
        p.Run(At(300, 20));
        MenuPointer::Frame f = At(300, Mid(6));
        f.down = f.up = true;
        f.rowDown = f.rowUp = 6;
        p.Run(f);
        Check(p.clicked == 6 && p.sel == 6, "press and release in one frame click row 6");
    }
    // press on row 2, drag off above the rows while held: the choice stays row 2 (not the first row), no click
    {
        Page p;
        p.Run(At(300, 20));
        p.Run(At(300, Mid(6)));
        MenuPointer::Frame f = At(300, Mid(2));
        f.down = f.held = true;
        f.rowDown = 2;
        p.Run(f);
        f = At(300, 20);
        f.held = true;
        p.Run(f);
        Check(p.sel == 2, "dragged above the rows: row 2 stays chosen");
        f = At(300, Mid(7));
        f.held = true;
        p.Run(f);
        Check(p.sel == 2, "dragged over row 7 while held: row 2 stays chosen");
        f = At(300, 20);
        f.up = true;
        f.rowUp = -1;
        p.Run(f);
        Check(p.clicked < 0 && p.sel == 2, "released off the rows: no click, row 2 stays");
    }
    // released on another row: no click
    {
        Page p;
        p.Run(At(300, 20));
        MenuPointer::Frame f = At(300, Mid(2));
        f.down = f.held = true;
        f.rowDown = 2;
        p.Run(f);
        f = At(300, Mid(4));
        f.up = true;
        f.rowUp = 4;
        p.Run(f);
        Check(p.clicked < 0, "pressed on row 2, released on row 4: no click");
    }
    // a press on an information row or off the rows: nothing chosen, nothing clicked
    {
        Page p;
        p.Run(At(300, 20));
        p.Run(At(300, Mid(2)));
        MenuPointer::Frame f = At(300, Mid(3));
        f.down = f.up = true;
        f.rowDown = f.rowUp = -1;
        p.Run(f);
        Check(p.sel == 2 && p.clicked < 0, "a click on information row 3: row 2 stays, no click");
    }
    // a press whose release never came (the window lost the pointer): a later release is no click
    {
        Page p;
        p.Run(At(300, 20));
        MenuPointer::Frame f = At(300, Mid(4));
        f.down = f.held = true;
        f.rowDown = 4;
        p.Run(f);
        p.Run(At(300, Mid(4)));   // not held any more, no release seen
        f = At(300, Mid(4));
        f.up = true;
        f.rowUp = 4;
        p.Run(f);
        Check(p.clicked < 0, "a release after the press was lost: no click");
    }
    // a release and a new press in one frame (the button held again): the old press clicks, the new one waits
    {
        Page p;
        p.Run(At(300, 20));
        MenuPointer::Frame f = At(300, Mid(4));
        f.down = f.held = true;
        f.rowDown = 4;
        p.Run(f);
        f = At(300, Mid(4));
        f.up = f.down = f.held = true;
        f.rowUp = f.rowDown = 4;
        p.Run(f);
        Check(p.clicked == 4, "release then a new press in one frame: the first press clicks");
        f = At(300, Mid(4));
        f.up = true;
        f.rowUp = 4;
        p.Run(f);
        Check(p.clicked == 4, "... and the second press clicks on its own release");
    }
    // the frames as the event code gives them (FromButtons: TClickBoxInf's HOLD / DOWN / UP and the two positions,
    // each hit-tested on its own, as the campaign map's cue and the training question build them)
    {
        // a tap between two polls: DOWN and UP, HOLD clear
        Page p;
        p.Run(At(300, 20));
        p.Run(MenuPointer::FromButtons(300, Mid(4), 4, false, true, true, 4, 4));
        Check(p.clicked == 4 && p.sel == 4, "a tap between polls (DOWN + UP, HOLD clear) clicks row 4");
        p.Run(MenuPointer::FromButtons(300, Mid(4), 4, false, false, false, -1, -1));
        Check(p.clicked < 0, "... once: the idle frame after it clicks nothing");
    }
    {
        // a fast click that moved: pressed on row 4, let go on row 6, the pointer on row 6 at the poll
        Page p;
        p.Run(At(300, 20));
        p.Run(MenuPointer::FromButtons(300, Mid(6), 6, false, true, true, 4, 6));
        Check(p.clicked < 0, "a tap pressed on row 4 and let go on row 6: no click");
        // pressed on row 4, moved off and back before the poll: the pointer is elsewhere, both ends on row 4
        p.Run(MenuPointer::FromButtons(300, Mid(7), 7, false, true, true, 4, 4));
        Check(p.clicked == 4, "a tap pressed and let go on row 4 while the pointer is now on row 7: row 4 clicks");
    }
    {
        // a slow click as the event code gives it: DOWN + HOLD, then HOLD frames, then UP
        Page p;
        p.Run(At(300, 20));
        p.Run(MenuPointer::FromButtons(300, Mid(2), 2, true, true, false, 2, -1));
        p.Run(MenuPointer::FromButtons(300, Mid(2), 2, true, false, false, -1, -1));
        Check(p.clicked < 0, "a held press: nothing yet");
        p.Run(MenuPointer::FromButtons(300, Mid(2), 2, false, false, true, -1, 2));
        Check(p.clicked == 2, "its release on row 2 clicks it");
    }
    printf("menu_pointer_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
