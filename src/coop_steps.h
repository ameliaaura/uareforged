#ifndef UA_COOP_STEPS_H
#define UA_COOP_STEPS_H

#include <string>
#include <utility>
#include <vector>

#include "coop_status.h"

// The co-op page's step strip (src/coop_page.cpp DrawTitle): on the host's lobby after Invite a friend, on Join a
// friend, during the reply step on both computers and once a friend is in, a row of numbered steps sits at the top of
// the page. Done steps get a tick, the step to do now is lit (a filled, outlined marker that pulses slowly: shape and
// colour, never colour alone), later steps are dim. "No direct way in" gets a warning mark and brings the reply step;
// on a direct or same-home join that step is never shown. Under the strip the "do this now" line (the status line) sits
// in a band whose colour says waiting, good or a problem, and a one-line cue says who sends what to whom.
// The strip follows the page's state (CoopStatus::Facts): nothing here decides anything the page does not already know.
// Also the key names in a line (drawn as key-caps), where the waiting dots are, and which labels fit a narrow screen.
// No dependencies but the text ids (tests/coop_status_test.cpp).
namespace CoopSteps
{

enum Mark { DONE, NOW, LATER, WARN };
enum Tone { T_WAIT, T_GOOD, T_PROBLEM };
// who sends what to whom ("You" is marked on the screen)
enum Who { W_NONE, W_INVITE_OUT, W_INVITE_IN, W_REPLY_OUT, W_REPLY_IN };
// the row the step to do now acts on (chosen and lit when the step changes)
// (A_CHOOSE_GAME: a game in the home network's list; the list chooses its row itself: src/coop_page_lanfind.h)
enum Act { A_NONE, A_COPY, A_PASTE_INVITE, A_CONNECT, A_REPLY, A_PASTE_REPLY, A_START, A_READY, A_CHOOSE_GAME };

struct Step
{
    int id;     // Locale::ADV_STEP_*
    Mark mark;
};

struct Strip
{
    std::vector<Step> steps;   // empty: no strip on this page
    Tone tone = T_WAIT;
    Who who = W_NONE;
    Act act = A_NONE;
    bool Shown() const { return !steps.empty(); }
    // the step to do now, as a number for change checks (-1: none)
    int NowAt() const
    {
        for ( size_t i = 0; i < steps.size(); i++ )
            if ( steps[i].mark == NOW )
                return (int)i;
        return -1;
    }
};

// the strip of a page. error: the status line shows a problem (a refused join, a home look that gave up); sub: a child
// page (More options, Network) is open; invitePasted on the join page includes an invite the page offered from the
// clipboard (step 1 then says Enter uses it)
inline Strip Make(const CoopStatus::Facts &f, bool error, bool sub)
{
    using namespace Locale;
    Strip s;
    if ( sub || f.vr || f.asking )
        return s;
    auto add = [&s](int id, Mark m) { s.steps.push_back(Step{id, m}); };
    // the first step of a join: a game chosen from the home network's list has no invite to paste. Done (joining, in
    // the lobby): how this join began. To do now: choosing, while a game that can be joined is listed and the box holds
    // no invite (an empty list never asks for a choice)
    const int firstDone = f.homeListJoin ? ADV_STEP_CHOOSE_GAME : f.manualAddress ? ADV_COOP_ADDRESS : ADV_STEP_PASTE_INVITE;
    const int first = f.page == CoopStatus::P_JOIN && f.homeGames > 0 && !f.invitePasted ? ADV_STEP_CHOOSE_GAME : ADV_STEP_PASTE_INVITE;
    if ( f.page == CoopStatus::P_JOIN )
    {
        if ( f.replyLeft >= 0 )
        {
            add(firstDone, DONE);
            add(ADV_STEP_NO_DIRECT, WARN);
            add(ADV_STEP_SEND_REPLY, NOW);
            add(ADV_STEP_READY, LATER);
            s.who = W_REPLY_OUT;
            s.act = A_REPLY;
        }
        else if ( f.lookingSecs >= 0 || f.homeSecs >= 0 )
        {
            add(firstDone, DONE);
            add(ADV_STEP_CONNECT, NOW);
            add(ADV_STEP_READY, LATER);
        }
        else
        {
            // (a join that ended with a problem is back here: the line says what to do; Connect is the next row only when
            // the same press can work, else the box is: something in it has to change first)
            // (after a problem Connect is the act only when the box holds something: an empty box is the invite's step)
            const bool complete = error ? f.retryHelps && (f.tryAgain || f.invitePasted) :
                                        f.invitePasted || f.typedInvite || (f.manualAddress && f.tryAgain);
            if ( (error || f.homeListJoin) && f.tryAgain )
            {
                // Try again (or Connect) is the row chosen: the strip's step now is Connect (how the join began is
                // done), so the strip and the chosen row never speak of different things (frame review: "1 Paste the
                // invite" lit while Try again was chosen). Also with no problem on the line when the box holds a list
                // join's address (after Stop): Connect goes to that game
                add(firstDone, DONE);
                add(ADV_STEP_CONNECT, NOW);
                add(ADV_STEP_READY, LATER);
                if ( !f.homeListJoin && !f.manualAddress )
                    s.who = W_INVITE_IN;
                s.act = A_CONNECT;
                s.tone = error ? T_PROBLEM : T_WAIT;
                return s;
            }
            add(f.manualAddress ? ADV_COOP_ADDRESS : first, complete ? DONE : NOW);
            add(ADV_STEP_CONNECT, complete ? NOW : LATER);
            add(ADV_STEP_READY, LATER);
            if ( first == ADV_STEP_CHOOSE_GAME )
                s.act = A_CHOOSE_GAME;   // (no invite travels: no who-sends-what cue)
            else
            {
                if ( !f.manualAddress ) s.who = W_INVITE_IN;
                s.act = complete ? A_CONNECT : A_PASTE_INVITE;
            }
        }
        s.tone = error ? T_PROBLEM : T_WAIT;
        return s;
    }
    if ( f.page != CoopStatus::P_LOBBY || f.rejoining || f.backFromMission )
        return s;
    if ( f.guest )
    {
        add(firstDone, DONE);
        add(ADV_STEP_CONNECT, f.joining ? NOW : DONE);
        add(ADV_STEP_READY, f.joining ? LATER : f.myReady ? DONE : NOW);
        s.act = f.joining || f.myReady ? A_NONE : A_READY;
        s.tone = error ? T_PROBLEM : f.joining ? T_WAIT : T_GOOD;
        return s;
    }
    if ( !f.host )
        return s;
    if ( f.players >= 2 && f.hostPrompt == 2 )
    {
        // another friend's reply is on the clipboard: taking it comes first (as the status line says), then Start
        add(ADV_STEP_COPY, DONE);
        add(ADV_STEP_SEND, DONE);
        add(ADV_STEP_PASTE_REPLY, NOW);
        add(ADV_STEP_START, LATER);
        s.who = W_REPLY_IN;
        s.act = A_PASTE_REPLY;
        s.tone = error ? T_PROBLEM : T_WAIT;
        return s;
    }
    if ( f.players >= 2 )
    {
        const bool waiting = !f.joiningName.empty() || !f.notReadyName.empty() || !f.returningName.empty();
        add(ADV_STEP_COPY, DONE);
        add(ADV_STEP_SEND, DONE);
        add(ADV_STEP_FRIEND, DONE);
        add(ADV_STEP_START, NOW);
        s.act = A_START;
        s.tone = error ? T_PROBLEM : waiting ? T_WAIT : T_GOOD;
        return s;
    }
    if ( f.hostPrompt > 0 )
    {
        // this computer cannot be reached directly from outside: a friend outside sends a reply, pasted here
        add(ADV_STEP_COPY, DONE);
        add(ADV_STEP_SEND, DONE);
        add(ADV_STEP_NO_DIRECT, WARN);
        add(ADV_STEP_PASTE_REPLY, NOW);
        add(ADV_STEP_START, LATER);
        s.who = W_REPLY_IN;
        s.act = A_PASTE_REPLY;
    }
    else if ( f.inviteCopied )
    {
        add(ADV_STEP_COPY, DONE);
        add(ADV_STEP_SEND, NOW);
        add(ADV_STEP_FRIEND, LATER);
        add(ADV_STEP_START, LATER);
        s.who = W_INVITE_OUT;
        s.act = A_COPY;   // (copying again is the one thing to do on this computer)
    }
    else
    {
        add(ADV_STEP_COPY, NOW);
        add(ADV_STEP_SEND, LATER);
        add(ADV_STEP_FRIEND, LATER);
        add(ADV_STEP_START, LATER);
        s.who = W_INVITE_OUT;
        s.act = f.netCheckingSecs >= 0 ? A_NONE : A_COPY;
    }
    s.tone = error ? T_PROBLEM : T_WAIT;
    return s;
}

// ---- key names in a line (drawn as key-caps) ----

inline bool Letter(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80;
}

// the key names of a line: [start, length) byte spans, in order, never overlapping. Whole words only: the paste chords
// (Ctrl+V, Strg+V, Cmd+V), Enter and its translations, Esc and its French name, and the controller's and the page's
// one-letter keys A, C and X where they stand alone (not a sentence's first word: "A friend" is no key)
inline std::vector<std::pair<size_t, size_t>> KeySpans(const std::string &line)
{
    static const char *const kWords[] = {"Ctrl+V", "Strg+V", "Cmd+V", "Enter", "Entr\xc3\xa9" "e", "Eingabe", "Esc",
                                         "\xc3\x89" "chap", "Tab"};
    std::vector<std::pair<size_t, size_t>> out;
    size_t i = 0;
    while ( i < line.size() )
    {
        const bool startOk = i == 0 || !Letter((unsigned char)line[i - 1]);
        size_t found = 0;
        if ( startOk )
        {
            for ( const char *w : kWords )
            {
                const std::string word(w);
                if ( line.compare(i, word.size(), word) == 0 &&
                     (i + word.size() >= line.size() || !Letter((unsigned char)line[i + word.size()])) )
                {
                    found = word.size();
                    break;
                }
            }
            const char c = line[i];
            if ( !found && (c == 'A' || c == 'C' || c == 'X') && (i + 1 >= line.size() || !Letter((unsigned char)line[i + 1])) &&
                 (i + 1 >= line.size() || line[i + 1] != '\'') )
            {
                // a sentence's first word is a word, not a key
                size_t p = i;
                while ( p > 0 && line[p - 1] == ' ' )
                    p--;
                const bool sentenceStart = p == 0 || line[p - 1] == '.' || line[p - 1] == '!' || line[p - 1] == '?' ||
                                           line[p - 1] == '\n';
                if ( !sentenceStart )
                    found = 1;
            }
        }
        if ( found )
        {
            out.push_back(std::make_pair(i, found));
            i += found;
        }
        else
            i++;
    }
    return out;
}

// where the waiting dots of a line are ("..." or the one-character ellipsis): byte start and length (0: none)
inline std::pair<size_t, size_t> DotsAt(const std::string &line)
{
    const size_t three = line.find("...");
    const size_t one = line.find("\xe2\x80\xa6");
    if ( three == std::string::npos && one == std::string::npos )
        return std::make_pair(std::string::npos, (size_t)0);
    if ( one == std::string::npos || (three != std::string::npos && three < one) )
        return std::make_pair(three, (size_t)3);
    return std::make_pair(one, (size_t)3);
}

// which step labels fit: every label when they all do, else the labels of the step to do now and the warning only,
// else the step to do now alone (the others keep their markers). widths: each label's width; marker: a marker's width
// with its gap; room: the strip's width
inline std::vector<bool> Fit(const Strip &s, const std::vector<int> &widths, int marker, int gap, int room)
{
    const size_t n = s.steps.size();
    std::vector<bool> show(n, true);
    for ( int pass = 0; pass < 3; pass++ )
    {
        int w = 0;
        for ( size_t i = 0; i < n; i++ )
        {
            if ( pass == 1 )
                show[i] = s.steps[i].mark == NOW || s.steps[i].mark == WARN;
            else if ( pass == 2 )
                show[i] = s.steps[i].mark == NOW;
            w += marker + (show[i] && i < widths.size() ? widths[i] + gap : 0) + (i + 1 < n ? gap : 0);
        }
        if ( w <= room )
            return show;
    }
    return show;
}

}

#endif
