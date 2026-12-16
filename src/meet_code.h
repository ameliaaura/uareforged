#ifndef UA_MEET_CODE_H
#define UA_MEET_CODE_H

#include "invite_code.h"

namespace Meet
{
// Unlike a long invite, this is only a lookup token. Never treat a word
// in an arbitrary clipboard sentence as a code.
inline std::string Code(const std::string &text)
{
    std::string out;
    for ( char ch : text )
    {
        if ( ch == '-' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' )
            continue;
        const int n = InviteCode::SymbolValue(ch);
        if ( n < 0 || out.size() == 6 )
            return {};
        out += InviteCode::Alphabet()[n];
    }
    return out.size() == 6 ? out : std::string();
}

// The URL fragment uses r=, the platform launcher uses r/ so that
// the existing restricted argument alphabet stays unchanged.
inline std::string Room(const std::string &s)
{
    if ( s.size() != 28 || (s[0] != 'r' && s[0] != 'R') || (s[1] != '=' && s[1] != '/') )
        return {};
    std::string id = "r=";
    for ( size_t i = 2; i < s.size(); ++i )
    {
        const int n = InviteCode::SymbolValue(s[i]);
        if ( n < 0 ) return {};
        id += InviteCode::Alphabet()[n];
    }
    return id;
}

inline std::string Token(const std::string &s)
{
    return s.size() == 28 ? Room(s) : Code(s);
}

// Protect a copied ABC-DEF in an address field without reclassifying ordinary
// single-word host names such as "server". Undashed codes use the code field.
inline bool GroupedCode(const std::string &text)
{
    return text.size() == 7 && text[3] == '-' && !Code(text).empty();
}

inline std::string Display(const std::string &code)
{
    return code.size() == 6 ? code.substr(0, 3) + "-" + code.substr(3) : std::string();
}
}
#endif
