#include "coop_report_text.h"

#include <cstring>

#ifndef UA_COOP_TEXT_STANDALONE
#include "locale/locale.h"
#endif

namespace CoopText
{
namespace
{
// the characters of a UTF-8 string, whole (a broken byte counts as one)
std::vector<std::string> Chars(const std::string &s)
{
    std::vector<std::string> c;
    size_t i = 0;
    while ( i < s.size() )
    {
        const uint8_t b = (uint8_t)s[i];
        size_t len = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 1;
        if ( i + len > s.size() )
            len = s.size() - i;
        c.push_back(s.substr(i, len));
        i += len;
    }
    return c;
}

// the longest start of `name` that fits with `tail` after it (tail alone if nothing fits)
std::string Cut(const std::string &name, const std::string &tail, int maxWidth,
                const std::function<int(const std::string &)> &width)
{
    const std::vector<std::string> c = Chars(name);
    std::string best;
    std::string cur;
    for ( const std::string &ch : c )
    {
        cur += ch;
        if ( width(cur + tail) > maxWidth )
            break;
        best = cur;
    }
    return best + tail;
}
}

std::vector<std::string> FitNames(const std::vector<std::string> &names, int maxWidth,
                                  const std::function<int(const std::string &)> &width, const std::string &ellipsis)
{
    std::vector<std::string> out(names.size());
    for ( size_t i = 0; i < names.size(); i++ )
        out[i] = width(names[i]) <= maxWidth ? names[i] : Cut(names[i], ellipsis, maxWidth, width);
    // the same text twice: each of them gets " #n" (n = its place among them), the name cut to keep it visible
    std::vector<bool> done(names.size(), false);
    for ( size_t i = 0; i < out.size(); i++ )
    {
        if ( done[i] )
            continue;
        std::vector<size_t> same;
        for ( size_t j = i; j < out.size(); j++ )
            if ( !done[j] && out[j] == out[i] )
                same.push_back(j);
        if ( same.size() < 2 )
            continue;
        int n = 1;
        for ( size_t j : same )
        {
            done[j] = true;
            const std::string tag = " #" + std::to_string(n++);
            out[j] = width(names[j] + tag) <= maxWidth ? names[j] + tag : Cut(names[j], ellipsis + tag, maxWidth, width);
        }
    }
    return out;
}

#ifndef UA_COOP_TEXT_STANDALONE
std::string Advanced(uint32_t id)
{
    return Locale::Text::Advanced(id);
}
#endif
}
