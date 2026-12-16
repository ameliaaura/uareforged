// A player's language catalogue through the real loader (Locale::Text::LngFileLoad, src/locale/locale.cpp, with the
// real FSMgr file reader): what the catalogue is (language identity, decided once), a leading UTF-8 BOM, bad record
// ids, empty catalogues, a player's own text winning over the built-in translation, and texts whose printf-style
// conversions do not match the English ones. The test writes its catalogues to a temporary folder; uaOpenFile maps
// "locale:NAME.lng" there (as the game's "locale" prefix does) and StriCmp is the same case-insensitive compare.
//   c++ -std=c++14 -Wall -Itests/locale_stub -Isrc tests/locale_loader_test.cpp src/locale/locale.cpp \
//       src/locale/builtin.cpp src/locale/lang_de.cpp src/locale/lang_fr.cpp src/locale/lang_ru.cpp \
//       src/locale/lang_ja.cpp src/locale/default.cpp src/system/fsmgr.cpp src/save_safety.cpp \
//       -o locale_loader_test && ./locale_loader_test
#include "locale/locale.h"
#include "locale/builtin.h"
#include "font_txt.h"
#include "system/fsmgr.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <strings.h>
#include <unistd.h>

using namespace Locale;

static std::string g_dir;

FSMgr::FileHandle uaOpenFile(const std::string &path, const std::string &mode)
{
    std::string p = path;
    if ( p.compare(0, 7, "locale:") == 0 )
        p = g_dir + "/" + p.substr(7);
    return FSMgr::FileHandle(p, mode);
}

int StriCmp(const std::string &a, const std::string &b)
{
    return strcasecmp(a.c_str(), b.c_str());
}

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

static void Write(const std::string &name, const std::string &body)
{
    FILE *f = fopen((g_dir + "/" + name).c_str(), "wb");
    if ( f )
    {
        fwrite(body.data(), 1, body.size(), f);
        fclose(f);
    }
}

// what the game does for a language (ypaworld_func166): defaults, the name, the load, defaults again on failure
static bool Load(const std::string &name)
{
    Text::SetLangDefault();
    Text::SetLocaleName(name);
    const bool ok = Text::LngFileLoad("locale:" + name + ".lng");
    if ( !ok )
        Text::SetLangDefault();
    return ok;
}

static std::string Adv(uint32_t id)
{
    return Text::Advanced(id);
}

static std::string Line(int32_t id, const std::string &text)
{
    return std::to_string(id) + "  = " + text + "\n";
}

static const std::string kYesNoDE = Line(0, "Ja") + Line(1, "Nein");

// the built-in German text of an id (what a refused German override falls back to)
static std::string Builtin_(uint32_t adv)
{
    size_t n = 0;
    const Builtin::Entry *t = Builtin::Table(Builtin::LANG_GERMAN, &n);
    for ( size_t i = 0; i < n; i++ )
        if ( t[i].id == (int32_t)(LBL_ADVANCED + adv) )
            return t[i].text;
    return std::string("(none)");
}

static bool g_vr = false;
static bool Gate() { return !g_vr; }

int main()
{
    char tmpl[] = "/tmp/locale_loader_test.XXXXXX";
    const char *d = mkdtemp(tmpl);
    if ( !d )
    {
        printf("FAIL: no temporary folder\n");
        return 1;
    }
    g_dir = d;

    const std::string enKeys = DefaultStrings::Advanced[ADV_KEYS_1998];
    const int32_t kKeys = LBL_ADVANCED + ADV_KEYS_1998;

    // 1. the four languages by file name: built-in texts; a player's own text for an id wins
    Write("German.lng", kYesNoDE + Line(kKeys, "MEINE TASTEN"));
    Check(Load("German"), "German.lng loads");
    Check(Adv(ADV_KEYS_1998) == "MEINE TASTEN", "a player's own text for a new id wins over the built-in one");
    Check(Adv(ADV_KEYS_CUSTOM) == "TASTEN: EIGENE", "German: built-in translation where the catalogue has none");
    Check(!Text::English(), "German is not English");
    Check(std::string(Text::BuiltinCode()) == "de", "German: built-in code de");

    // 2. a catalogue saved as UTF-8 with BOM (the first record keeps its id; std::stol threw here before)
    Write("French.lng", std::string("\xEF\xBB\xBF") + Line(0, "Oui") + Line(1, "Non") + Line(kKeys, "TOUCHES PERSO"));
    Check(Load("French"), "French.lng with a BOM loads");
    Check(Text::Get(0, "Yes") == "Oui", "BOM: record 0 is read");
    Check(Adv(ADV_KEYS_1998) == "TOUCHES PERSO", "BOM: the player's override is kept");
    Check(std::string(Text::BuiltinCode()) == "fr", "BOM: French built-ins");

    // 3. bad record ids are skipped, never thrown: text, out of range, negative, trailing junk, huge
    Write("Russian.lng", std::string("; a comment line\nabc = x\n-5 = y\n12x = z\n99999999999999999999 = w\n2900 = v\n") +
                         Line(0, "\xd0\x94\xd0\xb0") + Line(1, "\xd0\x9d\xd0\xb5\xd1\x82") + "= nothing\n");
    Check(Load("Russian"), "Russian.lng with bad record ids loads");
    Check(Text::Get(0, "Yes") == "\xd0\x94\xd0\xb0", "bad ids: the valid record is kept");
    Check(Text::Get(12, "def") == "def", "bad ids: '12x' is not record 12");

    // 4. unsupported languages fall back to English, never to German: by name, and as a neutral LANGUAGE.lng
    Write("Dutch.lng", Line(0, "Ja") + Line(1, "Nee") + Line(83, "Invoerinstellingen"));
    Check(Load("Dutch"), "Dutch.lng loads");
    Check(Adv(ADV_KEYS_1998) == enKeys, "Dutch (by name): English for texts it lacks, not German");
    Check(!Text::English(), "Dutch is not English (keeps its own 1998 wordings)");
    Check(std::string(Text::BuiltinCode()).empty(), "Dutch: no built-ins");
    Write("Swedish.lng", Line(0, "Ja") + Line(1, "Nej"));
    Check(Load("Swedish") && Adv(ADV_KEYS_1998) == enKeys, "Swedish (by name): English fallback");
    Write("LANGUAGE.lng", Line(0, "Ja") + Line(1, "Nee"));
    Check(Load("LANGUAGE") && Adv(ADV_KEYS_1998) == enKeys, "Dutch as LANGUAGE.lng (Ja / Nee): English fallback");
    Write("LANGUAGE.lng", Line(0, "Ja") + Line(1, "Nej"));
    Check(Load("LANGUAGE") && Adv(ADV_KEYS_1998) == enKeys, "Swedish as LANGUAGE.lng (Ja / Nej): English fallback");
    Write("LANGUAGE.lng", kYesNoDE);
    Check(Load("LANGUAGE") && Adv(ADV_KEYS_CUSTOM) == "TASTEN: EIGENE", "a retail German LANGUAGE.lng (Ja / Nein): German");
    Check(!Text::English(), "a German LANGUAGE.lng is not English");
    Write("LANGUAGE.lng", Line(0, "\xe3\x81\xaf\xe3\x81\x84") + Line(1, "\xe3\x81\x84\xe3\x81\x84\xe3\x81\x88"));
    Check(Load("LANGUAGE") && std::string(Text::BuiltinCode()) == "ja", "a Japanese LANGUAGE.lng (hai / iie): Japanese");
    Write("LANGUAGE.lng", Line(0, "Yes") + Line(1, "No"));
    Check(Load("LANGUAGE") && Text::English() && Adv(ADV_KEYS_CUSTOM) == DefaultStrings::Advanced[ADV_KEYS_CUSTOM],
          "an English LANGUAGE.lng: English");

    // 5. explicit English stays English, even with a borrowed "Ja"
    Write("English.lng", kYesNoDE);
    Check(Load("English"), "English.lng loads");
    Check(Text::English() && Adv(ADV_KEYS_CUSTOM) == DefaultStrings::Advanced[ADV_KEYS_CUSTOM], "English.lng with Ja / Nein: English");

    // 6. empty or unusable catalogues select nothing (the defaults)
    Write("German.lng", "");
    Check(!Load("German"), "a zero-byte German.lng is not usable");
    Check(Text::English() && std::string(Text::BuiltinCode()).empty(), "zero-byte German.lng: English defaults, no built-ins");
    Write("German.lng", Line(0, "<>") + Line(1, "<>") + "garbage\n");
    Check(!Load("German"), "a German.lng with no text is not usable");
    Check(!Load("Missing"), "a missing catalogue is not usable");
    Check(Text::English() && Adv(ADV_KEYS_CUSTOM) == DefaultStrings::Advanced[ADV_KEYS_CUSTOM], "after a failed load: English");

    // 7. conversions: a player's text whose printf-style conversions or '|' parts differ from the English ones never
    //    gets through (the built-in translation stands in, else English); 1998 ids keep their own texts
    Write("German.lng", kYesNoDE +
          Line(LBL_ADVANCED + ADV_IMPORT_FOUND, "Profile: %s") +             // English %d
          Line(LBL_ADVANCED + ADV_IMPORT_WON, "%d gewonnen 100%") +           // stray %
          Line(LBL_ADVANCED + ADV_KEYASK_ITEM, "%s: %s") +                    // one missing
          Line(LBL_ADVANCED + ADV_FB_FAIL_RATE, "zu viele %s|Tageslimit") +   // %s moved to the other part
          Line(LBL_ADVANCED + ADV_IMPORT_DONE, "Kopiert: %s.") +               // fine
          Line(LBL_ADVANCED + ADV_CIN_BRIEFING, "Briefing: %999999999s") +   // English %s: same letter, own width
          Line(LBL_ADVANCED + ADV_FB_PROMPT, "%ls von %.1s Zeichen") +         // English %s %s: own length, precision
          Line(2110, "Wahrscheinlichkeit 92,7%.") +                           // a 1998 mission text
          Line(LBL_TODS + 7, "Tipp: 100% Wirkung."));                          // a 1998 tip of the day
    Check(Load("German"), "German.lng with bad conversions loads");
    Check(Adv(ADV_IMPORT_FOUND) == "Gefundene Profile: %d.", "wrong conversion type: the built-in German");
    Check(Adv(ADV_IMPORT_WON) == "%d gewonnen", "stray %: the built-in German");
    Check(Adv(ADV_KEYASK_ITEM) == "%s: %s (war %s)", "missing conversion: the built-in German");
    Check(Adv(ADV_FB_FAIL_RATE).find("Bitte in %s Minuten") != std::string::npos, "conversion moved across '|': the built-in German");
    Check(Adv(ADV_IMPORT_DONE) == "Kopiert: %s.", "a matching override is kept");
    Check(Adv(ADV_CIN_BRIEFING) == Builtin_(ADV_CIN_BRIEFING), "a width of its own: the built-in German");
    Check(Adv(ADV_FB_PROMPT) == Builtin_(ADV_FB_PROMPT), "a length or precision of its own: the built-in German");
    Check(Text::Get(2110, "x") == "Wahrscheinlichkeit 92,7%.", "1998 ids keep literal % signs");
    Check(Text::ToD(7, " ") == "Tipp: 100% Wirkung.", "the 1998 tips of the day keep literal % signs");
    Write("Dutch.lng", Line(0, "Ja") + Line(1, "Nee") + Line(LBL_ADVANCED + ADV_IMPORT_FOUND, "Profielen: %s"));
    Check(Load("Dutch") && Adv(ADV_IMPORT_FOUND) == DefaultStrings::Advanced[ADV_IMPORT_FOUND],
          "unsupported language, wrong conversion: English");

    // 9. NUL bytes inside a catalogue (a damaged or hand-edited file, read by FileHandle::ReadLine): a record that starts
    //    with one, one with a NUL inside its text, a line of NULs only; every record stays on its own line
    {
        std::string body = kYesNoDE;
        body += std::string("\0", 1) + Line(kKeys, "NUL VORN");
        body += Line(LBL_ADVANCED + ADV_KEYS_CUSTOM, std::string("MEINE\0 TASTEN", 13));
        body += Line(LBL_ADVANCED + ADV_KEYS_WASD, "WASD HIER");
        body += std::string("\0\0\0\n", 4);
        body += Line(LBL_ADVANCED + ADV_KEYS_KEEP, "BEHALTEN");
        Write("German.lng", body);
        Check(Load("German"), "German.lng with NUL bytes loads");
        Check(Adv(ADV_KEYS_1998) == "NUL VORN", "NUL: a record starting with a NUL byte is read");
        Check(Adv(ADV_KEYS_CUSTOM) == "MEINE TASTEN", "NUL: a NUL inside a text is dropped, the rest kept");
        Check(Adv(ADV_KEYS_WASD) == "WASD HIER", "NUL: the record after it is not glued on");
        Check(Adv(ADV_KEYS_KEEP) == "BEHALTEN", "NUL: a line of NUL bytes only is skipped");
    }

    // 10. long records: a multi-line mission briefing of any reasonable size loads exactly as before (an 8,447-byte,
    //     132-line record at id 2101); only a single record over what one drawn text can hold (Text::kMaxRecordBytes =
    //     65,535 bytes) gets the built-in text, for the port's texts and the 1998 ones
    {
        std::string rec = Line(2101, "");
        rec.erase(rec.size() - 1);                    // "2101  = " without the newline
        std::string expect;
        for (int i = 0; i < 132; i++)
        {
            char l[80];
            snprintf(l, sizeof(l), "Line %03d of the briefing: the enemy holds the river crossings and the old dam.", i);
            std::string line(l);
            line.resize(63, '.');
            rec += line + (i < 131 ? "\\\n" : "\n");
            expect += line + (i < 131 ? "\n" : "");
        }
        Check(expect.size() == 8447, "briefing: 8,447 bytes, " + std::to_string(expect.size()));
        const std::string big(Text::kMaxRecordBytes + 1, 'x'), atLimit(Text::kMaxRecordBytes, 'y');
        Write("German.lng", kYesNoDE + rec + Line(LBL_ADVANCED + ADV_KEYS_KEEP, big) + Line(83, std::string(70000, 'z')) +
                            Line(LBL_ADVANCED + ADV_KEYS_TAKE, atLimit) + Line(kKeys, "KURZ"));
        Check(Load("German"), "German.lng with long records loads");
        Check(Text::Get(2101, "def") == expect, "briefing 2101 (132 lines) loads byte for byte");
        Check(Adv(ADV_KEYS_KEEP) == Builtin_(ADV_KEYS_KEEP), "a port text over 65,535 bytes: the built-in German");
        Check(Text::Get(83, "def83") == "def83", "a 1998 text of 70,000 bytes: the built-in text");
        Check(Adv(ADV_KEYS_TAKE) == atLimit, "a record of exactly 65,535 bytes is kept");
        Check(Adv(ADV_KEYS_1998) == "KURZ", "the records around them are read");
        // a continued record (trailing backslash) that grows past the limit is refused too
        std::string cont = Line(LBL_ADVANCED + ADV_KEYS_KEEP, std::string(40000, 'a') + "\\");
        cont += std::string(40000, 'b') + "\n";
        Write("German.lng", kYesNoDE + cont + Line(kKeys, "DANACH"));
        Check(Load("German") && Adv(ADV_KEYS_KEEP) == Builtin_(ADV_KEYS_KEEP) && Adv(ADV_KEYS_1998) == "DANACH",
              "a continued record past 65,535 bytes: the built-in German");
    }

    // 11. the draw-command encoder's text (FontUA::add_txt, src/font_txt.h): its 16-bit count always matches the bytes
    //     written, whatever was put together; the reader skips exactly that and stays in step
    {
        Check(FontUA::TxtBytes("abc") == 3 && FontUA::TxtBytes(std::string(65535, 'a')) == 65535, "txt: up to 65535 whole");
        Check(FontUA::TxtBytes(std::string(70000, 'a')) == 65535, "txt: longer cut to 65535");
        const std::string cyr = std::string(65534, 'a') + "\xd0\x94" + "tail";   // a 2-byte letter across 65535
        Check(FontUA::TxtBytes(cyr) == 65534, "txt: never half a UTF-8 letter");
        for (size_t len : {(size_t)10, (size_t)65535, (size_t)65536, (size_t)200000})
        {
            const std::string t(len, 'q');
            std::vector<unsigned char> st;   // as add_txt + store_string write it, then the next command
            const size_t n = FontUA::TxtBytes(t);
            st.push_back(n & 0xFF); st.push_back((n >> 8) & 0xFF);
            st.insert(st.end(), t.begin(), t.begin() + n); st.push_back(0);
            st.push_back(0x2A);
            const size_t cnt = st[0] | (st[1] << 8);   // the reader: count, the bytes, the terminator, the next command
            Check(cnt == n && 2 + cnt + 1 < st.size() && st[2 + cnt + 1] == 0x2A, "txt: the stream stays in step at " + std::to_string(len));
        }
    }

    // 9. the Advanced block ends at ADV_MAX - 1: a catalogue's text for an id
    // past the old end (1199) is read; one past the table is skipped without harm; ids the catalogue lacks fall back
    // to the built-in English as before
    {
        // (the last text keeps the English one's conversions: a "%d" there must be in the catalogue's text too)
        const std::string last = std::string("LAATSTE ") + DefaultStrings::Advanced[ADV_MAX - 1];
        Write("Dutch.lng", Line(0, "Ja") + Line(1, "Nee") + Line(LBL_ADVANCED + 1250, "NIEUW 1250")
              + Line(LBL_ADVANCED + ADV_MAX - 1, last) + Line(LBL_ADVANCED + ADV_MAX, "VOORBIJ")
              + Line(LBL_ADVANCED + 1199, "OUD EINDE"));
        Check(Load("Dutch"), "a catalogue with ids past the old Advanced end loads");
        Check(Adv(1250) == "NIEUW 1250", "an id in the new range (1250) is read");
        Check(Adv(ADV_MAX - 1) == last, "the last id of the block is read");
        Check(Adv(1199) == "OUD EINDE", "the old last id (1199) is still read");
        Check(Text::Get(LBL_ADVANCED + ADV_MAX, "past") == "past", "an id past the table: the caller's default, not the file's text");
        Check(Adv(1300) == DefaultStrings::Advanced[1300], "an id the catalogue lacks: the built-in English (empty when unused)");
        Check(Adv(ADV_KEYS_CUSTOM) == DefaultStrings::Advanced[ADV_KEYS_CUSTOM], "a known id the catalogue lacks: English");
    }

    // 8. a desktop VR session (and the Quest build) keep the 0.8.5 behaviour: no built-ins, English() by name
    Text::SetBuiltinGate(Gate);
    g_vr = true;
    Write("LANGUAGE.lng", kYesNoDE);
    Check(Load("LANGUAGE"), "VR: German LANGUAGE.lng loads");
    Check(Adv(ADV_KEYS_CUSTOM) == DefaultStrings::Advanced[ADV_KEYS_CUSTOM], "VR: no built-in translation");
    Check(Text::English(), "VR: English() by the file name as in 0.8.5 (LANGUAGE)");
    Check(Text::Builtins().empty(), "VR: the font check sees no built-in texts");
    Write("German.lng", kYesNoDE);
    Check(Load("German") && !Text::Translated(LBL_ADVANCED + ADV_PAUSED), "VR: Reworded keeps the 1998 title (not Translated)");
    g_vr = false;
    Check(Text::Translated(LBL_ADVANCED + ADV_PAUSED) && Adv(ADV_PAUSED) == "Pause", "flat desktop: the built-in German again");
    Text::SetBuiltinGate(nullptr);

    std::string cmd = "rm -rf '" + g_dir + "'";
    if ( system(cmd.c_str()) != 0 )
        printf("note: could not remove %s\n", g_dir.c_str());
    printf("locale_loader_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
