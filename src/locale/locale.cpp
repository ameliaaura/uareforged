#include "locale.h"
#include "builtin.h"
#include "format_sig.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>

#include "world/consts.h"
#include "system/fsmgr.h"
#include "utils.h"

// every Advanced id has its slot: a text block past the table would quietly show English in every language
static_assert(World::CVLocaleStringsNumber >= (size_t)(Locale::LBL_ADVANCED + Locale::ADV_MAX), "the text table is shorter than the Advanced block");

namespace Locale {

std::string Text::_localeName;
std::vector<std::string> Text::_localeStrings(World::CVLocaleStringsNumber);
std::vector<std::string> Text::_builtinStrings(World::CVLocaleStringsNumber);
int Text::_builtinLang = Builtin::LANG_NONE;
int Text::_identity = Builtin::ID_ENGLISH;
bool (*Text::_builtinGate)() = nullptr;

void Text::SetLangDefault()
{
    for( std::string &s : _localeStrings )
        s.clear();
    for( std::string &s : _builtinStrings )
        s.clear();
    _builtinLang = Builtin::LANG_NONE;
    _identity = Builtin::ID_ENGLISH;

    _localeName = "default";
}

// After a usable .lng is loaded: what it is (once, from its name and its Yes / No), and the built-in
// translations when it is one of the four languages with a table.
void Text::PickBuiltin()
{
    for( std::string &s : _builtinStrings )
        s.clear();

    const Builtin::Catalogue c = Builtin::Identify(_localeName, _localeStrings[0], _localeStrings[1]);
    _identity = c.id;
    _builtinLang = c.id == Builtin::ID_TABLE ? c.lang : Builtin::LANG_NONE;

    size_t n = 0;
    const Builtin::Entry *t = Builtin::Table((Builtin::Lang)_builtinLang, &n);
    for ( size_t i = 0; i < n; i++ )
    {
        if ( t[i].id >= 0 && (size_t)t[i].id < _builtinStrings.size() && t[i].text )
            _builtinStrings[t[i].id] = t[i].text;
    }
}

const char *Text::BuiltinCode()
{
    return Builtin::Code((Builtin::Lang)_builtinLang);
}

// The Quest / Android build and a desktop VR session keep exactly the 1998-catalogue behaviour of 0.8.5:
// no built-in translations, and English() by the file name as before (their menus were not part of this work).
bool Text::BuiltinsOn()
{
#ifdef __ANDROID__
    return false;
#else
    return !_builtinGate || _builtinGate();
#endif
}

void Text::SetBuiltinGate(bool (*allowed)())
{
    _builtinGate = allowed;
}

const std::vector<std::string> &Text::Builtins()
{
    static const std::vector<std::string> none;
    return BuiltinsOn() ? _builtinStrings : none;
}

// A retired .lng entry is an editor marker, not text: "<>" (cleared at load
// time) or "<OBSOLETE>". Some translations pad it, so compare the trimmed
// string — an untrimmed "<OBSOLETE> " used to reach the screen verbatim.
static bool IsRetiredMarker(const std::string &s)
{
    size_t b = s.find_first_not_of(" \t");
    if ( b == std::string::npos )
        return true; // whitespace only — nothing to show

    size_t e = s.find_last_not_of(" \t");
    const std::string body = s.substr(b, e - b + 1);

    // "<>" is the other placeholder the shipped .lng files use for a slot with
    // nothing in it — every unused id in the 2400+ block carries it. It is
    // never something to put on screen, so it falls through to the built-in
    // default exactly like <OBSOLETE> does. Without this a port addition that
    // claims a free id gets a checkbox captioned "<>".
    return !StriCmp(body, "<OBSOLETE>") || body == "<>";
}

std::string Text::Get(int32_t id, const std::string &def)
{
    if ( id < 0 || (size_t)id >= _localeStrings.size() )
        return def; // past the table: the built-in English text, never an exception
    const std::string &tmp = _localeStrings[id];
    const std::string &bi = _builtinStrings[id];
    const bool biOn = !bi.empty() && BuiltinsOn();
    // Retired ids in the shipped .lng files carry the "<OBSOLETE>" marker;
    // never show the marker itself, fall back to the built-in default
    // (e.g. the Language button on the title screen, id 86 -> "LOCALE").
    // No text in the player's .lng: the port's own translation for this language, else English.
    const bool own = !tmp.empty() && !IsRetiredMarker(tmp);
    const std::string &cand = own ? tmp : (biOn ? bi : def);
    // The port's texts (the ADV block) go to printf-style and part-splitting helpers: a text whose
    // conversions (with their width, precision and length) or '|' parts differ from the English one (a fan
    // catalogue with a stray "%", a missing "%s", a "%999s") never reaches them; the built-in translation stands in, else English. The 1998 ids keep their
    // own texts exactly as before (mission texts carry literal "92,7%").
    // The 1998 tips of the day (LBL_TODS..) sit inside that block but are only drawn, never formatted, and one
    // of them says "100% efficient": they are 1998 ids too.
    const bool tod = id >= LBL_TODS && id <= LBL_TODS + 22;
    if ( &cand != &def && id >= LBL_ADVANCED && !tod && !FormatSig::Matches(cand, def) )
    {
        if ( own && biOn && FormatSig::Matches(bi, def) )
            return bi;
        return def;
    }
    return cand;
}

bool Text::Translated(int32_t id)
{
    if ( Has(id) )
        return true;
    return id >= 0 && (size_t)id < _builtinStrings.size() && !_builtinStrings[id].empty() && BuiltinsOn();
}

bool Text::Has(int32_t id)
{
    if ( id < 0 || (size_t)id >= _localeStrings.size() )
        return false;
    const std::string &tmp = _localeStrings[id];
    return !tmp.empty() && !IsRetiredMarker(tmp);
}

bool Text::English()
{
    if ( !BuiltinsOn() ) // Quest / desktop VR: the 0.8.5 rule, by the file name
        return _localeName.empty() || !StriCmp(_localeName, "language") || !StriCmp(_localeName, "default") ||
               !StriCmp(_localeName, "english");
    return _identity == Builtin::ID_ENGLISH;
}

// One record id: decimal (or 0x hex, as std::stol with base 0 took before), the whole token, in the table.
static int32_t RecordId(const std::string &tok, size_t tableSize)
{
    if ( tok.empty() )
        return -1;
    const char *b = tok.c_str();
    char *e = nullptr;
    errno = 0;
    const long v = strtol(b, &e, 0);
    if ( e == b || *e != '\0' || errno == ERANGE || v < 0 || (size_t)v >= tableSize )
        return -1;
    return (int32_t)v;
}

bool Text::LngFileLoad(const std::string &filename)
{
    FSMgr::FileHandle fil = uaOpenFile(filename, "r");
    if ( !fil.OK() )
        return false;

    bool multiline = false;
    int32_t strid = -1;
    std::string buf;
    bool firstLine = true;
    size_t usable = 0; // records with a text (a zero-byte or garbage file selects nothing)
    
    while (fil.ReadLine(&buf))
    {
        size_t lend = buf.find_first_of("\n\r");
        if (lend != std::string::npos)
            buf.erase(lend);
        // a catalogue saved as "UTF-8 with BOM" (common editors): one leading byte order mark is not text
        if ( firstLine && buf.compare(0, 3, "\xEF\xBB\xBF") == 0 )
            buf.erase(0, 3);
        firstLine = false;
        
        if (multiline && strid != -1)
        {
            multiline = false;

            if ( !buf.empty() && buf.back() == '\\' ) // next line too
                multiline = true;
            
            std::replace(buf.begin(), buf.end(), '\\', '\n');
            _localeStrings.at(strid) += buf;
        }
        else
        {
            strid = -1;
            multiline = false;
            
            size_t pos1 = buf.find_first_not_of(" \t");
            if (pos1 != std::string::npos)
            {
                size_t pos2 = buf.find_first_of("= \t", pos1);
                if (pos2 != std::string::npos)
                {
                    // a line that does not start with a valid id is skipped (std::stol threw here before)
                    strid = RecordId(buf.substr(pos1, pos2 - pos1), _localeStrings.size());
                }
                
                if (strid != -1)
                {
                    pos1 = buf.find_first_of("=", pos2);
                    if (pos1 != std::string::npos && pos1 + 1 < buf.size())
                    {
                        pos1 += 1; // Next after '='
                        pos2 = buf.find_first_not_of(" \t", pos1);
                        if (pos2 != std::string::npos)
                            pos1 = pos2;
                        
                        if ( buf.back() == '\\' ) // Multiline
                            multiline = true;
                        
                        std::string &s = _localeStrings.at(strid);
                        s = buf.substr(pos1);
                        std::replace(s.begin(), s.end(), '\\', '\n');
                        
                        if (!StriCmp(s, "<>"))
                            s.clear();
                        else if ( !s.empty() )
                            usable++;
                    }
                }
            }
        }
    }
    // a single record longer than one drawn text can hold (65,535 bytes, the draw commands' 16-bit count) is damage, not
    // text: it gets the built-in text instead. Anything shorter loads exactly as before (the longest shipped record,
    // a 3.5 KB mission briefing, and players' longer multi-line briefings); what is drawn is bounded per draw command
    // (FontUA::add_txt).
    for (size_t i = 0; i < _localeStrings.size(); i++)
        if ( _localeStrings[i].size() > kMaxRecordBytes )
        {
            printf("locale: text %d is %d bytes, longer than %d: the built-in text instead\n", (int)i,
                   (int)_localeStrings[i].size(), (int)kMaxRecordBytes);
            if ( usable > 0 )
                usable--;
            _localeStrings[i].clear();
        }
    if ( usable == 0 )
        return false; // nothing usable: the caller falls back to the defaults (English texts and font)
    PickBuiltin();
    return true;
}

}