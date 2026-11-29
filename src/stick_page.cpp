#include "stick_page.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <string>
#include <vector>

#include "includes.h"
#include "vr/vr.h"
#include "yw.h"
#include "yw_internal.h"
#include "font.h"
#include "lstvw.h"
#include "log.h"
#include "winp.h"
#include "pad_page.h"
#include "pad_remap.h"
#include "joy_bind.h"
#include "joy_devices.h"
#include "joy_script.h"
#include "shell_panel.h"
#include "system/sound.h"

namespace StickPage
{

static const uint32_t kCaptureMs = 6000;

enum RowKind { R_AXIS, R_OPT, R_BUTTON, R_CLEAR, R_RESET, R_BACK };
enum Opt { OPT_INVERT, OPT_DEADZONE, OPT_CURVE, OPT_LEVER };

struct RowDef
{
    int kind;
    int ax;     // R_AXIS / R_OPT
    int opt;    // R_OPT
    int act;    // R_BUTTON: PadRemap action
};

static std::vector<RowDef> s_rows;
static GuiList s_list;
static bool s_inited = false;
static bool s_open = false;
static int s_capture = -1;         // row waiting for a control, -1 = none
static bool s_clearNext = false;   // "Clear a binding": the next chosen row is cleared
static uint32_t s_captureT0 = 0;
static std::string s_msg, s_msg2;
static bool s_msgErr = false;
static int s_pad = 0;             // blank rows under the messages: the panel reaches the bottom of its band

static void BuildRows()
{
    s_rows.clear();
    for (int ax = 0; ax < JoyBind::AX_COUNT; ax++)
    {
        s_rows.push_back({R_AXIS, ax, 0, -1});
        if ( ax == JoyBind::AX_THROTTLE )
            s_rows.push_back({R_OPT, ax, OPT_LEVER, -1});
        s_rows.push_back({R_OPT, ax, OPT_INVERT, -1});
        s_rows.push_back({R_OPT, ax, OPT_DEADZONE, -1});
        s_rows.push_back({R_OPT, ax, OPT_CURVE, -1});
    }
    for (int a = 0; a < PadRemap::ActionCount(); a++)
        s_rows.push_back({R_BUTTON, -1, 0, a});
    s_rows.push_back({R_CLEAR, -1, 0, -1});
    s_rows.push_back({R_RESET, -1, 0, -1});
    s_rows.push_back({R_BACK, -1, 0, -1});
}

static int RowCount()
{
    return (int)s_rows.size();
}

bool IsOpen()
{
    return s_open;
}

// word n of ADV_STICK_WORDS (English if the language file has fewer)
static std::string Word(int n)
{
    static const char *const en[] = { "Axis", "Button", "Hat", "up", "down", "left", "right", "Yes", "No", "cancelled, unchanged",
                                      "no input within 6 s, unchanged", "cleared", "done", "choose the row to clear" };
    const std::string all = Locale::Text::Advanced(Locale::ADV_STICK_WORDS);
    size_t at = 0;
    for (int i = 0; i < n && at != std::string::npos; i++)
    {
        at = all.find('|', at);
        if ( at != std::string::npos )
            at++;
    }
    if ( at != std::string::npos && at <= all.size() )
    {
        const size_t e = all.find('|', at);
        const std::string w = all.substr(at, e == std::string::npos ? std::string::npos : e - at);
        if ( !w.empty() )
            return w;
    }
    return (n >= 0 && n < (int)(sizeof(en) / sizeof(en[0]))) ? en[n] : "?";
}
enum { W_AXIS, W_BUTTON, W_HAT, W_UP, W_DOWN, W_LEFT, W_RIGHT, W_YES, W_NO, W_CANCELLED, W_TIMEOUT, W_CLEARED, W_DONE, W_CHOOSECLEAR };

static std::string Fill(const std::string &fmt, const std::string &v)
{
    std::string r = fmt;
    const size_t p = r.find("%s");
    if ( p != std::string::npos )
        r.replace(p, 2, v);
    return r;
}

static std::string AxisTitle(int ax)
{
    static const int ids[JoyBind::AX_COUNT] = { Locale::ADV_STICK_AX_STEER, Locale::ADV_STICK_AX_PITCH, Locale::ADV_STICK_AX_THROTTLE,
                                                Locale::ADV_STICK_AX_RUDDER, Locale::ADV_STICK_AX_GUNY, Locale::ADV_STICK_AX_GUNX };
    return Locale::Text::Advanced(ids[ax]);
}

static std::string RowTitle(NC_STACK_ypaworld *yw, int row)
{
    const RowDef &r = s_rows[row];
    switch ( r.kind )
    {
    case R_AXIS:   return AxisTitle(r.ax);
    case R_OPT:
        switch ( r.opt )
        {
        case OPT_INVERT:   return "   " + Locale::Text::Advanced(Locale::ADV_STICK_INVERT);
        case OPT_DEADZONE: return "   " + Locale::Text::Advanced(Locale::ADV_STICK_DEADZONE);
        case OPT_CURVE:    return "   " + Locale::Text::Advanced(Locale::ADV_STICK_RESPONSE);
        default:           return "   " + Locale::Text::Advanced(Locale::ADV_STICK_LEVER);
        }
    case R_BUTTON: return PadPage::ActionTitle(yw, r.act);
    case R_CLEAR:  return Locale::Text::Advanced(Locale::ADV_STICK_CLEAR);
    case R_RESET:  return Locale::Text::Advanced(Locale::ADV_PADRESET);
    default:       return Locale::Text::Advanced(Locale::ADV_BACK);
    }
}

static std::string ShortName(const std::string &n)
{
    return n.size() > 20 ? n.substr(0, 19) + "." : n;
}

static std::string ControlName(const JoyBind::Source &s)
{
    switch ( s.type )
    {
    case JoyBind::SRC_AXIS:   return Word(W_AXIS) + " " + std::to_string(s.index + 1);
    case JoyBind::SRC_BUTTON: return Word(W_BUTTON) + " " + std::to_string(s.index + 1);
    case JoyBind::SRC_HAT:
    {
        const int w = s.dir == JoyBind::HAT_UP ? W_UP : s.dir == JoyBind::HAT_DOWN ? W_DOWN : s.dir == JoyBind::HAT_LEFT ? W_LEFT : W_RIGHT;
        return Word(W_HAT) + " " + std::to_string(s.index + 1) + " " + Word(w);
    }
    default:                  return "-";
    }
}

// the first connected device that binds this row's action (-1 none)
static int FirstDevice(const RowDef &r)
{
    for (int i = 0; i < JoyDevices::Count(); i++)
    {
        const JoyBind::DeviceBinds &b = JoyDevices::Binds(JoyDevices::Get(i).key);
        if ( r.kind == R_BUTTON ? b.button[r.act].type != JoyBind::SRC_NONE : b.axis[r.ax].src.type != JoyBind::SRC_NONE )
            return i;
    }
    return -1;
}

static std::string RowValue(int row)
{
    const RowDef &r = s_rows[row];
    if ( r.kind == R_CLEAR || r.kind == R_RESET || r.kind == R_BACK )
        return std::string();
    const int d = FirstDevice(r);
    if ( r.kind == R_BUTTON || r.kind == R_AXIS )
    {
        if ( d < 0 )
            return "-";
        const JoyDevices::Device &dev = JoyDevices::Get(d);
        const JoyBind::DeviceBinds &b = JoyDevices::Binds(dev.key);
        std::string v = ShortName(dev.name) + ": " + ControlName(r.kind == R_BUTTON ? b.button[r.act] : b.axis[r.ax].src);
        int more = 0;
        for (int i = d + 1; i < JoyDevices::Count(); i++)
        {
            const JoyBind::DeviceBinds &o = JoyDevices::Binds(JoyDevices::Get(i).key);
            if ( r.kind == R_BUTTON ? o.button[r.act].type != JoyBind::SRC_NONE : o.axis[r.ax].src.type != JoyBind::SRC_NONE )
                more++;
        }
        if ( more )
            v += " +" + std::to_string(more);
        if ( r.kind == R_AXIS )
        {
            // the live value after invert / dead zone / response: what the game gets
            const JoyBind::AxisBind &ab = b.axis[r.ax];
            const int raw = ab.src.index < (int)dev.state.axes.size() ? dev.state.axes[ab.src.index] : 0;
            const bool lever = r.ax == JoyBind::AX_THROTTLE && ab.throttle;
            const float val = lever ? JoyBind::ThrottleValue(raw, ab) : JoyBind::CenteredValue(raw, ab);
            v += fmt::sprintf("  %+d%%", (int)lroundf(val * 100.0f));
        }
        return v;
    }
    // options: the first binding's value; "-" when nothing binds the axis
    if ( d < 0 )
        return "-";
    const JoyBind::AxisBind &ab = JoyDevices::Binds(JoyDevices::Get(d).key).axis[r.ax];
    switch ( r.opt )
    {
    case OPT_INVERT:   return Word(ab.invert ? W_YES : W_NO);
    case OPT_DEADZONE: return std::to_string(ab.deadZone) + " %";
    case OPT_CURVE:    return Locale::Text::Advanced(ab.curve == JoyBind::CURVE_SOFT ? Locale::ADV_STICK_SOFT
                                                     : ab.curve == JoyBind::CURVE_GENTLE ? Locale::ADV_STICK_GENTLE : Locale::ADV_STICK_LINEAR);
    default:           return Word(ab.throttle ? W_YES : W_NO);
    }
}

static void SetMsg(const std::string &m, bool err = false, const std::string &m2 = std::string())
{
    s_msg = m;
    s_msg2 = m2;
    s_msgErr = err;
    const std::string all = m2.empty() ? m : m + "  " + m2;
    ypa_log_out("stick and throttle: %s\n", all.c_str());
    fprintf(stderr, "stick and throttle: %s\n", all.c_str());
}

static void LogDevices()
{
    for (int i = 0; i < JoyDevices::Count(); i++)
        fprintf(stderr, "stick and throttle: device %d \"%s\" key %s axes %d buttons %d hats %d\n", i + 1, JoyDevices::Get(i).name.c_str(),
                JoyDevices::Get(i).key.c_str(), JoyDevices::Get(i).axes, JoyDevices::Get(i).buttons, JoyDevices::Get(i).hats);
}

void Open(NC_STACK_ypaworld *yw)
{
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return; // VR has its own controls
#endif
    if ( s_open || !NC_STACK_winp::SticksOn() )
        return;
    BuildRows();

    if ( s_inited )
        s_list.Free();

    GuiList::tInit args;
    // no window title bar (src/shell_panel.h): the page's name goes in a box of its own above the list
    args.resizeable = false;
    args.numEntries = RowCount();
    const int shown = ShellPanel::ShownRows(yw, 2, 14);
    args.shownEntries = shown;
    args.maxShownEntries = shown;
    args.minShownEntries = shown;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = yw->_screenSize.x * 0.76;
    args.minEntryWidth = args.entryWidth;
    args.maxEntryWidth = args.entryWidth;
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;
    args.withHelp = false;
    if ( !s_list.Init(yw, args) )
    {
        ypa_log_out("stick and throttle: unable to create the page\n");
        return;
    }
    s_inited = true;
    s_pad = ShellPanel::Place(yw, s_list, 2);   // one panel over the Input page, from 18 % to 90.5 % of the height

    yw->GuiWinOpen(&s_list);
    s_open = true;
    s_capture = -1;
    s_clearNext = false;
    s_msg.clear();
    s_msg2.clear();
    s_msgErr = false;
    NC_STACK_winp::SetStickPage(true);
    JoyScript::PageOpened(); // dev aid UA_JOY_SCRIPT (inert unless set)
    ypa_log_out("stick and throttle: page opened, %d device(s)\n", JoyDevices::Count());
    fprintf(stderr, "stick and throttle: page opened, %d device(s) connected\n", JoyDevices::Count());
    LogDevices();
}

void Close(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;
    yw->GuiWinClose(&s_list);
    s_open = false;
    s_capture = -1;
    NC_STACK_winp::SetStickPage(false);
    const bool ok = JoyDevices::Save();
    ypa_log_out("stick and throttle bindings saved (%s): %s\n", JoyDevices::FilePath().c_str(), ok ? "ok" : "FAILED");
    fprintf(stderr, "stick and throttle: page closed, joystick.txt %s\n", ok ? "saved (or unchanged)" : "NOT saved");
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

// clear the row's action on every connected device (a missing device keeps its own)
static void ClearRow(NC_STACK_ypaworld *yw, int row)
{
    const RowDef &r = s_rows[row];
    if ( r.kind != R_AXIS && r.kind != R_BUTTON )
        return;
    bool changed = false;
    for (int i = 0; i < JoyDevices::Count(); i++)
    {
        const std::string key = JoyDevices::Get(i).key;
        JoyBind::DeviceBinds &b = JoyDevices::Binds(key);
        if ( (r.kind == R_AXIS ? JoyBind::BindAxis(b, r.ax, JoyBind::Source()) : JoyBind::BindButton(b, r.act, JoyBind::Source())).changed )
        {
            changed = true;
            JoyDevices::Changed(key);
        }
    }
    SetMsg(RowTitle(yw, row) + ": " + (changed ? Word(W_CLEARED) : std::string("-")));
}

static void CycleOption(NC_STACK_ypaworld *yw, int row)
{
    const RowDef &r = s_rows[row];
    const int first = FirstDevice(r);
    if ( first < 0 )
        return;
    const JoyBind::AxisBind cur = JoyDevices::Binds(JoyDevices::Get(first).key).axis[r.ax];
    for (int i = 0; i < JoyDevices::Count(); i++)
    {
        JoyBind::AxisBind &ab = JoyDevices::Binds(JoyDevices::Get(i).key).axis[r.ax];
        if ( ab.src.type == JoyBind::SRC_NONE )
            continue;
        switch ( r.opt )
        {
        case OPT_INVERT: ab.invert = !cur.invert; break;
        case OPT_DEADZONE:
        {
            int next = JoyBind::kDeadZoneSteps[0];
            for (int k = 0; k < JoyBind::kDeadZoneStepCount; k++)
                if ( JoyBind::kDeadZoneSteps[k] > cur.deadZone )
                {
                    next = JoyBind::kDeadZoneSteps[k];
                    break;
                }
            ab.deadZone = next;
            break;
        }
        case OPT_CURVE: ab.curve = (cur.curve + 1) % JoyBind::CURVE_COUNT; break;
        default:        ab.throttle = !cur.throttle; break;
        }
        JoyDevices::Changed(JoyDevices::Get(i).key);
    }
    SetMsg(AxisTitle(r.ax) + " - " + RowTitle(yw, row).substr(3) + ": " + RowValue(row));
}

static void Choose(NC_STACK_ypaworld *yw, int row)
{
    if ( yw->_GameShell )
        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    const RowDef &r = s_rows[row];
    if ( r.kind == R_BACK )
    {
        Close(yw);
        return;
    }
    if ( r.kind == R_CLEAR )
    {
        s_clearNext = true;
        SetMsg(Word(W_CHOOSECLEAR));
        return;
    }
    if ( s_clearNext )
    {
        s_clearNext = false;
        ClearRow(yw, row);
        return;
    }
    if ( r.kind == R_RESET )
    {
        for (int i = 0; i < JoyDevices::Count(); i++)
        {
            JoyDevices::Changed(JoyDevices::Get(i).key);
            JoyDevices::ResetToDefaults(JoyDevices::Get(i).key);
        }
        SetMsg(Locale::Text::Advanced(Locale::ADV_PADRESET) + ": " + Word(W_DONE));
        return;
    }
    if ( r.kind == R_OPT )
    {
        CycleOption(yw, row);
        return;
    }
    s_capture = row;
    s_captureT0 = SDL_GetTicks();
    JoyDevices::CaptureStart();
    fprintf(stderr, "stick and throttle: waiting for %s for %s\n", r.kind == R_AXIS ? "an axis" : "a button / hat",
            r.kind == R_AXIS ? JoyBind::AxisKey(r.ax) : PadRemap::GetAction(r.act).key);
}

static void Captured(NC_STACK_ypaworld *yw, int dev, const JoyBind::Source &src)
{
    const int row = s_capture;
    s_capture = -1;
    const RowDef &r = s_rows[row];
    const JoyDevices::Device &d = JoyDevices::Get(dev);
    JoyBind::DeviceBinds &b = JoyDevices::Binds(d.key);
    const JoyBind::BindResult res = r.kind == R_AXIS ? JoyBind::BindAxis(b, r.ax, src) : JoyBind::BindButton(b, r.act, src);
    JoyDevices::Changed(d.key);
    // one control per action among the connected devices
    for (int i = 0; i < JoyDevices::Count(); i++)
    {
        if ( i == dev )
            continue;
        const std::string key = JoyDevices::Get(i).key;
        JoyBind::DeviceBinds &o = JoyDevices::Binds(key);
        if ( (r.kind == R_AXIS ? JoyBind::BindAxis(o, r.ax, JoyBind::Source()) : JoyBind::BindButton(o, r.act, JoyBind::Source())).changed )
            JoyDevices::Changed(key);
    }
    std::string m = RowTitle(yw, row) + ": " + ShortName(d.name) + ": " + ControlName(src), m2;
    if ( res.other >= 0 )
        m2 = Fill(Locale::Text::Advanced(Locale::ADV_STICK_TAKEN), r.kind == R_AXIS ? AxisTitle(res.other) : PadPage::ActionTitle(yw, res.other));
    SetMsg(m, res.other >= 0, m2);
    fprintf(stderr, "stick and throttle: bound %s = %s on %s%s%s\n", r.kind == R_AXIS ? JoyBind::AxisKey(r.ax) : PadRemap::GetAction(r.act).key,
            JoyBind::SourceName(src).c_str(), d.key.c_str(), res.other >= 0 ? ", taken from " : "",
            res.other >= 0 ? (r.kind == R_AXIS ? JoyBind::AxisKey(res.other) : PadRemap::GetAction(res.other).key) : "");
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

    const int key = inpt->KbdLastHit;
    if ( s_capture >= 0 )
    {
        const RowDef &r = s_rows[s_capture];
        int dev = -1;
        JoyBind::Source src;
        if ( key == Input::KC_ESCAPE )
        {
            s_capture = -1;
            SetMsg(Word(W_CANCELLED));
        }
        else if ( key == Input::KC_BACKSPACE || key == Input::KC_DELETE )
        {
            const int row = s_capture;
            s_capture = -1;
            ClearRow(yw, row);
        }
        else if ( SDL_GetTicks() - s_captureT0 >= kCaptureMs )
        {
            s_capture = -1;
            SetMsg(Word(W_TIMEOUT));
        }
        else if ( r.kind == R_AXIS )
        {
            int axis;
            if ( JoyDevices::CaptureAxis(&dev, &axis) )
                Captured(yw, dev, JoyBind::Source{JoyBind::SRC_AXIS, axis, 0});
        }
        else if ( JoyDevices::CaptureControl(&dev, &src) )   // a new press only (held switches ignored)
            Captured(yw, dev, src);
    }
    else
    {
        if ( key == Input::KC_RETURN || key == Input::KC_NUMENTER || key == Input::KC_SPACE )
            Choose(yw, s_list.selectedEntry);
        else if ( key == Input::KC_ESCAPE )
        {
            if ( s_clearNext )
            {
                s_clearNext = false;
                SetMsg(Word(W_CANCELLED));
            }
            else
                Close(yw);
        }
        else if ( key == Input::KC_BACKSPACE || key == Input::KC_DELETE )
            ClearRow(yw, s_list.selectedEntry);

        if ( s_open )
        {
            s_list.InputHandle(yw, inpt);
            if ( s_list.listFlags & GuiList::GLIST_FLAG_SEL_DONE )
                Choose(yw, s_list.selectedEntry);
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
    const int lw = right.empty() ? w : (int)(w * 0.52);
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

    s_list.itemBlock.clear();
    s_list.ItemsPreLayout(yw, &s_list.itemBlock, 0, "uvw");
    const bool blink = (SDL_GetTicks() / 400) & 1;
    for (int i = 0; i < s_list.shownEntries; i++)
    {
        const int row = s_list.firstShownEntries + i;
        if ( row >= RowCount() )
            break;
        const bool sel = row == s_list.selectedEntry;
        std::string val = (row == s_capture) ? (blink ? Locale::Text::Dialogs(Locale::DLG_I_UNK) : std::string(" ")) : RowValue(row);
        Row(yw, &s_list.itemBlock, s_list.entryWidth, RowTitle(yw, row), val, sel);
    }
    s_list.ItemsPostLayout(yw, &s_list.itemBlock, 0, "xyz");
    FontUA::set_end(&s_list.itemBlock);
    GFX::Engine.ProcessDrawSeq(s_list.cmdCommands, &s_list.cmdInclude);

    std::string l1, l2;
    if ( s_capture >= 0 )
    {
        const RowDef &r = s_rows[s_capture];
        l1 = Fill(Locale::Text::Advanced(r.kind == R_AXIS ? Locale::ADV_STICK_MOVE : Locale::ADV_STICK_PRESS), RowTitle(yw, s_capture));
        const uint32_t el = SDL_GetTicks() - s_captureT0;
        l2 = fmt::sprintf("%d s", (int)((kCaptureMs - (el < kCaptureMs ? el : kCaptureMs) + 999) / 1000));
    }
    else
    {
        l1 = s_msg.empty() ? Locale::Text::Advanced(Locale::ADV_STICK_HINT) : s_msg;
        if ( !s_msg2.empty() )
            l2 = s_msg2;
        else if ( !JoyDevices::Count() )
            l2 = Locale::Text::Advanced(Locale::ADV_STICK_NONE);
        else
        {
            std::string names;
            for (int i = 0; i < JoyDevices::Count(); i++)
                names += (i ? ", " : "") + ShortName(JoyDevices::Get(i).name);
            l2 = Fill(Locale::Text::Advanced(Locale::ADV_STICK_CONNECTED), names);
        }
    }
    // the page's name above the list, the messages under it, padded down to the bottom of the panel
    ShellPanel::DrawTitle(yw, s_list, Locale::Text::Advanced(Locale::ADV_STICK_TITLE));
    ShellPanel::DrawMessages(yw, s_list, l1, s_msgErr ? 2 : 0, l2, (s_msgErr && s_capture < 0 && !s_msg2.empty()) ? 2 : 0, s_pad);
}

}
