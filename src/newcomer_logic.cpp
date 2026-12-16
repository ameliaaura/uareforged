#include "newcomer_logic.h"

#include <cctype>
#include <sstream>

namespace NewcomerLogic
{

static const char *const kKeys[CARD_COUNT] = {
    "host", "create", "createlist", "jump", "drive", "map", "maporder", "squads",
    "attack", "energy", "sector", "enemyhost", "gate",
};

const char *CardKey(int card)
{
    return (card >= 0 && card < CARD_COUNT) ? kKeys[card] : "";
}

int CardFromKey(const std::string &key)
{
    for (int i = 0; i < CARD_COUNT; i++)
        if ( key == kKeys[i] )
            return i;
    return CARD_NONE;
}

static std::string Trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while ( a < b && std::isspace((unsigned char)s[a]) )
        a++;
    while ( b > a && std::isspace((unsigned char)s[b - 1]) )
        b--;
    return s.substr(a, b - a);
}

static std::string Lower(std::string s)
{
    for (char &c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

void Parse(const std::string &text, Store *out)
{
    Store s;
    s.present = true;
    std::istringstream in(text);
    std::string line;
    while ( std::getline(in, line) )
    {
        const size_t sc = line.find(';');
        if ( sc != std::string::npos )
            line.erase(sc);
        const size_t eq = line.find('=');
        if ( eq == std::string::npos )
            continue;
        const std::string k = Lower(Trim(line.substr(0, eq)));
        const std::string v = Lower(Trim(line.substr(eq + 1)));
        if ( k == "tips" )
        {
            if ( v == "off" || v == "0" || v == "no" )
                s.tipsOn = false;
            else if ( v == "on" || v == "1" || v == "yes" )
                s.tipsOn = true;
        }
        else if ( k == "title" )
        {
            s.titleDismissed = v == "dismissed";
            s.titleDone = v == "done";
        }
        else if ( k == "seen" )
        {
            std::string item;
            std::istringstream items(v);
            while ( std::getline(items, item, ',') )
            {
                const int c = CardFromKey(Trim(item));
                if ( c != CARD_NONE )
                    s.seen |= 1u << c;
                else if ( Trim(item) == "coop" )
                    s.coopSeen = true;
                else if ( Trim(item) == "look" )
                    s.lookSeen = true;
            }
        }
    }
    *out = s;
}

std::string Serialize(const Store &s)
{
    std::string r = "; beginner tips for this profile (Options: Beginner tips, Reset tips)\n";
    r += std::string("tips = ") + (s.tipsOn ? "on" : "off") + "\n";
    r += std::string("title = ") + (s.titleDone ? "done" : (s.titleDismissed ? "dismissed" : "open")) + "\n";
    r += "seen = ";
    bool first = true;
    for (int i = 0; i < CARD_COUNT; i++)
        if ( Seen(s, i) )
        {
            if ( !first )
                r += ",";
            r += kKeys[i];
            first = false;
        }
    if ( s.coopSeen )
    {
        r += first ? "coop" : ",coop";
        first = false;
    }
    if ( s.lookSeen )
        r += first ? "look" : ",look";
    r += "\n";
    return r;
}

bool MarkSeen(Store *s, int card)
{
    if ( card < 0 || card >= CARD_COUNT || Seen(*s, card) )
        return false;
    s->seen |= 1u << card;
    return true;
}

void ResetTips(Store *s)
{
    s->present = true;
    s->tipsOn = true;
    s->seen = 0;
    s->coopSeen = false;
    s->lookSeen = false;
}

void AdoptFromOptions(Store *s)
{
    if ( s->present )
        return;
    // a profile that had no tips file (a returning player's): the Options switch gives it the cards, never the
    // title card
    s->present = true;
    s->titleDone = true;
}

int SeenCount(const Store &s)
{
    int n = 0;
    for (int i = 0; i < CARD_COUNT; i++)
        n += Seen(s, i) ? 1 : 0;
    return n;
}

bool TipsLevel(int levelId)
{
    return levelId == kTraining1 || levelId == kTraining2 || levelId == kTraining3 || levelId == 2 || levelId == 3;
}

bool NewProfileIsNewcomer(const Facts &f)
{
    if ( !f.desktop || f.scripted )
        return false;
    return f.newPlayerStart || (!f.hasProgress && !f.otherProfileProgress);
}

bool TitleCardDue(const Store &s, const Facts &f)
{
    return s.present && f.desktop && !f.scripted && !f.netGame && !s.titleDismissed && !s.titleDone && !f.training1Won;
}

bool HelpBringsBack(const Store &s, const Facts &f)
{
    return s.present && f.desktop && !f.scripted && s.titleDismissed && !s.titleDone && !f.training1Won;
}

bool TipsActive(const Store &s, const Facts &f, int levelId)
{
    return s.present && s.tipsOn && f.desktop && !f.netGame && !f.scripted && TipsLevel(levelId);
}

bool CoopCardDue(const Store &s, const Facts &f, bool sharedMission)
{
    return sharedMission && s.present && s.tipsOn && f.desktop && !f.scripted && !s.coopSeen;
}

bool TrainingLevel(int levelId)
{
    return levelId == kTraining1 || levelId == kTraining2 || levelId == kTraining3;
}

bool LookCardDue(const Store &s, const Facts &f, int levelId, bool switchAvailable)
{
    return s.present && s.tipsOn && f.desktop && !f.netGame && !f.scripted && switchAvailable && !s.lookSeen && levelId > 0 &&
           !TrainingLevel(levelId);
}

int FreeKey(const int *candidates, int count, const int *bound, int boundCount)
{
    for (int i = 0; i < count; i++)
    {
        bool used = false;
        for (int j = 0; j < boundCount && !used; j++)
            used = bound[j] == candidates[i];
        if ( !used )
            return candidates[i];
    }
    return 0;
}

// due by the state alone (seen / blocked are checked by NextCard)
static bool Due(int card, const State &st)
{
    switch ( card )
    {
    case CARD_HOST:
        return st.now >= kHostDelayMs;
    case CARD_CREATE:
        return !st.createListEverOpened && st.squads == 0 && st.now >= kIdleCreateMs;
    case CARD_CREATE_LIST:
        return st.createListOpen && st.squads == 0;
    case CARD_JUMP:
        return st.squads > 0 && !st.everInVehicle && st.firstSquadAt > 0 && st.now >= st.firstSquadAt + kJumpDelayMs;
    case CARD_DRIVE:
        return st.inVehicle;
    case CARD_MAP:
        if ( st.mapEverOpened )
            return false;
        if ( st.levelId == kTraining2 )
            return st.now >= kTraining2MapMs;
        return st.squads > 0 && st.firstSquadAt > 0 && st.now >= st.firstSquadAt + kMapDelayMs;
    case CARD_MAP_ORDER:
        return st.mapOpen;
    case CARD_SQUADS:
        return st.squads >= 2;
    case CARD_ATTACK:
        return st.attacked;
    case CARD_ENERGY:
        return st.energyLow || (st.levelId == kTraining3 && st.now >= kTraining3EnergyMs);
    case CARD_SECTOR:
        return st.sectorTaken;
    case CARD_ENEMY_HS:
        return st.enemyHsFound;
    case CARD_GATE:
        return st.gateOpen;
    default:
        return false;
    }
}

bool CardDone(int card, const State &st)
{
    switch ( card )
    {
    case CARD_CREATE:
        return st.createListOpen || st.squads > 0;
    case CARD_CREATE_LIST:
        return !st.createListOpen || st.squads > 0;
    case CARD_JUMP:
        return st.inVehicle;
    case CARD_DRIVE:
        return !st.inVehicle;
    case CARD_MAP:
        return st.mapOpen;
    case CARD_MAP_ORDER:
        return !st.mapOpen;
    default:
        return false;
    }
}

int FirstSquadStep(StepState *ss, const State &st, bool hostCardOver)
{
    if ( ss->dismissed )
        return STEP_NONE;
    if ( ss->finished )
        return ss->started && st.now - ss->doneAt < kStepDoneMs ? STEP_DONE : STEP_NONE;
    if ( st.squads > 0 )
    {
        ss->finished = true;
        ss->doneAt = st.now;
        return ss->started ? STEP_DONE : STEP_NONE;
    }
    if ( !ss->started && hostCardOver )
        ss->started = true;
    if ( !ss->started )
        return STEP_NONE;
    return st.createListOpen ? STEP_PLACE : STEP_CREATE;
}

int NextCard(const Store &s, const State &st)
{
    return NextCard(s, st, false);
}

int NextCard(const Store &s, const State &st, bool stepsReplace)
{
    if ( st.blocked )
        return CARD_NONE;
    static const int urgent[] = {CARD_ATTACK, CARD_GATE};
    for (int c : urgent)
        if ( !Seen(s, c) && Due(c, st) )
            return c;
    // the Host Station card first: nothing else (but the urgent ones) comes before it
    if ( !Seen(s, CARD_HOST) )
        return Due(CARD_HOST, st) ? CARD_HOST : CARD_NONE;
    for (int c = 0; c < CARD_COUNT; c++)
        if ( c != CARD_ATTACK && c != CARD_GATE && !(stepsReplace && StepsReplace(c)) && !Seen(s, c) && Due(c, st) &&
             !CardDone(c, st) )
            return c;
    return CARD_NONE;
}

}
