#ifndef UA_FRESH_PRESS_H
#define UA_FRESH_PRESS_H

#include <cstdint>

// A held Enter (or the controller's A) must never act on something that appeared under it (src/coop_page.cpp): a page
// opening (the join page among them), an invite offered from a join link or the clipboard, a paste that filled a row, a
// friend's reply offered on the host's lobby. Activation takes only a fresh press made after the change:
//  - never a held key's auto-repeat (the system marks those; a held key sends a press without the mark only after it
//    was let go and pressed again);
//  - never a press seen in the page frame of the change or the frame after it (it was made before the change could be
//    seen: input is read at the start of a frame, the change is drawn at its end). The controller's buttons come as
//    down edges (a held button never presses twice), so for them this rule alone is the fresh press.
// No dependencies (tests/join_offer_test.cpp).
struct FreshPress
{
    bool changed = false;
    uint32_t changedAt = 0;   // the page frame of the last change

    // what a press would act on changed in page frame `frame`
    void Changed(uint32_t frame)
    {
        changed = true;
        changedAt = frame;
    }

    // a press of Enter, keypad Enter, Space or the controller's A in page frame `frame`: it may act
    bool Takes(uint32_t frame, bool repeat) const
    {
        if ( repeat )
            return false;
        return !changed || frame - changedAt > 1;
    }
};

#endif
