// The Options page layout (src/options_layout.h) and the two-line message wrap (src/text_wrap.h).
// No SDL, no GL:
//   c++ -std=c++14 -Wall -Isrc tests/options_layout_test.cpp -o /tmp/olt && /tmp/olt
#include "options_layout.h"
#include "text_wrap.h"
#include "fps_meter.h"
#include "display_fit.h"
#include "backdrop.h"

#include <cstdio>
#include <set>
#include <string>

namespace OL = OptionsLayout;

static long checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { if ( ++failures <= 30 ) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

// the page at 640x480 logical (the menus' size) for a font height: yw.cpp's own sums
static OL::Metrics Metrics640(int fontH)
{
    OL::Metrics m;
    const int vms = 3, H = 480, W = 640;
    m.width = (int)(W * 0.7);
    m.rowStep = fontH + vms;
    m.rowH = fontH;
    m.bottomY = (int)(H * 0.8) - fontH - (H - 384) / 2;
    m.okY = m.bottomY + vms + fontH + vms;
    m.gap = 3;
    m.box = 16;
    const int v294 = m.width - 3 * m.gap - 16;   // _fontVBScrollW ~ 16
    m.listX = m.gap + (int)(v294 * 0.4);
    m.listW = (int)(v294 * 0.6);
    return m;
}

static void IdsOnce()
{
    std::set<int> ids;
    for (size_t i = 0; i < OL::kItemCount; i++)
    {
        CHECK(ids.insert(OL::kItems[i].id).second);
        CHECK(OL::Find(OL::kItems[i].id) == &OL::kItems[i]);
    }
    // every control the page had before the reorganisation is still there, once
    const int before[] = {1168, 1169, 1170, 1171, 1156, 1172, 1157, 1160, 1165, 1166, 1150, 1164, 1163, 1151,
                          1159, 1158, 1152, 1153, 1154, 1155, 1161, 1167, 1162, 1173, 1174, 1175, 1176, 1177,
                          1178, 1179, 1180, 1240, 1241, 1242, 1243, 1244, 1245};
    for (int id : before)
        CHECK(OL::Find(id) != nullptr);
    CHECK(OL::Find(4242) == nullptr);
}

static void WhereThingsAre()
{
    using namespace OL;
    // main page: the main choices first, then sound, game, the stats row, OK
    for (int id : {ID_LOOK, ID_QUALITY, ID_RES, ID_WINDOWED, ID_ADVANCED, ID_VOL, ID_MVOL, ID_MUSIC, ID_STEREO,
                   ID_FX, ID_ENEMYIND, ID_WALLSIG, ID_STATS, ID_BUG, ID_OK, ID_CANCEL, ID_HELP})
        CHECK(OnPage(id, PAGE_MAIN));
    // the display / compatibility group
    for (int id : {ID_DEVICE, ID_16BIT, ID_SWMOUSE, ID_FARVIEW, ID_SKY, ID_ASPECT, ID_UISIZE, ID_HIGHDPI,
                   ID_MOVIEFILL, ID_BACK, ID_TOGFX})
        CHECK(OnPage(id, PAGE_DISPLAY));
    CHECK(Find(ID_LOOK)->row < Find(ID_RES)->row);
    CHECK(Find(ID_RES)->row < Find(ID_WINDOWED)->row);
    CHECK(Find(ID_WINDOWED)->row < Find(ID_ADVANCED)->row);
    CHECK(Find(ID_ADVANCED)->row < Find(ID_SOUNDHEAD)->row);
    CHECK(Find(ID_SOUNDHEAD)->row < Find(ID_VOL)->row);
    CHECK(Find(ID_MUSIC)->row < Find(ID_GAMEHEAD)->row);
    CHECK(Find(ID_GAMEHEAD)->row < Find(ID_FX)->row);
    CHECK(Find(ID_STATS)->row == ROW_BOTTOM && Find(ID_BUG)->row == ROW_BOTTOM);
    CHECK(Find(ID_ADVANCED)->kind == K_FULL);
    CHECK(Find(ID_LOOK)->row == Find(ID_QUALITY)->row);
    // Windowed Mode sits under the resolution button
    CHECK(Find(ID_WINDOWED)->col == 2);
    // TV MODE: on the main page in the display block, under "Display Resolution:" and beside Windowed Mode
    CHECK(OnPage(ID_TVMODE, PAGE_MAIN));
    CHECK(Find(ID_TVMODE)->row == Find(ID_WINDOWED)->row);
    CHECK(Find(ID_TVMODE)->row == Find(ID_CAP_RES)->row + 1);
    CHECK(Find(ID_TVMODE)->kind == K_LABEL);
    // SCREEN SYNC: on the Display and compatibility page, the right half of the HIGH-DPI row (the row was half
    // empty); "SCREEN SYNC: OFF" fits at 8 px a character
    CHECK(OnPage(ID_SYNC, PAGE_DISPLAY));
    CHECK(Find(ID_SYNC)->row == Find(ID_HIGHDPI)->row);
    CHECK(Find(ID_SYNC)->kind == K_HALF && Find(ID_SYNC)->col == 1 && Find(ID_HIGHDPI)->col == 0);
    CHECK(CODE_SYNC == ID_SYNC);
    for (int fontH : {12, 16})
        CHECK(Place(*Find(ID_SYNC), Metrics640(fontH)).w >= 16 * 8);
    // FRAME RATE LIMIT: the Display page, the whole width of the row under HIGH-DPI | SCREEN SYNC, above the
    // tuning file's line (and still clear of the box Edit tuning file opens: those two keep to the rows under it)
    CHECK(OnPage(ID_FPSLIMIT, PAGE_DISPLAY));
    CHECK(Find(ID_FPSLIMIT)->kind == K_FULL && Find(ID_FPSLIMIT)->row == Find(ID_SYNC)->row + 1);
    CHECK(Find(ID_FPSLIMIT)->row < Find(ID_TUNING_LINE)->row);
    CHECK(CODE_FPSLIMIT == ID_FPSLIMIT);
    for (int fontH : {12, 16})
        CHECK(Place(*Find(ID_FPSLIMIT), Metrics640(fontH)).w >= 40 * 8);   // "FRAME RATE LIMIT: UNLIMITED" in every language
    // IN BACKGROUND: right under it, the whole width
    CHECK(OnPage(ID_BACKGROUND, PAGE_DISPLAY));
    CHECK(Find(ID_BACKGROUND)->kind == K_FULL && Find(ID_BACKGROUND)->row == Find(ID_FPSLIMIT)->row + 1);
    CHECK(Find(ID_BACKGROUND)->row < Find(ID_TUNING_LINE)->row);
    CHECK(CODE_BACKGROUND == ID_BACKGROUND);
    // MONITOR: right under it (hidden with one display: the row stays empty then), still above the tuning line
    CHECK(OnPage(ID_MONITOR, PAGE_DISPLAY));
    CHECK(Find(ID_MONITOR)->kind == K_FULL && Find(ID_MONITOR)->row == Find(ID_BACKGROUND)->row + 1);
    CHECK(Find(ID_MONITOR)->row < Find(ID_TUNING_LINE)->row);
    CHECK(CODE_MONITOR == ID_MONITOR);
    for (int fontH : {12, 16})
    {
        const Metrics m = Metrics640(fontH);
        const Rect tv = Place(*Find(ID_TVMODE), m), win = Place(*Find(ID_WINDOWED), m),
                   cap = Place(*Find(ID_CAP_RES), m);
        CHECK(tv.x == cap.x && tv.w == cap.w);           // the label column of the row above
        CHECK(tv.x + tv.w < win.x);                      // left of the Windowed Mode box
        CHECK(tv.w >= 12 * 8);                           // "TV MODE: OFF" at 8 px a character
    }
    // every checkbox has its caption next to it
    for (size_t i = 0; i < kItemCount; i++)
    {
        const Item &b = kItems[i];
        if ( b.kind != K_BOX )
            continue;
        int caps = 0;
        for (size_t j = 0; j < kItemCount; j++)
        {
            const Item &c = kItems[j];
            caps += c.kind == K_BOXCAP && c.page == b.page && c.row == b.row && c.col == b.col;
        }
        CHECK(caps == 1);
    }
}

static bool Overlap(const OL::Rect &a, const OL::Rect &b, int h)
{
    const bool xs = a.x < b.x + b.w && b.x < a.x + a.w;
    const bool ys = a.y < b.y + h && b.y < a.y + h;
    return xs && ys;
}

static void Geometry(int fontH)
{
    const OL::Metrics m = Metrics640(fontH);
    const int top = fontH + (480 - 384) / 2;   // scaledFontHeight: the page's y on screen
    CHECK(top + m.okY + fontH <= 480);         // the OK row on screen
    for (int page : {OL::PAGE_MAIN, OL::PAGE_DISPLAY})
    {
        for (size_t i = 0; i < OL::kItemCount; i++)
        {
            const OL::Item &a = OL::kItems[i];
            if ( a.page != page || OL::KeepsOwnPlace(a) )
                continue;
            const OL::Rect ra = OL::Place(a, m);
            CHECK(ra.w > 0);
            CHECK(ra.x >= 0);
            CHECK(ra.x + ra.w <= m.width);
            if ( a.row != OL::ROW_OK )
                CHECK(ra.y + fontH <= m.okY - 3);    // nothing on or below the OK / Cancel / Help row
            if ( a.row >= 0 )
                CHECK(ra.y + fontH <= m.bottomY);    // nor on the row above it
            for (size_t j = i + 1; j < OL::kItemCount; j++)
            {
                const OL::Item &b = OL::kItems[j];
                if ( b.page != page || OL::KeepsOwnPlace(b) )
                    continue;
                const bool clash = Overlap(ra, OL::Place(b, m), fontH);
                if ( clash )
                    std::printf("overlap: %d and %d (font %d)\n", a.id, b.id, fontH);
                CHECK(!clash);
            }
        }
    }
    // the drop-down lists open under their buttons and stay above the OK row with 4 entries
    for (int id : {OL::ID_RES, OL::ID_DEVICE})
    {
        const OL::Rect r = OL::Place(*OL::Find(id), m);
        CHECK(r.y + m.rowStep + 4 * fontH + 2 * 3 <= m.okY + fontH);
    }
}

// a fixed-width font: n pixels a character
struct Mono
{
    int n;
    int operator()(const std::string &s) const { return (int)s.size() * n; }
};

// Enemy commanders (Game group) and Edit tuning file (Display and compatibility): where they sit, that the help
// line belongs to its row and is not read as the stats row's caption, and that the texts fit, in English and at
// German length (no shipped translation yet: the measured 640x480 menu fonts are under 6 px a character, both looks)
static void Commander()
{
    using namespace OL;
    CHECK(OnPage(ID_CMDR, PAGE_MAIN) && OnPage(ID_CAP_CMDR, PAGE_MAIN) && OnPage(ID_CMDR_HELP, PAGE_MAIN));
    CHECK(OnPage(ID_TUNING_EDIT, PAGE_DISPLAY) && OnPage(ID_TUNING_LINE, PAGE_DISPLAY));
    CHECK(!OnPage(ID_TUNING_EDIT, PAGE_MAIN));
    // in the Game group, after its other controls
    for (int id : {ID_FX, ID_ENEMYIND, ID_WALLSIG, ID_SHOWFPS})
        CHECK(Find(id)->row < Find(ID_CMDR)->row);
    CHECK(Find(ID_GAMEHEAD)->row < Find(ID_CMDR)->row);
    CHECK(Find(ID_CAP_CMDR)->row == Find(ID_CMDR)->row);
    CHECK(Find(ID_CAP_CMDR)->kind == K_LABEL && Find(ID_CMDR)->kind == K_VALUE);
    // the help line right under it, the whole width
    CHECK(Find(ID_CMDR_HELP)->row == Find(ID_CMDR)->row + 1 && Find(ID_CMDR_HELP)->kind == K_TEXT);
    // the tuning file's line right above its button
    CHECK(Find(ID_TUNING_LINE)->row + 1 == Find(ID_TUNING_EDIT)->row);
    // ids: none taken twice, none of the other pages' (1246-1281, 1455)
    for (int id : {ID_CMDR, ID_CAP_CMDR, ID_CMDR_HELP, ID_TUNING_LINE, ID_TUNING_EDIT})
        CHECK(id != ID_ADV_TODISPLAY && !(id >= 1246 && id <= 1281) && id != 1290);   // 1290: TV MODE

    const Mono six{6};
    struct Texts { const char *label, *values[3], *help, *line, *edit; };
    const Texts langs[] = {
        {"Enemy commanders:", {"1998", "Smarter", "Custom (tuning file)"},
         "Smarter: where enemies attack, not how many. Single player.",
         "Enemy commander values, for tinkerers (ai-tuning.txt):", "Edit tuning file"},
        {"Feindliche Kommandanten:", {"1998", "Kl\xc3\xbcger", "Eigene (Tuning-Datei)"},
         "Kl\xc3\xbcger: wohin der Feind angreift, nicht wie viele. Nur Einzelspieler.",
         "Werte der feindlichen Kommandanten, f\xc3\xbcr Bastler (ai-tuning.txt):", "Tuning-Datei bearbeiten"},
    };
    for (int fontH = 12; fontH <= 16; fontH++)
    {
        const Metrics m = Metrics640(fontH);
        const Rect lab = Place(*Find(ID_CAP_CMDR), m), val = Place(*Find(ID_CMDR), m), help = Place(*Find(ID_CMDR_HELP), m);
        const Rect line = Place(*Find(ID_TUNING_LINE), m), edit = Place(*Find(ID_TUNING_EDIT), m);
        // a free row between the help line and the stats row
        CHECK(help.y + fontH + m.rowStep <= m.bottomY + 3);
        for (size_t i = 0; i < kItemCount; i++)
            if ( kItems[i].page == PAGE_MAIN && kItems[i].row >= 0 )
                CHECK(kItems[i].row <= Find(ID_CMDR_HELP)->row);
        for (const Texts &t : langs)
        {
            CHECK(six(t.label) <= lab.w);
            for (const char *v : t.values)
                CHECK(six(v) + 2 * 6 <= val.w);       // centred in its button, a letter's room each side
            CHECK(six(t.help) <= help.w);
            CHECK(six(t.line) <= line.w);
            CHECK(six(t.edit) + 2 * 6 <= edit.w);
        }
    }
}

// the panels' message rows (src/shell_panel.cpp): one message over the blank rows under it
static void WrapRows()
{
    const std::string hint = "Choose a row, then move the axis or press the button you want (any connected stick)";
    // fits: as it is, one line
    std::vector<std::string> l = TextWrap::WrapLines(hint, Mono{5}, 500, 3);
    CHECK(l.size() == 1 && l[0] == hint);
    // the wide font: two lines, each fits, no word lost
    l = TextWrap::WrapLines(hint, Mono{7}, 500, 3);
    CHECK(l.size() == 2);
    if ( l.size() == 2 )
    {
        CHECK(Mono{7}(l[0]) <= 500 && Mono{7}(l[1]) <= 500);
        CHECK(l[0] + " " + l[1] == hint);
    }
    // no blank row to spare: one line, as before
    l = TextWrap::WrapLines(hint, Mono{7}, 500, 1);
    CHECK(l.size() == 1 && l[0] == hint);
    // at most maxLines: the last line takes the rest
    l = TextWrap::WrapLines("aaaa bbbb cccc dddd eeee ffff", Mono{10}, 40, 2);
    CHECK(l.size() == 2 && l[0] == "aaaa" && l[1] == "bbbb cccc dddd eeee ffff");
    // a word wider than the room keeps a line of its own; empty text stays one empty line
    l = TextWrap::WrapLines("x " + std::string(20, 'w') + " y", Mono{10}, 100, 4);
    CHECK(l.size() == 3 && l[1] == std::string(20, 'w'));
    l = TextWrap::WrapLines("", Mono{10}, 100, 3);
    CHECK(l.size() == 1 && l[0].empty());
}

// the Input page's three intro lines (src/yw.cpp): kept as the .lng has them when each fits, else the same words
// over the same three lines (the 1998 Russian file's second line is wider than the page at 640x480)
static void IntroLines()
{
    const std::vector<std::string> en = { "To change a key assignment, select an item in the list, press Enter, and then",
                                          "press the key you want to assign to that item. To reset all keyboard",
                                          "assignments to their original factory settings, click Reset Defaults." };
    CHECK(TextWrap::FitParagraph(en, Mono{5}, 443) == en);
    // as the Russian file: a long second line, two spaces in the third, a short last one
    const std::vector<std::string> ru = { "Chtoby zamenit klavishu, otvechayushchuyu za opredelennoe deystvie, vyberite ego iz spiska, nazhmite Vvod, i zatem",
                                          "nazhmite klavishu,  vybrannuyu vami. Chtoby vosstanovit prezhnie optsii klaviatury ",
                                          "shchelknite na Vosstanovlenii." };
    const std::vector<std::string> f = TextWrap::FitParagraph(ru, Mono{5}, 443);
    CHECK(f.size() == 3);
    std::string joined;
    for (const std::string &l : f)
    {
        CHECK(Mono{5}(l) <= 443);
        CHECK(!l.empty() && l.front() != ' ' && l.back() != ' ');
        joined += (joined.empty() ? "" : " ") + l;
    }
    CHECK(joined == "Chtoby zamenit klavishu, otvechayushchuyu za opredelennoe deystvie, vyberite ego iz spiska, nazhmite Vvod, "
                    "i zatem nazhmite klavishu, vybrannuyu vami. Chtoby vosstanovit prezhnie optsii klaviatury shchelknite na "
                    "Vosstanovlenii.");
    // the same lines in a narrow font: as they are
    CHECK(TextWrap::FitParagraph(ru, Mono{3}, 443) == ru);
    // too much for three lines and no less cut off wrapped again: the lines as they are
    const std::vector<std::string> big = { std::string(60, 'a') + " " + std::string(60, 'b'), std::string(60, 'c'), std::string(60, 'd') };
    CHECK(TextWrap::FitParagraph(big, Mono{5}, 320) == big);
    // too much for three lines, as the 1998 German file in the 1998 look at 640x480 (its first and last lines both past
    // the edge): wrapped again only the last line runs over, by less
    const std::vector<std::string> de = { "aaaa bbbb cccc dddd eeee ffff gggg hh", "iiii jjjj kkkk", "llll mmmm nnnn oooo pppp qqqq rrrr ss" };
    const std::vector<std::string> d2 = TextWrap::FitParagraph(de, Mono{10}, 340);
    CHECK(d2 != de && d2.size() == 3 && Mono{10}(d2[0]) <= 340 && Mono{10}(d2[1]) <= 340);
    CHECK(d2[0] + " " + d2[1] + " " + d2[2] == "aaaa bbbb cccc dddd eeee ffff gggg hh iiii jjjj kkkk llll mmmm nnnn oooo pppp qqqq rrrr ss");
    // the English file in the same font: its first line is a word too long, wrapped again it fits
    const std::vector<std::string> en98 = TextWrap::FitParagraph(en, Mono{6}, 443);
    CHECK(en98 != en && en98.size() == 3);
    for (const std::string &l : en98)
        CHECK(Mono{6}(l) <= 443);
    // the words fit on fewer lines: the rest are empty (drawn blank)
    const std::vector<std::string> few = { std::string(60, 'x') + " y", "z", " " };
    const std::vector<std::string> h = TextWrap::FitParagraph(few, Mono{5}, 300);
    CHECK(h.size() == 3 && h[0] == std::string(60, 'x') && h[1] == "y z" && h[2].empty());
    // one word wider than the room: on a line of its own (cut by less), the rest below
    const std::vector<std::string> wide = { std::string(70, 'x') + " y", "z", " " };
    const std::vector<std::string> w2 = TextWrap::FitParagraph(wide, Mono{5}, 340);
    CHECK(w2.size() == 3 && w2[0] == std::string(70, 'x') && w2[1] == "y z" && w2[2].empty());
    // one line, or no room: unchanged
    CHECK(TextWrap::FitParagraph({ std::string(200, 'q') }, Mono{5}, 100) == std::vector<std::string>{ std::string(200, 'q') });
    CHECK(TextWrap::FitParagraph(ru, Mono{5}, 0) == ru);
}

static void Wrap()
{
    const std::string a = "Not all resolutions listed support all video cards. In some ";
    const std::string b = "instances, you may encounter a black screen.";
    // narrow font: both lines fit, nothing changes (the text as the .lng has it)
    auto r = TextWrap::WrapTwoLines(a, b, Mono{5}, 320);
    CHECK(r.first == a && r.second == b);
    // the 1998 look's wide font: the first line is too wide, so the split moves to the sentence end
    r = TextWrap::WrapTwoLines(a, b, Mono{6}, 320);
    CHECK(r.first == "Not all resolutions listed support all video cards.");
    CHECK(r.second == "In some instances, you may encounter a black screen.");
    CHECK(Mono{6}(r.first) <= 320 && Mono{6}(r.second) <= 320);
    // no sentence end that fits: the most even split where both fit
    r = TextWrap::WrapTwoLines("aaaa bbbb cccc dddd eeee ffff", "", Mono{10}, 160);
    CHECK(Mono{10}(r.first) <= 160 && Mono{10}(r.second) <= 160);
    CHECK(r.first + " " + r.second == "aaaa bbbb cccc dddd eeee ffff");
    // nothing fits: the most even split (least cut off), no words lost
    r = TextWrap::WrapTwoLines("aaaaaaaaaa bbbbbbbbbb cccccccccc", "", Mono{10}, 100);
    CHECK(r.first + " " + r.second == "aaaaaaaaaa bbbbbbbbbb cccccccccc");
    // empty second line stays empty when the first fits
    r = TextWrap::WrapTwoLines("short", "", Mono{10}, 100);
    CHECK(r.first == "short" && r.second.empty());
    // other languages: the German pair fits as it is at a wide font
    r = TextWrap::WrapTwoLines("Bitte beachten Sie, dass nicht alle Grafikkarten andere",
                               "Aufloesungen als 640x480 unterstuetzen.", Mono{5}, 320);
    CHECK(r.first == "Bitte beachten Sie, dass nicht alle Grafikkarten andere");
}

// the frame-rate number: a steady value per half second, a fresh start after a pause
static void Fps()
{
    for (int rate : {30, 60, 144, 240})
    {
        FpsMeter::Meter m;
        int changes = 0, lastShown = -1;
        double t = 1000.0;
        for (int i = 0; i < rate * 3; i++)   // three seconds
        {
            t += 1000.0 / rate;
            if ( m.Frame((uint32_t)t) )
                changes++;
            if ( m.shown >= 0 && m.shown != lastShown )
                lastShown = m.shown;
        }
        CHECK(m.shown >= rate - 2 && m.shown <= rate + 2);
        CHECK(changes <= 3);                  // settles at once, no flicker frame to frame
    }
    {
        // the value changes only when a window ends: frames inside a window leave it alone
        FpsMeter::Meter m;
        uint32_t t = 5000;
        for (int i = 0; i < 40; i++) { t += 16; m.Frame(t); }
        const int v = m.shown;
        CHECK(v > 0);
        int updates = 0;
        for (int i = 0; i < 60; i++) { t += 16; const int before = m.shown; m.Frame(t); updates += m.shown != before; }
        CHECK(updates <= 2);
        // a 3 s pause (a menu, a load): no huge or tiny value from the gap, a fresh window instead
        t += 3000;
        m.Frame(t);
        CHECK(m.shown == v);
        CHECK(m.frames == 0);
        for (int i = 0; i < 60; i++) { t += 10; m.Frame(t); }
        CHECK(m.shown >= 95 && m.shown <= 105);
    }
    {
        FpsMeter::Meter m;
        m.Frame(0);   // time 0 is a valid first frame
        CHECK(m.start == 1 && m.shown == -1);
    }
    CHECK(FpsMeter::Label(142) == "142 fps");
    CHECK(FpsMeter::Label(-3) == "0 fps");
    CHECK(FpsMeter::Label(123456) == "9999 fps");
    // its place (yw_game_ui.cpp yw_DrawFps): top right under the top bar; a long message line along the top or an
    // open Map in that corner moves it to a clear spot, never over either, inside the playfield
    for (int W : {640, 1280, 1720})
    {
        const int H = W * 3 / 4, up = 18, down = 40, fh = 16, gap = fh / 2, w = 70;
        const DisplayLayout::Box area(0, up, W, H - up - down);
        const DisplayLayout::Box want(W - w - gap, up + gap, w, fh);
        const DisplayLayout::Box msg(16, up + gap, W - 20, 3 * fh);              // three long message lines
        const DisplayLayout::Box map(W * 55 / 100, up, W * 45 / 100, (H - up - down) / 2);
        const DisplayLayout::Box cases[][2] = {{msg, msg}, {map, map}, {msg, map}};
        for (int c = 0; c < 3; c++)
        {
            const int n = c == 2 ? 2 : 1;
            DisplayLayout::Box spot;
            CHECK(DisplayFit::PlaceBox(want, area, cases[c], n, gap, &spot));
            for (int i = 0; i < n; i++)
                CHECK(!DisplayFit::Overlaps(spot, cases[c][i]));
            CHECK(DisplayFit::Inside(spot, area));
        }
    }
    // its tick box: in the Game group on the Options page, with its caption
    CHECK(OL::OnPage(OL::ID_SHOWFPS, OL::PAGE_MAIN) && OL::OnPage(OL::ID_CAP_SHOWFPS, OL::PAGE_MAIN));
    CHECK(OL::Find(OL::ID_SHOWFPS)->row > OL::Find(OL::ID_GAMEHEAD)->row);
}

// Beginner tips (Game group): Reset tips at the right of the "Game" heading, the Beginner tips box beside Show frame
// rate, both above the Enemy commanders row; ids of their own; the texts fit in English and at German length
static void Tips()
{
    using namespace OL;
    CHECK(OnPage(ID_TIPS, PAGE_MAIN) && OnPage(ID_CAP_TIPS, PAGE_MAIN) && OnPage(ID_TIPSRESET, PAGE_MAIN));
    CHECK(Find(ID_TIPSRESET)->row == Find(ID_GAMEHEAD)->row);
    CHECK(Find(ID_GAMEHEAD)->kind == K_TITLE && Find(ID_TIPSRESET)->kind == K_TITLEBTN);
    CHECK(Find(ID_TIPS)->row == Find(ID_SHOWFPS)->row && Find(ID_CAP_TIPS)->row == Find(ID_TIPS)->row);
    CHECK(Find(ID_SHOWFPS)->col == 0 && Find(ID_TIPS)->col == 1 && Find(ID_TIPS)->kind == K_BOX && Find(ID_CAP_TIPS)->kind == K_BOXCAP);
    CHECK(Find(ID_TIPS)->row < Find(ID_CMDR)->row);
    for (int id : {ID_TIPS, ID_CAP_TIPS, ID_TIPSRESET})
        CHECK(id != ID_TVMODE && id != ID_CMDR && id != ID_CAP_CMDR && id != ID_CMDR_HELP && id != ID_TUNING_LINE &&
              id != ID_TUNING_EDIT && id != ID_SHOWFPS && id != ID_CAP_SHOWFPS);
    for (int code : {CODE_TIPS_ON, CODE_TIPS_OFF, CODE_TIPSRESET})
        CHECK(code != CODE_SHOWFPS_ON && code != CODE_SHOWFPS_OFF && code != ID_TVMODE && code != ID_CMDR && code != ID_TUNING_EDIT);
    const Mono six{6};
    struct Texts { const char *head, *box, *reset, *done; };
    const Texts langs[] = {
        {"Game", "Beginner tips", "Reset tips", "Tips reset"},
        {"Spiel", "Tipps f\xc3\xbcr Einsteiger", "Tipps zur\xc3\xbc" "cksetzen", "Tipps zur\xc3\xbc" "ckgesetzt"},
    };
    for (int fontH = 12; fontH <= 16; fontH++)
    {
        const Metrics m = Metrics640(fontH);
        const Rect head = Place(*Find(ID_GAMEHEAD), m), reset = Place(*Find(ID_TIPSRESET), m);
        const Rect box = Place(*Find(ID_TIPS), m), cap = Place(*Find(ID_CAP_TIPS), m), fps = Place(*Find(ID_CAP_SHOWFPS), m);
        CHECK(head.x + head.w <= reset.x);                 // the heading and the button side by side
        CHECK(fps.x + fps.w <= box.x);                     // Show frame rate's caption ends before the tips box
        CHECK(box.x + box.w <= cap.x && cap.x + cap.w <= m.width);
        for (const Texts &t : langs)
        {
            CHECK(six(t.head) <= head.w);
            CHECK(six(t.box) <= cap.w);
            CHECK(six(t.reset) + 2 * 6 <= reset.w);
            CHECK(six(t.done) + 2 * 6 <= reset.w);
        }
    }
}

// the menus' side fill: cover crop, mirror coordinates, the blurred / darkened picture
static void Fill()
{
    using namespace Backdrop;
    auto near = [](float a, float b) { return a > b - 1e-4f && a < b + 1e-4f; };
    // a 4:3 picture on 21:9 / 32:9 screens: full width, the middle band of its height, proportions kept
    for (int sw : {2560, 3440, 5120})
    {
        const int sh = sw == 2560 ? 1080 : 1440;
        UV c = Cover(640, 480, sw, sh);
        CHECK(near(c.u0, 0) && near(c.u1, 1));
        const float band = c.v1 - c.v0;
        CHECK(near(band, (640.0f / 480.0f) / ((float)sw / sh)));
        CHECK(near(c.v0, 1.0f - c.v1));                                // centred
        CHECK(near((c.u1 - c.u0) * 640.0f / (band * 480.0f), (float)sw / sh));   // the screen's shape: no stretch
        // the same for the 3x painting
        UV c3 = Cover(1920, 1440, sw, sh);
        CHECK(near(c3.v0, c.v0) && near(c3.v1, c.v1));
    }
    // a narrower screen crops the sides
    UV t = Cover(640, 480, 1000, 1000);
    CHECK(near(t.v0, 0) && near(t.v1, 1) && t.u0 > 0 && near(t.u0, 1.0f - t.u1));
    // mirror: the box edge meets u 0 / 1, the screen edge reaches back barW / boxW into the picture
    UV l = MirrorLeft(760, 1920), r = MirrorRight(760, 1920);
    CHECK(near(l.u1, 0) && near(l.u0, 760.0f / 1920.0f));
    CHECK(near(r.u0, 1) && near(r.u1, 1.0f - 760.0f / 1920.0f));
    CHECK(near(MirrorLeft(3000, 1920).u0, 1.0f));                   // a bar wider than the box: capped
    // the blurred picture: kBlurW wide, the picture's shape, opaque, darkened to about 40 %
    std::vector<uint8_t> pic(640 * 480 * 4);
    for (int y = 0; y < 480; y++)
        for (int x = 0; x < 640; x++)
        {
            uint8_t *p = &pic[((size_t)y * 640 + x) * 4];
            p[0] = x < 320 ? 250 : 50;   // left half bright red
            p[1] = 200;
            p[2] = (uint8_t)(y * 255 / 479);
            p[3] = x % 7 ? 255 : 0;      // some transparent pixels: the fill is opaque anyway
        }
    int ow = 0, oh = 0;
    std::vector<uint8_t> b = MakeBlur(pic.data(), 640, 480, 640 * 4, &ow, &oh);
    CHECK(ow == kBlurW && oh == kBlurW * 480 / 640);
    CHECK(b.size() == (size_t)ow * oh * 4);
    bool opaque = true, dark = true;
    for (size_t i = 0; i < b.size(); i += 4)
    {
        opaque = opaque && b[i + 3] == 255;
        dark = dark && b[i + 1] <= 200 * kDim256 / 256 + 1;
    }
    CHECK(opaque && dark);
    CHECK(b[1] >= 200 * kDim256 / 256 - 2);                    // green 200 -> ~80 everywhere
    CHECK(b[0] > b[(size_t)(ow - 1) * 4]);                       // left stays redder than right after the blur
    // the left / right edge of the blur blends across the middle (soft, no hard line)
    const int mid = ow / 2;
    CHECK(b[(size_t)(mid - 1) * 4] < b[0] && b[(size_t)mid * 4] > b[(size_t)(ow - 1) * 4]);
    std::vector<uint8_t> m = MakeMirror(pic.data(), 640, 480, 640 * 4, &ow, &oh);
    CHECK(ow == 160 && oh == 120 && m.size() == (size_t)160 * 120 * 4 && m[3] == 255);
    // the side-fill looks: a (40 %) darker than b (65 %) darker than c (85 %); c darkens next to the box; d matches
    // the picture's edge brightness (clamped 75..100), shades next to the box and fades towards the outer edge
    {
        std::vector<uint8_t> grey(640 * 480 * 4, 0);
        for (size_t i = 0; i < grey.size(); i += 4) { grey[i] = grey[i + 1] = grey[i + 2] = 160; grey[i + 3] = 255; }
        const int sw = 3440, sh = 1440, bx = 760, bw = 1920;
        int tw = 0, th = 0, br = 0;
        auto colAt = [&](const std::vector<uint8_t> &t, int sx) {
            const UV uv = Cover(640, 480, sw, sh);
            const double u = uv.u0 + (uv.u1 - uv.u0) * (sx + 0.5) / sw;
            const int c = std::min(tw - 1, (int)(u * tw));
            return (int)t[((size_t)(th / 2) * tw + c) * 4];
        };
        std::vector<uint8_t> ta = MakeSideFill(grey.data(), 640, 480, 640 * 4, sw, sh, bx, bw, Variant('a'), &tw, &th, &br);
        CHECK(tw == kFillTexW && br == 40 && colAt(ta, 300) >= 62 && colAt(ta, 300) <= 66);   // 160 * 40 %
        std::vector<uint8_t> tb = MakeSideFill(grey.data(), 640, 480, 640 * 4, sw, sh, bx, bw, Variant('b'), &tw, &th, &br);
        CHECK(br == 65 && colAt(tb, 300) > colAt(ta, 300));
        std::vector<uint8_t> tc = MakeSideFill(grey.data(), 640, 480, 640 * 4, sw, sh, bx, bw, Variant('c'), &tw, &th, &br);
        CHECK(br == 85 && colAt(tc, 300) > colAt(tb, 300));
        CHECK(colAt(tc, bx - 2) < colAt(tc, 300));             // the gradient next to the box
        CHECK(colAt(tc, bx + bw + 1) < colAt(tc, sw - 300));
        std::vector<uint8_t> td = MakeSideFill(grey.data(), 640, 480, 640 * 4, sw, sh, bx, bw, Variant('d'), &tw, &th, &br);
        CHECK(br == 100);                                      // a flat picture: the fill matches it fully
        CHECK(colAt(td, bx - 2) < colAt(td, bx - 200));       // the short gradient next to the box
        CHECK(colAt(td, 5) < colAt(td, bx - 200));            // the vignette towards the outer edge
        CHECK(colAt(td, bx - 200) >= 140);                    // bright: a flat picture matches fully
        {
            // a picture with dark edges: the floor keeps the fill visible
            std::vector<uint8_t> dk(grey.size());
            for (size_t i = 0; i < dk.size(); i += 4) { dk[i] = dk[i + 1] = dk[i + 2] = ((i / 4) % 640 < 12 || (i / 4) % 640 > 627) ? 10 : 150; dk[i + 3] = 255; }
            MakeSideFill(dk.data(), 640, 480, 640 * 4, sw, sh, bx, bw, Variant('d'), &tw, &th, &br);
            CHECK(br == 75);
        }
        // a dark picture with brighter edges: the matched brightness follows the edges (clamped)
        for (int y = 0; y < 480; y++)
            for (int x = 0; x < 640; x++)
            {
                uint8_t *p = &grey[((size_t)y * 640 + x) * 4];
                p[0] = p[1] = p[2] = (x < 10 || x > 629) ? 200 : 40;
            }
        MakeSideFill(grey.data(), 640, 480, 640 * 4, sw, sh, bx, bw, Variant('d'), &tw, &th, &br);
        CHECK(br == 100);
        CHECK(ColumnGain(1000, bx, bw, sw, 80, Variant('d')) > 0.79);    // under the box: untouched
    }
    // a degenerate picture: nothing breaks
    std::vector<uint8_t> e = Downscale(nullptr, 0, 0, 0, 4, 4);
    CHECK(e.size() == 64);
}

int main()
{
    Fill();
    Fps();
    IdsOnce();
    WhereThingsAre();
    for (int f = 12; f <= 16; f++)
        Geometry(f);
    Wrap();
    WrapRows();
    IntroLines();
    Commander();
    Tips();
    std::printf("options_layout_test: %ld checks, %ld failures\n", checks, failures);
    return failures ? 1 : 0;
}
