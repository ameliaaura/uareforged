#include "cinema_page.h"

#include <SDL2/SDL.h>
#include <string>
#include <vector>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "font.h"
#include "lstvw.h"
#include "log.h"
#include "winp.h"
#include "utils.h"
#include "look_logic.h"
#include "look_switch.h"
#include "pad_remap.h"
#include "system/sound.h"
#include "system/movie.h"
#include "system/inivals.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif

namespace CinemaPage
{

static GuiList s_list;
static bool s_inited = false;
static bool s_open = false;
static std::vector<LookLogic::Entry> s_entries;
static std::vector<std::string> s_labels;
static std::string s_msg;
static int s_playRow = -1;             // a row to play at the next Handle (dev aid / after the click sound)

static int TitleBoxH(NC_STACK_ypaworld *yw);

// The page is one closed panel over the title menu: it covers the whole button column of the
// title picture (the 1998 painting and the Reforged one, whatever the slot layout), with a margin,
// from kCoverTop to kCoverBottom of the screen height; the list is 60 % of the width.
static const float kCoverTop = 0.18f;
static const float kCoverBottom = 0.905f;
static int s_hintPad = 0;              // blank rows under the hint so the panel reaches kCoverBottom
static CmdStream s_box;                // reused each frame
static int RowCount() { return (int)s_entries.size() + 1; } // + Back
static int RowBack() { return (int)s_entries.size(); }

bool IsOpen()
{
    return s_open;
}

static std::string Fill(const std::string &f, const std::string &a)
{
    std::string s = f;
    const size_t p = s.find("%s");
    if ( p != std::string::npos )
        s.replace(p, 2, a);
    return s;
}

static std::string FactionName(int owner)
{
    switch ( owner )
    {
    case 2: return Locale::Text::Advanced(Locale::ADV_SULG);
    case 3: return Locale::Text::Advanced(Locale::ADV_MYKO);
    case 4: return Locale::Text::Advanced(Locale::ADV_TAER);
    case 5: return Locale::Text::Advanced(Locale::ADV_BLKSCT);
    case 6: return Locale::Text::Advanced(Locale::ADV_GHOR);
    default: return "?";
    }
}

static std::string EntryLabel(NC_STACK_ypaworld *yw, const LookLogic::Entry &e)
{
    switch ( e.kind )
    {
    case LookLogic::KIND_INTRO: return Locale::Text::Advanced(Locale::ADV_CIN_INTRO);
    case LookLogic::KIND_INTRO2: return Locale::Text::Advanced(Locale::ADV_CIN_INTRO2);
    case LookLogic::KIND_BRIEFING: return Fill(Locale::Text::Advanced(Locale::ADV_CIN_BRIEFING), yw->GetLevelName(e.level));
    case LookLogic::KIND_CONTACT: return Fill(Locale::Text::Advanced(Locale::ADV_CIN_CONTACT), FactionName(e.owner));
    case LookLogic::KIND_WIN: return Locale::Text::Advanced(Locale::ADV_CIN_WIN);
    case LookLogic::KIND_LOSE: return Locale::Text::Advanced(Locale::ADV_CIN_LOSE);
    default: return e.key;
    }
}

// what the game ships: world.ini's movies (already parsed into _movies) and each campaign level's keywords
static LookLogic::Sources GatherSources(NC_STACK_ypaworld *yw)
{
    LookLogic::Sources src;
    src.intro = yw->_movies[World::MOVIE_INTRO];
    src.intro2 = yw->_movies[World::MOVIE_USER];
    src.winExtro = yw->_movies[World::MOVIE_WIN];
    src.loseExtro = yw->_movies[World::MOVIE_LOSE];
    src.contact[2] = yw->_movies[World::MOVIE_SULG];
    src.contact[3] = yw->_movies[World::MOVIE_MYK];
    src.contact[4] = yw->_movies[World::MOVIE_TAER];
    src.contact[5] = yw->_movies[World::MOVIE_BLACK];
    src.contact[6] = yw->_movies[World::MOVIE_KYT];
    const auto &regions = yw->_globalMapRegions.MapRegions;
    for (size_t id = 0; id < regions.size(); id++)
    {
        const TMapRegionInfo &r = regions[id];
        if ( r.MapDirectory.empty() || r.Status == TMapRegionInfo::STATUS_NONE || r.Status == TMapRegionInfo::STATUS_NETWORK )
            continue;
        FSMgr::FileHandle f = uaOpenFile(r.MapDirectory, "r");
        if ( !f.OK() )
            continue;
        std::string text, line;
        while ( f.ReadLine(&line) && text.size() < (1u << 20) )
            text += line + "\n";
        LookLogic::Sources::Level l;
        l.id = (int)id;
        l.m = LookLogic::ParseLevelMovies(text);
        l.completed = r.Status == TMapRegionInfo::STATUS_COMPLETED;
        if ( !l.m.movie.empty() || !l.m.win.empty() || !l.m.lose.empty() )
            src.levels.push_back(l);
    }
    return src;
}

void Open(NC_STACK_ypaworld *yw)
{
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return; // videos are skipped on the Quest
#endif
    if ( s_open )
        return;

    s_entries = LookLogic::BuildCinema(GatherSources(yw), LookSwitch::Prefs());
    s_labels.clear();
    for (const LookLogic::Entry &e : s_entries)
        s_labels.push_back(EntryLabel(yw, e));

    if ( s_inited )
        s_list.Free();

    GuiList::tInit args;
    // No window title bar: the shell has no title-bar font (its MENUGRAY font is a placeholder
    // the 1998 shell never draws), so the page's name goes in a box of its own above the list.
    args.resizeable = false;
    args.numEntries = RowCount();
    // rows that fit between the title box and a two-row hint box inside the covered band
    const int band = (int)(yw->_screenSize.y * (kCoverBottom - kCoverTop));
    const int frame = 6 * yw->_fontBorderH + 3 * yw->_fontH; // borders of the three boxes + the title row + two hint rows
    int shown = (band - frame) / yw->_fontH;
    shown = std::max(4, std::min(shown, std::min(14, RowCount())));
    args.shownEntries = shown;
    args.maxShownEntries = shown;
    args.minShownEntries = shown;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = yw->_screenSize.x * 0.6;
    args.minEntryWidth = args.entryWidth;
    args.maxEntryWidth = args.entryWidth;
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;
    args.withHelp = false;
    if ( !s_list.Init(yw, args) )
    {
        ypa_log_out("cinema: unable to create the page\n");
        return;
    }
    s_inited = true;
    const int top = (int)(yw->_screenSize.y * kCoverTop);
    s_list.SetRect(yw, -1, top + TitleBoxH(yw));
    // pad the hint box with blank rows until the panel reaches the bottom of the covered band
    const int bottom = (int)(yw->_screenSize.y * kCoverBottom + 0.5f);
    const int hintTop = s_list.y + s_list.h;
    s_hintPad = 0;
    while ( s_hintPad < 32 && hintTop + s_list.upperVborder + (2 + s_hintPad) * yw->_fontH + s_list.lowerVborder < bottom )
        s_hintPad++;
    yw->GuiWinOpen(&s_list);
    s_open = true;
    s_msg.clear();
    s_playRow = -1;
    NC_STACK_winp::SetPadPage(true); // the controller drives the list, not the mouse pointer
    int unlocked = 0;
    for (const LookLogic::Entry &e : s_entries)
        unlocked += e.unlocked ? 1 : 0;
    printf("cinema: page opened, %d videos (%d to watch):", (int)s_entries.size(), unlocked);
    for (size_t i = 0; i < s_entries.size(); i++)
        printf(" %s%s", s_entries[i].key.c_str(), s_entries[i].unlocked ? "" : "(locked)");
    printf("\n");
}

void Close(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;
    yw->GuiWinClose(&s_list);
    s_open = false;
    NC_STACK_winp::SetPadPage(false);
    printf("cinema: page closed\n");
}

static void Select(int row)
{
    const int n = RowCount();
    if ( row < 0 )
        row = n - 1;
    if ( row >= n )
        row = 0;
    s_list.selectedEntry = row;
    if ( row < s_list.firstShownEntries )
        s_list.firstShownEntries = row;
    if ( row >= s_list.firstShownEntries + s_list.shownEntries )
        s_list.firstShownEntries = row - s_list.shownEntries + 1;
}

static void Play(NC_STACK_ypaworld *yw, int row)
{
    const LookLogic::Entry &e = s_entries[row];
    if ( !System::IniConf::GfxMoviePlayer.Get<bool>() )
    {
        s_msg = Locale::Text::Advanced(Locale::ADV_CIN_OFF);
        printf("cinema: videos are turned off (movie player setting)\n");
        return;
    }
    if ( !uaFileExist(e.file) )
    {
        s_msg = Locale::Text::Advanced(Locale::ADV_CIN_NOVIDEO);
        printf("cinema: %s not found\n", e.file.c_str());
        return;
    }
    printf("cinema: playing %s (%s)\n", e.key.c_str(), e.file.c_str());
    yw->sub_4491A0(e.file); // the game's own player: HD video from the Reforge pack when installed
    const int frames = System::Movie.LastFramesShown();
    s_msg = frames > 0 ? s_labels[row] : Locale::Text::Advanced(Locale::ADV_CIN_FAILED);
    if ( yw->_GameShell )
        yw->_GameShell->lastInputEvent = yw->_GameShell->GlobalTime; // back from a long video: no idle demo
    printf("cinema: %s ended (%d frames shown)\n", e.key.c_str(), frames);
}

static void Choose(NC_STACK_ypaworld *yw, int row)
{
    if ( yw->_GameShell )
        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    if ( row == RowBack() )
    {
        Close(yw);
        return;
    }
    if ( row < 0 || row >= (int)s_entries.size() )
        return;
    if ( !s_entries[row].unlocked )
    {
        s_msg = s_labels[row] + ": " + Locale::Text::Advanced(Locale::ADV_CIN_LOCKED);
        return;
    }
    Play(yw, row);
}

static void ClearInput(TInputState *inpt)
{
    inpt->KbdLastHit = Input::KC_NONE;
    inpt->KbdLastDown = Input::KC_NONE;
    inpt->HotKeyID = -1;
    inpt->chr = 0;
    inpt->Buttons = Common::BitMan<32>();
    inpt->Sliders.fill(0.0);
    const Common::Point pos = inpt->ClickInf.move.ScreenPos;
    inpt->ClickInf = TClickBoxInf();
    inpt->ClickInf.move.ScreenPos = pos;
}

void Handle(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( !s_open )
        return;
    // browsing the catalogue is activity: the title's idle demo (CVDemoWait) must not start meanwhile
    if ( yw->_GameShell )
        yw->_GameShell->lastInputEvent = yw->_GameShell->GlobalTime;

    if ( s_playRow >= 0 )
    {
        const int r = s_playRow;
        s_playRow = -1;
        Select(r);
        Choose(yw, r);
        ClearInput(inpt);
        return;
    }

    const uint32_t presses = NC_STACK_winp::TakePadPresses();
    const int key = inpt->KbdLastHit;

    if ( presses & ((1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP)) )
        Select(s_list.selectedEntry - 1);
    else if ( presses & ((1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN)) )
        Select(s_list.selectedEntry + 1);

    if ( presses & (1u << PadRemap::BTN_A) )
        Choose(yw, s_list.selectedEntry);
    else if ( presses & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START)) )
        Close(yw);
    else if ( key == Input::KC_RETURN || key == Input::KC_NUMENTER || key == Input::KC_SPACE )
        Choose(yw, s_list.selectedEntry);
    else if ( key == Input::KC_ESCAPE )
        Close(yw);

    if ( s_open )
    {
        s_list.InputHandle(yw, inpt);
        if ( s_list.listFlags & GuiList::GLIST_FLAG_SEL_DONE )
            Choose(yw, s_list.selectedEntry);
    }

    if ( s_open )
        s_list.Formate(yw);
    ClearInput(inpt);
}

// one 1998 list row: left column (+ right column if given), highlighted or not
static void Row(NC_STACK_ypaworld *yw, CmdStream *c, int width, const std::string &left, const std::string &right, bool sel, bool dim = false)
{
    FontUA::ColumnItem col[2];
    const int w = width - 2 * yw->_fontBorderW + 1;
    const int lw = right.empty() ? w : (int)(w * 0.62);
    const uint8_t pre = sel ? 98 : 102, post = sel ? 100 : 102, font = sel ? 9 : 0, space = sel ? 99 : 102;

    col[0].txt = left;
    col[0].width = lw;
    col[0].fontID = font;
    col[0].spaceChar = space;
    col[0].prefixChar = pre;
    col[0].postfixChar = right.empty() ? post : 0;
    col[0].flags = 37;

    col[1].txt = right;
    col[1].width = w - lw;
    col[1].fontID = font;
    col[1].spaceChar = space;
    col[1].prefixChar = 0;
    col[1].postfixChar = post;
    col[1].flags = 38;

    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '{');
    const SDL_Color &clr = dim ? yw->_iniColors[60] : (sel ? yw->_iniColors[62] : yw->_iniColors[61]);
    FontUA::set_txtColor(c, clr.r, clr.g, clr.b);
    FontUA::FormateColumnItem(yw, c, right.empty() ? 1 : 2, col);
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '}');
    FontUA::next_line(c);
}

// height of a box with one row (top border, the row, bottom border)
static int TitleBoxH(NC_STACK_ypaworld *yw)
{
    return s_list.upperVborder + yw->_fontH + s_list.lowerVborder;
}

// a 1998 box as wide as the list with its top edge at `top`: n rows (heading colour where
// heading[i]), `pad` blank rows, then the bottom border
static void Box(NC_STACK_ypaworld *yw, int top, const std::string *texts, const bool *heading, int n, int pad)
{
    CmdStream &box = s_box;
    box.clear();
    const int bw = s_list.w;
    FontUA::reset_tileset(&box, 0);
    FontUA::set_center_xpos(&box, s_list.x - yw->_screenSize.x / 2);
    FontUA::set_center_ypos(&box, top - yw->_screenSize.y / 2);
    FontUA::set_yheight(&box, s_list.upperVborder);
    FontUA::store_s8(&box, 'u');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'v');
    FontUA::store_s8(&box, 'w');
    FontUA::next_line(&box);
    static const std::string kBlank(" "), kNone;
    for (int i = 0; i < n; i++)
        Row(yw, &box, bw, texts[i], kNone, false, heading[i]);
    for (int i = 0; i < pad; i++)
        Row(yw, &box, bw, kBlank, kNone, false);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_yoff(&box, yw->_guiTiles[0]->h - s_list.lowerVborder);
    FontUA::store_s8(&box, 'x');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'y');
    FontUA::store_s8(&box, 'z');
    FontUA::set_end(&box);
    GFX::Engine.ProcessDrawSeq(box);
}

void Draw(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;

    s_list.itemBlock.clear();
    s_list.ItemsPreLayout(yw, &s_list.itemBlock, 0, "uvw");
    for (int i = 0; i < s_list.shownEntries; i++)
    {
        const int row = s_list.firstShownEntries + i;
        if ( row >= RowCount() )
            break;
        const bool sel = row == s_list.selectedEntry;
        if ( row == RowBack() )
            Row(yw, &s_list.itemBlock, s_list.entryWidth, Locale::Text::Advanced(Locale::ADV_BACK), std::string(), sel);
        else if ( !s_entries[row].unlocked )
            Row(yw, &s_list.itemBlock, s_list.entryWidth, s_labels[row], Locale::Text::Advanced(Locale::ADV_CIN_LOCKED), sel, !sel);
        else
            Row(yw, &s_list.itemBlock, s_list.entryWidth, s_labels[row], std::string(), sel);
    }
    s_list.ItemsPostLayout(yw, &s_list.itemBlock, 0, "xyz");
    FontUA::set_end(&s_list.itemBlock);
    GFX::Engine.ProcessDrawSeq(s_list.cmdCommands, &s_list.cmdInclude);

    // the page's name in a box right above the list (heading colour) and, right under it, how to
    // use the page / the last message, padded down to the bottom of the covered band
    static std::string texts[2];
    static const bool headingTitle[1] = {true}, headingHint[2] = {false, false};
    texts[0] = Locale::Text::Advanced(Locale::ADV_CINEMA);
    Box(yw, s_list.y - TitleBoxH(yw), texts, headingTitle, 1, 0);
    texts[0] = Locale::Text::Advanced(Locale::ADV_CIN_HINT);
    if ( s_msg.empty() )
        texts[1] = " ";
    else
        texts[1] = s_msg;
    Box(yw, s_list.y + s_list.h, texts, headingHint, 2, s_hintPad);
}

void DevAid(NC_STACK_ypaworld *yw)
{
    static int wait = -2, playRow = -1, playWait = 0;
    if ( wait == -2 )
    {
        wait = -1;
        if ( const char *v = getenv("UA_SHOW_CINEMA") )
            if ( v[0] && v[0] != '0' )
            {
                wait = 200;
                if ( const char *p = strstr(v, "play=") )
                {
                    playRow = atoi(p + 5);
                    playWait = 90;
                }
            }
    }
    if ( wait > 0 && --wait == 0 && yw->_GameShell && yw->_GameShell->EnvMode == ENVMODE_TITLE )
    {
        printf("cinema: dev aid UA_SHOW_CINEMA opens the page\n");
        Open(yw);
    }
    if ( wait == 0 && playRow >= 0 && s_open && --playWait == 0 )
    {
        printf("cinema: dev aid UA_SHOW_CINEMA plays row %d\n", playRow);
        s_playRow = playRow;
        playRow = -1;
    }
}

}
