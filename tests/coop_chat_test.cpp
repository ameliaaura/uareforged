// The chat of a shared co-op session (src/coop_chat.h): the text rules (200 bytes, UTF-8, control characters, leading
// digits), the input line, the two messages, the host's burst limit and repeats, the transcript and the wrapping. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_chat_test.cpp -o coop_chat_test
#include "coop_chat.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

using namespace CoopChat;

static const std::string kRu = "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82";             // Привет (12 bytes)
static const std::string kJa = "\xe3\x81\x93\xe3\x82\x93\xe3\x81\xab\xe3\x81\xa1\xe3\x81\xaf"; // こんにちは (15 bytes)

static void Text()
{
    Check(CheckText("hello there") == TEXT_OK, "text: spaces allowed");
    Check(CheckText("") == TEXT_EMPTY && CheckText("   ") == TEXT_EMPTY, "text: empty or only spaces refused");
    Check(CheckText(std::string(200, 'a')) == TEXT_OK, "text: 200 bytes taken");
    Check(CheckText(std::string(201, 'a')) == TEXT_LONG, "text: 201 bytes refused");
    Check(CheckText(kRu + " " + kJa) == TEXT_OK, "text: Russian and Japanese taken");
    Check(CheckText("123 go") == TEXT_OK && CheckText("42") == TEXT_OK, "text: leading digits are text");
    Check(CheckText("a\x01" "b") == TEXT_CONTROL && CheckText("a\tb") == TEXT_CONTROL && CheckText("a\nb") == TEXT_CONTROL &&
              CheckText("a\x7f") == TEXT_CONTROL, "text: C0 controls and DEL refused");
    Check(CheckText("a\xc2\x85" "b") == TEXT_CONTROL, "text: a C1 control (U+0085) refused");
    Check(CheckText("a\xe2\x80\xae" "b") == TEXT_CONTROL, "text: a direction override (U+202E) refused");
    Check(CheckText("a\xe2\x80\xa8") == TEXT_CONTROL, "text: the line separator refused");
    Check(CheckText("\xef\xbf\xbf") == TEXT_CONTROL, "text: a non-character refused");
    Check(CheckText("\xc0\xaf") == TEXT_UTF8, "text: an overlong '/' refused");
    Check(CheckText("\xed\xa0\x80") == TEXT_UTF8, "text: a surrogate refused");
    Check(CheckText("\xf4\x90\x80\x80") == TEXT_UTF8, "text: past U+10FFFF refused");
    Check(CheckText("ab\xd0") == TEXT_UTF8, "text: a character cut short refused");
    Check(CheckText("\x80" "ab") == TEXT_UTF8, "text: a stray continuation byte refused");
    Check(CheckText("\xf0\x9f\x98\x80") == TEXT_OK, "text: a four-byte character taken");
    // 200 bytes ending exactly on a character boundary, and one that would cross it
    std::string ru200;
    while ( ru200.size() + 2 <= 200 )
        ru200 += "\xd0\xb4";
    Check(ru200.size() == 200 && CheckText(ru200) == TEXT_OK, "text: 100 Cyrillic letters (200 bytes) taken");
    // H: 200 characters and 800 bytes, whichever comes first
    std::string ja;
    for ( int i = 0; i < 200; i++ )
        ja += "\xe3\x81\x82";
    Check(ja.size() == 600 && CheckText(ja) == TEXT_OK, "text: 200 kana (600 bytes) taken");
    Check(CheckText(ja + "\xe3\x81\x82") == TEXT_LONG, "text: a 201st kana refused");
    std::string em;
    for ( int i = 0; i < 200; i++ )
        em += "\xf0\x9f\x98\x80";   // 4-byte characters
    Check(em.size() == 800 && CheckText(em) == TEXT_OK && CheckText(em + "a") == TEXT_LONG, "text: 200 four-byte characters (800 bytes) taken, one more refused");
    Check(CheckText(std::string(200, 'a')) == TEXT_OK && CheckText(std::string(201, 'a')) == TEXT_LONG, "text: 200 ASCII letters, not 201");
}

static void Typing()
{
    Input in;
    for ( char c : std::string("hi there") )
        in.Type((uint8_t)c);
    Check(in.Line() == "hi there", "input: spaces typed");
    Check(!in.Type(0x07) && !in.Type('\n') && !in.Type(0x7f) && in.Line() == "hi there", "input: control bytes not taken");
    in.Back();
    in.Back();
    Check(in.Line() == "hi the", "input: backspace takes one character");
    in.Clear();
    for ( char c : kRu )
        in.Type((uint8_t)c);
    Check(in.Line() == kRu, "input: Russian typed byte by byte");
    in.Back();
    Check(in.Line() == kRu.substr(0, 10), "input: backspace takes a whole Cyrillic letter (2 bytes)");
    in.Clear();
    in.Type(0xe3);
    in.Type(0x81);
    Check(in.Line().empty() && in.text.size() == 2, "input: a character still being typed is not part of the line");
    in.Type(0x82);
    Check(in.Line() == "\xe3\x81\x82", "input: the character is whole");
    in.Type(0xe3);
    in.Type('a');   // the broken character goes, the 'a' stays
    Check(in.Line() == "\xe3\x81\x82" "a", "input: a broken character is dropped");
    in.Type(0x80);
    Check(in.Line() == "\xe3\x81\x82" "a", "input: a stray continuation byte not taken");
    // the line keeps to 200 characters (and 800 bytes) and never begins a character that would not fit
    in.Clear();
    for ( int i = 0; i < 199; i++ )
        in.Type('x');
    Check(in.Type('y') && in.text.size() == 200, "input: the 200th character taken");
    Check(!in.Type('z') && !in.Type(0xd0) && in.text.size() == 200, "input: no 201st character (one byte or two)");
    Check(CheckText(in.Line()) == TEXT_OK, "input: a full line is a valid line");
    in.Clear();
    for ( int i = 0; i < 100; i++ )
        for ( char c : std::string("\xe3\x81\x82") )
            in.Type((uint8_t)c);
    Check(in.Line().size() == 300 && CheckText(in.Line()) == TEXT_OK, "input: a 100-kana commit is kept whole (300 bytes)");
    // Backspace takes a character with its marks: e + combining acute, a flag, a family joined by zero-width joiners
    in.Clear();
    for ( char c : std::string("ab" "e\xcc\x81") )
        in.Type((uint8_t)c);
    in.Back();
    Check(in.Line() == "ab", "input: Backspace takes the e and its combining accent together");
    in.Clear();
    for ( char c : std::string("x" "\xf0\x9f\x87\xaf\xf0\x9f\x87\xb5") )
        in.Type((uint8_t)c);
    in.Back();
    Check(in.Line() == "x", "input: Backspace takes a whole flag (two regional indicators)");
    in.Clear();
    for ( char c : std::string("x" "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9") )
        in.Type((uint8_t)c);
    in.Back();
    Check(in.Line() == "x", "input: Backspace takes a joined sequence whole");
    in.Clear();
    for ( char c : std::string("\xe3\x81\x8b\xe3\x82\x99") )   // ka + combining voicing mark
        in.Type((uint8_t)c);
    in.Back();
    Check(in.Line().empty(), "input: Backspace takes a kana with its combining voicing mark");
    // the caret: always at the end, backspace on an empty line does nothing
    in.Clear();
    in.Back();
    Check(in.text.empty() && in.pending == 0, "input: backspace on an empty line keeps it empty");
    // a C1 control typed as two bytes is dropped when whole
    in.Type(0xc2);
    in.Type(0x85);
    Check(in.Line().empty() && in.text.empty(), "input: a typed C1 control is dropped");
}

static void Codecs()
{
    uint8_t b[kLineMax + 4];
    const size_t n = EncodeSend(7, "12 attack now", b);
    Send s;
    Check(n == 8 + 13 && DecodeSend(b, n, &s) && s.number == 7 && s.text == "12 attack now",
          "send: encoded and decoded again; a line starting with digits is text");
    Check(!DecodeSend(b, n - 1, &s) && !DecodeSend(b, n + 1, &s), "send: length must match");
    uint8_t c[kLineMax + 4];
    memcpy(c, b, n);
    c[6] = 1;
    Check(!DecodeSend(c, n, &s), "send: reserved bytes refused");
    memcpy(c, b, n);
    Put32(c, 0);
    Check(!DecodeSend(c, n, &s), "send: line number 0 refused");
    memcpy(c, b, n);
    c[8 + 2] = 0x1b;   // ESC inside the text
    TextRefuse why = TEXT_OK;
    Check(!DecodeSend(c, n, &s, &why) && why == TEXT_CONTROL, "send: a control byte refused");
    const std::string full(200, 'w');
    const size_t nf = EncodeSend(9, full, b);
    Check(nf == 208 && DecodeSend(b, nf, &s) && s.text.size() == 200, "send: 200 bytes taken");
    // 201 bytes cannot even be stated (the length is a byte, the cap 200): built by hand
    memset(c, 0, sizeof(c));
    Put32(c, 1);
    c[4] = 201;
    memset(c + 8, 'w', 201);
    Check(!DecodeSend(c, 8 + 201, &s), "send: 201 bytes refused");
    const size_t nb = EncodeSend(3, "ok\xd0", b);
    Check(!DecodeSend(b, nb, &s), "send: a cut UTF-8 character refused");

    Line l;
    l.number = 40;
    l.seat = 2;
    l.generation = 77;
    l.name = "GUESTTWO";
    l.text = kJa + " " + kRu;
    const size_t m = EncodeLine(l, b);
    Line d;
    Check(m == 12 + 8 + l.text.size() && DecodeLine(b, m, &d) && d.seat == 2 && d.generation == 77 && d.number == 40 &&
              d.text == l.text && d.name == "GUESTTWO", "line: encoded and decoded again, with the host's name for the seat");
    memcpy(c, b, m);
    c[12] = 0x07;
    Check(!DecodeLine(c, m, &d), "line: a control byte in the name refused");
    memcpy(c, b, m);
    c[6] = 21;
    Check(!DecodeLine(c, m, &d), "line: a name longer than a callsign refused");
    Line noName = l;
    noName.name.clear();
    Check(DecodeLine(b, EncodeLine(noName, b), &d) && d.name == "?", "line: no name known: '?' (never empty)");
    uint8_t rb[kResultBytes];
    uint32_t num = 0;
    uint8_t res = 0;
    Check(EncodeResult(31, RES_TOO_FAST, rb) == 8 && DecodeResult(rb, 8, &num, &res) && num == 31 && res == RES_TOO_FAST, "result: encoded and decoded again");
    rb[4] = 9;
    Check(!DecodeResult(rb, 8, &num, &res), "result: an unknown result refused");
    memcpy(c, b, m);
    c[4] = 4;
    Check(!DecodeLine(c, m, &d), "line: seat 4 refused");
    memcpy(c, b, m);
    Put32(c + 8, 0);
    Check(!DecodeLine(c, m, &d), "line: generation 0 refused");
    Check(!DecodeLine(b, m - 1, &d), "line: short refused");
}

static void Limits()
{
    SeatRule r;
    // a burst of three, then one a second
    int taken = 0;
    for ( uint32_t i = 1; i <= 6; i++ )
        taken += r.Offer(5, i, 1000) == SeatRule::V_TAKE;
    Check(taken == 3, "limit: a burst of three lines taken, the fourth to sixth refused");
    Check(r.Offer(5, 7, 1500) == SeatRule::V_TOO_FAST, "limit: half a second later still too fast");
    Check(r.Offer(5, 9, 2000) == SeatRule::V_TAKE, "limit: one more after a second");
    Check(r.Offer(5, 10, 2100) == SeatRule::V_TOO_FAST, "limit: and then one a second");
    Check(r.Offer(5, 11, 3000) == SeatRule::V_TAKE, "limit: the next second's line taken");
    uint8_t again = 0;
    Check(r.Offer(5, 7, 9000, &again) == SeatRule::V_REPEAT && again == RES_TOO_FAST,
          "limit: a number held back for speed gets the same answer when sent again (never shown later)");
    Check(r.Offer(5, 11, 9000, &again) == SeatRule::V_REPEAT && again == RES_SENT, "limit: a taken number sent again: sent, shown once");
    // a retried line (the same number) is shown once
    Check(r.Offer(5, 3, 9000) == SeatRule::V_REPEAT, "limit: an older line number that was taken is a repeat");
    Check(r.Offer(5, 6, 9000, &again) == SeatRule::V_REPEAT && again == RES_TOO_FAST, "limit: a line held back before (6) stays held back");
    // a long quiet refills the burst, not more
    taken = 0;
    for ( uint32_t i = 20; i <= 26; i++ )
        taken += r.Offer(5, i, 60000) == SeatRule::V_TAKE;
    Check(taken == 3, "limit: after a long quiet a burst of three again, not more");
    // a new binding in the seat starts afresh (its numbers start at 1 again)
    Check(r.Offer(6, 1, 60001) == SeatRule::V_TAKE, "limit: the seat's next player starts afresh");
    // a flooded sender does not hold up another seat
    SeatRule a, b;
    for ( uint32_t i = 1; i <= 50; i++ )
        a.Offer(1, i, 5000);
    Check(b.Offer(2, 1, 5000) == SeatRule::V_TAKE, "limit: another seat can still chat while one floods");
}

static void Transcripts()
{
    Transcript t;
    Check(t.AddRelayed(1, 0, "HOST", "one") && t.count == 1, "transcript: a relayed line taken");
    Check(!t.AddRelayed(1, 0, "HOST", "one"), "transcript: the same relayed line again is shown once");
    const uint32_t last = (uint32_t)kTranscript + 4;
    for ( uint32_t i = 2; i <= last; i++ )
        t.AddRelayed(i, (uint8_t)(i % 4), "P", std::to_string(i));
    Check(t.count == kTranscript && t.At(0).text == std::to_string(last - kTranscript + 1) && t.At(kTranscript - 1).text == std::to_string(last),
          "transcript: the last kTranscript lines kept, oldest first");
    Check(!t.AddRelayed(3, 0, "HOST", "late"), "transcript: an older relayed line that was shown changes nothing");
    const uint32_t ch = t.changes;
    t.Add(1, "G", "x");
    Check(t.changes != ch, "transcript: a new line asks for a new layout");
}

static void Scrollback()
{
    Check(VisibleRange(0, 3, 4).newer == 0 && VisibleRange(2, 3, 4).older == 0, "scroll: short history has no arrows");
    const ScrollRange top = VisibleRange(5, 3, 5), end = VisibleRange(5, 3, -2);
    Check(!top.older && top.newer == 2 && !end.newer && end.older == 2, "scroll: both ends clamp to full pages");
    const ScrollRange middle = VisibleRange(8, 3, 2);
    Check(middle.older == 3 && middle.newer == 2, "scroll: both arrows enabled between the ends");

    Transcript t;
    t.AddRelayed(2, 1, "A", "two", 40);
    const uint32_t anchor = t.At(0).arrival;
    t.AddRelayed(1, 1, "A", "one", 40);
    Check(t.At(1).arrival == anchor && t.At(0).arrival != anchor, "scroll: late lines and identical timestamps keep distinct identities");
    HistoryRow rows[5] = {};
    rows[0].arrival = t.At(0).arrival;
    rows[1].arrival = rows[2].arrival = anchor;
    rows[2].from = 4;
    const HistoryRow last = rows[2];
    Check(OffsetFor(rows, 4, last) == 1 && OffsetFor(rows, 5, last) == 2, "scroll: arriving lines preserve the same wrapped row");
    Check(OffsetFor(rows + 1, 4, last) == 2, "scroll: dropping the oldest line preserves the reader's place");
    Check(!VisibleRange(4, 3, OffsetFor(rows + 1, 4, rows[0])).older, "scroll: an evicted anchor shows the oldest remaining page");
    for ( int i = 0; i < kTranscript - 1; ++i )
        t.Add(2, "B", "more", 40);
    Check(t.At(0).arrival == anchor && t.At(t.count - 1).arrival != anchor, "scroll: transcript wrap retains the anchor identity");
}

static void Delivery()
{
    // two lines in reverse order: both shown, once each
    Transcript t;
    Check(t.AddRelayed(2, 1, "GUESTONE", "second"), "delivery: line 2 arrives first: shown");
    Check(t.AddRelayed(1, 1, "GUESTONE", "first"), "delivery: line 1 arrives after it: still shown");
    Check(!t.AddRelayed(1, 1, "GUESTONE", "first") && !t.AddRelayed(2, 1, "GUESTONE", "second"), "delivery: either again: once");
    // a line first delivered on the transport's 15-second resend, after many newer ones
    for ( uint32_t n = 4; n <= 40; n++ )
        t.AddRelayed(n, 2, "GUESTTWO", "x");
    Check(t.AddRelayed(3, 2, "GUESTTWO", "late"), "delivery: line 3 arriving 37 lines late, never shown: shown once");
    Check(!t.AddRelayed(3, 2, "GUESTTWO", "late"), "delivery: ... and its copy is not");
    Seen s;
    Check(s.Take(100) && !s.Take(100), "seen: a number once");
    Check(s.Take(100 - 63) && !s.Take(100 - 63), "seen: 63 behind the newest and never seen: taken, once");
    Check(s.Has(100 - 64) && !s.Take(100 - 64), "seen: 64 behind: too old to tell, counted as seen");
    Check(s.Take(170) && s.Has(100) && !s.Has(169), "seen: a jump ahead keeps what is still in the window");
    Check(!s.Take(0), "seen: number 0 never");
    // a sender's lines waiting for the host's answer
    Drafts d;
    Check(d.Add(5, "five") && d.Add(6, "six"), "drafts: two lines wait");
    std::string back;
    Check(d.Answer(5, true) && !d.Answer(5, true), "drafts: a line sent is answered once");
    Check(d.Answer(6, false) && d.Returned() == 1, "drafts: a line held back is kept");
    Check(!d.Answer(6, false) && d.Returned() == 1, "drafts: an answer again changes nothing");
    Check(d.TakeReturned(&back) && back == "six" && d.Returned() == 0 && !d.TakeReturned(&back), "drafts: the line held back comes back once");
    // two lines held back while the player types a third: both stay until the player has them, the oldest first
    Drafts e;
    e.Add(20, "twenty");
    e.Add(21, "twenty-one");
    e.Add(22, "twenty-two");
    Check(e.Answer(22, false) && e.Answer(21, false) && e.Answer(20, true), "drafts: answers in any order");
    Check(e.Returned() == 2, "drafts: a late refusal keeps the line while another is being typed");
    Check(e.TakeReturned(&back) && back == "twenty-one", "drafts: the older line held back comes first");
    Check(e.TakeReturned(&back) && back == "twenty-two" && !e.TakeReturned(&back), "drafts: then the newer one; none lost");
    // every slot taken: nothing is overwritten, the next line is not accepted (it stays in the field)
    Drafts f;
    for ( uint32_t n = 1; n <= (uint32_t)kDrafts; n++ )
        Check(f.Add(n, std::string(1, (char)('a' + n))), "drafts: a slot for each line up to the limit");
    Check(f.Full() && !f.Add(100, "x"), "drafts: full: the next line waits (no line is dropped)");
    Check(f.Answer(1, false) && f.Full() && !f.Add(100, "x"), "drafts: a line held back keeps its slot until it is taken");
    Check(f.TakeReturned(&back) && back == "b" && !f.Full() && f.Add(100, "x"), "drafts: taken back: its slot is free");
    for ( uint32_t n = 2; n <= (uint32_t)kDrafts; n++ )
        Check(f.Answer(n, false), "drafts: the rest held back");
    int got = 0;
    while ( f.TakeReturned(&back) )
        got++;
    Check(got == kDrafts - 1 && f.Answer(100, true), "drafts: every line held back is given back");
    // a line that never left this computer: its slot is free, no answer is waited for
    Drafts g;
    g.Add(7, "seven");
    g.Drop(7);
    Check(!g.Answer(7, false) && g.Returned() == 0, "drafts: a line not sent is not waited for");
    // the host's rule with a late line
    SeatRule r;
    Check(r.Offer(3, 2, 1000) == SeatRule::V_TAKE && r.Offer(3, 1, 1000) == SeatRule::V_TAKE, "rule: a line delayed behind the next is still relayed");
    Check(r.Offer(3, 1, 1000) == SeatRule::V_REPEAT, "rule: and its resend is a repeat");
}

static void Wrapping()
{
    // one unit per byte as the width
    auto w = [](const std::string &s) { return (int)s.size(); };
    size_t cuts[64];
    int n = WrapRows("aaa bbb ccc ddd", 8, w, cuts, 64);
    Check(n == 1 && cuts[0] == 8, "wrap: cut after the last space that fits");
    n = WrapRows("abcdefghijklmnop", 5, w, cuts, 64);
    Check(n == 3 && cuts[0] == 5 && cuts[1] == 10 && cuts[2] == 15, "wrap: a word longer than a row is cut");
    // never inside a character: two-byte letters, rows of 5 bytes take two letters (4 bytes)
    std::string ru;
    for ( int i = 0; i < 6; i++ )
        ru += "\xd0\xb4";
    n = WrapRows(ru, 5, w, cuts, 64);
    bool whole = true;
    for ( int i = 0; i < n; i++ )
        whole = whole && cuts[i] % 2 == 0;
    Check(n == 2 && whole, "wrap: cuts fall between whole characters");
    n = WrapRows("short", 40, w, cuts, 64);
    Check(n == 0, "wrap: a line that fits is not cut");
    n = WrapRows(std::string(200, 'x'), 10, w, cuts, 4);
    Check(n == 4, "wrap: the number of rows is capped");
    // a narrower first row (the author's name before it)
    n = WrapRows("aaaa bbbb", 9, w, cuts, 64, 4);
    Check(n == 1 && cuts[0] == 4, "wrap: the first row leaves room for the name");
}

// the lines over the game in a mission: which ones show, and where the box goes at 4:3 and wide
static void Overlay()
{
    Transcript t;
    Check(FirstRecent(t, 1000) == 0, "overlay: nothing to show");
    t.Add(0, "HOST", "one", 1000);
    t.Add(1, "G1", "two", 4000);
    Check(FirstRecent(t, 5000) == 0, "overlay: both recent lines show");
    Check(FirstRecent(t, 1000 + kShowMs) == 1, "overlay: a line shows kShowMs, then only the scrollback has it");
    Check(FirstRecent(t, 4000 + kShowMs + 1) == 2, "overlay: all gone after their time");
    for ( int i = 0; i < 6; i++ )
        t.Add((uint8_t)(i % 4), "P", "x", 9000 + i);
    Check(FirstRecent(t, 9100) == t.count - kOverlayLines, "overlay: at most kOverlayLines at once, the newest");
    // a line that arrived "before" the clock wrapped still counts its age right
    Transcript w;
    w.Add(0, "HOST", "wrap", 0xFFFFFF00u);
    Check(FirstRecent(w, 0x100u) == 0 && FirstRecent(w, 0xFFFFFF00u + kShowMs) == 1, "overlay: the clock's wrap");
    // the relayed path keeps the arrival time; a repeat changes nothing
    Transcript r;
    Check(r.AddRelayed(5, 2, "G2", "hi", 777) && r.At(0).at == 777 && !r.AddRelayed(5, 2, "G2", "hi", 999) && r.At(0).at == 777,
          "overlay: the arrival time of a relayed line, once");
    // the box: right, above the bottom bar, never off the screen
    const OverlayBox a = OverlayPlace(1024, 768, 16, 6);
    Check(a.w == 409 && a.x == 1024 - 409 - 16 && a.y + a.h == 768 - 768 * 8 / 100 - 16 && a.h == 96, "overlay: 4:3 1024x768");
    const OverlayBox b = OverlayPlace(1920, 1080, 16, 6);
    Check(b.w == 560 && b.x == 1920 - 560 - 16 && b.y + b.h <= 1080 - 1080 * 8 / 100, "overlay: wide 1920x1080, at most 560 wide");
    const OverlayBox c = OverlayPlace(200, 100, 16, 9);
    Check(c.w >= 1 && c.x >= 0 && c.y >= 0, "overlay: a tiny screen stays on it");
    // every line that reaches the overlay was checked as a received line is (length and encoding)
    Line l;
    uint8_t buf[kLineMax + 8];
    l.number = 9;
    l.seat = 3;
    l.generation = 1;
    l.name = "G3";
    l.text.clear();
    for ( int i = 0; i < 200; i++ )
        l.text += "\xf0\x9f\x98\x80";
    size_t n = EncodeLine(l, buf);
    Line d;
    Check(DecodeLine(buf, n, &d) && d.text.size() == kMaxBytes, "overlay: a full 800-byte line is taken");
    buf[n - 1] = 0xC3;   // the last byte starts a character that is cut short
    Check(!DecodeLine(buf, n, &d), "overlay: a line ending inside a character is dropped");
    l.text = "bidi \xe2\x80\xae override";
    n = EncodeLine(l, buf);
    Check(!DecodeLine(buf, n, &d), "overlay: a direction override is dropped");
}

// the host's answers that never come, a mission that ends, numbered lines out of order, wrapping by character
static void Recovery()
{
    Drafts d;
    Check(d.Add(1, "one", 1000, 0) && d.Add(2, "two", 1000, 0), "drafts: two lines wait");
    uint32_t again[8];
    int back = 0;
    Check(d.Tick(1500, 0, again, 8, &back) == 0 && back == 0, "drafts: nothing again before kRetryMs");
    Check(d.Tick(1000 + kRetryMs, 0, again, 8, &back) == 2 && again[0] == 1 && again[1] == 2, "drafts: both sent again (same numbers)");
    Check(d.Answer(1, true), "drafts: the host answers one");
    Check(d.Tick(1000 + 2 * kRetryMs, 0, again, 8, &back) == 1 && again[0] == 2, "drafts: the other sent a third time");
    Check(d.Tick(1000 + 3 * kRetryMs, 0, again, 8, &back) == 0, "drafts: no more than kTries sends");
    Check(d.Tick(1000 + kExpireMs, 0, again, 8, &back) == 0 && back == 1 && d.Returned() == 1, "drafts: unanswered after kExpireMs: back");
    std::string t;
    uint8_t why = 0;
    Check(d.TakeReturned(&t, &why) && t == "two" && why == Drafts::WHY_UNCONFIRMED && !d.Full(), "drafts: back as not confirmed, slot free");
    // eight unanswered lines never block the chat for good
    Drafts f;
    for ( uint32_t n = 1; n <= (uint32_t)kDrafts; n++ )
        f.Add(n, "x", 0, 0);
    Check(f.Full(), "drafts: eight unanswered lines fill the slots");
    f.Tick(kExpireMs, 0, again, 8, &back);
    int got = 0;
    while ( f.TakeReturned(&t, &why) )
        got++;
    Check(back == kDrafts && got == kDrafts && !f.Full(), "drafts: all come back, the chat can send again");
    // a mission change: lines of the old one come back at once, never sent into the next
    Drafts m;
    m.Add(5, "before", 100, 0x11);
    Check(m.Tick(150, 0x22, again, 8, &back) == 0 && back == 1, "drafts: a line of a mission that is over comes back, not sent again");
    Check(m.Answer(5, true) == false, "drafts: a late answer for it changes nothing");
    // answers of the new kind
    uint8_t b[kResultBytes];
    uint32_t num = 0;
    uint8_t res = 0;
    EncodeResult(9, RES_STALE, b);
    Check(DecodeResult(b, kResultBytes, &num, &res) && res == RES_STALE, "result: the stale answer decodes");
    b[4] = 5;
    Check(!DecodeResult(b, kResultBytes, &num, &res), "result: an unknown answer refused");
    // numbered lines take their place: a late reply never shows before its prompt
    Transcript tr;
    tr.AddRelayed(1, 0, "H", "prompt", 10);
    tr.AddRelayed(3, 1, "G", "third", 20);
    tr.AddRelayed(2, 2, "G2", "reply", 30);
    Check(tr.count == 3 && tr.At(0).text == "prompt" && tr.At(1).text == "reply" && tr.At(2).text == "third" && tr.At(1).at == 30,
          "transcript: a late line goes in by number, its own arrival time kept");
    // wrapping never cuts a character from its marks
    auto w1 = [](const std::string &x) { return (int)Scalars((const uint8_t *)x.data(), x.size()); };
    size_t cuts[8];
    const std::string acc = "aaae\xcc\x81" "bbb";   // the 4th character is e + combining acute (2 scalars)
    const int n = WrapRows(acc, 4, w1, cuts, 8);
    Check(n >= 1 && cuts[0] == 3, "wrap: e and its accent go to the next row together");
}

// the shared map's notes (src/coop_map.cpp): two rows under the map, then the button row left of BACK TO LOBBY; the
// long German and French hints of a 4:3 screen keep their last words ("Esc: Lobby.", "Échap : salon.")
static void Notes()
{
    auto w = [](const std::string &t) {   // 7 px a character (UTF-8 code points), as the menu font's average
        int n = 0;
        for ( unsigned char c : t )
            n += (c & 0xC0) != 0x80;
        return n * 7;
    };
    const std::string de = "Klicke eine Mission an, um sie zu w\xC3\xA4hlen, und noch einmal f\xC3\xBCr die "
                           "Einsatzbesprechung. Esc: Lobby.";
    const std::string fr = "L'h\xC3\xB4te choisit la mission. Entr\xC3\xA9" "e sur une ligne de discussion vide : "
                           "pr\xC3\xAAt. \xC3\x89" "chap : salon.";
    for ( const std::string &t : {de, fr} )
    {
        const std::vector<std::string> r = WrapNotes(t, 300, 2, 240, w);
        std::string all;
        for ( const std::string &x : r )
            all += x;
        Check(r.size() == 3, "a long hint takes the button row");
        Check(all == t, "every word of the hint is shown");
        Check(r.size() == 3 && w(r[2]) <= 240, "the button row's part fits left of the button");
        Check(r.size() >= 2 && w(r[0]) <= 300 && w(r[1]) <= 300, "the full rows fit");
        // the rule before: two rows only, the end cut off
        size_t cuts[2];
        Check(WrapRows(t, 300, w, cuts, 2) == 2 && cuts[1] < t.size(), "two rows alone would lose the end");
    }
    // short: as before, one row; the button row only when needed
    std::vector<std::string> r = WrapNotes("Esc: lobby.", 300, 2, 200, w);
    Check(r.size() == 1 && r[0] == "Esc: lobby.", "a short hint stays one row");
    r = WrapNotes(std::string(40, 'a') + " " + std::string(40, 'b'), 300, 2, 200, w);
    Check(r.size() == 2, "a two-row hint stays in the full rows");
    // longer than all three rows: the button row takes what fits, the rest is cut off at the end (not drawn over BACK)
    r = WrapNotes(de + " " + de + " " + de, 300, 2, 200, w);
    Check(r.size() == 3 && w(r[2]) <= 200, "a very long message: three rows, the last one fits");
    // no button room (a very narrow screen): the full rows only
    r = WrapNotes(de, 300, 2, 0, w);
    Check(r.size() == 2, "no room beside the button: two rows");
    Check(WrapNotes("", 300, 2, 200, w).empty() && WrapNotes(de, 300, 0, 200, w).empty(), "nothing to show");
}

// the fixed phrases are known in any language (the away notice that explains a guest's pause; quick phrases)
static void Phrases()
{
    PhraseBook b;
    b.Add(PH_AWAY, "Away from headset");
    b.Add(PH_AWAY, "Headset abgesetzt");
    b.Add(PH_AWAY, "\xD0\xA8\xD0\xBB\xD0\xB5\xD0\xBC \xD1\x81\xD0\xBD\xD1\x8F\xD1\x82");   // Russian
    b.Add(PH_BACK, "Back in headset");
    b.Add(PH_READY, "Ready");
    b.Add(PH_READY, "Bereit");
    b.Add(PH_THANKS, "");   // an empty text is never a phrase
    Check(b.Find("Away from headset") == PH_AWAY, "the English away notice");
    Check(b.Find("Headset abgesetzt") == PH_AWAY, "the German one");
    Check(b.Find("\xD0\xA8\xD0\xBB\xD0\xB5\xD0\xBC \xD1\x81\xD0\xBD\xD1\x8F\xD1\x82") == PH_AWAY, "the Russian one");
    Check(b.Find("  Back in headset ") == PH_BACK, "spaces around it");
    Check(b.Find("Bereit") == PH_READY, "a quick phrase");
    Check(b.Find("away from headset") == PH_NONE, "typed text in other letters is typed text");
    Check(b.Find("Away from headset, brb") == PH_NONE, "a longer line is typed text");
    Check(b.Find("") == PH_NONE && b.Find("   ") == PH_NONE, "nothing");
    Check(b.texts[PH_THANKS].empty(), "empty texts are not kept");
}

// a guest's headset notice reaches the host even when the chat limit holds it back: sent again with a new number
static void HeadsetNotice()
{
    // the host's limit with a guest that just sent three lines: the notice is held back as too soon ...
    SeatRule host;
    uint32_t t = 1000;
    for ( uint32_t n = 1; n <= 3; n++ )
        Check(host.Offer(7, n, t) == SeatRule::V_TAKE, "three chat lines at once");
    NoticeSender ns;
    ns.Set("Away from headset", t);
    Check(ns.Due(t), "a new notice goes out at once");
    ns.Sent(4, t);
    uint8_t again = 0;
    const SeatRule::Verdict v = host.Offer(7, 4, t, &again);
    Check(v == SeatRule::V_TOO_FAST, "the host holds the notice back (its limit)");
    Check(ns.Answer(4, RES_TOO_FAST, t) && ns.waiting, "... the guest keeps it");
    Check(!ns.Due(t + 500), "not again before the host's limit has a token");
    Check(ns.Due(t + kRefillMs), "again once a token is back");
    ns.Sent(5, t + kRefillMs);
    Check(host.Offer(7, 5, t + kRefillMs) == SeatRule::V_TAKE, "the new number is taken");
    Check(ns.Answer(5, RES_SENT, t + kRefillMs) && !ns.waiting, "shown: settled");
    Check(!ns.Due(t + 10000), "nothing more to send");
    Check(ns.Answer(5, RES_SENT, t + 10001), "an answer again is still this notice's (not a draft's)");
    Check(!ns.Answer(6, RES_SENT, t), "another line's answer is not the notice's");
    // no answer at all: again after kNoticeRetryMs, given up after kNoticeGiveUpMs
    NoticeSender q;
    q.Set("Back in headset", 0);
    q.Sent(9, 1);
    Check(!q.Due(kNoticeRetryMs - 1) && q.Due(kNoticeRetryMs + 1), "unanswered: again after the retry time");
    Check(!q.Due(kNoticeGiveUpMs + 5) && !q.waiting, "given up after the give-up time (the host is gone)");
    // a newer notice replaces one still waiting
    NoticeSender r;
    r.Set("Away from headset", 0);
    r.Sent(11, 0);
    r.Set("Back in headset", 100);
    Check(r.text == "Back in headset" && r.Due(100), "the newer notice goes out at once");
    Check(!r.Answer(11, RES_SENT, 120), "the older notice's answer settles nothing");
    // a mission that is over at the host: not shown, not sent again
    NoticeSender z;
    z.Set("Away from headset", 0);
    z.Sent(20, 0);
    Check(z.Answer(20, RES_STALE, 10) && !z.waiting, "stale: given up");
}

int main()
{
    Text();
    Typing();
    Codecs();
    Limits();
    Transcripts();
    Scrollback();
    Delivery();
    Wrapping();
    Overlay();
    Recovery();
    Notes();
    Phrases();
    HeadsetNotice();
    printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
