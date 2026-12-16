#ifndef OPTIONS_PAGES_H_INCLUDED
#define OPTIONS_PAGES_H_INCLUDED

// The Options pages as data: every row of the Options, Sound and Game pages with its caption, its hint, the setting
// it shows, what kind of control it is, when a change takes effect, the controls that draw it and the events they
// send. One renderer and one input handler serve every page:
//   - the renderer shows a page's controls and hides the others (AllItems: OptionsLayout::kItems plus the controls
//     of the rows that build their own) and marks the focused row (its caption in the selected-row colour, "> " in
//     front); the title shell does it in UserData::OptionsApplyPage / OptionsFocusMark;
//   - the input handler (Handle) turns a key or a controller press into a focus move, a value step, a page change or
//     a click, and asks the Host for values;
//   - a control's own event (a mouse click, a slider drag) is looked up in the same table (ByCode / EventOf), so the
//     mouse reaches the same setter the keys use: a tick box sets its row's setting, a slider's press / move /
//     release marks and previews it, a page button opens its row's target page.
// The Host is whoever owns the values and draws them: the title shell's Options copy today (yw_func2.cpp, applied on
// OK); a paused mission can be one later with its own Host over the same rows (tests: MissionHost).
//
// Header only, no game or SDL headers (tests/options_layout_test.cpp).
//
// How to add a row (say a voice-volume slider on the Sound page): ONE line in kRows, built from a free slot.
//   1. pick the slot and the numbers: the page's first free row (OptionsLayout::kFreeRows) and a base id from its
//      spare block (Sound 1320-1329, Game 1330-1339, Options 1340-1349). A slider uses base..base+2 (caption, slider,
//      number), a tick box base..base+1 (box, caption), a button base; click codes are the same numbers.
//   2. add a Setting (enum below) and the row: `BuiltSlider(ROW_..., L::PAGE_SOUND, APPLIES_AT_ONCE,
//      Adv(Locale::ADV_...), Adv(Locale::ADV_..._HINT), SET_..., 1320, 5, 0, 127, 8, ROW_LIVE)` (or BuiltToggle,
//      BuiltCycle with its value names, BuiltButton), with a RowKey in reading order. The controls are built, placed,
//      shown, focused, stepped, their mouse events dispatched (Dispatch), a cycle's caption shown and, for ROW_LIVE,
//      the value put back on Cancel (Snapshot / CancelLive), all from that line; move the page's first free row
//      down in kFreeRows.
//   3. the host gives the setting its storage: one line in the title shell's value table (kShellValues in
//      yw_func2.cpp: the Options copy's field, its change bit for OK (0x20000 also offers the restart), an optional
//      live preview), then OK applies it as its neighbours are applied. A paused mission's host maps the same
//      Setting to its own storage.
//   4. tests/options_layout_test.cpp then checks the slot, the fit at 640x480, the ids and the key walk.
// A test build carries one such row (ROW_TESTSLIDER, Game page, shown with UA_TEST_OPTIONS_ROW=1) made by this recipe
// alone; release builds do not have it.
// The in-mission Settings page (src/live_settings.h) fits the same shape (tests: LiveSettingsAsRows).

#include <cstddef>
#include <vector>

#include "options_layout.h"
#include "locale/strid.h"

namespace OptionsPages
{

// what kind of control a row is (what Left / Right and Enter do to it)
enum Kind
{
    KIND_TOGGLE,   // a tick box: Enter / Left / Right flip it (value 0 / 1)
    KIND_CYCLE,    // a button that steps through its values: Enter and Right click it (forward, as the mouse does);
                   // Left does nothing (the 1998 buttons only step one way)
    KIND_SLIDER,   // a slider: Left / Right step it (min..max by step), Enter does nothing
    KIND_ACTION,   // a button that does something (OK, REPORT A BUG, Reset tips, Back): Enter clicks it
    KIND_PAGE,     // a button that opens another page (target): Enter opens it
    KIND_BACK,     // a page's Back: goes back to the page that opened it (target); Enter opens that
    KIND_LIST      // a button that opens a drop-down list (the list takes the keys while open): Enter clicks it
};

// when a change takes effect, in a mission (the title shell applies everything on OK)
enum Applies
{
    APPLIES_AT_ONCE,          // at once, also in a mission
    APPLIES_NEXT_MISSION,     // from the next mission start
    APPLIES_AFTER_RESTART,    // after the game starts again
    APPLIES_RELOADS_MISSION,  // a change in a mission reloads it
    APPLIES_MIXED             // parts at once or from the next mission, parts only after a restart (QUALITY: its
                              // per-feature rows, src/gfxsettings.cpp; the interface art is read once per run)
};

// a text: which block of the text table, which id in it (Locale::Text::Advanced / Dialogs / Tooltip / Common)
enum TextBlock { TXT_NONE = 0, TXT_ADVANCED, TXT_DIALOGS, TXT_TOOLTIP, TXT_COMMON };
struct Text
{
    int block;
    int id;
};

// the settings the rows show: the identity a host maps to its own storage (not a control or a click code)
enum Setting
{
    SET_NONE = 0,             // a button: no value
    SET_SOUND_VOLUME, SET_MUSIC_VOLUME, SET_MUSIC, SET_SWAP_LR, SET_EXPLOSIONS, SET_ENEMY_INDICATORS,
    SET_WALL_SIGNATURES, SET_SHOW_FPS, SET_BEGINNER_TIPS, SET_WINDOWED,
    SET_FLYER_RECOVERY,       // help stuck computer-flown aircraft (src/flyer_recovery.h)
    SET_COOP_AWARDS,          // the debriefing's co-op awards (src/coop_awards.h)
    SET_HIDE_CODES,           // the co-op page's codes and addresses as dots (src/code_mask.h)
    SET_SEAT_COLOURS,         // the players' colours: standard or colour-blind safe (src/coop_tactical.h)
    SET_SHOW_PINGS,           // the other players' pings in a co-op mission (src/coop_ping.h)
    SET_STATION_TURNING,      // single player: steer turns the Host Station (src/station_turn_game.h)
#ifdef UA_TEST_HOOKS
    SET_TEST, SET_TEST_CYCLE, // the test builds' recipe rows
#endif
    SET_COUNT
};

// every row of the pages this file covers, in reading order (top to bottom, left column first)
enum RowKey
{
    // Options
    ROW_LOOK = 0, ROW_QUALITY, ROW_RES, ROW_TVMODE, ROW_WINDOWED, ROW_ADVANCED, ROW_TOSOUND, ROW_TOGAME,
    ROW_STATS, ROW_BUG, ROW_OK, ROW_CANCEL, ROW_HELP,
    // Sound
    ROW_SOUNDVOL, ROW_MUSICVOL, ROW_MUSIC, ROW_STEREO, ROW_SOUNDBACK,
    // Game
    ROW_TIPSRESET, ROW_FX, ROW_ENEMYIND, ROW_WALLSIG, ROW_SHOWFPS, ROW_TIPS, ROW_CMDR,
#if !defined(UA_VR_ENABLED) && !defined(__ANDROID__)
    ROW_FLYREC,
#endif
    ROW_COOPAWARDS,
    ROW_HIDECODES,
    ROW_SEATCOLOURS,
    ROW_PINGS,
    ROW_TURNING,
#ifdef UA_TEST_HOOKS
    ROW_TESTCYCLE, ROW_TESTSLIDER,
#endif
    ROW_GAMEBACK,
    ROW_COUNT
};

enum RowFlags
{
    ROW_BUILT = 1,   // its controls are built and placed from the row (slot, col, base ids), not by yw.cpp / kItems
    ROW_TEST = 2,    // test builds only, built only with UA_TEST_OPTIONS_ROW=1 (a free slot stays free otherwise)
    ROW_LIVE = 4     // heard or seen at once while it changes: Cancel puts back the value Options opened with
};

struct Row
{
    int key;        // RowKey
    int page;       // OptionsLayout::Page
    int kind;       // Kind
    int applies;    // Applies
    Text caption;   // its caption (as the page shows it; a button's caption may carry its value)
    Text hint;      // what it does: the hint line while it has the focus or the mouse (TXT_NONE: the keys' hint)
    int setting;    // Setting it shows and changes (SET_NONE for buttons)
    int control;    // the button id a click hits (box, slider, button)
    int label;      // the button id that carries the caption (the focus mark goes there)
    int value;      // SLIDER: the button id showing its number (0: none)
    int onCode;     // TOGGLE: the box's code when ticked; SLIDER: its press code; buttons: their click code
    int offCode;    // TOGGLE: the box's code when cleared; SLIDER: its release code
    int moveCode;   // SLIDER: its code while dragged
    int min, max, step;   // SLIDER: its range and one key step
    int target;     // PAGE / BACK: the page it opens (OptionsLayout::Page)
    int slot, col;  // ROW_BUILT: the page row of its controls, the column (0 / 1; -1 the whole width)
    int flags;      // RowFlags
    const Text *names;   // CYCLE with a setting: the name of each value 0..count-1 (the button shows "caption: name")
    int count;
};

namespace L = OptionsLayout;

static const Text kNoText = {TXT_NONE, 0};
inline constexpr Text Adv(int id) { return {TXT_ADVANCED, id}; }
inline constexpr Text Dlg(int id) { return {TXT_DIALOGS, id}; }
inline constexpr Text Tip(int id) { return {TXT_TOOLTIP, id}; }
inline constexpr Text Cmn(int id) { return {TXT_COMMON, id}; }

// rows whose controls yw.cpp builds and kItems places (the 1998 page's rows and the page buttons)
inline constexpr Row Toggle(int key, int page, int applies, Text cap, Text hint, int setting, int box, int label,
                            int on, int off)
{
    return {key, page, KIND_TOGGLE, applies, cap, hint, setting, box, label, 0, on, off, 0, 0, 1, 1, L::PAGE_NONE,
            -1, 0, 0, nullptr, 0};
}
inline constexpr Row Slider(int key, int page, int applies, Text cap, Text hint, int setting, int slider, int label,
                            int value, int press, int release, int move, int mn, int mx, int step, int flags = 0)
{
    return {key, page, KIND_SLIDER, applies, cap, hint, setting, slider, label, value, press, release, move, mn, mx,
            step, L::PAGE_NONE, -1, 0, flags, nullptr, 0};
}
inline constexpr Row Button(int key, int page, int kind, int applies, Text cap, Text hint, int control, int label,
                            int code, int target = L::PAGE_NONE)
{
    return {key, page, kind, applies, cap, hint, SET_NONE, control, label, 0, code, 0, 0, 0, 0, 0, target, -1, 0, 0,
            nullptr, 0};
}
// rows that build their own controls in a free slot, from a base id (see the recipe at the top)
inline constexpr Row BuiltSlider(int key, int page, int applies, Text cap, Text hint, int setting, int base, int slot,
                                 int mn, int mx, int step, int flags = 0)
{
    return {key, page, KIND_SLIDER, applies, cap, hint, setting, base + 1, base, base + 2, base + 1, base, base + 2,
            mn, mx, step, L::PAGE_NONE, slot, 0, ROW_BUILT | flags, nullptr, 0};
}
inline constexpr Row BuiltToggle(int key, int page, int applies, Text cap, Text hint, int setting, int base, int slot,
                                 int col, int flags = 0)
{
    return {key, page, KIND_TOGGLE, applies, cap, hint, setting, base, base + 1, 0, base, base + 1, 0, 0, 1, 1,
            L::PAGE_NONE, slot, col, ROW_BUILT | flags, nullptr, 0};
}
inline constexpr Row BuiltButton(int key, int page, int kind, int applies, Text cap, Text hint, int base, int slot,
                                 int col, int target = L::PAGE_NONE, int flags = 0)
{
    return {key, page, kind, applies, cap, hint, SET_NONE, base, base, 0, base, 0, 0, 0, 0, 0, target, slot, col,
            ROW_BUILT | flags, nullptr, 0};
}
// a button that steps a setting through named values (0..count-1), wrapping: "caption: name"
inline constexpr Row BuiltCycle(int key, int page, int applies, Text cap, Text hint, int setting, const Text *names,
                                int count, int base, int slot, int col, int flags = 0)
{
    return {key, page, KIND_CYCLE, applies, cap, hint, setting, base, base, 0, base, 0, 0, 0, count - 1, 1,
            L::PAGE_NONE, slot, col, ROW_BUILT | flags, names, count};
}

static const Text kSeatColourNames[] = {Adv(Locale::ADV_COLOURS_STANDARD), Adv(Locale::ADV_COLOURS_SAFE)};
#ifdef UA_TEST_HOOKS
static const Text kTestCycleNames[] = {Adv(Locale::ADV_OPTPAGE_AT_ONCE), Adv(Locale::ADV_OPTPAGE_NEXT_MISSION),
                                       Adv(Locale::ADV_OPTPAGE_AFTER_RESTART)};
#endif

// Captions: the ones the 1998 page had come from its texts (Dialogs / Common block), the newer ones from the
// Advanced block (a button that shows its value, as LOOK: 1998, names the caption part); hints are the 1998
// tooltips or the newer hover hints where the row has one. Applies: SCOPE item 11 (LOOK: a restart, F10 previews
// it in a mission; QUALITY: per feature, its interface art after a restart).
static const Row kRows[] = {
    // Options
    Button(ROW_LOOK, L::PAGE_MAIN, KIND_CYCLE, APPLIES_AFTER_RESTART, Adv(Locale::ADV_GFX_LOOK), kNoText,
           L::ID_LOOK, L::ID_LOOK, 1142),
    Button(ROW_QUALITY, L::PAGE_MAIN, KIND_CYCLE, APPLIES_MIXED, Adv(Locale::ADV_GFX_QUALITY), kNoText,
           L::ID_QUALITY, L::ID_QUALITY, 1245),
    Button(ROW_RES, L::PAGE_MAIN, KIND_LIST, APPLIES_NEXT_MISSION, Dlg(Locale::DLG_S_RES), Tip(Locale::TIP_CONF_RESOLUTION),
           L::ID_RES, L::ID_CAP_RES, 1100),
    Button(ROW_TVMODE, L::PAGE_MAIN, KIND_CYCLE, APPLIES_NEXT_MISSION, Adv(Locale::ADV_TV_MODE), Adv(Locale::ADV_TV_HINT),
           L::ID_TVMODE, L::ID_TVMODE, 1290),
    Toggle(ROW_WINDOWED, L::PAGE_MAIN, APPLIES_AT_ONCE, Adv(Locale::ADV_WINDOWEDMODE), Tip(Locale::TIP_MENU_WINDOWED),
           SET_WINDOWED, L::ID_WINDOWED, L::ID_CAP_WINDOWED, 1130, 1131),
    Button(ROW_ADVANCED, L::PAGE_MAIN, KIND_PAGE, APPLIES_AT_ONCE, Adv(Locale::ADV_OPT_ADVANCED), kNoText,
           L::ID_ADVANCED, L::ID_ADVANCED, 1143, L::PAGE_ADVANCED),
    Button(ROW_TOSOUND, L::PAGE_MAIN, KIND_PAGE, APPLIES_AT_ONCE, Adv(Locale::ADV_OPT_SOUND), Adv(Locale::ADV_OPTPAGE_SOUND_HINT),
           L::ID_TOSOUND, L::ID_TOSOUND, L::CODE_TOSOUND, L::PAGE_SOUND),
    Button(ROW_TOGAME, L::PAGE_MAIN, KIND_PAGE, APPLIES_AT_ONCE, Adv(Locale::ADV_OPT_GAME), Adv(Locale::ADV_OPTPAGE_GAME_HINT),
           L::ID_TOGAME, L::ID_TOGAME, L::CODE_TOGAME, L::PAGE_GAME),
    Button(ROW_STATS, L::PAGE_MAIN, KIND_CYCLE, APPLIES_AT_ONCE, Adv(Locale::ADV_STATS_ON), kNoText,
           L::ID_STATS, L::ID_STATS, 1240),
    Button(ROW_BUG, L::PAGE_MAIN, KIND_ACTION, APPLIES_AT_ONCE, Adv(Locale::ADV_REPORT_BUG), kNoText,
           L::ID_BUG, L::ID_BUG, 1241),
    Button(ROW_OK, L::PAGE_MAIN, KIND_ACTION, APPLIES_AT_ONCE, Cmn(Locale::CMN_OK), Tip(Locale::TIP_CONF_APPLY),
           L::ID_OK, L::ID_OK, 1124),
    Button(ROW_CANCEL, L::PAGE_MAIN, KIND_ACTION, APPLIES_AT_ONCE, Cmn(Locale::CMN_CANCEL), Tip(Locale::TIP_CONF_CLOSE),
           L::ID_CANCEL, L::ID_CANCEL, 1125),
    Button(ROW_HELP, L::PAGE_MAIN, KIND_ACTION, APPLIES_AT_ONCE, Cmn(Locale::CMN_HELP), Tip(Locale::TIP_MENU_HELP),
           L::ID_HELP, L::ID_HELP, 1250),
    // Sound: all live in a mission (the volumes follow the sliders as they move)
    Slider(ROW_SOUNDVOL, L::PAGE_SOUND, APPLIES_AT_ONCE, Dlg(Locale::DLG_S_FXVOL), Tip(Locale::TIP_CONF_FXVOLUME),
           SET_SOUND_VOLUME, L::ID_VOL, L::ID_CAP_VOL, L::ID_VOLVAL, 1115, 1117, 1116, 1, 127, 8, ROW_LIVE),
    Slider(ROW_MUSICVOL, L::PAGE_SOUND, APPLIES_AT_ONCE, Dlg(Locale::DLG_S_CDVOL), Tip(Locale::TIP_CONF_MUSICVOLUME),
           SET_MUSIC_VOLUME, L::ID_MVOL, L::ID_CAP_MVOL, L::ID_MVOLVAL, 1118, 1120, 1119, 1, 127, 8, ROW_LIVE),
    Toggle(ROW_MUSIC, L::PAGE_SOUND, APPLIES_AT_ONCE, Dlg(Locale::DLG_S_ENCDAUD), Tip(Locale::TIP_CONF_MUSIC),
           SET_MUSIC, L::ID_MUSIC, L::ID_CAP_MUSIC, 1128, 1129),
    Toggle(ROW_STEREO, L::PAGE_SOUND, APPLIES_AT_ONCE, Dlg(Locale::DLG_S_INVERT), Tip(Locale::TIP_CONF_CHANNELS),
           SET_SWAP_LR, L::ID_STEREO, L::ID_CAP_STEREO, 1112, 1111),
    Button(ROW_SOUNDBACK, L::PAGE_SOUND, KIND_BACK, APPLIES_AT_ONCE, Adv(Locale::ADV_GFX_BASIC), kNoText,
           L::ID_SOUNDBACK, L::ID_SOUNDBACK, L::CODE_SOUNDBACK, L::PAGE_MAIN),
    // Game
    Button(ROW_TIPSRESET, L::PAGE_GAME, KIND_ACTION, APPLIES_AT_ONCE, Adv(Locale::ADV_TIPS_RESET), kNoText,
           L::ID_TIPSRESET, L::ID_TIPSRESET, L::CODE_TIPSRESET),
    Slider(ROW_FX, L::PAGE_GAME, APPLIES_AT_ONCE, Dlg(Locale::DLG_S_DESTRFX), Tip(Locale::TIP_CONF_EXPLODES),
           SET_EXPLOSIONS, L::ID_FX, L::ID_CAP_FX, L::ID_FXVAL, 1108, 1109, 1110, 0, 16, 1),
    Toggle(ROW_ENEMYIND, L::PAGE_GAME, APPLIES_AT_ONCE, Dlg(Locale::DLG_S_ENMYINDIC), Tip(Locale::TIP_CONF_ENEMYSIGNS),
           SET_ENEMY_INDICATORS, L::ID_ENEMYIND, L::ID_CAP_ENEMYIND, 1126, 1127),
    Toggle(ROW_WALLSIG, L::PAGE_GAME, APPLIES_NEXT_MISSION, Adv(Locale::ADV_WALLSIG), kNoText,
           SET_WALL_SIGNATURES, L::ID_WALLSIG, L::ID_CAP_WALLSIG, 1140, 1141),
    Toggle(ROW_SHOWFPS, L::PAGE_GAME, APPLIES_AT_ONCE, Adv(Locale::ADV_OPT_SHOWFPS), kNoText,
           SET_SHOW_FPS, L::ID_SHOWFPS, L::ID_CAP_SHOWFPS, L::CODE_SHOWFPS_ON, L::CODE_SHOWFPS_OFF),
    Toggle(ROW_TIPS, L::PAGE_GAME, APPLIES_NEXT_MISSION, Adv(Locale::ADV_TIPS_ROW), kNoText,
           SET_BEGINNER_TIPS, L::ID_TIPS, L::ID_CAP_TIPS, L::CODE_TIPS_ON, L::CODE_TIPS_OFF),
    Button(ROW_CMDR, L::PAGE_GAME, KIND_CYCLE, APPLIES_NEXT_MISSION, Adv(Locale::ADV_CMDR), Adv(Locale::ADV_CMDR_HELP),
           L::ID_CMDR, L::ID_CAP_CMDR, L::ID_CMDR),
#if !defined(UA_VR_ENABLED) && !defined(__ANDROID__)
    // help stuck computer-flown aircraft: off by default, desktop single player (src/flyer_recovery.h; VR builds never)
    BuiltToggle(ROW_FLYREC, L::PAGE_GAME, APPLIES_NEXT_MISSION, Adv(Locale::ADV_FLYER_RECOVERY),
                Adv(Locale::ADV_FLYER_RECOVERY_HINT), SET_FLYER_RECOVERY, 1330, 7, 0),
#endif
    // co-op display choices: this screen only, nothing is sent (src/coop_prefs.h)
    BuiltToggle(ROW_COOPAWARDS, L::PAGE_GAME, APPLIES_AT_ONCE, Adv(Locale::ADV_AWARDS_ROW), kNoText, SET_COOP_AWARDS, 1332, 8, 0),
    BuiltToggle(ROW_HIDECODES, L::PAGE_GAME, APPLIES_AT_ONCE, Adv(Locale::ADV_HIDE_CODES_ROW), kNoText, SET_HIDE_CODES, 1334, 8, 1),
    BuiltCycle(ROW_SEATCOLOURS, L::PAGE_GAME, APPLIES_AT_ONCE, Adv(Locale::ADV_COLOURS_ROW), kNoText, SET_SEAT_COLOURS,
               kSeatColourNames, 2, 1336, 9, -1),
    BuiltToggle(ROW_PINGS, L::PAGE_GAME, APPLIES_AT_ONCE, Adv(Locale::ADV_PING_SHOW), Adv(Locale::ADV_PING_SHOW_HINT),
                SET_SHOW_PINGS, 1338, 10, 0),
    // single player: steer turns the Host Station; off by default (src/station_turn_game.h)
    BuiltToggle(ROW_TURNING, L::PAGE_GAME, APPLIES_AT_ONCE, Adv(Locale::ADV_TURN_OPT), Adv(Locale::ADV_TURN_OPT_HINT),
                SET_STATION_TURNING, 1350, 10, 1),
#ifdef UA_TEST_HOOKS
    // the recipe's proof (test builds only, shown with UA_TEST_OPTIONS_ROW=1): one line each, nothing else in the
    // layout: a cycle through three named values, and a slider heard at once that Cancel puts back
    BuiltCycle(ROW_TESTCYCLE, L::PAGE_GAME, APPLIES_AFTER_RESTART, Adv(Locale::ADV_OPTPAGE_PARTLY_RESTART),
               Adv(Locale::ADV_OPTPAGE_KEYS_HINT), SET_TEST_CYCLE, kTestCycleNames, 3, 1352, 14, -1, ROW_TEST),
    BuiltSlider(ROW_TESTSLIDER, L::PAGE_GAME, APPLIES_AT_ONCE, Adv(Locale::ADV_OPTPAGE_AT_ONCE),
                Adv(Locale::ADV_OPTPAGE_KEYS_HINT), SET_TEST, 1353, 15, 0, 20, 2, ROW_TEST | ROW_LIVE),
#endif
    Button(ROW_GAMEBACK, L::PAGE_GAME, KIND_BACK, APPLIES_AT_ONCE, Adv(Locale::ADV_GFX_BASIC), kNoText,
           L::ID_GAMEBACK, L::ID_GAMEBACK, L::CODE_GAMEBACK, L::PAGE_MAIN),
};
static const size_t kRowCount = sizeof(kRows) / sizeof(kRows[0]);

// a set of pages' rows: the Options pages above, or another menu's rows in the same shape (a paused mission's)
struct Table
{
    const Row *rows;
    size_t count;
};
static const Table kOptionsTable = {kRows, kRowCount};

inline const Row *Find(int key, const Table &t = kOptionsTable)
{
    for (size_t i = 0; i < t.count; i++)
        if ( t.rows[i].key == key )
            return &t.rows[i];
    return nullptr;
}

// the row whose control, caption or number is this button (nullptr: none)
inline const Row *ByButton(int id, const Table &t = kOptionsTable)
{
    for (size_t i = 0; i < t.count; i++)
        if ( id && (t.rows[i].control == id || t.rows[i].label == id || t.rows[i].value == id) )
            return &t.rows[i];
    return nullptr;
}

// the button on another page that opens this page (SOUND for the Sound page; the focus goes back to it when the page
// closes): nullptr when none. A Back button (KIND_BACK) opens nothing new, so it is never an opener.
inline const Row *Opener(int page, const Table &t = kOptionsTable)
{
    for (size_t i = 0; i < t.count; i++)
        if ( t.rows[i].kind == KIND_PAGE && t.rows[i].target == page && t.rows[i].page != page )
            return &t.rows[i];
    return nullptr;
}

// a page of the Options button set (shown / hidden by AllItems), as opposed to a page of its own (ADVANCED)
inline bool InSetPage(int page)
{
    return page == L::PAGE_MAIN || page == L::PAGE_DISPLAY || page == L::PAGE_SOUND || page == L::PAGE_GAME;
}

// what a control's own event (click code) means for its row
enum Event
{
    EV_NONE = 0,         // not one of the table's events (the host's own buttons: CYCLE / ACTION / LIST clicks)
    EV_TICK, EV_UNTICK,  // a tick box was ticked / cleared
    EV_PRESS, EV_MOVE, EV_RELEASE,   // a slider was pressed / dragged / let go
    EV_PAGE,             // a page button: open the row's target (a page of this button set)
    EV_CYCLE             // a cycle with a setting: its next value
};

inline Event EventOf(const Row &r, int code)
{
    if ( !code )
        return EV_NONE;
    switch ( r.kind )
    {
    case KIND_TOGGLE:
        return code == r.onCode ? EV_TICK : (code == r.offCode ? EV_UNTICK : EV_NONE);
    case KIND_SLIDER:
        return code == r.onCode ? EV_PRESS : (code == r.moveCode ? EV_MOVE : (code == r.offCode ? EV_RELEASE : EV_NONE));
    case KIND_PAGE:
    case KIND_BACK:
        return code == r.onCode && InSetPage(r.target) ? EV_PAGE : EV_NONE;
    case KIND_CYCLE:
        return code == r.onCode && r.setting != SET_NONE && r.count > 0 ? EV_CYCLE : EV_NONE;
    default:
        return EV_NONE;
    }
}

// the row a click code belongs to, with what it means (nullptr / EV_NONE: not the table's)
inline const Row *ByCode(int code, Event *ev, const Table &t = kOptionsTable)
{
    for (size_t i = 0; i < t.count; i++)
    {
        const Event e = EventOf(t.rows[i], code);
        if ( e != EV_NONE )
        {
            if ( ev )
                *ev = e;
            return &t.rows[i];
        }
    }
    if ( ev )
        *ev = EV_NONE;
    return nullptr;
}

// the controls of a row that builds its own (ROW_BUILT), placed in its slot: caption + slider + number, box +
// caption, or one button. Returns how many (0 for the other rows: kItems places theirs).
inline size_t RowItems(const Row &r, L::Item out[3])
{
    if ( !(r.flags & ROW_BUILT) )
        return 0;
    const int col = r.col < 0 ? 0 : r.col;
    switch ( r.kind )
    {
    case KIND_SLIDER:
        out[0] = {r.label, r.page, r.slot, L::K_SLIDLAB, 0};
        out[1] = {r.control, r.page, r.slot, L::K_SLIDER, 0};
        out[2] = {r.value, r.page, r.slot, L::K_SLIDVAL, 0};
        return 3;
    case KIND_TOGGLE:
        out[0] = {r.control, r.page, r.slot, L::K_BOX, col};
        out[1] = {r.label, r.page, r.slot, L::K_BOXCAP, col};
        return 2;
    default:
        out[0] = {r.control, r.page, r.slot, r.col < 0 ? L::K_FULL : L::K_HALF, col};
        return 1;
    }
}

// every control of the pages: kItems and the built rows' controls (the renderer's and the layout tests' list)
inline std::vector<L::Item> AllItems(const Table &t = kOptionsTable)
{
    std::vector<L::Item> v(L::kItems, L::kItems + L::kItemCount);
    for (size_t i = 0; i < t.count; i++)
    {
        L::Item it[3];
        const size_t n = RowItems(t.rows[i], it);
        v.insert(v.end(), it, it + n);
    }
    return v;
}

// Whoever owns the values and draws them (the title shell's Options copy; later a paused mission)
class Host
{
public:
    virtual ~Host() {}
    // the row is drawn and can take the focus (built in this build, on the open page, not greyed)
    virtual bool Usable(const Row &r) = 0;
    // TOGGLE: 0 / 1 as the control shows it; SLIDER: its value
    virtual int Get(const Row &r) = 0;
    // TOGGLE / SLIDER: set it (the control shows it; the change counts for OK, or applies, as the host does it)
    virtual void Set(const Row &r, int value) = 0;
    // CYCLE / ACTION / LIST: the row's own action (what a click on it does)
    virtual void Click(const Row &r) = 0;
    // PAGE / BACK: open the row's target page
    virtual void OpenPage(const Row &r, int page) = 0;
};

// keys and controller presses, as the handler reads them
enum Key { KEY_NONE = 0, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER };

// what the handler did
enum Result
{
    RES_NONE = 0,    // nothing: the key is the page's (Enter with no focus = OK, as always)
    RES_MOVED,       // the focus moved (or appeared)
    RES_CHANGED,     // a value stepped (Set) or a control was clicked (Click)
    RES_USED         // a row has the focus but the key does nothing to it (Enter on a slider, Left on a button, a
                     // slider at its end): the key is used up all the same, so Enter never falls through to OK
};

// the next usable row of the page from focus (a RowKey, -1 = none) in direction dir (+1 down, -1 up), in table
// order, wrapping; -1 when the page has no usable row. No focus (or a focus not on the page): Down takes the first
// row, Up the last.
inline int Move(int page, int focus, int dir, Host &h, const Table &t = kOptionsTable)
{
    int first = -1, last = -1, prev = -1, next = -1;
    bool seen = false;
    for (size_t i = 0; i < t.count; i++)
    {
        const Row &r = t.rows[i];
        if ( r.page != page || !h.Usable(r) )
            continue;
        if ( first < 0 )
            first = r.key;
        if ( r.key == focus )
            seen = true;
        else if ( !seen )
            prev = r.key;
        else if ( next < 0 )
            next = r.key;
        last = r.key;
    }
    if ( first < 0 )
        return -1;
    if ( !seen )
        return dir < 0 ? last : first;
    if ( dir < 0 )
        return prev >= 0 ? prev : last;
    return next >= 0 ? next : first;
}

// one step of a row's value: dir -1 (Left), +1 (Right), 0 (Enter). True when something changed.
inline bool Step(const Row &r, int dir, Host &h)
{
    switch ( r.kind )
    {
    case KIND_TOGGLE:
        h.Set(r, h.Get(r) ? 0 : 1);
        return true;
    case KIND_SLIDER:
    {
        if ( !dir )
            return false;
        const int cur = h.Get(r);
        int v = cur + dir * (r.step > 0 ? r.step : 1);
        v = v < r.min ? r.min : (v > r.max ? r.max : v);
        if ( v == cur )
            return false;
        h.Set(r, v);
        return true;
    }
    case KIND_CYCLE:
        if ( dir < 0 )
            return false;   // cycles step one way, as the mouse steps them: Enter / Right step on, Left does nothing
        if ( r.setting != SET_NONE && r.count > 0 )
            h.Set(r, (h.Get(r) + 1) % r.count);   // a cycle of the table: its next value
        else
            h.Click(r);                            // a 1998 button: its own click
        return true;
    case KIND_PAGE:
    case KIND_BACK:
        if ( dir )
            return false;
        h.OpenPage(r, r.target);
        return true;
    default:
        if ( dir )
            return false;   // Left / Right do nothing to a button
        h.Click(r);
        return true;
    }
}

// The one input handler. page: the open page; focus: the focused RowKey (-1 none; kept up to date). A focus that
// is not usable any more (its row went grey or hidden) counts as none.
inline Result Handle(int page, int &focus, Key k, Host &h, const Table &t = kOptionsTable)
{
    const Row *f = focus >= 0 ? Find(focus, t) : nullptr;
    if ( f && (f->page != page || !h.Usable(*f)) )
    {
        f = nullptr;
        focus = -1;
    }
    switch ( k )
    {
    case KEY_UP:
    case KEY_DOWN:
    {
        const int n = Move(page, focus, k == KEY_UP ? -1 : 1, h, t);
        if ( n < 0 )
            return RES_NONE;
        focus = n;
        return RES_MOVED;
    }
    case KEY_LEFT:
    case KEY_RIGHT:
        if ( !f )
            return RES_NONE;
        return Step(*f, k == KEY_LEFT ? -1 : 1, h) ? RES_CHANGED : RES_USED;
    case KEY_ENTER:
        if ( !f )
            return RES_NONE;   // no row chosen with the keys: Enter is OK, as it always was
        return Step(*f, 0, h) ? RES_CHANGED : RES_USED;
    default:
        return RES_NONE;
    }
}

// A control's own event (EventOf) done to its row through the host, as a key would: a tick box ticked / cleared, a
// cycle stepped, a page button's target opened. Slider press / drag / release are the host's (its preview and the
// widget's own value); false for them.
inline bool Dispatch(const Row &r, Event ev, Host &h)
{
    switch ( ev )
    {
    case EV_TICK:   h.Set(r, 1); return true;
    case EV_UNTICK: h.Set(r, 0); return true;
    case EV_CYCLE:  h.Set(r, r.count > 0 ? (h.Get(r) + 1) % r.count : 0); return true;
    case EV_PAGE:   h.OpenPage(r, r.target); return true;
    default:        return false;
    }
}

// a cycle row's name for a value (TXT_NONE: no names)
inline Text CycleName(const Row &r, int v)
{
    return (r.names && v >= 0 && v < r.count) ? r.names[v] : kNoText;
}

// Live rows (ROW_LIVE): the values when the pages open, by Setting, and Cancel putting them back through the host
inline void Snapshot(Host &h, int bySetting[SET_COUNT], const Table &t = kOptionsTable)
{
    for (size_t i = 0; i < t.count; i++)
        if ( (t.rows[i].flags & ROW_LIVE) && t.rows[i].setting > SET_NONE && t.rows[i].setting < SET_COUNT )
            bySetting[t.rows[i].setting] = h.Get(t.rows[i]);
}
inline int CancelLive(Host &h, const int bySetting[SET_COUNT], const Table &t = kOptionsTable)
{
    int n = 0;
    for (size_t i = 0; i < t.count; i++)
    {
        const Row &r = t.rows[i];
        if ( (r.flags & ROW_LIVE) && r.setting > SET_NONE && r.setting < SET_COUNT && h.Get(r) != bySetting[r.setting] )
        {
            h.Set(r, bySetting[r.setting]);
            n++;
        }
    }
    return n;
}

// where a chosen row goes after a page change: back to the button that opened the page left (SOUND, GAME), else
// the new page's first usable row; -1 when no row was chosen (the mouse page as always)
inline int FocusAfterPage(int from, int to, int focus, Host &h, const Table &t = kOptionsTable)
{
    if ( focus < 0 )
        return -1;
    const Row *op = Opener(from, t);
    return (op && op->page == to && h.Usable(*op)) ? op->key : Move(to, -1, 1, h, t);
}

// the note a row shows in a mission when its change does not take effect at once (TXT_NONE: no note)
inline Text AppliesNote(int applies)
{
    switch ( applies )
    {
    case APPLIES_NEXT_MISSION:    return Adv(Locale::ADV_OPTPAGE_NEXT_MISSION);
    case APPLIES_AFTER_RESTART:   return Adv(Locale::ADV_OPTPAGE_AFTER_RESTART);
    case APPLIES_RELOADS_MISSION: return Adv(Locale::ADV_OPTPAGE_RELOADS);
    case APPLIES_MIXED:           return Adv(Locale::ADV_OPTPAGE_PARTLY_RESTART);
    default:                      return kNoText;
    }
}

}

#endif
