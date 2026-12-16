// The ally's keys (src/ally_keys.h): ids, the default rule at a profile's load, the list helpers, and the defaults
// against the shipped key layouts (src/key_layout.h: the 1998 factory table and the modern WASD one).
#include "ally_keys.h"
#include "key_layout.h"
#include "report_key.h"

#include <cstdio>
#include <string>
#include <vector>

static int s_fail = 0;
#define CHECK(c) do { if ( !(c) ) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

int main()
{
    using namespace AllyKeys;

    // profile numbers: after Send Feedback (47)
    CHECK(HotkeyId(HELP) == 48 && HotkeyId(ATTACK) == 49 && HotkeyId(HOLD) == 50 && HotkeyId(TALK) == 51);
    CHECK(ActionOf(47) == -1 && ActionOf(48) == HELP && ActionOf(51) == TALK && ActionOf(52) == -1 && ActionOf(-1) == -1);
    CHECK(std::string(DefaultKeyName(HELP)) == "6" && std::string(DefaultKeyName(ATTACK)) == "7");
    CHECK(std::string(DefaultKeyName(HOLD)) == "8" && std::string(DefaultKeyName(TALK)) == "t");
    CHECK(std::string(DefaultKeyName(4)).empty());

    // the default rule (key codes are arbitrary numbers here)
    const int16_t six = 60, seven = 70, other = 99;
    // an old profile (no line for the slot), the key free: the default
    CHECK(Choose(false, 0, {1, 2, 3, other}, six) == six);
    // an old profile whose other action uses the default key: unbound (the game action keeps it)
    CHECK(Choose(false, 0, {1, six, 3}, six) == 0);
    // the profile names the slot: exactly that, even if another action has the same key
    CHECK(Choose(true, seven, {seven}, six) == seven);
    CHECK(Choose(true, six, {six}, six) == six);
    // the profile unbinds it ("nop"): stays unbound
    CHECK(Choose(true, 0, {}, six) == 0);
    CHECK(Choose(true, -1, {}, six) == 0);
    // same rule as Send Feedback's
    CHECK(Choose(false, 0, {1, six}, six) == ReportKey::Choose(false, 0, {1, six}, six));

    // modifiers (bits as the caller passes them; here 1 = Shift, 2 = Ctrl, 4 = Alt, 8 = system key)
    CHECK(ModifiersAllow(0, 0));          // 6 alone
    CHECK(!ModifiersAllow(4, 0));         // Alt+6: not the ally's
    CHECK(ModifiersAllow(4, 4));          // Alt bound and pressed alone: its own bit is set, it works
    CHECK(!ModifiersAllow(4 | 1, 4));     // Shift+Alt with Alt bound: not the ally's
    CHECK(ModifiersAllow(1, 1));          // Shift bound alone
    CHECK(!ModifiersAllow(8, 4));         // the system key held with Alt bound

    // list helpers
    CHECK(Join({"6 help me", "", "8 hold"}, ", ") == "6 help me, 8 hold");
    CHECK(Join({"", ""}, ", ").empty());
    CHECK(Fill("Your ally: %s.", "6 help me") == "Your ally: 6 help me.");
    CHECK(Fill("no placeholder", "x") == "no placeholder");

    // the defaults are free in both shipped layouts, and differ from each other
    for (int l : {KeyLayout::LAYOUT_1998, KeyLayout::LAYOUT_WASD})
    {
        const std::vector<KeyLayout::Binding> b = KeyLayout::Factory((KeyLayout::Layout)l);
        for (int a = 0; a < COUNT; a++)
            for (const KeyLayout::Binding &x : b)
            {
                if ( x.pos == DefaultKeyName(a) || x.neg == DefaultKeyName(a) )
                    printf("FAIL: default key %s of ally action %d is used in layout %d (type %d slot %d)\n",
                           DefaultKeyName(a), a, l, x.type, x.slot);
                CHECK(x.pos != DefaultKeyName(a) && x.neg != DefaultKeyName(a));
            }
        // with the ally keys added the layout has no clash (src/key_layout.h's own rule)
        std::vector<KeyLayout::Binding> with = b;
        for (int a = 0; a < COUNT; a++)
            with.push_back({KeyLayout::BIND_HOTKEY, HotkeyId(a), "", DefaultKeyName(a)});
        CHECK(KeyLayout::Clashes(with).size() == KeyLayout::Clashes(b).size());
        // the layout is still recognised (the ally keys are no layout half)
        CHECK(KeyLayout::Detect(with) == (KeyLayout::Layout)l);
    }
    for (int a = 0; a < COUNT; a++)
        for (int c = a + 1; c < COUNT; c++)
            CHECK(std::string(DefaultKeyName(a)) != DefaultKeyName(c));
    // keys the game reads itself or gives elsewhere: F9 (debug view), F10 (look switch), F12 (Send Feedback)
    for (int a = 0; a < COUNT; a++)
        for (const char *k : {"f9", "f10", "f12"})
            CHECK(std::string(DefaultKeyName(a)) != k);

    if ( s_fail )
    {
        printf("ally_keys_test: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("ally_keys_test: all passed\n");
    return 0;
}
