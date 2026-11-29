#include "builtin.h"

#include <cctype>
#include <initializer_list>

namespace Locale {
namespace Builtin {

static std::string Lower(const std::string &s)
{
    std::string r(s);
    for ( char &c : r )
        c = (char)tolower((unsigned char)c);
    return r;
}

static std::string Trim(const std::string &s)
{
    const size_t b = s.find_first_not_of(" \t");
    if ( b == std::string::npos )
        return std::string();
    const size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

static bool NameIs(const std::string &n, std::initializer_list<const char *> names)
{
    for ( const char *x : names )
        if ( n == x )
            return true;
    return false;
}

Catalogue Identify(const std::string &name, const std::string &yes, const std::string &no)
{
    Catalogue c;
    std::string n = Lower(Trim(name));
    if ( n.size() > 4 && n.compare(n.size() - 4, 4, ".lng") == 0 )
        n.erase(n.size() - 4);

    Lang byName = LANG_NONE;
    if ( NameIs(n, {"german", "deutsch"}) )
        byName = LANG_GERMAN;
    else if ( NameIs(n, {"french", "francais", "fran\xc3\xa7" "ais", "fran\xc3\x87" "ais"}) ) // français, FRANÇAIS
        byName = LANG_FRENCH;
    else if ( NameIs(n, {"russian"}) )
        byName = LANG_RUSSIAN;
    else if ( NameIs(n, {"japanese"}) )
        byName = LANG_JAPANESE;
    if ( byName != LANG_NONE )
    {
        c.id = ID_TABLE;
        c.lang = byName;
        return c;
    }
    if ( n == "english" )
        return c;   // explicit English stays English, whatever its Yes / No say
    if ( !NameIs(n, {"language", "default", ""}) )
    {
        c.id = ID_UNSUPPORTED; // a language the game has no table for
        return c;
    }

    // a neutral name: the Yes / No pair says which (the 1998 catalogues' ids 0 and 1)
    const std::string y = Lower(Trim(yes)), o = Lower(Trim(no));
    struct Pair { const char *yes, *no; Lang lang; };
    static const Pair pairs[] = {
        {"ja", "nein", LANG_GERMAN},
        {"oui", "non", LANG_FRENCH},
        {"\xd0\x94\xd0\xb0", "\xd0\x9d\xd0\xb5\xd1\x82", LANG_RUSSIAN},            // Да / Нет
        {"\xd0\xb4\xd0\xb0", "\xd0\xbd\xd0\xb5\xd1\x82", LANG_RUSSIAN},            // да / нет
        {"\xd0\x94\xd0\x90", "\xd0\x9d\xd0\x95\xd0\xa2", LANG_RUSSIAN},            // ДА / НЕТ
        {"\xe3\x81\xaf\xe3\x81\x84", "\xe3\x81\x84\xe3\x81\x84\xe3\x81\x88", LANG_JAPANESE}, // はい / いいえ
    };
    if ( y == "yes" && o == "no" )
        return c;
    for ( const Pair &p : pairs )
        if ( y == p.yes && o == p.no )
        {
            c.id = ID_TABLE;
            c.lang = p.lang;
            return c;
        }
    c.id = ID_UNSUPPORTED;
    return c;
}

const Entry *Table(Lang lang, size_t *count)
{
    switch ( lang )
    {
    case LANG_GERMAN:   *count = kGermanCount;   return kGerman;
    case LANG_FRENCH:   *count = kFrenchCount;   return kFrench;
    case LANG_RUSSIAN:  *count = kRussianCount;  return kRussian;
    case LANG_JAPANESE: *count = kJapaneseCount; return kJapanese;
    default:            *count = 0;              return nullptr;
    }
}

const char *Code(Lang lang)
{
    switch ( lang )
    {
    case LANG_GERMAN:   return "de";
    case LANG_FRENCH:   return "fr";
    case LANG_RUSSIAN:  return "ru";
    case LANG_JAPANESE: return "ja";
    default:            return "";
    }
}

}
}
