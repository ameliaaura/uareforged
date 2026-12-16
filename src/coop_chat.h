#ifndef UA_COOP_CHAT_H
#define UA_COOP_CHAT_H

// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: a text line
// in the co-op lobby and on the campaign map, up to 200 characters with spaces, the caret kept inside the line and long
// lines wrapped in the display. What is done differently, and why:
//   - the line's author is the seat of the connection it came on, stamped by the host (theirs showed the name the
//     sender put in the message);
//   - the host checks every line (1..200 characters and at most 800 bytes of valid UTF-8, no control characters) and
//     relays it once to every player; each seat may send a burst of 3 lines, then 1 a second, and the sender is told
//     whether its line went out (a line held back comes back into its field); a line sent again (the same number) gets
//     the same answer, a late one that was never shown is still shown in its place by number (theirs broadcast from
//     every player to every player with no limit);
//   - a line that starts with digits is text like any other (theirs read a leading number as a command).
//
// The chat of a shared co-op session, as data. No engine types: tests/coop_chat_test.cpp. The engine side is
// src/coop_chat.cpp (input, drawing, messages).
//
// Control kinds (src/coop_control.h numbering, the map and briefing block 32..39):
//   CK_CHAT_SEND   36  guest -> host  9..808 bytes   ChatSend: a line a guest typed (reliable)
//   CK_CHAT_LINE   37  host -> guest  14..832 bytes  ChatLine: a line as the host relays it, with its author's seat and
//                                                   the name the host knows that seat by
//   CK_CHAT_RESULT 39  host -> guest  8 bytes        ChatResult: what the host did with one of this guest's lines
// All three in the lobby, on the map, in the briefing and in the mission (version 4; 2 was the lobby only), never
// from or to a friend still joining a running mission (its seat is provisional until it is in).
//
// 2026-12-06: the chat goes on inside a co-op mission: the chat key (ALLY: TALK in the key list, T by default, only when
// no game action has it) opens a line over the game; while it is open every key and button is the line's and none
// reaches the game, and keys still held when it closes stay away from the game until they are let go. Lines show over
// the game for kShowMs in the author's seat colour, clear of the sight, the HUD windows and the message lines, and stay
// in the scrollback (kTranscript lines; Page Up / Page Down while the line is open). The same text rules, burst limit and
// drafts as in the lobby. A player with only a controller reads the lines (they show without any key).

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <utility>

namespace CoopChat
{

enum Kind : uint8_t
{
    CK_CHAT_SEND = 36,
    CK_CHAT_LINE = 37,
    CK_CHAT_RESULT = 39
};

constexpr int kSeats = 4;
constexpr size_t kMaxBytes = 800;             // a line's text at most: 800 bytes of UTF-8 ...
constexpr size_t kMaxScalars = 200;           // ... and 200 characters (Unicode scalar values)
constexpr size_t kSendHead = 8;
constexpr size_t kLineHead = 12;
constexpr size_t kNameMax = 20;               // a callsign at most (src/coop_campaign.h CallsignOk)
constexpr size_t kSendMax = kSendHead + kMaxBytes;
constexpr size_t kLineMax = kLineHead + kNameMax + kMaxBytes;
constexpr size_t kResultBytes = 8;
constexpr int kWindow = 64;                   // line numbers remembered behind the newest (a later one that was never
                                              // seen is still taken once)
constexpr int kDrafts = 8;                    // a sender's lines waiting for the host's answer
constexpr int kBurst = 3;                     // lines a seat may send at once ...
constexpr uint32_t kRefillMs = 1000;          // ... then one a second
constexpr uint32_t kRetryMs = 2000;           // a line not answered this long is sent again (the same number) ...
constexpr int kTries = 3;                     // ... at most this many times in all ...
constexpr uint32_t kExpireMs = 8000;          // ... and back in the field, not confirmed, after this long
constexpr int kTranscript = 24;               // lines kept for the display (the scrollback)

inline void Put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
inline uint32_t Get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
inline bool Newer(uint32_t a, uint32_t b) { return b == 0 ? a != 0 : (int32_t)(a - b) > 0; }
inline uint32_t Next(uint32_t r) { return r + 1 ? r + 1 : 1; }

// ---- the text --------------------------------------------------------------------------------------------------
// One code point of UTF-8 at p[i..n): its length (0: not valid UTF-8 there: a stray continuation byte, an overlong
// form, a surrogate, past U+10FFFF or cut short).
inline size_t CodepointAt(const uint8_t *p, size_t i, size_t n, uint32_t *cp)
{
    const uint8_t c = p[i];
    size_t len;
    uint32_t v, min;
    if ( c < 0x80 ) { *cp = c; return 1; }
    else if ( (c & 0xE0) == 0xC0 ) { len = 2; v = c & 0x1F; min = 0x80; }
    else if ( (c & 0xF0) == 0xE0 ) { len = 3; v = c & 0x0F; min = 0x800; }
    else if ( (c & 0xF8) == 0xF0 ) { len = 4; v = c & 0x07; min = 0x10000; }
    else
        return 0;
    if ( i + len > n )
        return 0;
    for ( size_t k = 1; k < len; k++ )
    {
        if ( (p[i + k] & 0xC0) != 0x80 )
            return 0;
        v = (v << 6) | (p[i + k] & 0x3F);
    }
    if ( v < min || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF) )
        return 0;
    *cp = v;
    return len;
}

// a character a chat line may hold: no C0 or C1 control characters, no DEL, no line or paragraph separators, no
// direction overrides or isolates (they would turn the following names around), no non-characters
inline bool PrintableCp(uint32_t cp)
{
    if ( cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F) )
        return false;
    if ( cp == 0x2028 || cp == 0x2029 || (cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069) )
        return false;
    if ( (cp & 0xFFFE) == 0xFFFE || (cp >= 0xFDD0 && cp <= 0xFDEF) )
        return false;
    return true;
}

// ---- grapheme clusters (enough for editing and wrapping: a character never loses its marks) ----------------------
// a code point that belongs to the character before it: combining marks, variation selectors, the zero-width joiners,
// skin-tone modifiers, tag characters, the kana voicing marks, Hangul vowel and final jamo
inline bool Extends(uint32_t cp)
{
    return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x0483 && cp <= 0x0489) || (cp >= 0x0591 && cp <= 0x05BD) ||
           (cp >= 0x0610 && cp <= 0x061A) || (cp >= 0x064B && cp <= 0x065F) || cp == 0x0670 ||
           (cp >= 0x0E31 && cp <= 0x0E3A && cp != 0x0E32 && cp != 0x0E33) || (cp >= 0x0E47 && cp <= 0x0E4E) ||
           (cp >= 0x1160 && cp <= 0x11FF) || (cp >= 0x1AB0 && cp <= 0x1AFF) || (cp >= 0x1DC0 && cp <= 0x1DFF) ||
           cp == 0x200C || cp == 0x200D || (cp >= 0x20D0 && cp <= 0x20FF) || (cp >= 0x3099 && cp <= 0x309A) ||
           (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xFE20 && cp <= 0xFE2F) || (cp >= 0x1F3FB && cp <= 0x1F3FF) ||
           (cp >= 0xE0020 && cp <= 0xE007F) || (cp >= 0xE0100 && cp <= 0xE01EF);
}
inline bool Regional(uint32_t cp) { return cp >= 0x1F1E6 && cp <= 0x1F1FF; }
// the end of the character (grapheme cluster) that starts at i: its code point, every extending one, the one after a
// zero-width joiner, a second regional indicator (a flag); never past n, never inside a code point
inline size_t ClusterEnd(const uint8_t *p, size_t i, size_t n)
{
    uint32_t cp = 0;
    size_t len = CodepointAt(p, i, n, &cp);
    if ( !len )
        return i + 1 <= n ? i + 1 : n;
    size_t at = i + len;
    bool regionalOpen = Regional(cp);
    uint32_t last = cp;
    while ( at < n )
    {
        uint32_t next = 0;
        const size_t l = CodepointAt(p, at, n, &next);
        if ( !l )
            break;
        if ( Extends(next) || last == 0x200D )
            ;
        else if ( regionalOpen && Regional(next) )
            regionalOpen = false;   // the flag's second half
        else
            break;
        at += l;
        last = next;
    }
    return at;
}
// the start of the last character (cluster) before `end`
inline size_t ClusterBefore(const std::string &t, size_t end)
{
    size_t at = 0, prev = 0;
    while ( at < end )
    {
        prev = at;
        at = ClusterEnd((const uint8_t *)t.data(), at, end);
    }
    return prev;
}
// Unicode scalar values in p[0..n) (n is whole UTF-8)
inline size_t Scalars(const uint8_t *p, size_t n)
{
    size_t c = 0;
    for ( size_t i = 0; i < n; i++ )
        c += (p[i] & 0xC0) != 0x80;
    return c;
}

enum TextRefuse
{
    TEXT_OK = 0,
    TEXT_EMPTY,      // no bytes, or only spaces
    TEXT_LONG,       // over kMaxBytes or kMaxScalars
    TEXT_UTF8,       // not valid UTF-8
    TEXT_CONTROL     // a control character
};
inline TextRefuse CheckText(const uint8_t *p, size_t n)
{
    if ( n == 0 )
        return TEXT_EMPTY;
    if ( n > kMaxBytes )
        return TEXT_LONG;
    bool visible = false;
    size_t scalars = 0;
    for ( size_t i = 0; i < n; )
    {
        uint32_t cp = 0;
        const size_t len = CodepointAt(p, i, n, &cp);
        if ( !len )
            return TEXT_UTF8;
        if ( !PrintableCp(cp) )
            return TEXT_CONTROL;
        if ( cp != ' ' )
            visible = true;
        if ( ++scalars > kMaxScalars )
            return TEXT_LONG;
        i += len;
    }
    return visible ? TEXT_OK : TEXT_EMPTY;
}
inline TextRefuse CheckText(const std::string &s) { return CheckText((const uint8_t *)s.data(), s.size()); }

// ---- the input line ---------------------------------------------------------------------------------------------
// Typed bytes arrive one at a time (the system's text input in UTF-8). A byte joins the line when the line stays
// within kMaxBytes and kMaxScalars and only whole characters count; a character that would not fit is not begun; control
// bytes are not taken. Backspace takes the last whole character with its marks (a grapheme cluster). The caret is always
// the end of the line.
struct Input
{
    std::string text;
    size_t pending = 0;           // continuation bytes the last character still needs

    Input() { text.reserve(kMaxBytes + 8); }
    void Clear()
    {
        text.clear();
        pending = 0;
    }
    // the bytes of whole characters (a character still being typed is not part of the line yet)
    size_t Whole() const { return text.size() - (pending ? Partial() : 0); }
    size_t Partial() const
    {
        size_t k = text.size();
        while ( k > 0 && ((uint8_t)text[k - 1] & 0xC0) == 0x80 )
            k--;
        return k > 0 ? text.size() - (k - 1) : 0;
    }
    // false: the byte was not taken
    bool Type(uint8_t c)
    {
        if ( pending )
        {
            if ( (c & 0xC0) != 0x80 )
            {
                // a new character before the last one was complete: the broken one goes
                text.resize(text.size() - Partial());
                pending = 0;
            }
            else
            {
                text += (char)c;
                pending--;
                if ( !pending )
                {
                    // the whole character: printable, or it goes
                    const size_t len = Partial();
                    uint32_t cp = 0;
                    const size_t start = text.size() - len;
                    if ( CodepointAt((const uint8_t *)text.data(), start, text.size(), &cp) != len || !PrintableCp(cp) )
                    {
                        text.resize(start);
                        return false;
                    }
                }
                return true;
            }
        }
        size_t need;
        if ( c < 0x80 )
            need = 0;
        else if ( (c & 0xE0) == 0xC0 )
            need = 1;
        else if ( (c & 0xF0) == 0xE0 )
            need = 2;
        else if ( (c & 0xF8) == 0xF0 )
            need = 3;
        else
            return false;   // a stray continuation byte or a byte no UTF-8 has
        if ( need == 0 && (c < 0x20 || c == 0x7F) )
            return false;
        if ( text.size() + 1 + need > kMaxBytes || Scalars((const uint8_t *)text.data(), text.size()) + 1 > kMaxScalars )
            return false;   // the line is full: the character is not begun
        text += (char)c;
        pending = need;
        return true;
    }
    // Backspace: the character being typed, else the last whole character with its marks, goes
    void Back()
    {
        if ( text.empty() )
            return;
        if ( pending )
        {
            text.resize(text.size() - Partial());
            pending = 0;
            return;
        }
        text.resize(ClusterBefore(text, text.size()));
    }
    // the line to send (whole characters only)
    std::string Line() const { return text.substr(0, Whole()); }
};

// ---- CK_CHAT_SEND (version 4) ----------------------------------------------------------------------------------
// payload: 0 u32 the sender's line number (nonzero, rising per sender and session)  4 u16 length (1..800)  6 u16 0,
// then the line's bytes (exactly length; at most 200 characters)
struct Send
{
    uint32_t number = 0;
    std::string text;
};
inline void Put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
inline uint16_t Get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline size_t EncodeSend(uint32_t number, const std::string &text, uint8_t *out)
{
    const size_t n = text.size() > kMaxBytes ? kMaxBytes : text.size();
    memset(out, 0, kSendHead);
    Put32(out, number);
    Put16(out + 4, (uint16_t)n);
    memcpy(out + kSendHead, text.data(), n);
    return kSendHead + n;
}
inline bool DecodeSend(const uint8_t *p, size_t n, Send *s, TextRefuse *why = nullptr)
{
    if ( !p || n < kSendHead + 1 || n > kSendMax || p[6] || p[7] )
        return false;
    const size_t len = Get16(p + 4);
    if ( len == 0 || n != kSendHead + len || Get32(p) == 0 )
        return false;
    const TextRefuse t = CheckText(p + kSendHead, len);
    if ( why )
        *why = t;
    if ( t != TEXT_OK )
        return false;
    s->number = Get32(p);
    s->text.assign((const char *)p + kSendHead, len);
    return true;
}

// ---- CK_CHAT_LINE (version 4) ----------------------------------------------------------------------------------
// payload: 0 u32 the host's line number (nonzero, rising per session)  4 u8 the author's seat (0..3)  5 u8 the name's
// length (1..20)  6 u16 the text's length (1..800)  8 u32 the author's binding generation (nonzero)  12 the name (the
// host's roster name of that seat: printable ASCII), then the line's bytes (at most 200 characters). The name rides with
// the line, so a line that arrives before the roster, or after its author left, still shows who wrote it.
struct Line
{
    uint32_t number = 0;
    uint8_t seat = 0;
    uint32_t generation = 0;
    std::string name;
    std::string text;
};
inline bool NameOk(const uint8_t *p, size_t n)
{
    if ( n == 0 || n > kNameMax )
        return false;
    for ( size_t i = 0; i < n; i++ )
        if ( p[i] < 32 || p[i] > 126 )
            return false;
    return true;
}
inline size_t EncodeLine(const Line &l, uint8_t *out)
{
    const size_t n = l.text.size() > kMaxBytes ? kMaxBytes : l.text.size();
    const size_t nn = l.name.empty() ? 1 : (l.name.size() > kNameMax ? kNameMax : l.name.size());
    memset(out, 0, kLineHead);
    Put32(out, l.number);
    out[4] = l.seat;
    out[5] = (uint8_t)nn;
    Put16(out + 6, (uint16_t)n);
    Put32(out + 8, l.generation);
    if ( l.name.empty() )
        out[kLineHead] = '?';
    else
        memcpy(out + kLineHead, l.name.data(), nn);
    memcpy(out + kLineHead + nn, l.text.data(), n);
    return kLineHead + nn + n;
}
inline bool DecodeLine(const uint8_t *p, size_t n, Line *l)
{
    if ( !p || n < kLineHead + 2 || n > kLineMax )
        return false;
    const size_t nn = p[5], len = Get16(p + 6);
    if ( len == 0 || nn == 0 || n != kLineHead + nn + len || Get32(p) == 0 || p[4] >= kSeats || Get32(p + 8) == 0 )
        return false;
    if ( !NameOk(p + kLineHead, nn) || CheckText(p + kLineHead + nn, len) != TEXT_OK )
        return false;
    l->number = Get32(p);
    l->seat = p[4];
    l->generation = Get32(p + 8);
    l->name.assign((const char *)p + kLineHead, nn);
    l->text.assign((const char *)p + kLineHead + nn, len);
    return true;
}

// ---- CK_CHAT_RESULT ---------------------------------------------------------------------------------------------
// payload: 0 u32 the sender's line number  4 u8 result  5 u8[3] 0
enum Result : uint8_t { RES_NONE = 0, RES_SENT = 1, RES_TOO_FAST = 2, RES_REFUSED = 3,
                       RES_STALE = 4 };   // sent in a mission (or lobby) that is over at the host: not shown
inline size_t EncodeResult(uint32_t number, uint8_t result, uint8_t *out)
{
    memset(out, 0, kResultBytes);
    Put32(out, number);
    out[4] = result;
    return kResultBytes;
}
inline bool DecodeResult(const uint8_t *p, size_t n, uint32_t *number, uint8_t *result)
{
    if ( !p || n != kResultBytes || p[5] || p[6] || p[7] || Get32(p) == 0 || p[4] == RES_NONE || p[4] > RES_STALE )
        return false;
    *number = Get32(p);
    *result = p[4];
    return true;
}

// ---- seen numbers -----------------------------------------------------------------------------------------------
// The newest number taken and which of the kWindow numbers behind it were taken: a number seen before is a repeat; a
// late number never seen is taken once; one kWindow or more behind the newest counts as seen (too old to tell).
struct Seen
{
    uint32_t top = 0;
    uint64_t bits = 0;            // bit i: top - i was taken (bit 0: top)
    bool Has(uint32_t n) const
    {
        if ( top == 0 || n == 0 )
            return false;
        if ( Newer(n, top) )
            return false;
        const uint32_t back = top - n;
        if ( back >= (uint32_t)kWindow )
            return true;
        return (bits >> back) & 1u;
    }
    // false: seen already (a repeat or too old)
    bool Take(uint32_t n)
    {
        if ( n == 0 || Has(n) )
            return false;
        if ( top == 0 || Newer(n, top) )
        {
            const uint32_t shift = top == 0 ? (uint32_t)kWindow : n - top;
            bits = shift >= (uint32_t)kWindow ? 0 : bits << shift;
            bits |= 1u;
            top = n;
        }
        else
            bits |= (uint64_t)1 << (top - n);
        return true;
    }
};

// A sender's lines out to the host, by number, until the host answers. A line the host held back stays here until the
// player has it in the field again (it comes back when the field is empty); no line is ever dropped to make room: with
// every slot taken, the next line waits in the field (Full). A line not answered is sent again (the same number: the
// host gives the same answer) every kRetryMs, kTries times in all; one still not answered after kExpireMs, or one sent
// in a mission (or lobby) that is over here, comes back to the field marked "not confirmed" (it may have been shown).
struct Drafts
{
    enum : uint8_t { FREE = 0, WAITING, RETURNED };
    enum : uint8_t { WHY_NONE = 0, WHY_TOO_FAST, WHY_REFUSED, WHY_UNCONFIRMED };
    uint32_t number[kDrafts] = {0};
    std::string text[kDrafts];
    uint8_t state[kDrafts] = {0};
    uint8_t why[kDrafts] = {0};
    uint32_t firstAt[kDrafts] = {0}, sentAt[kDrafts] = {0}, epoch[kDrafts] = {0};
    uint8_t tries[kDrafts] = {0};
    bool Full() const
    {
        for ( int i = 0; i < kDrafts; i++ )
            if ( state[i] == FREE )
                return false;
        return true;
    }
    // false: every slot is taken (nothing is overwritten). now: wall ms; ep: the mission (or 0, the lobby) it is sent in
    bool Add(uint32_t n, const std::string &t, uint32_t now = 0, uint32_t ep = 0)
    {
        if ( !n )
            return false;
        for ( int i = 0; i < kDrafts; i++ )
            if ( state[i] == FREE )
            {
                number[i] = n;
                text[i] = t;
                state[i] = WAITING;
                why[i] = WHY_NONE;
                firstAt[i] = sentAt[i] = now;
                epoch[i] = ep;
                tries[i] = 1;
                return true;
            }
        return false;
    }
    void Free(int i)
    {
        state[i] = FREE;
        number[i] = 0;
        text[i].clear();
        why[i] = WHY_NONE;
    }
    // a line that never left this computer: its slot is free again
    void Drop(uint32_t n)
    {
        for ( int i = 0; i < kDrafts; i++ )
            if ( state[i] == WAITING && number[i] == n && n )
                Free(i);
    }
    // the host's answer for that number: sent (the slot is free) or held back for `reason` (the line is kept to come
    // back). false: not waiting (answered before)
    bool Answer(uint32_t n, bool sent, uint8_t reason = WHY_TOO_FAST)
    {
        for ( int i = 0; i < kDrafts; i++ )
            if ( state[i] == WAITING && number[i] == n && n )
            {
                if ( sent )
                    Free(i);
                else
                {
                    state[i] = RETURNED;
                    why[i] = reason;
                }
                return true;
            }
        return false;
    }
    // each frame: the numbers to send again now (into resend, at most cap; their send time is stamped), and the lines
    // that come back not confirmed (returned: how many). ep: the mission (or 0) this computer is in now
    int Tick(uint32_t now, uint32_t ep, uint32_t *resend, int cap, int *returned)
    {
        int n = 0, back = 0;
        for ( int i = 0; i < kDrafts; i++ )
        {
            if ( state[i] != WAITING )
                continue;
            if ( epoch[i] != ep || now - firstAt[i] >= kExpireMs )
            {
                state[i] = RETURNED;
                why[i] = WHY_UNCONFIRMED;
                back++;
                continue;
            }
            if ( now - sentAt[i] >= kRetryMs && tries[i] < kTries && n < cap )
            {
                resend[n++] = number[i];
                sentAt[i] = now;
                tries[i]++;
            }
        }
        if ( returned )
            *returned = back;
        return n;
    }
    const std::string *TextOf(uint32_t n) const
    {
        for ( int i = 0; i < kDrafts; i++ )
            if ( state[i] == WAITING && number[i] == n && n )
                return &text[i];
        return nullptr;
    }
    int Returned() const
    {
        int c = 0;
        for ( int i = 0; i < kDrafts; i++ )
            c += state[i] == RETURNED;
        return c;
    }
    // the oldest line held back, taken out with why it came back (false: none)
    bool TakeReturned(std::string *t, uint8_t *reason = nullptr)
    {
        int best = -1;
        for ( int i = 0; i < kDrafts; i++ )
            if ( state[i] == RETURNED && (best < 0 || Newer(number[best], number[i])) )
                best = i;
        if ( best < 0 )
            return false;
        if ( t )
            t->swap(text[best]);
        if ( reason )
            *reason = why[best];
        Free(best);
        return true;
    }
    void Clear()
    {
        for ( int i = 0; i < kDrafts; i++ )
            Free(i);
    }
};

// ---- the host's rules per seat ----------------------------------------------------------------------------------
// A burst of kBurst lines, then one each kRefillMs (a token bucket); a line number not newer than the last one taken
// from that binding is a repeat (shown once). A new binding in the seat starts afresh.
struct SeatRule
{
    uint32_t generation = 0;
    Seen seen;                    // this binding's line numbers taken
    int tokens = kBurst;
    uint32_t refillAt = 0;        // wall ms the bucket was last topped up
    // the answer given to each of this binding's recent numbers: a number sent again gets the same answer (a line held
    // back once is never shown later)
    uint32_t outNumber[kWindow] = {0};
    uint8_t outResult[kWindow] = {0};
    int outNext = 0;

    enum Verdict { V_TAKE = 0, V_REPEAT, V_TOO_FAST };
    uint8_t Remembered(uint32_t number) const
    {
        for ( int i = 0; i < kWindow; i++ )
            if ( outNumber[i] == number && number )
                return outResult[i];
        return RES_NONE;
    }
    void Remember(uint32_t number, uint8_t result)
    {
        for ( int i = 0; i < kWindow; i++ )
            if ( outNumber[i] == number && number )
            {
                outResult[i] = result;
                return;
            }
        outNumber[outNext] = number;
        outResult[outNext] = result;
        outNext = (outNext + 1) % kWindow;
    }
    void Bind(uint32_t gen, uint32_t now)
    {
        if ( gen != generation )
        {
            *this = SeatRule();
            generation = gen;
            refillAt = now;
        }
    }
    // again: the answer to give a repeat (the one given before)
    Verdict Offer(uint32_t gen, uint32_t number, uint32_t now, uint8_t *again = nullptr)
    {
        Bind(gen, now);
        // top up: one token for every kRefillMs since the last top-up
        const uint32_t since = now - refillAt;
        if ( since >= kRefillMs )
        {
            const uint32_t add = since / kRefillMs;
            tokens = (int)(tokens + add > (uint32_t)kBurst ? kBurst : tokens + add);
            refillAt += add * kRefillMs;
        }
        const uint8_t before = Remembered(number);
        if ( before != RES_NONE || seen.Has(number) )
        {
            if ( again )
                *again = before != RES_NONE ? before : (uint8_t)RES_SENT;
            return V_REPEAT;
        }
        if ( tokens <= 0 )
        {
            Remember(number, RES_TOO_FAST);
            return V_TOO_FAST;
        }
        tokens--;
        seen.Take(number);
        Remember(number, RES_SENT);
        return V_TAKE;
    }
};

// ---- the transcript ---------------------------------------------------------------------------------------------
// The last kTranscript lines, oldest first; each with its author's seat and name as the host stamped them. A guest
// takes a relayed line once (a host line number not seen before, even when it comes late).
struct Entry
{
    uint8_t seat = 0;
    std::string name;
    std::string text;
    uint32_t at = 0;              // wall ms it arrived here (the overlay shows it for kShowMs)
    uint32_t number = 0;          // the host's line number (0: unknown); the transcript keeps them in this order
    uint32_t arrival = 0;         // local identity survives reordering and eviction of an older message
};
struct Transcript
{
    Entry e[kTranscript];
    int count = 0;
    int first = 0;
    uint32_t lastNumber = 0;      // the host: the last line number it gave
    Seen seen;                    // a guest: the host's line numbers taken
    uint32_t changes = 0;         // rises with every line (the display re-wraps only then)

    void Clear()
    {
        for ( Entry &x : e )
        {
            x.name.clear();
            x.text.clear();
        }
        count = first = 0;
        lastNumber = 0;
        seen = Seen();
        changes++;
    }
    void Add(uint8_t seat, const std::string &name, const std::string &text, uint32_t now = 0)
    {
        int at;
        if ( count < kTranscript )
            at = (first + count++) % kTranscript;
        else
        {
            at = first;
            first = (first + 1) % kTranscript;
        }
        e[at].seat = seat;
        e[at].name = name;
        e[at].text = text;
        e[at].at = now;
        e[at].number = 0;
        e[at].arrival = ++changes;
    }
    // a relayed line: false when that number was taken before (a repeat)
    // a relayed line: false when that number was taken before (a repeat). A late line takes its place by number among
    // the lines kept (a reply never shows before what it answers); its own arrival time stays for the overlay
    bool AddRelayed(uint32_t number, uint8_t seat, const std::string &name, const std::string &text, uint32_t now = 0)
    {
        if ( !seen.Take(number) )
            return false;
        Add(seat, name, text, now);
        int k = count - 1;
        e[(first + k) % kTranscript].number = number;
        while ( k > 0 && e[(first + k - 1) % kTranscript].number && Newer(e[(first + k - 1) % kTranscript].number, number) )
        {
            std::swap(e[(first + k - 1) % kTranscript], e[(first + k) % kTranscript]);
            k--;
        }
        return true;
    }
    const Entry &At(int i) const { return e[(first + i) % kTranscript]; }
};

struct HistoryRow
{
    int entry = 0;
    uint32_t arrival = 0;
    size_t from = 0, to = 0;
    bool first = false;
};

struct ScrollRange
{
    int older = 0, newer = 0;
};

inline ScrollRange VisibleRange(int count, int shown, int offset)
{
    const int extra = count > shown ? count - shown : 0;
    const int back = offset < 0 ? 0 : offset > extra ? extra : offset;
    return {extra - back, back};
}

// Preserve the last visible wrapped line, even when the oldest entry falls off a full transcript.
// If that line itself has expired, stay as far back as the available history allows.
inline int OffsetFor(const HistoryRow *rows, int count, const HistoryRow &previous)
{
    for ( int i = 0; i < count; ++i )
        if ( rows[i].arrival == previous.arrival && rows[i].from == previous.from )
            return count - 1 - i;
    return count;
}

// ---- the overlay in a mission ------------------------------------------------------------------------------------------
constexpr uint32_t kShowMs = 10000;   // a line shows over the game this long after it arrived
constexpr int kOverlayLines = 4;      // ... at most this many lines at once (the newest)
constexpr int kOverlayRows = 6;       // ... in at most this many rows (wrapped)
constexpr int kOpenRows = 8;          // rows of the scrollback above the open chat line
// The first transcript entry shown over the game now: the newest kOverlayLines that arrived less than showMs ago
// (t.count: none). Entries arrive in order, so the recent ones are a tail of the transcript.
inline int FirstRecent(const Transcript &t, uint32_t now, uint32_t showMs = kShowMs, int maxLines = kOverlayLines)
{
    int first = t.count;
    while ( first > 0 && t.count - first < maxLines && (uint32_t)(now - t.At(first - 1).at) < showMs )
        first--;
    return first;
}

// The overlay's box: at most `want` wide (kept to the screen), `rows` rows of `rowH` above the bottom bar at the right;
// x, y its top left. The engine moves it clear of the sight, the windows and the message lines (src/display_fit.h).
struct OverlayBox
{
    int x = 0, y = 0, w = 0, h = 0;
};
inline OverlayBox OverlayPlace(int screenW, int screenH, int rowH, int rows)
{
    OverlayBox b;
    const int margin = 16;
    int w = screenW * 40 / 100;
    if ( w < 240 )
        w = 240;
    if ( w > 560 )
        w = 560;
    if ( w > screenW - 2 * margin )
        w = screenW - 2 * margin;
    b.w = w < 1 ? 1 : w;
    b.h = rows * rowH;
    b.x = screenW - b.w - margin;
    b.y = screenH - screenH * 8 / 100 - rowH - b.h;   // above the bottom bar, a row free
    if ( b.y < 0 )
        b.y = 0;
    return b;
}

// What this computer's chat did in the session (the local diagnostics' counts; no text)
struct Counters
{
    uint32_t sent = 0;        // lines this computer sent (a guest: the host answered "sent")
    uint32_t lines = 0;       // lines shown here (relayed or own)
    uint32_t held = 0;        // lines of this computer's the host held back (or refused)
    uint32_t repeats = 0;     // lines that arrived again (shown once)
    uint32_t scrollback = 0;  // lines kept now
};

// ---- wrapping ---------------------------------------------------------------------------------------------------
// The byte offsets where a text is cut into rows no wider than `room` (measure(text) = its width): at the last space
// that fits, else at the last whole character that fits. Never inside a character or between a character and its marks.
template <typename Measure>
int WrapRows(const std::string &text, int room, Measure measure, size_t *cuts, int maxCuts, int firstRoom = -1)
{
    int n = 0;
    size_t at = 0;
    while ( at < text.size() && n < maxCuts )
    {
        const int r = (n == 0 && firstRoom >= 0) ? firstRoom : room;
        if ( measure(text.substr(at)) <= r )
            break;
        size_t lastFit = at, lastSpace = std::string::npos;
        size_t i = at;
        while ( i < text.size() )
        {
            uint32_t cp = 0;
            CodepointAt((const uint8_t *)text.data(), i, text.size(), &cp);
            const size_t len = ClusterEnd((const uint8_t *)text.data(), i, text.size()) - i;
            if ( measure(text.substr(at, i + len - at)) > r )
                break;
            i += len;
            lastFit = i;
            if ( cp == ' ' )
                lastSpace = i;
        }
        size_t cut = (lastSpace != std::string::npos && lastSpace > at) ? lastSpace : lastFit;
        if ( cut <= at )
        {
            // not even one character fits: one character (with its marks) per row
            cut = ClusterEnd((const uint8_t *)text.data(), at, text.size());
        }
        cuts[n++] = cut;
        at = cut;
    }
    return n;
}

// ---- fixed phrases ----------------------------------------------------------------------------------------------
// The lines a player sends without typing (the headset's away / back notices, the VR quick phrases) travel as ordinary
// chat text in the sender's language. A reader knows one when the text is that phrase in any of the game's languages
// (the built-in tables and the reader's own): the host's away notice then tells a guest why the pause cannot be
// resumed, and each reader can show the phrase in its own language. Nothing changes on the wire.
enum Phrase { PH_NONE = 0, PH_AWAY, PH_BACK, PH_READY, PH_HELP, PH_COMING, PH_THANKS, PH_COUNT };
struct PhraseBook
{
    std::vector<std::string> texts[PH_COUNT];   // every language's text of each phrase
    void Add(int phrase, const std::string &text)
    {
        if ( phrase > PH_NONE && phrase < PH_COUNT && !text.empty() )
            texts[phrase].push_back(text);
    }
    // the phrase a line is (PH_NONE: typed text); exact text, spaces around it ignored
    int Find(const std::string &line) const
    {
        const size_t b = line.find_first_not_of(' ');
        if ( b == std::string::npos )
            return PH_NONE;
        const std::string t = line.substr(b, line.find_last_not_of(' ') - b + 1);
        for ( int p = PH_NONE + 1; p < PH_COUNT; p++ )
            for ( const std::string &x : texts[p] )
                if ( x == t )
                    return p;
        return PH_NONE;
    }
};

// A guest's headset notice (away / back) must reach the host even when the chat limit holds a line back: the latest
// notice is kept and sent again, with a new line number, until the host has shown it. Held back as too soon: again
// after kRefillMs; no answer: again after kNoticeRetryMs; given up after kNoticeGiveUpMs (the host is gone). A newer
// notice replaces one still waiting. It never goes into the chat field and never uses this computer's own pacing.
constexpr uint32_t kNoticeRetryMs = 3000;
constexpr uint32_t kNoticeGiveUpMs = 30000;
struct NoticeSender
{
    std::string text;
    uint32_t number = 0;      // the line number it was last sent with (0: not sent yet)
    uint32_t sentAt = 0;
    uint32_t firstAt = 0;
    bool waiting = false;
    void Set(const std::string &t, uint32_t now)
    {
        text = t;
        number = 0;
        sentAt = 0;
        firstAt = now;
        waiting = true;
    }
    bool Due(uint32_t now)
    {
        if ( waiting && now - firstAt >= kNoticeGiveUpMs )
            waiting = false;
        return waiting && (number == 0 || now - sentAt >= kNoticeRetryMs);
    }
    void Sent(uint32_t n, uint32_t now)
    {
        number = n;
        sentAt = now;
    }
    // the host's answer to line `n`: true when it was this notice's (then the drafts do not take it)
    bool Answer(uint32_t n, uint8_t result, uint32_t now)
    {
        if ( !n || n != number )
            return false;
        if ( !waiting )
            return true;   // an answer again, after the notice was settled
        if ( result == RES_TOO_FAST )
            sentAt = now - kNoticeRetryMs + kRefillMs;   // again once the host's limit has a token
        else
            waiting = false;   // shown (or refused for good: a mission that is over)
        return true;
    }
};

// A message in `fullRows` rows of `room`, then (when it needs more) one last row of `lastRoom` beside a button.
// What still does not fit is cut off at the end of that last row.
template <typename Measure>
std::vector<std::string> WrapNotes(const std::string &text, int room, int fullRows, int lastRoom, Measure measure)
{
    std::vector<std::string> rows;
    if ( text.empty() || fullRows <= 0 )
        return rows;
    size_t cuts[8];
    const int maxCuts = fullRows < 8 ? fullRows : 8;
    const int n = WrapRows(text, room, measure, cuts, maxCuts);
    size_t at = 0;
    for ( int i = 0; i < n; i++ )
    {
        rows.push_back(text.substr(at, cuts[i] - at));
        at = cuts[i];
    }
    const std::string rest = text.substr(at);
    if ( n < maxCuts )
        rows.push_back(rest);   // the whole message in full rows
    else if ( lastRoom > 0 )
    {
        size_t cut = 0;
        const int m = WrapRows(rest, lastRoom, measure, &cut, 1);
        rows.push_back(m ? rest.substr(0, cut) : rest);
    }
    return rows;
}

} // namespace CoopChat

// ---- the engine side (src/coop_chat.cpp): only in a shared co-op session's lobby and map --------------------------
class NC_STACK_ypaworld;
struct TInputState;
namespace CoopChat
{
void RegisterKinds();
bool Submit(NC_STACK_ypaworld *yw);       // the input line sent (false: nothing to send)
// the map's keys: typed bytes, Backspace, Enter with text (true: taken; Enter on an empty line is the caller's)
bool TypeKeys(NC_STACK_ypaworld *yw, TInputState *inpt);
bool EnterKey(NC_STACK_ypaworld *yw);     // Enter in the chat field: the line sent (not when it ends an input
                                          // method's composition); false: an empty line (the caller's Enter)
bool Typed(uint8_t c);                    // the lobby's chat row: one typed byte
void Quick(NC_STACK_ypaworld *yw, const std::string &phrase);
// the headset's away / back notice: a guest sends it until the host has shown it (NoticeSender); the host shows it at
// once. Neither uses this computer's own chat pacing.
void PresenceNotice(NC_STACK_ypaworld *yw, const std::string &phrase);
void NoticeFrame(NC_STACK_ypaworld *yw);  // every network frame: a waiting notice sent again when due
void Scroll(int rows);                    // the stored lines scrolled back (+) or forward (-) (Page Up / Page Down)
void Backspace();
bool HasText();
const std::string &FieldText(NC_STACK_ypaworld *yw, int width);   // the end of the input line that fits `width`
void DrawOnMap(NC_STACK_ypaworld *yw, int x, int bottom, int w, int rows);
ScrollRange DrawInLobby(NC_STACK_ypaworld *yw, int x, int top, int w, int rows, bool arrows = false);
void Focus();                             // the chat field has the focus this frame (the system's text comes to it whole)
void Blur();                              // ... it lost it: an input method's composition is cleared, a fresh Enter needed
void Unfocus();                           // ... and the system's text goes to it no more from now on (the lobby left the chat row)
void Frame(NC_STACK_ypaworld *yw);        // every network frame: a guest's unanswered lines sent again or given back
void MissionStopped();                    // the mission is taken down: the line closes, nothing stays held back
void NewTransport();                      // a fresh session of the host's: the line numbers start again
void SessionEnd();
// ---- inside a mission ----
// the frame's input (src/main.cpp, after the ally's chat line): the chat key opens the line; while it is open the frame's
// whole input is the line's
void MissionInput(NC_STACK_ypaworld *yw, TInputState *in, bool mission);
bool MissionOpen();
// the chat line held this frame's input (open, opening or closing): the game's own input preprocessing (mouse turn,
// stick and lever handling, brake) does not run on it
bool HeldThisFrame();
// the lines over the game and the open line (src/yw.cpp, after the HUD and the message lines)
void DrawInMission(NC_STACK_ypaworld *yw);
// a short line for this player: over the game in a mission, else on the co-op page
void Notice(const std::string &text);
// ... over the game at this mission's start (said before its first frame)
void MissionNotice(const std::string &text);
const Counters &Counts();
#ifdef UA_TEST_HOOKS
void TestSay(NC_STACK_ypaworld *yw, const std::string &text);
void TestWatchInput(const TInputState *in);
const std::string &TestField();
#endif
}

#endif
