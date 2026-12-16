#include "skirmish_page.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <stdlib.h>
#include <string.h>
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
#include "pad_remap.h"
#include "game_clock.h"
#include "skirmish.h"
#include "skirmish_setup.h"
#include "system/sound.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif

namespace SkirmishPage
{
namespace
{
using SkirmishSetup::MapInfo;
using SkirmishSetup::Choice;

// one panel over the title's button column, as CINEMA's (src/cinema_page.cpp): from kCoverTop to kCoverBottom of the
// screen height; the list is kWidth of the screen wide, its value column starts at kSplit of the row
const float kCoverTop = 0.18f;
const float kCoverBottom = 0.905f;
const float kWidth = 0.74f;
const float kSplit = 0.44f;
const float kSplitScore = 0.62f;   // the result's rows per station
const int kRows = 9;               // the list's rows: the longest page (the result of a four-station map)

enum Mode { MODE_SETUP, MODE_RESULT };

enum RowKind
{
    ROW_BLANK,      // nothing, not selectable
    ROW_INFO,       // a line of the result, not selectable
    ROW_HEAD,       // the result's heading, not selectable
    ROW_MAP,
    ROW_FACTION,
    ROW_ROLE,       // owner: a station's role
    ROW_START,
    ROW_BACK,
    ROW_OK          // the result's OK: to the setup
};

struct Row
{
    RowKind kind = ROW_BLANK;
    int owner = 0;
    std::string left, right;
    float split = kSplit;   // where the value column starts
};

GuiList s_list;
bool s_inited = false;
bool s_open = false;
Mode s_mode = MODE_SETUP;
std::vector<MapInfo> s_maps;
std::vector<std::string> s_mapNames;
int s_mapAt = 0;
Choice s_choice;
bool s_haveChoice = false;
std::string s_msg;          // the last message (an error in the error colour)
bool s_msgError = false;
Skirmish::Result s_result;
std::vector<Row> s_rows;
int s_hintPad = 0;
CmdStream s_box;

std::string Adv(int id)
{
    return Locale::Text::Advanced(id);
}

bool Selectable(const Row &r)
{
    return r.kind != ROW_BLANK && r.kind != ROW_INFO && r.kind != ROW_HEAD;
}

std::string RoleName(int role)
{
    switch ( role )
    {
    case SkirmishSetup::ROLE_ALLY: return Adv(Locale::ADV_SKIRMISH_ALLY);
    case SkirmishSetup::ROLE_OFF: return Adv(Locale::ADV_SKIRMISH_OFF);
    default: return Adv(Locale::ADV_SKIRMISH_ENEMY);
    }
}

std::string MapLabel(int at)
{
    const MapInfo &m = s_maps[at];
    return s_mapNames[at] + "  " + std::to_string(m.width) + " x " + std::to_string(m.height);
}

// the multiplayer maps the game scanned (with at least two station owners), by name
void GatherMaps(NC_STACK_ypaworld *yw)
{
    s_maps.clear();
    s_mapNames.clear();
    std::vector<std::pair<std::string, MapInfo>> all;
    const auto &regions = yw->_globalMapRegions.MapRegions;
    for ( size_t id = 0; id < regions.size(); id++ )
    {
        const TMapRegionInfo &r = regions[id];
        if ( r.Status != TMapRegionInfo::STATUS_NETWORK )
            continue;
        MapInfo m;
        m.id = (int)id;
        m.network = true;
        m.width = r.MapSize.x;
        m.height = r.MapSize.y;
        m.stations = Skirmish::MapStations((int)id);
        if ( SkirmishSetup::Playable(m) )
            all.push_back({yw->GetLevelName((int)id), m});
    }
    std::stable_sort(all.begin(), all.end(), [](const std::pair<std::string, MapInfo> &a, const std::pair<std::string, MapInfo> &b) {
        return a.first < b.first;
    });
    for ( const auto &p : all )
    {
        s_mapNames.push_back(p.first);
        s_maps.push_back(p.second);
    }
}

int MapIndex(int id)
{
    for ( size_t i = 0; i < s_maps.size(); i++ )
        if ( s_maps[i].id == id )
            return (int)i;
    return -1;
}

// the choice for map index `at`: the last one played on it, else the map's default
void ChooseMap(int at)
{
    s_mapAt = at;
    s_choice = SkirmishSetup::Default(s_maps[at]);
    if ( Skirmish::HasSetup() && Skirmish::Setup().map == s_maps[at].id )
    {
        const SkirmishConfig::Config &c = Skirmish::Setup();
        Choice k;
        k.map = c.map;
        k.me = c.me;
        for ( int o = 0; o < 8; o++ )
            k.role[o] = SkirmishSetup::ROLE_OFF;
        for ( int o : c.allies )
            k.role[o] = SkirmishSetup::ROLE_ALLY;
        for ( int o : c.enemies )
            k.role[o] = SkirmishSetup::ROLE_ENEMY;
        if ( SkirmishSetup::Build(k, s_maps[at], nullptr, nullptr) == SkirmishSetup::OK )
            s_choice = k;
    }
}

void BuildRows()
{
    s_rows.clear();
    Row r;
    if ( s_mode == MODE_SETUP )
    {
        if ( s_maps.empty() )
        {
            r.kind = ROW_INFO;
            r.left = Adv(Locale::ADV_SKIRMISH_NOMAPS);
            s_rows.push_back(r);
        }
        else
        {
            const MapInfo &m = s_maps[s_mapAt];
            r = Row();
            r.kind = ROW_MAP;
            r.left = Adv(Locale::ADV_SKIRMISH_MAP);
            r.right = MapLabel(s_mapAt);
            s_rows.push_back(r);
            r = Row();
            r.kind = ROW_FACTION;
            r.left = Adv(Locale::ADV_SKIRMISH_FACTION);
            r.right = Skirmish::FactionName(s_choice.me);
            s_rows.push_back(r);
            for ( int o : SkirmishSetup::Owners(m) )
            {
                if ( o == s_choice.me )
                    continue;
                r = Row();
                r.kind = ROW_ROLE;
                r.owner = o;
                r.left = Skirmish::FactionName(o);
                r.right = RoleName(s_choice.role[o]);
                s_rows.push_back(r);
            }
        }
        while ( (int)s_rows.size() < kRows - 2 )
            s_rows.push_back(Row());
        r = Row();
        r.kind = ROW_START;
        r.left = Adv(Locale::ADV_SKIRMISH_START);
        if ( !s_maps.empty() )
            s_rows.push_back(r);
        else
            s_rows.push_back(Row());
        r = Row();
        r.kind = ROW_BACK;
        r.left = Adv(Locale::ADV_BACK);
        s_rows.push_back(r);
        return;
    }

    // the result
    const SkirmishConfig::Config &c = s_result.cfg;
    r.kind = ROW_HEAD;
    r.left = Adv(s_result.outcome == Skirmish::OUT_WON ? Locale::ADV_SKIRMISH_WON : Locale::ADV_SKIRMISH_LOST);
    s_rows.push_back(r);
    r = Row();
    r.kind = ROW_INFO;
    r.left = Adv(Locale::ADV_SKIRMISH_MAP);
    const int at = MapIndex(c.map);
    r.right = at >= 0 ? MapLabel(at) : std::to_string(c.map);
    s_rows.push_back(r);
    r = Row();
    r.kind = ROW_INFO;
    r.left = Adv(Locale::ADV_SKIRMISH_TIME);
    const uint32_t secs = GameClock::DisplaySeconds(s_result.gameMs, 1024);
    char t[32];
    snprintf(t, sizeof(t), "%u:%02u:%02u", secs / 3600, (secs / 60) % 60, secs % 60);
    r.right = t;
    s_rows.push_back(r);
    r = Row();
    r.kind = ROW_INFO;
    r.right = Adv(Locale::ADV_SKIRMISH_SCORE);
    r.split = kSplitScore;
    s_rows.push_back(r);
    std::vector<std::pair<int, std::string>> seats{{c.me, Adv(Locale::ADV_SKIRMISH_YOU)}};
    for ( int o : c.allies )
        seats.push_back({o, Adv(Locale::ADV_SKIRMISH_ALLY)});
    for ( int o : c.enemies )
        seats.push_back({o, Adv(Locale::ADV_SKIRMISH_ENEMY)});
    for ( const auto &s : seats )
    {
        if ( (int)s_rows.size() >= kRows - 1 )
            break;
        r = Row();
        r.kind = ROW_INFO;
        r.left = Skirmish::FactionName(s.first) + " (" + s.second + ")";
        r.right = std::to_string(s_result.destroyed[s.first & 7]) + " / " + std::to_string(s_result.sectors[s.first & 7]);
        r.split = kSplitScore;   // a long name with its role, a short value
        s_rows.push_back(r);
    }
    while ( (int)s_rows.size() < kRows - 1 )
        s_rows.push_back(Row());
    r = Row();
    r.kind = ROW_OK;
    r.left = Locale::Text::Common(Locale::CMN_OK);
    s_rows.push_back(r);
}

int FirstSelectable()
{
    for ( size_t i = 0; i < s_rows.size(); i++ )
        if ( Selectable(s_rows[i]) )
            return (int)i;
    return 0;
}

void SelectRow(int row)
{
    s_list.selectedEntry = std::max(0, std::min(row, kRows - 1));
}

// the next selectable row up (dir -1) or down (+1), wrapping
void MoveSelection(int dir)
{
    int at = s_list.selectedEntry;
    for ( int i = 0; i < kRows; i++ )
    {
        at = ((at + dir) % kRows + kRows) % kRows;
        if ( at < (int)s_rows.size() && Selectable(s_rows[at]) )
        {
            SelectRow(at);
            return;
        }
    }
}

void SetMessage(const std::string &m, bool error)
{
    s_msg = m;
    s_msgError = error;
}

void ShowSetup()
{
    s_mode = MODE_SETUP;
    BuildRows();
    SelectRow(FirstSelectable());
}

bool Create(NC_STACK_ypaworld *yw)
{
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return false; // the Quest has no title page for it
#endif
    if ( s_open )
        return true;
    GatherMaps(yw);
    if ( !s_maps.empty() )
    {
        // the list is sorted by the names of the current language: the choice is kept by its map's id, never by its place
        // in the list (a language change reorders it)
        int at = -1;
        if ( s_haveChoice )
        {
            at = MapIndex(s_choice.map);
            if ( at >= 0 )
                s_mapAt = at;
        }
        else if ( Skirmish::HasSetup() )
            at = MapIndex(Skirmish::Setup().map);
#ifdef UA_TEST_HOOKS
        if ( const char *m = getenv("UA_SKIRMISH_PAGE_MAP") )
        {
            const int want = MapIndex(atoi(m));
            printf("[SKPAGE] test aid UA_SKIRMISH_PAGE_MAP=%s: %s\n", m, want >= 0 ? "picked" : "not a playable map");
            if ( want >= 0 )
                at = want;
        }
#endif
        if ( !s_haveChoice || at < 0 || s_maps[s_mapAt].id != s_choice.map || at != s_mapAt )
            ChooseMap(at >= 0 ? at : 0);
        s_haveChoice = true;
    }

    if ( s_inited )
        s_list.Free();
    GuiList::tInit args;
    args.resizeable = false;
    args.numEntries = kRows;
    args.shownEntries = kRows;
    args.maxShownEntries = kRows;
    args.minShownEntries = kRows;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = yw->_screenSize.x * kWidth;
    args.minEntryWidth = args.entryWidth;
    args.maxEntryWidth = args.entryWidth;
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;
    args.withHelp = false;
    if ( !s_list.Init(yw, args) )
    {
        ypa_log_out("skirmish: unable to create the page\n");
        return false;
    }
    s_inited = true;
    const int top = (int)(yw->_screenSize.y * kCoverTop);
    s_list.SetRect(yw, -1, top + s_list.upperVborder + yw->_fontH + s_list.lowerVborder);
    // pad the message box with blank rows until the panel reaches the bottom of the covered band
    const int bottom = (int)(yw->_screenSize.y * kCoverBottom + 0.5f);
    const int hintTop = s_list.y + s_list.h;
    s_hintPad = 0;
    while ( s_hintPad < 32 && hintTop + s_list.upperVborder + (2 + s_hintPad) * yw->_fontH + s_list.lowerVborder < bottom )
        s_hintPad++;
    yw->GuiWinOpen(&s_list);
    s_open = true;
    NC_STACK_winp::SetPadPage(true); // the controller drives the list, not the mouse pointer
    return true;
}

void LogChoice(const char *what)
{
    if ( s_maps.empty() )
    {
        printf("[SKPAGE] %s: no playable multiplayer map\n", what);
        return;
    }
    printf("[SKPAGE] %s: map %d (%s), choice %s\n", what, s_maps[s_mapAt].id, s_mapNames[s_mapAt].c_str(),
           SkirmishSetup::Text(s_choice, s_maps[s_mapAt]).c_str());
    fflush(stdout);
}

void Start(NC_STACK_ypaworld *yw)
{
    if ( s_maps.empty() )
        return;
    SkirmishConfig::Config cfg;
    std::string why;
    const SkirmishSetup::Problem p = SkirmishSetup::Build(s_choice, s_maps[s_mapAt], &cfg, &why);
    if ( p != SkirmishSetup::OK )
    {
        SetMessage(Adv(p == SkirmishSetup::NO_ENEMY ? Locale::ADV_SKIRMISH_NO_ENEMY
                       : p == SkirmishSetup::TOO_MANY_ALLIES ? Locale::ADV_SKIRMISH_ONE_ALLY : Locale::ADV_SKIRMISH_CANNOT), true);
        printf("[SKPAGE] start refused: %s (choice %s)\n", why.c_str(), SkirmishSetup::Text(s_choice, s_maps[s_mapAt]).c_str());
        fflush(stdout);
        return;
    }
#ifdef UA_TEST_HOOKS
    Skirmish::AddTestAids(&cfg);
#endif
    Skirmish::Set(cfg);
    Skirmish::Arm();
    LogChoice("start");
    UserData *u = yw->_GameShell;
    u->envAction.action = EnvAction::ACTION_PLAY;
    u->envAction.params[0] = cfg.map;
    u->envAction.params[1] = cfg.map;
    SetMessage(std::string(), false);
    Close(yw);
}

// a value row changes (dir +1 forward, -1 back); a button row is pressed (dir 0 or +1)
void Activate(NC_STACK_ypaworld *yw, int row, int dir)
{
    if ( row < 0 || row >= (int)s_rows.size() || !Selectable(s_rows[row]) )
        return;
    const Row &r = s_rows[row];
    const bool button = r.kind == ROW_START || r.kind == ROW_BACK || r.kind == ROW_OK;
    if ( button && dir < 0 )
        return;     // Left on a button does nothing
    if ( yw->_GameShell )
        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    const int d = dir < 0 ? -1 : 1;
    switch ( r.kind )
    {
    case ROW_MAP:
    {
        const int n = (int)s_maps.size();
        ChooseMap(((s_mapAt + d) % n + n) % n);
        SetMessage(std::string(), false);
        LogChoice("map");
        break;
    }
    case ROW_FACTION:
        SkirmishSetup::SetMe(&s_choice, s_maps[s_mapAt], SkirmishSetup::StepMe(s_choice, s_maps[s_mapAt], d));
        SetMessage(std::string(), false);
        LogChoice("faction");
        break;
    case ROW_ROLE:
        s_choice.role[r.owner] = SkirmishSetup::StepRole(s_choice, r.owner, d);
        SetMessage(std::string(), false);
        LogChoice("role");
        break;
    case ROW_START:
        Start(yw);
        return;
    case ROW_BACK:
        Close(yw);
        return;
    case ROW_OK:
        ShowSetup();
        printf("[SKPAGE] result closed: the setup again\n");
        fflush(stdout);
        return;
    default:
        return;
    }
    const int keep = s_list.selectedEntry;
    BuildRows();
    SelectRow(keep);
    if ( keep >= (int)s_rows.size() || !Selectable(s_rows[keep]) )
        SelectRow(FirstSelectable());
}

void Back(NC_STACK_ypaworld *yw)
{
    if ( yw->_GameShell )
        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    if ( s_mode == MODE_RESULT )
    {
        ShowSetup();
        printf("[SKPAGE] result closed: the setup again\n");
        fflush(stdout);
    }
    else
        Close(yw);
}

void ClearInput(TInputState *inpt)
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

// one 1998 list row: left column (+ right column if given), highlighted or not; dim = the heading colour
void DrawRow(NC_STACK_ypaworld *yw, CmdStream *c, int width, const std::string &left, const std::string &right, bool sel,
             bool dim = false, float split = kSplit)
{
    FontUA::ColumnItem col[2];
    const int w = width - 2 * yw->_fontBorderW + 1;
    const int lw = right.empty() ? w : (int)(w * split);
    const uint8_t pre = sel ? 98 : 102, post = sel ? 100 : 102, font = sel ? 9 : 0, space = sel ? 99 : 102;

    col[0].txt = left.empty() ? std::string(" ") : left;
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

int TitleBoxH(NC_STACK_ypaworld *yw)
{
    return s_list.upperVborder + yw->_fontH + s_list.lowerVborder;
}

// a 1998 box as wide as the list with its top edge at `top`: n rows (colour per row: 0 normal, 1 heading, 2 error),
// `pad` blank rows, then the bottom border
void Box(NC_STACK_ypaworld *yw, int top, const std::string *texts, const int *colour, int n, int pad)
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
    static const std::string kBlank(" ");
    for ( int i = 0; i < n; i++ )
    {
        if ( colour[i] == 2 )
        {
            // the error colour: the selected-row look draws it apart from the plain hint
            DrawRow(yw, &box, bw, texts[i], std::string(), true);
        }
        else
            DrawRow(yw, &box, bw, texts[i], std::string(), false, colour[i] == 1);
    }
    for ( int i = 0; i < pad; i++ )
        DrawRow(yw, &box, bw, kBlank, std::string(), false);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_yoff(&box, yw->_guiTiles[0]->h - s_list.lowerVborder);
    FontUA::store_s8(&box, 'x');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'y');
    FontUA::store_s8(&box, 'z');
    FontUA::set_end(&box);
    GFX::Engine.ProcessDrawSeq(box);
}
}

bool IsOpen()
{
    return s_open;
}

void Open(NC_STACK_ypaworld *yw)
{
    if ( !Create(yw) )
        return;
    SetMessage(std::string(), false);
    ShowSetup();
    printf("[SKPAGE] page opened: %d playable multiplayer maps\n", (int)s_maps.size());
    LogChoice("choice");
}

void OpenResult(NC_STACK_ypaworld *yw, const Skirmish::Result &r)
{
    if ( !Create(yw) )
        return;
    s_result = r;
    SetMessage(std::string(), false);
    s_mode = MODE_RESULT;
    BuildRows();
    SelectRow(FirstSelectable());
    printf("[SKPAGE] result shown: %s, map %d, %u ms\n", r.outcome == Skirmish::OUT_WON ? "victory" : "defeat", r.cfg.map, r.gameMs);
    fflush(stdout);
}

void OpenAfterMission(NC_STACK_ypaworld *yw)
{
    Skirmish::Result r;
    if ( !Skirmish::TakeResult(&r) )
        return;
    if ( r.outcome == Skirmish::OUT_WON || r.outcome == Skirmish::OUT_LOST )
        OpenResult(yw, r);
    else
    {
        Open(yw);
        SetMessage(Adv(Locale::ADV_SKIRMISH_LEFT), false);
        printf("[SKPAGE] back from a skirmish that was left: the setup\n");
        fflush(stdout);
    }
}

void OpenFailed(NC_STACK_ypaworld *yw, bool stations)
{
    Open(yw);
    SetMessage(Adv(stations ? Locale::ADV_SKIRMISH_FAILED : Locale::ADV_SKIRMISH_LOADFAIL), true);
    printf("[SKPAGE] the start failed (%s): the setup, saying so\n", stations ? "stations" : "loading the map");
    fflush(stdout);
}

void Close(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;
    yw->GuiWinClose(&s_list);
    s_open = false;
    NC_STACK_winp::SetPadPage(false);
    printf("[SKPAGE] page closed\n");
    fflush(stdout);
}

void Handle(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( !s_open )
        return;
    // choosing is activity: the title's idle demo must not start meanwhile
    if ( yw->_GameShell )
        yw->_GameShell->lastInputEvent = yw->_GameShell->GlobalTime;

    const uint32_t presses = NC_STACK_winp::TakePadPresses();
    const int key = inpt->KbdLastHit;
    const int before = s_list.selectedEntry;

    if ( presses & ((1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP)) || key == Input::KC_UP )
        MoveSelection(-1);
    else if ( presses & ((1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN)) || key == Input::KC_DOWN )
        MoveSelection(1);
    else if ( presses & (1u << PadRemap::BTN_DPLEFT) || key == Input::KC_LEFT )
        Activate(yw, s_list.selectedEntry, -1);
    else if ( presses & (1u << PadRemap::BTN_DPRIGHT) || key == Input::KC_RIGHT )
        Activate(yw, s_list.selectedEntry, 1);
    else if ( presses & (1u << PadRemap::BTN_A) || key == Input::KC_RETURN || key == Input::KC_NUMENTER || key == Input::KC_SPACE )
        Activate(yw, s_list.selectedEntry, 1);
    else if ( presses & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START)) || key == Input::KC_ESCAPE )
        Back(yw);

    if ( s_open )
    {
        // the mouse: a click on a row changes it forward or presses it; rows without a choice are not taken
        const int keyed = s_list.selectedEntry;
        inpt->KbdLastHit = Input::KC_NONE; // the keys above are done; the list only takes the pointer
        s_list.InputHandle(yw, inpt);
        const int at = s_list.selectedEntry;
        if ( at != keyed && (at >= (int)s_rows.size() || !Selectable(s_rows[at])) )
            SelectRow(keyed);
        if ( s_list.listFlags & GuiList::GLIST_FLAG_SEL_DONE )
        {
            s_list.listFlags &= ~GuiList::GLIST_FLAG_SEL_DONE;
            if ( s_list.selectedEntry < (int)s_rows.size() && Selectable(s_rows[s_list.selectedEntry]) )
                Activate(yw, s_list.selectedEntry, 1);
        }
    }
    if ( s_open )
    {
        s_list.firstShownEntries = 0;
        s_list.Formate(yw);
    }
    if ( s_open && s_list.selectedEntry != before )
    {
        printf("[SKPAGE] row %d\n", s_list.selectedEntry);
        fflush(stdout);
    }
    ClearInput(inpt);
}

#ifdef UA_TEST_HOOKS
void ShotAid(NC_STACK_ypaworld *yw)
{
    static bool parsed = false;
    static std::vector<std::pair<int, std::string>> shots;
    static int frame = 0;
    if ( !parsed )
    {
        parsed = true;
        if ( const char *v = getenv("UA_SKIRMISH_SHOT") )
            for ( const char *c = v; c && *c; )
            {
                const int f = atoi(c);
                std::string name;
                const char *end = strchr(c, ',');
                const char *colon = strchr(c, ':');
                if ( colon && (!end || colon < end) )
                    name = std::string(colon + 1, end ? end - colon - 1 : strlen(colon + 1));
                shots.push_back({f, name.empty() ? "sk-" + std::to_string(f) : name});
                c = end ? end + 1 : NULL;
            }
    }
    if ( shots.empty() )
        return;
    frame++;
    for ( const auto &s : shots )
        if ( s.first == frame )
        {
            GFX::Engine.SaveScreenshot(s.second);
            printf("[SKPAGE] shot %s at title frame %d (page %s, mode %s, row %d, screen %dx%d)\n", s.second.c_str(), frame,
                   s_open ? "open" : "closed", s_mode == MODE_SETUP ? "setup" : "result", s_list.selectedEntry,
                   yw->_screenSize.x, yw->_screenSize.y);
            fflush(stdout);
        }
}
#endif

void Draw(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;

    s_list.itemBlock.clear();
    s_list.ItemsPreLayout(yw, &s_list.itemBlock, 0, "uvw");
    for ( int i = 0; i < kRows; i++ )
    {
        const bool sel = i == s_list.selectedEntry;
        if ( i >= (int)s_rows.size() )
        {
            DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, std::string(), std::string(), false);
            continue;
        }
        const Row &r = s_rows[i];
        std::string right = r.right;
        // a value that can be changed shows its arrows while its row is chosen
        if ( sel && (r.kind == ROW_MAP || r.kind == ROW_FACTION || r.kind == ROW_ROLE) )
            right = "< " + right + " >";
        if ( r.kind == ROW_BLANK )
            DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, std::string(), std::string(), false);
        else if ( r.kind == ROW_HEAD )
            DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, r.left, std::string(), true);
        else
            DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, r.left, right, sel && Selectable(r), r.kind == ROW_INFO && r.left.empty(),
                    r.split);
    }
    s_list.ItemsPostLayout(yw, &s_list.itemBlock, 0, "xyz");
    FontUA::set_end(&s_list.itemBlock);
    GFX::Engine.ProcessDrawSeq(s_list.cmdCommands, &s_list.cmdInclude);

    // the page's name in a box right above the list; under it how to use the page and the last message (or the
    // computer stations' budget), padded down to the bottom of the covered band
    static std::string texts[2];
    static int colours[2];
    texts[0] = Adv(Locale::ADV_SKIRMISH);
    colours[0] = 1;
    Box(yw, s_list.y - TitleBoxH(yw), texts, colours, 1, 0);
    texts[0] = Adv(s_mode == MODE_SETUP ? Locale::ADV_SKIRMISH_HINT : Locale::ADV_SKIRMISH_RESULT_HINT);
    colours[0] = 0;
    if ( !s_msg.empty() )
    {
        texts[1] = s_msg;
        colours[1] = s_msgError ? 2 : 0;
    }
    else
    {
        texts[1] = s_mode == MODE_SETUP ? Adv(Locale::ADV_SKIRMISH_BUDGET) : std::string(" ");
        colours[1] = 0;
    }
    Box(yw, s_list.y + s_list.h, texts, colours, 2, s_hintPad);
}

}
