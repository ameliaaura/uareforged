#include "newcomer.h"
#include "newcomer_logic.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "winp.h"
#include "pad_remap.h"
#include "gfxsettings.h"
#include "look_switch.h"
#include "utils.h"
#include "system/gfx.h"
#include "system/inpt.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif

bool yw_ProfileHasProgressNow(UserData *u, const std::string &profile); // yw_func2.cpp
bool yw_OtherProfileHasSaves(const std::string &profile);                // yw_func2.cpp
int yw_BottomBarMode();         // yw_game_ui.cpp: the bottom bar's mode bits (2 / 16 = the create list)
bool yw_MapWindowOpen();        // yw_game_ui.cpp: the Map window is open (not iconified)

namespace Newcomer
{
using namespace NewcomerLogic;

namespace
{
// ---- the profile's store (SAVE/<profile>/tips.txt), cached for the profile it was read for
Store s_store;
std::string s_storeProfile;
bool s_storeLoaded = false;

// UA_TIPS: "record" = a scripted run counts as a player's; "off" = nothing at all; unset = scripted runs get nothing
int ForceMode()
{
    static int m = -1;
    if ( m < 0 )
    {
        const char *v = getenv("UA_TIPS");
        m = !v ? 0 : (!strcmp(v, "record") ? 1 : (!strcmp(v, "off") ? 2 : 0));
    }
    return m;
}

bool ScriptedRun()
{
    if ( ForceMode() == 1 )
        return false;
    if ( ForceMode() == 2 || GfxSettings::HarnessRun() )
        return true;
    const char *keys[] = {"UA_SHOW_BRIEFING", "UA_AUTOSTART_LEVEL", "UA_AUTOSTART_SECONDS", "UA_WON_CHOICE", "UA_MENU_AT",
                          "UA_LOOK_AT", "UA_HELP_AT", "UA_HELP_TITLE", "UA_SHOW_OPTIONS", "UA_SHOW_INPUT", "UA_SHOW_CINEMA",
                          "UA_CLICK_AT", "UA_CLICK_ID", "UA_LOOK_STAGE", "UA_REPLAY_WON", "UA_PROFILE_SEQ",
                          "UA_QUIT_AT_TITLE", "UA_KEY_F1_AT", "UA_PAD_SCRIPT", "UA_MP_HOST", "UA_MP_JOIN"};
    for (const char *k : keys)
        if ( const char *v = getenv(k) )
            if ( v[0] )
                return true;
    return false;
}

bool Desktop()
{
#ifdef __ANDROID__
    return false;
#else
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return false;
#endif
    return !GFX::Engine.VRMode();
#endif
}

std::string StorePath(const std::string &profile)
{
    return "save:" + profile + "/tips.txt";
}

Facts GetFacts(NC_STACK_ypaworld *yw)
{
    Facts f;
    f.desktop = Desktop();
    f.netGame = yw->_isNetGame || yw->_gameWasNetGame;
    f.scripted = ScriptedRun();
    if ( yw->_GameShell )
    {
        f.hasProgress = yw_ProfileHasProgressNow(yw->_GameShell, yw->_GameShell->UserName);
        f.otherProfileProgress = yw_OtherProfileHasSaves(yw->_GameShell->UserName);
    }
    f.newPlayerStart = GfxSettings::NewPlayerStart();
    const auto &r = yw->_globalMapRegions.MapRegions;
    f.training1Won = (size_t)kTraining1 < r.size() && r[kTraining1].Status == TMapRegionInfo::STATUS_COMPLETED;
    return f;
}

bool SaveStore()
{
    if ( s_storeProfile.empty() )
        return false;
    const bool ok = uaReplaceFile(StorePath(s_storeProfile), Serialize(s_store));
    if ( !ok )
        printf("tips: could not write %s (kept for this run)\n", StorePath(s_storeProfile).c_str());
    return ok;
}

// The current profile's store: read once per profile; a profile without the file is a newcomer's (the file is
// made, tips on) when it has no progress, else a returning player's (no file, nothing shown).
Store &Load(NC_STACK_ypaworld *yw)
{
    const std::string profile = yw && yw->_GameShell ? yw->_GameShell->UserName : std::string();
    if ( s_storeLoaded && profile == s_storeProfile )
        return s_store;
    s_storeLoaded = true;
    s_storeProfile = profile;
    s_store = Store();
    if ( profile.empty() )
        return s_store;
    if ( FSMgr::FileHandle *f = uaOpenFileAlloc(StorePath(profile), "r") )
    {
        std::string text, line;
        while ( f->ReadLine(&line) && text.size() < 8192 )
            text += line + "\n";
        delete f;
        Parse(text, &s_store);
        printf("tips: profile %s: tips %s, title card %s, %d card(s) seen\n", profile.c_str(), s_store.tipsOn ? "on" : "off",
               s_store.titleDone ? "done" : (s_store.titleDismissed ? "dismissed" : "open"), SeenCount(s_store));
        return s_store;
    }
    const Facts f = GetFacts(yw);
    if ( NewProfileIsNewcomer(f) )
    {
        s_store.present = true;
        s_store.tipsOn = true;
        printf("tips: profile %s is new (%s): beginner tips on%s\n", profile.c_str(),
               f.newPlayerStart ? "a new player's first start" : "no progress", SaveStore() ? "" : " (not saved)");
    }
    else
        printf("tips: profile %s: %s, no tips file: no title card, no tips\n", profile.c_str(),
               f.scripted ? "scripted run" : (f.hasProgress ? "a returning player's (progress)"
                                            : (f.otherProfileProgress ? "a returning player's (saves in another profile)" : "not desktop")));
    return s_store;
}

// ---- the player's own key / button for an action, "[C]" or "[C / Y]" (controller connected and bound)
std::string KeyText(int keyCode)
{
    if ( keyCode <= 0 || (size_t)keyCode >= Input::Engine.KeyTitle.size() )
        return "";
    return Input::Engine.KeyTitle.at(keyCode);
}

std::string PadText(PadRemap::Kind kind, int param)
{
#ifdef __ANDROID__
    (void)kind;
    (void)param;
    return "";
#else
    if ( !NC_STACK_winp::PadConnected() )
        return "";
    const PadRemap::Bindings &b = PadRemap::Active();
    for (int i = 0; i < PadRemap::ActionCount(); i++)
    {
        const PadRemap::Action &a = PadRemap::GetAction(i);
        if ( a.kind == kind && a.param == param && b.btn[i] != PadRemap::BTN_NONE )
        {
            const std::string en = PadRemap::ButtonLabel(b.btn[i], (PadRemap::Style)NC_STACK_winp::PadStyle());
            const int id = PadRemap::ButtonLabelTextId(en);
            return id >= 0 ? Locale::Text::Advanced(id) : en;
        }
    }
    return "";
#endif
}

std::string Token(const std::string &key, const std::string &pad)
{
    if ( key.empty() && pad.empty() )
        return "";
    if ( pad.empty() )
        return "[" + key + "]";
    if ( key.empty() )
        return "[" + pad + "]";
    return "[" + key + " / " + pad + "]";
}

// a game hotkey (the 1998 key list's ids: 2 create, 4 jump, 7 beam, 8 map, 9 squadron manager, 21 to host)
std::string HotkeyToken(NC_STACK_ypaworld *yw, int hotkey)
{
    std::string key;
    if ( yw->_GameShell )
        for (const UserData::TInputConf &c : yw->_GameShell->InputConfig)
            if ( c.Type == World::INPUT_BIND_TYPE_HOTKEY && c.KeyID == hotkey )
            {
                key = KeyText(c.PKeyCode);
                if ( key.empty() )
                    key = KeyText(c.NKeyCode);
                break;
            }
    return Token(key, PadText(PadRemap::KIND_HOTKEY, hotkey));
}

std::string FireToken(NC_STACK_ypaworld *yw)
{
    std::string key;
    if ( yw->_GameShell )
        key = KeyText(yw->_GameShell->InputConfig[World::INPUT_BIND_FIRE].PKeyCode);
    return Token(key, PadText(PadRemap::KIND_JOYBIT, 0));
}

// "%s" -> the token; no token: the "%s" goes with the space before it (a line that is only "...: %s" goes whole)
std::string Fill(const std::string &text, const std::string &token)
{
    const size_t p = text.find("%s");
    if ( p == std::string::npos )
        return text;
    if ( !token.empty() )
        return text.substr(0, p) + token + text.substr(p + 2);
    if ( p >= 2 && text.compare(p - 2, 2, ": ") == 0 )
        return "";
    const size_t a = (p > 0 && text[p - 1] == ' ') ? p - 1 : p;
    return text.substr(0, a) + text.substr(p + 2);
}

void CardText(NC_STACK_ypaworld *yw, int card, std::string *l1, std::string *l2)
{
    *l1 = Locale::Text::Advanced(Locale::ADV_TIP_FIRST + 2 * card);
    *l2 = Locale::Text::Advanced(Locale::ADV_TIP_FIRST + 2 * card + 1);
    switch ( card )
    {
    case CARD_CREATE:
        *l1 = Fill(*l1, HotkeyToken(yw, 2));
        break;
    case CARD_JUMP:
        *l1 = Fill(*l1, HotkeyToken(yw, 4));
        break;
    case CARD_DRIVE:
        *l1 = Fill(*l1, FireToken(yw));
        *l2 = Fill(*l2, HotkeyToken(yw, 21));
        break;
    case CARD_MAP:
        *l1 = Fill(*l1, HotkeyToken(yw, 8));
        break;
    case CARD_SQUADS:
        *l1 = Fill(*l1, HotkeyToken(yw, 9));
        break;
    case CARD_GATE:
        *l2 = Fill(*l2, HotkeyToken(yw, 7));
        break;
    case CARD_SECTOR:
        if ( !yw->_levelInfo.Gates.empty() )  // a level with a Transporter Gate: what opens it
            *l2 = Locale::Text::Advanced(Locale::ADV_TIP_SECTOR_GATE);
        break;
    default:
        break;
    }
}

// ---- this mission
bool s_active = false;          // cards run in this mission
int s_level = 0;
int32_t s_t0 = 0;               // the mission's game time at its first playable frame
State s_state;
uint32_t s_nextSample = 0;
uint32_t s_ownCheckAt = 0;      // next sector count (mission ms)
int s_ownAtStart = -1;          // the player's sectors at the first count
int s_card = CARD_NONE;         // the card on screen
uint32_t s_cardAt = 0;          // when it came (mission ms)
uint32_t s_lastHidden = 0;      // when the last one went
bool s_cardDrawn = false;
bool s_dismiss = false;         // a key / click asked it to go
bool s_logged[64] = {};         // the game's messages already logged this mission
bool s_devEvent = false;        // UA_TIPS_EVENT is handing a message over (not logged as the game's)

// ---- test aid UA_TIPS_SHOT: one screenshot per moment
std::string s_shotName;
int s_shotDelay = 0;
void RequestShot(const std::string &what)
{
    static int on = -1;
    if ( on < 0 ) { const char *v = getenv("UA_TIPS_SHOT"); on = (v && v[0] == '1') ? 1 : 0; }
    if ( !on )
        return;
    s_shotName = "tips_" + what;
    s_shotDelay = 4;
}

// ---- title
bool s_titleLogged = false;
int s_startFrames = -1;         // START HERE: shell frames until the briefing opens (-1 = none pending)

uint32_t Now(NC_STACK_ypaworld *yw)
{
    return (uint32_t)(yw->_timeStamp - s_t0);
}

void HideCard(NC_STACK_ypaworld *yw, const char *why)
{
    if ( s_card == CARD_NONE )
        return;
    printf("tips: card %s gone (%s) at %.1f s\n", CardKey(s_card), why, Now(yw) / 1000.0);
    s_card = CARD_NONE;
    LookSwitch::TipCardGone();   // the next card starts at its own place, not where this one had moved to
    s_lastHidden = Now(yw);
    s_dismiss = false;
}

// the player's squads (the Host Station's own guns are not squads), sampled four times a second (game time)
void Sample(NC_STACK_ypaworld *yw)
{
    const uint32_t now = Now(yw);
    s_state.now = now;
    if ( s_nextSample != 0 && now < s_nextSample )
        return;
    s_nextSample = now + 250;
    int squads = 0;
    if ( yw->_userRobo )
        for (NC_STACK_ypabact *k : yw->_userRobo->_kidList)
            if ( k && k->_bact_type != BACT_TYPES_GUN && k->_status != BACT_STATUS_DEAD )
                squads++;
    s_state.squads = squads;
    if ( squads > 0 && !s_state.firstSquadAt )
        s_state.firstSquadAt = now ? now : 1;
    const int mode = yw_BottomBarMode();
    s_state.createListOpen = (mode & (2 | 16)) != 0;
    s_state.createListEverOpened |= s_state.createListOpen;
    s_state.inVehicle = yw->_userUnit && yw->_userRobo && yw->_userUnit != yw->_userRobo;
    s_state.everInVehicle |= s_state.inVehicle;
    s_state.mapOpen = yw_MapWindowOpen();
    s_state.mapEverOpened |= s_state.mapOpen;
    // the player's sectors, once a second: more than at the start = a sector taken (the voice line "sector
    // conquered" is said only for a squad leader's side target, so it is rare)
    if ( yw->_userRobo && !s_state.sectorTaken && (int32_t)(now - s_ownCheckAt) >= 0 )
    {
        s_ownCheckAt = now + 1000;
        int own = 0;
        for (int y = 0; y < yw->_mapSize.y; y++)
            for (int x = 0; x < yw->_mapSize.x; x++)
                if ( yw->_cells(x, y).owner == yw->_userRobo->_owner )
                    own++;
        if ( s_ownAtStart < 0 )
            s_ownAtStart = own;
        else if ( own > s_ownAtStart )
        {
            s_state.sectorTaken = true;
            printf("tips: the player holds %d sectors (%d at the start) at %.1f s\n", own, s_ownAtStart, now / 1000.0);
        }
    }
}

// ---- dev aids: real SDL input at mission seconds; game messages for the cards only
struct ScriptStep
{
    double t;
    std::string what;   // "key" / "click" / message id
    std::string a;
    int x = 0, y = 0;
};

std::vector<ScriptStep> ParseSteps(const char *v)
{
    std::vector<ScriptStep> r;
    for (const char *c = v; c && *c; )
    {
        const char *e = strchr(c, ',');
        std::string item(c, e ? (size_t)(e - c) : strlen(c));
        if ( item.compare(0, 2, "m=") == 0 )
        {
            ScriptStep s;
            s.t = atof(item.c_str() + 2);
            const size_t p1 = item.find(':');
            if ( p1 != std::string::npos )
            {
                std::string rest = item.substr(p1 + 1);
                const size_t p2 = rest.find(':');
                s.what = rest.substr(0, p2);
                if ( p2 != std::string::npos )
                {
                    rest = rest.substr(p2 + 1);
                    s.a = rest;
                    sscanf(rest.c_str(), "%d:%d", &s.x, &s.y);
                }
                r.push_back(s);
            }
        }
        if ( !e )
            break;
        c = e + 1;
    }
    return r;
}

void PushKey(const std::string &name, bool down)
{
    SDL_Event e;
    SDL_zero(e);
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = SDL_GetScancodeFromName(name.c_str());
    e.key.keysym.sym = SDL_GetKeyFromName(name.c_str());
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    e.key.windowID = w ? SDL_GetWindowID(w) : 0;
    SDL_PushEvent(&e);
}

void PushClick(int x, int y, int phase)
{
    SDL_Event e;
    SDL_zero(e);
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    if ( phase == 0 )
    {
        e.type = SDL_MOUSEMOTION;
        e.motion.windowID = w ? SDL_GetWindowID(w) : 0;
        e.motion.x = x;
        e.motion.y = y;
    }
    else
    {
        e.type = phase == 1 ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
        e.button.windowID = w ? SDL_GetWindowID(w) : 0;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.state = phase == 1 ? SDL_PRESSED : SDL_RELEASED;
        e.button.clicks = 1;
        e.button.x = x;
        e.button.y = y;
    }
    SDL_PushEvent(&e);
}

void RunDevInput(NC_STACK_ypaworld *yw)
{
    static bool parsed = false;
    static std::vector<ScriptStep> input, events;
    static std::vector<int> stage;   // per input step: 0 waiting, 1.. phases sent
    if ( !parsed )
    {
        parsed = true;
        input = ParseSteps(getenv("UA_TIPS_INPUT"));
        events = ParseSteps(getenv("UA_TIPS_EVENT"));
        stage.assign(input.size(), 0);
        for (ScriptStep &s : events)
            s.x = atoi(s.what.c_str());
    }
    if ( input.empty() && events.empty() )
        return;
    const double t = Now(yw) / 1000.0;
    for (size_t i = 0; i < input.size(); i++)
    {
        ScriptStep &s = input[i];
        if ( t < s.t || stage[i] >= 4 )
            continue;
        if ( s.what == "key" )
        {
            if ( stage[i] == 0 ) { PushKey(s.a, true); printf("tips: dev input: key %s down at %.1f s\n", s.a.c_str(), t); }
            else if ( stage[i] == 2 ) PushKey(s.a, false);
            stage[i] = stage[i] == 2 ? 4 : stage[i] + 1;
        }
        else if ( s.what == "click" )
        {
            if ( stage[i] == 0 ) PushClick(s.x, s.y, 0);
            else if ( stage[i] == 1 ) { PushClick(s.x, s.y, 1); printf("tips: dev input: click %d,%d at %.1f s\n", s.x, s.y, t); }
            else if ( stage[i] == 3 ) PushClick(s.x, s.y, 2);
            stage[i]++;
        }
        else if ( s.what == "shot" )
        {
            RequestShot("at_" + s.a);
            stage[i] = 4;
        }
        else
            stage[i] = 4;
    }
    for (ScriptStep &s : events)
        if ( s.x > 0 && t >= s.t )
        {
            printf("tips: dev event: message %d at %.1f s (cards only)\n", s.x, t);
            s_devEvent = true;
            NoteEvent(yw, s.x, nullptr);
            s_devEvent = false;
            s.x = 0;
        }
}
}

// ------------------------------------------------------------------ title

int Training1()
{
    return kTraining1;
}

bool TitleCardDue(NC_STACK_ypaworld *yw)
{
#ifdef __ANDROID__
    (void)yw;
    return false;
#else
    if ( !yw || !yw->_GameShell || s_startFrames >= 0 )
        return false;
    const Store &s = Load(yw);
    const Facts f = GetFacts(yw);
    if ( s.present && !s.titleDone && f.training1Won && !f.scripted )
    {
        // Training Mission 1 was won (also before this version): the card has done its job
        s_store.titleDone = true;
        SaveStore();
        printf("tips: Training Mission 1 is won in profile %s: no title card from now on\n", s_storeProfile.c_str());
    }
    const bool due = TitleCardDue(s_store, f);
    if ( !s_titleLogged )
    {
        s_titleLogged = true;
        printf("tips: title card for profile %s: %s\n", s_storeProfile.c_str(), due ? "due" : "not shown");
    }
    return due;
#endif
}

void TitleCardShown(NC_STACK_ypaworld *yw)
{
    (void)yw;
    printf("tips: title card shown (profile %s)\n", s_storeProfile.c_str());
    RequestShot("title_card");
}

std::string PendingShot()
{
    if ( s_shotName.empty() || --s_shotDelay > 0 )
        return "";
    std::string r;
    r.swap(s_shotName);
    return r;
}

void TitleCardAnswered(NC_STACK_ypaworld *yw, bool start)
{
    Load(yw);
    if ( start )
    {
        printf("tips: title card: START HERE: campaign map, then Training Mission 1's briefing\n");
        s_startFrames = 3;
        return;
    }
    s_store.titleDismissed = true;
    printf("tips: title card: NO THANKS (dismissed for profile %s%s)\n", s_storeProfile.c_str(), SaveStore() ? "" : ", not saved");
}

void HelpPressed(NC_STACK_ypaworld *yw)
{
    if ( !yw || !yw->_GameShell )
        return;
    Load(yw);
    if ( HelpBringsBack(s_store, GetFacts(yw)) )
    {
        s_store.titleDismissed = false;
        s_titleLogged = false;
        printf("tips: title Help: the title card is back for profile %s%s\n", s_storeProfile.c_str(), SaveStore() ? "" : " (not saved)");
    }
}

void NewPlayerLookChosen(NC_STACK_ypaworld *yw)
{
    // the first-start look choice was answered: the profile in use is the new player's; read (and recorded) now,
    // before a restart for the chosen look's interface ends the run that knows it is a new player's first start
    if ( GfxSettings::NewPlayerStart() )
        Load(yw);
}

#ifdef UA_TEST_HOOKS
void RequestShotFor(const std::string &what)
{
    RequestShot(what);
}
#endif

bool ProfileFacts(NC_STACK_ypaworld *yw, NewcomerLogic::Facts *facts)
{
#ifdef __ANDROID__
    (void)yw; (void)facts;
    return false;
#else
    if ( !yw || !yw->_GameShell || yw->_GameShell->UserName.empty() )
        return false;
    *facts = GetFacts(yw);
    return true;
#endif
}

bool StartPending()
{
    return s_startFrames >= 0;
}

void ShellFrame(NC_STACK_ypaworld *yw)
{
    // test aid UA_NEWCOMER_PLAY=<frames>: the briefing START HERE opened plays its level after that many frames (as Enter)
    static int playWait = -2;
    if ( playWait == -2 )
    {
        const char *v = getenv("UA_NEWCOMER_PLAY");
        playWait = v && atoi(v) > 0 ? atoi(v) : -1;
    }
    static bool briefOpened = false;
    if ( briefOpened && playWait > 0 && yw && yw->_levelInfo.State == TLevelInfo::STATE_BRIEFING && --playWait == 0 )
    {
        printf("tips: dev aid: briefing of level %d: play (as Enter)\n", kTraining1);
        yw->_briefScreen.Stage = TBriefengScreen::STAGE_PLAYLEVEL;
    }
    if ( s_startFrames < 0 || !yw || !yw->_GameShell )
        return;
    briefOpened = s_startFrames == 1;
    if ( yw->_GameShell->EnvMode != ENVMODE_SINGLEPLAY )
    {
        s_startFrames = -1; // left the campaign map before the briefing opened
        return;
    }
    if ( --s_startFrames > 0 )
        return;
    s_startFrames = -1;
    printf("tips: opening the briefing of Training Mission 1 (level %d)\n", kTraining1);
    yw->InitBriefing(kTraining1);
    RequestShot("briefing");
}

// ------------------------------------------------------------------ Options

bool TipsOn(NC_STACK_ypaworld *yw)
{
    const Store &s = Load(yw);
    return s.present && s.tipsOn;
}

void SetTipsOn(NC_STACK_ypaworld *yw, bool on)
{
    Load(yw);
    if ( s_store.present && s_store.tipsOn == on )
        return;
    AdoptFromOptions(&s_store);
    s_store.tipsOn = on;
    printf("tips: beginner tips %s (Options, profile %s%s)\n", on ? "on" : "off", s_storeProfile.c_str(), SaveStore() ? "" : ", not saved");
}

void ResetTips(NC_STACK_ypaworld *yw)
{
    Load(yw);
    AdoptFromOptions(&s_store);
    NewcomerLogic::ResetTips(&s_store);
    s_titleLogged = false;
    printf("tips: tips reset (Options, profile %s%s)\n", s_storeProfile.c_str(), SaveStore() ? "" : ", not saved");
}

// ------------------------------------------------------------------ mission

bool Active()
{
    return s_active;
}

void MissionStarted(NC_STACK_ypaworld *yw, bool reload)
{
    if ( reload )
    {
        // a look switch reloads the same moment: the cards go on where they were (times from the new clock)
        if ( s_active )
        {
            s_t0 = yw->_timeStamp - (int32_t)s_state.now;
            s_nextSample = 0;
        }
        return;
    }
    s_active = false;
    s_card = CARD_NONE;
    s_state = State();
    s_nextSample = 0;
    s_ownCheckAt = 0;
    s_ownAtStart = -1;
    s_lastHidden = 0;
    memset(s_logged, 0, sizeof(s_logged));
#ifndef __ANDROID__
    if ( !yw || !yw->_GameShell )
        return;
    s_level = yw->_levelInfo.LevelID;
    if ( !TipsLevel(s_level) )
        return; // nothing for other missions (no profile read, no work)
    const Store &s = Load(yw);
    s_active = TipsActive(s, GetFacts(yw), s_level);
    s_t0 = yw->_timeStamp;
    s_state.levelId = s_level;
    printf("tips: level %d: beginner tips %s\n", s_level, s_active ? "on" : "off");
#endif
}

void MissionEnded(NC_STACK_ypaworld *yw)
{
    // Training Mission 1 is never "won": its lesson ends when every enemy Host Station is destroyed and then asks to
    // leave (res/lesson1.lua, World.ExitTutorialWindow), so the campaign map never marks it completed. Leaving it with
    // no enemy Host Station alive = finished: the title card has done its job.
    if ( yw && yw->_GameShell && yw->_levelInfo.LevelID == kTraining1 && !yw->_isNetGame && yw->_userRobo )
    {
        bool enemyHs = false;
        for (NC_STACK_ypabact *u : yw->_unitsList)
            if ( u && u != yw->_userRobo && u->_bact_type == BACT_TYPES_ROBO && u->_status != BACT_STATUS_DEAD )
                enemyHs = true;
        if ( !enemyHs )
            LevelWon(yw, kTraining1);
    }
    if ( s_active && s_card != CARD_NONE && yw )
        HideCard(yw, "mission ended");
    s_active = false;
    s_card = CARD_NONE;
}

void LevelWon(NC_STACK_ypaworld *yw, int levelId)
{
    if ( levelId != kTraining1 || !yw || !yw->_GameShell )
        return;
    Load(yw);
    if ( s_store.present && !s_store.titleDone && !ScriptedRun() )
    {
        s_store.titleDone = true;
        printf("tips: Training Mission 1 finished: the title card is done (profile %s%s)\n", s_storeProfile.c_str(), SaveStore() ? "" : ", not saved");
    }
}

void NoteEvent(NC_STACK_ypaworld *yw, int msgId, NC_STACK_ypabact *unit)
{
    if ( !s_active || !yw )
        return;
    if ( unit && yw->_userRobo && unit->_owner != yw->_userRobo->_owner )
        return; // another faction's message
    static const int kLogged[] = {2, 6, 13, 18, 23, 33, 34, 35, 40, 46};
    for (int id : kLogged)
        if ( id == msgId && !s_logged[id] && !s_devEvent )
        {
            s_logged[id] = true; // the first of each kind per mission (the cards react to the first one)
            printf("tips: game message %d at %.1f s\n", msgId, Now(yw) / 1000.0);
        }
    switch ( msgId )
    {
    case 13: case 18: case 33: case 34: case 35:   // enemy near station, request support, power station / flak / radar attacked
        s_state.attacked = true;
        break;
    case 40:                                      // host energy critical
        s_state.energyLow = true;
        break;
    case 2:                                       // sector conquered
        s_state.sectorTaken = true;
        break;
    case 6:                                       // found enemy station
        s_state.enemyHsFound = true;
        break;
    case 23:                                      // transporter gate opened
    case 46:                                      // beam gate full (only said while the gate is open)
        s_state.gateOpen = true;
        break;
    default:
        break;
    }
}

void NoteNoEnergy(NC_STACK_ypaworld *yw)
{
    if ( !s_active || !yw || s_state.energyLow )
        return;
    s_state.energyLow = true; // "ERROR: Not enough energy" under the pointer in the create mode
    printf("tips: game says not enough energy to create at %.1f s\n", Now(yw) / 1000.0);
}

void HandleInput(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( !s_active || !yw )
        return;
    RunDevInput(yw);
    if ( s_card == CARD_NONE || !inpt || !s_cardDrawn )
        return;
    // a fresh key or click after the first moment: the player is busy, the card goes (the input still goes to the game)
    if ( Now(yw) - s_cardAt >= kGraceMs &&
         (inpt->KbdLastHit != Input::KC_NONE || (inpt->ClickInf.flag & TClickBoxInf::FLAG_LM_DOWN)) )
        s_dismiss = true;
}

void Frame(NC_STACK_ypaworld *yw, bool blocked)
{
    if ( !s_active || !yw )
        return;
    Sample(yw);
    const uint32_t now = s_state.now;
    s_state.blocked = blocked || LookSwitch::HintVisible() || LookSwitch::HoldsMission();
    if ( s_card != CARD_NONE )
    {
        if ( s_dismiss )
            HideCard(yw, "key or click");
        else if ( now - s_cardAt >= kShowMs )
            HideCard(yw, "time");
        else if ( CardDone(s_card, s_state) )
            HideCard(yw, "done");
    }
    if ( s_card == CARD_NONE && (s_lastHidden == 0 || now - s_lastHidden >= kGapMs) )
    {
        const int c = NextCard(s_store, s_state);
        if ( c != CARD_NONE )
        {
            s_card = c;
            s_cardAt = now;
            s_cardDrawn = false;
            s_dismiss = false;
        }
    }
    if ( s_card == CARD_NONE || s_state.blocked )
        return;
    std::string l1, l2;
    CardText(yw, s_card, &l1, &l2);
    if ( !LookSwitch::DrawTipCard(yw, l1, l2) )
        return; // no clear place this frame (windows or texts in the way): it waits, tried again next frame (not used up)
    if ( !s_cardDrawn )
    {
        // used up once the player had it on screen; its time on screen starts now (it may have waited for room)
        s_cardDrawn = true;
        s_cardAt = now;
        const bool record = MarkSeen(&s_store, s_card);
        printf("tips: card %s shown at %.1f s (level %d): \"%s\" / \"%s\"%s\n", CardKey(s_card), now / 1000.0, s_level,
               l1.c_str(), l2.c_str(), record ? (SaveStore() ? ", recorded" : ", NOT recorded") : "");
        RequestShot(std::string("card_") + CardKey(s_card));
    }
}

}
