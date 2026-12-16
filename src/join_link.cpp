#include "join_link.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "invite_code.h"
#include "meet_code.h"

namespace JoinLink
{

static Result s_last = NONE;
static std::string s_code;
static std::string s_link;          // the link argument while its code is pending
static bool s_hadMarker = false;
static unsigned s_answeredFp = 0;   // the fingerprint of the code answered in this run (0: none)

static bool LinkChar(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ':' || c == '/' || c == '-';
}

static char Lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static bool StartsWithNoCase(const std::string &s, const std::string &prefix)
{
    if ( s.size() < prefix.size() )
        return false;
    for ( size_t i = 0; i < prefix.size(); i++ )
        if ( Lower(s[i]) != Lower(prefix[i]) )
            return false;
    return true;
}

Result Parse(const std::string &link, std::string *code)
{
    code->clear();
    if ( link.empty() || link.size() > kMaxLink )
        return BAD_LINK;
    for ( char c : link )
        if ( !LinkChar(c) )
            return BAD_LINK;
    const std::string head = std::string(kScheme) + "://join/";
    if ( !StartsWithNoCase(link, head) )
        return BAD_LINK;
    std::string rest = link.substr(head.size());
    if ( !rest.empty() && rest.back() == '/' )
        rest.pop_back();
    if ( !Meet::Room(rest).empty() )
    {
        *code = Meet::Room(rest);
        return OK;
    }
    // the code: symbols and dashes only (the checks above let ':' and '/' through for the head)
    if ( rest.empty() )
        return BAD_CODE;
    for ( char c : rest )
        if ( c == ':' || c == '/' )
            return BAD_LINK;
    const std::string shortCode = Meet::Code(rest);
    if ( !shortCode.empty() )
    {
        *code = Meet::Display(shortCode);
        return OK;
    }
    InviteCode::Code c;
    switch ( InviteCode::Read(rest, &c) )
    {
        case InviteCode::OK:
            break;
        case InviteCode::NEWER:
            return NEWER;
        case InviteCode::NO_ADDRESS:
            return NO_ADDRESS;
        default:
            return BAD_CODE;
    }
    // the usual written form: the symbols (look-alikes read as their symbol) grouped by four
    std::string sym;
    for ( char ch : rest )
        if ( ch != '-' )
            sym += InviteCode::Alphabet()[InviteCode::SymbolValue(ch)];
    for ( size_t i = 0; i < sym.size(); i++ )
    {
        if ( i > 0 && i % 4 == 0 )
            *code += '-';
        *code += sym[i];
    }
    return OK;
}

int Capture(int argc, char **argv)
{
    s_last = NONE;
    s_code.clear();
    s_link.clear();
    s_hadMarker = false;
    s_answeredFp = 0;
    int at = -1;
    for ( int i = 1; i < argc; i++ )
        if ( argv[i] && strcmp(argv[i], kMarker) == 0 )
        {
            at = i;
            break;
        }
    if ( at < 0 )
        return argc;
    s_hadMarker = true;
    const int after = argc - at - 1;
    if ( after == 0 )
        s_last = NONE;   // a menu entry started without a link (the desktop leaves %u out)
    else if ( after > 1 )
        s_last = SPLIT;
    else
    {
        std::string code;
        s_last = Parse(argv[at + 1] ? argv[at + 1] : "", &code);
        if ( s_last == OK )
        {
            s_code = code;
            s_link = argv[at + 1];
        }
    }
    return at;
}

Result Last()
{
    return s_last;
}

bool Pending()
{
    return !s_code.empty();
}

std::string Take()
{
    std::string c;
    c.swap(s_code);
    s_link.clear();
    if ( !c.empty() )
        s_answeredFp = Fingerprint(c);
    return c;
}

unsigned Fingerprint(const std::string &code)
{
    // FNV-1a over the code's symbols (dashes and case do not count); never 0
    unsigned h = 2166136261u;
    for ( char c : code )
    {
        if ( c == '-' )
            continue;
        h ^= (unsigned char)Lower(c);
        h *= 16777619u;
    }
    return h ? h : 1;
}

std::string RestartLink()
{
    return s_code.empty() ? std::string() : s_link;
}

bool StartHadLink()
{
    return s_hadMarker;
}

std::string RestartNote(unsigned long nowSecs)
{
    if ( !s_answeredFp || !s_code.empty() )
        return std::string();
    return "; a join link was answered before RESTART NOW: the new start does not ask again (read once, then deleted)\n"
           "joinlink = answered " + std::to_string(s_answeredFp) + " " + std::to_string(nowSecs) + "\n";
}

bool DropAfterRestart(const std::string &note, unsigned long nowSecs)
{
    if ( s_code.empty() )
        return false;
    const size_t at = note.find("joinlink = answered ");
    if ( at == std::string::npos )
        return false;
    unsigned long fp = 0, when = 0;
    if ( sscanf(note.c_str() + at + 20, "%lu %lu", &fp, &when) != 2 )
        return false;
    if ( fp != Fingerprint(s_code) || when > nowSecs || nowSecs - when > kNoteSecs )
        return false;
    Take();
    return true;
}

const char *LogText(Result r)
{
    switch ( r )
    {
        case NONE:
            return "none";
        case OK:
            return "a valid invite code (kept for the co-op page; not logged)";
        case BAD_LINK:
            return "refused: not a join link";
        case BAD_CODE:
            return "refused: the invite code in it is damaged";
        case NEWER:
            return "refused: the invite code needs a newer version of the game";
        case NO_ADDRESS:
            return "refused: the invite code holds no usable address";
        case SPLIT:
            return "refused: the link came in more than one piece";
    }
    return "?";
}

void ResetForTest()
{
    s_last = NONE;
    s_code.clear();
    s_link.clear();
    s_hadMarker = false;
    s_answeredFp = 0;
}

}
