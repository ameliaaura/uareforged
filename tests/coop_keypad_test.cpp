// The co-op page's on-screen keypad (src/coop_keypad.h): its layout, where a click lands, what each field takes, the
// code's grouping and check, DONE / CANCEL. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_keypad_test.cpp -o coop_keypad_test
#include "coop_keypad.h"

#include <cstdio>
#include <set>
#include <string>

namespace KP = CoopKeypad;

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

// presses the key that types `ch` (found on the grid as a player would find it)
static KP::Outcome PressChar(KP::Pad *p, char ch)
{
    for ( int r = 0; r < KP::kKeyRows; r++ )
        for ( int c = 0; c < KP::kCols; c++ )
        {
            const KP::Cell k = KP::At(r, c);
            if ( k.key == KP::K_CHAR && k.ch == ch )
                return KP::Press(p, k);
        }
    return KP::O_NONE;
}

static KP::Cell Special(KP::Key key)
{
    for ( int c = 0; c < KP::kCols; c++ )
        if ( KP::At(KP::kKeyRows - 1, c).key == key )
            return KP::At(KP::kKeyRows - 1, c);
    return KP::Cell();
}

static void Layout()
{
    // A-Z, 0-9, dash, dot, colon, space: each exactly once; BACK, CLEAR, CANCEL, DONE two columns each on the last row
    std::set<char> seen;
    int chars = 0;
    for ( int r = 0; r < KP::kKeyRows - 1; r++ )
        for ( int c = 0; c < KP::kCols; c++ )
        {
            const KP::Cell k = KP::At(r, c);
            Check(k.key == KP::K_CHAR, "rows 1-5 hold characters");
            seen.insert(k.ch);
            chars++;
        }
    Check(chars == 40 && seen.size() == 40, "40 different characters");
    for ( char ch = 'A'; ch <= 'Z'; ch++ )
        Check(seen.count(ch) == 1, std::string("letter ") + ch);
    for ( char ch = '0'; ch <= '9'; ch++ )
        Check(seen.count(ch) == 1, std::string("digit ") + ch);
    Check(seen.count('-') && seen.count('.') && seen.count(':') && seen.count(' '), "dash, dot, colon, space");
    const KP::Key last[] = {KP::K_BACK, KP::K_BACK, KP::K_CLEAR, KP::K_CLEAR, KP::K_CANCEL, KP::K_CANCEL, KP::K_DONE, KP::K_DONE};
    for ( int c = 0; c < KP::kCols; c++ )
        Check(KP::At(KP::kKeyRows - 1, c).key == last[c], "last row: BACK CLEAR CANCEL DONE, two wide");
    Check(KP::KeyWidth(KP::kKeyRows - 1) == 2 && KP::KeyWidth(0) == 1, "key widths");
    Check(KP::At(-1, 0).key == KP::K_NONE && KP::At(KP::kKeyRows, 0).key == KP::K_NONE && KP::At(0, KP::kCols).key == KP::K_NONE &&
          KP::At(0, -1).key == KP::K_NONE, "outside the grid: no key");

    // a click's column: eight equal parts of the row, nothing outside it
    Check(KP::ColumnAt(100, 100, 800) == 0 && KP::ColumnAt(199, 100, 800) == 0 && KP::ColumnAt(200, 100, 800) == 1, "columns 0, 1");
    Check(KP::ColumnAt(899, 100, 800) == 7, "the last pixel: column 7");
    Check(KP::ColumnAt(99, 100, 800) == -1 && KP::ColumnAt(900, 100, 800) == -1 && KP::ColumnAt(5, 0, 0) == -1, "outside: -1");
    // the list rows of the key rows: two each, from the first key row
    Check(KP::KeyRowOf(2, 3) == -1 && KP::KeyRowOf(3, 3) == 0 && KP::KeyRowOf(4, 3) == 0 && KP::KeyRowOf(5, 3) == 1, "key rows");
    Check(KP::KeyRowOf(3 + 2 * KP::kKeyRows - 1, 3) == KP::kKeyRows - 1 && KP::KeyRowOf(3 + 2 * KP::kKeyRows, 3) == -1, "past the keys");
}

static void CodeField()
{
    // the 24-character internet code, typed with the look-alikes a reader may press (O for 0, I and L for 1)
    const std::string code = "VZ00-003V-ZX04-HMAS-W94H";   // (a loopback code: read with the test switch, as test builds do)
    InviteCode::TestHomeLoopback() = true;
    KP::Pad p;
    KP::Open(&p, KP::F_CODE, "");
    Check(p.open && p.text.empty(), "opened empty");
    Check(KP::CodeCheck(p.text) == KP::C_EMPTY, "empty: no check line");
    int n = 0;
    for ( char ch : code )
    {
        if ( ch == '-' )
        {
            Check(PressChar(&p, '-') == KP::O_REFUSED, "a dash is drawn, never typed in a code");
            continue;
        }
        const char typed = ch == '0' && n % 2 ? 'O' : ch;   // every other zero as the letter O
        Check(PressChar(&p, typed) == KP::O_TYPED, std::string("typed ") + typed);
        n++;
        if ( n < 12 )
            Check(KP::CodeCheck(p.text) == KP::C_TYPING, "fewer symbols than a code: still typing");
    }
    Check(p.text.size() == 20, "20 symbols kept");
    Check(KP::Shown(p.field, p.text).size() == 24 && KP::Shown(p.field, p.text)[4] == '-' && KP::Shown(p.field, p.text)[19] == '-',
          "shown in groups of four with dashes");
    Check(KP::CodeCheck(p.text) == KP::C_OK, "the whole code: looks right");
    InviteCode::Code c1, c2;
    Check(InviteCode::Read(KP::Result(p), &c1) == InviteCode::OK && InviteCode::Read(code, &c2) == InviteCode::OK && c1.ip == c2.ip &&
          c1.port == c2.port && c1.key == c2.key, "the result reads as the same code");
    InviteCode::TestHomeLoopback() = false;
    Check(JoinTarget::CodeTextOk(KP::Result(p)) && JoinTarget::CodeLike(KP::Result(p)), "the join box takes the result");

    // a slip: one symbol wrong -> check it for a typo; BACK and the right one -> looks right again
    Check(KP::Press(&p, Special(KP::K_BACK)) == KP::O_TYPED && PressChar(&p, 'J') == KP::O_TYPED, "a wrong last symbol");
    Check(KP::CodeCheck(p.text) == KP::C_TYPO, "a wrong symbol: check for a typo");
    KP::Press(&p, Special(KP::K_BACK));
    PressChar(&p, 'H');
    Check(KP::CodeCheck(p.text) == KP::C_OK, "corrected");
    // U is no symbol of a code: dim and refused; the box never grows past its room
    Check(!KP::Usable(p, KP::At(2, 4)) && KP::At(2, 4).ch == 'U' && PressChar(&p, 'U') == KP::O_REFUSED, "U refused in a code");
    while ( PressChar(&p, '7') == KP::O_TYPED ) {}
    Check(p.text.size() == KP::MaxLen(KP::F_CODE) && KP::Shown(p.field, p.text).size() <= JoinTarget::kCodeTextMax &&
          JoinTarget::CodeTextOk(KP::Result(p)), "full: the grouped text still fits the box");
    Check(KP::CodeCheck(p.text) == KP::C_TYPO, "too long: check for a typo");
    Check(KP::Press(&p, Special(KP::K_CLEAR)) == KP::O_TYPED && p.text.empty(), "CLEAR");
    Check(KP::Press(&p, Special(KP::K_CLEAR)) == KP::O_NONE && KP::Press(&p, Special(KP::K_BACK)) == KP::O_NONE, "nothing to clear");
    // the home code: 12 symbols
    KP::Pad h;
    KP::Open(&h, KP::F_CODE, InviteCode::Encode(0xC0A80114u, 61234));
    Check(h.text.size() == 12 && KP::CodeCheck(h.text) == KP::C_OK, "a home code opened from the box: its symbols, looks right");
    h.text[5] = h.text[5] == '7' ? '8' : '7';
    Check(KP::CodeCheck(h.text) == KP::C_TYPO, "a home code with a slip: typo");
    // a text the box held that the field would not take opens empty
    KP::Pad bad;
    KP::Open(&bad, KP::F_CODE, "abc!");
    Check(bad.text.empty(), "an unusable text: opened empty");
}

static void LongCodes()
{
    const uint8_t ip[16] = {0xfd, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    for ( const auto &code : {InviteCode::Encode6(ip, 61234, 7),
                              InviteCode::EncodeBoth(0x515245a0u /* 81.2.69.160: an outside address */, 61234, ip, 61234, 7)} )
    {
        KP::Pad pad;
        KP::Open(&pad, KP::F_CODE, "");
        const std::string symbols = KP::CodeSymbolsOf(code);
        Check(symbols.size() == 40 || symbols.size() == 50, "long code fixture");
        for ( char c : symbols )
        {
            Check(KP::CodeCheck(pad.text) == (pad.text.empty() ? KP::C_EMPTY : KP::C_TYPING),
                  "an unfinished IPv6 code is still being typed");
            Check(PressChar(&pad, c) == KP::O_TYPED, "long code key taken");
        }
        Check(KP::Result(pad) == code && KP::CodeCheck(pad.text) == KP::C_OK, "complete IPv6 code");
        pad.text.back() = pad.text.back() == '0' ? '1' : '0';
        Check(KP::CodeCheck(pad.text) == KP::C_TYPO, "complete IPv6 code with a typo");
    }
}

static void CallsignAndAddress()
{
    // the profile's name is the default callsign; the keypad changes it within the callsign's rules
    KP::Pad p;
    KP::Open(&p, KP::F_CALLSIGN, "Tester");
    Check(p.text == "Tester", "the callsign as it was");
    Check(KP::Press(&p, Special(KP::K_CLEAR)) == KP::O_TYPED, "cleared");
    Check(PressChar(&p, ' ') == KP::O_REFUSED, "no leading space");
    for ( char ch : std::string("RED 7") )
        Check(PressChar(&p, ch) == KP::O_TYPED, "callsign key");
    Check(KP::Result(p) == "RED 7", "callsign typed");
    for ( int i = 0; i < 30; i++ )
        PressChar(&p, 'X');
    Check(p.text.size() == 20 && CoopCampaign::CallsignOk(p.text), "at most 20 characters");
    Check(KP::Press(&p, Special(KP::K_DONE)) == KP::O_DONE && !p.open, "DONE closes");
    Check(KP::Press(&p, Special(KP::K_BACK)) == KP::O_NONE, "a closed pad takes nothing");
    // CANCEL closes; the caller keeps the old text
    KP::Pad q;
    KP::Open(&q, KP::F_CALLSIGN, "Tester");
    PressChar(&q, 'Z');
    Check(KP::Press(&q, Special(KP::K_CANCEL)) == KP::O_CANCEL && !q.open, "CANCEL closes");

    // a host address: letters, digits, dot, colon, dash; no space
    KP::Pad a;
    KP::Open(&a, KP::F_ADDRESS, "");
    for ( char ch : std::string("192.168.1.20:61234") )
        Check(PressChar(&a, ch) == KP::O_TYPED, "address key");
    Check(PressChar(&a, ' ') == KP::O_REFUSED, "no space in an address");
    Check(CoopCampaign::AddressOk(KP::Result(a)) && KP::Result(a) == "192.168.1.20:61234", "address typed");
    // a keyboard's characters go in as keys: a code's lower case as upper case, an address keeps its case
    KP::Pad k;
    KP::Open(&k, KP::F_CODE, "");
    Check(KP::Typed(&k, 'v') == KP::O_TYPED && k.text == "V", "a keyboard's v in a code: V");
    Check(KP::Typed(&a, 'x') == KP::O_TYPED && a.text.back() == 'x', "an address keeps its case");
}

int main()
{
    KP::Pad reply;
    KP::Open(&reply, KP::F_REPLY, "1234-5678-9ABC-DEF");
    Check(reply.text == "123456789ABCDEF", "reply opens without separators");
    Check(KP::Typed(&reply, 'u') == KP::O_REFUSED, "a reply rejects U");
    Check(KP::Typed(&reply, 'g') == KP::O_TYPED && KP::Result(reply) == "1234-5678-9ABC-DEFG", "reply groups");
    Check(KP::Typed(&reply, 'G') == KP::O_REFUSED, "single IPv4 reply length");
    for ( size_t n : {36u, 45u} )
    {
        KP::Open(&reply, KP::F_REPLY, std::string(n, n == 36 ? '2' : '3'));
        Check(reply.text.size() == n && KP::Typed(&reply, '1') == KP::O_REFUSED, "long replies have an exact limit");
        Check(KP::Result(reply).size() == n + (n - 1) / 4, "long reply groups");
    }
    Check(KP::Press(&reply, Special(KP::K_CANCEL)) == KP::O_CANCEL && !reply.open, "cancel a reply");
    Layout();
    CodeField();
    LongCodes();
    CallsignAndAddress();
    printf("coop_keypad_test: %d checks, %d failures\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
