// Built-in translations (src/locale/builtin.h): every text added or changed since the v0.8.5 release has a
// non-empty translation in every language the game offers (and the older port texts in kAlso) (German, French, Russian, Japanese; English is the
// built-in default), with the same placeholders in the same order, the same number of '|' parts and line
// breaks, valid UTF-8 and only characters the language's fonts draw. No SDL, no game data; with the repo's
// locale/ folder as the argument it also checks that each shipped language file is recognised.
//   c++ -std=c++14 -Wall -Itests/locale_stub -Isrc tests/locale_builtin_test.cpp src/locale/builtin.cpp \
//       src/locale/lang_de.cpp src/locale/lang_fr.cpp src/locale/lang_ru.cpp src/locale/lang_ja.cpp \
//       src/locale/default.cpp src/pad_remap.cpp -o locale_builtin_test && ./locale_builtin_test locale
#include "locale/builtin.h"
#include "locale/format_sig.h"
#include "locale/default.h"
#include "locale/strid.h"
#include "pad_remap.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace Locale;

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

// Every id whose English text is new or changed since v0.8.5 (git diff v0.8.5 -- src/locale/default.cpp).
// A text added later belongs here too, with its four translations.
static const int32_t kRequired[] = {
    LBL_TITLES + TITLE_LOCALE,
    LBL_ADVANCED + ADV_CTRLSETTINGS,
    LBL_ADVANCED + ADV_CINEMA,
    LBL_ADVANCED + ADV_CIN_INTRO,
    LBL_ADVANCED + ADV_CIN_BRIEFING,
    LBL_ADVANCED + ADV_CIN_CONTACT,
    LBL_ADVANCED + ADV_CIN_WIN,
    LBL_ADVANCED + ADV_CIN_LOSE,
    LBL_ADVANCED + ADV_CIN_LOCKED,
    LBL_ADVANCED + ADV_CIN_HINT,
    LBL_ADVANCED + ADV_LOOK_HINT1,
    LBL_ADVANCED + ADV_LOOK_HINT2,
    LBL_ADVANCED + ADV_LOOK_ROW,
    LBL_ADVANCED + ADV_LOOK_1998,
    LBL_ADVANCED + ADV_LOOK_REFORGED,
    LBL_ADVANCED + ADV_LOOK_COMPARE,
    LBL_ADVANCED + ADV_LOOK_HINTROW,
    LBL_ADVANCED + ADV_LOOK_SAVED,
    LBL_ADVANCED + ADV_LOOK_UNAVAIL,
    LBL_ADVANCED + ADV_LOOK_NOW,
    LBL_ADVANCED + ADV_CIN_INTRO2,
    LBL_ADVANCED + ADV_CIN_NOVIDEO,
    LBL_ADVANCED + ADV_LOOK_FAILED,
    LBL_ADVANCED + ADV_LOOK_CMPFAIL,
    LBL_ADVANCED + ADV_LOOK_ON,
    LBL_ADVANCED + ADV_LOOK_OFF,
    LBL_ADVANCED + ADV_CIN_OFF,
    LBL_ADVANCED + ADV_CIN_FAILED,
    LBL_ADVANCED + ADV_LOOK_LOST,
    LBL_ADVANCED + ADV_LOOK_BEAM,
    LBL_ADVANCED + ADV_INVERT_PADX,
    LBL_ADVANCED + ADV_INVERT_MOUSEY,
    LBL_ADVANCED + ADV_INVERT_MOUSEX,
    LBL_ADVANCED + ADV_ASPECT,
    LBL_ADVANCED + ADV_ASPECT_STRETCH,
    LBL_ADVANCED + ADV_ASPECT_KEEP43,
    LBL_ADVANCED + ADV_ASPECT_FILL,
    LBL_ADVANCED + ADV_UISIZE,
    LBL_ADVANCED + ADV_UISIZE_AUTO,
    LBL_ADVANCED + ADV_HIGHDPI,
    LBL_ADVANCED + ADV_STATE_ON,
    LBL_ADVANCED + ADV_STATE_OFF,
    LBL_ADVANCED + ADV_STATE_FMT,
    LBL_ADVANCED + ADV_SAVEFAILED,
    LBL_ADVANCED + ADV_SAVEFAILED2,
    LBL_ADVANCED + ADV_WONTITLE,
    LBL_ADVANCED + ADV_WONREPLAY,
    LBL_ADVANCED + ADV_WONSTAY,
    LBL_ADVANCED + ADV_REPLAYSTART,
    LBL_ADVANCED + ADV_RLYREPLAY,
    LBL_ADVANCED + ADV_QUITAGAIN,
    LBL_ADVANCED + ADV_SAVEFULL,
    LBL_ADVANCED + ADV_SAVEBUSY,
    LBL_ADVANCED + ADV_WONNOTE,
    LBL_ADVANCED + ADV_VIEWSHAPE,
    LBL_ADVANCED + ADV_VIEWSHAPE_ROUND,
    LBL_ADVANCED + ADV_VIEWSHAPE_WIDE,
    LBL_ADVANCED + ADV_GFX_LOOK,
    LBL_ADVANCED + ADV_GFX_QUALITY,
    LBL_ADVANCED + ADV_GFX_Q_LOW,
    LBL_ADVANCED + ADV_GFX_Q_MEDIUM,
    LBL_ADVANCED + ADV_GFX_Q_HIGH,
    LBL_ADVANCED + ADV_GFX_Q_ULTRA,
    LBL_ADVANCED + ADV_GFX_Q_AUTO,
    LBL_ADVANCED + ADV_GFX_ADVANCED,
    LBL_ADVANCED + ADV_RESTART_NOTE,
    LBL_ADVANCED + ADV_RESTART_NOW,
    LBL_ADVANCED + ADV_RESTART_LATER,
    LBL_ADVANCED + ADV_RESTART_FINISH,
    LBL_ADVANCED + ADV_LOOK_KEEP,
    LBL_ADVANCED + ADV_LOOK_KEPT,
    LBL_ADVANCED + ADV_CHOOSE_TITLE,
    LBL_ADVANCED + ADV_CHOOSE_LINE,
    LBL_ADVANCED + ADV_GFX_BASIC,
    LBL_ADVANCED + ADV_BENCH_CAPTION,
    LBL_ADVANCED + ADV_ADV_TITLE,
    LBL_ADVANCED + ADV_ADV_RESET,
    LBL_ADVANCED + ADV_ROW_UNITS,
    LBL_ADVANCED + ADV_ROW_BUILDINGS,
    LBL_ADVANCED + ADV_ROW_HDTEX,
    LBL_ADVANCED + ADV_ROW_LIGHTING,
    LBL_ADVANCED + ADV_ROW_FX,
    LBL_ADVANCED + ADV_ROW_GROUND,
    LBL_ADVANCED + ADV_ROW_VIEWDIST,
    LBL_ADVANCED + ADV_ROW_SKY,
    LBL_ADVANCED + ADV_ROW_WEATHER,
    LBL_ADVANCED + ADV_ROW_SHADOWS,
    LBL_ADVANCED + ADV_ROW_GLOW,
    LBL_ADVANCED + ADV_ROW_MARKS,
    LBL_ADVANCED + ADV_ROW_TRAILS,
    LBL_ADVANCED + ADV_ROW_FOG,
    LBL_ADVANCED + ADV_ROW_SHARPUI,
    LBL_ADVANCED + ADV_ROW_MENUSTYLE,
    LBL_ADVANCED + ADV_ROW_VIDEOS,
    LBL_ADVANCED + ADV_VAL_OFF,
    LBL_ADVANCED + ADV_VAL_ON,
    LBL_ADVANCED + ADV_VAL_SOFT,
    LBL_ADVANCED + ADV_VAL_FULL,
    LBL_ADVANCED + ADV_VAL_MAX,
    LBL_ADVANCED + ADV_VAL_SHORT,
    LBL_ADVANCED + ADV_VAL_FAR,
    LBL_ADVANCED + ADV_VAL_MAXIMUM,
    LBL_ADVANCED + ADV_VAL_ICONS,
    LBL_ADVANCED + ADV_VAL_4K,
    LBL_ADVANCED + ADV_VAL_1998,
    LBL_ADVANCED + ADV_VAL_REFORGED,
    LBL_ADVANCED + ADV_VAL_SKY3D,
    LBL_ADVANCED + ADV_VAL_ASLOOK,
    LBL_ADVANCED + ADV_VAL_ROUND,
    LBL_ADVANCED + ADV_VAL_WIDE,
    LBL_ADVANCED + ADV_HELP_ASK,
    LBL_ADVANCED + ADV_PAUSED,
    LBL_ADVANCED + ADV_MENU_TO_REFORGED,
    LBL_ADVANCED + ADV_MENU_TO_1998,
    LBL_ADVANCED + ADV_MENU_COMPARE,
    LBL_ADVANCED + ADV_MENU_TIPROW,
    LBL_ADVANCED + ADV_WIN_TIP,
    LBL_ADVANCED + ADV_OPT_TITLE,
    LBL_ADVANCED + ADV_OPT_TXT2,
    LBL_ADVANCED + ADV_OPT_TXT3,
    LBL_ADVANCED + ADV_OPT_TXT4,
    LBL_ADVANCED + ADV_STATS_ON,
    LBL_ADVANCED + ADV_STATS_OFF,
    LBL_ADVANCED + ADV_REPORT_BUG,
    LBL_ADVANCED + ADV_PAD_JOY,
    LBL_ADVANCED + ADV_PAD_FF,
    LBL_ADVANCED + ADV_ABOUT_OPENUA,
    LBL_ADVANCED + ADV_OPEN_FAIL,
    LBL_ADVANCED + ADV_GAME_MENU,
    LBL_ADVANCED + ADV_RESFIT_NOW,
    LBL_ADVANCED + ADV_RESFIT_ASK,
    LBL_ADVANCED + ADV_RESFIT_USE,
    LBL_ADVANCED + ADV_RESFIT_KEEP,
    LBL_ADVANCED + ADV_OPT_SOUND,
    LBL_ADVANCED + ADV_OPT_GAME,
    LBL_ADVANCED + ADV_OPT_DISPLAY,
    LBL_ADVANCED + ADV_VAL_SHARPER,
    LBL_ADVANCED + ADV_OPT_DEVICE,
    LBL_ADVANCED + ADV_OPT_SKY,
    LBL_ADVANCED + ADV_OPT_STEREO,
    LBL_ADVANCED + ADV_OPT_ADVANCED,
    LBL_ADVANCED + ADV_VAL_MATCHLOOK,
    LBL_ADVANCED + ADV_ROW_CUTSCENES,
    LBL_ADVANCED + ADV_MENU_TIPROW2,
    LBL_ADVANCED + ADV_UISIZE2,
    LBL_ADVANCED + ADV_OPT_SHOWFPS,
    LBL_ADVANCED + ADV_KEYS_1998,
    LBL_ADVANCED + ADV_KEYS_WASD,
    LBL_ADVANCED + ADV_KEYS_ASK_WASD,
    LBL_ADVANCED + ADV_KEYS_ASK_1998,
    LBL_ADVANCED + ADV_KEYS_OTHERS,
    LBL_ADVANCED + ADV_ROUTE_APPEND,
    LBL_ADVANCED + ADV_KEYS_CUSTOM,
    LBL_ADVANCED + ADV_KEYS_WHICH,
    LBL_ADVANCED + ADV_KEYS_YOURS,
    LBL_ADVANCED + ADV_KEYS_KEEP,
    LBL_ADVANCED + ADV_KEYS_TAKE,
    LBL_ADVANCED + ADV_ROUTE_FULL,
    LBL_ADVANCED + ADV_IMPORT_SAVES,
    LBL_ADVANCED + ADV_IMPORT_LEFTOUT,
    LBL_ADVANCED + ADV_IMPORT_TXT1,
    LBL_ADVANCED + ADV_IMPORT_TXT2,
    LBL_ADVANCED + ADV_IMPORT_CHOOSE,
    LBL_ADVANCED + ADV_IMPORT_DO,
    LBL_ADVANCED + ADV_IMPORT_FOUND,
    LBL_ADVANCED + ADV_SAVE_DAMAGED,
    LBL_ADVANCED + ADV_IMPORT_DONE,
    LBL_ADVANCED + ADV_IMPORT_WON,
    LBL_ADVANCED + ADV_IMPORT_DAMAGED,
    LBL_ADVANCED + ADV_IMPORT_CAMPAIGN,
    LBL_ADVANCED + ADV_TV_MODE,
    LBL_ADVANCED + ADV_TV_HINT,
    LBL_ADVANCED + ADV_FB_TITLE,
    LBL_ADVANCED + ADV_FB_TYPES,
    LBL_ADVANCED + ADV_FB_PROMPT,
    LBL_ADVANCED + ADV_FB_SHOT,
    LBL_ADVANCED + ADV_FB_SENT_HEAD,
    LBL_ADVANCED + ADV_FB_LABELS,
    LBL_ADVANCED + ADV_FB_VALUES,
    LBL_ADVANCED + ADV_FB_PRIVACY,
    LBL_ADVANCED + ADV_FB_BUTTONS,
    LBL_ADVANCED + ADV_FB_SENDING,
    LBL_ADVANCED + ADV_FB_SENT,
    LBL_ADVANCED + ADV_FB_FAIL_NET,
    LBL_ADVANCED + ADV_FB_FAIL_TIME,
    LBL_ADVANCED + ADV_FB_FAIL_SIZE,
    LBL_ADVANCED + ADV_FB_FAIL_RATE,
    LBL_ADVANCED + ADV_FB_FAIL_REFUSED,
    LBL_ADVANCED + ADV_FB_FAIL_DOWN,
    LBL_ADVANCED + ADV_FB_NOTES,
    LBL_ADVANCED + ADV_FB_HELP,
    LBL_ADVANCED + ADV_FB_INPUT,
    LBL_ADVANCED + ADV_FB_CREDIT,
    LBL_ADVANCED + ADV_FB_CREDIT_NOTE,
    LBL_ADVANCED + ADV_FB_CREDIT_SHOWN,
    LBL_ADVANCED + ADV_FB_LIST_BTN,
    LBL_ADVANCED + ADV_FB_LIST_TITLE,
    LBL_ADVANCED + ADV_FB_LIST_INFO,
    LBL_ADVANCED + ADV_FB_LIST_COLS,
    LBL_ADVANCED + ADV_FB_LIST_EMPTY,
    LBL_ADVANCED + ADV_FB_LIST_STATUS,
    LBL_ADVANCED + ADV_FB_LIST_STWORDS,
    LBL_ADVANCED + ADV_FB_LIST_BUTTONS,
    LBL_ADVANCED + ADV_FB_LIST_CHECK,
    LBL_ADVANCED + ADV_FB_LIST_DETAIL,
    LBL_ADVANCED + ADV_FB_LIST_NOTES,
    LBL_ADVANCED + ADV_FB_SENT_LISTED,
    LBL_ADVANCED + ADV_FB_CREDIT_ERR,
    LBL_ADVANCED + ADV_CMDR,
    LBL_ADVANCED + ADV_TUNING_LINE,
    LBL_ADVANCED + ADV_CMDR_SMARTER,
    LBL_ADVANCED + ADV_CMDR_CUSTOM,
    LBL_ADVANCED + ADV_CMDR_HELP,
    LBL_ADVANCED + ADV_CMDR_FILE_L1,
    LBL_ADVANCED + ADV_CMDR_FILE_L2,
    LBL_ADVANCED + ADV_TUNING_EDIT,
    LBL_ADVANCED + ADV_TUNING_OPENED,
    LBL_ADVANCED + ADV_TUNING_FOLDER,
    LBL_ADVANCED + ADV_TUNING_OPENIT,
    LBL_ADVANCED + ADV_TUNING_FAILED,
    LBL_ADVANCED + ADV_STICK_TITLE,
    LBL_ADVANCED + ADV_STICK_HINT,
    LBL_ADVANCED + ADV_STICK_MOVE,
    LBL_ADVANCED + ADV_STICK_PRESS,
    LBL_ADVANCED + ADV_STICK_NONE,
    LBL_ADVANCED + ADV_STICK_CONNECTED,
    LBL_ADVANCED + ADV_STICK_INVERT,
    LBL_ADVANCED + ADV_STICK_DEADZONE,
    LBL_ADVANCED + ADV_STICK_RESPONSE,
    LBL_ADVANCED + ADV_STICK_LINEAR,
    LBL_ADVANCED + ADV_STICK_GENTLE,
    LBL_ADVANCED + ADV_STICK_SOFT,
    LBL_ADVANCED + ADV_STICK_LEVER,
    LBL_ADVANCED + ADV_STICK_CLEAR,
    LBL_ADVANCED + ADV_STICK_TAKEN,
    LBL_ADVANCED + ADV_STICK_AX_STEER,
    LBL_ADVANCED + ADV_STICK_AX_PITCH,
    LBL_ADVANCED + ADV_STICK_AX_THROTTLE,
    LBL_ADVANCED + ADV_STICK_AX_RUDDER,
    LBL_ADVANCED + ADV_STICK_AX_GUNY,
    LBL_ADVANCED + ADV_STICK_AX_GUNX,
    LBL_ADVANCED + ADV_STICK_WORDS,
    LBL_ADVANCED + ADV_NEW_TITLE1,
    LBL_ADVANCED + ADV_NEW_TITLE2,
    LBL_ADVANCED + ADV_NEW_START,
    LBL_ADVANCED + ADV_NEW_NOTHANKS,
    LBL_ADVANCED + ADV_TIPS_ROW,
    LBL_ADVANCED + ADV_TIPS_RESET,
    LBL_ADVANCED + ADV_TIPS_RESET_DONE,
    LBL_ADVANCED + ADV_TIP_FIRST + 0,
    LBL_ADVANCED + ADV_TIP_FIRST + 1,
    LBL_ADVANCED + ADV_TIP_FIRST + 2,
    LBL_ADVANCED + ADV_TIP_FIRST + 3,
    LBL_ADVANCED + ADV_TIP_FIRST + 4,
    LBL_ADVANCED + ADV_TIP_FIRST + 5,
    LBL_ADVANCED + ADV_TIP_FIRST + 6,
    LBL_ADVANCED + ADV_TIP_FIRST + 7,
    LBL_ADVANCED + ADV_TIP_FIRST + 8,
    LBL_ADVANCED + ADV_TIP_FIRST + 9,
    LBL_ADVANCED + ADV_TIP_FIRST + 10,
    LBL_ADVANCED + ADV_TIP_FIRST + 11,
    LBL_ADVANCED + ADV_TIP_FIRST + 12,
    LBL_ADVANCED + ADV_TIP_FIRST + 13,
    LBL_ADVANCED + ADV_TIP_FIRST + 14,
    LBL_ADVANCED + ADV_TIP_FIRST + 15,
    LBL_ADVANCED + ADV_TIP_FIRST + 16,
    LBL_ADVANCED + ADV_TIP_FIRST + 17,
    LBL_ADVANCED + ADV_TIP_FIRST + 18,
    LBL_ADVANCED + ADV_TIP_FIRST + 19,
    LBL_ADVANCED + ADV_TIP_FIRST + 20,
    LBL_ADVANCED + ADV_TIP_FIRST + 21,
    LBL_ADVANCED + ADV_TIP_FIRST + 22,
    LBL_ADVANCED + ADV_TIP_FIRST + 23,
    LBL_ADVANCED + ADV_TIP_FIRST + 24,
    LBL_ADVANCED + ADV_TIP_FIRST + 25,
    LBL_ADVANCED + ADV_TIP_SECTOR_GATE,
    LBL_ADVANCED + ADV_KEYASK_TITLE,
    LBL_ADVANCED + ADV_KEYASK_1998,
    LBL_ADVANCED + ADV_KEYASK_MODERN,
    LBL_ADVANCED + ADV_KEYASK_ITEM,
    LBL_ADVANCED + ADV_KEYASK_LATER,
    LBL_ADVANCED + ADV_KEYASK_SHORT,
    LBL_ADVANCED + ADV_KEYASK_BTN_1998,
    LBL_ADVANCED + ADV_KEYASK_BTN_MODERN,
    LBL_ADVANCED + ADV_PADACT_FORWARD,
    LBL_ADVANCED + ADV_PADACT_REVERSE,
    LBL_ADVANCED + ADV_PADACT_AIMUP,
    LBL_ADVANCED + ADV_PADACT_AIMDOWN,
    LBL_ADVANCED + ADV_PADACT_AIMLEFT,
    LBL_ADVANCED + ADV_PADACT_AIMRIGHT,
    LBL_ADVANCED + ADV_PADACT_MENU,
    LBL_ADVANCED + ADV_PADACT_PAUSE,
    LBL_ADVANCED + ADV_PADACT_PAUSE2,
    LBL_ADVANCED + ADV_PADACT_JOYB4,
    LBL_ADVANCED + ADV_PADACT_JOYB5,
    LBL_ADVANCED + ADV_PADACT_JOYB6,
    LBL_ADVANCED + ADV_PADACT_JOYB7,
    LBL_ADVANCED + ADV_PAD_SWAPPED,
    LBL_ADVANCED + ADV_PAD_UNCHANGED,
    LBL_ADVANCED + ADV_PAD_CANCELLED,
    LBL_ADVANCED + ADV_PAD_TIMEOUT,
    LBL_ADVANCED + ADV_PAD_DONE,
    LBL_ADVANCED + ADV_PADBTN_DUP,
    LBL_ADVANCED + ADV_PADBTN_DDOWN,
    LBL_ADVANCED + ADV_PADBTN_DLEFT,
    LBL_ADVANCED + ADV_PADBTN_DRIGHT,
    LBL_ADVANCED + ADV_PADBTN_TOUCHCLICK,
    LBL_ADVANCED + ADV_PADBTN_TOUCH,
    LBL_ADVANCED + ADV_PADBTN_LSCLICK,
    LBL_ADVANCED + ADV_PADBTN_RSCLICK,
    LBL_ADVANCED + ADV_PADBTN_L3,
    LBL_ADVANCED + ADV_PADBTN_R3,
    LBL_ADVANCED + ADV_PADBTN_XBOX,
    LBL_ADVANCED + ADV_PADBTN_PS,
    LBL_ADVANCED + ADV_PADSET_1998,
    LBL_ADVANCED + ADV_PADSET_MODERN,
    LBL_ADVANCED + ADV_PADSET_CUSTOM,
    LBL_ADVANCED + ADV_PADNOSE_LEFT,
    LBL_ADVANCED + ADV_PADNOSE_RIGHT,
    LBL_ADVANCED + ADV_PADNOSE_BOTH,
    LBL_ADVANCED + ADV_PADSIDE_TURNAIM,
    LBL_ADVANCED + ADV_PADSIDE_AIM,
    LBL_ADVANCED + ADV_PADSIDE_UPDOWN,
    LBL_ADVANCED + ADV_PAD_TANKHINT,
    LBL_ADVANCED + ADV_PAD_NOSEHINT,
    LBL_ADVANCED + ADV_PAD_KEPT,
    LBL_ADVANCED + ADV_PAD_NAME,
    LBL_ADVANCED + ADV_RES_NATIVE,
    LBL_ADVANCED + ADV_UISIZE_HINT,
    LBL_ADVANCED + ADV_SCREEN_SYNC,
    LBL_ADVANCED + ADV_SCREEN_SYNC_HINT,
    LBL_ADVANCED + ADV_FPSLIMIT,
    LBL_ADVANCED + ADV_FPSLIMIT_HINT,
    LBL_ADVANCED + ADV_FPSLIMIT_SCREEN,
    LBL_ADVANCED + ADV_FPSLIMIT_UNLIMITED,
    LBL_ADVANCED + ADV_BACKGROUND,
    LBL_ADVANCED + ADV_BACKGROUND_HINT,
    LBL_ADVANCED + ADV_BACKGROUND_KEEP,
    LBL_ADVANCED + ADV_BACKGROUND_MUTE,
    LBL_ADVANCED + ADV_BACKGROUND_PAUSE,
    LBL_ADVANCED + ADV_MONITOR,
    LBL_ADVANCED + ADV_MONITOR_HINT,
    LBL_ADVANCED + ADV_MENU_SETTINGS,
    LBL_ADVANCED + ADV_ROW_RSCALE,
    LBL_ADVANCED + ADV_RSCALE_HINT,
    LBL_ADVANCED + ADV_VAL_PERCENT,
};

// Port texts from before 0.8.5 that the 1998 files have no slot for either and that show on the same pages
// (Options, Input, controller buttons, the language screen, the superwave messages): translated too.
static const int32_t kAlso[] = {
    LBL_FEEDBACK + FEEDBACK_WAVEACT, LBL_FEEDBACK + FEEDBACK_WAVETRIG, LBL_FEEDBACK + FEEDBACK_WAVEFROZ,
    LBL_FEEDBACK + FEEDBACK_WAVEDEACT, LBL_DIALOGS + DLG_L_TITLE, LBL_TIPS + TIP_MENU_WINDOWED,
    LBL_ADVANCED + ADV_WINDOWEDMODE, LBL_ADVANCED + ADV_ENGINERUMBLE, LBL_ADVANCED + ADV_MOVIEHD,
    LBL_ADVANCED + ADV_MOVIEFILL, LBL_ADVANCED + ADV_WALLSIG, LBL_ADVANCED + ADV_TANKSTICK_AIM,
    LBL_ADVANCED + ADV_TANKSTICK_DRIVE, LBL_ADVANCED + ADV_INVERTAIM_TANK, LBL_ADVANCED + ADV_INVERTAIM_AIR,
    LBL_ADVANCED + ADV_PAUSEPAD, LBL_ADVANCED + ADV_PADBUTTONS, LBL_ADVANCED + ADV_PADPRESS,
    LBL_ADVANCED + ADV_PADRESET, LBL_ADVANCED + ADV_PADHINT, LBL_ADVANCED + ADV_PADNOPAD,
};

// The built-in English text of an id (the block's DefaultStrings table).
static bool English(int32_t id, std::string *out)
{
    if ( id >= LBL_ADVANCED && id < LBL_ADVANCED + ADV_MAX )
        *out = DefaultStrings::Advanced[id - LBL_ADVANCED];
    else if ( id >= LBL_TITLES && id < LBL_TITLES + TITLE_MAX )
        *out = DefaultStrings::Titles[id - LBL_TITLES];
    else if ( id >= LBL_FEEDBACK && id < LBL_FEEDBACK + FEEDBACK_MAX )
        *out = DefaultStrings::Feedbacks[id - LBL_FEEDBACK];
    else if ( id >= LBL_DIALOGS && id < LBL_DIALOGS + DLG_MAX )
        *out = DefaultStrings::Dialogs[id - LBL_DIALOGS];
    else if ( id >= LBL_TIPS && id < LBL_TIPS + TIP_MAX )
        *out = DefaultStrings::Tooltips[id - LBL_TIPS];
    else
        return false;
    return true;
}

// UTF-8 to code points; false on a malformed sequence.
static bool Decode(const std::string &s, std::vector<uint32_t> *cps)
{
    for ( size_t i = 0; i < s.size(); )
    {
        unsigned char c = s[i];
        uint32_t cp; int n;
        if ( c < 0x80 ) { cp = c; n = 0; }
        else if ( (c & 0xE0) == 0xC0 ) { cp = c & 0x1F; n = 1; }
        else if ( (c & 0xF0) == 0xE0 ) { cp = c & 0x0F; n = 2; }
        else if ( (c & 0xF8) == 0xF0 ) { cp = c & 0x07; n = 3; }
        else return false;
        for ( int k = 1; k <= n; k++ )
        {
            if ( i + k >= s.size() || (s[i + k] & 0xC0) != 0x80 ) return false;
            cp = (cp << 6) | (s[i + k] & 0x3F);
        }
        if ( (n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) ) return false;
        cps->push_back(cp);
        i += n + 1;
    }
    return true;
}

static int Count(const std::string &s, char c)
{
    int n = 0;
    for ( char x : s ) n += (x == c);
    return n;
}

static bool InList(uint32_t cp, const char *list)
{
    std::vector<uint32_t> l;
    Decode(list, &l);
    for ( uint32_t x : l ) if ( x == cp ) return true;
    return false;
}

// Characters the language's fonts draw: German and French = the 1998 Latin face (Xolonium) and the modern
// Rajdhani (Latin-1 letters used by the 1998 files, plus a few French ones); Russian = Cyrillic without
// the letter yo, as the 1998 Russian file; Japanese = kana, kanji and CJK punctuation (the 1998 font, Textar).
static bool Drawable(Builtin::Lang lang, uint32_t cp)
{
    if ( cp >= 0x20 && cp < 0x7F ) return true;
    switch ( lang )
    {
    case Builtin::LANG_GERMAN:   return InList(cp, "ÄÖÜäöüß");
    case Builtin::LANG_FRENCH:   return InList(cp, "àâäçéèêëîïôöùûüÿœÀÂÇÉÈÊËÎÏÔÙÛÜŒ");
    case Builtin::LANG_RUSSIAN:  return cp >= 0x410 && cp <= 0x44F;
    case Builtin::LANG_JAPANESE: return (cp >= 0x3000 && cp <= 0x30FF) || (cp >= 0x4E00 && cp <= 0x9FFF) ||
                                        (cp >= 0xFF01 && cp <= 0xFF5E);
    default: return false;
    }
}

static void CheckLanguage(Builtin::Lang lang, const std::set<int32_t> &required)
{
    const std::string L = Builtin::Code(lang);
    size_t n = 0;
    const Builtin::Entry *t = Builtin::Table(lang, &n);
    Check(t != nullptr && n > 0, L + ": has a table");
    std::map<int32_t, std::string> by;
    for ( size_t i = 0; i < n; i++ )
    {
        const std::string id = L + " id " + std::to_string(t[i].id);
        Check(by.find(t[i].id) == by.end(), id + ": listed once");
        by[t[i].id] = t[i].text ? t[i].text : "";
        std::string en;
        Check(English(t[i].id, &en) && !en.empty(), id + ": is a built-in English text");
        Check(required.count(t[i].id) == 1, id + ": is a required text (added or changed since v0.8.5, or kAlso)");
    }
    for ( int32_t id : required )
    {
        const std::string tag = L + " id " + std::to_string(id);
        auto it = by.find(id);
        Check(it != by.end() && !it->second.empty(), tag + ": translated");
        if ( it == by.end() )
            continue;
        const std::string &tr = it->second;
        std::string en;
        English(id, &en);
        Check(FormatSig::Exact(tr, true) == FormatSig::Exact(en, true),
              tag + ": conversions per part " + FormatSig::Exact(tr, true) + " vs English " + FormatSig::Exact(en, true));
        Check(Count(tr, '|') == Count(en, '|'), tag + ": '|' parts");
        Check(Count(tr, '\n') == Count(en, '\n'), tag + ": line breaks");
        Check(tr.find("  ") == std::string::npos || en.find("  ") != std::string::npos, tag + ": no stray double space");
        if ( tr.empty() )
            continue; // reported above
        Check(tr.front() != ' ' && tr.back() != ' ', tag + ": no leading or trailing space");
        std::vector<uint32_t> cps;
        const bool utf8 = Decode(tr, &cps);
        Check(utf8, tag + ": valid UTF-8");
        for ( uint32_t cp : cps )
            if ( !Drawable(lang, cp) )
            {
                char b[16];
                snprintf(b, sizeof(b), "U+%04X", cp);
                Check(false, tag + ": character " + b + " is not drawn by the language's fonts");
            }
        // the game wraps long lines at spaces only: Japanese, which has none between words, keeps a space at
        // least every 30 characters (the 1998 file does the same)
        if ( lang == Builtin::LANG_JAPANESE )
        {
            int run = 0, longest = 0;
            for ( uint32_t cp : cps )
            {
                run = (cp == ' ' || cp == '|') ? 0 : run + 1;
                if ( run > longest ) longest = run;
            }
            Check(longest <= 30, tag + ": a space at least every 30 characters (" + std::to_string(longest) + ")");
        }
    }
}

// The KEYS confirmation puts the player's own key names where the text says "W A S D" (KeysAsk::WithDriveKeys).
static void CheckDriveKeys(Builtin::Lang lang)
{
    size_t n = 0;
    const Builtin::Entry *t = Builtin::Table(lang, &n);
    for ( size_t i = 0; i < n; i++ )
        if ( t[i].id == LBL_ADVANCED + ADV_KEYS_ASK_WASD )
        {
            const std::string s = t[i].text;
            const size_t p = s.find("W A S D");
            Check(p != std::string::npos && s.find("W A S D", p + 1) == std::string::npos,
                  std::string(Builtin::Code(lang)) + ": KEYS confirmation names \"W A S D\" once");
        }
}

// One record of a language file (id 0 = "Yes", 1 = "No").
static std::string LngId(const std::string &path, const char *want)
{
    std::ifstream f(path);
    std::string line;
    while ( std::getline(f, line) )
    {
        size_t a = line.find_first_not_of(" \t");
        if ( a == std::string::npos || line.compare(a, 1, want) != 0 ) continue;
        size_t e = line.find('=', a);
        if ( e == std::string::npos || line.find_first_not_of(" \t", a + 1) != e ) continue;
        std::string v = line.substr(e + 1);
        while ( !v.empty() && (v.back() == '\r' || v.back() == ' ') ) v.pop_back();
        return v;
    }
    return std::string();
}

// The conversion check with widths and lengths (FormatSig::Matches) keeps or refuses every text of a shipped catalogue
// exactly as the letters-only check before it did: the port's block (2400 up) of the file, each against its English.
static void SameAsBefore(const std::string &path)
{
    std::ifstream f(path);
    std::string line;
    int seen = 0, differ = 0;
    while ( std::getline(f, line) )
    {
        const size_t e = line.find('=');
        if ( e == std::string::npos || line.find_first_not_of(" \t0123456789") != line.find('=') )
            continue;
        const long id = std::atol(line.c_str());
        if ( id < LBL_ADVANCED || id >= LBL_ADVANCED + ADV_MAX )
            continue;
        std::string t = line.substr(e + 1);
        while ( !t.empty() && (t.back() == '\r' || t.back() == ' ') ) t.pop_back();
        while ( !t.empty() && t.front() == ' ' ) t.erase(0, 1);
        const std::string &def = DefaultStrings::Advanced[id - LBL_ADVANCED];
        const bool seg = def.find('|') != std::string::npos;
        const bool before = (!seg && def.find('%') == std::string::npos && t.find('%') == std::string::npos) ||
                            FormatSig::Of(t, seg) == FormatSig::Of(def, seg);
        seen++;
        if ( before != FormatSig::Matches(t, def) )
        {
            differ++;
            Check(false, path + " id " + std::to_string(id) + ": kept / refused as before");
        }
    }
    Check(seen > 0, path + ": texts of the port's block read");
    printf("%s: %d texts of the port's block, %d judged differently\n", path.c_str(), seen, differ);
}

int main(int argc, char **argv)
{
    std::set<int32_t> required(std::begin(kRequired), std::end(kRequired));
    Check(required.size() == sizeof(kRequired) / sizeof(kRequired[0]), "required ids listed once");
    for ( int32_t id : kAlso )
        Check(required.insert(id).second, "kAlso id " + std::to_string(id) + " not already required");
    for ( int32_t id : required )
    {
        std::string en;
        Check(English(id, &en) && !en.empty(), "required id " + std::to_string(id) + " has an English text");
    }

    for ( int l = Builtin::LANG_GERMAN; l < Builtin::LANG_COUNT; l++ )
    {
        CheckLanguage((Builtin::Lang)l, required);
        CheckDriveKeys((Builtin::Lang)l);
    }
    Check(std::string(DefaultStrings::Advanced[ADV_KEYS_ASK_WASD]).find("W A S D") != std::string::npos, "en: KEYS confirmation names W A S D");

    // CONTROLLER BUTTONS captions: an action the 1998 key list has no line for has its own text id, whose
    // English is exactly the action's old built-in caption; the others keep the 1998 key list's caption
    for ( int i = 0; i < PadRemap::ActionCount(); i++ )
    {
        const PadRemap::Action &a = PadRemap::GetAction(i);
        const int own = PadRemap::ActionTextId(i);
        const bool keyList = a.kind == PadRemap::KIND_HOTKEY || a.kind == PadRemap::KIND_INPBUTTON ||
                             (a.kind == PadRemap::KIND_JOYBIT && a.param < 4);
        const std::string tag = std::string("pad action ") + a.key;
        Check(keyList == (own < 0), tag + ": own text id exactly when the 1998 key list has no caption");
        if ( own < 0 )
            continue;
        Check(own < ADV_MAX && DefaultStrings::Advanced[own] == a.name, tag + ": English text is the old caption byte for byte");
        Check(required.count(LBL_ADVANCED + own) == 1, tag + ": translated in every language");
    }
    Check(PadRemap::ActionTextId(-1) == -1 && PadRemap::ActionTextId(PadRemap::ActionCount()) == -1, "pad action: out of range");
    // the button names that are words: their own text id, whose English is the old name byte for byte; each id used
    int labelIds = 0;
    std::set<int> seenIds;
    for ( int st = PadRemap::STYLE_GENERIC; st <= PadRemap::STYLE_PS5; st++ )
        for ( int btn = 0; btn < PadRemap::BTN_COUNT; btn++ )
        {
            const std::string en = PadRemap::ButtonLabel(btn, (PadRemap::Style)st);
            const int id = PadRemap::ButtonLabelTextId(en);
            if ( id < 0 )
                continue;
            labelIds++;
            seenIds.insert(id);
            Check(id < ADV_MAX && DefaultStrings::Advanced[id] == en, "pad button " + en + ": English text is the old name byte for byte");
            Check(required.count(LBL_ADVANCED + id) == 1, "pad button " + en + ": translated in every language");
        }
    Check(seenIds.size() == 12 && labelIds > 12, "pad buttons: all 12 name ids are used");
    Check(PadRemap::ButtonLabelTextId("A / Cross") == -1 && PadRemap::ButtonLabelTextId("R2") == -1, "pad buttons: printed names stay");

    // the conversion signature: exact tokens, stray '%', parts
    Check(FormatSig::Of("%s of %s", false) == "ss", "sig: two %s");
    Check(FormatSig::Of("100%", false) == "?", "sig: a stray % at the end");
    Check(FormatSig::Of("%5.2f %% %ld", false) == "f%d", "sig: width, precision, %%, length");
    Check(FormatSig::Of("a %s|b", true) != FormatSig::Of("a|b %s", true), "sig: a conversion moved to another part");
    Check(!FormatSig::Matches("%d won", "%s won"), "sig: wrong type does not match");
    Check(FormatSig::Matches("Gewonnen: %d", "%d won"), "sig: same conversion elsewhere in the text matches");
    // width, precision and length count too: the same letter with its own width or length is another conversion
    Check(FormatSig::Exact("%5.2f %% %ld %s", false) == "[5.2f]%[ld]s", "exact sig: width, precision, length kept");
    Check(!FormatSig::Matches("%999999999s won", "%s won"), "sig: a width of its own does not match");
    Check(!FormatSig::Matches("%.3s won", "%s won"), "sig: a precision of its own does not match");
    Check(!FormatSig::Matches("%ls won", "%s won") && !FormatSig::Matches("%lld won", "%d won"), "sig: a length of its own does not match");
    Check(!FormatSig::Matches("%-s won", "%s won") && !FormatSig::Matches("%1$s won", "%s won"), "sig: flags, positions do not match");
    Check(FormatSig::Matches("%5d", "Count %5d"), "sig: the same width as the English text matches");
    // id 12 ("GAME CONTINUED AT TIME INDEX %s."): one plain %s and %% only, filled without printf
    std::string out = "untouched";
    Check(FormatSig::FillOne("GAME CONTINUED AT TIME INDEX %s.", "<01:02:03>", &out) && out == "GAME CONTINUED AT TIME INDEX <01:02:03>.",
          "fill: the English text");
    Check(FormatSig::FillOne("Spiel fortgesetzt.", "<01:02:03>", &out) && out == "Spiel fortgesetzt.", "fill: no conversion, as sprintf");
    Check(FormatSig::FillOne("100%% at %s", "T", &out) && out == "100% at T", "fill: %% is one percent sign");
    out = "untouched";
    Check(!FormatSig::FillOne("%s %s", "T", &out) && out == "untouched", "fill: a second %s is refused");
    Check(!FormatSig::FillOne("%d", "T", &out) && !FormatSig::FillOne("%5s", "T", &out) && !FormatSig::FillOne("50% off", "T", &out) &&
          !FormatSig::FillOne("%n", "T", &out) && !FormatSig::FillOne("end %", "T", &out) && out == "untouched",
          "fill: other conversions, widths, stray percent signs are refused");
    char buf[8];
    FormatSig::CopyCut(buf, sizeof(buf), "abc");
    Check(std::string(buf) == "abc", "cut: a short text whole");
    FormatSig::CopyCut(buf, sizeof(buf), "abcdefghijk");
    Check(std::string(buf) == "abcdefg", "cut: 7 bytes and the terminator");
    FormatSig::CopyCut(buf, sizeof(buf), "abcdef\xd0\x94");   // a two-byte letter across the end
    Check(std::string(buf) == "abcdef", "cut: never half a UTF-8 letter");
    char big[128];
    FormatSig::FillOne(std::string(300, 'x') + " %s", "<01:02:03>", &out);
    FormatSig::CopyCut(big, sizeof(big), out);
    Check(std::string(big).size() == 127, "cut: a long custom text stays inside the 128-byte message");

    // what a catalogue is: by name, explicit English, neutral names by their Yes / No pair, the rest unsupported
    auto is = [](const char *name, const char *yes, const char *no, Builtin::Identity id, Builtin::Lang lang) {
        const Builtin::Catalogue c = Builtin::Identify(name, yes, no);
        return c.id == id && c.lang == lang;
    };
    using B = Builtin::Identity;
    Check(is("German", "Yes", "No", Builtin::ID_TABLE, Builtin::LANG_GERMAN), "name German");
    Check(is("french", "", "", Builtin::ID_TABLE, Builtin::LANG_FRENCH), "name french");
    Check(is("FRAN\xc3\x87" "AIS", "", "", Builtin::ID_TABLE, Builtin::LANG_FRENCH), "name FRANCAIS with C cedilla, upper case");
    Check(is("RUSSIAN.lng", "", "", Builtin::ID_TABLE, Builtin::LANG_RUSSIAN), "name RUSSIAN.lng");
    Check(is("Japanese", "", "", Builtin::ID_TABLE, Builtin::LANG_JAPANESE), "name Japanese");
    Check(is("English", "Ja", "Nein", B::ID_ENGLISH, Builtin::LANG_NONE), "English.lng with a borrowed Ja: English");
    Check(is("LANGUAGE", "Yes", "No", B::ID_ENGLISH, Builtin::LANG_NONE), "LANGUAGE Yes / No: English");
    Check(is("LANGUAGE", " Ja", "Nein", B::ID_TABLE, Builtin::LANG_GERMAN), "LANGUAGE Ja / Nein: German");
    Check(is("language", "Oui", "Non", B::ID_TABLE, Builtin::LANG_FRENCH), "LANGUAGE Oui / Non: French");
    Check(is("LANGUAGE", "\xd0\x94\xd0\xb0", "\xd0\x9d\xd0\xb5\xd1\x82", B::ID_TABLE, Builtin::LANG_RUSSIAN), "LANGUAGE Da / Net: Russian");
    Check(is("LANGUAGE", "\xe3\x81\xaf\xe3\x81\x84", "\xe3\x81\x84\xe3\x81\x84\xe3\x81\x88", B::ID_TABLE, Builtin::LANG_JAPANESE), "LANGUAGE hai / iie: Japanese");
    Check(is("LANGUAGE", "Ja", "Nee", B::ID_UNSUPPORTED, Builtin::LANG_NONE), "LANGUAGE Ja / Nee (Dutch): unsupported");
    Check(is("LANGUAGE", "Ja", "Nej", B::ID_UNSUPPORTED, Builtin::LANG_NONE), "LANGUAGE Ja / Nej (Swedish): unsupported");
    Check(is("Dutch", "Ja", "Nein", B::ID_UNSUPPORTED, Builtin::LANG_NONE), "Dutch.lng, even with Ja / Nein: unsupported");
    Check(is("Swedish", "Ja", "Nej", B::ID_UNSUPPORTED, Builtin::LANG_NONE), "Swedish.lng: unsupported");
    Check(is("Polish", "Tak", "Nie", B::ID_UNSUPPORTED, Builtin::LANG_NONE), "Polish.lng: unsupported");
    size_t n = 1;
    Check(Builtin::Table(Builtin::LANG_NONE, &n) == nullptr && n == 0, "no table for English");

    if ( argc > 1 )
    {
        const std::string dir = argv[1];
        const struct { const char *file; Builtin::Lang lang; } files[] = {
            {"german.lng", Builtin::LANG_GERMAN}, {"french.lng", Builtin::LANG_FRENCH},
            {"russian.lng", Builtin::LANG_RUSSIAN}, {"japanese.lng", Builtin::LANG_JAPANESE},
            {"language.lng", Builtin::LANG_NONE}};
        for ( const auto &f : files )
        {
            const std::string yes = LngId(dir + "/" + f.file, "0"), no = LngId(dir + "/" + f.file, "1");
            Check(!yes.empty() && !no.empty(), std::string(f.file) + ": ids 0 and 1 read");
            // as a neutral LANGUAGE.lng (a retail copy): recognised from its own Yes / No pair
            const Builtin::Catalogue c = Builtin::Identify("LANGUAGE", yes, no);
            Check(c.lang == f.lang && (f.lang == Builtin::LANG_NONE ? c.id == Builtin::ID_ENGLISH : c.id == Builtin::ID_TABLE),
                  std::string(f.file) + ": recognised from its own Yes / No");
            SameAsBefore(dir + "/" + f.file);
        }
    }

    size_t counts[Builtin::LANG_COUNT] = {};
    for ( int l = Builtin::LANG_GERMAN; l < Builtin::LANG_COUNT; l++ )
        Builtin::Table((Builtin::Lang)l, &counts[l]);
    printf("locale_builtin_test: %d checks, %d failed (required %zu; de %zu, fr %zu, ru %zu, ja %zu)\n", g_checks,
           g_failed, required.size(), counts[1], counts[2], counts[3], counts[4]);
    return g_failed ? 1 : 0;
}
