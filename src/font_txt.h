#ifndef FONT_TXT_H_INCLUDED
#define FONT_TXT_H_INCLUDED

// The draw-command stream stores a text's byte count in 16 bits and its reader skips exactly that many bytes
// (FontUA::add_txt, GFX case 18). TxtBytes = how many bytes of a text add_txt stores: all of it up to 65535 bytes,
// else 65535 or less, before a whole UTF-8 character, so the count and the bytes always agree. Header only
// (tests/locale_loader_test.cpp).

#include <string>

namespace FontUA
{
inline size_t TxtBytes(const std::string &string)
{
    size_t n = string.size();
    if ( n <= 0xFFFF )
        return n;
    n = 0xFFFF;
    while ( n > 0 && ((unsigned char)string[n] & 0xC0) == 0x80 )
        n--;
    return n;
}
}

#endif
