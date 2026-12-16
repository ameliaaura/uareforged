// The title's keys question (src/keys_ask.h, src/keys_answer.h) and the title's own boxes (src/title_boxes.h):
// who is asked (from the profile itself), what the box lists and that every row fits the measured width, the answer
// kept in a file no older writer touches, nothing recorded when the profile could not be saved, Send Feedback and
// the attract demo never over a question, and the order of the boxes. No game data, no SDL:
//   c++ -std=c++14 -Wall -Isrc tests/keys_ask_test.cpp src/key_layout.cpp src/newcomer_logic.cpp -o /tmp/kat && /tmp/kat
#include "keys_ask.h"
#include "keys_answer.h"
#include "newcomer_logic.h"
#include "title_boxes.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace KeyLayout;

static int checks = 0, failures = 0;

#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static void Set(std::vector<Binding> &b, int type, int slot, const std::string &key, bool neg = false)
{
    for (Binding &x : b)
        if ( x.type == type && x.slot == slot )
            (type == BIND_SLIDER && neg ? x.neg : x.pos) = key;
}

// the profile's keys as the engine has them: the factory keys, hotkeys 28 / 29 have no slot, Send Feedback on F12
static std::vector<Binding> ProfileKeys()
{
    std::vector<Binding> k;
    for (const Binding &b : Factory1998())
        if ( !(b.type == BIND_HOTKEY && b.pos.empty()) )
            k.push_back(b);
    k.push_back({BIND_HOTKEY, 47, "", "f12"});
    return k;
}

static std::string Name(const std::string &k)
{
    if ( k == "num0" ) return "Num 0";
    if ( k == "ctrl" ) return "Ctrl";
    std::string u = k;
    for (char &c : u)
        c = (char)toupper((unsigned char)c);
    return u;
}

static std::string NameAzerty(const std::string &k)
{
    if ( k == "w" ) return "Z";
    if ( k == "a" ) return "Q";
    if ( k == "q" ) return "A";
    if ( k == "z" ) return "W";
    return Name(k);
}

static std::string Title(int type, int slot)
{
    if ( type == BIND_HOTKEY && slot == 9 ) return "Squadron Manager On/Off";
    if ( type == BIND_HOTKEY && slot == 3 ) return "Add Vehicle to Current Squad";
    if ( type == BIND_SLIDER && slot == 2 ) return "Aircraft Decelerate/Accelerate";
    if ( type == BIND_SLIDER && slot == 5 ) return "Ground Unit Gun Down/Up";
    if ( type == BIND_BUTTON && slot == 3 ) return "Brake/Auto-Level Helicopter";
    return "?";
}

static KeysAsk::Facts NewPlayer()
{
    KeysAsk::Facts f;
    f.keys = ProfileKeys();
    return f;
}

static KeysAsk::Texts English()
{
    KeysAsk::Texts t;
    t.shortModern = "MODERN: %s drive and fly; some 1998 keys move. Full list: Input > KEYS.";
    t.title = "Which keys do you want to play with?";
    t.line1998 = "1998: the arrow keys drive and fly.";
    t.lineModern = "MODERN: %s drive and fly. These keys move:";
    t.item = "%s: %s (was %s)";
    t.later = "Change it any time: Input > KEYS.";
    return t;
}

static bool AllMovesShown(const KeysAsk::Layout &l, const std::vector<KeysAsk::Move> &m)
{
    std::string all;
    for (const std::string &r : l.rows)
        all += r + " ";
    for (const KeysAsk::Move &x : m)
        if ( all.find(x.action.substr(0, 8)) == std::string::npos || all.find("(was " + x.was + ")") == std::string::npos )
            return false;
    return true;
}

int main()
{
    // ---- 1. who is asked: from the profile itself
    {
        CHECK(KeysAsk::Due(NewPlayer()));                    // the downloaded game's own profile: no progress, factory keys

        KeysAsk::Facts f = NewPlayer();
        f.hasProgress = true;                                // a played profile (also on the launcher's first setup)
        CHECK(!KeysAsk::Due(f));
        CHECK(std::string(KeysAsk::WhyNot(f)) == "progress in the profile");
        f = NewPlayer();
        f.otherProfileProgress = true;                       // a new profile next to played ones
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.answer = KeysAnswer::IMPORTED;                     // came in through Import saves, even with no progress
        CHECK(!KeysAsk::Due(f));
        CHECK(std::string(KeysAsk::WhyNot(f)) == "imported profile");
        f = NewPlayer();
        f.answer = KeysAnswer::KEPT_1998;
        CHECK(!KeysAsk::Due(f));
        f.answer = KeysAnswer::MODERN;
        CHECK(!KeysAsk::Due(f));

        // keys of the player's own, any of them
        f = NewPlayer();
        Set(f.keys, BIND_HOTKEY, 47, "k");                   // Send Feedback on K
        CHECK(!KeysAsk::Due(f));
        CHECK(std::string(KeysAsk::WhyNot(f)) == "keys of the player's own");
        f = NewPlayer();
        Set(f.keys, BIND_HOTKEY, 47, "");                    // Send Feedback unbound
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.keys.pop_back();                                   // no Send Feedback slot at all (an older profile): default
        CHECK(KeysAsk::Due(f));
        f = NewPlayer();
        Set(f.keys, BIND_HOTKEY, 25, "k");
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        Set(f.keys, BIND_SLIDER, 1, "w", true);
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.keys = Factory(LAYOUT_WASD);
        f.keys.push_back({BIND_HOTKEY, 47, "", "f12"});
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.keys.push_back({BIND_HOTKEY, 53, "", "k"});        // a key on an action nothing knows a default for
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.keys.push_back({BIND_HOTKEY, 53, "", ""});         // ... without a key: still untouched
        CHECK(KeysAsk::Due(f));
        f = NewPlayer();                                     // the ally's keys at their defaults: untouched
        f.keys.push_back({BIND_HOTKEY, 48, "", "6"});
        f.keys.push_back({BIND_HOTKEY, 49, "", "7"});
        f.keys.push_back({BIND_HOTKEY, 50, "", "8"});
        f.keys.push_back({BIND_HOTKEY, 51, "", "t"});
        f.keys.push_back({BIND_HOTKEY, 52, "", "9"});        // ... and the co-op ping's
        CHECK(KeysAsk::Due(f));
        Set(f.keys, BIND_HOTKEY, 49, "k");                   // the player's own key for one of them: not asked
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.keys.erase(f.keys.begin());                        // a factory key missing
        CHECK(!KeysAsk::Due(f));

        for (const char *off : {"0", "off", "no"})
        {
            f = NewPlayer();
            f.env = off;
            CHECK(!KeysAsk::Due(f));
        }
        f = NewPlayer();
        f.training1Won = true;
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.desktop = false;
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.netGame = true;
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.scripted = true;
        CHECK(!KeysAsk::Due(f));
    }

    // ---- 1c. "pending": found new once, asked until answered whatever progress came since
    {
        CHECK(KeysAnswer::Parse("keys = pending\n") == KeysAnswer::PENDING);
        CHECK(KeysAnswer::Parse(KeysAnswer::Serialize(KeysAnswer::PENDING)) == KeysAnswer::PENDING);
        CHECK(!KeysAnswer::IsAnswer(KeysAnswer::PENDING) && !KeysAnswer::IsAnswer(KeysAnswer::NONE));
        CHECK(KeysAnswer::IsAnswer(KeysAnswer::KEPT_1998) && KeysAnswer::IsAnswer(KeysAnswer::MODERN) &&
              KeysAnswer::IsAnswer(KeysAnswer::IMPORTED));
        KeysAsk::Facts f = NewPlayer();
        CHECK(KeysAsk::MarkPending(f));                    // the first time it is found due: recorded
        f.answer = KeysAnswer::PENDING;
        CHECK(!KeysAsk::MarkPending(f));                   // never written twice
        f.hasProgress = true;                              // Training 1 started before the benchmark: 25.rst
        CHECK(KeysAsk::Due(f));
        f.otherProfileProgress = true;
        f.training1Won = true;
        CHECK(KeysAsk::Due(f));
        Set(f.keys, BIND_HOTKEY, 25, "k");                 // keys of the player's own meanwhile: not asked
        CHECK(!KeysAsk::Due(f));
        f = NewPlayer();
        f.answer = KeysAnswer::PENDING;
        f.env = "0";
        CHECK(!KeysAsk::Due(f));                           // the switch still wins
        f = NewPlayer();
        f.hasProgress = true;                              // no marker and progress: a returning player, never marked
        CHECK(!KeysAsk::MarkPending(f) && !KeysAsk::Due(f));
        f = NewPlayer();
        f.answer = KeysAnswer::KEPT_1998;                  // an answer replaces the marker: never again
        CHECK(!KeysAsk::MarkPending(f) && !KeysAsk::Due(f));
    }

    // ---- 1b. progress from mission saves: the first-start benchmark's own restart file is not a player's progress
    {
        CHECK(!KeysAsk::SavesAreProgress({}, 75));
        CHECK(!KeysAsk::SavesAreProgress({"user.txt", "tips.txt", "resfit.txt", "callsign.def", "tod.def", "75.rst"}, 75));
        CHECK(KeysAsk::SavesAreProgress({"25.rst"}, 75));
        CHECK(KeysAsk::SavesAreProgress({"75.RST", "0.sgm"}, 75));
        CHECK(KeysAsk::SavesAreProgress({"1.fin"}, 75));
        CHECK(KeysAsk::SavesAreProgress({"75.rst"}, 0));          // no benchmark level known: counted
        CHECK(KeysAsk::SavesAreProgress({"x75.rst"}, 75));
        CHECK(!KeysAsk::SavesAreProgress({"0.sgm.tmp1234"}, 75)); // an interrupted write is not a save
    }

    // ---- 2. a failed profile save records nothing: the next start asks again with the 1998 keys still on disk
    {
        CHECK(KeysAsk::RecordAnswer(false, true));
        CHECK(KeysAsk::RecordAnswer(false, false));          // 1998: nothing to save
        CHECK(KeysAsk::RecordAnswer(true, true));
        CHECK(!KeysAsk::RecordAnswer(true, false));
        // the next start after MODERN with a failed save: keys on disk 1998, no answer -> asked again
        KeysAsk::Facts next = NewPlayer();
        next.answer = KeysAsk::RecordAnswer(true, false) ? KeysAnswer::MODERN : KeysAnswer::NONE;
        CHECK(KeysAsk::Due(next));
        // ... with the save done: WASD on disk and the answer -> never again
        next.keys = Factory(LAYOUT_WASD);
        next.answer = KeysAsk::RecordAnswer(true, true) ? KeysAnswer::MODERN : KeysAnswer::NONE;
        CHECK(!KeysAsk::Due(next));
    }

    // ---- 3. the answer lives in keysask.txt, which no other writer touches
    {
        CHECK(KeysAnswer::Parse(KeysAnswer::Serialize(KeysAnswer::KEPT_1998)) == KeysAnswer::KEPT_1998);
        CHECK(KeysAnswer::Parse(KeysAnswer::Serialize(KeysAnswer::MODERN)) == KeysAnswer::MODERN);
        CHECK(KeysAnswer::Parse(KeysAnswer::Serialize(KeysAnswer::IMPORTED)) == KeysAnswer::IMPORTED);
        CHECK(KeysAnswer::Parse("") == KeysAnswer::NONE);
        CHECK(KeysAnswer::Parse("keys = banana\n") == KeysAnswer::NONE);
        CHECK(KeysAnswer::Parse("  KEYS=1998   ; note\r\n") == KeysAnswer::KEPT_1998);
        // an older build's beginner-tips writer rewrites tips.txt with only what it knows (its Serialize): that is
        // not where the answer is, so Reset tips / NO THANKS there cannot make the question come back
        NewcomerLogic::Store st;
        st.present = true;
        st.titleDismissed = true;
        const std::string tipsByOlderBuild = NewcomerLogic::Serialize(st);
        CHECK(tipsByOlderBuild.find("keys") == std::string::npos);
        KeysAsk::Facts f = NewPlayer();
        f.answer = KeysAnswer::Parse(KeysAnswer::Serialize(KeysAnswer::KEPT_1998)); // keysask.txt, untouched
        CHECK(!KeysAsk::Due(f));
        CHECK(std::string(KeysAnswer::kFile) == "keysask.txt");
    }

    // ---- 4 / 5. Send Feedback and the attract demo never over a question (every box of the shell)
    {
        for (int box : {7, 8, 9, 21, 22, 23, 24, 31, 32})
        {
            CHECK(!TitleBoxes::FeedbackMayOpen(false, box));
            CHECK(TitleBoxes::DemoHeld(box, false));
        }
        CHECK(TitleBoxes::FeedbackMayOpen(false, 0));
        CHECK(TitleBoxes::FeedbackMayOpen(true, 0));
        CHECK(TitleBoxes::FeedbackMayOpen(true, 32));        // in a mission the shell's box state does not matter
        CHECK(!TitleBoxes::DemoHeld(0, false));
        CHECK(TitleBoxes::DemoHeld(0, true));
        TitleBoxes::State s;
        s.onTitle = true;
        s.titleFrames = 60;
        s.feedbackOpen = true;
        s.lookDue = true;
        CHECK(TitleBoxes::Next(s) == TitleBoxes::BOX_NONE);  // nothing opens over Send Feedback
        s.feedbackOpen = false;
        CHECK(TitleBoxes::Next(s) == TitleBoxes::BOX_LOOK);
    }

    // ---- MODERN is exactly the Input page's WASD switch, with no question in the way
    {
        const Plan p = PlanSwitch(ProfileKeys(), LAYOUT_WASD);
        CHECK(p.conflicts.empty());
        CHECK(p.changes.size() == 13);
        std::vector<Binding> b = ProfileKeys();
        ApplyPlan(b, p, {});
        CHECK(Detect(b) == LAYOUT_WASD);
    }

    // ---- the list, from the tables
    {
        const std::vector<KeysAsk::Move> m = KeysAsk::Moves(ProfileKeys(), Name, Title);
        CHECK(KeysAsk::DriveKeys(Name) == "W A S D");
        CHECK(m.size() == 5);
        if ( m.size() == 5 )
        {
            CHECK(m[0].was == "S" && m[0].now == "Q");
            CHECK(m[1].was == "A" && m[1].now == "E");
            CHECK(m[2].was == "Z/A" && m[2].now == "S/W");
            CHECK(m[3].was == "Z/A" && m[3].now == "F/R");
            CHECK(m[4].was == "Num 0" && m[4].now == "Ctrl");
        }
        for (const Half &h : Halves())
        {
            if ( KeysAsk::DrivingSlider(h.type, h.slot) )
                continue;
            bool listed = false;
            for (const KeysAsk::Move &x : m)
                listed = listed || (x.type == h.type && x.slot == h.slot);
            CHECK(listed);
        }
        CHECK(KeysAsk::DriveKeys(NameAzerty) == "Z Q S D");
        // the Input page's KEYS confirmation names the same keys (an AZERTY player is not told W A S D)
        const std::string ask = "Use the WASD keys (W A S D drive and fly)?";
        CHECK(KeysAsk::WithDriveKeys(ask, KeysAsk::DriveKeys(NameAzerty)) == "Use the WASD keys (Z Q S D drive and fly)?");
        CHECK(KeysAsk::WithDriveKeys(ask, KeysAsk::DriveKeys(Name)) == ask);
        CHECK(KeysAsk::WithDriveKeys("Utiliser les commandes modernes (W A S D pour conduire et piloter) ?", "Z Q S D") ==
              "Utiliser les commandes modernes (Z Q S D pour conduire et piloter) ?");
        CHECK(KeysAsk::WithDriveKeys("a fan text without the keys", "Z Q S D") == "a fan text without the keys");
        CHECK(KeysAsk::WithDriveKeys(ask, "") == ask);
    }

    // ---- 6. every row fits the measured width; every move is always shown
    {
        const KeysAsk::Texts t = English();
        const std::vector<KeysAsk::Move> m = KeysAsk::Moves(ProfileKeys(), Name, Title);
        auto px8 = [](const std::string &s) { return (int)s.size() * 8; };
        auto px9 = [](const std::string &s) { return (int)s.size() * 9; };
        // English at 640 x 480: nine rows, nothing wrapped, the 1998 box's own row and button positions
        KeysAsk::Layout l = KeysAsk::Rows(t, "W A S D", m, px9, 430, KeysAsk::kMaxRows);
        CHECK(l.fits && !l.wrapped && !l.dropped1998 && l.rows.size() == 9);
        CHECK(AllMovesShown(l, m));
        CHECK(KeysAsk::RowY(7) == 0.4375f && KeysAsk::RowY(8) == 0.46875f && KeysAsk::ButtonY(9) == 0.53125f);
        CHECK(KeysAsk::PanelBottom(KeysAsk::kMaxRows) < 0.95f && KeysAsk::PanelTop() > 0.15f);
        // a translation's title far wider than the box (752 px): split over rows, never cut; every move still there
        KeysAsk::Texts wide = t;
        wide.title = std::string(94, 'x').replace(40, 1, " ").replace(80, 1, " ");   // 94 chars = 752 px at 8 px
        l = KeysAsk::Rows(wide, "W A S D", m, px8, 444, KeysAsk::kMaxRows);
        CHECK(l.fits && l.wrapped && AllMovesShown(l, m));
        for (const std::string &r : l.rows)
            CHECK(px8(r) <= 444);
        // every text about 1.7 times as long: still every move, every row inside the box
        KeysAsk::Texts lng;
        lng.title = "Mit welchen Tasten moechtest du spielen? Bitte waehle jetzt.";
        lng.line1998 = "1998: Die Pfeiltasten steuern Fahrzeuge und Flugzeuge wie im Original.";
        lng.lineModern = "MODERN: %s steuern Fahrzeuge und Flugzeuge. Diese Tasten aendern sich:";
        lng.item = "%s: jetzt %s (vorher %s)";
        lng.later = "Du kannst es jederzeit aendern: Eingabe > TASTEN.";
        lng.shortModern = "MODERN: %s steuern; einige Tasten wandern. Alles: Eingabe > TASTEN.";
        std::vector<KeysAsk::Move> lm = m;
        for (KeysAsk::Move &x : lm)
            x.action += " (Tastenbelegung)";
        l = KeysAsk::Rows(lng, "W A S D", lm, px9, 430, KeysAsk::kMaxRows);
        CHECK(l.fits && l.rows.size() <= KeysAsk::kMaxRows);
        for (const std::string &r : l.rows)
            CHECK(px9(r) <= 430);
        std::string all;
        for (const std::string &r : l.rows)
            all += r + " ";
        for (const KeysAsk::Move &x : lm)
            CHECK(all.find("(vorher " + x.was + ")") != std::string::npos);
        // too many rows: the "1998: ..." row goes first (the button says it), the moves stay
        l = KeysAsk::Rows(t, "W A S D", m, px9, 430, 8);
        CHECK(l.fits && l.dropped1998 && l.rows.size() == 8 && AllMovesShown(l, m));
        // too long for the screen (29 rows at 444 px, 8 px a character): the short form, buttons on the screen
        KeysAsk::Texts huge = t;
        const std::string more = " and some more words to make this text far too long for one row of the box";
        huge.title += more + more;
        huge.line1998 += more + more;
        huge.lineModern += more + more;
        huge.item += more + more;
        huge.later += more;
        {
            // the full list would need about 29 rows
            size_t full = 0;
            for (const std::string &s0 : {huge.title, huge.line1998, KeysAsk::Fill(huge.lineModern, "W A S D"), huge.later})
                full += TextWrap::WrapLines(s0, px8, 444, 99).size();
            for (const KeysAsk::Move &x : m)
                full += TextWrap::WrapLines(KeysAsk::Fill(huge.item, x.action, x.now, x.was), px8, 444, 99).size();
            CHECK(full >= 29);
        }
        l = KeysAsk::Rows(huge, "W A S D", m, px8, 444, KeysAsk::kMaxRows);
        CHECK(l.compact && l.fits);
        CHECK(l.rows.size() <= KeysAsk::kMaxRows);
        CHECK(KeysAsk::PanelBottom(l.rows.size()) < 1.0f && KeysAsk::ButtonY(l.rows.size()) + 0.04f < 1.0f);
        for (const std::string &r : l.rows)
            CHECK(px8(r) <= 444);
        bool hasShort = false;
        for (const std::string &r : l.rows)
            hasShort = hasShort || r.find("Full list") != std::string::npos || r.find("some 1998 keys move") != std::string::npos;
        CHECK(hasShort);
        // one long unspaced word (a no-space script): the short form, the buttons still on the screen
        KeysAsk::Texts bad = t;
        bad.title = std::string(200, 'x');
        bad.item = std::string(120, 'y') + "%s%s%s";
        l = KeysAsk::Rows(bad, "W A S D", m, px9, 430, KeysAsk::kMaxRows);
        CHECK(l.compact && !l.fits);                        // said so (the renderer cuts that one word)
        CHECK(l.rows.size() <= KeysAsk::kMaxRows && KeysAsk::PanelBottom(l.rows.size()) < 1.0f);
        // every possible row count: buttons and panel inside the screen
        for (size_t n = 1; n <= KeysAsk::kMaxRows; n++)
            CHECK(KeysAsk::ButtonY(n) + 0.04f < 1.0f && KeysAsk::PanelBottom(n) <= 0.92f);
    }

    // ---- the order of the title's own boxes
    {
        using namespace TitleBoxes;
        State s;
        s.onTitle = true;
        s.titleFrames = 10;
        s.lookDue = true;
        CHECK(Next(s) == BOX_NONE);
        s.titleFrames = 30;
        CHECK(Next(s) == BOX_LOOK);
        s.boxOpen = true;
        CHECK(Next(s) == BOX_NONE);
        s.boxOpen = false;
        s.lookDue = false;
        s.benchPending = true;
        s.resFitDue = true;
        CHECK(Next(s) == BOX_NONE);              // a keys candidate waits for the benchmark
        s.benchPending = false;
        CHECK(Next(s) == BOX_KEYS);
        s.keysChecked = true;
        CHECK(Next(s) == BOX_RESFIT);
        s.resFitDue = false;
        CHECK(Next(s) == BOX_NEWCOMER);
        s.newcomerChecked = true;
        CHECK(Next(s) == BOX_NONE);
        // a profile that cannot be asked: the resolution question as before, even with the benchmark pending
        State r;
        r.onTitle = true;
        r.titleFrames = 30;
        r.benchPending = true;
        r.resFitDue = true;
        r.keysCandidate = false;
        CHECK(Next(r) == BOX_RESFIT);
        r.appRestart = true;
        CHECK(Next(r) == BOX_NONE);
        // the look choice switched off with the look still unset: the benchmark can never start, the question comes
        State st;
        st.onTitle = true;
        st.titleFrames = 30;
        st.benchPending = true;
        st.benchStuck = true;
        CHECK(Next(st) == BOX_KEYS);
        r = State();
        r.onTitle = true;
        r.restartDue = true;
        r.lookDue = true;
        CHECK(Next(r) == BOX_RESTART);
        r = State();
        r.titleFrames = 60;
        r.lookDue = true;
        CHECK(Next(r) == BOX_NONE);
        // the whole first start in order
        State f;
        f.onTitle = true;
        f.titleFrames = 30;
        f.lookDue = true;
        std::vector<Box> seen;
        bool bench = false;
        for (int frame = 0; frame < 20; frame++)
        {
            const Box b = Next(f);
            if ( b == BOX_NONE )
            {
                if ( bench ) { f.benchPending = false; bench = false; }
                continue;
            }
            seen.push_back(b);
            if ( b == BOX_LOOK ) { f.lookDue = false; f.benchPending = true; bench = true; f.resFitDue = true; }
            if ( b == BOX_KEYS ) f.keysChecked = true;
            if ( b == BOX_RESFIT ) f.resFitDue = false;
            if ( b == BOX_NEWCOMER ) f.newcomerChecked = true;
        }
        CHECK(seen.size() == 4);
        if ( seen.size() == 4 )
            CHECK(seen[0] == BOX_LOOK && seen[1] == BOX_KEYS && seen[2] == BOX_RESFIT && seen[3] == BOX_NEWCOMER);
    }

    {
        using namespace TitleBoxes;
        // a join link (src/join_link.h): its question after the look and the keys, before the resolution question; no
        // training card on that title visit; never while the benchmark runs or a restart comes
        {
            State j;
            j.onTitle = true;
            j.titleFrames = 30;
            j.lookDue = true;
            j.joinLinkPending = true;
            j.resFitDue = true;
            CHECK(Next(j) == BOX_LOOK);
            j.lookDue = false;
            j.benchPending = true;
            CHECK(Next(j) == BOX_NONE);                // the benchmark first (it runs a mission)
            j.benchPending = false;
            CHECK(Next(j) == BOX_KEYS);
            j.keysChecked = true;
            j.appRestart = true;
            CHECK(Next(j) == BOX_NONE);                // the game starts again: asked after the restart
            j.appRestart = false;
            CHECK(Next(j) == BOX_JOINLINK);
            j.joinLinkPending = false;                 // answered (JOIN or BACK): the link is used up
            j.joinLinkVisit = true;
            j.pageOpen = true;                         // JOIN: the Co-op page is up over the title (title mode)
            CHECK(Next(j) == BOX_NONE);                // nothing opens over the page, the size offer waits
            j.restartDue = true;
            CHECK(Next(j) == BOX_NONE);                // ... nor the restart offer
            j.restartDue = false;
            j.pageOpen = false;                        // back on the bare title
            j.titleFrames = 0;
            CHECK(Next(j) == BOX_NONE);                // the boxes wait 30 frames on the bare title
            j.titleFrames = 30;
            CHECK(Next(j) == BOX_RESFIT);
            j.resFitDue = false;
            CHECK(Next(j) == BOX_NONE);                // no training card on this visit
            j.joinLinkVisit = false;                   // the next title visit
            CHECK(Next(j) == BOX_NEWCOMER);
            // a returning player (no first-start questions): the question at once, no Continue needed
            State k;
            k.onTitle = true;
            k.titleFrames = 30;
            k.keysCandidate = false;
            k.joinLinkPending = true;
            CHECK(Next(k) == BOX_JOINLINK);
            k.boxOpen = true;
            CHECK(Next(k) == BOX_NONE);
            k.boxOpen = false;
            k.feedbackOpen = true;
            CHECK(Next(k) == BOX_NONE);
            // the benchmark armed but unable to start (the look choice switched off): the link does not wait for it
            State b;
            b.onTitle = true;
            b.titleFrames = 30;
            b.keysCandidate = false;
            b.joinLinkPending = true;
            b.benchPending = true;
            CHECK(Next(b) == BOX_NONE);                // a benchmark that will run: it comes first
            b.benchStuck = true;
            CHECK(Next(b) == BOX_JOINLINK);
            b.keysCandidate = true;                    // with the keys question still due: keys first, then the link
            CHECK(Next(b) == BOX_KEYS);
            b.keysChecked = true;
            CHECK(Next(b) == BOX_JOINLINK);
        }
    }

    std::printf("keys_ask_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
