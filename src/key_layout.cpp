#include "key_layout.h"

#include <cctype>
#include <cstdlib>
#include <map>
#include <sstream>

namespace KeyLayout
{

// Slot numbers are input.def's:
//   slider 0 aircraft left/right, 1 aircraft nose down/up, 2 aircraft decelerate/accelerate,
//   3 ground unit left/right, 4 ground unit back/forward, 5 ground unit gun down/up;
//   button 3 brake; hotkey 3 add vehicle to current squad, hotkey 9 squadron manager.
// Kept the same in both: aircraft nose on the Up / Down arrows (and the mouse), Fire on
// Space, machine gun on X, missile camera on Tab, waypoints on Shift, every other hotkey.
static const std::vector<Half> s_halves = {
    { BIND_SLIDER, 3, true,  "left",  "a" },    // ground unit: turn left
    { BIND_SLIDER, 3, false, "right", "d" },    //              turn right
    { BIND_SLIDER, 4, true,  "down",  "s" },    //              back
    { BIND_SLIDER, 4, false, "up",    "w" },    //              forward
    { BIND_SLIDER, 0, true,  "left",  "a" },    // aircraft: turn left
    { BIND_SLIDER, 0, false, "right", "d" },    //           turn right
    { BIND_SLIDER, 2, true,  "z",     "s" },    //           slow down
    { BIND_SLIDER, 2, false, "a",     "w" },    //           speed up
    { BIND_SLIDER, 5, true,  "z",     "f" },    // ground unit gun: down
    { BIND_SLIDER, 5, false, "a",     "r" },    //                  up
    { BIND_BUTTON, 3, false, "num0",  "ctrl" }, // brake (laptops have no number pad)
    { BIND_HOTKEY, 3, false, "a",     "e" },    // add vehicle to current squad
    { BIND_HOTKEY, 9, false, "s",     "q" },    // squadron manager
};

const std::vector<Half> &Halves()
{
    return s_halves;
}

const char *KeyOf(const Half &h, Layout l)
{
    return l == LAYOUT_WASD ? h.keyWasd : h.key1998;
}

// DATA/SETTINGS/LANGUAGE/input.def of the 1998 game, every keyboard line ("$rshift": the
// engine maps both Shift keys to it).
static const std::vector<Binding> s_factory = {
    { BIND_HOTKEY, 24, "", "esc" },
    { BIND_SLIDER, 3, "left", "right" },  { BIND_SLIDER, 4, "down", "up" },
    { BIND_SLIDER, 1, "up", "down" },     { BIND_SLIDER, 2, "z", "a" },
    { BIND_SLIDER, 0, "left", "right" },  { BIND_SLIDER, 5, "z", "a" },
    { BIND_BUTTON, 3, "", "num0" },  { BIND_BUTTON, 0, "", "space" }, { BIND_BUTTON, 1, "", "tab" },
    { BIND_BUTTON, 2, "", "x" },     { BIND_BUTTON, 4, "", "rshift" },
    { BIND_HOTKEY, 25, "", "h" },  { BIND_HOTKEY, 0, "", "o" },   { BIND_HOTKEY, 1, "", "space" },
    { BIND_HOTKEY, 2, "", "c" },   { BIND_HOTKEY, 3, "", "a" },   { BIND_HOTKEY, 4, "", "j" },
    { BIND_HOTKEY, 7, "", "b" },   { BIND_HOTKEY, 27, "", "i" },  { BIND_HOTKEY, 9, "", "s" },
    { BIND_HOTKEY, 8, "", "m" },   { BIND_HOTKEY, 10, "", "num1" }, { BIND_HOTKEY, 11, "", "num2" },
    { BIND_HOTKEY, 12, "", "num3" }, { BIND_HOTKEY, 14, "", "num5" }, { BIND_HOTKEY, 16, "", "numplus" },
    { BIND_HOTKEY, 17, "", "numminus" }, { BIND_HOTKEY, 18, "", "num4" }, { BIND_HOTKEY, 20, "", "f7" },
    { BIND_HOTKEY, 21, "", "f4" }, { BIND_HOTKEY, 22, "", "f6" }, { BIND_HOTKEY, 23, "", "f5" },
    { BIND_HOTKEY, 28, "", "" },   { BIND_HOTKEY, 29, "", "" },   { BIND_HOTKEY, 31, "", "f8" },
    { BIND_HOTKEY, 32, "", "p" },  { BIND_HOTKEY, 37, "", "return" },
    { BIND_HOTKEY, 38, "", "1" },  { BIND_HOTKEY, 39, "", "2" }, { BIND_HOTKEY, 40, "", "3" },
    { BIND_HOTKEY, 41, "", "4" },  { BIND_HOTKEY, 42, "", "5" },
    { BIND_HOTKEY, 43, "", "f1" }, { BIND_HOTKEY, 44, "", "bs" }, { BIND_HOTKEY, 45, "", "l" },
    { BIND_HOTKEY, 46, "", "f2" },
};

const std::vector<Binding> &Factory1998()
{
    return s_factory;
}

static Binding *Find(std::vector<Binding> &b, int type, int slot)
{
    for (Binding &x : b)
        if ( x.type == type && x.slot == slot )
            return &x;
    return nullptr;
}

static const Binding *Find(const std::vector<Binding> &b, int type, int slot)
{
    for (const Binding &x : b)
        if ( x.type == type && x.slot == slot )
            return &x;
    return nullptr;
}

static std::string &KeyRef(Binding &b, bool neg)
{
    return (b.type == BIND_SLIDER && neg) ? b.neg : b.pos;
}

static const std::string &KeyRef(const Binding &b, bool neg)
{
    return (b.type == BIND_SLIDER && neg) ? b.neg : b.pos;
}

static bool IsHalf(int type, int slot, bool neg)
{
    for (const Half &h : s_halves)
        if ( h.type == type && h.slot == slot && (type != BIND_SLIDER || h.neg == neg) )
            return true;
    return false;
}

std::vector<Binding> Factory(Layout l)
{
    std::vector<Binding> b = s_factory;
    if ( l == LAYOUT_WASD )
        for (const Half &h : s_halves)
            if ( Binding *x = Find(b, h.type, h.slot) )
                KeyRef(*x, h.neg) = h.keyWasd;
    return b;
}

Layout Detect(const std::vector<Binding> &binds)
{
    bool is1998 = true, isWasd = true;
    for (const Half &h : s_halves)
    {
        const Binding *x = Find(binds, h.type, h.slot);
        const std::string k = x ? KeyRef(*x, h.neg) : std::string();
        if ( k != h.key1998 )
            is1998 = false;
        if ( k != h.keyWasd )
            isWasd = false;
    }
    return is1998 ? LAYOUT_1998 : (isWasd ? LAYOUT_WASD : LAYOUT_CUSTOM);
}

Plan PlanSwitch(const std::vector<Binding> &binds, Layout target)
{
    Plan p;
    p.target = target;
    for (const Half &h : s_halves)
    {
        const Binding *x = Find(binds, h.type, h.slot);
        const std::string from = x ? KeyRef(*x, h.neg) : std::string();
        const std::string to = KeyOf(h, target);
        if ( from != to )
            p.changes.push_back({h.type, h.slot, h.neg, from, to});
    }
    // the keys the switch hands out, held by a binding the switch does not touch
    for (const Change &c : p.changes)
        for (const Binding &b : binds)
            for (int n = 0; n < (b.type == BIND_SLIDER ? 2 : 1); n++)
            {
                const bool neg = n == 1;
                if ( KeyRef(b, neg) != c.to || IsHalf(b.type, b.slot, neg) )
                    continue;
                if ( c.type == BIND_SLIDER && b.type == BIND_SLIDER )
                    continue; // sliders share keys (ground units / aircraft)
                bool dup = false;
                for (const Conflict &k : p.conflicts)
                    dup = dup || (k.key == c.to && k.type == b.type && k.slot == b.slot && k.neg == neg);
                if ( !dup )
                    p.conflicts.push_back({c.to, b.type, b.slot, neg});
            }
    return p;
}

std::vector<Conflict> ApplyPlan(std::vector<Binding> &binds, const Plan &p, const std::set<std::string> &keep)
{
    std::vector<Conflict> lost;
    for (const Change &c : p.changes)
    {
        bool conflicted = false;
        for (const Conflict &k : p.conflicts)
            conflicted = conflicted || k.key == c.to;
        if ( conflicted && keep.count(c.to) )
            continue; // the player keeps that key for their own binding: this half stays as it was
        Binding *x = Find(binds, c.type, c.slot);
        if ( !x )
        {
            binds.push_back({c.type, c.slot, "", ""});
            x = &binds.back();
        }
        KeyRef(*x, c.neg) = c.to;
    }
    for (const Conflict &k : p.conflicts)
    {
        if ( keep.count(k.key) )
            continue;
        Binding *x = Find(binds, k.type, k.slot);
        if ( x && KeyRef(*x, k.neg) == k.key )
        {
            KeyRef(*x, k.neg).clear();
            lost.push_back(k);
        }
    }
    return lost;
}

std::vector<Binding> ParseFactory(const std::string &text)
{
    std::vector<Binding> out;
    std::istringstream in(text);
    std::string line;
    while ( std::getline(in, line) )
    {
        const size_t sc = line.find(';');
        if ( sc != std::string::npos )
            line.erase(sc);
        const size_t at = line.find("input.");
        const size_t eq = line.find('=');
        const size_t lb = line.find('['), rb = line.find(']');
        if ( at == std::string::npos || eq == std::string::npos || lb == std::string::npos || rb == std::string::npos || rb < lb )
            continue;
        const std::string kind = line.substr(at + 6, lb - at - 6);
        const int type = kind == "slider" ? BIND_SLIDER : (kind == "button" ? BIND_BUTTON : (kind == "hotkey" ? BIND_HOTKEY : 0));
        if ( !type )
            continue;
        const int slot = atoi(line.substr(lb + 1, rb - lb - 1).c_str());
        std::string v;
        for (char ch : line.substr(eq + 1))
            if ( !isspace((unsigned char)ch) && ch != '~' && ch != '#' && ch != '$' )
                v += (char)tolower((unsigned char)ch);
        Binding b{type, slot, "", ""};
        if ( type == BIND_SLIDER )
        {
            const size_t us = v.find('_');
            if ( us == std::string::npos )
                continue;
            b.neg = v.substr(0, us);
            b.pos = v.substr(us + 1);
        }
        else
            b.pos = v;
        if ( b.pos == "nop" )
            b.pos.clear();
        if ( b.neg == "nop" )
            b.neg.clear();
        out.push_back(b);
    }
    return out;
}

std::vector<std::string> Diff(const std::vector<Binding> &a, const std::vector<Binding> &b)
{
    std::vector<std::string> out;
    auto name = [](const Binding &x) { return std::string(x.type == BIND_SLIDER ? "s" : (x.type == BIND_BUTTON ? "b" : "h")) + std::to_string(x.slot); };
    auto text = [](const Binding *x) { return x ? (x->type == BIND_SLIDER ? x->neg + "_" + x->pos : x->pos) : std::string("(none)"); };
    for (const Binding &x : a)
    {
        const Binding *y = Find(b, x.type, x.slot);
        if ( !y || text(&x) != text(y) )
            out.push_back(name(x) + ": " + text(&x) + " -> " + text(y));
    }
    for (const Binding &y : b)
        if ( !Find(a, y.type, y.slot) )
            out.push_back(name(y) + ": (none) -> " + text(&y));
    return out;
}

std::vector<std::string> Clashes(const std::vector<Binding> &binds)
{
    std::map<std::string, std::vector<std::string>> uses;
    for (const Binding &b : binds)
    {
        const char t = b.type == BIND_BUTTON ? 'b' : (b.type == BIND_SLIDER ? 's' : 'h');
        std::set<std::string> keys;
        if ( !b.pos.empty() )
            keys.insert(b.pos);
        if ( b.type == BIND_SLIDER && !b.neg.empty() )
            keys.insert(b.neg);
        for (const std::string &k : keys)
            uses[k].push_back(std::string(1, t) + std::to_string(b.slot));
    }
    std::vector<std::string> out;
    for (const auto &u : uses)
    {
        int h = 0, b = 0, s = 0;
        for (const std::string &x : u.second)
            (x[0] == 'h' ? h : (x[0] == 'b' ? b : s))++;
        if ( h > 1 || b > 1 || (h > 0 && s > 0) )
        {
            std::string line = u.first + ":";
            for (const std::string &x : u.second)
                line += " " + x;
            out.push_back(line);
        }
    }
    return out;
}

std::string KeyLabel(const std::string &usName, const char *layoutName, const std::string &localeName)
{
    if ( !layoutName || !layoutName[0] || layoutName[1] )
        return localeName;                          // nothing, or more than one byte (UTF-8 / a word)
    const unsigned char c = (unsigned char)layoutName[0];
    if ( c < 0x21 || c > 0x7e )
        return localeName;                          // not a printable ASCII character
    const std::string label(1, (char)toupper(c));
    std::string us = usName;
    for (char &ch : us)
        ch = (char)toupper((unsigned char)ch);
    return label == us ? localeName : label;        // the same as the US key: the locale's own text stays
}

}
