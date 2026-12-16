#ifndef UA_INVITE_MESSAGE_H
#define UA_INVITE_MESSAGE_H

#include <string>
#include <vector>

#include "invite_code.h"
#include "meet_code.h"

// "Invite a friend" (src/coop_page.cpp): the three-line message the host's game copies, and the join box's reading of
// whatever the friend pastes: the whole message, the link alone or the bare code. The code inside is the invite code
// as before (src/invite_code.h, its checksum checked); the message adds the host's callsign and the version for
// people, nothing the game relies on. No dependencies but the code reader (tests/invite_message_test.cpp).
namespace InviteMessage
{

const size_t kTextMax = 2000;   // a longer paste is no invite message
const size_t kNameMax = 24;
const size_t kMinSymbols = 12;  // the shortest code (version 1)

// a callsign for the message's "(...)" and the status line: printable ASCII and UTF-8 kept, control characters and
// the brackets dropped, at most kNameMax bytes (never cut inside a UTF-8 character)
inline std::string CleanName(const std::string &t)
{
    std::string o;
    for ( size_t i = 0; i < t.size(); )
    {
        const unsigned char c = (unsigned char)t[i];
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if ( n == 0 || i + n > t.size() )
        {
            i++;
            continue;   // a stray byte
        }
        bool ok = true;
        for ( size_t k = 1; k < n; k++ )
            ok = ok && ((unsigned char)t[i + k] >> 6) == 2;
        if ( n == 1 && (c < 0x20 || c == 0x7f || c == '(' || c == ')') )
            ok = false;
        if ( ok && o.size() + n <= kNameMax )
            o.append(t, i, n);
        i += ok ? n : 1;
    }
    while ( !o.empty() && o.back() == ' ' )
        o.pop_back();
    while ( !o.empty() && o[0] == ' ' )
        o.erase(0, 1);
    return o;
}

// one template's %s filled in order (any other '%' kept)
inline std::string FillIn(const std::string &tmpl, const std::vector<std::string> &args)
{
    std::string o;
    size_t a = 0;
    for ( size_t i = 0; i < tmpl.size(); i++ )
    {
        if ( tmpl[i] == '%' && i + 1 < tmpl.size() && tmpl[i + 1] == 's' )
        {
            if ( a < args.size() )
                o += args[a];
            a++;
            i++;
        }
        else
            o += tmpl[i];
    }
    return o;
}

#ifdef UA_TEST_HOOKS
// A private test build never sends its players to an unpublished web page.
const char *const kJoinLink = "uareforged://join/";
#else
const char *const kJoinLink = "https://uareforged.pages.dev/join#";
#endif

// the message: line1 (callsign, the join link with the code), line2, line3 (version), one per line
inline std::string Build(const std::string &line1, const std::string &line2, const std::string &line3, const std::string &callsign,
                         const std::string &code, const std::string &version)
{
    return FillIn(line1, {CleanName(callsign), kJoinLink + code}) + "\n" + line2 + "\n" + FillIn(line3, {version});
}

enum Found { FOUND, NONE, TWO, TOO_LONG };

struct Result
{
    Found found = NONE;
    std::string code;   // the code as it stood in the text (dashes kept)
    std::string name;   // the callsign in the first "(...)" before the code ("" if none)
};

// the code's symbols as the reader sees them (look-alikes as their symbol): two spellings of one code compare equal
inline std::string Canonical(const std::string &run)
{
    std::string s;
    for ( char c : run )
        if ( c != '-' )
            s += InviteCode::Alphabet()[InviteCode::SymbolValue(c)];
    return s;
}

inline Result Find(const std::string &text)
{
    Result r;
    if ( text.size() > kTextMax )
    {
        r.found = TOO_LONG;
        return r;
    }
    const std::string link = kJoinLink;
    std::string firstAt;
    size_t codeAt = std::string::npos;
    for ( size_t i = 0; i < text.size(); )
    {
        if ( text.compare(i, link.size(), link) == 0 )
        {
            const size_t start = i + link.size(), end = start + 28;
            const std::string room = Meet::Room(text.substr(start, 28));
            if ( !room.empty() && (end == text.size() || text.find_first_of(" \r\n\t", end) == end) )
            {
                if ( !firstAt.empty() && firstAt != room ) { r = Result(); r.found = TWO; return r; }
                firstAt = r.code = room;
                codeAt = i;
                i = end;
                continue;
            }
        }
        if ( InviteCode::SymbolValue(text[i]) < 0 )
        {
            i++;
            continue;
        }
        size_t j = i, symbols = 0;
        while ( j < text.size() && (text[j] == '-' || InviteCode::SymbolValue(text[j]) >= 0) )
            symbols += text[j++] != '-';
        std::string run = text.substr(i, j - i);
        while ( !run.empty() && run.back() == '-' )
            run.pop_back();
        InviteCode::Code c;
        const std::string &prefix = link;
        const bool shortLink = symbols == 6 && i >= prefix.size() &&
                               text.compare(i - prefix.size(), prefix.size(), prefix) == 0 &&
                               (j == text.size() || text.find_first_of(" \r\n\t", j) == j);
        if ( shortLink || (symbols >= kMinSymbols && symbols < InviteCode::kReadMax && InviteCode::Read(run, &c) == InviteCode::OK) )
        {
            const std::string canon = Canonical(run);
            if ( firstAt.empty() )
            {
                firstAt = canon;
                r.code = shortLink ? Meet::Display(canon) : run;
                codeAt = i;
            }
            else if ( canon != firstAt )
            {
                r = Result();
                r.found = TWO;
                return r;
            }
        }
        i = j;
    }
    if ( firstAt.empty() )
        return r;
    r.found = FOUND;
    // the callsign: the first "(...)" on the code's line, before the code
    const size_t lineStart = text.rfind('\n', codeAt) == std::string::npos ? 0 : text.rfind('\n', codeAt) + 1;
    const size_t open = text.find('(', lineStart);
    const size_t close = open == std::string::npos ? std::string::npos : text.find(')', open);
    if ( open != std::string::npos && close != std::string::npos && close < codeAt )
        r.name = CleanName(text.substr(open + 1, close - open - 1));
    return r;
}

}

#endif
