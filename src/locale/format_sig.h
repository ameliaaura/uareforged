#ifndef LOCALE_FORMAT_SIG_H
#define LOCALE_FORMAT_SIG_H

#include <cstring>
#include <string>

// The printf-style conversions of a text, in order: "%s" -> 's', "%d" -> 'd', "%%" -> '%', "%5.2f" -> 'f'
// (Of skips flags, width, precision and length letters; Exact keeps them: "%5.2f" -> "[5.2f]", "%ls" -> "[ls]").
// A '%' that does not end in a conversion letter (a stray "100%" or a "%" at the end) gives '?'. With segments,
// every '|' (the separator of the multi-part texts, see report_box.cpp Part()) is kept too, so a conversion that
// moved to another part is a difference. Matches compares the Exact form: a text with the same letters but a
// width, precision or length of its own ("%999999s", "%ls") does not stand in for the English one.
// Header only, no dependencies (tests/locale_builtin_test.cpp, tests/locale_loader_test.cpp).
namespace Locale {
namespace FormatSig {

inline std::string Scan(const std::string &s, bool segments, bool exact)
{
    std::string r;
    for ( size_t i = 0; i < s.size(); i++ )
    {
        const char c = s[i];
        if ( c == '|' && segments )
        {
            r += '|';
            continue;
        }
        if ( c != '%' )
            continue;
        size_t j = i + 1;
        if ( j < s.size() && s[j] == '%' )
        {
            r += '%';
            i = j;
            continue;
        }
        while ( j < s.size() && (s[j] == '-' || s[j] == '+' || s[j] == ' ' || s[j] == '#' || s[j] == '0') )
            j++;
        while ( j < s.size() && s[j] >= '0' && s[j] <= '9' )
            j++;
        if ( j < s.size() && s[j] == '.' )
        {
            j++;
            while ( j < s.size() && s[j] >= '0' && s[j] <= '9' )
                j++;
        }
        while ( j < s.size() && (s[j] == 'l' || s[j] == 'h' || s[j] == 'z' || s[j] == 'j' || s[j] == 't' || s[j] == 'L') )
            j++;
        const char conv = j < s.size() ? s[j] : '\0';
        if ( conv && strchr("diouxXeEfFgGaAcsp", conv) )
        {
            if ( exact && j > i + 1 )
                r += "[" + s.substr(i + 1, j - i) + "]";
            else
                r += conv;
            i = j;
        }
        else
            r += '?';
    }
    return r;
}

inline std::string Of(const std::string &s, bool segments)
{
    return Scan(s, segments, false);
}

inline std::string Exact(const std::string &s, bool segments)
{
    return Scan(s, segments, true);
}

// text may stand in for the English def: the same conversions in the same order and parts.
inline bool Matches(const std::string &text, const std::string &def)
{
    const bool seg = def.find('|') != std::string::npos;
    if ( !seg && def.find('%') == std::string::npos && text.find('%') == std::string::npos )
        return true; // nothing to format (fast path)
    return Exact(text, seg) == Exact(def, seg);
}

// A 1998 text that C code filled with one string (id 12, "... TIME INDEX %s."): at most one plain "%s" and any
// "%%", nothing else. *out = the text filled as sprintf would; false (out untouched) for any other conversion
// (a custom catalogue's "%d", a second "%s", "%5s", a stray '%'), so the caller shows its built-in text instead.
inline bool FillOne(const std::string &text, const std::string &arg, std::string *out)
{
    const std::string sig = Exact(text, false);
    if ( sig.find_first_not_of("%s") != std::string::npos || sig.find('s') != sig.rfind('s') )
        return false;
    std::string r;
    for ( size_t i = 0; i < text.size(); i++ )
    {
        if ( text[i] == '%' && i + 1 < text.size() )
        {
            r += text[i + 1] == 's' ? arg : std::string("%");
            i++;
        }
        else
            r += text[i];
    }
    *out = r;
    return true;
}

// s into a fixed buffer of n bytes, always terminated; a longer text is cut before a whole UTF-8 character.
inline void CopyCut(char *dst, size_t n, const std::string &s)
{
    if ( !dst || !n )
        return;
    size_t len = s.size() < n - 1 ? s.size() : n - 1;
    if ( len < s.size() )
        while ( len > 0 && ((unsigned char)s[len] & 0xC0) == 0x80 )
            len--;
    memcpy(dst, s.data(), len);
    dst[len] = '\0';
}

}
}

#endif
