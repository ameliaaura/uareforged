#ifndef OPTIONS_LAYOUT_H_INCLUDED
#define OPTIONS_LAYOUT_H_INCLUDED

// The Options pages (desktop, flat): where every control sits. Header only, no game or SDL headers, so
// tests/options_layout_test.cpp can check that nothing overlaps, nothing sits below the OK / Cancel / Help row and
// every control is placed exactly once.
//
// Every page is the same button set (yw.cpp CreateVideoControls builds every control once, with the ids and click
// codes it always had); a page shows its own controls and hides the others, so every control keeps its setting,
// its OK / Cancel handling and its restart prompt exactly as before. The VR page keeps its own layout (none of this
// runs there). What each row is and does (caption, hint, value, when it applies, keyboard and controller focus) is
// in src/options_pages.h.
//
// Options (top to bottom): the title and one help line; LOOK | QUALITY; Display Resolution with TV MODE and
// Windowed Mode under it; the full-width ADVANCED button; SOUND | GAME (the two pages below); rows 7-15 free;
// usage stats | REPORT A BUG; OK / Cancel / Help.
// Sound: its title; Sound volume, Music volume, Music | Swap left and right; rows 5-15 free; Back.
// Game: its title with Reset tips at its right; explosions; enemy indicators | wall signatures; frame rate |
// beginner tips; Enemy commanders with its help line; rows 7-15 free; Back.
// OK on the Options page applies what was changed on any page (Back only goes back, as on the Display page).
// Display and compatibility (opened from the ADVANCED page): the graphics device, the
// 1998 renderer's switches, fullscreen movies, Aspect | Interface size, High-DPI | Screen sync, Frame rate
// limit, In background, Monitor (two displays or more), Edit tuning file (src/aituning.h); Back.
//
// Adding a row to the Sound, Game or Options page: one line in src/options_pages.h kRows (the recipe is there); it
// takes a free row below (kFreeRows) and ids from that page's spare block, and places its own controls.

#include <cstddef>

namespace OptionsLayout
{
// PAGE_NONE keeps its number (2): optionsPage is an int, test hooks print it
// PAGE_ADVANCED is the ADVANCED page: a button set of its own (gfxadv_button), opened from ADVANCED; kItems never uses it
enum Page { PAGE_MAIN = 0, PAGE_DISPLAY = 1, PAGE_NONE = 2, PAGE_SOUND = 3, PAGE_GAME = 4, PAGE_ADVANCED = 5 };
static const int PAGE_COUNT = 6;

// how a control is sized on its row
enum Kind
{
    K_FULL,      // the whole width
    K_HALF,      // one of two columns (col 0 / 1)
    K_LOOK,      // LOOK: the left 45 %
    K_QUALITY,   // QUALITY: the right 55 %
    K_LABEL,     // the label left of a list button (40 %)
    K_LIST,      // a list button (the place its drop-down list opens under; listX / listW)
    K_VALUE,     // a value button in the list buttons' column (a click steps the value; no list)
    K_BOX,       // a checkbox in column col (col 2 = under the list button)
    K_BOXCAP,    // the caption right of that checkbox
    K_SLIDLAB,   // a slider's label (30 %)
    K_SLIDER,    // the slider (55 %)
    K_SLIDVAL,   // the slider's value (15 %)
    K_TITLE,     // a page title: the left 60 % (the right 40 % is the other page's button)
    K_TITLEBTN,  // that button
    K_TEXT,      // a line of text, the whole width
    K_HIDDEN     // never shown on the flat page
};

// rows: 0.. = row * rowStep; ROW_BOTTOM = the row above OK / Cancel / Help; ROW_OK = their row
static const int ROW_BOTTOM = -1;
static const int ROW_OK = -2;

struct Item
{
    int id;    // button id in the Options button set
    int page;
    int row;
    int kind;
    int col;
};

// Button ids (yw.cpp). Captions that used to share the ids 0 / 2 have their own now so a
// page can show / hide them.
enum Id
{
    ID_TITLE = 1168, ID_TXT2 = 1169, ID_TXT3 = 1170, ID_TXT4 = 1171,
    ID_RES = 1156, ID_DEVICE = 1172,
    ID_FARVIEW = 1157, ID_SKY = 1160, ID_SWMOUSE = 1165, ID_WINDOWED = 1166, ID_16BIT = 1150,
    ID_MUSIC = 1164, ID_ENEMYIND = 1163, ID_STEREO = 1151,
    ID_FX = 1159, ID_FXVAL = 1158, ID_VOL = 1152, ID_VOLVAL = 1153, ID_MVOL = 1154, ID_MVOLVAL = 1155,
    ID_OK = 1161, ID_HELP = 1167, ID_CANCEL = 1162,
    ID_MOVIEHD = 1173, ID_MOVIEFILL = 1174, ID_WALLSIG = 1175,
    ID_LOOK = 1176, ID_ADVANCED = 1177, ID_GFX3 = 1178, ID_GFX4 = 1179, ID_GFX5 = 1180,
    ID_STATS = 1240, ID_BUG = 1241, ID_ASPECT = 1242, ID_UISIZE = 1243, ID_HIGHDPI = 1244, ID_QUALITY = 1245,
    ID_TOGFX = 1246,        // Display page: "Advanced graphics" (to the ADVANCED page)
    ID_BACK = 1247,         // Display page: Back (to Options)
    ID_DISPTITLE = 1248,    // Display page: its title
    ID_SOUNDHEAD = 1249,    // Options: "Sound"
    ID_GAMEHEAD = 1259,     // Options: "Game"
    // captions (were 0 / 2)
    ID_CAP_RES = 1260, ID_CAP_DEVICE = 1261, ID_CAP_FARVIEW = 1262, ID_CAP_SKY = 1263, ID_CAP_SWMOUSE = 1264,
    ID_CAP_WINDOWED = 1265, ID_CAP_16BIT = 1266, ID_CAP_MUSIC = 1267, ID_CAP_ENEMYIND = 1268,
    ID_CAP_STEREO = 1269, ID_CAP_FX = 1270, ID_CAP_VOL = 1271, ID_CAP_MVOL = 1272, ID_CAP_MOVIEHD = 1273,
    ID_CAP_MOVIEFILL = 1274, ID_CAP_WALLSIG = 1275,
    ID_SHOWFPS = 1276, ID_CAP_SHOWFPS = 1277,    // Show frame rate (box: down 1280 / up 1281)
    ID_TVMODE = 1290,                            // TV MODE: ON / OFF (click code 1290; desktop, not in VR)
    // Enemy commanders (src/aituning.h): its value button (click code = id), label and help line;
    // Display page: Edit tuning file (code = id) and the line above it
    ID_CMDR = 1294, ID_CAP_CMDR = 1291, ID_CMDR_HELP = 1292,
    ID_TUNING_EDIT = 1456, ID_TUNING_LINE = 1293,
    ID_TIPS = 1278, ID_CAP_TIPS = 1279,          // Beginner tips (box: down 1283 / up 1284)
    ID_TIPSRESET = 1282,                         // Reset tips (right of the Game heading; code = id)
    ID_SYNC = 1295,                              // SCREEN SYNC: ON / OFF (code = id; desktop flat builds, src/screen_sync.h)
    ID_FPSLIMIT = 1296,                          // FRAME RATE LIMIT (code = id; desktop flat builds, src/frame_limit.h)
    ID_BACKGROUND = 1297,                        // IN BACKGROUND (code = id; desktop flat builds, src/background_mode.h)
    ID_MONITOR = 1298,                           // MONITOR (code = id; desktop flat builds, two displays or more, src/monitor_choice.h)
    // the Sound and Game pages (click code = id): their buttons on the Options page, their Back buttons
    ID_TOSOUND = 1310, ID_TOGAME = 1311, ID_SOUNDBACK = 1312, ID_GAMEBACK = 1313
};
static const int CODE_SHOWFPS_ON = 1280;
static const int CODE_SHOWFPS_OFF = 1281;
static const int CODE_TIPS_ON = 1283;
static const int CODE_TIPS_OFF = 1284;
static const int CODE_TIPSRESET = ID_TIPSRESET;
static const int CODE_SYNC = ID_SYNC;
static const int CODE_FPSLIMIT = ID_FPSLIMIT;
static const int CODE_BACKGROUND = ID_BACKGROUND;
static const int CODE_MONITOR = ID_MONITOR;
static const int CODE_TOSOUND = ID_TOSOUND;
static const int CODE_TOGAME = ID_TOGAME;
static const int CODE_SOUNDBACK = ID_SOUNDBACK;
static const int CODE_GAMEBACK = ID_GAMEBACK;

// Room for the next rows: on each page the rows nobody uses (top to bottom) and a block of button ids (and click
// codes, code = id) nobody uses, for a new row's controls. 1314-1319 stay free for more page buttons.
struct FreeRows
{
    int page;
    int first, last;          // rows first..last are empty on the page
    int firstId, lastId;      // spare button ids / click codes
};
static const FreeRows kFreeRows[] = {
    {PAGE_MAIN,  7, 15, 1340, 1349},
    {PAGE_SOUND, 5, 15, 1320, 1329},
    {PAGE_GAME, 11, 16, 1352, 1359},  // row 7 (ids 1330-1331): Help stuck aircraft; rows 8-9 and ids 1332-1337: the
                                      // co-op rows; row 10: Show pings (1338-1339), Turn the Host Station (1350-1351)
                                      // (options_pages.h). Row 16 still ends above the stats row at 640x480
};
static const size_t kFreeRowsCount = sizeof(kFreeRows) / sizeof(kFreeRows[0]);

// codes of the page buttons (click = up code; same as the ids)
static const int CODE_TOGFX = ID_TOGFX;
static const int CODE_BACK = ID_BACK;
// ADVANCED page: its button to the Display page (button and code)
static const int ID_ADV_TODISPLAY = 1455;

static const Item kItems[] = {
    // Options
    {ID_TITLE,        PAGE_MAIN, 0,  K_TEXT, 0},
    {ID_TXT3,         PAGE_MAIN, 1,  K_TEXT, 0},   // "Changes apply when you click OK."
    {ID_TXT2,         PAGE_NONE, 0,  K_HIDDEN, 0}, // the other two help lines: one is enough
    {ID_TXT4,         PAGE_NONE, 0,  K_HIDDEN, 0},
    {ID_LOOK,         PAGE_MAIN, 2,  K_LOOK, 0},
    {ID_QUALITY,      PAGE_MAIN, 2,  K_QUALITY, 0},
    {ID_CAP_RES,      PAGE_MAIN, 3,  K_LABEL, 0},
    {ID_RES,          PAGE_MAIN, 3,  K_LIST, 0},
    {ID_TVMODE,       PAGE_MAIN, 4,  K_LABEL, 0},  // a button in the label column, under "Display Resolution:"
    {ID_WINDOWED,     PAGE_MAIN, 4,  K_BOX, 2},
    {ID_CAP_WINDOWED, PAGE_MAIN, 4,  K_BOXCAP, 2},
    {ID_ADVANCED,     PAGE_MAIN, 5,  K_FULL, 0},
    {ID_TOSOUND,      PAGE_MAIN, 6,  K_HALF, 0},   // SOUND: opens the Sound page
    {ID_TOGAME,       PAGE_MAIN, 6,  K_HALF, 1},   // GAME: opens the Game page
    // rows 7-15: free (kFreeRows)
    {ID_STATS,        PAGE_MAIN, ROW_BOTTOM, K_HALF, 0},
    {ID_BUG,          PAGE_MAIN, ROW_BOTTOM, K_HALF, 1},
    {ID_OK,           PAGE_MAIN, ROW_OK, K_FULL, 0},   // the OK / Cancel / Help row keeps its own places
    {ID_CANCEL,       PAGE_MAIN, ROW_OK, K_FULL, 0},
    {ID_HELP,         PAGE_MAIN, ROW_OK, K_FULL, 0},
    // Sound (rows 5-15 free)
    {ID_SOUNDHEAD,    PAGE_SOUND, 0, K_TEXT, 0},
    {ID_CAP_VOL,      PAGE_SOUND, 2, K_SLIDLAB, 0},
    {ID_VOL,          PAGE_SOUND, 2, K_SLIDER, 0},
    {ID_VOLVAL,       PAGE_SOUND, 2, K_SLIDVAL, 0},
    {ID_CAP_MVOL,     PAGE_SOUND, 3, K_SLIDLAB, 0},
    {ID_MVOL,         PAGE_SOUND, 3, K_SLIDER, 0},
    {ID_MVOLVAL,      PAGE_SOUND, 3, K_SLIDVAL, 0},
    {ID_MUSIC,        PAGE_SOUND, 4, K_BOX, 0},
    {ID_CAP_MUSIC,    PAGE_SOUND, 4, K_BOXCAP, 0},
    {ID_STEREO,       PAGE_SOUND, 4, K_BOX, 1},
    {ID_CAP_STEREO,   PAGE_SOUND, 4, K_BOXCAP, 1},
    {ID_SOUNDBACK,    PAGE_SOUND, ROW_OK, K_HALF, 1},
    // Game (row 7: Help stuck aircraft, a row built in options_pages.h; rows 8-15 free)
    {ID_GAMEHEAD,     PAGE_GAME, 0, K_TITLE, 0},    // "Game", with Reset tips at its right
    {ID_TIPSRESET,    PAGE_GAME, 0, K_TITLEBTN, 0},
    {ID_CAP_FX,       PAGE_GAME, 2, K_SLIDLAB, 0},
    {ID_FX,           PAGE_GAME, 2, K_SLIDER, 0},
    {ID_FXVAL,        PAGE_GAME, 2, K_SLIDVAL, 0},
    {ID_ENEMYIND,     PAGE_GAME, 3, K_BOX, 0},
    {ID_CAP_ENEMYIND, PAGE_GAME, 3, K_BOXCAP, 0},
    {ID_WALLSIG,      PAGE_GAME, 3, K_BOX, 1},
    {ID_CAP_WALLSIG,  PAGE_GAME, 3, K_BOXCAP, 1},
    {ID_SHOWFPS,      PAGE_GAME, 4, K_BOX, 0},
    {ID_CAP_SHOWFPS,  PAGE_GAME, 4, K_BOXCAP, 0},
    {ID_TIPS,         PAGE_GAME, 4, K_BOX, 1},      // Beginner tips (per profile: SAVE/<profile>/tips.txt)
    {ID_CAP_TIPS,     PAGE_GAME, 4, K_BOXCAP, 1},
    {ID_CAP_CMDR,     PAGE_GAME, 5, K_LABEL, 0},    // "Enemy commanders:" | 1998 / Smarter / Custom (tuning file)
    {ID_CMDR,         PAGE_GAME, 5, K_VALUE, 0},
    {ID_CMDR_HELP,    PAGE_GAME, 6, K_TEXT, 0},     // what it changes; single player only
    {ID_GAMEBACK,     PAGE_GAME, ROW_OK, K_HALF, 1},
    // Display and compatibility
    {ID_DISPTITLE,    PAGE_DISPLAY, 0, K_TITLE, 0},
    {ID_TOGFX,        PAGE_DISPLAY, 0, K_TITLEBTN, 0},
    {ID_CAP_DEVICE,   PAGE_DISPLAY, 2, K_LABEL, 0},
    {ID_DEVICE,       PAGE_DISPLAY, 2, K_LIST, 0},
    {ID_16BIT,        PAGE_DISPLAY, 3, K_BOX, 0},
    {ID_CAP_16BIT,    PAGE_DISPLAY, 3, K_BOXCAP, 0},
    {ID_SWMOUSE,      PAGE_DISPLAY, 3, K_BOX, 1},
    {ID_CAP_SWMOUSE,  PAGE_DISPLAY, 3, K_BOXCAP, 1},
    {ID_FARVIEW,      PAGE_DISPLAY, 4, K_BOX, 0},
    {ID_CAP_FARVIEW,  PAGE_DISPLAY, 4, K_BOXCAP, 0},
    {ID_SKY,          PAGE_DISPLAY, 4, K_BOX, 1},
    {ID_CAP_SKY,      PAGE_DISPLAY, 4, K_BOXCAP, 1},
    {ID_MOVIEFILL,    PAGE_DISPLAY, 5, K_BOX, 0},
    {ID_CAP_MOVIEFILL,PAGE_DISPLAY, 5, K_BOXCAP, 0},
    {ID_ASPECT,       PAGE_DISPLAY, 7, K_HALF, 0},
    {ID_UISIZE,       PAGE_DISPLAY, 7, K_HALF, 1},
    {ID_HIGHDPI,      PAGE_DISPLAY, 8, K_HALF, 0},   // only where the button exists (UA_HIGHDPI_ROW)
    {ID_SYNC,         PAGE_DISPLAY, 8, K_HALF, 1},   // beside it, every desktop flat build (UA_SYNC_ROW)
    // rows 9-11: the frame rate and window rows, the whole width (room for every language and a monitor's name)
    {ID_FPSLIMIT,     PAGE_DISPLAY, 9, K_FULL, 0},   // FRAME RATE LIMIT (UA_FPSLIMIT_ROW)
    {ID_BACKGROUND,   PAGE_DISPLAY, 10, K_FULL, 0},  // IN BACKGROUND (UA_BACKGROUND_ROW)
    {ID_MONITOR,      PAGE_DISPLAY, 11, K_FULL, 0},  // MONITOR (UA_MONITOR_ROW; hidden with one display)
    {ID_TUNING_LINE,  PAGE_DISPLAY, 13, K_TEXT, 0},  // "Enemy commander values, for tinkerers (ai-tuning.txt):"
    {ID_TUNING_EDIT,  PAGE_DISPLAY, 14, K_HALF, 0},  // Edit tuning file (rows 13-14: clear of the box it opens)
    {ID_BACK,         PAGE_DISPLAY, ROW_OK, K_HALF, 1},
    // the old Graphics-row buttons and the VR-only videos box: never on the flat page
    {ID_GFX3,         PAGE_NONE, 0, K_HIDDEN, 0},
    {ID_GFX4,         PAGE_NONE, 0, K_HIDDEN, 0},
    {ID_GFX5,         PAGE_NONE, 0, K_HIDDEN, 0},
    {ID_MOVIEHD,      PAGE_NONE, 0, K_HIDDEN, 0},
    {ID_CAP_MOVIEHD,  PAGE_NONE, 0, K_HIDDEN, 0},
};
static const size_t kItemCount = sizeof(kItems) / sizeof(kItems[0]);

inline const Item *Find(int id)
{
    for (size_t i = 0; i < kItemCount; i++)
        if ( kItems[i].id == id )
            return &kItems[i];
    return nullptr;
}

// The page sizes (logical pixels, as yw.cpp has them)
struct Metrics
{
    int width = 448;        // the page width (the OK / Cancel / Help row's)
    int rowStep = 19;       // _fontH + vertMenuSpace
    int rowH = 16;          // _fontH
    int bottomY = 320;      // bottomButtonsY
    int okY = 339;          // the OK row
    int gap = 3;            // buttonsSpace
    int box = 16;           // checkBoxWidth
    int listX = 0;          // the list buttons' x and width (their drop-down lists are built for them)
    int listW = 0;
};

struct Rect
{
    int x = 0, y = 0, w = 0;
};

inline int RowY(int row, const Metrics &m)
{
    if ( row == ROW_BOTTOM )
        return m.bottomY;
    if ( row == ROW_OK )
        return m.okY;
    return row * m.rowStep;
}

// where an item goes (x, y, width; the height is the row's)
inline Rect Place(const Item &it, const Metrics &m)
{
    Rect r;
    r.y = RowY(it.row, m);
    const int half = (m.width - m.gap) / 2;
    const int colX = it.col == 1 ? half + m.gap : 0;
    switch ( it.kind )
    {
    case K_FULL:
    case K_TEXT:
        r.x = 0;
        r.w = m.width;
        break;
    case K_HALF:
        r.x = colX;
        r.w = it.col == 1 ? m.width - (half + m.gap) : half;
        break;
    case K_LOOK:
        r.x = 0;
        r.w = m.width * 45 / 100 - m.gap;
        break;
    case K_QUALITY:
        r.x = m.width * 45 / 100;
        r.w = m.width - m.width * 45 / 100;
        break;
    case K_LABEL:
        r.x = 0;
        r.w = m.listX - m.gap;
        break;
    case K_LIST:
    case K_VALUE:
        r.x = m.listX;
        r.w = m.listW;
        break;
    case K_BOX:
        r.x = it.col == 2 ? m.listX : colX;
        r.w = m.box;
        break;
    case K_BOXCAP:
        r.x = (it.col == 2 ? m.listX : colX) + m.box + m.gap;
        r.w = (it.col == 2 ? m.width - m.listX : (it.col == 1 ? m.width - colX : half)) - m.box - 2 * m.gap;
        break;
    case K_SLIDLAB:
        r.x = 0;
        r.w = m.width * 30 / 100 - m.gap;
        break;
    case K_SLIDER:
        r.x = m.width * 30 / 100;
        r.w = m.width * 55 / 100;
        break;
    case K_SLIDVAL:
        r.x = m.width * 85 / 100 + m.gap;
        r.w = m.width - (m.width * 85 / 100 + m.gap);
        break;
    case K_TITLE:
        r.x = 0;
        r.w = m.width * 60 / 100 - m.gap;
        break;
    case K_TITLEBTN:
        r.x = m.width * 60 / 100;
        r.w = m.width - m.width * 60 / 100;
        break;
    default:
        r.x = 0;
        r.w = 0;
        break;
    }
    return r;
}

// the OK / Cancel / Help row is laid out by yw.cpp (its three buttons): Place() leaves them alone
inline bool KeepsOwnPlace(const Item &it)
{
    return it.row == ROW_OK && it.kind == K_FULL;
}

inline bool OnPage(int id, int page)
{
    const Item *it = Find(id);
    return it && it->page == page;
}

}

#endif
