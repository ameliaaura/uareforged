// The Options pages' layout (src/options_layout.h), their rows, keys and controller focus (src/options_pages.h) and
// the two-line message wrap (src/text_wrap.h).
// No SDL, no GL:
//   c++ -std=c++14 -Wall -Isrc tests/options_layout_test.cpp -o /tmp/olt && /tmp/olt
// and with -DUA_TEST_HOOKS (the test builds' recipe row is in the table then).
#include "options_layout.h"
#include "options_pages.h"
#include "live_settings.h"
#include "text_wrap.h"
#include "fps_meter.h"
#include "display_fit.h"
#include "backdrop.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace OL = OptionsLayout;
namespace OP = OptionsPages;

// every control of the pages (kItems and the controls the built rows place); without the test builds' recipe row
// when shipped is set (its slot counts as free)
static std::vector<OL::Item> Items(bool shipped)
{
    std::vector<OL::Item> v = OP::AllItems();
    if ( !shipped )
        return v;
    std::vector<OL::Item> out;
    for (const OL::Item &it : v)
    {
        const OP::Row *r = OP::ByButton(it.id);
        if ( !(r && (r->flags & OP::ROW_TEST)) )
            out.push_back(it);
    }
    return out;
}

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
    // main page: the main choices first, then the SOUND | GAME buttons, the stats row, OK
    for (int id : {ID_LOOK, ID_QUALITY, ID_RES, ID_WINDOWED, ID_ADVANCED, ID_TOSOUND, ID_TOGAME, ID_STATS, ID_BUG,
                   ID_OK, ID_CANCEL, ID_HELP})
        CHECK(OnPage(id, PAGE_MAIN));
    // the Sound page: the volumes, music, speakers, its Back
    for (int id : {ID_SOUNDHEAD, ID_CAP_VOL, ID_VOL, ID_VOLVAL, ID_CAP_MVOL, ID_MVOL, ID_MVOLVAL, ID_MUSIC, ID_CAP_MUSIC,
                   ID_STEREO, ID_CAP_STEREO, ID_SOUNDBACK})
        CHECK(OnPage(id, PAGE_SOUND));
    // the Game page: explosions, indicators, wall signatures, frame rate, tips, enemy commanders, its Back
    for (int id : {ID_GAMEHEAD, ID_TIPSRESET, ID_CAP_FX, ID_FX, ID_FXVAL, ID_ENEMYIND, ID_CAP_ENEMYIND, ID_WALLSIG,
                   ID_CAP_WALLSIG, ID_SHOWFPS, ID_CAP_SHOWFPS, ID_TIPS, ID_CAP_TIPS, ID_CAP_CMDR, ID_CMDR, ID_CMDR_HELP,
                   ID_GAMEBACK})
        CHECK(OnPage(id, PAGE_GAME));
    // the display / compatibility group
    for (int id : {ID_DEVICE, ID_16BIT, ID_SWMOUSE, ID_FARVIEW, ID_SKY, ID_ASPECT, ID_UISIZE, ID_HIGHDPI,
                   ID_MOVIEFILL, ID_BACK, ID_TOGFX})
        CHECK(OnPage(id, PAGE_DISPLAY));
    CHECK(Find(ID_LOOK)->row < Find(ID_RES)->row);
    CHECK(Find(ID_RES)->row < Find(ID_WINDOWED)->row);
    CHECK(Find(ID_WINDOWED)->row < Find(ID_ADVANCED)->row);
    CHECK(Find(ID_ADVANCED)->row < Find(ID_TOSOUND)->row);
    CHECK(Find(ID_TOSOUND)->row == Find(ID_TOGAME)->row && Find(ID_TOSOUND)->col == 0 && Find(ID_TOGAME)->col == 1);
    CHECK(Find(ID_TOSOUND)->kind == K_HALF && Find(ID_TOGAME)->kind == K_HALF);
    CHECK(Find(ID_SOUNDHEAD)->row < Find(ID_VOL)->row && Find(ID_VOL)->row < Find(ID_MVOL)->row);
    CHECK(Find(ID_MVOL)->row < Find(ID_MUSIC)->row && Find(ID_MUSIC)->row == Find(ID_STEREO)->row);
    CHECK(Find(ID_GAMEHEAD)->row < Find(ID_FX)->row);
    // the pages' Back buttons where the Display page has its own: the right half of the OK row
    for (int id : {ID_SOUNDBACK, ID_GAMEBACK, ID_BACK})
        CHECK(Find(id)->row == ROW_OK && Find(id)->kind == K_HALF && Find(id)->col == 1);
    // page buttons' click codes are their ids, and no other control uses them
    CHECK(CODE_TOSOUND == ID_TOSOUND && CODE_TOGAME == ID_TOGAME && CODE_SOUNDBACK == ID_SOUNDBACK && CODE_GAMEBACK == ID_GAMEBACK);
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
    const std::vector<OL::Item> all = Items(false);   // the built rows' controls too (the test row in test builds)
    for (int page : {OL::PAGE_MAIN, OL::PAGE_DISPLAY, OL::PAGE_SOUND, OL::PAGE_GAME})
    {
        for (size_t i = 0; i < all.size(); i++)
        {
            const OL::Item &a = all[i];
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
            for (size_t j = i + 1; j < all.size(); j++)
            {
                const OL::Item &b = all[j];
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
    CHECK(OnPage(ID_CMDR, PAGE_GAME) && OnPage(ID_CAP_CMDR, PAGE_GAME) && OnPage(ID_CMDR_HELP, PAGE_GAME));
    CHECK(OnPage(ID_TUNING_EDIT, PAGE_DISPLAY) && OnPage(ID_TUNING_LINE, PAGE_DISPLAY));
    CHECK(!OnPage(ID_TUNING_EDIT, PAGE_MAIN) && !OnPage(ID_TUNING_EDIT, PAGE_GAME));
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
        // the help line is the Game page's last used row (the free rows follow it)
        CHECK(help.y + fontH + m.rowStep <= m.bottomY + 3);
        for (const Item &it : Items(true))
            if ( it.page == PAGE_GAME && it.row >= 0 &&
                 !(OP::ByButton(it.id) && (OP::ByButton(it.id)->flags & OP::ROW_BUILT)) )   // (rows built from the recipe follow it)
                CHECK(it.row <= Find(ID_CMDR_HELP)->row);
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

// the campaign map's tips (src/campaign_ui.cpp): the .lng lines joined into one paragraph, then wrapped again.
// The German tips break words with a hyphen for the 1998 layout (locale/german.lng 2495, 2508, 2510).
static void JoinTips()
{
    using TextWrap::JoinLines;
    const std::string t2495 = "Tipp:  Wenn Sie die direkte Fahr- \nzeugsteuerung einer Einheit \xC3\xBC" "ber- \nnehmen, "
                              "dr\xC3\xBC" "cken Sie die Taste 'F', \num Schwadronen-F\xC3\xBChrer zu werden. \nJedes Ziel, auf das "
                              "Sie schie\xC3\x9F" "en, gilt \nals Ziel f\xC3\xBCr die gesamte Schwadron.";
    const std::string j = JoinLines(t2495);
    CHECK(j.find("Fahrzeugsteuerung") != std::string::npos);
    CHECK(j.find("\xC3\xBC" "bernehmen") != std::string::npos);
    CHECK(j.find("Fahr-") == std::string::npos && j.find("- ") == std::string::npos);
    CHECK(j.find("Schwadronen-F\xC3\xBChrer") != std::string::npos);    // a real hyphen inside a line stays
    CHECK(j.find("'F',  um") != std::string::npos);                       // other breaks: a space, as before
    CHECK(j.find('\n') == std::string::npos);
    // a word's shared ending before "und" keeps its hyphen and the space
    CHECK(JoinLines("Tipp:  Jeder Fahrzeugtyp hat seine Vor- \nund Nachteile. Wenn Sie Fahrzeuge \nerzeugen") ==
          "Tipp:  Jeder Fahrzeugtyp hat seine Vor- und Nachteile. Wenn Sie Fahrzeuge  erzeugen");
    // before a capital the hyphen stays and the parts join
    CHECK(JoinLines("Wenn Sie im Schwadronen- \nManager eine Einheit") == "Wenn Sie im Schwadronen-Manager eine Einheit");
    CHECK(JoinLines("mit Ghargoil 1- \nKampfhelikoptern") == "mit Ghargoil 1-Kampfhelikoptern");
    // a dash between words is a dash, not a broken word (locale/german.lng 2509 has one inside a line)
    CHECK(JoinLines("Teufel, ja - \neines der besten") == "Teufel, ja -  eines der besten");
    CHECK(JoinLines("Sp\xC3\xA4her - sie sind") == "Sp\xC3\xA4her - sie sind");
    // small letters with accents and Cyrillic join too; English, French and Russian tips have none of these breaks
    CHECK(JoinLines("Vorg\xC3\xA4n- \ngern") == "Vorg\xC3\xA4ngern");
    CHECK(JoinLines("Energie- \n\xC3\xBC" "ber") == "Energie\xC3\xBC" "ber");
    CHECK(JoinLines("\xD0\xBF\xD0\xBE- \n\xD0\xB4\xD0\xB0") == "\xD0\xBF\xD0\xBE\xD0\xB4\xD0\xB0");
    CHECK(JoinLines("\xD0\x9F\xD0\xBE- \n\xD0\x94\xD0\xB0") == "\xD0\x9F\xD0\xBE-\xD0\x94\xD0\xB0");   // capital: joined, hyphen kept
    // edge cases: a hyphen at the very end, a break at the start, a line that is only a hyphen
    CHECK(JoinLines("Ende-\n") == "Ende- ");
    CHECK(JoinLines("\nAnfang") == " Anfang");
    CHECK(JoinLines("- \nwort") == "-  wort");
    CHECK(JoinLines("a\r\nb") == "a  b");
    // wrapped again in a narrow box: no line ends in a broken word and every word is kept
    const std::vector<std::string> l = TextWrap::WrapLines(j, Mono{6}, 230, 7);
    std::string back;
    for (const std::string &x : l)
    {
        CHECK(Mono{6}(x) <= 230 || x.find(' ') == std::string::npos);
        CHECK(x.empty() || x.back() != '-');
        back += (back.empty() ? "" : " ") + x;
    }
    CHECK(l.size() >= 3 && back.find("Fahrzeugsteuerung einer Einheit") != std::string::npos);

    // every tip of the five shipped languages (run from the source folder): after joining, no word is left broken
    // ("- " before a small letter) other than before a shared ending's "und"
    int files = 0, tips = 0;
    for (const char *name : {"locale/language.lng", "locale/german.lng", "locale/french.lng", "locale/russian.lng",
                             "locale/japanese.lng"})
    {
        FILE *f = std::fopen(name, "rb");
        if ( !f )
            continue;
        files++;
        char buf[8192];
        while ( std::fgets(buf, sizeof(buf), f) )
        {
            const int id = std::atoi(buf);
            const char *eq = std::strchr(buf, '=');
            if ( id < 2490 || id > 2512 || !eq )
                continue;
            tips++;
            std::string text(eq + 1);
            while ( !text.empty() && (text.back() == '\n' || text.back() == '\r') )
                text.pop_back();
            for (char &c : text)
                if ( c == '\\' )
                    c = '\n';   // as src/locale/locale.cpp reads a .lng line
            const std::string joined = JoinLines(text);
            for (size_t at = joined.find("- "); at != std::string::npos; at = joined.find("- ", at + 1))
            {
                size_t w = at + 1;
                while ( w < joined.size() && joined[w] == ' ' )
                    w++;
                const bool broken = at > 0 && joined[at - 1] != ' ' && TextWrap::SmallLetterAt(joined, w) &&
                                    joined.compare(w, 4, "und ") != 0;
                CHECK(!broken);
                if ( broken )
                    std::printf("  %s %d: %s\n", name, id, joined.substr(at > 20 ? at - 20 : 0, 40).c_str());
            }
        }
        std::fclose(f);
    }
    if ( files )
        CHECK(tips >= files * 20);
    else
        std::printf("note: locale/*.lng not found (run from the source folder to check every shipped tip)\n");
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
    CHECK(OL::OnPage(OL::ID_SHOWFPS, OL::PAGE_GAME) && OL::OnPage(OL::ID_CAP_SHOWFPS, OL::PAGE_GAME));
    CHECK(OL::Find(OL::ID_SHOWFPS)->row > OL::Find(OL::ID_GAMEHEAD)->row);
}

// Beginner tips (Game group): Reset tips at the right of the "Game" heading, the Beginner tips box beside Show frame
// rate, both above the Enemy commanders row; ids of their own; the texts fit in English and at German length
static void Tips()
{
    using namespace OL;
    CHECK(OnPage(ID_TIPS, PAGE_GAME) && OnPage(ID_CAP_TIPS, PAGE_GAME) && OnPage(ID_TIPSRESET, PAGE_GAME));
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

// Room for later rows: each page that gets new rows has at least 6 free rows, empty, above the stats / OK row
// at 640x480 with every menu font, and a block of spare button ids no control uses
static void RoomForRows()
{
    using namespace OL;
    CHECK(kFreeRowsCount == 3);
    std::set<int> pagesWithRoom;
    for (size_t f = 0; f < kFreeRowsCount; f++)
    {
        const FreeRows &fr = kFreeRows[f];
        pagesWithRoom.insert(fr.page);
        CHECK(fr.last - fr.first + 1 >= 6);
        CHECK(fr.lastId - fr.firstId + 1 >= (fr.page == PAGE_GAME ? 8 : 10));   // 10 per page; the Game page gave 2 to a row
        for (const Item &it : Items(true))
        {
            if ( it.page == fr.page && it.row >= 0 )
                CHECK(it.row < fr.first || it.row > fr.last);    // the free rows are empty
            CHECK(it.id < fr.firstId || it.id > fr.lastId);       // the spare ids are unused
        }
        for (int fontH = 12; fontH <= 16; fontH++)
        {
            const Metrics m = Metrics640(fontH);
            CHECK(RowY(fr.last, m) + fontH <= m.bottomY);        // the last free row stays above the stats row
        }
        // the spare ids are clear of every click code the Options pages use (1100-1149 the 1998 codes, 1240-1298,
        // 1310-1313 the page buttons, 1401-1456 the ADVANCED page) and of each other block
        CHECK(fr.firstId > 1313 && fr.lastId < 1401);
        for (size_t g = 0; g < kFreeRowsCount; g++)
            if ( g != f )
                CHECK(fr.lastId < kFreeRows[g].firstId || fr.firstId > kFreeRows[g].lastId);
        for (size_t r = 0; r < OP::kRowCount; r++)
            if ( !(OP::kRows[r].flags & OP::ROW_TEST) )
                CHECK(OP::kRows[r].onCode < fr.firstId || OP::kRows[r].onCode > fr.lastId);
    }
    CHECK(pagesWithRoom.count(PAGE_MAIN) && pagesWithRoom.count(PAGE_SOUND) && pagesWithRoom.count(PAGE_GAME));
    // a new row in the first free slot of each page: a slider row and a box row fit and clash with nothing
    for (int fontH = 12; fontH <= 16; fontH++)
    {
        const Metrics m = Metrics640(fontH);
        for (size_t f = 0; f < kFreeRowsCount; f++)
        {
            const Item probe[] = {{9001, kFreeRows[f].page, kFreeRows[f].first, K_SLIDLAB, 0},
                                  {9002, kFreeRows[f].page, kFreeRows[f].first, K_SLIDER, 0},
                                  {9003, kFreeRows[f].page, kFreeRows[f].first, K_SLIDVAL, 0},
                                  {9004, kFreeRows[f].page, kFreeRows[f].last, K_BOX, 1},
                                  {9005, kFreeRows[f].page, kFreeRows[f].last, K_BOXCAP, 1}};
            for (const Item &p : probe)
            {
                const Rect pr = Place(p, m);
                CHECK(pr.w > 0 && pr.x + pr.w <= m.width);
                for (const Item &it : Items(true))
                    if ( it.page == p.page && !KeepsOwnPlace(it) )
                        CHECK(!Overlap(pr, Place(it, m), fontH));
            }
        }
    }
    // the page buttons and Back fit in every language at 640x480 (6 px a character, a letter's room each side;
    // "Klang" / "Son" / "Звук" / Japanese is 4 characters at most of double width)
    const Mono six{6};
    for (int fontH = 12; fontH <= 16; fontH++)
    {
        const Metrics m = Metrics640(fontH);
        const int w = Place(*Find(ID_TOSOUND), m).w;
        CHECK(Place(*Find(ID_TOGAME), m).w == w || Place(*Find(ID_TOGAME), m).w == w + 1);
        for (const char *t : {"Sound", "Game", "Back", "Klang", "Spiel", "Zur\xc3\xbc" "ck", "Retour", "\xd0\x9d\xd0\xb0\xd0\xb7\xd0\xb0\xd0\xb4"})
            CHECK(six(t) + 2 * 6 <= w);
    }
}

// a stand-in for whoever owns the values
struct FakeHost : public OP::Host
{
    std::map<int, int> value;
    std::set<int> unusable;
    std::vector<int> clicks;
    bool Usable(const OP::Row &r) override { return !unusable.count(r.key); }
    int Get(const OP::Row &r) override { return value[r.key]; }
    void Set(const OP::Row &r, int v) override { value[r.key] = v; }
    void Click(const OP::Row &r) override { clicks.push_back(r.onCode); }
    std::vector<int> pages;
    void OpenPage(const OP::Row &, int page) override { pages.push_back(page); }
};

// The page model: every row is drawn by controls of its own page, kinds have what they need, the moved rows keep
// their ids and click codes (the profile and the clicks are unchanged)
static void PageModel()
{
    std::set<int> keys;
    for (size_t i = 0; i < OP::kRowCount; i++)
    {
        const OP::Row &r = OP::kRows[i];
        CHECK(keys.insert(r.key).second);
        CHECK(r.key == (int)i);                              // listed in RowKey order (reading order)
        CHECK(OP::Find(r.key) == &r);
        // its controls: kItems' or, for a built row, its own (RowItems)
        OL::Item own[3];
        const size_t nOwn = OP::RowItems(r, own);
        auto findItem = [&](int id) -> const OL::Item * {
            for (size_t k = 0; k < nOwn; k++)
                if ( own[k].id == id )
                    return &own[k];
            return OL::Find(id);
        };
        const OL::Item *c = findItem(r.control), *l = findItem(r.label);
        CHECK(c && l);
        CHECK(((r.flags & OP::ROW_BUILT) != 0) == (nOwn > 0));
        if ( r.flags & OP::ROW_BUILT )
            CHECK(!OL::Find(r.control) && !OL::Find(r.label));   // a built row is in ONE place: not in kItems
        if ( c && l )
        {
            CHECK(c->page == r.page && l->page == r.page);  // the row's controls are on its page
            CHECK(c->row == l->row);                         // caption and control on one row
        }
        CHECK(r.caption.block != OP::TXT_NONE);
        switch ( r.kind )
        {
        case OP::KIND_TOGGLE:
            CHECK(r.onCode > 0 && r.offCode > 0 && r.onCode != r.offCode);
            CHECK(c && c->kind == OL::K_BOX);
            CHECK(r.setting != OP::SET_NONE);
            CHECK(OP::EventOf(r, r.onCode) == OP::EV_TICK && OP::EventOf(r, r.offCode) == OP::EV_UNTICK);
            break;
        case OP::KIND_SLIDER:
        {
            CHECK(r.min < r.max && r.step > 0 && r.step <= r.max - r.min);
            CHECK(c && c->kind == OL::K_SLIDER);
            CHECK(r.setting != OP::SET_NONE);
            // the number beside it and its three events are part of the row
            const OL::Item *v = findItem(r.value);
            CHECK(v && v->kind == OL::K_SLIDVAL && v->row == c->row && v->page == r.page);
            CHECK(r.onCode && r.offCode && r.moveCode && r.onCode != r.offCode && r.onCode != r.moveCode && r.offCode != r.moveCode);
            CHECK(OP::EventOf(r, r.onCode) == OP::EV_PRESS && OP::EventOf(r, r.moveCode) == OP::EV_MOVE &&
                  OP::EventOf(r, r.offCode) == OP::EV_RELEASE);
            break;
        }
        case OP::KIND_PAGE:
        case OP::KIND_BACK:
            CHECK(r.onCode > 0 && r.target != r.page && r.target != OL::PAGE_NONE && r.target < OL::PAGE_COUNT);
            CHECK(r.setting == OP::SET_NONE);
            // a page of this button set opens through the row's target; ADVANCED (its own button set) is the host's
            CHECK((OP::EventOf(r, r.onCode) == OP::EV_PAGE) == OP::InSetPage(r.target));
            break;
        default:
            if ( r.kind == OP::KIND_CYCLE && r.setting != OP::SET_NONE )
            {
                // a cycle of the table: named values, stepped by its own click through the table
                CHECK(r.onCode > 0 && r.count > 1 && r.names && r.max == r.count - 1);
                CHECK(OP::EventOf(r, r.onCode) == OP::EV_CYCLE);
                for (int v = 0; v < r.count; v++)
                    CHECK(OP::CycleName(r, v).block != OP::TXT_NONE);
            }
            else
            {
                CHECK(r.onCode > 0 && r.setting == OP::SET_NONE);
                CHECK(OP::EventOf(r, r.onCode) == OP::EV_NONE);   // the host's own click
            }
            break;
        }
        CHECK(r.applies >= OP::APPLIES_AT_ONCE && r.applies <= OP::APPLIES_MIXED);
        // each code belongs to one row only
        for (int code : {r.onCode, r.offCode, r.moveCode})
        {
            OP::Event ev;
            if ( code && OP::EventOf(r, code) != OP::EV_NONE )
                CHECK(OP::ByCode(code, &ev) == &r);
        }
    }
    CHECK(keys.size() == (size_t)OP::ROW_COUNT);
    // the moved rows keep their 1998 ids and click codes
    struct Was { int key, control, on, off; };
    const Was was[] = {
        {OP::ROW_SOUNDVOL, 1152, 0, 0}, {OP::ROW_MUSICVOL, 1154, 0, 0}, {OP::ROW_MUSIC, 1164, 1128, 1129},
        {OP::ROW_STEREO, 1151, 1112, 1111}, {OP::ROW_FX, 1159, 0, 0}, {OP::ROW_ENEMYIND, 1163, 1126, 1127},
        {OP::ROW_WALLSIG, 1175, 1140, 1141}, {OP::ROW_SHOWFPS, 1276, 1280, 1281}, {OP::ROW_TIPS, 1278, 1283, 1284},
        {OP::ROW_CMDR, 1294, 1294, 0}, {OP::ROW_TIPSRESET, 1282, 1282, 0}, {OP::ROW_WINDOWED, 1166, 1130, 1131},
    };
    for (const Was &w : was)
    {
        const OP::Row *r = OP::Find(w.key);
        CHECK(r && r->control == w.control);
        if ( r && r->kind != OP::KIND_SLIDER )
            CHECK(r->onCode == w.on && r->offCode == w.off);
    }
    // the sliders' 1998 events (yw.cpp): press / move / release and their numbers
    struct SliderWas { int key, value, press, move, release; };
    for (const SliderWas &w : {SliderWas{OP::ROW_FX, 1158, 1108, 1110, 1109}, SliderWas{OP::ROW_SOUNDVOL, 1153, 1115, 1116, 1117},
                               SliderWas{OP::ROW_MUSICVOL, 1155, 1118, 1119, 1120}})
    {
        const OP::Row *r = OP::Find(w.key);
        CHECK(r && r->value == w.value && r->onCode == w.press && r->moveCode == w.move && r->offCode == w.release);
    }
    // one row per setting
    std::set<int> settings;
    for (size_t i = 0; i < OP::kRowCount; i++)
        if ( OP::kRows[i].setting != OP::SET_NONE )
            CHECK(settings.insert(OP::kRows[i].setting).second);
    // when a change applies (SCOPE item 11): LOOK after a restart (F10 previews it), QUALITY partly after a restart
    CHECK(OP::Find(OP::ROW_LOOK)->applies == OP::APPLIES_AFTER_RESTART);
    CHECK(OP::Find(OP::ROW_QUALITY)->applies == OP::APPLIES_MIXED);
    for (int k : {OP::ROW_RES, OP::ROW_TVMODE, OP::ROW_WALLSIG, OP::ROW_TIPS, OP::ROW_CMDR})
        CHECK(OP::Find(k)->applies == OP::APPLIES_NEXT_MISSION);
    for (int k : {OP::ROW_WINDOWED, OP::ROW_SOUNDVOL, OP::ROW_MUSICVOL, OP::ROW_MUSIC, OP::ROW_STEREO, OP::ROW_FX,
                  OP::ROW_ENEMYIND, OP::ROW_SHOWFPS, OP::ROW_TIPSRESET, OP::ROW_STATS, OP::ROW_BUG})
        CHECK(OP::Find(k)->applies == OP::APPLIES_AT_ONCE);
    CHECK(OP::AppliesNote(OP::APPLIES_MIXED).id == Locale::ADV_OPTPAGE_PARTLY_RESTART);
    // the 1998 sliders' ranges (yw.cpp builds them so)
    CHECK(OP::Find(OP::ROW_SOUNDVOL)->min == 1 && OP::Find(OP::ROW_SOUNDVOL)->max == 127);
    CHECK(OP::Find(OP::ROW_FX)->min == 0 && OP::Find(OP::ROW_FX)->max == 16);
    // every row on the Sound and Game pages, and every control of those pages a player can use, has a row
    for (const OL::Item &it : Items(false))
    {
        const bool usable = it.kind == OL::K_BOX || it.kind == OL::K_SLIDER || it.kind == OL::K_VALUE ||
                            it.kind == OL::K_LIST || it.kind == OL::K_TITLEBTN ||
                            ((it.kind == OL::K_FULL || it.kind == OL::K_HALF || it.kind == OL::K_LOOK ||
                              it.kind == OL::K_QUALITY) && it.id != OL::ID_TITLE && it.id != OL::ID_TXT3);
        if ( (it.page == OL::PAGE_MAIN || it.page == OL::PAGE_SOUND || it.page == OL::PAGE_GAME) &&
             (usable || it.id == OL::ID_TVMODE) )
            CHECK(OP::ByButton(it.id) != nullptr);
    }
    // each page button opens a page that has rows, and its page's Back comes back to it
    CHECK(OP::Opener(OL::PAGE_SOUND) == OP::Find(OP::ROW_TOSOUND));
    CHECK(OP::Opener(OL::PAGE_GAME) == OP::Find(OP::ROW_TOGAME));
    CHECK(OP::Find(OP::ROW_SOUNDBACK)->target == OL::PAGE_MAIN && OP::Find(OP::ROW_GAMEBACK)->target == OL::PAGE_MAIN);
    CHECK(OP::Find(OP::ROW_SOUNDBACK)->kind == OP::KIND_BACK && OP::Find(OP::ROW_GAMEBACK)->kind == OP::KIND_BACK);
    // a Back is never an opener: entering a page does not put the focus on its Back, leaving it puts the focus on
    // the button that opened it
    CHECK(OP::Opener(OL::PAGE_MAIN) == nullptr);
    // the notes for a change that does not take effect at once
    CHECK(OP::AppliesNote(OP::APPLIES_AT_ONCE).block == OP::TXT_NONE);
    CHECK(OP::AppliesNote(OP::APPLIES_NEXT_MISSION).id == Locale::ADV_OPTPAGE_NEXT_MISSION);
    CHECK(OP::AppliesNote(OP::APPLIES_AFTER_RESTART).id == Locale::ADV_OPTPAGE_AFTER_RESTART);
    CHECK(OP::AppliesNote(OP::APPLIES_RELOADS_MISSION).id == Locale::ADV_OPTPAGE_RELOADS);
    CHECK(Locale::ADV_OPTPAGE_SOUND_HINT >= 540 && Locale::ADV_OPTPAGE_KEYS_HINT <= 549);
}

// The keys and the controller: Up / Down walk the page's usable rows in reading order and wrap, Left / Right step
// values, Enter clicks; Enter with no row chosen is not the handler's (it stays OK)
static void KeysWalk()
{
    FakeHost h;
    int focus = -1;
    // Enter / Left / Right with nothing chosen: not the handler's
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_ENTER, h) == OP::RES_NONE);
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_LEFT, h) == OP::RES_NONE && focus == -1);
    // Sound page, top to bottom: sound volume, music volume, music, swap, Back, then round again
    const int soundOrder[] = {OP::ROW_SOUNDVOL, OP::ROW_MUSICVOL, OP::ROW_MUSIC, OP::ROW_STEREO, OP::ROW_SOUNDBACK, OP::ROW_SOUNDVOL};
    for (int want : soundOrder)
    {
        CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_DOWN, h) == OP::RES_MOVED);
        CHECK(focus == want);
    }
    // Up from the first row: the last
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_UP, h) == OP::RES_MOVED && focus == OP::ROW_SOUNDBACK);
    // a slider: Left / Right by its step, clamped; Enter does nothing to it
    focus = OP::ROW_SOUNDVOL;
    h.value[OP::ROW_SOUNDVOL] = 100;
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_RIGHT, h) == OP::RES_CHANGED && h.value[OP::ROW_SOUNDVOL] == 108);
    for (int i = 0; i < 10; i++)
        OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_RIGHT, h);
    CHECK(h.value[OP::ROW_SOUNDVOL] == 127);
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_RIGHT, h) == OP::RES_USED);   // at the end: no change, key used
    for (int i = 0; i < 40; i++)
        OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_LEFT, h);
    CHECK(h.value[OP::ROW_SOUNDVOL] == 1);
    // Enter on a chosen slider changes nothing but is used up: it must never fall through to OK
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_ENTER, h) == OP::RES_USED && h.value[OP::ROW_SOUNDVOL] == 1);
    // a tick box: Enter, Left and Right flip it
    focus = OP::ROW_MUSIC;
    h.value[OP::ROW_MUSIC] = 1;
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_ENTER, h) == OP::RES_CHANGED && h.value[OP::ROW_MUSIC] == 0);
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_LEFT, h) == OP::RES_CHANGED && h.value[OP::ROW_MUSIC] == 1);
    // Back: Enter opens its target page (no click code); Left / Right do nothing to it
    focus = OP::ROW_SOUNDBACK;
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_RIGHT, h) == OP::RES_USED && h.pages.empty());
    CHECK(OP::Handle(OL::PAGE_SOUND, focus, OP::KEY_ENTER, h) == OP::RES_CHANGED);
    CHECK(h.clicks.empty() && h.pages.size() == 1 && h.pages[0] == OL::PAGE_MAIN);
    // SOUND / GAME / ADVANCED open their targets
    h.pages.clear();
    for (int k : {OP::ROW_TOSOUND, OP::ROW_TOGAME, OP::ROW_ADVANCED})
    {
        focus = k;
        OP::Handle(OL::PAGE_MAIN, focus, OP::KEY_ENTER, h);
    }
    CHECK((h.pages == std::vector<int>{OL::PAGE_SOUND, OL::PAGE_GAME, OL::PAGE_ADVANCED}) && h.clicks.empty());
    // a cycle button (Enemy commanders): Enter and Right step it on (its own click), Left does nothing (one way)
    focus = OP::ROW_CMDR;
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_LEFT, h) == OP::RES_USED && h.clicks.empty());
    OP::Handle(OL::PAGE_GAME, focus, OP::KEY_RIGHT, h);
    OP::Handle(OL::PAGE_GAME, focus, OP::KEY_ENTER, h);
    CHECK(h.clicks.size() == 2 && h.clicks[0] == OL::ID_CMDR && h.clicks[1] == OL::ID_CMDR);
    // rows that are greyed or not built are skipped (QUALITY under the 1998 look; Beginner tips where not built)
    focus = OP::ROW_LOOK;
    h.unusable.insert(OP::ROW_QUALITY);
    CHECK(OP::Handle(OL::PAGE_MAIN, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_RES);
    focus = OP::ROW_SHOWFPS;
    h.unusable.insert(OP::ROW_TIPS);
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_CMDR);
    // a chosen row that went grey counts as none: Down takes the first row again
    focus = OP::ROW_TIPS;
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_TIPSRESET);
    // a focus left from another page counts as none
    focus = OP::ROW_MUSIC;
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_ENTER, h) == OP::RES_NONE && focus == -1);
    // the Options page's walk reaches every button, SOUND and GAME included, and OK / Cancel / Help last
    h.unusable.clear();
    focus = -1;
    std::vector<int> mainWalk;
    for (int i = 0; i < 13; i++)
    {
        OP::Handle(OL::PAGE_MAIN, focus, OP::KEY_DOWN, h);
        mainWalk.push_back(focus);
    }
    const std::vector<int> wantMain = {OP::ROW_LOOK, OP::ROW_QUALITY, OP::ROW_RES, OP::ROW_TVMODE, OP::ROW_WINDOWED,
                                       OP::ROW_ADVANCED, OP::ROW_TOSOUND, OP::ROW_TOGAME, OP::ROW_STATS, OP::ROW_BUG,
                                       OP::ROW_OK, OP::ROW_CANCEL, OP::ROW_HELP};
    CHECK(mainWalk == wantMain);
    // a page with no usable row: nothing moves (the Display page is not described here)
    focus = -1;
    CHECK(OP::Handle(OL::PAGE_DISPLAY, focus, OP::KEY_DOWN, h) == OP::RES_NONE && focus == -1);
    // reading order: a row's controls come after the rows above it on screen
    for (size_t i = 1; i < OP::kRowCount; i++)
    {
        const OP::Row &a = OP::kRows[i - 1], &b = OP::kRows[i];
        if ( a.page != b.page )
            continue;
        // where a row's control sits: kItems', or its own slot for a built row
        auto at = [](const OP::Row &r, OL::Item *out) {
            OL::Item own[3];
            const size_t n = OP::RowItems(r, own);
            for (size_t k = 0; k < n; k++)
                if ( own[k].id == r.control )
                    *out = own[k];
            if ( !n )
                *out = *OL::Find(r.control);
        };
        OL::Item xa{}, xb{};
        at(a, &xa);
        at(b, &xb);
        const OL::Item *ia = &xa, *ib = &xb;
        auto order = [](int row) { return row == OL::ROW_BOTTOM ? 100 : row == OL::ROW_OK ? 101 : row; };
        CHECK(order(ia->row) <= order(ib->row));
        if ( ia->row == ib->row && ia->kind != OL::K_FULL )
            CHECK(ia->col <= ib->col || ia->kind == OL::K_LABEL || ia->kind == OL::K_TITLE);
    }
}

// The in-mission Settings page (src/live_settings.h) in the same shape: its rows as a table of its own, the same
// handler, a host that would call the in-mission menu's routines. Shows a paused mission can use the model as is.
static void LiveSettingsAsRows()
{
    enum { PAGE_LIVE = LiveSettings::PAGE_LIVE };
    // its own settings (SET_COUNT + n: a menu's own Setting ids beside the Options ones), its buttons' codes 101..104
    const OP::Row live[] = {
        OP::Button(LiveSettings::ROW_BACKGROUND, PAGE_LIVE, OP::KIND_CYCLE, OP::APPLIES_AT_ONCE, OP::Adv(Locale::ADV_BACKGROUND),
                   OP::Adv(Locale::ADV_BACKGROUND_HINT), 101, 101, 101),
        OP::Toggle(LiveSettings::ROW_SYNC, PAGE_LIVE, OP::APPLIES_AT_ONCE, OP::Adv(Locale::ADV_SCREEN_SYNC),
                   OP::Adv(Locale::ADV_SCREEN_SYNC_HINT), OP::SET_COUNT + 1, 102, 102, 1, 2),
        OP::Button(LiveSettings::ROW_FPSLIMIT, PAGE_LIVE, OP::KIND_CYCLE, OP::APPLIES_AT_ONCE, OP::Adv(Locale::ADV_FPSLIMIT),
                   OP::Adv(Locale::ADV_FPSLIMIT_HINT), 103, 103, 103),
        OP::Button(LiveSettings::ROW_BACK, PAGE_LIVE, OP::KIND_BACK, OP::APPLIES_AT_ONCE, OP::Adv(Locale::ADV_GFX_BASIC),
                   OP::kNoText, 104, 104, 104, LiveSettings::PAGE_MAIN),
    };
    const OP::Table t = {live, sizeof(live) / sizeof(live[0])};
    // the rows the build has (BuildRows order) are the table's order
    const std::vector<int> rows = LiveSettings::Rows(true, true, true);
    CHECK(rows.size() == t.count);
    for (size_t i = 0; i < rows.size() && i < t.count; i++)
        CHECK(t.rows[i].key == rows[i]);
    FakeHost h;
    int focus = -1;
    std::vector<int> walk;
    for (int i = 0; i < 5; i++)
    {
        CHECK(OP::Handle(PAGE_LIVE, focus, OP::KEY_DOWN, h, t) == OP::RES_MOVED);
        walk.push_back(focus);
    }
    CHECK((walk == std::vector<int>{LiveSettings::ROW_BACKGROUND, LiveSettings::ROW_SYNC, LiveSettings::ROW_FPSLIMIT,
                                     LiveSettings::ROW_BACK, LiveSettings::ROW_BACKGROUND}));
    // a build without some rows (no Screen sync): the host says the row is not usable, the walk skips it
    h.unusable.insert(LiveSettings::ROW_SYNC);
    focus = LiveSettings::ROW_BACKGROUND;
    CHECK(OP::Handle(PAGE_LIVE, focus, OP::KEY_DOWN, h, t) == OP::RES_MOVED && focus == LiveSettings::ROW_FPSLIMIT);
    // In background / Frame rate limit step by a click (the routine the menu calls today); Screen sync flips;
    // Back clicks its code; all at once (no note)
    h.unusable.clear();
    focus = LiveSettings::ROW_SYNC;
    CHECK(OP::Handle(PAGE_LIVE, focus, OP::KEY_ENTER, h, t) == OP::RES_CHANGED && h.value[LiveSettings::ROW_SYNC] == 1);
    focus = LiveSettings::ROW_FPSLIMIT;
    OP::Handle(PAGE_LIVE, focus, OP::KEY_RIGHT, h, t);
    focus = LiveSettings::ROW_BACK;
    OP::Handle(PAGE_LIVE, focus, OP::KEY_ENTER, h, t);
    CHECK((h.clicks == std::vector<int>{103}));                       // Frame rate limit stepped by its own action
    CHECK((h.pages == std::vector<int>{LiveSettings::PAGE_MAIN}));    // Back opened its target
    for (size_t i = 0; i < t.count; i++)
        CHECK(OP::AppliesNote(t.rows[i].applies).block == OP::TXT_NONE);
    CHECK(OP::Find(LiveSettings::ROW_FPSLIMIT, t) == &live[2]);
    CHECK(OP::Opener(LiveSettings::PAGE_MAIN, t) == nullptr);   // its Back opens nothing new
}

// The tick boxes as the title shell keeps them (src/button.cpp): drawn and toggled by the mouse through FLAG_PRESSED;
// every mouse press clears FLAG_DOWN across the page. The host reads what the box shows, so a box ticked by the mouse
// is cleared by a key and the reverse, on every modelled box.
struct WidgetHost : public FakeHost
{
    enum { PRESSED = 1, DOWN = 4 };
    std::map<int, int> flags;     // by button id
    void MousePress(int id)       // a left click on a box: the page's mouse-down, then the box's own toggle
    {
        for (auto &f : flags)
            f.second &= ~DOWN;
        flags[id] ^= PRESSED;
    }
    int Get(const OP::Row &r) override { return (flags[r.control] & PRESSED) ? 1 : 0; }   // as OptionsRowGet
    void Set(const OP::Row &r, int v) override                                           // as OptionsRowSet / SetState
    {
        if ( v )
            flags[r.control] |= PRESSED | DOWN;
        else
            flags[r.control] &= ~(PRESSED | DOWN);
    }
};

static void BoxHandoff()
{
    int boxes = 0;
    for (size_t i = 0; i < OP::kRowCount; i++)
    {
        const OP::Row &r = OP::kRows[i];
        if ( r.kind != OP::KIND_TOGGLE )
            continue;
        boxes++;
        for (int start : {0, 1})
        {
            // mouse first, then the key: back to where it started
            WidgetHost h;
            h.Set(r, start);
            h.MousePress(r.control);
            CHECK(h.Get(r) == !start);
            int focus = r.key;
            CHECK(OP::Handle(r.page, focus, OP::KEY_ENTER, h) == OP::RES_CHANGED);
            CHECK(h.Get(r) == start);
            // a mouse press elsewhere on the page (it clears every box's FLAG_DOWN) changes nothing the key reads
            h.MousePress(9999);
            CHECK(h.Get(r) == start);
            // the key first, then the mouse
            CHECK(OP::Handle(r.page, focus, OP::KEY_RIGHT, h) == OP::RES_CHANGED && h.Get(r) == !start);
            h.MousePress(r.control);
            CHECK(h.Get(r) == start);
        }
    }
#if !defined(UA_VR_ENABLED) && !defined(__ANDROID__)
    CHECK(boxes == 12);  // Windowed, Music, Swap, Enemy indicators, Wall signatures, Show frame rate, Beginner tips, Stuck aircraft,
                         // Co-op awards, Hide invite codes, Show pings, Turn the Host Station
#else
    CHECK(boxes == 11);  // the same without Stuck aircraft (never in VR builds)
#endif
}

// The real Options tables over a host that is not the title shell: a paused mission keeps values by Setting (no
// button ids, no click codes), opens pages by their target and shows the applies note of what does not apply at once
struct MissionHost : public OP::Host
{
    std::map<int, int> bySetting;          // its own storage
    std::vector<int> pages;
    std::vector<int> actions;              // rows whose own action ran (CYCLE / ACTION / LIST)
    int page = OL::PAGE_MAIN;
    bool Usable(const OP::Row &r) override { return r.page == page && !(r.flags & OP::ROW_TEST); }
    int Get(const OP::Row &r) override { return bySetting[r.setting]; }
    void Set(const OP::Row &r, int v) override { bySetting[r.setting] = v; }
    void Click(const OP::Row &r) override { actions.push_back(r.key); }
    void OpenPage(const OP::Row &, int p) override { pages.push_back(p); page = p; }
};

static void MissionHostOnRealTables()
{
    MissionHost h;
    h.bySetting[OP::SET_SOUND_VOLUME] = 100;
    h.bySetting[OP::SET_MUSIC] = 1;
    int focus = -1;
    // Options: walk to SOUND and open it
    while ( focus != OP::ROW_TOSOUND )
        OP::Handle(h.page, focus, OP::KEY_DOWN, h);
    CHECK(OP::Handle(h.page, focus, OP::KEY_ENTER, h) == OP::RES_CHANGED && h.page == OL::PAGE_SOUND);
    // the Sound page's rows reach the host's storage by Setting
    focus = -1;
    OP::Handle(h.page, focus, OP::KEY_DOWN, h);
    CHECK(focus == OP::ROW_SOUNDVOL);
    OP::Handle(h.page, focus, OP::KEY_LEFT, h);
    CHECK(h.bySetting[OP::SET_SOUND_VOLUME] == 92);
    OP::Handle(h.page, focus, OP::KEY_DOWN, h);
    OP::Handle(h.page, focus, OP::KEY_DOWN, h);
    CHECK(focus == OP::ROW_MUSIC);
    OP::Handle(h.page, focus, OP::KEY_ENTER, h);
    CHECK(h.bySetting[OP::SET_MUSIC] == 0);
    // Back by its target
    focus = OP::ROW_SOUNDBACK;
    OP::Handle(h.page, focus, OP::KEY_ENTER, h);
    CHECK(h.page == OL::PAGE_MAIN);
    // the Game page: Enemy commanders runs its own action; every value row has a Setting the host can store
    focus = OP::ROW_TOGAME;
    OP::Handle(h.page, focus, OP::KEY_ENTER, h);
    CHECK(h.page == OL::PAGE_GAME);
    focus = OP::ROW_CMDR;
    OP::Handle(h.page, focus, OP::KEY_ENTER, h);
    CHECK(h.actions.size() == 1 && h.actions[0] == OP::ROW_CMDR);
    CHECK((h.pages == std::vector<int>{OL::PAGE_SOUND, OL::PAGE_MAIN, OL::PAGE_GAME}));
    // what the mission shows beside a row: no note for what applies at once, the right note otherwise
    for (size_t i = 0; i < OP::kRowCount; i++)
    {
        const OP::Row &r = OP::kRows[i];
        const OP::Text n = OP::AppliesNote(r.applies);
        CHECK((n.block == OP::TXT_NONE) == (r.applies == OP::APPLIES_AT_ONCE));
        if ( r.kind == OP::KIND_TOGGLE || r.kind == OP::KIND_SLIDER )
            CHECK(r.setting > OP::SET_NONE && r.setting < OP::SET_COUNT);
    }
    // a mouse event of the mission's own controls finds the same rows (it may give them any ids; the table's are the
    // title shell's): the event meaning comes from the row, not from the shell
    OP::Event ev;
    CHECK(OP::ByCode(1115, &ev) == OP::Find(OP::ROW_SOUNDVOL) && ev == OP::EV_PRESS);
    CHECK(OP::ByCode(1129, &ev) == OP::Find(OP::ROW_MUSIC) && ev == OP::EV_UNTICK);
    CHECK(OP::ByCode(OL::CODE_TOGAME, &ev) == OP::Find(OP::ROW_TOGAME) && ev == OP::EV_PAGE);
    CHECK(OP::ByCode(1143, &ev) == nullptr && ev == OP::EV_NONE);   // ADVANCED: another button set, the host's
    CHECK(OP::ByCode(1124, &ev) == nullptr);                         // OK: the host's own action
}

// The same contract from a host that is not the title shell, with rows added later by the recipe: a cycle with
// named values and a live slider that Cancel puts back, beside the real Options rows; mouse events dispatched into
// the host through the table, a page change and the focus after it through the model
struct LiveMissionHost : public OP::Host
{
    std::map<int, int> staged;     // by Setting: what OK would apply
    std::map<int, int> heard;      // by Setting: what the player hears / sees now (the live preview)
    int page = OL::PAGE_MAIN;
    std::vector<int> pages;
    bool Usable(const OP::Row &r) override { return r.page == page; }
    int Get(const OP::Row &r) override { return staged[r.setting]; }
    void Set(const OP::Row &r, int v) override
    {
        staged[r.setting] = v;
        if ( r.flags & OP::ROW_LIVE )
            heard[r.setting] = v;   // previewed at once
    }
    void Click(const OP::Row &) override {}
    void OpenPage(const OP::Row &, int p) override { pages.push_back(p); page = p; }
};

static void MissionHostCycleLiveCancel()
{
    enum { SET_LANE_CYCLE = OP::SET_COUNT + 1, SET_LANE_VOICE, ROW_LANE_CYCLE = 100, ROW_LANE_VOICE };
    static const OP::Text names[] = {OP::Adv(Locale::ADV_OPTPAGE_AT_ONCE), OP::Adv(Locale::ADV_OPTPAGE_NEXT_MISSION),
                                     OP::Adv(Locale::ADV_OPTPAGE_AFTER_RESTART)};
    std::vector<OP::Row> rows(OP::kRows, OP::kRows + OP::kRowCount);
    rows.push_back(OP::BuiltCycle(ROW_LANE_CYCLE, OL::PAGE_SOUND, OP::APPLIES_AFTER_RESTART, OP::Adv(Locale::ADV_OPT_SOUND),
                                  OP::kNoText, SET_LANE_CYCLE, names, 3, 1320, 5, -1));
    rows.push_back(OP::BuiltSlider(ROW_LANE_VOICE, OL::PAGE_SOUND, OP::APPLIES_AT_ONCE, OP::Adv(Locale::ADV_OPT_SOUND),
                                   OP::kNoText, SET_LANE_VOICE, 1321, 6, 0, 127, 8, OP::ROW_LIVE));
    const OP::Table t = {rows.data(), rows.size()};
    LiveMissionHost h;
    h.staged[OP::SET_SOUND_VOLUME] = h.heard[OP::SET_SOUND_VOLUME] = 100;
    h.staged[SET_LANE_VOICE] = h.heard[SET_LANE_VOICE] = 64;
    // the page change by the row's target, and the focus after it from the model
    int focus = OP::ROW_TOSOUND;
    CHECK(OP::Handle(h.page, focus, OP::KEY_ENTER, h, t) == OP::RES_CHANGED && h.page == OL::PAGE_SOUND);
    focus = OP::FocusAfterPage(OL::PAGE_MAIN, OL::PAGE_SOUND, focus, h, t);
    CHECK(focus == OP::ROW_SOUNDVOL);
    // the pages open: the live rows' values are kept for Cancel
    int snap[OP::SET_COUNT + 8] = {};
    for (int &v : snap)
        v = -1;
    // (a host with its own Settings beyond SET_COUNT keeps them itself; the shared Snapshot covers SET_COUNT)
    OP::Snapshot(h, snap, t);
    CHECK(snap[OP::SET_SOUND_VOLUME] == 100);
    const int voiceAtOpen = h.Get(rows.back());
    // the cycle: keys and its own mouse click step it through the table, wrapping, Left does nothing
    focus = ROW_LANE_CYCLE;
    CHECK(OP::Handle(h.page, focus, OP::KEY_RIGHT, h, t) == OP::RES_CHANGED && h.staged[SET_LANE_CYCLE] == 1);
    CHECK(OP::Handle(h.page, focus, OP::KEY_LEFT, h, t) == OP::RES_USED && h.staged[SET_LANE_CYCLE] == 1);
    OP::Event ev;
    const OP::Row *cr = OP::ByCode(1320, &ev, t);
    CHECK(cr && cr->key == ROW_LANE_CYCLE && ev == OP::EV_CYCLE);
    CHECK(cr && OP::Dispatch(*cr, ev, h) && h.staged[SET_LANE_CYCLE] == 2);
    CHECK(cr && OP::Dispatch(*cr, ev, h) && h.staged[SET_LANE_CYCLE] == 0);
    CHECK(cr && OP::CycleName(*cr, 2).id == Locale::ADV_OPTPAGE_AFTER_RESTART);
    CHECK(OP::AppliesNote(cr ? cr->applies : 0).id == Locale::ADV_OPTPAGE_AFTER_RESTART);
    // a production tick box and page button through the same dispatch
    const OP::Row *mr = OP::ByCode(1129, &ev, t);
    CHECK(mr && OP::Dispatch(*mr, ev, h) && h.staged[OP::SET_MUSIC] == 0);
    // live sliders: the production sound volume and a new row's voice volume heard at once while they change
    focus = OP::ROW_SOUNDVOL;
    OP::Handle(h.page, focus, OP::KEY_LEFT, h, t);
    focus = ROW_LANE_VOICE;
    OP::Handle(h.page, focus, OP::KEY_RIGHT, h, t);
    OP::Handle(h.page, focus, OP::KEY_RIGHT, h, t);
    CHECK(h.heard[OP::SET_SOUND_VOLUME] == 92 && h.heard[SET_LANE_VOICE] == 80);
    // Cancel: the shared rule puts the production live row back; the new row (its Setting beyond SET_COUNT here)
    // through the host's own copy of the same rule
    CHECK(OP::CancelLive(h, snap, t) >= 1);
    CHECK(h.heard[OP::SET_SOUND_VOLUME] == 100 && h.staged[OP::SET_SOUND_VOLUME] == 100);
    h.Set(rows.back(), voiceAtOpen);
    CHECK(h.heard[SET_LANE_VOICE] == 64);
    // a tick box is not live: Cancel leaves it to the host's discard of the staged copy
    CHECK(h.staged[OP::SET_MUSIC] == 0);
    // Back by its target, the focus back on SOUND
    focus = OP::ROW_SOUNDBACK;
    OP::Handle(h.page, focus, OP::KEY_ENTER, h, t);
    focus = OP::FocusAfterPage(OL::PAGE_SOUND, OL::PAGE_MAIN, focus, h, t);
    CHECK(h.page == OL::PAGE_MAIN && focus == OP::ROW_TOSOUND);
    CHECK((h.pages == std::vector<int>{OL::PAGE_SOUND, OL::PAGE_MAIN}));
    CHECK(OP::FocusAfterPage(OL::PAGE_MAIN, OL::PAGE_SOUND, -1, h, t) == -1);   // no row chosen: none after
}

// The recipe's proof: test builds carry one row made by the recipe alone (one kRows line, a host value). It places
// its own controls in a free slot, fits, has its events and is reachable by keys. Release builds do not have it.
static void RecipeRow()
{
#ifdef UA_TEST_HOOKS
    const OP::Row *r = OP::Find(OP::ROW_TESTSLIDER);
    CHECK(r && (r->flags & OP::ROW_BUILT) && (r->flags & OP::ROW_TEST) && r->kind == OP::KIND_SLIDER);
    if ( !r )
        return;
    OL::Item it[3];
    CHECK(OP::RowItems(*r, it) == 3);
    CHECK(it[0].id == 1353 && it[1].id == 1354 && it[2].id == 1355);
    for (const OL::Item &i : it)
        CHECK(i.page == OL::PAGE_GAME && i.row == 15 && !OL::Find(i.id));
    // in the Game page's free rows and its spare ids
    const OL::FreeRows &fr = OL::kFreeRows[2];
    CHECK(fr.page == OL::PAGE_GAME && r->slot >= fr.first && r->slot <= fr.last);
    CHECK(r->label >= fr.firstId && r->value <= fr.lastId);
    // its events
    OP::Event ev;
    CHECK(OP::ByCode(1354, &ev) == r && ev == OP::EV_PRESS);
    CHECK(OP::ByCode(1355, &ev) == r && ev == OP::EV_MOVE);
    CHECK(OP::ByCode(1353, &ev) == r && ev == OP::EV_RELEASE);
    CHECK(r->flags & OP::ROW_LIVE);
    // the recipe's cycle: one line too, in Game row 14 the whole width, its click is its next value
    const OP::Row *c = OP::Find(OP::ROW_TESTCYCLE);
    CHECK(c && c->kind == OP::KIND_CYCLE && (c->flags & OP::ROW_BUILT) && c->count == 3);
    if ( c )
    {
        OL::Item ci[3];
        CHECK(OP::RowItems(*c, ci) == 1 && ci[0].id == 1352 && ci[0].row == 14 && ci[0].kind == OL::K_FULL);
        CHECK(OP::ByCode(1352, &ev) == c && ev == OP::EV_CYCLE);
    }
    // keys reach them after Enemy commanders (Stuck aircraft on the desktop), the co-op rows, Show pings and Turn the Host
    // Station, before Back
    FakeHost h;
    int focus = OP::ROW_CMDR;
#if !defined(UA_VR_ENABLED) && !defined(__ANDROID__)
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_FLYREC);
#endif
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_COOPAWARDS);
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_HIDECODES);
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_SEATCOLOURS);
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_PINGS);
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_TURNING);
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_TESTCYCLE);
    h.value[OP::ROW_TESTCYCLE] = 2;
    OP::Handle(OL::PAGE_GAME, focus, OP::KEY_ENTER, h);
    CHECK(h.value[OP::ROW_TESTCYCLE] == 0 && h.clicks.empty());   // wraps; set through the table, not a click
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_TESTSLIDER);
    h.value[OP::ROW_TESTSLIDER] = 10;
    OP::Handle(OL::PAGE_GAME, focus, OP::KEY_RIGHT, h);
    CHECK(h.value[OP::ROW_TESTSLIDER] == 12);
    CHECK(OP::Handle(OL::PAGE_GAME, focus, OP::KEY_DOWN, h) == OP::RES_MOVED && focus == OP::ROW_GAMEBACK);
    std::printf("options_layout_test: the recipe row is in (test build)\n");
#else
    for (size_t i = 0; i < OP::kRowCount; i++)
        CHECK(!(OP::kRows[i].flags & OP::ROW_TEST));   // a release build has no test row
#endif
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
    JoinTips();
    for (int f = 12; f <= 16; f++)
        Geometry(f);
    Wrap();
    WrapRows();
    IntroLines();
    Commander();
    Tips();
    RoomForRows();
    PageModel();
    KeysWalk();
    LiveSettingsAsRows();
    BoxHandoff();
    MissionHostOnRealTables();
    MissionHostCycleLiveCancel();
    RecipeRow();
    std::printf("options_layout_test: %ld checks, %ld failures\n", checks, failures);
    return failures ? 1 : 0;
}
