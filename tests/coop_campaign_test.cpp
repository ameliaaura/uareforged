// The CO-OP CAMPAIGN rules (src/coop_campaign.h): what a mission's end does to each profile, the missions a host may
// offer, the next mission after a win, the "played together" file, the typed fields. No SDL.
//   c++ -std=c++14 -Wall -Isrc tests/coop_campaign_test.cpp -o coop_campaign_test
#include "coop_campaign.h"

#include <cstdio>
#include <string>

namespace CC = CoopCampaign;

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

static void EndRules()
{
    // only the host's win changes a profile: progress, the mark, the score; nothing goes back to before the mission
    const CC::EndRule hw = CC::EndFor(CC::ROLE_HOST, CC::OUT_WON);
    Check(hw.saveProgress && hw.markTogether && hw.countScore && !hw.restorePreMission, "host win: kept, marked, counted");
    const CC::Outcome others[] = {CC::OUT_NONE, CC::OUT_LOST, CC::OUT_LEFT, CC::OUT_HOST_LEFT, CC::OUT_HOST_ENDED, CC::OUT_RESTART,
                                  CC::OUT_RETURNED};
    for ( CC::Outcome o : others )
    {
        const CC::EndRule h = CC::EndFor(CC::ROLE_HOST, o);
        Check(!h.saveProgress && !h.markTogether && !h.countScore && h.restorePreMission,
              "host outcome " + std::to_string((int)o) + ": nothing saved, the pre-mission state back");
    }
    const CC::Outcome all[] = {CC::OUT_NONE, CC::OUT_WON, CC::OUT_LOST, CC::OUT_LEFT, CC::OUT_HOST_LEFT, CC::OUT_HOST_ENDED,
                               CC::OUT_RESTART, CC::OUT_RETURNED};
    for ( CC::Outcome o : all )
    {
        const CC::EndRule g = CC::EndFor(CC::ROLE_GUEST, o);
        Check(!g.saveProgress && !g.markTogether && !g.countScore && g.restorePreMission,
              "guest outcome " + std::to_string((int)o) + ": the guest's campaign never changes");
        const CC::EndRule n = CC::EndFor(CC::ROLE_NONE, o);
        Check(!n.saveProgress && !n.markTogether, "no role: nothing");
    }
    Check(!CC::GuestMayComplete(), "a guest never completes a mission of its own");
    // after the mission the guest rejoins the host's lobby after a win, a loss or the host's Exit Mission
    Check(CC::GuestRejoins(CC::OUT_WON) && CC::GuestRejoins(CC::OUT_LOST) && CC::GuestRejoins(CC::OUT_HOST_ENDED),
          "won, lost, ended by the host: the guest rejoins");
    Check(!CC::GuestRejoins(CC::OUT_HOST_LEFT) && !CC::GuestRejoins(CC::OUT_LEFT) && !CC::GuestRejoins(CC::OUT_NONE),
          "the host left the game, or this player left: back to the title");
    Check(CC::GuestRejoins(CC::OUT_RESTART) && CC::GuestRejoins(CC::OUT_RETURNED), "restart, return to the lobby: the guest stays");
}

static void Missions()
{
    // ids 0..7: 0 unused, 1 open, 2 completed, 3 closed, 4 network map, 5 open without files, 6 open, 7 none
    const std::vector<int> st = {2, 2, 3, 1, 4, 2, 2, 0};
    const std::vector<bool> has = {true, true, true, true, true, false, true, true};
    const std::vector<int> open = CC::OpenMissions(st, has);
    Check(open == std::vector<int>({1, 2, 6}), "open missions: open or completed, with files, never id 0");
    Check(CC::OpenMissions({}, {}).empty(), "no regions: no missions");
    Check(CC::OpenMissions(st, std::vector<bool>(3, true)) == std::vector<int>({1, 2}), "status and files of different length");

    // next after a win: the first mission the gate opened that is offered and not completed
    Check(CC::NextMission(open, {3, 6}, st, 1) == 6, "the win opened 6 (3 is still closed)");
    Check(CC::NextMission(open, {2}, st, 1) == 1, "the gate leads only to a completed mission: the same mission");
    Check(CC::NextMission(open, {}, st, 2) == 2, "no gate list: the same mission");
    Check(CC::NextMission(open, {}, st, 9) == 1, "the mission is not offered: the first offered one");
    Check(CC::NextMission({}, {1}, st, 1) == 0, "nothing offered: none");
    Check(CC::NextMission(open, {-1, 99}, st, 6) == 6, "bad gate ids are ignored");
}

static void Together()
{
    std::set<int> s = CC::ParseTogether("; a comment\ntogether 12\ntogether 3\nother 4\ntogether 0\ntogether 300\ntogether x\n");
    Check(s == std::set<int>({3, 12}), "parse: valid lines only");
    Check(CC::ParseTogether("").empty(), "parse: empty file");
    Check(CC::ParseTogether(CC::FormatTogether({1, 25, 255})) == std::set<int>({1, 25, 255}), "format then parse");
    Check(CC::FormatTogether({}).find("together") == std::string::npos, "nothing marked: no lines");
    Check(CC::ParseTogether("together 7\r\ntogether 8\r\n") == std::set<int>({7, 8}), "Windows line ends");
}

static void Fields()
{
    Check(CC::AddressOk("127.0.0.1") && CC::AddressOk("host-2.lan") && CC::AddressOk("10.0.0.5:61234"), "addresses");
    Check(!CC::AddressOk("") && !CC::AddressOk("a b") && !CC::AddressOk("x;y") && !CC::AddressOk(std::string(64, 'a')),
          "bad addresses");
    Check(CC::SavedName("Raven 7\r\n") == "Raven 7" && CC::SavedName("Pilot") == "Pilot", "local name file on both platforms");
    Check(CC::SavedName("One\nTwo\n").empty() && CC::SavedName(" lead").empty() && CC::SavedName("A|B").empty() &&
          CC::SavedName(std::string(21, 'x')).empty(), "bad local name ignored");
    CC::NameEditor editor;
    editor.Begin("Pilot");
    editor.Type(" |");
    Check(editor.selected && editor.text == "Pilot", "invalid input does not erase the highlighted name");
    editor.Type("Raven 8\b7");
    Check(!editor.selected && editor.text == "Raven 7", "type over the name, then edit the end");
    editor.Begin("Pilot");
    editor.Type("\b");
    Check(editor.text.empty() && !CC::CallsignOk(editor.text), "backspace clears selection, blank cannot be saved");
    editor.Type("12345678901234567890X");
    Check(editor.text == "12345678901234567890", "name field respects the network limit");
    Check(CC::CallsignOk("ALPHA") && CC::CallsignOk("Raven 7"), "callsigns");
    Check(!CC::CallsignOk("") && !CC::CallsignOk(" lead") && !CC::CallsignOk("a|b") && !CC::CallsignOk(std::string(21, 'a')),
          "bad callsigns");
    Check(CC::TypeInto("ab", 'c', 5) == "abc", "type");
    Check(CC::TypeInto("abcde", 'f', 5) == "abcde", "type: full");
    Check(CC::TypeInto("ab", '\b', 5) == "a" && CC::TypeInto("", '\b', 5).empty(), "backspace");
    Check(CC::TypeInto("ab", '\n', 5) == "ab", "control characters are not typed");
    // a slow frame's run of characters (an invite code typed faster than the game draws, or by a typing tool in one go)
    {
        auto codeOk = [](const std::string &t) { return t.find(' ') == std::string::npos; };
        const std::string code = "VZ00-003V-ZX04-HMAS-W94H";
        Check(CC::TypeRun("", code, 40, codeOk) == code, "a whole code in one frame: every character kept, in order");
        Check(CC::TypeRun("VZ00", "-003V", 40, codeOk) == "VZ00-003V", "a run goes on from the field");
        Check(CC::TypeRun("", "AB CD", 40, codeOk) == "ABCD", "a character the field refuses is skipped, the rest kept");
        Check(CC::TypeRun("abc", "\b\b", 40, codeOk) == "a", "backspaces in a run");
        Check(CC::TypeRun("VZ0", "0\b", 40, codeOk) == "VZ0", "a frame with a character and a Backspace (the page puts the Backspace last): the character is taken back, nothing before it lost");
        Check(CC::TypeRun("", code, 6, codeOk) == "VZ00-0", "the field's length bound holds");
    }
    std::string h;
    Check(CC::AddressHost("10.0.0.5", 61234, &h) && h == "10.0.0.5", "address without a port");
    Check(CC::AddressHost("10.0.0.5:61234", 61234, &h) && h == "10.0.0.5", "address with the game's port");
    Check(!CC::AddressHost("10.0.0.5:1234", 61234, &h), "another port is refused");
    Check(!CC::AddressHost(":61234", 61234, &h) && !CC::AddressHost("a:", 61234, &h) && !CC::AddressHost("a:6123x", 61234, &h) &&
          !CC::AddressHost("a:9999999", 61234, &h) && !CC::AddressHost("", 61234, &h), "bad host:port forms");
}

static void Briefing()
{
    Check(CC::TogetherReplaceAllowed(false, false, false), "no file: replaced");
    Check(CC::TogetherReplaceAllowed(true, true, true), "read to its end: replaced");
    Check(!CC::TogetherReplaceAllowed(true, false, false), "not opened: kept");
    Check(!CC::TogetherReplaceAllowed(true, true, false), "a read error before the end: kept");

    CC::GoGuest ok;
    ok.ready = true; ok.acked = true; ok.ackBriefing = 7; ok.ackMission = 21;
    CC::GoState g;
    g.others = 1; g.sameConnection = true; g.guests = {ok};
    g.briefing = 7; g.mission = 21; g.dataConfirmed = true;
    Check(CC::GoCheck(g) == CC::GO_OK, "GO: everything in step (one guest, as with two players)");
    CC::GoState b = g; b.blocked = true;
    Check(CC::GoCheck(b) == CC::GO_BLOCKED, "GO: a failed put-back blocks it");
    b = g; b.others = 0; b.guests.clear();
    Check(CC::GoCheck(b) == CC::GO_NO_GUEST, "GO: the guest left");
    b = g; b.sameConnection = false;
    Check(CC::GoCheck(b) == CC::GO_NO_GUEST, "GO: another connection");
    b = g; b.others = 2;
    Check(CC::GoCheck(b) == CC::GO_NO_GUEST, "GO: a guest count that does not match the guests checked");
    b = g; b.guests[0].ready = false;
    Check(CC::GoCheck(b) == CC::GO_NOT_READY && b.holder == 0, "GO: not ready");
    b = g; b.guests[0].ackBriefing = 6;
    Check(CC::GoCheck(b) == CC::GO_NOT_SHOWN, "GO: an acknowledgement of an earlier briefing of the same mission");
    b = g; b.guests[0].acked = false;
    Check(CC::GoCheck(b) == CC::GO_NOT_SHOWN, "GO: no acknowledgement yet");
    b = g; b.guests[0].ackMission = 22;
    Check(CC::GoCheck(b) == CC::GO_NOT_SHOWN, "GO: another mission's briefing");
    b = g; b.briefing = 0; b.guests[0].ackBriefing = 0;
    Check(CC::GoCheck(b) == CC::GO_NOT_SHOWN, "GO: no briefing shown");
    b = g; b.mission = 21 + 256;
    Check(CC::GoCheck(b) == CC::GO_OK, "GO: the mission compared on its low byte (as sent)");
    b = g; b.dataConfirmed = false;
    Check(CC::GoCheck(b) == CC::GO_DATA, "GO: data not confirmed");
    // three and four players
    CC::GoState f = g;
    f.others = 3; f.guests = {ok, ok, ok};
    Check(CC::GoCheck(f) == CC::GO_OK, "GO: three guests in step (four players)");
    b = f; b.guests[2].ready = false;
    Check(CC::GoCheck(b) == CC::GO_NOT_READY && b.holder == 2, "GO: the third guest is not ready: it holds GO");
    b = f; b.guests[1].ackBriefing = 6;
    Check(CC::GoCheck(b) == CC::GO_NOT_SHOWN && b.holder == 1, "GO: one guest shows an older briefing");
    b = f; b.others = 2; b.guests.pop_back(); b.sameConnection = false;
    Check(CC::GoCheck(b) == CC::GO_NO_GUEST, "GO: a guest left after the briefing opened (the set changed)");
    b = f; b.others = 4; b.guests.push_back(ok);
    Check(CC::GoCheck(b) == CC::GO_NO_GUEST, "GO: never more than three guests");
    b = g; b.others = 2; b.guests = {ok, ok};
    Check(CC::GoCheck(b) == CC::GO_OK, "GO: two guests in step (three players)");
    // GO against the transport's members this moment
    {
        const std::set<uint64_t> checked = {0xB0, 0xC0};
        CC::GoMembers m = CC::CompareMembers(checked, {0xA0, 0xB0, 0xC0}, 0xA0);
        Check(m.Startable() && m.extra.empty(), "GO: exactly the checked guests (and the host itself): start");
        m = CC::CompareMembers(checked, {0xA0, 0xB0, 0xC0, 0xD0}, 0xA0);
        Check(m.Startable() && m.extra.size() == 1 && m.extra[0] == 0xD0, "GO: a connection whose join is still queued: refused before the start");
        m = CC::CompareMembers(checked, {0xA0, 0xB0}, 0xA0);
        Check(!m.Startable() && m.missing.size() == 1 && m.missing[0] == 0xC0, "GO: a checked guest gone: no start");
        m = CC::CompareMembers(checked, {0xA0, 0xB0, 0, 0xC0}, 0xA0);
        Check(m.Startable() && m.extra.empty(), "GO: an empty id names nobody");
    }
    // revisions
    {
        Check(CC::TakeSelection(1, 0) && CC::TakeSelection(3, 2) && !CC::TakeSelection(2, 3) && !CC::TakeSelection(3, 3),
              "a selection is taken only when newer: an older one arriving late, or a repeat, changes nothing");
        Check(CC::TakeSelection(1, 0xFFFFFFFFu), "selection revisions wrap");
        CC::ReadyNote n = CC::ReadRule(5, 5, 2, 1, true, 7, 7, 21, 21);
        Check(n.apply && n.ready && n.ack, "READY with the briefing shown, current selection: ready and acknowledged");
        n = CC::ReadRule(5, 5, 1, 2, true, 7, 7, 21, 21);
        Check(!n.apply, "an older READY (an acknowledgement arriving after READY-off): changes nothing");
        n = CC::ReadRule(4, 5, 3, 2, true, 7, 7, 21, 21);
        Check(n.apply && !n.ready && !n.ack, "READY for an older selection: not ready for this one");
        n = CC::ReadRule(5, 5, 3, 2, true, 6, 7, 21, 21);
        Check(n.apply && n.ready && !n.ack, "an acknowledgement of an older briefing: ready, but not acknowledged");
        n = CC::ReadRule(5, 5, 3, 2, true, 7, 7, 22, 21);
        Check(n.apply && !n.ack, "an acknowledgement of another mission's briefing: not acknowledged");
        n = CC::ReadRule(5, 5, 4, 3, false, 7, 7, 21, 21);
        Check(n.apply && !n.ready && !n.ack, "READY off: not ready, no acknowledgement");
    }
    Check(CC::NextBriefingId(0) == 1 && CC::NextBriefingId(7) == 8 && CC::NextBriefingId(255) == 1, "briefing ids never 0");
}

// a won mission saved into an existing profile of another campaign keeps that profile's own settings blocks
static void OwnSettings()
{
    const std::string existing = "new_user\n    playerstatus = 1_0\nend\n\nnew_input\n    joystick = no\nend\n\nnew_video\n    fxnumber = 7\n"
                                 "end\n\nbegin_levelstatus 7\n    status = 2\nend\n\nnew_sound\n    volume = 3\nend\n\nnew_shell\n    language = x\n"
                                 "end\n\nmodify_vehicle 1\n    shield = 5\nend\n";
    const std::string campaign = "new_user\n    playerstatus = 1_9\nend\n\nbegin_levelstatus 7\n    status = 3\nend\n";
    const std::string out = CC::KeepOwnSettings(campaign, existing);
    Check(out.compare(0, campaign.size(), campaign) == 0, "the campaign state is the win's");
    Check(out.find("joystick = no") != std::string::npos && out.find("fxnumber = 7") != std::string::npos &&
          out.find("volume = 3") != std::string::npos && out.find("language = x") != std::string::npos, "controls, video, sound, shell kept");
    Check(out.find("status = 2") == std::string::npos && out.find("shield = 5") == std::string::npos &&
          out.find("playerstatus = 1_0") == std::string::npos, "the profile's old campaign state is not kept");
    Check(CC::KeepOwnSettings(campaign, "") == campaign, "no existing profile: the campaign text alone");
    Check(CC::KeepOwnSettings(campaign, "new_video\r\n    x = 1\r\nend\r\n").find("x = 1") != std::string::npos, "CRLF lines");
}

int main()
{
    Briefing();
    EndRules();
    Missions();
    Together();
    Fields();
    OwnSettings();
    printf("coop_campaign_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
