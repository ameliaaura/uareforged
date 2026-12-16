// "Hide invite codes on screen": a hidden code is shown only by a click pressed and released on its own row
// (src/code_reveal.h with the page's pointer rule, src/menu_pointer.h), that click does nothing else, and the code is
// hidden again when the choice leaves the row or the page closes. No SDL, no engine.
//   c++ -std=c++14 -Wall -Isrc tests/code_reveal_test.cpp -o code_reveal_test
#include "code_reveal.h"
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

// the page's rows: row 5 holds the hidden invite, rows 2 and 7 are other rows; y = 10 * row, -1 a gap
static const int kCode = 5;
static int RowAtY(int y) { return y < 0 ? -1 : y / 10; }
static bool IsCode(int row) { return row == kCode; }

struct Page
{
    MenuPointer::State ptr;
    CodeReveal reveal;
    bool hide = true;
    int chosen = 2;
    int acted = 0;   // rows activated (a join, a copy) by clicks

    // one frame of the pointer at y (button held / went down at yDown / came up at yUp), as coop_page.cpp's PointerRows
    // and CodeMaskInput take it
    void Frame(int y, bool held, bool down = false, int yDown = 0, bool up = false, int yUp = 0)
    {
        reveal.Chosen(chosen, IsCode(chosen));
        MenuPointer::Frame f;
        f.x = 1;
        f.y = y;
        f.rowAt = RowAtY(y);
        f.held = held;
        f.down = down;
        f.up = up;
        f.rowDown = down ? RowAtY(yDown) : -1;
        f.rowUp = up ? RowAtY(yUp) : -1;
        const MenuPointer::Result r = MenuPointer::Step(&ptr, f);
        if ( r.select >= 0 )
            chosen = r.select;
        if ( r.activate >= 0 && !reveal.Click(hide, IsCode(r.activate), r.activate) )
            acted++;
    }
    // a drag: pressed at y0, moved to y1 with the button held, released there
    void Drag(int y0, int y1)
    {
        Frame(y0, true, true, y0);
        Frame(y1, true);
        Frame(y1, false, false, 0, true, y1);
    }
    void Click(int y) { Drag(y, y); }
};

int main()
{
    {
        Page p;
        p.Frame(20, false);
        p.Drag(20, 50);   // pressed on another row, released over the hidden code
        Check(!p.reveal.Shown(), "a press on another row released over the code: still hidden");
        Check(p.acted == 0, "... and nothing acted");
        p.Drag(-5, 50);   // pressed in a gap, released over the code
        Check(!p.reveal.Shown(), "a press in a gap released over the code: still hidden");
        p.Drag(-5, 55);
        Check(!p.reveal.Shown(), "a press in a gap released anywhere on the code's row: still hidden");
        p.Drag(70, 52);
        Check(!p.reveal.Shown() && p.acted == 0, "a press on a row below released over the code: still hidden");
        p.Drag(50, 20);   // pressed on the code, released on another row
        Check(!p.reveal.Shown() && p.acted == 0, "a press on the code released elsewhere: still hidden, nothing acted");
    }
    {
        Page p;
        p.Click(50);
        Check(p.reveal.Shown(), "a click on the code's own row shows it");
        Check(p.acted == 0, "... and does nothing else (no join, no copy)");
        Check(p.chosen == kCode, "... and chooses that row");
        p.Frame(50, false);
        Check(p.reveal.Shown(), "still shown while its row stays chosen");
        p.Click(50);
        Check(!p.reveal.Shown() && p.acted == 0, "a second click hides it again, nothing else");
        p.Click(50);
        p.chosen = 7;      // the keys move the choice to another row
        p.Frame(50, false);
        Check(!p.reveal.Shown(), "the choice left the row: hidden again");
        p.chosen = kCode;
        p.Frame(50, false);
        Check(!p.reveal.Shown(), "... and back on the row it stays hidden (a new click shows it)");
        p.Click(50);
        p.reveal.Reset();  // the page closes (or another page opens)
        Check(!p.reveal.Shown(), "the page closed: hidden again");
        p.Frame(70, false);   // a hover onto another row chooses it
        p.Click(50);
        p.Frame(72, false);
        p.Frame(74, false);
        Check(!p.reveal.Shown(), "a hover onto another row after the click hides it again");
    }
    {
        // a press and its release in one frame (a fast click or a tap) on the code is a click on it
        Page p;
        p.Frame(50, false, true, 50, true, 50);
        Check(p.reveal.Shown() && p.acted == 0, "a fast click on the code shows it");
        // the row stops showing a code (the reply went): hidden again
        CodeReveal r;
        r.Click(true, true, 3);
        r.Chosen(3, false);
        Check(!r.Shown(), "the chosen row no longer shows a code: hidden again");
    }
    {
        // the option off: a click on the code row acts as usual and shows nothing
        Page p;
        p.hide = false;
        p.Click(50);
        Check(!p.reveal.Shown() && p.acted == 1, "codes not hidden: a click acts on the row as before");
        // the option on: a click on an ordinary row acts
        Page q;
        q.Click(70);
        Check(!q.reveal.Shown() && q.acted == 1, "a click on an ordinary row acts");
    }
    printf("code_reveal_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
