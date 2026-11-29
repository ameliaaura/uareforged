#include "pad_page.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <string>

#include "includes.h"
#include "vr/vr.h"
#include "yw.h"
#include "yw_internal.h"
#include "font.h"
#include "lstvw.h"
#include "log.h"
#include "winp.h"
#include "pad_remap.h"
#include "pad_script.h"
#include "system/sound.h"
#include "shell_panel.h"
#include "text_wrap.h"

bool yw_PatchInputProfile(const std::string &userName, NC_STACK_ypaworld *yw);

namespace PadPage
{

static const uint32_t kCaptureMs = 5000;

static GuiList s_list;
static bool s_inited = false;
static bool s_open = false;
static bool s_inMission = false;
static PadRemap::Bindings s_atOpen;     // to tell whether anything changed
static PadRemap::Sticks s_sticksAtOpen;
static PadRemap::Kept s_keptAtOpen;
static int s_capture = -1;              // action waiting for a button, -1 = none
static bool s_waitRelease = false;      // capture starts once every pad button is up
static uint32_t s_captureT0 = 0;
static std::string s_msg;               // result of the last change
static std::string s_msg2;              // its second line (what was swapped), may be empty
static bool s_msgErr = false;
static int s_pad = 0;                   // blank rows under the messages: the panel reaches the bottom of its band

// rows: CONTROLLER: 1998 / MODERN / CUSTOM, aircraft nose, tank right stick, then one per action,
// Reset to defaults, Back
enum { ROW_PRESET = 0, ROW_NOSE, ROW_SIDE, kTopRows };

static int RowCount()
{
    return kTopRows + PadRemap::ActionCount() + 2;
}

static int RowReset() { return kTopRows + PadRemap::ActionCount(); }
static int RowBack()  { return kTopRows + PadRemap::ActionCount() + 1; }
static int RowAction(int row) { return (row >= kTopRows && row < RowReset()) ? row - kTopRows : -1; }

bool IsOpen()
{
    return s_open;
}

std::string PresetLabel()
{
    const int p = PadRemap::DetectPreset(PadRemap::Active());
    return Locale::Text::Advanced(p == PadRemap::PRESET_1998 ? Locale::ADV_PADSET_1998
                                  : (p == PadRemap::PRESET_MODERN ? Locale::ADV_PADSET_MODERN : Locale::ADV_PADSET_CUSTOM));
}

std::string NoseLabel()
{
    const int n = PadRemap::ActiveSticks().nose;
    return Locale::Text::Advanced(n == PadRemap::NOSE_RIGHT ? Locale::ADV_PADNOSE_RIGHT
                                  : (n == PadRemap::NOSE_BOTH ? Locale::ADV_PADNOSE_BOTH : Locale::ADV_PADNOSE_LEFT));
}

std::string SideLabel()
{
    const int v = PadRemap::ActiveSticks().side;
    return Locale::Text::Advanced(v == PadRemap::SIDE_AIM ? Locale::ADV_PADSIDE_AIM
                                  : (v == PadRemap::SIDE_UPDOWN ? Locale::ADV_PADSIDE_UPDOWN : Locale::ADV_PADSIDE_TURNAIM));
}

static void LogSetup(const char *how)
{
    const PadRemap::Sticks &st = PadRemap::ActiveSticks();
    const int p = PadRemap::DetectPreset(PadRemap::Active());
    fprintf(stderr, "pad setup (%s): preset %s, nose %d, side %d, custom kept %s\n", how,
            p == PadRemap::PRESET_1998 ? "1998" : (p == PadRemap::PRESET_MODERN ? "modern" : "custom"),
            (int)st.nose, (int)st.side, PadRemap::ActiveKept().set ? "yes" : "no");
    for (const std::string &l : PadRemap::ProfileLines(PadRemap::Active()))
        fprintf(stderr, "pad setup:   %s\n", l.c_str());
}

bool NextPreset(const char *how)
{
    const bool wasCustom = PadRemap::DetectPreset(PadRemap::Active()) == PadRemap::PRESET_CUSTOM;
    PadRemap::NextPreset(PadRemap::Active(), PadRemap::ActiveSticks(), PadRemap::ActiveKept());
    NC_STACK_winp::SuppressHeldPad(); // a button held now does its new action only after a release
    LogSetup(how);
    return wasCustom;
}

void NextNose(const char *how)
{
    PadRemap::Sticks &st = PadRemap::ActiveSticks();
    st.nose = (int8_t)((st.nose + 1) % PadRemap::NOSE_COUNT);
    NC_STACK_winp::SuppressHeldPad();
    LogSetup(how);
}

void NextSide(const char *how)
{
    PadRemap::Sticks &st = PadRemap::ActiveSticks();
    st.side = (int8_t)((st.side + 1) % PadRemap::SIDE_COUNT);
    NC_STACK_winp::SuppressHeldPad();
    LogSetup(how);
}

// the action's caption: the 1998 key list's (player's language) where it has one, else the port's own text
#ifdef __ANDROID__
static
#endif
std::string ActionTitle(NC_STACK_ypaworld *yw, int a)
{
    const PadRemap::Action &act = PadRemap::GetAction(a);
    const int own = PadRemap::ActionTextId(a);
    if ( own >= 0 )
        return Locale::Text::Advanced(own);
    int idx = -1;
    if ( act.kind == PadRemap::KIND_HOTKEY )
        idx = UserData::InputIndexFromConfig(World::INPUT_BIND_TYPE_HOTKEY, act.param);
    else if ( act.kind == PadRemap::KIND_INPBUTTON )
        idx = UserData::InputIndexFromConfig(World::INPUT_BIND_TYPE_BUTTON, act.param);
    else if ( act.kind == PadRemap::KIND_JOYBIT && act.param < 4 )
    {
        // JOYB0..3 = input buttons 0 (fire), 2 (machine gun), 1 (missile cam), 3 (brake)
        static const int joyToButton[4] = { 0, 2, 1, 3 };
        idx = UserData::InputIndexFromConfig(World::INPUT_BIND_TYPE_BUTTON, joyToButton[act.param]);
    }
    if ( idx > 0 && yw && yw->_GameShell && idx < (int)yw->_GameShell->InputConfigTitle.size()
         && !yw->_GameShell->InputConfigTitle[idx].empty() )
        return yw->_GameShell->InputConfigTitle[idx];
    return act.name;
}

static std::string Label(int btn)
{
    const std::string en = PadRemap::ButtonLabel(btn, (PadRemap::Style)NC_STACK_winp::PadStyle());
    const int id = PadRemap::ButtonLabelTextId(en);
    return id >= 0 ? Locale::Text::Advanced(id) : en;
}

static void SetMsg(const std::string &m, bool err = false, const std::string &m2 = std::string())
{
    s_msg = m;
    s_msg2 = m2;
    s_msgErr = err;
    const std::string all = m2.empty() ? m : m + "  " + m2;
    ypa_log_out("pad buttons: %s\n", all.c_str());
    fprintf(stderr, "pad buttons: %s\n", all.c_str());
}

void Open(NC_STACK_ypaworld *yw, bool inMission)
{
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return; // VR has its own controls
#endif
    if ( s_open )
        return;

    if ( s_inited )
        s_list.Free();

    GuiList::tInit args;
    // Options > Input: no window title bar (src/shell_panel.h), the page's name goes in a box of its
    // own above the list. In a mission the window keeps its title bar (the mission has that font).
    if ( inMission )
        args.title = Locale::Text::Advanced(Locale::ADV_PADBUTTONS);
    args.resizeable = false;
    args.numEntries = RowCount();
    int shown = ShellPanel::ShownRows(yw, 2, 14);
    if ( inMission )
        shown = std::max(4, std::min(14, (int)(yw->_screenSize.y * 0.55) / yw->_fontH));
    args.shownEntries = shown;
    args.maxShownEntries = shown;
    args.minShownEntries = shown;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = yw->_screenSize.x * 0.66;
    args.minEntryWidth = args.entryWidth;
    args.maxEntryWidth = args.entryWidth;
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;
    args.withHelp = false;
    if ( !s_list.Init(yw, args) )
    {
        ypa_log_out("pad buttons: unable to create the page\n");
        return;
    }
    s_inited = true;
    if ( inMission ) // a bit above the centre: the message box goes below the list
        s_list.SetRect(yw, -1, (yw->_screenSize.y - s_list.h) / 2 - yw->_fontH * 2);
    else             // one panel over the Input page, 18 % to 90.5 % of the height
        s_pad = ShellPanel::Place(yw, s_list, 2);

    yw->GuiWinOpen(&s_list);
    s_open = true;
    s_inMission = inMission;
    s_atOpen = PadRemap::Active();
    s_sticksAtOpen = PadRemap::ActiveSticks();
    s_keptAtOpen = PadRemap::ActiveKept();
    s_capture = -1;
    s_msg.clear();
    s_msg2.clear();
    s_msgErr = false;
    NC_STACK_winp::SetPadPage(true);
    PadScript::PageOpened(); // dev aid UA_PAD_SCRIPT (inert unless set)
    ypa_log_out("pad buttons: page opened (%s)\n", inMission ? "in-mission menu" : "Options > Input");
    fprintf(stderr, "pad buttons: page opened (%s), controller %s\n", inMission ? "in-mission menu" : "Options > Input",
            NC_STACK_winp::PadConnected() ? "connected" : "not connected");
}

void Close(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;
    yw->GuiWinClose(&s_list);
    s_open = false;
    s_capture = -1;
    NC_STACK_winp::SetPadPage(false);
    const bool changed = PadRemap::Active() != s_atOpen || PadRemap::ActiveSticks() != s_sticksAtOpen
                         || PadRemap::ActiveKept() != s_keptAtOpen;
    if ( changed && yw->_GameShell && !yw->_GameShell->UserName.empty() )
    {
        const bool ok = yw_PatchInputProfile(yw->_GameShell->UserName, yw);
        ypa_log_out("pad buttons saved to profile %s: %s\n", yw->_GameShell->UserName.c_str(), ok ? "ok" : "FAILED (the next profile save writes them)");
        fprintf(stderr, "pad buttons saved to profile %s: %s\n", yw->_GameShell->UserName.c_str(), ok ? "ok" : "FAILED");
    }
    fprintf(stderr, "pad buttons: page closed\n");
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

static void Choose(NC_STACK_ypaworld *yw, int row)
{
    if ( yw->_GameShell )
        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    if ( row == RowBack() )
    {
        Close(yw);
        return;
    }
    if ( row == RowReset() )
    {
        // 1998 buttons and stick rows; the player's own buttons are kept aside (CONTROLLER row: CUSTOM brings them back)
        const bool wasCustom = PadRemap::DetectPreset(PadRemap::Active()) == PadRemap::PRESET_CUSTOM;
        PadRemap::ResetPreset(PadRemap::Active(), PadRemap::ActiveSticks(), PadRemap::ActiveKept());
        NC_STACK_winp::SuppressHeldPad();
        LogSetup("reset");
        SetMsg(Locale::Text::Advanced(Locale::ADV_PADRESET) + ": " + Locale::Text::Advanced(Locale::ADV_PAD_DONE), false,
               wasCustom ? Locale::Text::Advanced(Locale::ADV_PAD_KEPT) : std::string());
        return;
    }
    if ( row == ROW_PRESET )
    {
        const bool kept = NextPreset("page");
        SetMsg(PresetLabel(), false, kept ? Locale::Text::Advanced(Locale::ADV_PAD_KEPT) : std::string());
        return;
    }
    if ( row == ROW_NOSE )
    {
        NextNose("page");
        SetMsg(NoseLabel(), false, PadRemap::ActiveSticks().nose == PadRemap::NOSE_RIGHT
                                   ? Locale::Text::Advanced(Locale::ADV_PAD_NOSEHINT) : std::string());
        return;
    }
    if ( row == ROW_SIDE )
    {
        NextSide("page");
        SetMsg(SideLabel());
        return;
    }
    const int a = RowAction(row);
    if ( a >= 0 )
    {
        s_capture = a;
        s_waitRelease = true;
        s_captureT0 = SDL_GetTicks();
        NC_STACK_winp::TakePadPresses(); // the press that chose the row does not count
        fprintf(stderr, "pad buttons: waiting for a button for %s\n", PadRemap::GetAction(a).key);
    }
}

static void Captured(NC_STACK_ypaworld *yw, int btn)
{
    const int a = s_capture;
    s_capture = -1;
    const PadRemap::BindResult r = PadRemap::Bind(PadRemap::Active(), a, btn);
    std::string m = ActionTitle(yw, a) + ": " + Label(btn), m2;
    if ( r.other >= 0 )
        m2 = Locale::Text::Advanced(Locale::ADV_PAD_SWAPPED) + ": " + ActionTitle(yw, r.other) + ": " + (r.otherNow >= 0 ? Label(r.otherNow) : std::string("-"));
    else if ( !r.changed )
        m += " (" + Locale::Text::Advanced(Locale::ADV_PAD_UNCHANGED) + ")";
    SetMsg(m, false, m2);
    fprintf(stderr, "pad buttons: bound %s = %s%s%s%s\n", PadRemap::GetAction(a).key, PadRemap::ButtonName(btn),
            r.other >= 0 ? ", swapped " : "", r.other >= 0 ? PadRemap::GetAction(r.other).key : "",
            r.other >= 0 ? (std::string(" = ") + PadRemap::ButtonName(r.otherNow)).c_str() : "");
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

    const uint32_t presses = NC_STACK_winp::TakePadPresses();
    const int key = inpt->KbdLastHit;

    if ( s_capture >= 0 )
    {
        if ( key == Input::KC_ESCAPE )
        {
            s_capture = -1;
            SetMsg(Locale::Text::Advanced(Locale::ADV_PAD_CANCELLED));
        }
        else if ( SDL_GetTicks() - s_captureT0 >= kCaptureMs )
        {
            s_capture = -1;
            SetMsg(Locale::Text::Advanced(Locale::ADV_PAD_TIMEOUT));
        }
        else if ( s_waitRelease )
        {
            if ( !(NC_STACK_winp::PadHeld() & ((1u << PadRemap::BTN_COUNT) - 1)) )
                s_waitRelease = false;
        }
        else
        {
            for (int b = 0; b < PadRemap::BTN_COUNT; b++)
            {
                if ( presses & (1u << b) )
                {
                    Captured(yw, b);
                    break;
                }
            }
        }
    }
    else
    {
        // controller: D-pad / left stick move, A choose, B or Start back
        if ( presses & ((1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP)) )
            Select(s_list.selectedEntry - 1);
        else if ( presses & ((1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN)) )
            Select(s_list.selectedEntry + 1);

        if ( presses & (1u << PadRemap::BTN_A) )
            Choose(yw, s_list.selectedEntry);
        else if ( presses & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START)) )
            Close(yw);
        // keyboard: arrows (the list does them), Enter choose, Esc back, Backspace/Delete clear
        else if ( key == Input::KC_RETURN || key == Input::KC_NUMENTER || key == Input::KC_SPACE )
            Choose(yw, s_list.selectedEntry);
        else if ( key == Input::KC_ESCAPE )
            Close(yw);
        else if ( (key == Input::KC_BACKSPACE || key == Input::KC_DELETE) && RowAction(s_list.selectedEntry) >= 0 )
        {
            const int a = RowAction(s_list.selectedEntry);
            if ( PadRemap::Bind(PadRemap::Active(), a, PadRemap::BTN_NONE).changed )
                SetMsg(ActionTitle(yw, a) + ": -");
        }

        if ( s_open )
        {
            // mouse: click a row to choose it, the close box = back
            TClickBoxInf &ci = inpt->ClickInf;
            if ( s_inMission && ci.selected_btn == &s_list && ci.selected_btnID == 0 && (ci.flag & TClickBoxInf::FLAG_BTN_UP) )
                Close(yw); // the title bar's close box (in a mission)
            else
            {
                s_list.InputHandle(yw, inpt);
                if ( s_list.listFlags & GuiList::GLIST_FLAG_SEL_DONE )
                    Choose(yw, s_list.selectedEntry);
            }
        }
    }

    if ( s_open )
        s_list.Formate(yw);
    ClearInput(inpt);
}

// one 1998 list row: left column (+ right column if given), highlighted or not
static void Row(NC_STACK_ypaworld *yw, CmdStream *c, int width, const std::string &left, const std::string &right, bool sel, bool err = false)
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
    const SDL_Color &clr = err ? yw->_iniColors[63] : (sel ? yw->_iniColors[62] : yw->_iniColors[61]);
    FontUA::set_txtColor(c, clr.r, clr.g, clr.b);
    FontUA::FormateColumnItem(yw, c, right.empty() ? 1 : 2, col);
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '}');
    FontUA::next_line(c);
}

void Draw(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;

    // the list (same layout as the Input page's key list)
    s_list.itemBlock.clear();
    s_list.ItemsPreLayout(yw, &s_list.itemBlock, 0, "uvw");
    const bool blink = (SDL_GetTicks() / 400) & 1;
    for (int i = 0; i < s_list.shownEntries; i++)
    {
        const int row = s_list.firstShownEntries + i;
        if ( row >= RowCount() )
            break;
        const bool sel = row == s_list.selectedEntry;
        const int a = RowAction(row);
        if ( row == RowReset() )
            Row(yw, &s_list.itemBlock, s_list.entryWidth, Locale::Text::Advanced(Locale::ADV_PADRESET), std::string(), sel);
        else if ( row == RowBack() )
            Row(yw, &s_list.itemBlock, s_list.entryWidth, Locale::Text::Advanced(Locale::ADV_BACK), std::string(), sel);
        else if ( row == ROW_PRESET )
            Row(yw, &s_list.itemBlock, s_list.entryWidth, PresetLabel(), std::string(), sel);
        else if ( row == ROW_NOSE )
            Row(yw, &s_list.itemBlock, s_list.entryWidth, NoseLabel(), std::string(), sel);
        else if ( row == ROW_SIDE )
            Row(yw, &s_list.itemBlock, s_list.entryWidth, SideLabel(), std::string(), sel);
        else if ( a >= 0 )
        {
            std::string btn = (a == s_capture) ? (blink ? Locale::Text::Dialogs(Locale::DLG_I_UNK) : std::string(" "))
                                               : Label(PadRemap::Active().btn[a]);
            if ( a != s_capture && PadRemap::GetAction(a).kind == PadRemap::KIND_ESC && PadRemap::Active().btn[a] != PadRemap::BTN_START )
                btn += " + " + Label(PadRemap::BTN_START); // Start always opens the menu
            Row(yw, &s_list.itemBlock, s_list.entryWidth, ActionTitle(yw, a), btn, sel);
        }
    }
    s_list.ItemsPostLayout(yw, &s_list.itemBlock, 0, "xyz");
    FontUA::set_end(&s_list.itemBlock);
    GFX::Engine.ProcessDrawSeq(s_list.cmdCommands, &s_list.cmdInclude);

    // the message box under it: prompt / last change / how to use the page
    std::string l1, l2;
    if ( s_capture >= 0 )
    {
        l1 = Locale::Text::Advanced(Locale::ADV_PADPRESS);
        const size_t p = l1.find("%s");
        if ( p != std::string::npos )
            l1.replace(p, 2, ActionTitle(yw, s_capture));
        const uint32_t el = SDL_GetTicks() - s_captureT0;
        l2 = fmt::sprintf("%d s", (int)((kCaptureMs - (el < kCaptureMs ? el : kCaptureMs) + 999) / 1000));
    }
    else
    {
        l1 = s_msg.empty() ? Locale::Text::Advanced(Locale::ADV_PADHINT) : s_msg;
        if ( !NC_STACK_winp::PadConnected() )
            l2 = Locale::Text::Advanced(Locale::ADV_PADNOPAD);
        else if ( !s_msg2.empty() )
            l2 = s_msg2;
        else if ( !s_msg.empty() )
            l2 = Locale::Text::Advanced(Locale::ADV_PADHINT);
        else if ( !NC_STACK_winp::PadName().empty() )
        {
            // under the hint: the connected controller's name
            l2 = Locale::Text::Advanced(Locale::ADV_PAD_NAME);
            const size_t p = l2.find("%s");
            if ( p != std::string::npos )
                l2.replace(p, 2, NC_STACK_winp::PadName());
        }
        else
            l2 = std::string(" ");
    }
    if ( !s_inMission )
    {
        // Options > Input: the page's name above the list, the messages under it, padded down to the
        // bottom of the panel
        ShellPanel::DrawTitle(yw, s_list, Locale::Text::Advanced(Locale::ADV_PADBUTTONS));
        ShellPanel::DrawMessages(yw, s_list, l1, s_msgErr ? 2 : 0, l2, 0, s_pad);
        return;
    }
    // in a mission: the message box under the window, as before
    CmdStream box;
    box.reserve(1024);
    const int bw = s_list.w;
    FontUA::reset_tileset(&box, 0);
    FontUA::set_center_xpos(&box, s_list.x - yw->_screenSize.x / 2);
    FontUA::set_center_ypos(&box, s_list.y + s_list.h + yw->_fontH / 2 - yw->_screenSize.y / 2);
    FontUA::set_yheight(&box, s_list.upperVborder);
    FontUA::store_s8(&box, 'u');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'v');
    FontUA::store_s8(&box, 'w');
    FontUA::next_line(&box);
    // each message wrapped to the box (a long result line, e.g. in Russian at 640x480, is never cut)
    {
        TileMap *font = GFX::Engine.GetTileset(0);
        auto measure = [font](const std::string &t) {
            const int w = GFX::Engine.TextWidth(t);
            return (w >= 0 || !font) ? w : font->GetWidth(t);
        };
        const int room = bw - 4 * yw->_fontBorderW;
        for (const std::string &l : TextWrap::WrapLines(l1, measure, room, 3))
            Row(yw, &box, bw, l, std::string(), false, s_msgErr);
        for (const std::string &l : TextWrap::WrapLines(l2, measure, room, 3))
            Row(yw, &box, bw, l, std::string(), false);
    }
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
