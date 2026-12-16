#ifndef UA_COOP_KEYPAD_H
#define UA_COOP_KEYPAD_H

// The co-op page's on-screen keypad (src/coop_page.cpp): typing without a keyboard, for a VR player (the laser is the
// mouse there). One keypad serves the callsign, the invite code and the host address. It is drawn in the page's own
// rows on the 2D panel (no new art), each key row two list rows tall, eight keys a row:
//
//     A B C D E F G H
//     I J K L M N O P
//     Q R S T U V W X
//     Y Z 0 1 2 3 4 5
//     6 7 8 9 - . : SPACE
//     BACK  CLEAR  CANCEL  DONE      (two key widths each)
//
// A click types the key under the pointer when the field takes the text it makes (a code field takes no U: the
// invite code reader already reads I and L as 1 and O as 0, so a player who reads "O" and presses O gets the right
// code). An invite code is kept as its symbols and shown in groups of four (XXXX-XXXX-...); once it has the length of a
// code its check says "looks right" or "check it for a typo". Nothing connects by itself: DONE hands the text back.
//
// No SDL, no engine headers: tests/coop_keypad_test.cpp.

#include <string>

#include "invite_code.h"
#include "reply_code.h"
#include "join_target.h"
#include "coop_campaign.h"

namespace CoopKeypad
{

enum Key { K_NONE, K_CHAR, K_BACK, K_CLEAR, K_CANCEL, K_DONE };

struct Cell
{
    Key key = K_NONE;
    char ch = 0;   // K_CHAR: the character it types
};

const int kCols = 8;
const int kKeyRows = 6;
const int kRowsPerKey = 2;   // each key row is two list rows tall (a bigger target for a laser)

inline const char *RowChars(int keyRow)
{
    static const char *const rows[5] = {"ABCDEFGH", "IJKLMNOP", "QRSTUVWX", "YZ012345", "6789-.: "};
    return keyRow >= 0 && keyRow < 5 ? rows[keyRow] : "";
}

// the key at a key row and column (-1 or past the grid: none)
inline Cell At(int keyRow, int col)
{
    Cell c;
    if ( keyRow < 0 || keyRow >= kKeyRows || col < 0 || col >= kCols )
        return c;
    if ( keyRow < 5 )
    {
        c.key = K_CHAR;
        c.ch = RowChars(keyRow)[col];
        return c;
    }
    static const Key last[4] = {K_BACK, K_CLEAR, K_CANCEL, K_DONE};
    c.key = last[col / 2];
    return c;
}

// the column under x in a row that starts at `left` and is `width` wide (-1: outside)
inline int ColumnAt(int x, int left, int width)
{
    if ( width <= 0 || x < left || x >= left + width )
        return -1;
    const int col = (int)((long long)(x - left) * kCols / width);
    return col < kCols ? col : kCols - 1;
}

// the key row of a list row (rows `firstRow`.. hold the keys, kRowsPerKey each; -1: not a key row)
inline int KeyRowOf(int listRow, int firstRow)
{
    if ( listRow < firstRow )
        return -1;
    const int k = (listRow - firstRow) / kRowsPerKey;
    return k < kKeyRows ? k : -1;
}

// the column a key's text starts in and how many columns it covers (the last row's keys are two wide)
inline int KeyWidth(int keyRow)
{
    return keyRow == kKeyRows - 1 ? 2 : 1;
}

enum Field { F_CALLSIGN, F_CODE, F_ADDRESS, F_REPLY };

inline size_t ReplyLength(const std::string &symbols)
{
    const int version = symbols.empty() ? 0 : InviteCode::SymbolValue(symbols.front());
    return version == ReplyCode::kVersion6 ? ReplyCode::kSymbols6 :
           version == ReplyCode::kVersionBoth ? ReplyCode::kSymbolsBoth : ReplyCode::kSymbols;
}

inline size_t MaxLen(Field f)
{
    // a code is kept as its symbols: the box's room less the dashes its groups of four take
    return f == F_CALLSIGN ? 20 : f == F_REPLY ? ReplyCode::kSymbolsBoth : f == F_CODE ? (size_t)(JoinTarget::kCodeTextMax + 1) * 4 / 5 : 63;
}

// whether the field takes this whole text (the same rules as the typed rows of the page)
inline bool Takes(Field f, const std::string &t)
{
    if ( t.empty() )
        return true;
    if ( t.size() > MaxLen(f) )
        return false;
    switch ( f )
    {
    case F_CALLSIGN: return CoopCampaign::CallsignOk(t);
    case F_REPLY:
        if ( t.size() > ReplyLength(t) )
            return false;
        // fall through
    case F_CODE:
        for ( char c : t )
            if ( InviteCode::SymbolValue(c) < 0 )
                return false;   // symbols only (dashes and spaces are the shown grouping, never kept)
        return true;
    case F_ADDRESS: return t.find(' ') == std::string::npos && CoopCampaign::AddressOk(t);
    }
    return false;
}

// a code field's text from what the box held before (dashes and spaces left out)
inline std::string CodeSymbolsOf(const std::string &t)
{
    std::string o;
    for ( char c : t )
        if ( c != '-' && c != ' ' && c != '\t' )
            o += c;
    return o;
}

// the text as the field shows it: a code in groups of four (XXXX-XXXX-...), anything else as it is
inline std::string Shown(Field f, const std::string &t)
{
    if ( f != F_CODE && f != F_REPLY )
        return t;
    std::string o;
    for ( size_t i = 0; i < t.size(); i++ )
    {
        if ( i && i % 4 == 0 )
            o += '-';
        o += t[i];
    }
    return o;
}

// a code's check as the player types it: nothing yet, still typing (fewer symbols than any code), looks right (the
// reader takes it), a code of a newer game, or a typo (as long as a code, or longer, and the reader refuses it)
enum Check { C_EMPTY, C_TYPING, C_OK, C_NEWER, C_TYPO };

inline Check CodeCheck(const std::string &symbols)
{
    if ( symbols.empty() )
        return C_EMPTY;
    // The first symbol holds the two version bits and, for IPv6, the three sub-kind bits.
    // A short prefix of a long code is still being typed, even at the IPv4 lengths.
    const int first = InviteCode::SymbolValue(symbols.front());
    if ( first == (InviteCode::kVersionMore << 3 | InviteCode::kSub6) && symbols.size() < InviteCode::kSymbols6 )
        return C_TYPING;
    if ( first == (InviteCode::kVersionMore << 3 | InviteCode::kSubBoth) && symbols.size() < InviteCode::kSymbolsBoth )
        return C_TYPING;
    if ( first == (InviteCode::kVersionMore << 3 | InviteCode::kSubHome) && symbols.size() < InviteCode::kSymbolsHome )
        return C_TYPING;
    if ( first == (InviteCode::kVersionMore << 3 | InviteCode::kSubHome6) && symbols.size() < InviteCode::kSymbolsHome6 )
        return C_TYPING;
    if ( first >> 3 == InviteCode::kVersionKeyed && symbols.size() < InviteCode::kSymbolsKeyed )
        return C_TYPING;
    InviteCode::Code c;
    const InviteCode::Result r = InviteCode::Read(symbols, &c);
    if ( r == InviteCode::OK || r == InviteCode::NO_ADDRESS )
        return C_OK;   // (a code whose address cannot be used is not a typo: joining says what is wrong with it)
    if ( r == InviteCode::NEWER && symbols.size() >= (size_t)InviteCode::kSymbols )
        return C_NEWER;
    if ( symbols.size() == (size_t)InviteCode::kSymbols || symbols.size() >= (size_t)InviteCode::kSymbolsKeyed )
        return C_TYPO;
    return C_TYPING;
}

struct Pad
{
    bool open = false;
    Field field = F_CALLSIGN;
    std::string text;
};

inline void Open(Pad *p, Field f, const std::string &text)
{
    p->open = true;
    p->field = f;
    p->text = (f == F_CODE || f == F_REPLY) ? CodeSymbolsOf(text) : text;
    if ( !Takes(f, p->text) )
        p->text.clear();   // a text the field would not take (cannot come from the page's rows; kept safe)
}

// whether a key does something in this field now (a key that would make text the field refuses is drawn dim)
inline bool Usable(const Pad &p, const Cell &c)
{
    if ( c.key != K_CHAR )
        return c.key != K_NONE;
    if ( (p.field == F_CODE || p.field == F_REPLY) && (c.ch == '-' || c.ch == ' ') )
        return false;   // the grouping is drawn, never typed
    return Takes(p.field, p.text + c.ch);
}

enum Outcome { O_NONE, O_TYPED, O_REFUSED, O_DONE, O_CANCEL };

// one key pressed; DONE and CANCEL close the pad (the caller takes `text` on DONE)
inline Outcome Press(Pad *p, const Cell &c)
{
    if ( !p->open )
        return O_NONE;
    switch ( c.key )
    {
    case K_NONE: return O_NONE;
    case K_CHAR:
        if ( !Usable(*p, c) )
            return O_REFUSED;
        p->text += c.ch;
        return O_TYPED;
    case K_BACK:
        if ( p->text.empty() )
            return O_NONE;
        p->text.pop_back();
        return O_TYPED;
    case K_CLEAR:
        if ( p->text.empty() )
            return O_NONE;
        p->text.clear();
        return O_TYPED;
    case K_CANCEL:
        p->open = false;
        return O_CANCEL;
    case K_DONE:
        p->open = false;
        return O_DONE;
    }
    return O_NONE;
}

// a character from a keyboard while the pad is open (a VR player may have one): as its key, lower case as upper
inline Outcome Typed(Pad *p, char ch)
{
    Cell c;
    c.key = K_CHAR;
    c.ch = (ch >= 'a' && ch <= 'z') ? (char)(ch - 'a' + 'A') : ch;
    if ( p->field == F_CALLSIGN || p->field == F_ADDRESS )
        c.ch = ch;   // a keyboard's own case is kept where the field keeps case
    return Press(p, c);
}

// the text handed back on DONE: a code in its groups (what the join box holds as typed), else as it is
inline std::string Result(const Pad &p)
{
    return Shown(p.field, p.text);
}

}

#endif
