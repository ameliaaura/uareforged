// "Join a friend"'s invite offer (src/join_offer.h): what fills the box when the page opens (a join link first, then
// the clipboard, never over typed text, never where the system would ask), and which clipboard texts are offered: only
// one valid invite (the whole message, its link or its bare code); no code, two codes, an over-long text, a damaged
// code or a code-like word are ignored without a word. The macOS rule for a quiet read. No SDL, no network.
// A held Enter / A never takes an offer (src/fresh_press.h).
//   c++ -std=c++14 -Wall -Isrc tests/join_offer_test.cpp -o join_offer_test
#include "join_offer.h"
#include "fresh_press.h"

#include <cstdio>
#include <string>

using namespace JoinOffer;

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

static bool Offered(const std::string &clip)
{
    return Take(InviteMessage::Find(clip));
}

// src/fresh_press.h: a page frame by frame. `down` = the key's press this frame (first or repeat), `pad` = an A edge.
static void HeldEnter()
{
    // Enter goes down on the menu (frame 10) and opens the join page; the page offers the clipboard's invite in the
    // next frame; the key stays down and repeats, is let go, and is pressed again.
    FreshPress f;
    f.Changed(10);                                  // the join page opens (the press itself was taken by the menu)
    f.Changed(11);                                  // the invite is offered
    int acts = 0;
    for ( uint32_t fr = 12; fr <= 60; fr++ )        // held: the system repeats it every few frames
        if ( fr % 3 == 0 && f.Takes(fr, true) )
            acts++;
    Check(acts == 0, "held Enter: its repeats never take the offer");
    // let go in frame 61 (no press), a separate press in frame 70
    Check(f.Takes(70, false), "a separate press after letting go takes the offer");

    // a press read in the frame of the change, or the next one, was made before the offer could be seen
    FreshPress g;
    g.Changed(100);
    Check(!g.Takes(100, false), "a press in the frame of the offer does not take it");
    Check(!g.Takes(101, false), "a press in the frame after the offer does not take it");
    Check(g.Takes(102, false), "a press two frames later takes it");

    // a paste fills the box while Enter is still down from before: its repeats do not join
    FreshPress h;
    h.Changed(200);
    Check(!h.Takes(230, true), "a paste: a repeat of a held Enter does not join");
    Check(h.Takes(231, false), "a paste: a new press joins");

    // the controller: A comes as down edges; one held from before the change sends no edge, a new one acts
    FreshPress p;
    p.Changed(300);
    Check(!p.Takes(301, false), "A: an edge read right after the change is dropped");
    Check(p.Takes(320, false), "A: a separate press acts");

    // nothing changed yet: a fresh press acts at once, a repeat never
    FreshPress n;
    Check(n.Takes(1, false), "no change: a press acts");
    Check(!n.Takes(2, true), "no change: a repeat does not act");

    // frame counters that wrap still count the frames between
    FreshPress w;
    w.Changed(0xFFFFFFFFu);
    Check(!w.Takes(0, false), "wrap: the next frame is still too soon");
    Check(w.Takes(1, false), "wrap: two frames later acts");
}

int main()
{
    // ---- which source
    for ( int link = 0; link < 2; link++ )
        for ( int typed = 0; typed < 2; typed++ )
            for ( int quiet = 0; quiet < 2; quiet++ )
            {
                const Source s = Pick(link, typed, quiet);
                const std::string tag = "link " + std::to_string(link) + " typed " + std::to_string(typed) + " quiet " + std::to_string(quiet);
                if ( link )
                    Check(s == SRC_LINK, tag + ": a pending join link wins over the clipboard");
                else if ( typed )
                    Check(s == SRC_NONE, tag + ": typed text is never replaced (the clipboard is not read)");
                else if ( !quiet )
                    Check(s == SRC_NONE, tag + ": a read that would ask the player is never made");
                else
                    Check(s == SRC_CLIPBOARD, tag + ": the clipboard is read once");
            }

    // ---- what is offered
    uint32_t ip = 0, ip2 = 0;
    InviteCode::ParseIPv4("192.168.1.20", &ip);
    InviteCode::ParseIPv4("192.168.1.21", &ip2);
    const std::string keyed = InviteCode::EncodeKeyed(ip, 61234, 0x123456789ULL);
    const std::string other = InviteCode::Encode(ip2, 61234);
    Check(!keyed.empty() && !other.empty(), "test codes");
    const std::string msg = InviteMessage::Build("Join my UA Reforged co-op game (%s): %s",
                                                 "Or open UA Reforged > Co-op Campaign > Join a friend and paste this message.",
                                                 "Same version needed (%s). No game yet? https://uareforged.pages.dev/", "Thandi", keyed, "0.8.7");
    Check(Offered(msg), "the whole message is offered");
    const InviteMessage::Result whole = InviteMessage::Find(msg);
    Check(whole.name == "Thandi" && whole.code == keyed, "... with the host's callsign and the code as written");
    Check(Offered(std::string(InviteMessage::kJoinLink) + keyed), "the link alone is offered");
    Check(Offered(keyed), "the bare code is offered");
    Check(Offered("  " + keyed + "\n"), "the bare code with spaces around is offered");
    Check(Offered("uareforged://join/" + keyed), "the game's own join link is offered");

    Check(!Offered(""), "an empty clipboard: nothing");
    Check(!Offered("hello, see you at eight"), "ordinary text: nothing");
    Check(!Offered("https://uareforged.pages.dev/"), "a link without a code: nothing");
    Check(!Offered(keyed + " " + other), "two different codes: nothing (silently: the player did not paste it)");
    Check(InviteMessage::Find(keyed + " " + other).found == InviteMessage::TWO, "... Find says TWO (the paste's own error is kept for a paste)");
    Check(Offered(keyed + " " + keyed), "the same code twice is one invite");
    std::string longText = msg + std::string(InviteMessage::kTextMax, 'x');
    Check(!Offered(longText), "a text over the limit: nothing");
    Check(InviteMessage::Find(longText).found == InviteMessage::TOO_LONG, "... Find says TOO_LONG");
    std::string damaged = keyed;
    damaged[damaged.size() / 2] = damaged[damaged.size() / 2] == 'A' ? 'B' : 'A';
    Check(!Offered(damaged), "a damaged code (checksum): nothing");
    Check(!Offered(keyed.substr(0, keyed.size() - 2)), "a cut code: nothing");
    Check(!Offered("ABCDEFGHJKLMNPQR"), "a code-like word: nothing");
    Check(!Offered(std::string("\x01\x02\xff") + "\x7f"), "control and stray bytes: nothing");

    // ---- macOS: a quiet read
    Check(MacQuietRead(false, 0), "macOS before 15.4: reads without asking");
    Check(!MacQuietRead(true, 0), "macOS 15.4+, default: the first read would ask: not read");
    Check(!MacQuietRead(true, 1), "macOS 15.4+, ask: not read");
    Check(MacQuietRead(true, 2), "macOS 15.4+, always allow: read");
    Check(!MacQuietRead(true, 3), "macOS 15.4+, always deny: not read");
    Check(!MacQuietRead(true, 7), "macOS 15.4+, an unknown value: not read");

    HeldEnter();
    printf("join_offer_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
