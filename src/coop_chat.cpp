// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the lobby's
// text line (spaces kept, the caret inside the line, long lines wrapped). See src/coop_chat.h for what is done
// differently and why.
#include "locale/builtin.h"   // (first: the Windows headers below define its language names as macros)
#include "coop_chat.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "includes.h"
#include "coop_control.h"
#include "coop_diag.h"
#include "coop_page.h"
#include "coop_tactical.h"
#include "display_fit.h"
#include "display_layout.h"
#include "font.h"
#include "join_run_net.h"
#include "shared_play.h"
#include "teammate_link.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "locale/default.h"
#include "coop_flow_net.h"
#include "net_shared.h"
#include "windp.h"
#include "winp.h"
#include "pad_remap.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "button.h"

int yw_CardAvoidBoxes(NC_STACK_ypaworld *yw, DisplayLayout::Box *out, int max, int *nWin);   // yw_game_ui.cpp
bool yw_MissionMenuOpen();                                                                     // yw_game_ui.cpp

namespace CoopChat
{
namespace
{

void Log(const std::string &s)
{
    printf("[CHAT] %s\n", s.c_str());
    fflush(stdout);
}

uint32_t Now() { return SDL_GetTicks(); }

Counters s_counts;
// inside a mission (MissionInput / DrawInMission)
uint32_t s_missionAt = 0;         // wall ms of the last mission frame (a notice goes over the game while it is recent)
bool s_open = false;              // the chat line is open over the game
bool s_openFrame = false;         // ... since this frame (the chat key's own text is not typed)
bool s_textWasOn = true;          // the system's text input was on before the line opened (put back on close)
uint32_t s_keptInput = 0;         // frames the open line kept game input (keys, buttons, axes, clicks) from the game (log)
std::string s_notice;             // a short line over the game (kept: no allocation per frame)
uint32_t s_noticeAt = 0;
uint32_t s_hiddenFrames = 0;      // frames the recent lines found no clear place (they stay in the scrollback)
uint32_t s_padScrollHeld = 0;     // the pad's shoulder buttons held last frame (the scrollback in the menu: edges)
bool InMission() { return s_missionAt && (uint32_t)(Now() - s_missionAt) < 500; }

bool s_registered = false;
Input s_input;
uint32_t s_inputGen = 1;          // rises with every change of the input line (the shown tail is made again then)
Transcript s_tr;
uint32_t s_myNumber = 0;          // this computer's last line number (a guest's CHAT_SEND)
SeatRule s_rule[kSeats];          // the host: each seat's burst limit and line numbers taken
SeatRule s_self;                  // this computer's own limit (the line stays in the field when it is too soon)
Drafts s_drafts;                  // a guest: its lines the host has not answered yet
NoticeSender s_headsetNotice;     // a guest: its latest headset notice until the host has shown it
std::string s_send;               // the line being sent (kept: no allocation per frame)
int s_scroll = 0;                 // rows the transcript is scrolled back (0: the newest at the bottom)
// the host: refusals counted and logged at most once a second per seat (refused traffic still costs a log line)
uint32_t s_refusedCount[kSeats] = {0, 0, 0, 0};
uint32_t s_refusedLogAt[kSeats] = {0, 0, 0, 0};
// the system's text input while the chat field has the focus (src/winp.h SetTextSink)
uint32_t s_focusAt = 0;           // wall ms the field last had the focus (a field not drawn for a moment has lost it)
bool s_composing = false;         // an input method is composing a text (its Enter ends the composition, not the line)
bool s_hadComposition = false;    // a composition was shown since the last commit
uint32_t s_commitAt = 0;          // wall ms a composed text was committed (its own Enter, coming right after, is not a send)
bool s_enterSeen = false;         // Enter presses came through the key sink (in event order) since the frame took them
int s_enterSends = 0;             // ... of them, the ones that send (not a repeat, not ending a composition)
bool s_backSeen = false;          // Backspace presses were applied in event order since the frame looked
std::string s_preedit;            // the input method's text being composed (shown after the field's text)
uint32_t s_preeditGen = 0;
bool s_sinkSet = false;

// the wrapped transcript, made again only when it, the width or the font changes
using Row = HistoryRow;
const int kRowsMax = kTranscript * 12;
Row s_rows[kRowsMax];
int s_rowCount = 0;
uint32_t s_rowsFor = 0xffffffffu;
int s_rowsWidth = -1;
uint64_t s_rowsFont = 0;
int s_nameW[kTranscript];         // each entry's "name: " width
CmdStream s_cmd;
std::string s_piece;

int TextW(NC_STACK_ypaworld *yw, const std::string &s)
{
    const int w = GFX::Engine.TextWidth(s);
    return w >= 0 ? w : yw->_guiTiles[15]->GetWidth(s);
}

std::string RosterName(int seat)
{
    if ( seat < 0 || seat >= kSeats )
        return "?";
    const NetSeats::Slot &s = g_netShared.table.slots[seat];
    return s.name.empty() ? std::string("?") : s.name;
}

// the fixed phrases in English, the four built-in tables and this player's own language (built again when the player's
// language changes)
const PhraseBook &Book()
{
    static PhraseBook book;
    static std::string builtFor;
    static const int ids[PH_COUNT] = {0, Locale::ADV_VR_AWAY, Locale::ADV_VR_BACK, Locale::ADV_COOP_READY, Locale::ADV_VR_HELP,
                                      Locale::ADV_VR_COMING, Locale::ADV_VR_THANKS};
    std::string mine;
    for ( int p = PH_NONE + 1; p < PH_COUNT; p++ )
        mine += Locale::Text::Advanced(ids[p]) + "\n";
    if ( builtFor == mine )
        return book;
    book = PhraseBook();
    builtFor = mine;
    for ( int p = PH_NONE + 1; p < PH_COUNT; p++ )
    {
        book.Add(p, Locale::DefaultStrings::Advanced[ids[p]]);
        book.Add(p, Locale::Text::Advanced(ids[p]));
    }
    for ( int lang = 1; lang < Locale::Builtin::kLangCount; lang++ )   // (0: English)
    {
        size_t n = 0;
        const Locale::Builtin::Entry *t = Locale::Builtin::Table((Locale::Builtin::Lang)lang, &n);
        for ( size_t i = 0; t && i < n; i++ )
            for ( int p = PH_NONE + 1; p < PH_COUNT; p++ )
                if ( t[i].id == (int32_t)(Locale::LBL_ADVANCED + ids[p]) && t[i].text )
                    book.Add(p, t[i].text);
    }
    return book;
}

// what a reader sees of a line: a fixed phrase in the reader's own language, typed text as it is
std::string Shown(const std::string &text)
{
    static const int ids[PH_COUNT] = {0, Locale::ADV_VR_AWAY, Locale::ADV_VR_BACK, Locale::ADV_COOP_READY, Locale::ADV_VR_HELP,
                                      Locale::ADV_VR_COMING, Locale::ADV_VR_THANKS};
    const int p = Book().Find(text);
    return p == PH_NONE ? text : Locale::Text::Advanced(ids[p]);
}

// a seat's away / back notice: the session flow keeps it (a guest's pause line, the drop message)
void NotePresence(int seat, const std::string &text)
{
    const int p = Book().Find(text);
    if ( p == PH_AWAY || p == PH_BACK )
        CoopFlowNet::NotePresence(seat, p == PH_AWAY);
}

void Relay(NC_STACK_ypaworld *yw, uint8_t seat, uint32_t generation, const std::string &text)
{
    NotePresence(seat, text);
    Line l;
    s_tr.lastNumber = Next(s_tr.lastNumber);
    l.number = s_tr.lastNumber;
    l.seat = seat;
    l.generation = generation ? generation : 1;
    l.name = RosterName(seat);   // the host's name for the seat travels with the line
    l.text = text;   // (the line goes on as it was written; each reader shows a fixed phrase in its own language)
    s_tr.Add(seat, l.name, Shown(text), Now());
    s_counts.lines++;
    CoopDiag::Event(CoopDiag::EV_CHAT_LINE, seat, (int32_t)text.size());
    uint8_t b[kLineMax];
    const size_t n = EncodeLine(l, b);
    // to every admitted guest, never to a friend still joining a running mission (its seat is provisional)
    const int to = CoopControl::SendToActive(yw, CK_CHAT_LINE, b, (uint16_t)n, true);
    yw->_netDriver->FlushBroadcastBuffer();
    Log(fmt::sprintf("host: line %u from seat %d (%d bytes) to %d guest(s)", l.number, (int)seat, (int)text.size(), to));
}

void Answer(const CoopControl::Inbound &in, uint32_t number, uint8_t result)
{
    uint8_t b[kResultBytes];
    EncodeResult(number, result, b);
    CoopControl::SendToSeat(in.yw, in.seat, CK_CHAT_RESULT, b, (uint16_t)kResultBytes, true);
}

// the host's refusals: counted, a log line at most once a second per seat
void NoteRefusal(int seat, const char *what, uint32_t number)
{
    const uint32_t now = Now();
    s_refusedCount[seat]++;
    if ( (uint32_t)(now - s_refusedLogAt[seat]) < 1000 )
        return;
    Log(fmt::sprintf("host: chat from seat %d %s: %u line(s) held back, line %u the last", seat, what, s_refusedCount[seat], number));
    s_refusedCount[seat] = 0;
    s_refusedLogAt[seat] = now ? now : 1;
}

bool OnSend(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    if ( g_netShared.table.slots[in.seat].provisional )
    {
        NoteRefusal(in.seat, "is still joining the running mission", 0);
        return false;   // no chat before it is in (its line is not answered: it has no chat to answer)
    }
    Send s;
    TextRefuse why = TEXT_OK;
    if ( !DecodeSend(in.msg.payload, in.msg.payloadBytes, &s, &why) )
    {
        const uint32_t n = in.msg.payloadBytes >= 4 ? NetSeats::GetU32LE(in.msg.payload) : 0;
        NoteRefusal(in.seat, "does not fit (text check)", n);
        if ( n )
            Answer(in, n, RES_REFUSED);
        return false;
    }
    // the author is the seat of the connection it came on; each binding has its own limit, numbers and answers
    SeatRule &rule = s_rule[in.seat];
    rule.Bind(in.binding.generation, Now());
    // a line sent in a mission (or lobby) that is over here is not shown in this one (the sender gets it back)
    if ( in.msg.mission != SharedPlay::MissionNumber() && rule.Remembered(s.number) == RES_NONE )
    {
        rule.Remember(s.number, RES_STALE);
        Log(fmt::sprintf("host: chat line %u from seat %d was sent in mission %08x, this is %08x: not shown, given back", s.number,
                         in.seat, in.msg.mission, SharedPlay::MissionNumber()));
        Answer(in, s.number, RES_STALE);
        return true;
    }
    uint8_t again = RES_NONE;
    switch ( rule.Offer(in.binding.generation, s.number, Now(), &again) )
    {
    case SeatRule::V_REPEAT:
        Log(fmt::sprintf("host: chat line %u from seat %d again: the same answer (%d)", s.number, in.seat, (int)again));
        Answer(in, s.number, again);
        return true;
    case SeatRule::V_TOO_FAST:
        NoteRefusal(in.seat, "too soon (3 at once, then 1 a second)", s.number);
        Answer(in, s.number, RES_TOO_FAST);
        return true;
    default:
        break;
    }
    Relay(in.yw, (uint8_t)in.seat, in.binding.generation, s.text);
    Answer(in, s.number, RES_SENT);
    return true;
}

bool OnLine(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.seat != NetSeats::kHostSeat )
        return false;
    if ( JoinRunNet::GuestFenced() )
    {
        Log("guest: a chat line before this computer is in the running mission was dropped");
        return false;
    }
    Line l;
    if ( !DecodeLine(in.msg.payload, in.msg.payloadBytes, &l) )
    {
        Log("guest: a chat line that does not fit was dropped");
        return false;
    }
    if ( !s_tr.AddRelayed(l.number, l.seat, l.name, Shown(l.text), Now()) )
    {
        s_counts.repeats++;
        CoopDiag::Event(CoopDiag::EV_CHAT_REPEAT, l.seat, 0);
        Log(fmt::sprintf("guest: chat line %u again: shown once", l.number));
    }
    else
    {
        s_counts.lines++;
        CoopDiag::Event(CoopDiag::EV_CHAT_LINE, l.seat, (int32_t)l.text.size());
        Log(fmt::sprintf("guest: line %u from seat %d, %s (%d bytes)", l.number, (int)l.seat, l.name.c_str(), (int)l.text.size()));
        NotePresence(l.seat, l.text);
    }
    return true;
}

// a line the host held back, into the field when the field is empty (the oldest first)
void GiveBack()
{
    if ( !s_input.text.empty() || !s_drafts.Returned() )
        return;
    std::string text;
    uint8_t why = Drafts::WHY_NONE;
    if ( !s_drafts.TakeReturned(&text, &why) )
        return;
    for ( char c : text )
        s_input.Type((uint8_t)c);
    s_inputGen++;
    Log(fmt::sprintf("guest: a line %s is in the field again (%d bytes, %d more kept)",
                     why == Drafts::WHY_UNCONFIRMED ? "the host did not confirm" : "the host held back", (int)text.size(), s_drafts.Returned()));
    Notice(Locale::Text::Advanced(why == Drafts::WHY_UNCONFIRMED ? Locale::ADV_CHAT_UNCONFIRMED
                                  : why == Drafts::WHY_REFUSED ? Locale::ADV_CHAT_NOT_SENT : Locale::ADV_CHAT_RESTORED));
}

bool OnResult(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.seat != NetSeats::kHostSeat )
        return false;
    uint32_t number = 0;
    uint8_t result = 0;
    if ( !DecodeResult(in.msg.payload, in.msg.payloadBytes, &number, &result) )
        return false;
    if ( s_headsetNotice.Answer(number, result, Now()) )
    {
        Log(fmt::sprintf("guest: headset notice line %u: %s", number, result == RES_SENT ? "shown by the host"
                         : result == RES_TOO_FAST ? "held back as too soon, sent again shortly" : "not shown (the mission is over)"));
        return true;
    }
    if ( !s_drafts.Answer(number, result == RES_SENT, result == RES_TOO_FAST ? Drafts::WHY_TOO_FAST : Drafts::WHY_REFUSED) )
        return true;   // answered before (a repeat), or a line already back in the field
    if ( result == RES_SENT )
    {
        s_counts.sent++;
        return true;
    }
    s_counts.held++;
    CoopDiag::Event(CoopDiag::EV_CHAT_HELD, result == RES_TOO_FAST ? 1 : result == RES_STALE ? 3 : 2, 0);
    // held back by the host: the line is kept and comes back into the field once it is empty (a line being typed is
    // never replaced)
    Log(fmt::sprintf("guest: line %u was not sent by the host (%s): %s", number, result == RES_TOO_FAST ? "too soon" : "refused",
                     s_input.text.empty() ? "back in the field" : "kept until the field is empty (a newer line is in it)"));
    GiveBack();
    return true;
}

// the system's text input while the chat field has the focus: a whole committed text goes into the field at once
// (before the frame's keys are read, so an Enter right after it sends all of it); an input method's composition is
// noted (its Enter does not send the line)
bool TextSink(int kind, const char *text)
{
    if ( !s_focusAt || (uint32_t)(Now() - s_focusAt) > 250 || !g_netShared.Active() )
        return false;
    if ( kind == 2 )
    {
        // the composition shown as it is (whole characters, at most 120 bytes of it)
        s_composing = text && text[0];
        if ( s_composing )
            s_hadComposition = true;
        s_preedit.assign(text ? text : "");
        if ( s_preedit.size() > 120 )
            s_preedit.resize(ClusterBefore(s_preedit, 120));
        s_preeditGen++;
        return true;
    }
    for ( const char *c = text; c && *c; c++ )
        s_input.Type((uint8_t)*c);
    s_inputGen++;
    if ( s_hadComposition )
        s_commitAt = Now() ? Now() : 1;   // a composed text: the Enter that confirms it, right behind it, is not a send
    s_hadComposition = false;
    s_composing = false;
    s_preedit.clear();
    s_preeditGen++;
    return true;
}

// the field's key presses in the system's event order (with the text that comes between them): Backspace edits at
// once; Enter is counted as a send only when it is not a held key's repeat, not pressed while an input method composes
// and not the press that confirms a composed text (it comes right behind the commit); a later press sends
void KeySink(int scancode, bool repeat)
{
    if ( !s_focusAt || (uint32_t)(Now() - s_focusAt) > 250 || !g_netShared.Active() )
        return;
    if ( scancode == SDL_SCANCODE_BACKSPACE )
    {
        s_input.Back();
        s_inputGen++;
        s_backSeen = true;
        return;
    }
    if ( scancode != SDL_SCANCODE_RETURN && scancode != SDL_SCANCODE_KP_ENTER )
        return;
    s_enterSeen = true;
    if ( repeat )
        return;
    if ( s_composing || (s_commitAt && (uint32_t)(Now() - s_commitAt) < 150) )
    {
        s_commitAt = 0;
        Log("Enter ended an input method's composition: the line is not sent");
        return;
    }
    s_enterSends++;
}

void Layout(NC_STACK_ypaworld *yw, int width)
{
    const uint64_t font = GFX::Engine.UiArtGen();
    if ( s_rowsFor == s_tr.changes && s_rowsWidth == width && s_rowsFont == font )
        return;
    // a reader scrolled back keeps the lines in view when new lines arrive below (same width and font)
    const bool keepPlace = s_scroll > 0 && s_rowsWidth == width && s_rowsFont == font;
    // Anchor the last visible row by message and byte position. Counting extra rows alone
    // loses the reader's place as soon as a full transcript drops its oldest message.
    const int anchor = s_rowCount - s_scroll - 1;
    const bool anchored = keepPlace && anchor >= 0 && anchor < s_rowCount;
    const Row previous = anchored ? s_rows[anchor] : Row();
    s_rowsFor = s_tr.changes;
    s_rowsWidth = width;
    s_rowsFont = font;
    s_rowCount = 0;
    auto measure = [yw](const std::string &t) { return TextW(yw, t); };
    for ( int i = 0; i < s_tr.count && s_rowCount < kRowsMax; i++ )
    {
        const Entry &e = s_tr.At(i);
        s_nameW[i] = TextW(yw, e.name + ": ");
        size_t cuts[12];
        const int n = WrapRows(e.text, std::max(8, width), measure, cuts, 11, std::max(8, width - s_nameW[i]));
        size_t from = 0;
        for ( int k = 0; k <= n && s_rowCount < kRowsMax; k++ )
        {
            Row &r = s_rows[s_rowCount++];
            r.entry = i;
            r.arrival = e.arrival;
            r.from = from;
            r.to = k < n ? cuts[k] : e.text.size();
            r.first = k == 0;
            from = r.to;
            // a wrapped row starts after the space it was cut at
            while ( from < e.text.size() && e.text[from] == ' ' && k < n )
                from++;
        }
    }
    if ( anchored )
        s_scroll = OffsetFor(s_rows, s_rowCount, previous);
}

void Put(NC_STACK_ypaworld *yw, CmdStream *c, int x, int y, int w, const CoopTactical::Rgb &k, const std::string &s, bool shadow)
{
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    for ( int pass = shadow ? 0 : 1; pass < 2; pass++ )
    {
        FontUA::select_tileset(c, 15);
        FontUA::set_center_xpos(c, (int16_t)(x + (pass ? 0 : 1) - W / 2));
        FontUA::set_center_ypos(c, (int16_t)(y + (pass ? 0 : 1) - H / 2));
        if ( pass )
            FontUA::set_txtColor(c, k.r, k.g, k.b);
        else
            FontUA::set_txtColor(c, 0, 0, 0);
        FontUA::FormateClippedText(yw->_guiTiles[15], c, s, std::max(1, w), ' ');
    }
}

// Scrollback counts wrapped lines. Only the transient in-mission overlay (minEntry >= 0)
// snaps to a sender's first row and always follows new arrivals.
void DrawRows(NC_STACK_ypaworld *yw, CmdStream *c, int x, int top, int w, int rows, bool shadow, int minEntry = -1, bool panel = false)
{
    Layout(yw, w);
    if ( rows <= 0 || s_rowCount == 0 )
        return;
    const int fh = yw->_fontH;
    int lowest = 0;
    if ( minEntry >= 0 )
    {
        while ( lowest < s_rowCount && s_rows[lowest].entry < minEntry )
            lowest++;
        if ( lowest >= s_rowCount )
            return;
    }
    else
        s_scroll = VisibleRange(s_rowCount, rows, s_scroll).newer;
    const int end = s_rowCount - (minEntry >= 0 ? 0 : s_scroll);
    int start = std::max(lowest, end - rows);
    // Scrollback moves by wrapped row, including the end of a message taller than the box.
    if ( minEntry >= 0 && start > 0 && !s_rows[start].first )
    {
        int next = start;
        while ( next < end && !s_rows[next].first )
            next++;
        if ( next < end )
            start = next;
        else
        {
            // one entry fills the area: its first rows
            while ( start > 0 && !s_rows[start].first )
                start--;
        }
    }
    const int last = std::min(end, start + rows);
    CoopTactical::Rgb white;
    white.r = white.g = white.b = 235;
    int y = top + (rows - (last - start)) * fh;
    for ( int i = start; i < last; i++, y += fh )
    {
        const Row &r = s_rows[i];
        const Entry &e = s_tr.At(r.entry);
        int tx = x;
        if ( r.first )
        {
            s_piece = e.name;
            s_piece += ": ";
            Put(yw, c, x, y, w, CoopTactical::SeatColour(e.seat), s_piece, shadow);
            tx += s_nameW[r.entry];
        }
        s_piece.assign(e.text, r.from, r.to - r.from);
        Put(yw, c, tx, y, std::max(1, w - (tx - x)), white, s_piece, shadow);
    }
    if ( s_scroll > 0 && minEntry < 0 && !panel )
    {
        // scrolled back: a mark at the bottom right that newer lines are below
        CoopTactical::Rgb grey;
        grey.r = grey.g = grey.b = 200;
        static const std::string more("v");
        static int moreW = -1;
        if ( moreW < 0 )
            moreW = TextW(yw, more);
        Put(yw, c, x + w - moreW, top + (rows - 1) * fh, moreW + 1, grey, more, shadow);
    }
}

// the end of the input line that fits `w` (the caret is at the end: the text scrolls with it); made again only when
// the line, the width or the font changed
const std::string &Tail(NC_STACK_ypaworld *yw, int w, int *tailW)
{
    static std::string out;
    static uint32_t forGen = 0;
    static int forW = -1, outW = 0;
    static uint64_t forFont = 0;
    const uint64_t font = GFX::Engine.UiArtGen();
    if ( forGen == s_inputGen && forW == w && forFont == font )
    {
        if ( tailW )
            *tailW = outW;
        return out;
    }
    forGen = s_inputGen;
    forW = w;
    forFont = font;
    out.assign(s_input.text, 0, s_input.Whole());
    size_t from = 0;
    while ( from < out.size() && TextW(yw, out.substr(from)) > w )
        from = ClusterEnd((const uint8_t *)out.data(), from, out.size());   // one whole character (with its marks) further
    if ( from )
        out.erase(0, from);
    outW = out.empty() ? 0 : TextW(yw, out);
    if ( tailW )
        *tailW = outW;
    return out;
}

// the input line's label and empty-line hint, made again only when the font (or the language with it) changed
struct Labels
{
    uint64_t font = ~0ull;
    std::string label, hint, caret, keys;
    int labelW = 0, caretW = 0;
} s_labels;
const Labels &LabelsNow(NC_STACK_ypaworld *yw)
{
    const uint64_t font = GFX::Engine.UiArtGen();
    if ( s_labels.font != font )
    {
        s_labels.font = font;
        s_labels.label = Locale::Text::Advanced(Locale::ADV_CHAT) + ": ";
        s_labels.hint = Locale::Text::Advanced(Locale::ADV_CHAT_TYPE);
        s_labels.keys = Locale::Text::Advanced(Locale::ADV_CHAT_KEYS);
        s_labels.caret = "_";
        s_labels.labelW = TextW(yw, s_labels.label);
        s_labels.caretW = TextW(yw, s_labels.caret);
    }
    return s_labels;
}

void RegisterOne(uint8_t kind, uint16_t minP, uint16_t maxP, uint8_t dir, const char *name, CoopControl::Handler h)
{
    NetMsgCheck::ControlKind k;
    k.kind = kind;
    k.version = 4;   // 4: 16-bit text lengths (200 characters, 800 bytes); 3 was 8-bit
    k.minPayload = minP;
    k.maxPayload = maxP;
    k.phases = NetMsgCheck::PB_ANY;   // the lobby, the loading wait and the mission; never a seat still joining
    k.direction = dir;
    k.reliable = true;
    k.name = name;
    if ( !CoopControl::Register(k, h) )
        Log(std::string("the control kind could not be registered: ") + name);
}

} // namespace

void RegisterKinds()
{
    if ( s_registered )
        return;
    s_registered = true;
    RegisterOne(CK_CHAT_SEND, (uint16_t)(kSendHead + 1), (uint16_t)kSendMax, NetMsgCheck::DIR_GUEST_TO_HOST, "chat send", OnSend);
    RegisterOne(CK_CHAT_LINE, (uint16_t)(kLineHead + 2), (uint16_t)kLineMax, NetMsgCheck::DIR_HOST_TO_GUEST, "chat line", OnLine);
    RegisterOne(CK_CHAT_RESULT, (uint16_t)kResultBytes, (uint16_t)kResultBytes, NetMsgCheck::DIR_HOST_TO_GUEST, "chat result", OnResult);
}

static bool SendLine(NC_STACK_ypaworld *yw, const std::string &line, bool fromField)
{
    if ( !g_netShared.Active() || !yw->_netDriver )
        return false;
    s_send = line;
    if ( CheckText(s_send) != TEXT_OK )
        return false;
    // this computer's own limit first: the line stays in the field, the player is told
    const uint32_t number = Next(s_myNumber);
    bool ownLimit = true;
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_CHAT_NOLIMIT=1: this computer sends every line at once (the host's own limit is what holds it)
    ownLimit = getenv("UA_TEST_CHAT_NOLIMIT") == nullptr;
#endif
    if ( ownLimit && s_self.Offer(1, number, Now()) == SeatRule::V_TOO_FAST )
    {
        Notice(Locale::Text::Advanced(Locale::ADV_CHAT_FAST));
        Log("this computer: chat line held, sending too quickly");
        return true;
    }
    s_myNumber = number;
    if ( g_netShared.Host() )
    {
        Relay(yw, NetSeats::kHostSeat, g_netShared.table.slots[NetSeats::kHostSeat].generation, s_send);
        s_counts.sent++;
        CoopDiag::Event(CoopDiag::EV_CHAT_SENT, (int32_t)s_send.size(), 0);
    }
    else
    {
        uint8_t b[kSendMax];
        const size_t n = EncodeSend(number, s_send, b);
        if ( !s_drafts.Add(number, s_send, Now(), SharedPlay::MissionNumber()) )
        {
            Notice(Locale::Text::Advanced(Locale::ADV_CHAT_FAST));
            Log(fmt::sprintf("guest: chat line held in the field: %d lines still wait for the host's answer", kDrafts));
            return true;
        }
        if ( !CoopControl::SendToHost(yw, CK_CHAT_SEND, b, (uint16_t)n, true) )
        {
            s_drafts.Drop(number);
            Notice(Locale::Text::Advanced(Locale::ADV_CHAT_FAST));
            Log(fmt::sprintf("guest: line %u could not be sent now: it stays in the field", number));
            return true;
        }
        yw->_netDriver->FlushBroadcastBuffer();
        CoopDiag::Event(CoopDiag::EV_CHAT_SENT, (int32_t)s_send.size(), 0);
        Log(fmt::sprintf("guest: line %u sent (%d bytes)", number, (int)s_send.size()));
    }
    if ( fromField )
    {
        s_input.Clear();
        s_inputGen++;
        GiveBack();
    }
    return true;
}

bool Submit(NC_STACK_ypaworld *yw)
{
    return SendLine(yw, s_input.Line(), true);
}

// Use normal chat pacing, acknowledgements and retries without touching a draft.
void Quick(NC_STACK_ypaworld *yw, const std::string &phrase)
{
    SendLine(yw, phrase, false);
}

// a guest's waiting headset notice to the host, with a new line number
static void SendNotice(NC_STACK_ypaworld *yw)
{
    const uint32_t number = Next(s_myNumber);
    s_myNumber = number;   // (taken even when the send fails: a later line never reuses it)
    s_headsetNotice.Sent(number, Now());
    uint8_t b[kSendMax];
    const size_t n = EncodeSend(number, s_headsetNotice.text, b);
    if ( !CoopControl::SendToHost(yw, CK_CHAT_SEND, b, (uint16_t)n, true) )
        return;   // again after kNoticeRetryMs
    yw->_netDriver->FlushBroadcastBuffer();
    Log(fmt::sprintf("guest: headset notice sent as line %u", number));
}

void PresenceNotice(NC_STACK_ypaworld *yw, const std::string &phrase)
{
    if ( !g_netShared.Active() || !yw->_netDriver || CheckText(phrase) != TEXT_OK )
        return;
    if ( g_netShared.Host() )
    {
        // the host's own line goes to every guest at once (reliable), whatever its own chat pacing says
        Relay(yw, NetSeats::kHostSeat, g_netShared.table.slots[NetSeats::kHostSeat].generation, phrase);
        s_counts.sent++;
        return;
    }
    s_headsetNotice.Set(phrase, Now());
    SendNotice(yw);
}

void NoticeFrame(NC_STACK_ypaworld *yw)
{
    if ( g_netShared.Guest() && yw->_netDriver && s_headsetNotice.Due(Now()) )
        SendNotice(yw);
}

void Focus()
{
    // the chat field has the focus this frame: the system's text input comes to it whole (src/winp.h)
    const uint32_t now = Now() ? Now() : 1;
    if ( s_focusAt && now - s_focusAt > 250 )
        Blur();   // it had lost the focus meanwhile: no composition stays from then
    s_focusAt = now;
    if ( !s_sinkSet )
    {
        NC_STACK_winp::SetTextSink(TextSink);
        NC_STACK_winp::SetKeySink(KeySink);
        s_sinkSet = true;
    }
}

void Blur()
{
    if ( s_composing || !s_preedit.empty() )
        Log("the chat field lost the focus: the composition shown is cleared");
    s_composing = s_hadComposition = false;
    s_preedit.clear();
    s_preeditGen++;
    s_commitAt = 0;
    s_enterSeen = s_backSeen = false;
    s_enterSends = 0;
    // the input method forgets its composition too (text input stays as it was)
    if ( SDL_IsTextInputActive() )
    {
        SDL_StopTextInput();
        SDL_StartTextInput();
    }
}

void Unfocus()
{
    if ( !s_focusAt )
        return;
    Blur();
    s_focusAt = 0;   // (the text sink takes nothing more: TextSink)
}

bool TypeKeys(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    Focus();
    const int key = inpt->KbdLastHit;
    if ( key == ::Input::KC_BACKSPACE )
    {
        Backspace();   // (applied in event order already when the key sink saw it)
        return true;
    }
    if ( key == ::Input::KC_PGUP || key == ::Input::KC_PGDOWN )
    {
        Scroll(key == ::Input::KC_PGUP ? 3 : -3);
        return true;
    }
    if ( key == ::Input::KC_V && (SDL_GetModState() & (KMOD_CTRL | KMOD_GUI)) )
    {
        // paste: the clipboard's text through the same field (200 bytes, whole printable characters, one line)
        if ( char *clip = SDL_GetClipboardText() )
        {
            for ( const char *c = clip; *c; c++ )
                s_input.Type((uint8_t)(*c == '\n' || *c == '\r' || *c == '\t' ? ' ' : *c));
            SDL_free(clip);
            s_inputGen++;
            Log(fmt::sprintf("paste into the chat line (%d bytes kept)", (int)s_input.Whole()));
        }
        return true;
    }
    if ( key == ::Input::KC_RETURN || key == ::Input::KC_NUMENTER )
        return EnterKey(yw);
    if ( inpt->chr )
    {
        // (a byte that did not come through the text sink: the first frame of the focus)
        s_input.Type((uint8_t)inpt->chr);
        s_inputGen++;
        return true;
    }
    return false;
}

bool EnterKey(NC_STACK_ypaworld *yw)
{
    // the presses as they came, in event order (KeySink); an Enter the sink did not see (the field had no focus yet when
    // it came): a held key's repeat or one during a composition never sends
    if ( s_enterSeen )
    {
        s_enterSeen = false;
        if ( s_enterSends <= 0 )
            return true;
        s_enterSends = 0;
    }
    else if ( NC_STACK_winp::LastHitWasRepeat() || s_composing )
        return true;
    if ( s_input.Whole() > 0 )
    {
        if ( !Submit(yw) )
            Notice(Locale::Text::Advanced(Locale::ADV_CHAT_TYPE));
        return true;
    }
    return false;
}

void Scroll(int rows)
{
    s_scroll += rows;   // clamped where it is drawn
    if ( s_scroll < 0 )
        s_scroll = 0;
}

bool Typed(uint8_t c)
{
    s_inputGen++;
    return s_input.Type(c);
}

void Backspace()
{
    if ( s_backSeen )
    {
        s_backSeen = false;   // already applied in event order (KeySink)
        return;
    }
    s_inputGen++;
    s_input.Back();
}

bool HasText()
{
    return s_input.Whole() > 0;
}

const std::string &FieldText(NC_STACK_ypaworld *yw, int width)
{
    return Tail(yw, width, nullptr);
}

// the input line at (x, y): "CHAT: <text>_" (the hint text while empty), the label in this player's colour
static void DrawField(NC_STACK_ypaworld *yw, CmdStream *cp, int x, int y, int w)
{
    CmdStream &c = *cp;
    const Labels &lb = LabelsNow(yw);
    const int me = g_netShared.Host() ? NetSeats::kHostSeat : NetSeats::SeatOfWire(g_netShared.mySeat);
    Put(yw, &c, x, y, w, CoopTactical::SeatColour(NetSeats::Valid(me) ? me : 0), lb.label, true);
    const int lx = x + lb.labelW, room = std::max(1, w - lb.labelW);
    const bool caret = (SDL_GetTicks() / 400) % 2 == 0;
    CoopTactical::Rgb white;
    white.r = white.g = white.b = 255;
    if ( s_input.text.empty() && s_preedit.empty() )
    {
        CoopTactical::Rgb grey;
        grey.r = grey.g = grey.b = 170;
        Put(yw, &c, lx + lb.caretW + 2, y, room, grey, lb.hint, true);
        if ( caret )
            Put(yw, &c, lx, y, room, white, lb.caret, true);
    }
    else if ( !s_input.text.empty() )
    {
        int tw = 0;
        const std::string &shown = Tail(yw, std::max(1, room - lb.caretW), &tw);
        Put(yw, &c, lx, y, room, white, shown, true);
        if ( caret && s_preedit.empty() )
            Put(yw, &c, lx + tw, y, std::max(1, room - tw), white, lb.caret, true);
    }
    // an input method's composition, after the text in its own colour, until it is committed or the field loses focus
    if ( !s_preedit.empty() )
    {
        static uint32_t forGen = 0xffffffffu;
        static int preW = 0, startX = 0;
        int tw = 0;
        if ( !s_input.text.empty() )
            Tail(yw, std::max(1, room - lb.caretW), &tw);
        if ( forGen != s_preeditGen )
        {
            forGen = s_preeditGen;
            preW = TextW(yw, s_preedit);
        }
        startX = lx + tw;
        CoopTactical::Rgb amber;
        amber.r = 255;
        amber.g = 210;
        amber.b = 120;
        Put(yw, &c, startX, y, std::max(1, room - tw), amber, s_preedit, true);
        if ( caret )
            Put(yw, &c, startX + preW, y, std::max(1, room - tw - preW), white, lb.caret, true);
    }
}

void DrawOnMap(NC_STACK_ypaworld *yw, int x, int bottom, int w, int rows)
{
    CmdStream &c = s_cmd;
    c.clear();
    const int fh = yw->_fontH;
    DrawRows(yw, &c, x, bottom - rows * fh, w, rows, true);
    DrawField(yw, &c, x, bottom, w);
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
}

ScrollRange DrawInLobby(NC_STACK_ypaworld *yw, int x, int top, int w, int rows, bool arrows)
{
    if ( rows <= 0 || s_tr.count == 0 )
    {
        s_scroll = 0;
        return {};
    }
    CmdStream &c = s_cmd;
    c.clear();
    DrawRows(yw, &c, x, top, w, rows, false, -1, arrows);
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
    return VisibleRange(s_rowCount, rows, s_scroll);
}

// ---- inside a mission ----------------------------------------------------------------------------------------------
namespace
{
bool s_heldFrame = false;         // the chat line held this frame's input (the game's input preprocessing is skipped)
void MaskInput(TInputState *in)
{
    s_heldFrame = true;
    in->KbdLastHit = in->KbdLastDown = ::Input::KC_NONE;
    in->HotKeyID = -1;
    in->chr = 0;
    in->ClickInf.flag = 0;
    in->ClickInf.selected_btn = NULL;
    in->Buttons = Common::BitMan<32>();
    for ( float &v : in->Sliders )
        v = 0.0;
}

void CloseLine(const char *why)
{
    if ( !s_open )
        return;
    s_open = false;
    Blur();   // no composition stays
    s_focusAt = 0;
    if ( !s_textWasOn )
        SDL_StopTextInput();
    // every control held now (the Enter or Esc that closed it, letters, a fire button, a pad button, a stick control)
    // does nothing until it is let go; the sliders' build-up is cleared (src/winp.h SetTextCapture)
    NC_STACK_winp::SetTextCapture(false);
    Log(fmt::sprintf("the chat line over the game closed (%s; %d bytes in the field; game input kept from the game on %u frame(s); "
                     "%d key(s) or mouse button(s) held: no action until let go)", why, (int)s_input.Whole(), s_keptInput,
                     NC_STACK_winp::HeldBackKeys()));
    s_keptInput = 0;
}

// a menu, the key page or another text box has the keys
bool KeysTaken(NC_STACK_ypaworld *yw)
{
    return (yw->_GameShell && yw->_GameShell->keyCatchMode) || yw_MissionMenuOpen() || Teammate::ChatOpen();
}

// where the overlay goes this frame: its wanted box at the right, moved clear of the HUD's boxes and the message lines
// (no allocation: the candidates are judged as they are made, src/display_fit.h); false = no clear place
bool OverlayAt(NC_STACK_ypaworld *yw, int rows, DisplayLayout::Box *at)
{
    const int W = yw->_screenSize.x, H = yw->_screenSize.y, fh = std::max(1, (int)yw->_fontH);
    const OverlayBox b = OverlayPlace(W, H, fh, rows);
    const DisplayLayout::Box want(b.x, b.y, b.w, b.h);
    enum { kCap = 28 };
    DisplayLayout::Box avoid[kCap];
    int n = CoopTactical::HudReserve(yw, avoid, 16);
    n += yw_CardAvoidBoxes(yw, avoid + n, kCap - n, nullptr);
    bool clear = true;
    for ( int i = 0; clear && i < n; i++ )
        clear = !DisplayFit::Overlaps(want, avoid[i]);
    if ( clear )
    {
        *at = want;
        return true;
    }
    const DisplayLayout::Box area(0, H * 5 / 100, W, H - H * 5 / 100 - H * 8 / 100);
    return DisplayFit::PlaceBox(want, area, avoid, n, fh / 2, at);
}

// the largest box of at most `rows` rows (and at least `least`) with a clear place: *rowsOut its rows; false = none
bool OverlayFit(NC_STACK_ypaworld *yw, int rows, int least, DisplayLayout::Box *at, int *rowsOut)
{
    for ( int r = rows; r >= least && r >= 1; r-- )
        if ( OverlayAt(yw, r, at) )
        {
            *rowsOut = r;
            return true;
        }
    return false;
}
} // namespace

void Notice(const std::string &text)
{
    if ( InMission() )
    {
        s_notice = text;
        s_noticeAt = Now() ? Now() : 1;
        Log("notice over the game: " + text);
    }
    else
        CoopPage::Note(text, false);
}

void MissionNotice(const std::string &text)
{
    s_notice = text;
    s_noticeAt = Now() ? Now() : 1;
    Log("notice over the game: " + text);
}

void MissionStopped()
{
    // the mission is being taken down: the line closes and no control stays held back for the debriefing or the shell
    CloseLine("the mission ends");
    NC_STACK_winp::SetTextCapture(false);
    s_notice.clear();
    s_noticeAt = 0;
    s_missionAt = 0;
    s_padScrollHeld = 0;
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Guest() || !yw )
        return;
    // a line held back, or not confirmed, comes back whenever the field is empty (also after the player emptied it by
    // editing): its send slot is free again, so the slots can never all stay taken
    if ( s_input.text.empty() && s_drafts.Returned() )
        GiveBack();
    // this guest's lines the host did not answer: sent again (the same number; the host repeats its answer), and the
    // ones still unanswered, or sent in a mission (or lobby) that is over here, back to the field as not confirmed
    uint32_t again[kDrafts];
    int back = 0;
    const int n = s_drafts.Tick(Now(), SharedPlay::MissionNumber(), again, kDrafts, &back);
    for ( int i = 0; i < n; i++ )
        if ( const std::string *t = s_drafts.TextOf(again[i]) )
        {
            uint8_t b[kSendMax];
            const size_t len = EncodeSend(again[i], *t, b);
            CoopControl::SendToHost(yw, CK_CHAT_SEND, b, (uint16_t)len, true);
            Log(fmt::sprintf("guest: line %u not answered yet: sent again", again[i]));
        }
    if ( back )
    {
        s_counts.held += back;
        CoopDiag::Event(CoopDiag::EV_CHAT_HELD, 4, back);
        Log(fmt::sprintf("guest: %d line(s) without the host's answer (or of a mission that is over): back as not confirmed", back));
        GiveBack();
    }
}

const Counters &Counts()
{
    s_counts.scrollback = (uint32_t)s_tr.count;
    return s_counts;
}

bool MissionOpen()
{
    return s_open;
}

#ifdef UA_TEST_HOOKS
// test aid UA_TEST_CHAT: a script for the chat inside a mission, "<s>:<command>;..." at wall seconds since this
// computer's mission began (they run through a shared pause too). Keys and text go in as the system's events (the path
// a player's keyboard takes): "open" (the chat key), "type <text>" (text input), "key enter|esc|bksp|pgup|pgdn|w|s",
// "hold <key>" / "release <key>" (a key held down / let go). And: "say <text>" (a whole line typed and sent at once),
// "flood <n>" (n lines at once), "dump" (the transcript in order), "field" (the chat field), "pos" (the unit this
// computer drives: where it is and how fast).
namespace
{
struct TestItem
{
    int at = 0;
    std::string cmd;
};
std::vector<TestItem> s_test;
size_t s_testNext = 0;
bool s_testRead = false;
uint32_t s_testT0 = 0;
uint32_t s_watchUntil = 0, s_watchNext = 0;   // "watch <s>": what the game gets after the chat line, 4 times a second
uint32_t s_watchButtons = 0;
uint32_t s_watchPointer = 0;      // the pointer's left / right button flags the game saw (hold, press, release)
int s_watchSliders = 0, s_watchFrames = 0;
float s_watchMax = 0.0f;

uint32_t TestWindow()
{
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    return w ? SDL_GetWindowID(w) : 0;
}

void TestKey(const std::string &name, bool down)
{
    static const struct { const char *word; SDL_Scancode sc; } k[] = {
        {"enter", SDL_SCANCODE_RETURN}, {"esc", SDL_SCANCODE_ESCAPE}, {"bksp", SDL_SCANCODE_BACKSPACE},
        {"pgup", SDL_SCANCODE_PAGEUP}, {"pgdn", SDL_SCANCODE_PAGEDOWN}, {"w", SDL_SCANCODE_W}, {"s", SDL_SCANCODE_S},
        {"t", SDL_SCANCODE_T}, {"space", SDL_SCANCODE_SPACE}, {"up", SDL_SCANCODE_UP}, {"down", SDL_SCANCODE_DOWN},
        {"left", SDL_SCANCODE_LEFT}, {"right", SDL_SCANCODE_RIGHT}};
    SDL_Scancode sc = SDL_SCANCODE_UNKNOWN;
    for ( const auto &x : k )
        if ( name == x.word )
            sc = x.sc;
    if ( sc == SDL_SCANCODE_UNKNOWN )
    {
        Log("test: unknown key " + name);
        return;
    }
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.windowID = TestWindow();
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = sc;
    e.key.keysym.sym = SDL_GetKeyFromScancode(sc);
    SDL_PushEvent(&e);
}

void TestText(const std::string &text)
{
    // as the system brings typed text: pieces of at most 31 bytes, never inside a character
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t n = std::min((size_t)31, text.size() - at);
        while ( n > 0 && at + n < text.size() && ((uint8_t)text[at + n] & 0xC0) == 0x80 )
            n--;
        SDL_Event e;
        memset(&e, 0, sizeof(e));
        e.type = SDL_TEXTINPUT;
        e.text.windowID = TestWindow();
        memcpy(e.text.text, text.data() + at, n);
        SDL_PushEvent(&e);
        at += n;
    }
}

void TestRun(NC_STACK_ypaworld *yw, const std::string &cmd)
{
    const size_t sp = cmd.find(' ');
    const std::string verb = cmd.substr(0, sp), rest = sp == std::string::npos ? std::string() : cmd.substr(sp + 1);
    Log(fmt::sprintf("test: t=%u %s", (Now() - s_testT0) / 1000, cmd.c_str()));
    if ( verb == "open" )
    {
        TestKey("t", true);
        TestKey("t", false);
    }
    else if ( verb == "type" )
        TestText(rest);
    else if ( verb == "key" )
    {
        TestKey(rest, true);
        TestKey(rest, false);
    }
    else if ( verb == "hold" || verb == "release" )
        TestKey(rest, verb == "hold");
    else if ( verb == "say" )
        TestSay(yw, rest);
    else if ( verb == "flood" )
    {
        for ( int i = 1; i <= atoi(rest.c_str()); i++ )
            TestSay(yw, fmt::sprintf("flood %d", i));
    }
    else if ( verb == "dump" )
    {
        std::string all;
        for ( int i = 0; i < s_tr.count; i++ )
            all += fmt::sprintf("%s[%d] %s", i ? " | " : "", (int)s_tr.At(i).seat, s_tr.At(i).text.c_str());
        Log(fmt::sprintf("test: transcript (%d lines, oldest first): %s", s_tr.count, all.c_str()));
    }
    else if ( verb == "field" )
        Log(fmt::sprintf("test: the chat field: %d bytes \"%s\" (line %s)", (int)s_input.text.size(), s_input.text.c_str(),
                         s_open ? "open" : "closed"));
    else if ( verb == "watch" )
    {
        s_watchUntil = Now() + 1000u * (uint32_t)atoi(rest.c_str());
        s_watchNext = Now();
    }
    else if ( verb == "export" )
        CoopDiag::MenuRowClicked(yw);   // what the in-mission menu's row does
    else if ( verb == "pos" )
    {
        NC_STACK_ypabact *u = yw->_userUnit;
        if ( u )
            Log(fmt::sprintf("test: unit 0x%08x at %.1f %.1f %.1f, speed %.2f, energy %d%s", u->_gid, u->_position.x, u->_position.y,
                             u->_position.z, u->_fly_dir_length, u->_energy, u == yw->_userRobo ? " (the station)" : ""));
    }
}

// the game's input this frame as the game gets it (after the chat line and the held-back controls), summed per quarter
void TestWatch(const TInputState *in)
{
    if ( !s_watchUntil )
        return;
    for ( int b = 0; b < 32; b++ )
        if ( in->Buttons.Is(b) )
            s_watchButtons |= 1u << b;
    for ( float v : in->Sliders )
        if ( v != 0.0f )
        {
            s_watchSliders++;
            s_watchMax = std::max(s_watchMax, std::fabs(v));
        }
    s_watchPointer |= in->ClickInf.flag & (TClickBoxInf::FLAG_LM_HOLD | TClickBoxInf::FLAG_LM_DOWN | TClickBoxInf::FLAG_LM_UP |
                                           TClickBoxInf::FLAG_RM_HOLD | TClickBoxInf::FLAG_RM_DOWN | TClickBoxInf::FLAG_RM_UP);
    s_watchFrames++;
    if ( (int32_t)(Now() - s_watchNext) < 250 )
        return;
#ifndef __ANDROID__
    const float lever = NC_STACK_winp::JoyThrottleLever();
#else
    const float lever = 0.0f;   // no throttle lever on a headset
#endif
    Log(fmt::sprintf("test: watch: line %s, %d frame(s): game buttons 0x%x, slider values %d (largest %.2f), key %d, held back %d, "
                     "lever %.2f, pointer buttons 0x%x", s_open ? "open" : "closed", s_watchFrames, s_watchButtons, s_watchSliders,
                     s_watchMax, (int)in->KbdLastHit, NC_STACK_winp::HeldBackKeys(), lever, s_watchPointer));
    s_watchButtons = 0;
    s_watchPointer = 0;
    s_watchSliders = s_watchFrames = 0;
    s_watchMax = 0.0f;
    s_watchNext = Now();
    if ( (int32_t)(Now() - s_watchUntil) >= 0 )
        s_watchUntil = 0;
}

void TestFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_testRead )
    {
        s_testRead = true;
        if ( const char *e = getenv("UA_TEST_CHAT") )
        {
            std::string all = std::string(e) + ";", item;
            for ( char c : all )
            {
                if ( c != ';' )
                {
                    item += c;
                    continue;
                }
                const size_t colon = item.find(':');
                if ( colon != std::string::npos )
                {
                    TestItem t;
                    t.at = atoi(item.c_str());
                    t.cmd = item.substr(colon + 1);
                    s_test.push_back(t);
                }
                item.clear();
            }
            Log(fmt::sprintf("test: %zu scripted items", s_test.size()));
        }
    }
    if ( s_test.empty() )
        return;
    if ( !s_testT0 )
        s_testT0 = Now() ? Now() : 1;
    while ( s_testNext < s_test.size() && Now() - s_testT0 >= (uint32_t)s_test[s_testNext].at * 1000 )
        TestRun(yw, s_test[s_testNext++].cmd);
}
} // namespace
#endif

static void MissionInputHere(NC_STACK_ypaworld *yw, TInputState *in, bool mission);
bool HeldThisFrame()
{
    return s_heldFrame;
}

void MissionInput(NC_STACK_ypaworld *yw, TInputState *in, bool mission)
{
    s_heldFrame = false;
    if ( !in )
        return;
    MissionInputHere(yw, in, mission);
}

static void MissionInputHere(NC_STACK_ypaworld *yw, TInputState *in, bool mission)
{
    const bool shared = mission && yw && g_netShared.Active();
#ifdef UA_TEST_HOOKS
    if ( shared && !JoinRunNet::GuestFenced() )
        TestFrame(yw);
#endif
    if ( shared )
        s_missionAt = Now() ? Now() : 1;
    if ( s_open )
    {
        if ( !shared || KeysTaken(yw) )
        {
            CloseLine(!shared ? "the mission went away" : "a menu took the keys");
            MaskInput(in);
            return;
        }
        Focus();   // the system's text comes to the field whole
        const int key = in->KbdLastHit;
        if ( key == ::Input::KC_ESCAPE )
            CloseLine("Esc: the line stays in the field");
        else if ( key == ::Input::KC_RETURN || key == ::Input::KC_NUMENTER )
        {
            if ( !EnterKey(yw) )
                CloseLine("Enter on an empty line");
            else if ( s_input.Whole() == 0 )
                CloseLine("sent");
        }
        else if ( !s_openFrame )
        {
            Scroll(NC_STACK_winp::WheelRows());
            TypeKeys(yw, in);   // Backspace, Page Up / Down, paste, a byte the text input did not bring
        }
        s_openFrame = false;
        // what the game would have had this frame (counted for the log; the game gets none of it)
        bool had = in->KbdLastDown != ::Input::KC_NONE || in->ClickInf.flag != 0;
        for ( int b = 0; b < 32 && !had; b++ )
            had = in->Buttons.Is(b);
        for ( float v : in->Sliders )
            had = had || v != 0.0;
        s_keptInput += had;
        MaskInput(in);   // the line has the input this frame: nothing reaches the game
        return;
    }
    // the in-mission menu open: a controller's shoulder buttons scroll the chat lines shown beside it (reading with a
    // controller only; composing a line needs a keyboard)
    if ( shared && yw_MissionMenuOpen() )
    {
        Scroll(NC_STACK_winp::WheelRows());
        const uint32_t held = NC_STACK_winp::PadHeld();
        const uint32_t lb = 1u << PadRemap::BTN_LEFTSHOULDER, rb = 1u << PadRemap::BTN_RIGHTSHOULDER;
        if ( (held & lb) && !(s_padScrollHeld & lb) )
            Scroll(3);
        if ( (held & rb) && !(s_padScrollHeld & rb) )
            Scroll(-3);
        s_padScrollHeld = held;
    }
    else
        s_padScrollHeld = 0;
    if ( !shared || KeysTaken(yw) || NC_STACK_winp::LastHitWasRepeat() )
        return;
    const int16_t k = in->KbdLastHit;
    if ( k == ::Input::KC_NONE || k != Teammate::TalkKey(yw) || in->HotKeyID >= 0 )
        return;   // not the chat key (or a game hotkey has the frame): the game's, exactly as before
    if ( SDL_GetModState() & (KMOD_CTRL | KMOD_ALT | KMOD_GUI) )
        return;
    if ( JoinRunNet::GuestFenced() || JoinRunNet::GuestLateStart() )
    {
        Notice(Locale::Text::Advanced(Locale::ADV_CHAT_JOINING));
        MaskInput(in);
        return;
    }
    s_open = true;
    s_openFrame = true;
    NC_STACK_winp::SetTextCapture(true);   // no pad, stick or lever action; no slider build-up (src/winp.h)
    s_textWasOn = SDL_IsTextInputActive();
    SDL_StartTextInput();
    SDL_FlushEvent(SDL_TEXTINPUT);   // the chat key's own letter is not typed into the line
    Focus();
    s_scroll = 0;
    MaskInput(in);
    Log(fmt::sprintf("the chat line over the game opened (%d bytes already in the field)", (int)s_input.Whole()));
}

void DrawInMission(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() || !yw || !yw->_guiTiles[15] || !InMission() )
        return;
    const uint32_t now = Now();
    const int first = FirstRecent(s_tr, now);
    const bool notice = s_noticeAt && (uint32_t)(now - s_noticeAt) < 4000;
    // the in-mission menu open (any input device can reach it): the scrollback beside it, for reading
    const bool reading = !s_open && yw_MissionMenuOpen() && s_tr.count > 0;
    if ( !s_open && !reading && first >= s_tr.count && !notice )
        return;
    const int fh = std::max(1, (int)yw->_fontH);
    const int extra = (notice ? 1 : 0) + (s_open ? 2 : 0);
    const int want = (s_open || reading) ? kOpenRows : kOverlayRows;
    // the most rows that find a clear place: fewer rows before none (the open line needs at least two of the lines)
    DisplayLayout::Box at;
    int rows = 0;
    if ( !OverlayFit(yw, want + extra, extra + 1, &at, &rows) )
    {
        if ( !s_open )
        {
            if ( s_hiddenFrames++ % 600 == 0 )
                Log("the recent chat lines found no place clear of the HUD this frame: kept in the scrollback");
            return;
        }
        rows = want + extra;
        const OverlayBox b = OverlayPlace(yw->_screenSize.x, yw->_screenSize.y, fh, rows);
        at = DisplayLayout::Box(b.x, b.y, b.w, b.h);   // the open line is the player's own: drawn at its place
    }
    const int body = rows - extra;
    CmdStream &c = s_cmd;
    c.clear();
    int y = at.y;
    if ( notice )
    {
        CoopTactical::Rgb amber;
        amber.r = 255;
        amber.g = 210;
        amber.b = 120;
        Put(yw, &c, at.x, y, at.w, amber, s_notice, true);
        y += fh;
    }
    if ( s_open || reading )
        DrawRows(yw, &c, at.x, y, at.w, body, true);          // the scrollback (Page Up / Down, a pad's shoulder buttons)
    else if ( first < s_tr.count )
        DrawRows(yw, &c, at.x, y, at.w, body, true, first);   // the recent lines only
    if ( s_open )
    {
        y += body * fh;
        DrawField(yw, &c, at.x, y, at.w);
        CoopTactical::Rgb grey;
        grey.r = grey.g = grey.b = 170;
        Put(yw, &c, at.x, y + fh, at.w, grey, LabelsNow(yw).keys, true);
    }
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
}

void NewTransport()
{
    // a fresh session of the host's: its line numbers and this computer's start again (the lines shown stay)
    s_tr.seen = Seen();
    s_tr.lastNumber = 0;
    s_myNumber = 0;
    s_self = SeatRule();
    s_drafts.Clear();
}

void SessionEnd()
{
    s_input.Clear();
    s_inputGen++;
    s_tr.Clear();
    s_myNumber = 0;
    for ( SeatRule &r : s_rule )
        r = SeatRule();
    s_self = SeatRule();
    s_drafts.Clear();
    s_scroll = 0;
    s_composing = false;
    s_hadComposition = false;
    s_commitAt = 0;
    s_enterSeen = s_backSeen = false;
    s_enterSends = 0;
    s_preedit.clear();
    s_focusAt = 0;
    for ( int i = 0; i < kSeats; i++ )
        s_refusedCount[i] = s_refusedLogAt[i] = 0;
    s_counts = Counters();
    if ( s_open )
        CloseLine("the session ended");
    s_notice.clear();
    s_noticeAt = 0;
    s_missionAt = 0;
}

#ifdef UA_TEST_HOOKS
// test aid: a whole line typed at once (any UTF-8, as an input method gives it), then sent as Enter sends it
void TestSay(NC_STACK_ypaworld *yw, const std::string &text)
{
    s_input.Clear();
    for ( char ch : text )
        s_input.Type((uint8_t)ch);
    s_inputGen++;
    Log(fmt::sprintf("test: line typed (%d bytes, %d kept)", (int)text.size(), (int)s_input.Whole()));
    Submit(yw);
}

const std::string &TestField()
{
    return s_input.text;
}
#endif

#ifdef UA_TEST_HOOKS
// test aid: the game's input as the vehicle gets it this frame (after the game's own preprocessing), for "watch"
void TestWatchInput(const TInputState *in)
{
    if ( in )
        TestWatch(in);
}
#endif

} // namespace CoopChat
