#include "code_mask.h"

#include <cctype>
#include <cstring>

namespace CodeMask
{

namespace
{

bool CodeSymbol(char c)
{
    // the invite code's alphabet (src/invite_code.h): digits and capitals without I, L, O and U
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z' && c != 'I' && c != 'L' && c != 'O' && c != 'U');
}

bool WordChar(char c)
{
    return std::isalnum((unsigned char)c) || c == '_';
}

bool HexChar(char c)
{
    return std::isxdigit((unsigned char)c) != 0;
}

// the length of a code starting at `at` (0: none); a code ends at a non-word character. The game groups its codes by
// four either from the end (a short first group: versions 1 and 3, the 16-symbol reply) or from the start (a short last
// group: version 2 invites and the longer replies, src/invite_code.h FinishV2), so one group at one end may be short,
// never one in the middle and never both ends
size_t CodeAt(const std::string &s, size_t at)
{
    if ( at > 0 && (WordChar(s[at - 1]) || s[at - 1] == '-') )
        return 0;
    size_t i = at;
    int groups = 0;
    bool shortFirst = false;
    while ( true )
    {
        size_t g = 0;
        while ( i + g < s.size() && CodeSymbol(s[i + g]) )
            g++;
        if ( g == 0 || g > 4 )
            return 0;
        i += g;
        groups++;
        if ( i < s.size() && WordChar(s[i]) )
            return 0;
        const bool more = i + 1 < s.size() && s[i] == '-' && CodeSymbol(s[i + 1]);
        if ( g < 4 )
        {
            if ( groups == 1 )
                shortFirst = true;
            else if ( more || shortFirst )
                return 0;   // a short group in the middle, or at both ends
        }
        if ( more )
        {
            i++;
            continue;
        }
        break;
    }
    return groups >= 3 ? i - at : 0;
}

// the length of an IPv4 address (and ":port") starting at `at` (0: none)
size_t V4At(const std::string &s, size_t at)
{
    if ( at > 0 && (WordChar(s[at - 1]) || s[at - 1] == '.') )
        return 0;
    size_t i = at;
    for ( int part = 0; part < 4; part++ )
    {
        size_t d = 0;
        while ( i + d < s.size() && std::isdigit((unsigned char)s[i + d]) )
            d++;
        if ( d == 0 || d > 3 )
            return 0;
        i += d;
        if ( part < 3 )
        {
            if ( i >= s.size() || s[i] != '.' )
                return 0;
            i++;
        }
    }
    if ( i < s.size() && (WordChar(s[i]) || (s[i] == '.' && i + 1 < s.size() && std::isdigit((unsigned char)s[i + 1]))) )
        return 0;
    if ( i + 1 < s.size() && s[i] == ':' && std::isdigit((unsigned char)s[i + 1]) )
    {
        i++;
        while ( i < s.size() && std::isdigit((unsigned char)s[i]) )
            i++;
    }
    return i - at;
}

// the length of an IPv6 address starting at `at` (0: none): hex groups and colons with at least two colons, an
// optional "[...]:port" and "%zone"
size_t V6At(const std::string &s, size_t at)
{
    if ( at > 0 && (WordChar(s[at - 1]) || s[at - 1] == ':') )
        return 0;
    size_t i = at;
    const bool bracket = s[i] == '[';
    if ( bracket )
        i++;
    const size_t start = i;
    int colons = 0, hex = 0;
    while ( i < s.size() && (HexChar(s[i]) || s[i] == ':' || (s[i] == '.' && hex > 0)) )
    {
        if ( s[i] == ':' )
            colons++;
        else if ( s[i] != '.' )
            hex++;
        i++;
    }
    // a trailing single colon belongs to the sentence ("join at: ...")
    while ( i > start && s[i - 1] == ':' && !(i - start >= 2 && s[i - 2] == ':') )
    {
        i--;
        colons--;
    }
    if ( colons < 2 || hex == 0 )
        return 0;
    if ( i < s.size() && s[i] == '%' )
    {
        i++;
        while ( i < s.size() && WordChar(s[i]) )
            i++;
    }
    else if ( i < s.size() && WordChar(s[i]) )
        return 0;
    if ( bracket )
    {
        if ( i >= s.size() || s[i] != ']' )
            return 0;
        i++;
        if ( i + 1 < s.size() && s[i] == ':' && std::isdigit((unsigned char)s[i + 1]) )
        {
            i++;
            while ( i < s.size() && std::isdigit((unsigned char)s[i]) )
                i++;
        }
    }
    return i - at;
}

}

std::string Dots(const std::string &value, const std::string &dot)
{
    std::string out;
    for ( size_t i = 0; i < value.size(); i++ )
    {
        const unsigned char c = (unsigned char)value[i];
        if ( c == '-' || c == ' ' )
            out += (char)c;
        else if ( (c & 0xC0) != 0x80 )   // one dot for each character, not for each byte
            out += dot;
    }
    return out;
}

std::string Line(const std::string &text, const std::string &dot)
{
    std::string out;
    size_t i = 0;
    while ( i < text.size() )
    {
        size_t n = CodeAt(text, i);
        if ( !n )
            n = V4At(text, i);
        if ( !n )
            n = V6At(text, i);
        if ( n )
        {
            out += Dots(text.substr(i, n), dot);
            i += n;
        }
        else
            out += text[i++];
    }
    return out;
}

}
