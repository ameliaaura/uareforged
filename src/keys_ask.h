#ifndef KEYS_ASK_H_INCLUDED
#define KEYS_ASK_H_INCLUDED

// The keys question on the title screen: a new player is asked once, right after the look choice (and the
// first-start benchmark), whether to play with the 1998 keys or the modern WASD layout. The box says what the
// modern layout changes, worked out from the layout tables (src/key_layout.h) and the player's own key names,
// never typed by hand. Choosing MODERN is the Input page's WASD switch; choosing 1998 (also Enter / Esc) changes
// nothing. The answer is kept in the profile's own keysask.txt (src/keys_answer.h).
//
// Who is asked is decided from the profile itself, never from a launcher flag or another feature's file:
//   - no progress in it: no won mission, no statistic or play time, no mission save (the downloaded game's own
//     profile has none; a player's old profile has);
//   - no progress in any other profile either (a new profile made by a returning player is not asked);
//   - its keys are the untouched 1998 factory keys, every one, and the Send Feedback key is its default (F12);
//   - not imported (Import saves writes "keys = imported"), not answered before;
//   - Training Mission 1 not won, desktop (not VR / the Quest), not multiplayer, not a scripted run;
//   - the switch to WASD needs no KEEP MINE / REPLACE question.
// UA_KEYS_ASK=0 turns the question off.
//
// Header only, no game headers (tests/keys_ask_test.cpp).

#include <cstdlib>
#include <cstring>
#include <cctype>
#include <functional>
#include <string>
#include <vector>

#include "ally_keys.h"
#include "coop_ping.h"
#include "key_layout.h"
#include "keys_answer.h"
#include "text_wrap.h"

namespace KeysAsk
{
// the switch: UA_KEYS_ASK=0 (or "off" / "no") turns the question off
inline bool Off(const char *env)
{
    return env && (!strcmp(env, "0") || !strcmp(env, "off") || !strcmp(env, "no"));
}

// keys of actions the 1998 file does not have, at their defaults (the Send Feedback key, hotkey 47 = F12; the ally's
// keys, hotkeys 48..51 = 6, 7, 8, T: src/ally_keys.h; the co-op ping, hotkey 52 = 9: src/coop_ping.h)
inline const std::vector<KeyLayout::Binding> &PortDefaults()
{
    static const std::vector<KeyLayout::Binding> d = {
        {KeyLayout::BIND_HOTKEY, 47, "", "f12"},
        {KeyLayout::BIND_HOTKEY, AllyKeys::HotkeyId(AllyKeys::HELP), "", AllyKeys::DefaultKeyName(AllyKeys::HELP)},
        {KeyLayout::BIND_HOTKEY, AllyKeys::HotkeyId(AllyKeys::ATTACK), "", AllyKeys::DefaultKeyName(AllyKeys::ATTACK)},
        {KeyLayout::BIND_HOTKEY, AllyKeys::HotkeyId(AllyKeys::HOLD), "", AllyKeys::DefaultKeyName(AllyKeys::HOLD)},
        {KeyLayout::BIND_HOTKEY, AllyKeys::HotkeyId(AllyKeys::TALK), "", AllyKeys::DefaultKeyName(AllyKeys::TALK)},
        {KeyLayout::BIND_HOTKEY, CoopPing::kHotkeyId, "", CoopPing::DefaultKeyName()}};
    return d;
}

// the profile's keys are the untouched factory keys: every key input.def sets is the same, and every other action
// the profile has is at its default (an action input.def leaves without a key may have no slot at all)
inline bool Untouched(const std::vector<KeyLayout::Binding> &keys)
{
    auto find = [&keys](int type, int slot) -> const KeyLayout::Binding * {
        for (const KeyLayout::Binding &x : keys)
            if ( x.type == type && x.slot == slot )
                return &x;
        return nullptr;
    };
    auto same = [](const KeyLayout::Binding *k, const KeyLayout::Binding &f) {
        if ( !k )
            return f.pos.empty() && f.neg.empty();
        return k->pos == f.pos && (f.type != KeyLayout::BIND_SLIDER || k->neg == f.neg);
    };
    for (const KeyLayout::Binding &f : KeyLayout::Factory1998())
        if ( !same(find(f.type, f.slot), f) )
            return false;
    for (const KeyLayout::Binding &k : keys)
    {
        bool known = false;
        for (const KeyLayout::Binding &f : KeyLayout::Factory1998())
            known = known || (f.type == k.type && f.slot == k.slot);
        if ( known )
            continue;
        const KeyLayout::Binding *def = nullptr;
        for (const KeyLayout::Binding &d : PortDefaults())
            if ( d.type == k.type && d.slot == k.slot )
                def = &d;
        if ( def ? !same(&k, *def) : (!k.pos.empty() || !k.neg.empty()) )
            return false;   // the player's own key for an action of the port (or a key the defaults do not know)
    }
    return true;
}

// Mission saves that are a player's progress: any saved game (.sgm), any won-level file (.fin) and any restart file
// (<level>.rst) except the one the first-start benchmark leaves behind (every mission start writes its level's .rst;
// the benchmark adds no play time, so a player who really played that level still has progress in the statistics).
inline bool SavesAreProgress(const std::vector<std::string> &files, int benchLevel)
{
    auto ends = [](const std::string &n, const char *e) {
        const size_t l = strlen(e);
        if ( n.size() <= l )
            return false;
        for (size_t i = 0; i < l; i++)
            if ( tolower((unsigned char)n[n.size() - l + i]) != e[i] )
                return false;
        return true;
    };
    for (const std::string &n : files)
    {
        if ( ends(n, ".sgm") || ends(n, ".fin") )
            return true;
        if ( ends(n, ".rst") )
        {
            const std::string num = n.substr(0, n.size() - 4);
            bool digits = !num.empty();
            for (char c : num)
                digits = digits && c >= '0' && c <= '9';
            if ( !(digits && benchLevel > 0 && atoi(num.c_str()) == benchLevel) )
                return true;
        }
    }
    return false;
}

struct Facts
{
    bool desktop = true;            // not VR, not the Quest
    bool netGame = false;           // multiplayer
    bool scripted = false;          // a test harness run (env dev aids) unless forced
    bool hasProgress = false;       // won missions, statistics or play time in this profile, or SavesAreProgress
    bool otherProfileProgress = false; // mission saves in another profile
    bool training1Won = false;
    KeysAnswer::Value answer = KeysAnswer::NONE; // keysask.txt
    std::vector<KeyLayout::Binding> keys;        // the profile's keys now
    const char *env = nullptr;      // UA_KEYS_ASK
};

// why not (for the log); "" = due
inline const char *WhyNot(const Facts &f)
{
    if ( Off(f.env) ) return "switched off";
    if ( !f.desktop ) return "not desktop";
    if ( f.netGame ) return "multiplayer";
    if ( f.scripted ) return "scripted run";
    if ( f.answer == KeysAnswer::IMPORTED ) return "imported profile";
    if ( KeysAnswer::IsAnswer(f.answer) ) return "answered before";
    // "pending": this profile was found to be a true new player's and not answered yet: progress made since (a
    // mission started before the first-start benchmark) does not cancel the question
    const bool pending = f.answer == KeysAnswer::PENDING;
    if ( !pending && f.hasProgress ) return "progress in the profile";
    if ( !pending && f.otherProfileProgress ) return "progress in another profile";
    if ( !pending && f.training1Won ) return "Training Mission 1 won";
    if ( !Untouched(f.keys) ) return "keys of the player's own";
    if ( !KeyLayout::PlanSwitch(f.keys, KeyLayout::LAYOUT_WASD).conflicts.empty() ) return "the switch would need a question";
    return "";
}

inline bool Due(const Facts &f)
{
    return !*WhyNot(f);
}

// What is written after the answer. MODERN is recorded only when the profile with the new keys was saved: if that
// save failed, the 1998 keys are still on disk and the question must come again (nothing is recorded); the keys
// are the new ones for this run. 1998 is recorded at once (nothing to save).
inline bool RecordAnswer(bool modern, bool profileSaved)
{
    return !modern || profileSaved;
}

// ---- what the box says
// name(keyName) = the label the game shows for an engine key name ("q" -> "Q", "num0" -> "Num 0", AZERTY "a" -> "Q");
// title(type, slot) = the Input page's name of that action ("SQUADRON MANAGER")
struct Move
{
    int type;
    int slot;
    std::string action;   // the Input page's name
    std::string was, now; // "S" -> "Q"; a slider: "Z/A" -> "S/W" (negative / positive, as the Input page shows it)
};

// the driving / steering sliders the "W A S D drive and fly" line covers (ground units turn / move, aircraft turn)
inline bool DrivingSlider(int type, int slot)
{
    return type == KeyLayout::BIND_SLIDER && (slot == 3 || slot == 4 || slot == 0);
}

// "W A S D" in the player's own key names (forward, left, back, right of the WASD layout)
inline std::string DriveKeys(const std::function<std::string(const std::string &)> &name)
{
    const char *fwd = "", *left = "", *back = "", *right = "";
    for (const KeyLayout::Half &h : KeyLayout::Halves())
        if ( h.type == KeyLayout::BIND_SLIDER && h.slot == 4 )
            (h.neg ? back : fwd) = h.keyWasd;
        else if ( h.type == KeyLayout::BIND_SLIDER && h.slot == 3 )
            (h.neg ? left : right) = h.keyWasd;
    return name(fwd) + " " + name(left) + " " + name(back) + " " + name(right);
}

// The Input page's KEYS confirmation ("Use the WASD keys (W A S D drive and fly)?", and its translations)
// names the four driving keys as "W A S D": put the player's own names there (DriveKeys: Z Q S D on AZERTY),
// the same names the first-start question shows. A text without "W A S D" (a fan catalogue) stays as it is.
inline std::string WithDriveKeys(const std::string &text, const std::string &keys)
{
    static const std::string kWasd = "W A S D";
    const size_t p = text.find(kWasd);
    if ( p == std::string::npos || keys.empty() )
        return text;
    return text.substr(0, p) + keys + text.substr(p + kWasd.size());
}

// every other action the WASD switch moves, old keys -> new keys, most used first (Squadron Manager, add a
// vehicle, aircraft speed, gun height, brake; anything else the tables add later comes after them)
inline std::vector<Move> Moves(const std::vector<KeyLayout::Binding> &keys,
                               const std::function<std::string(const std::string &)> &name,
                               const std::function<std::string(int, int)> &title)
{
    const KeyLayout::Plan plan = KeyLayout::PlanSwitch(keys, KeyLayout::LAYOUT_WASD);
    std::vector<KeyLayout::Binding> after = keys;
    KeyLayout::ApplyPlan(after, plan, {});
    auto find = [](const std::vector<KeyLayout::Binding> &b, int type, int slot) -> const KeyLayout::Binding * {
        for (const KeyLayout::Binding &x : b)
            if ( x.type == type && x.slot == slot )
                return &x;
        return nullptr;
    };
    auto text = [&name](const KeyLayout::Binding *b) {
        if ( !b )
            return std::string("-");
        auto one = [&name](const std::string &k) { return k.empty() ? std::string("-") : name(k); };
        return b->type == KeyLayout::BIND_SLIDER ? one(b->neg) + "/" + one(b->pos) : one(b->pos);
    };
    std::vector<Move> out;
    for (const KeyLayout::Change &c : plan.changes)
    {
        if ( DrivingSlider(c.type, c.slot) )
            continue;
        bool dup = false;
        for (const Move &m : out)
            dup = dup || (m.type == c.type && m.slot == c.slot);
        if ( dup )
            continue;
        out.push_back({c.type, c.slot, title(c.type, c.slot), text(find(keys, c.type, c.slot)), text(find(after, c.type, c.slot))});
    }
    auto rank = [](const Move &m) {
        if ( m.type == KeyLayout::BIND_HOTKEY && m.slot == 9 ) return 0;
        if ( m.type == KeyLayout::BIND_HOTKEY && m.slot == 3 ) return 1;
        if ( m.type == KeyLayout::BIND_SLIDER && m.slot == 2 ) return 2;
        if ( m.type == KeyLayout::BIND_SLIDER && m.slot == 5 ) return 3;
        if ( m.type == KeyLayout::BIND_BUTTON && m.slot == 3 ) return 4;
        return 5;
    };
    for (size_t i = 1; i < out.size(); i++)                  // stable insertion sort by rank
        for (size_t j = i; j > 0 && rank(out[j]) < rank(out[j - 1]); j--)
            std::swap(out[j], out[j - 1]);
    return out;
}

// The pending marker is written when the profile is first found due (no marker yet).
inline bool MarkPending(const Facts &f)
{
    return f.answer == KeysAnswer::NONE && Due(f);
}

// The box's texts, already translated; "%s" is filled:
//   title "Which keys do you want to play with?", line1998 "1998: the arrow keys drive and fly.",
//   lineModern "MODERN: %s drive and fly. These keys move:", item "%s: %s (was %s)",
//   later "Change it any time: Input > KEYS.",
//   shortModern "MODERN: %s drive and fly; some 1998 keys move. Full list: Input > KEYS." (the short form)
struct Texts
{
    std::string title, line1998, lineModern, item, later, shortModern;
};

inline std::string Fill(std::string s, const std::string &a, const std::string &b = std::string(), const std::string &c = std::string())
{
    const std::string v[3] = {a, b, c};
    size_t at = 0;
    for (int i = 0; i < 3; i++)
    {
        at = s.find("%s", at);
        if ( at == std::string::npos )
            break;
        s.replace(at, 2, v[i]);
        at += v[i].size();
    }
    return s;
}

struct Layout
{
    std::vector<std::string> rows;  // top to bottom, each at most `room` wide in the measured font
    bool wrapped = false;           // a text went on into the next row
    bool dropped1998 = false;       // the "1998: ..." row was left out to make room (the button says it)
    bool fits = true;               // every row fits and every move is on the box
    bool compact = false;           // the short form (the full list did not fit): question, 1998, the short modern row
};

// The rows: every text in the order above, each one split between words over as many rows as it needs to fit
// `room` (measure = its width in pixels in the font the box draws). Every move is always on the box. When there are
// more than `maxRows` rows, the "1998: ..." row is left out first (the left button says the same). `fits` = false
// only when even that is too long or a single word is wider than the box (then the rows are as they are).
inline Layout Rows(const Texts &t, const std::string &driveKeys, const std::vector<Move> &moves,
                   const std::function<int(const std::string &)> &measure, int room, size_t maxRows)
{
    std::vector<std::string> texts;
    texts.push_back(t.title);
    texts.push_back(t.line1998);
    texts.push_back(Fill(t.lineModern, driveKeys));
    for (const Move &m : moves)
        texts.push_back(Fill(t.item, m.action, m.now, m.was));
    texts.push_back(t.later);
    auto build = [&](bool with1998, Layout *out) {
        out->rows.clear();
        out->wrapped = false;
        bool wide = false;
        for (size_t i = 0; i < texts.size(); i++)
        {
            if ( i == 1 && !with1998 )
                continue;
            const std::vector<std::string> w = TextWrap::WrapLines(texts[i], measure, room, (int)maxRows);
            out->wrapped = out->wrapped || w.size() > 1;
            for (const std::string &r : w)
            {
                wide = wide || measure(r) > room;
                out->rows.push_back(r);
            }
        }
        return !wide && out->rows.size() <= maxRows;
    };
    Layout l;
    if ( build(true, &l) )
        return l;
    l.dropped1998 = true;
    if ( build(false, &l) )
        return l;
    // the short form, which always leaves the buttons on the screen: the question, the 1998 row and one short modern
    // row, each split over at most 6 rows (3 x 6 = 18 rows, under kMaxRows; a single word wider than the box is cut by
    // the renderer: fits = false)
    l = Layout();
    l.compact = true;
    l.dropped1998 = false;
    bool wide = false;
    for (const std::string &t2 : {t.title, t.line1998, Fill(t.shortModern, driveKeys)})
        for (const std::string &r : TextWrap::WrapLines(t2, measure, room, 6))
        {
            l.wrapped = l.wrapped || measure(t2) > room;
            wide = wide || measure(r) > room;
            l.rows.push_back(r);
        }
    while ( l.rows.size() > maxRows )   // never with kMaxRows (18 rows at most); the buttons stay on the screen
        l.rows.pop_back();
    l.fits = !wide;
    return l;
}

// ---- where the rows go (fractions of the shell's screen size; the 1998 confirm box: caption rows at 0.4375 and
// 0.46875, buttons at 0.53125, the panel from 0.3854 to 0.6042). The rows start under the title logo and go down
// one caption row each; the buttons come one row after the last; the panel closes under them as the 1998 box does.
// With 9 rows the last two rows and the buttons are exactly where the 1998 box has them.
const float kRowStep = 0.03125f;
const float kFirstRow = 0.4375f - 7 * kRowStep;     // 0.21875
const float kPanelAbove = 0.4375f - 0.3854166666666667f;
const float kPanelBelow = 0.3854166666666667f + 0.21875f - 0.53125f;
const size_t kMaxRows = 19;                          // buttons at 0.84375, the panel ends at 0.9167

inline float RowY(size_t i) { return kFirstRow + kRowStep * (float)i; }
inline float ButtonY(size_t rows) { return kFirstRow + kRowStep * (float)(rows + 1); }
inline float PanelTop() { return kFirstRow - kPanelAbove; }
inline float PanelBottom(size_t rows) { return ButtonY(rows) + kPanelBelow; }
}

#endif
