#ifndef CONFIRM_BOX_H_INCLUDED
#define CONFIRM_BOX_H_INCLUDED

// The shell's confirm box (UserData::ShowConfirmDialog, yw_func2.cpp): which mode means which box, and what
// its answer does. One mode per box: the answer code runs by mode, so two boxes that shared one would run each
// other's answer (the "browser could not be opened" box once shared the start-up resolution question's mode,
// and its OK marked that question answered and saved the profile). Header only, no game headers, so
// tests/confirm_box_test.cpp checks the table.
namespace ConfirmBox
{
enum Mode
{
    NONE = 0,
    LOAD_GAME = 1,      // load a saved game (older save / unsaved progress): OK loads
    START_ALONE = 2,    // start a network game without the other players: OK starts
    OVERWRITE = 3,      // overwrite this player status (save page): OK saves
    CLOSE_ONLY = 4,     // 1998: OK only closes (no box uses it now)
    RES_CHANGE = 5,     // a new resolution may not work on every card: OK applies Options
    OVERWRITE_NEW = 6,  // overwrite (new player name): OK saves
    RESTART = 7,        // "takes effect after a restart": RESTART NOW / LATER
    LOOK_CHOICE = 8,    // first start: 1998 / REFORGED
    RES_FIT = 9,        // first start at 640 x 480: USE the screen's size / KEEP
    TUNING_FILE = 10,   // Enemy commanders with a tuning file: use the switch instead (rename) / keep the file
    TUNING_INFO = 11,   // Edit tuning file: what happened and where the file is (OK only)
    URL_FAILED = 12,    // the browser could not be opened: the address to type (OK only)
    // the keys page (Input settings, KEYS button / Reset Defaults; UserData::KeysAnswer: 0 left, 1 right, 2 Esc)
    KEYS_SWITCH = 21,   // switch to the 1998 / WASD keys?: YES (left) / NO (right)
    KEYS_CONFLICT = 22, // a key that is the player's own: KEEP MINE (left) / REPLACE (right)
    KEYS_WHICH = 23,    // KEYS from custom keys: 1998 (left) or WASD (right)?
    KEYS_RESET = 24,    // Reset Defaults from custom keys: 1998 (left) or WASD (right)?
    NEWCOMER = 31,      // "New to Urban Assault? Start here:" on the title (src/newcomer.h): START HERE / NO THANKS
    KEYS_ASK = 32,      // a new player's keys question on the title (src/keys_ask.h): 1998 KEYS / MODERN (WASD)
    JOIN_LINK = 33,     // the game was started by a join link (src/join_link.h): "Join this game?" JOIN / BACK
};

inline bool Keys(int mode)
{
    return mode >= KEYS_SWITCH && mode <= KEYS_RESET;
}

// what closing the box does beyond closing it (modes 7..12, 21..24 and 31..33; 1..6 run their 1998 code on OK)
enum Action
{
    ACT_NONE = 0,
    ACT_RESTART_NOW,
    ACT_RESTART_LATER,
    ACT_LOOK_REFORGED,
    ACT_LOOK_1998,
    ACT_RESFIT_USE,
    ACT_RESFIT_KEEP,
    ACT_TUNING_TURN_OFF,
    ACT_TUNING_KEEP,
    ACT_KEYS_LEFT,      // the keys page: the left button / Enter
    ACT_KEYS_RIGHT,     // the right button
    ACT_KEYS_ESC,       // Esc: leave the keys as they were
    ACT_NEWCOMER_START, // the newcomer card: START HERE (Training Mission 1's briefing)
    ACT_NEWCOMER_NO,    // NO THANKS (and Esc): not shown again until title Help brings it back
    ACT_KEYSASK_1998,   // the keys question: 1998 KEYS (and Enter / Esc): nothing changes
    ACT_KEYSASK_MODERN, // MODERN (WASD): the Input page's WASD switch, saved
    ACT_JOINLINK_JOIN,  // the join link's question: JOIN (Join a friend opens with the link's invite, waiting for Enter)
    ACT_JOINLINK_BACK,  // BACK (and Esc): the link is dropped, the title stays
};

inline Action Answer(int mode, bool ok)
{
    switch ( mode )
    {
    case RESTART:     return ok ? ACT_RESTART_NOW : ACT_RESTART_LATER;
    case LOOK_CHOICE: return ok ? ACT_LOOK_REFORGED : ACT_LOOK_1998;
    case RES_FIT:     return ok ? ACT_RESFIT_USE : ACT_RESFIT_KEEP;
    case TUNING_FILE: return ok ? ACT_TUNING_TURN_OFF : ACT_TUNING_KEEP;
    case NEWCOMER:    return ok ? ACT_NEWCOMER_START : ACT_NEWCOMER_NO;
    case KEYS_ASK:    return ok ? ACT_KEYSASK_1998 : ACT_KEYSASK_MODERN;
    case JOIN_LINK:   return ok ? ACT_JOINLINK_JOIN : ACT_JOINLINK_BACK;
    case KEYS_SWITCH:
    case KEYS_CONFLICT:
    case KEYS_WHICH:
    case KEYS_RESET:  return ok ? ACT_KEYS_LEFT : ACT_KEYS_RIGHT;
    default:          return ACT_NONE;   // information boxes (TUNING_INFO, URL_FAILED) and the 1998 modes
    }
}

// Esc: the restart offer = LATER, the look choice = the default (REFORGED), the keys page = leave as it was,
// the keys question = the default (1998 KEYS), every other box = its right button / Cancel
inline Action Escape(int mode)
{
    if ( mode == LOOK_CHOICE )
        return ACT_LOOK_REFORGED;
    if ( mode == KEYS_ASK )
        return ACT_KEYSASK_1998;
    if ( Keys(mode) )
        return ACT_KEYS_ESC;
    return Answer(mode, false);
}

// a box that only informs: one OK button, nothing runs when it closes
inline bool InfoOnly(int mode)
{
    return mode == CLOSE_ONLY || mode == TUNING_INFO || mode == URL_FAILED;
}
}

#endif
