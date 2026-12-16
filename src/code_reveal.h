#ifndef UA_CODE_REVEAL_H
#define UA_CODE_REVEAL_H

// "Hide invite codes on screen" (src/code_mask.h): a hidden invite or reply is shown only after a deliberate click on its
// own row, a press and its release on that same row as the pointer rule takes a click (src/menu_pointer.h: a press
// elsewhere or in a gap released over the code is no click at all). That click shows the code (or hides it again) and
// does nothing else: no join, no copy. The code is hidden again when the choice leaves that row or the page closes.
// No dependencies (tests/code_reveal_test.cpp).
struct CodeReveal
{
    int row = -1;   // the row whose click showed the codes (-1: hidden)

    bool Shown() const { return row >= 0; }

    // a click the pointer rule took on row `at`; `hide`: the option is on, `code`: the row shows a code. True: the click
    // was the reveal's (it must do nothing else)
    bool Click(bool hide, bool code, int at)
    {
        if ( !hide || !code || at < 0 )
            return false;
        row = row == at ? -1 : at;
        return true;
    }

    // the row chosen now, and whether it still shows a code: any other row (or the row no longer a code) hides again
    void Chosen(int at, bool code)
    {
        if ( at != row || !code )
            row = -1;
    }

    void Reset() { row = -1; }
};

#endif
