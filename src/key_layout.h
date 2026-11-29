#ifndef KEY_LAYOUT_H_INCLUDED
#define KEY_LAYOUT_H_INCLUDED

#include <set>
#include <string>
#include <vector>

// Keyboard layouts for the Input Settings page.
//
// A layout is a set of ACTIONS on PHYSICAL keys. The engine reads keys by SDL scancode and
// names them after a US keyboard ("w" = the key left of "e" on any keyboard), so a layout
// means the same keys under the fingers in every language and on AZERTY / QWERTZ keyboards.
// The two layouts differ only in the "halves" listed in Halves(): driving, flying, the
// gun, the brake and the two hotkeys WASD displaces. Nothing else is ever touched by a
// layout change; every other binding (and every non-key setting) stays as it is.
//
// "1998" = the factory settings of the 1998 game (DATA/SETTINGS/LANGUAGE/input.def, the
// file every copy has), built in here as Factory1998() so a missing or language-specific
// file can never change a stock control.
//
// No game headers: tests/key_layout_test.cpp builds this on its own.
namespace KeyLayout
{
enum Layout
{
    LAYOUT_1998 = 0,
    LAYOUT_WASD = 1,
    LAYOUT_CUSTOM = 2, // the layout halves match neither (the player's own keys)
};

enum BindType
{
    BIND_BUTTON = 1, // input.button[n]
    BIND_SLIDER = 2, // input.slider[n]: neg key, pos key
    BIND_HOTKEY = 3, // input.hotkey[n]
};

// One binding as input.def names it. For a button or a hotkey only `pos` is used.
// Key names are the engine's own ("a", "num0", "ctrl", "left"); "" = no key.
struct Binding
{
    int type;
    int slot;
    std::string neg;
    std::string pos;
};

// One key of one action that the two layouts set differently.
struct Half
{
    int type;
    int slot;
    bool neg;            // a slider's negative key (else its positive key, or a button / hotkey)
    const char *key1998;
    const char *keyWasd;
};
const std::vector<Half> &Halves();

const char *KeyOf(const Half &h, Layout l); // l = 1998 or WASD

// The 1998 factory keys, every keyboard line of input.def.
const std::vector<Binding> &Factory1998();

// The factory keys of a layout: Factory1998() with the layout's halves.
std::vector<Binding> Factory(Layout l);

// Which layout `binds` use (looking at the halves only).
Layout Detect(const std::vector<Binding> &binds);

// What switching `binds` to layout `target` (1998 or WASD) does.
struct Change
{
    int type;
    int slot;
    bool neg;
    std::string from, to;
};
// A key the switch wants that one of the player's other bindings already uses.
// Sliders may share keys (ground units and aircraft read different sliders), so a
// slider never conflicts with a slider; anything else does.
struct Conflict
{
    std::string key;
    int type;            // the other binding
    int slot;
    bool neg;
};
struct Plan
{
    Layout target;
    std::vector<Change> changes;
    std::vector<Conflict> conflicts;  // one per (key, other binding)
};
Plan PlanSwitch(const std::vector<Binding> &binds, Layout target);

// Carry out a plan. `keep` = conflicting keys the player keeps for their own binding:
// the layout half that wanted such a key stays as it was. Every other conflicting key is
// taken from the other binding (which then has no key there). Returns the bindings that
// lost a key.
std::vector<Conflict> ApplyPlan(std::vector<Binding> &binds, const Plan &p, const std::set<std::string> &keep);

// The keyboard lines of an input.def text (input.slider / button / hotkey); everything
// else in the file is ignored.
std::vector<Binding> ParseFactory(const std::string &text);

// Differences between two binding sets, one line each ("h3: a -> e"); empty = same.
std::vector<std::string> Diff(const std::vector<Binding> &a, const std::vector<Binding> &b);

// Keys that do two jobs at once in `binds`: two hotkeys, two buttons, or a hotkey on a
// driving / flying key. A button and a hotkey may share (the 1998 Space = Fire and "Jump
// into gun turrets"), sliders may share. Returns "key: b0 h3 s2 ..." lines; empty = no clash.
std::vector<std::string> Clashes(const std::vector<Binding> &binds);

// The label shown for a key. The engine reads key POSITIONS named after a US keyboard;
// `layoutName` is what the player's keyboard has at that position (SDL's key name). It is
// used when it is one character the game font can draw (printable ASCII: a letter of
// another layout, or Dvorak / AZERTY punctuation); otherwise (a letter outside the font,
// a dead key, nothing) the locale's name stays. Letters are shown upper case.
std::string KeyLabel(const std::string &usName, const char *layoutName, const std::string &localeName);
}

#endif
