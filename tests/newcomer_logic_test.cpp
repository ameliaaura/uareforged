// The beginner tips' rules (src/newcomer_logic.cpp): the per-profile store, who is a newcomer, the title card,
// which mission gets cards and when each card is due. No SDL, no game data:
//   c++ -std=c++14 -Wall -Isrc tests/newcomer_logic_test.cpp src/newcomer_logic.cpp -o /tmp/nlt && /tmp/nlt
#include "newcomer_logic.h"

#include <cstdio>
#include <string>

using namespace NewcomerLogic;

static int checks = 0, failures = 0;
#define CHECK(cond) do { checks++; if ( !(cond) ) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static Store NewStore()
{
    Store s;
    s.present = true;
    return s;
}

static Facts Player()
{
    Facts f;
    f.desktop = true;
    return f;
}

// the card due at time t (ms) with an otherwise quiet mission
static int DueAt(const Store &s, State st, uint32_t t)
{
    st.now = t;
    return NextCard(s, st);
}

int main()
{
    // ---------------------------------------------------------------- the store: shown once per profile
    {
        CHECK(CARD_COUNT >= 10 && CARD_COUNT <= 14);   // a handful of cards, not a manual
        for (int c = 0; c < CARD_COUNT; c++)
        {
            CHECK(std::string(CardKey(c)).size() > 0);
            CHECK(CardFromKey(CardKey(c)) == c);
            for (int d = c + 1; d < CARD_COUNT; d++)
                CHECK(std::string(CardKey(c)) != CardKey(d));
        }
        CHECK(CardFromKey("nope") == CARD_NONE && std::string(CardKey(CARD_COUNT)).empty() && std::string(CardKey(-1)).empty());

        Store s = NewStore();
        CHECK(!Seen(s, CARD_HOST) && SeenCount(s) == 0);
        CHECK(MarkSeen(&s, CARD_HOST));
        CHECK(!MarkSeen(&s, CARD_HOST));           // a second time is not new
        CHECK(Seen(s, CARD_HOST) && SeenCount(s) == 1);
        CHECK(!MarkSeen(&s, CARD_COUNT) && !MarkSeen(&s, -1));
        MarkSeen(&s, CARD_GATE);
        s.titleDismissed = true;
        s.tipsOn = false;

        // round trip through the file text
        Store r;
        Parse(Serialize(s), &r);
        CHECK(r.present && !r.tipsOn && r.titleDismissed && !r.titleDone);
        CHECK(Seen(r, CARD_HOST) && Seen(r, CARD_GATE) && !Seen(r, CARD_JUMP) && SeenCount(r) == 2);
        CHECK(Serialize(r) == Serialize(s));

        // a hand-edited / older / damaged file: unknown keys and cards ignored, bad values = defaults
        Store h;
        Parse("; comment\nTIPS = Off ; trailing\nseen = jump, nonsense ,gate,,\nfuture = 7\ntitle = done\ngarbage line\n", &h);
        CHECK(!h.tipsOn && h.titleDone && !h.titleDismissed && Seen(h, CARD_JUMP) && Seen(h, CARD_GATE) && SeenCount(h) == 2);
        Store e;
        Parse("", &e);
        CHECK(e.present && e.tipsOn && e.seen == 0 && !e.titleDismissed && !e.titleDone);
        Store b;
        Parse("tips = maybe\ntitle = ???\n", &b);
        CHECK(b.tipsOn && !b.titleDismissed && !b.titleDone);

        // Reset tips: every card again, tips on; the title card stays as it was (Help brings that back)
        Store x = r;
        x.titleDone = true;
        ResetTips(&x);
        CHECK(x.tipsOn && x.seen == 0 && x.titleDismissed && x.titleDone);

        // Options on a returning player's profile (no tips file): the cards, never the title card
        Store ret;
        AdoptFromOptions(&ret);
        ResetTips(&ret);
        CHECK(ret.present && ret.tipsOn && ret.titleDone && !TitleCardDue(ret, Player()) && !HelpBringsBack(ret, Player()));
        CHECK(TipsActive(ret, Player(), kTraining1));
        Store kept = NewStore();
        AdoptFromOptions(&kept);                    // a newcomer's store is left as it is
        CHECK(!kept.titleDone && TitleCardDue(kept, Player()));
    }

    // ---------------------------------------------------------------- who is a newcomer
    {
        Facts f = Player();
        CHECK(NewProfileIsNewcomer(f));
        f.hasProgress = true;                       // won missions / saves in this profile: a returning player
        CHECK(!NewProfileIsNewcomer(f));
        f = Player();
        f.otherProfileProgress = true;              // a returning player's new profile
        CHECK(!NewProfileIsNewcomer(f));
        f = Player();
        f.scripted = true;                          // test harnesses never get it behind their back
        CHECK(!NewProfileIsNewcomer(f));
        f = Player();
        f.desktop = false;                          // VR / the Quest: unchanged
        CHECK(!NewProfileIsNewcomer(f));
        f = Player();
        f.hasProgress = f.otherProfileProgress = true;
        f.newPlayerStart = true;                    // the first start after the setup: the package's profile has progress
        CHECK(NewProfileIsNewcomer(f));
        f.scripted = true;
        CHECK(!NewProfileIsNewcomer(f));
    }

    // ---------------------------------------------------------------- the title card
    {
        const Facts f = Player();
        Store none;                                  // no tips.txt (a returning player's profile): never
        CHECK(!TitleCardDue(none, f));
        Store s = NewStore();
        CHECK(TitleCardDue(s, f));
        Facts won = f;
        won.training1Won = true;                     // its job is done
        CHECK(!TitleCardDue(s, won));
        Store done = s;
        done.titleDone = true;
        CHECK(!TitleCardDue(done, f));
        Store no = s;
        no.titleDismissed = true;                    // NO THANKS: gone ...
        CHECK(!TitleCardDue(no, f));
        CHECK(HelpBringsBack(no, f));                // ... until Help brings it back
        CHECK(!HelpBringsBack(no, won));             // not after Training 1 is won
        CHECK(!HelpBringsBack(s, f));                // nothing to bring back
        CHECK(!HelpBringsBack(none, f));             // a returning player's profile
        Facts vr = f;
        vr.desktop = false;
        CHECK(!TitleCardDue(s, vr));
        Facts net = f;
        net.netGame = true;
        CHECK(!TitleCardDue(s, net));
        Facts script = f;
        script.scripted = true;
        CHECK(!TitleCardDue(s, script));
        // the tips switch is about the cards, not the title card
        Store off = s;
        off.tipsOn = false;
        CHECK(TitleCardDue(off, f));
    }

    // ---------------------------------------------------------------- which missions
    {
        CHECK(TipsLevel(kTraining1) && TipsLevel(kTraining2) && TipsLevel(kTraining3));
        CHECK(kTraining1 == 25 && kTraining2 == 26 && kTraining3 == 1);
        CHECK(TipsLevel(2) && TipsLevel(3));        // the first real missions (Hyde Park's gate)
        CHECK(!TipsLevel(4) && !TipsLevel(20) && !TipsLevel(0) && !TipsLevel(27));
        const Facts f = Player();
        Store s = NewStore();
        CHECK(TipsActive(s, f, 25));
        CHECK(!TipsActive(s, f, 10));
        Store off = s;
        off.tipsOn = false;                          // Options > Beginner tips off: nothing
        CHECK(!TipsActive(off, f, 25));
        Store none;
        CHECK(!TipsActive(none, f, 25));             // a returning player's profile
        Facts net = f;
        net.netGame = true;                          // multiplayer: no cards
        CHECK(!TipsActive(s, net, 25));
        Facts vr = f;
        vr.desktop = false;
        CHECK(!TipsActive(s, vr, 25));
        Facts script = f;
        script.scripted = true;
        CHECK(!TipsActive(s, script, 25));
    }

    // ---------------------------------------------------------------- when each card is due
    {
        Store s = NewStore();
        State st;
        st.levelId = kTraining1;

        // the host card first, after the briefing voice; nothing before
        CHECK(DueAt(s, st, 0) == CARD_NONE);
        CHECK(DueAt(s, st, kHostDelayMs - 1) == CARD_NONE);
        CHECK(DueAt(s, st, kHostDelayMs) == CARD_HOST);
        MarkSeen(&s, CARD_HOST);
        CHECK(DueAt(s, st, kHostDelayMs) == CARD_NONE);

        // idle with nothing created: the create card at 30 s
        CHECK(DueAt(s, st, kIdleCreateMs - 1) == CARD_NONE);
        CHECK(DueAt(s, st, kIdleCreateMs) == CARD_CREATE);
        State quick = st;
        quick.createListEverOpened = true;           // the player found Create alone: no create card
        CHECK(DueAt(s, quick, kIdleCreateMs) != CARD_CREATE);

        // the create list opened: how to place
        State open = st;
        open.createListOpen = open.createListEverOpened = true;
        CHECK(DueAt(s, open, 6000) == CARD_CREATE_LIST);
        CHECK(CardDone(CARD_CREATE, open));          // a create card on screen goes once the list is open
        State placed = open;
        placed.squads = 1;
        placed.firstSquadAt = 7000;
        CHECK(CardDone(CARD_CREATE_LIST, placed));
        MarkSeen(&s, CARD_CREATE_LIST);

        // the first squad: jump in, a moment later; never once the player drove a vehicle
        State sq = st;
        sq.squads = 1;
        sq.firstSquadAt = 8000;
        CHECK(DueAt(s, sq, 8000 + kJumpDelayMs - 1) == CARD_NONE);
        CHECK(DueAt(s, sq, 8000 + kJumpDelayMs) == CARD_JUMP);
        State drove = sq;
        drove.everInVehicle = true;
        CHECK(DueAt(s, drove, 8000 + kJumpDelayMs) != CARD_JUMP);
        State in = sq;
        in.inVehicle = in.everInVehicle = true;
        CHECK(CardDone(CARD_JUMP, in));
        CHECK(DueAt(s, in, 12000) == CARD_DRIVE);
        CHECK(CardDone(CARD_DRIVE, sq));             // left the vehicle: the drive card goes
        MarkSeen(&s, CARD_JUMP);
        MarkSeen(&s, CARD_DRIVE);

        // the map: late in Training 1 (squads out a while, map never opened), early in Training 2
        CHECK(DueAt(s, sq, 8000 + kMapDelayMs - 1) == CARD_NONE);
        CHECK(DueAt(s, sq, 8000 + kMapDelayMs) == CARD_MAP);
        State t2;
        t2.levelId = kTraining2;
        CHECK(DueAt(s, t2, kTraining2MapMs) == CARD_MAP);
        State mapOpen = sq;
        mapOpen.mapOpen = mapOpen.mapEverOpened = true;
        CHECK(DueAt(s, mapOpen, 8000 + kMapDelayMs) == CARD_MAP_ORDER);
        CHECK(CardDone(CARD_MAP, mapOpen) && CardDone(CARD_MAP_ORDER, sq));

        // two squads: the Squadron Manager
        State two = st;
        two.squads = 2;
        two.firstSquadAt = 8000;
        two.everInVehicle = true;
        two.mapEverOpened = true;
        CHECK(DueAt(s, two, 9000) == CARD_SQUADS);

        // energy: low, or Training 3 a little after the start
        State t3;
        t3.levelId = kTraining3;
        Store s3 = NewStore();
        MarkSeen(&s3, CARD_HOST);
        CHECK(DueAt(s3, t3, kTraining3EnergyMs - 1) == CARD_NONE);
        CHECK(DueAt(s3, t3, kTraining3EnergyMs) == CARD_ENERGY);
        State low = st;
        low.energyLow = true;
        CHECK(DueAt(s3, low, 5000) == CARD_ENERGY);

        // the game's own messages
        State sec = st;
        sec.sectorTaken = true;
        CHECK(DueAt(s3, sec, 5000) == CARD_SECTOR);
        State ehs = st;
        ehs.enemyHsFound = true;
        CHECK(DueAt(s3, ehs, 5000) == CARD_ENEMY_HS);

        // the host card comes first even when a squad is there from the start (Hyde Park)
        Store h0 = NewStore();
        State early = st;
        early.squads = 2;
        early.firstSquadAt = 1;
        CHECK(DueAt(h0, early, kJumpDelayMs + 10) == CARD_NONE);
        CHECK(DueAt(h0, early, kHostDelayMs) == CARD_HOST);
        MarkSeen(&h0, CARD_HOST);
        CHECK(DueAt(h0, early, kHostDelayMs) == CARD_JUMP);

        // urgent ones first: under attack / the gate open come before anything else due
        Store fresh = NewStore();
        State busy = st;
        busy.attacked = true;
        CHECK(DueAt(fresh, busy, kHostDelayMs) == CARD_ATTACK);
        busy.attacked = false;
        busy.gateOpen = true;
        CHECK(DueAt(fresh, busy, kHostDelayMs) == CARD_GATE);

        // blocked (menu, question, compare screenshot, the F10 look tip): nothing, whatever is due
        State blocked = busy;
        blocked.blocked = true;
        CHECK(DueAt(fresh, blocked, 60000) == CARD_NONE);

        // once all are seen nothing is ever due again
        Store all = NewStore();
        for (int c = 0; c < CARD_COUNT; c++)
            MarkSeen(&all, c);
        State everything;
        everything.levelId = kTraining3;
        everything.createListOpen = everything.createListEverOpened = true;
        everything.squads = 3;
        everything.firstSquadAt = 1;
        everything.inVehicle = everything.everInVehicle = true;
        everything.mapOpen = everything.mapEverOpened = true;
        everything.attacked = everything.energyLow = everything.sectorTaken = everything.enemyHsFound = everything.gateOpen = true;
        CHECK(DueAt(all, everything, 600000) == CARD_NONE);
        // and every card is reachable from some state (none is dead text)
        for (int c = 0; c < CARD_COUNT; c++)
        {
            Store only = all;
            only.seen &= ~(1u << c);
            State st2 = everything;
            if ( c == CARD_CREATE )
            {
                st2 = State();
                st2.levelId = kTraining1;
            }
            if ( c == CARD_JUMP )
                st2.inVehicle = st2.everInVehicle = false;
            if ( c == CARD_MAP )
                st2.mapOpen = st2.mapEverOpened = false;
            if ( c == CARD_CREATE_LIST )
                st2.squads = 0;
            CHECK(DueAt(only, st2, 600000) == c);
        }
    }

    // show / gap timing stays short and non-blocking
    CHECK(kShowMs >= 8000 && kShowMs <= 20000 && kGraceMs < 3000 && kGapMs >= 1000);

    // ---------------------------------------------------------------- the co-op card: once per profile
    {
        Store s = NewStore();
        const Facts f = Player();
        CHECK(CoopCardDue(s, f, true));
        CHECK(!CoopCardDue(s, f, false));                   // a solo mission: never
        Facts vr = f;
        vr.desktop = false;
        CHECK(!CoopCardDue(s, vr, true));                   // VR / the Quest: never
        Facts scripted = f;
        scripted.scripted = true;
        CHECK(!CoopCardDue(s, scripted, true));
        Store off = s;
        off.tipsOn = false;
        CHECK(!CoopCardDue(off, f, true));                  // Beginner tips off: never
        CHECK(!CoopCardDue(Store(), f, true));              // a returning player's profile (no tips file): as its tips
        // seen: kept in the file with the other cards, read back, never due again
        s.coopSeen = true;
        MarkSeen(&s, CARD_HOST);
        Store r;
        Parse(Serialize(s), &r);
        CHECK(r.coopSeen && Seen(r, CARD_HOST) && SeenCount(r) == 1 && !CoopCardDue(r, f, true));
        Store alone = NewStore();
        alone.coopSeen = true;
        Store r2;
        Parse(Serialize(alone), &r2);
        CHECK(r2.coopSeen && SeenCount(r2) == 0);
        CHECK(Serialize(alone).find("seen = coop\n") != std::string::npos);
        // an older file without it: not seen; an unknown item next to it is ignored
        Store r3;
        Parse("tips = on\nseen = host,zzz\n", &r3);
        CHECK(!r3.coopSeen && Seen(r3, CARD_HOST));
        // a solo card never comes from the co-op flag, the co-op flag changes no solo card
        State st;
        st.levelId = kTraining1;
        CHECK(DueAt(r, st, 600000) != CARD_HOST);
        // Reset tips brings it back
        ResetTips(&r);
        CHECK(!r.coopSeen && CoopCardDue(r, f, true));
        CHECK(kCoopShowMs > kShowMs && kCoopDelayMs >= 1000);

        // the close key: the first candidate no binding uses
        const int cand[] = {11, 12, 13};
        const int none[] = {0};
        const int b1[] = {11, 40};
        const int all[] = {13, 12, 11};
        CHECK(FreeKey(cand, 3, none, 1) == 11);
        CHECK(FreeKey(cand, 3, b1, 2) == 12);
        CHECK(FreeKey(cand, 3, all, 3) == 0);
    }

    // ---------------------------------------------------------------- the look card: once per profile
    {
        Store s = NewStore();
        const Facts f = Player();
        CHECK(LookCardDue(s, f, 2, true));                  // a real mission, the switch works here
        CHECK(LookCardDue(s, f, 40, true));
        CHECK(!LookCardDue(s, f, kTraining1, true));        // the Training Missions: their own lesson cards only
        CHECK(!LookCardDue(s, f, kTraining2, true));
        CHECK(!LookCardDue(s, f, kTraining3, true));
        CHECK(!LookCardDue(s, f, 0, true));
        CHECK(!LookCardDue(s, f, 2, false));                // no Reforge pack, a skirmish, the benchmark: never
        Facts net = f;
        net.netGame = true;
        CHECK(!LookCardDue(s, net, 2, true));               // multiplayer and co-op: never
        Facts vr = f;
        vr.desktop = false;
        CHECK(!LookCardDue(s, vr, 2, true));                // VR / the Quest: never
        Facts scripted = f;
        scripted.scripted = true;
        CHECK(!LookCardDue(s, scripted, 2, true));
        Store off = s;
        off.tipsOn = false;
        CHECK(!LookCardDue(off, f, 2, true));               // Beginner tips off: never
        CHECK(!LookCardDue(Store(), f, 2, true));           // a profile without a tips file: as its tips (none)
        // seen: kept with the other cards, read back, never due again; the other cards and the co-op card unchanged
        s.lookSeen = true;
        Store r;
        Parse(Serialize(s), &r);
        CHECK(r.lookSeen && !r.coopSeen && SeenCount(r) == 0 && !LookCardDue(r, f, 2, true));
        CHECK(Serialize(s).find("seen = look\n") != std::string::npos);
        Store both = NewStore();
        both.coopSeen = true;
        both.lookSeen = true;
        MarkSeen(&both, CARD_GATE);
        CHECK(Serialize(both).find("seen = gate,coop,look\n") != std::string::npos);
        Store rb;
        Parse(Serialize(both), &rb);
        CHECK(rb.coopSeen && rb.lookSeen && Seen(rb, CARD_GATE) && SeenCount(rb) == 1);
        Store old;
        Parse("tips = on\nseen = host,coop\n", &old);   // a file from before the look card: not seen
        CHECK(!old.lookSeen && old.coopSeen && LookCardDue(old, f, 2, true));
        // the look card changes no solo card's timing
        State st;
        st.levelId = kTraining1;
        CHECK(DueAt(r, st, 4500) == DueAt(NewStore(), st, 4500));
        // Reset tips brings it back
        ResetTips(&r);
        CHECK(!r.lookSeen && LookCardDue(r, f, 2, true));
        CHECK(kLookDelayMs >= 120000 && kLookShowMs >= kShowMs && kLookShowMs <= 20000);
        CHECK(TrainingLevel(kTraining1) && TrainingLevel(kTraining2) && TrainingLevel(kTraining3) && !TrainingLevel(2));
    }

    // the first squad step by step (Training 1 / 2, Reforged look)
    {
        StepState ss;
        State st;
        st.levelId = kTraining1;
        st.now = 1000;
        CHECK(FirstSquadStep(&ss, st, false) == STEP_NONE);        // not before the Host Station card is over
        st.now = 9000;
        CHECK(FirstSquadStep(&ss, st, true) == STEP_CREATE);
        st.now = 70000;                                            // a minute later: still there (no time-out)
        CHECK(FirstSquadStep(&ss, st, true) == STEP_CREATE);
        st.createListOpen = true;
        CHECK(FirstSquadStep(&ss, st, true) == STEP_PLACE);
        st.createListOpen = false;                                 // closed without a squad (cancel, bad ground): back
        CHECK(FirstSquadStep(&ss, st, true) == STEP_CREATE);
        st.createListOpen = true;
        CHECK(FirstSquadStep(&ss, st, true) == STEP_PLACE);
        st.squads = 1;
        st.now = 80000;
        CHECK(FirstSquadStep(&ss, st, true) == STEP_DONE);
        st.now = 80000 + kStepDoneMs - 1;
        CHECK(FirstSquadStep(&ss, st, true) == STEP_DONE);
        st.now = 80000 + kStepDoneMs;
        CHECK(FirstSquadStep(&ss, st, true) == STEP_NONE);
        st.squads = 0;                                             // the squad lost later: the steps do not come back
        CHECK(FirstSquadStep(&ss, st, true) == STEP_NONE);
        // hidden with its key: gone for the mission, whatever happens
        StepState h;
        State t;
        t.now = 9000;
        CHECK(FirstSquadStep(&h, t, true) == STEP_CREATE);
        h.dismissed = true;
        CHECK(FirstSquadStep(&h, t, true) == STEP_NONE);
        t.createListOpen = true;
        CHECK(FirstSquadStep(&h, t, true) == STEP_NONE);
        // a squad before the steps began (the player skipped ahead): never shown
        StepState k;
        State u;
        u.now = 3000;
        u.squads = 2;
        CHECK(FirstSquadStep(&k, u, false) == STEP_NONE);
        u.now = 9000;
        CHECK(FirstSquadStep(&k, u, true) == STEP_NONE);
        CHECK(StepsReplace(CARD_CREATE) && StepsReplace(CARD_CREATE_LIST) && !StepsReplace(CARD_JUMP) && !StepsReplace(CARD_HOST));
    }

    // the step line and the other cards (src/newcomer.cpp Frame: the card chosen for the place, as it picks it)
    {
        auto pick = [](const Store &s, const State &st, const StepState &ss, bool steps) {
            int c = NextCard(s, st, steps);
            if ( c != CARD_NONE && steps && !UrgentCard(c) && StepHoldsPlace(ss, st) )
                c = CARD_NONE;
            return c;
        };
        // Training 2, no squad yet (the Host Station card was seen in Training 1): the steps start at once and hold
        // the place; the map card (due early in Training 2) waits for them
        Store s = NewStore();
        MarkSeen(&s, CARD_HOST);
        StepState ss;
        State st;
        st.levelId = kTraining2;
        st.now = kTraining2MapMs + 1000;
        CHECK(FirstSquadStep(&ss, st, true) == STEP_CREATE);
        CHECK(NextCard(s, st, true) == CARD_MAP);                  // due ...
        CHECK(pick(s, st, ss, true) == CARD_NONE);                 // ... but the step line keeps its place
        st.attacked = true;
        CHECK(pick(s, st, ss, true) == CARD_ATTACK);               // an urgent card still comes
        st.attacked = false;
        st.squads = 1;                                             // the first squad: "Squad created" for a moment
        CHECK(FirstSquadStep(&ss, st, true) == STEP_DONE);
        CHECK(pick(s, st, ss, true) == CARD_NONE);
        st.now += kStepDoneMs;
        CHECK(FirstSquadStep(&ss, st, true) == STEP_NONE);
        CHECK(pick(s, st, ss, true) == CARD_MAP);                  // the line is over: the map card now
        // hidden with its key before the squad: the place is free again, and the create card (due, never shown while
        // the steps run) does not stand in front of the later cards
        Store h = NewStore();
        MarkSeen(&h, CARD_HOST);
        StepState hs;
        State t;
        t.levelId = kTraining2;
        t.now = kIdleCreateMs + 1000;                              // the create card is due as well
        CHECK(FirstSquadStep(&hs, t, true) == STEP_CREATE);
        hs.dismissed = true;
        CHECK(StepsReplace(NextCard(h, t)));                       // the plain ranking picks the create card first ...
        CHECK(pick(h, t, hs, true) == CARD_MAP);                   // ... with the steps it is passed over: the map card
        CHECK(!StepHoldsPlace(hs, t));
        // the 1998 look (no steps): the create card as before
        CHECK(pick(h, t, hs, false) == CARD_CREATE);
    }

    std::printf("newcomer_logic_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
