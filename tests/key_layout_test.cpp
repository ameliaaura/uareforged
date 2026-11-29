// Keyboard layouts (src/key_layout.cpp): actions on physical keys, a switch that touches only the
// keys the two layouts set differently, conflicts with the player's own keys, the layout worked
// out from the keys, the built-in 1998 factory table, key labels. No game data, no SDL:
//   c++ -std=c++14 -Wall -Isrc tests/key_layout_test.cpp src/key_layout.cpp -o /tmp/klt && /tmp/klt
#include "key_layout.h"

#include <cstdio>
#include <initializer_list>
#include <set>
#include <string>
#include <vector>

using namespace KeyLayout;

static int checks = 0, failures = 0;

#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static const Binding *Find(const std::vector<Binding> &b, int type, int slot)
{
    for (const Binding &x : b)
        if ( x.type == type && x.slot == slot )
            return &x;
    return nullptr;
}

static std::string Key(const std::vector<Binding> &b, int type, int slot, bool neg = false)
{
    const Binding *x = Find(b, type, slot);
    return x ? (type == BIND_SLIDER && neg ? x->neg : x->pos) : "(missing)";
}

static void Set(std::vector<Binding> &b, int type, int slot, const std::string &key, bool neg = false)
{
    for (Binding &x : b)
        if ( x.type == type && x.slot == slot )
            (type == BIND_SLIDER && neg ? x.neg : x.pos) = key;
}

static bool IsHalfSlot(const std::string &diffLine)
{
    // "s3: ..." "b3: ..." "h3: ..." "h9: ..." and the sliders 0 2 4 5
    for (const char *h : {"s0:", "s2:", "s3:", "s4:", "s5:", "b3:", "h3:", "h9:"})
        if ( diffLine.compare(0, std::string(h).size(), h) == 0 )
            return true;
    return false;
}

// input.def text as the 1998 file writes it (tabs, comments, "~#$", "nop", a scope)
static std::string FactoryText(const std::vector<Binding> &b)
{
    std::string t = ";\n; \tFACTORY SETTINGS\n;\nnew_input\n    joystick \t\t= \tyes\n";
    for (const Binding &x : b)
    {
        if ( x.type == BIND_SLIDER )
            t += "    input.slider[" + std::to_string(x.slot) + "] \t\t= \t~#$" + x.neg + "_#$" + x.pos + "  \t; a comment_with $ ~\n";
        else if ( x.type == BIND_BUTTON )
            t += "    input.button[" + std::to_string(x.slot) + "] \t= \t$" + x.pos + "\t\t; Fire\n";
        else
            t += "    input.hotkey[" + std::to_string(x.slot) + "] \t= \t" + (x.pos.empty() ? std::string("nop") : x.pos) + "\t; <OBSOLETE>\n";
    }
    return t + "end\n";
}

int main()
{
    const std::vector<Binding> f1998 = Factory1998();

    // the table: 13 halves, each a different key in the two layouts; the factory = input.def
    {
        CHECK(Halves().size() == 13);
        for (const Half &h : Halves())
            CHECK(std::string(h.key1998) != h.keyWasd);
        CHECK(f1998.size() == 47);                         // every keyboard line of input.def
        CHECK(Key(f1998, BIND_HOTKEY, 32) == "p");         // Pause (lost in German / Russian before)
        CHECK(Key(f1998, BIND_HOTKEY, 2) == "c");          // Create
        CHECK(Key(f1998, BIND_HOTKEY, 4) == "j");          // Jump into vehicle
        CHECK(Key(f1998, BIND_HOTKEY, 31) == "f8");        // Jump to last message sender
        CHECK(Key(f1998, BIND_BUTTON, 2) == "x");          // Machine gun
        CHECK(Key(f1998, BIND_BUTTON, 4) == "rshift");     // Map: set waypoints
        CHECK(ParseFactory(FactoryText(f1998)).size() == f1998.size());
        CHECK(Diff(f1998, ParseFactory(FactoryText(f1998))).empty());
        // a real input.def line, letter for letter
        const std::vector<Binding> one = ParseFactory("    input.slider[2] \t\t= \t~#$z_#$a         \t\t; Aircraft Decelerate/Accelerate\n"
                                                      "    input.hotkey[28] \t= \tnop        \t\t\t; <OBSOLETE>\n");
        CHECK(one.size() == 2 && one[0].neg == "z" && one[0].pos == "a" && one[1].pos.empty());
    }

    // Detect: from the keys, never a stored setting
    {
        CHECK(Detect(f1998) == LAYOUT_1998);
        CHECK(Detect(Factory(LAYOUT_WASD)) == LAYOUT_WASD);
        std::vector<Binding> b = Factory(LAYOUT_WASD);
        Set(b, BIND_SLIDER, 5, "t", false);                 // gun up on T: the player's own
        CHECK(Detect(b) == LAYOUT_CUSTOM);
        std::vector<Binding> c = f1998;
        Set(c, BIND_HOTKEY, 25, "k");                       // HUD moved: not a layout key
        CHECK(Detect(c) == LAYOUT_1998);
        // a WASD profile rewritten by 0.8.5 (its key lines kept, no other line) reads as WASD
        std::vector<Binding> rewritten = ParseFactory(FactoryText(Factory(LAYOUT_WASD)));
        CHECK(Detect(rewritten) == LAYOUT_WASD);
    }

    // finding 1: a switch touches only the layout keys; the player's own other keys stay
    {
        std::vector<Binding> b = Factory(LAYOUT_WASD);
        Set(b, BIND_HOTKEY, 25, "k");                       // HUD on K
        Set(b, BIND_HOTKEY, 32, "pause");                   // Pause on the Pause key
        Set(b, BIND_BUTTON, 0, "lmb");                      // fire on the mouse
        const std::vector<Binding> before = b;
        const Plan p = PlanSwitch(b, LAYOUT_1998);
        CHECK(p.changes.size() == 13);
        CHECK(p.conflicts.empty());
        ApplyPlan(b, p, {});
        CHECK(Detect(b) == LAYOUT_1998);
        CHECK(Key(b, BIND_HOTKEY, 25) == "k");
        CHECK(Key(b, BIND_HOTKEY, 32) == "pause");
        CHECK(Key(b, BIND_BUTTON, 0) == "lmb");
        for (const std::string &d : Diff(before, b))
            CHECK(IsHalfSlot(d));
        // and back: the same keys again, byte for byte
        ApplyPlan(b, PlanSwitch(b, LAYOUT_WASD), {});
        CHECK(Diff(before, b).empty());
        // nothing to do when already there
        CHECK(PlanSwitch(b, LAYOUT_WASD).changes.empty());
    }

    // finding 1: a layout key held by the player's own binding: keep it (skip) or replace it
    {
        std::vector<Binding> base = f1998;
        Set(base, BIND_HOTKEY, 25, "e");                    // HUD on E, where WASD puts "add vehicle"
        Set(base, BIND_HOTKEY, 32, "w");                    // Pause on W, where WASD puts "forward"
        const Plan p = PlanSwitch(base, LAYOUT_WASD);
        CHECK(p.conflicts.size() == 2);
        std::set<std::string> keys;
        for (const Conflict &k : p.conflicts)
            keys.insert(k.key + "@" + std::to_string(k.slot));
        CHECK(keys.count("e@25") == 1 && keys.count("w@32") == 1);

        std::vector<Binding> keep = base;                   // keep both
        CHECK(ApplyPlan(keep, p, {"e", "w"}).empty());
        CHECK(Key(keep, BIND_HOTKEY, 25) == "e");
        CHECK(Key(keep, BIND_HOTKEY, 32) == "w");
        CHECK(Key(keep, BIND_HOTKEY, 3) == "a");            // add vehicle stays where it was
        CHECK(Key(keep, BIND_SLIDER, 4, false) == "up");    // forward stays on Up (both W halves skipped)
        CHECK(Key(keep, BIND_SLIDER, 2, false) == "a");
        CHECK(Key(keep, BIND_SLIDER, 3, true) == "a");      // the rest moved
        CHECK(Detect(keep) == LAYOUT_CUSTOM);

        std::vector<Binding> repl = base;                   // replace E, keep W
        const std::vector<Conflict> lost = ApplyPlan(repl, p, {"w"});
        CHECK(lost.size() == 1 && lost[0].slot == 25);
        CHECK(Key(repl, BIND_HOTKEY, 3) == "e");
        CHECK(Key(repl, BIND_HOTKEY, 25).empty());          // HUD lost E (the player chose so)
        CHECK(Key(repl, BIND_HOTKEY, 32) == "w");

        std::vector<Binding> all = base;                    // replace both
        CHECK(ApplyPlan(all, p, {}).size() == 2);
        CHECK(Detect(all) == LAYOUT_WASD);
        CHECK(Clashes(all).empty());
        // a slider never conflicts with a slider (ground units and aircraft share keys)
        std::vector<Binding> s = f1998;
        Set(s, BIND_SLIDER, 1, "w", true);                  // nose down on W
        CHECK(PlanSwitch(s, LAYOUT_WASD).conflicts.empty());
    }

    // finding 2: WASD on the factory keys changes only the listed actions, unbinds nothing.
    // The factory is built in: the same for every shipped language (english, german, french,
    // japanese, russian all get it; no language file is read).
    {
        std::vector<Binding> b = f1998;
        ApplyPlan(b, PlanSwitch(b, LAYOUT_WASD), {});
        const std::vector<std::string> d = Diff(f1998, b);
        CHECK(d.size() == 8);                               // sliders 0 2 3 4 5, brake, two hotkeys
        for (const std::string &x : d)
            CHECK(IsHalfSlot(x));
        int empty = 0;
        for (const Binding &x : b)
            if ( x.pos.empty() || (x.type == BIND_SLIDER && x.neg.empty()) )
                empty++;
        CHECK(empty == 2);                                  // hotkeys 28 and 29: "nop" in the 1998 file too
        CHECK(Diff(b, Factory(LAYOUT_WASD)).empty());
        CHECK(Clashes(b).empty());
        CHECK(Clashes(f1998).size() == 1);                  // the 1998 file's own A double use
    }

    // finding 3: Reset Defaults follows the keys in effect (a 0.8.5-rewritten WASD profile)
    {
        std::vector<Binding> rewritten = ParseFactory(FactoryText(Factory(LAYOUT_WASD)));
        const Layout l = Detect(rewritten);
        CHECK(l == LAYOUT_WASD);
        CHECK(Key(Factory(l), BIND_SLIDER, 4, false) == "w"); // Reset gives W, not Up
    }

    // finding 8: an action the 1998 file does not have (a later port addition) is never touched
    {
        std::vector<Binding> b = f1998;
        b.push_back({BIND_HOTKEY, 47, "", "f12"});
        ApplyPlan(b, PlanSwitch(b, LAYOUT_WASD), {});
        CHECK(Key(b, BIND_HOTKEY, 47) == "f12");
        ApplyPlan(b, PlanSwitch(b, LAYOUT_1998), {});
        CHECK(Key(b, BIND_HOTKEY, 47) == "f12");
        // the key proposed for "Send feedback" (F12) is free in both layouts' factory keys
        // (F9 is the engine's hard-wired debug display, F10 the look switch, F1 Help)
        for (Layout l : {LAYOUT_1998, LAYOUT_WASD})
            for (const Binding &x : Factory(l))
                CHECK(x.pos != "f12" && x.neg != "f12");
        CHECK(Key(f1998, BIND_HOTKEY, 31) == "f8");          // F8 stays the 1998 hotkey
    }

    // key labels by position
    {
        CHECK(KeyLabel("A", "A", "A") == "A");              // QWERTY: the locale's own text
        CHECK(KeyLabel("A", "Q", "A") == "Q");              // AZERTY
        CHECK(KeyLabel("W", "Z", "W") == "Z");
        CHECK(KeyLabel("Z", "Y", "Z") == "Y");              // QWERTZ
        CHECK(KeyLabel("M", ",", "M") == ",");              // AZERTY M position
        CHECK(KeyLabel(";", "M", ";") == "M");              // AZERTY ; position
        CHECK(KeyLabel("Q", "'", "Q") == "'");              // Dvorak punctuation
        CHECK(KeyLabel("S", "o", "S") == "O");              // lower case shown upper case
        CHECK(KeyLabel("Q", "\xd0\x99", "Q") == "Q");       // Cyrillic: not in the font, the locale name
        CHECK(KeyLabel("2", "\xc3\xa9", "2") == "2");       // a UTF-8 accented letter
        CHECK(KeyLabel("A", "", "A") == "A");
        CHECK(KeyLabel("A", nullptr, "A") == "A");
        CHECK(KeyLabel("A", "Space", "A") == "A");           // a word
    }

    std::printf("key_layout_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
