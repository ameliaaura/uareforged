// The allied computer station as a teammate (teammate_link.h): narrated ally, requests, the chat line and the
// teammate link (engine side of the line protocol in teammate_proto.h).
#include "teammate_link.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "yparobo.h"
#include "font.h"
#include "order_queue.h"
#include "ally_keys.h"
#include "teammate_proto.h"
#include "winp.h"
#include "world/tools.h"
#include "system/gfx.h"
#include "system/inpt.h"
#include "system/system.h"

bool yw_MenuHoldsMission(NC_STACK_ypaworld *yw); // yw_game_ui.cpp

// The link runs only in test builds on the desktop systems it was written for: macOS and Linux (not Android/Quest,
// not iOS, not Windows: there a stub says it is not available).
#if defined(UA_TEST_HOOKS) && defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#define TEAMMATE_LINK_POSIX 1
#endif
#elif defined(UA_TEST_HOOKS) && defined(__linux__) && !defined(__ANDROID__)
#define TEAMMATE_LINK_POSIX 1
#endif

#ifdef TEAMMATE_LINK_POSIX
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <spawn.h>
#else
#include <pthread.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>
#endif
#endif

namespace Teammate
{
namespace P = TeammateProto;

namespace
{
const int REQUEST_MS = 60000;        // a request lasts this long
const int REQUEST_ANSWER_MS = 2000;  // a request is answered when its orders ran, at the latest after this
const int PENDING_MAX_AGE = 10000;
const int SAME_LINE_QUIET = 30000;   // the same line (kind and sector) at most once in this time
const int PENDING_MAX = 8;
const int TICKER_ROW_BYTES = 120;    // the message log keeps 125 bytes a row
const int TICKER_WIDTH = 640 - 16 - 16; // the ticker's room at the smallest screen (640 logical pixels, x 16)

std::string Adv(int id) { return Locale::Text::Advanced(id); }

// a text with its values; a translation whose conversions do not fit the values never ends the game: nothing is
// shown (and the miss is logged by its text id, never by content)
template <typename... Args>
std::string Fmt(int id, const Args &...args)
{
    try
    {
        return fmt::sprintf(Adv(id), args...);
    }
    catch ( ... )
    {
        printf("[ALLY] text %d did not fit its values: not shown\n", id);
        return std::string();
    }
}

#ifdef TEAMMATE_LINK_POSIX
const char *Faction(int owner)
{
    static const char *const k[8] = {"Neutral", "Resistance", "Sulgogar", "Mykonian", "Taerkasten", "Black Sect", "Ghorkov", "Drones"};
    return (owner >= 0 && owner < 8) ? k[owner] : "Unknown";
}
#endif

std::string SecText(int x, int y)
{
    char b[24];
    snprintf(b, sizeof(b), "%d-%d", x, y);
    return b;
}
std::string SecText(const Common::Point &p) { return SecText(p.x, p.y); }

int Cheb(const Common::Point &a, const Common::Point &b)
{
    return std::max(abs(a.x - b.x), abs(a.y - b.y));
}

bool Alive(const NC_STACK_ypabact *u)
{
    return u && u->_status != BACT_STATUS_DEAD && !(u->_status_flg & (BACT_STFLAG_DEATH1 | BACT_STFLAG_DEATH2));
}

// ---------------------------------------------------------------- mission state
struct Line
{
    int prio = 0;
    int t = 0;
    std::string text;   // without the callsign
    std::string key;    // same key within `quiet`: said once
    int quiet = SAME_LINE_QUIET;
    bool fromHelper = false;
};

struct PendingForce   // a squad the commander made at the dock: said when the dock gives it its target
{
    int id = -1, prio = 0;
    std::string sector, key;
};

struct ReqState       // a help / attack request whose orders are still running
{
    bool open = false;
    int kind = 0, pushed = 0, done = 0, ok = 0, startT = 0;
    std::string sector;
    std::set<int> tags;
};

struct State
{
    int level = -1;
    int lastT = -1;
    bool hintShown = false;
    std::vector<Line> pending;
    P::LineGate gate;
    std::map<std::string, int> said;      // key -> game time last said
    bool danger = false;
    std::string lastDuty = "idle";        // the commander's last decision (snapshot "commander")
    bool energyLow = false;
    int energyCheckT = 0;
    PendingForce dockForce;
    uint32_t allyGid = 0;                 // the allied station of this session (link, tables, budgets, dock, lines)
    // requests
    ReqState req;
    int reqTag = 1;
    int holdUntil = -1;
    int requestOverAt = -1;
    bool budgetsSaved = false;
    int base[5] = {0, 0, 0, 0, 0};         // conquer, defense, recon, robo, power (the level's budget)
    std::string appliedPlan;              // what the desires are set to now ("" = the level's budget)
    // frame times (UA_TEST_HOOKS: UA_FRAME_STATS=1)
    std::vector<float> frameMs;
    uint64_t lastFrameCounter = 0;
    int frameStatsT = 0;
} s;

// ---------------------------------------------------------------- chat line (main thread)
// Opening and the request keys go through the mission's input (InputFrame, after the keyboard remapper: a key the
// player or the default table gave to a game action stays that action's). While the line is open the SDL filter
// takes the typing, and InputFrame clears the frame's whole input (keys, hotkeys, buttons, sliders, clicks), as the
// Send Feedback box does; the single-player mission holds meanwhile (yw_MenuHoldsMission).
bool s_filterOn = false;
bool s_allyAvail = false;     // an allied computer station is in this mission
uint32_t s_availTick = 0;     // SDL ticks of that world update
bool s_chatOpen = false;
bool s_textWasOn = true;      // SDL text input was on before the line opened (restored on close)
std::string s_chatText;
std::vector<std::string> s_chatSent;
std::vector<int> s_requestKeys;   // 1 help, 2 attack, 3 hold
std::set<int> s_heldScancodes;    // keys pressed while the line was open: their repeats stay away from the game
int s_swallowed = 0;
std::set<int> s_downScancodes;    // every key down now (seen by the filter while it is installed)
uint32_t s_mouseDown = 0;         // mouse buttons down now
std::set<int> s_suppressScancodes;// held when the line opened: the game gets no input until each is released
uint32_t s_suppressMouse = 0;
bool s_maskNext = false;          // the frame after the line closed: its input is masked too
bool s_testHoldAfter = false;     // test aid "holdafter" (UA_TEST_HOOKS)
#ifdef UA_TEST_HOOKS
int s_aidWant = -1;               // test aid: the ally action whose key it pressed (reported once: InputFrame)
int s_aidFrames = 0;
int16_t s_aidSeen = 0;            // ... the last key the frames' input had meanwhile
const char *AidName(int a)
{
    static const char *const n[] = {"help", "attack", "hold", "talk"};
    return (a >= 0 && a < 4) ? n[a] : "?";
}
#endif
int s_maskedHeld = 0;             // frames masked while a control held from before was still down (log)
bool s_suppressing = false;       // the held-control rule is in force (log when it ends)

bool Fresh() { return SDL_GetTicks() - s_availTick < 500; }

void Utf8PopBack(std::string *t)
{
    while ( !t->empty() )
    {
        const unsigned char c = (unsigned char)t->back();
        t->pop_back();
        if ( (c & 0xC0) != 0x80 )
            break;
    }
}

void CloseChat(const char *why)
{
    if ( !s_chatOpen )
        return;
    s_chatOpen = false;
    s_chatText.clear();
    s_maskNext = true;   // the closing frame's input is the line's as well
    if ( !s_textWasOn )
        SDL_StopTextInput();
    printf("[CHAT] closed (%s; %d key presses kept from the game)\n", why, s_swallowed);
}

int EventFilter(void *, SDL_Event *e)
{
    if ( s_chatOpen && !Fresh() )
        CloseChat("the mission went away");
    // what is held (for the controls held when the line opens) and what was released
    if ( e->type == SDL_KEYDOWN )
        s_downScancodes.insert(e->key.keysym.scancode);
    else if ( e->type == SDL_KEYUP )
    {
        s_downScancodes.erase(e->key.keysym.scancode);
        s_suppressScancodes.erase(e->key.keysym.scancode);
    }
    else if ( e->type == SDL_MOUSEBUTTONDOWN && e->button.button < 32 )
        s_mouseDown |= 1u << e->button.button;
    else if ( e->type == SDL_MOUSEBUTTONUP && e->button.button < 32 )
    {
        s_mouseDown &= ~(1u << e->button.button);
        s_suppressMouse &= ~(1u << e->button.button);
    }
    // the window loses the focus: the line closes (and text input is put back as it was)
    if ( e->type == SDL_WINDOWEVENT &&
         (e->window.event == SDL_WINDOWEVENT_FOCUS_LOST || e->window.event == SDL_WINDOWEVENT_HIDDEN ||
          e->window.event == SDL_WINDOWEVENT_MINIMIZED) )
    {
        if ( s_chatOpen )
            CloseChat("the window lost the focus");
        else
        {
            // key-ups may not come back to an unfocused window: what was held is forgotten
            s_downScancodes.clear();
            s_suppressScancodes.clear();
            s_mouseDown = s_suppressMouse = 0;
        }
    }
    // a key pressed while the line was open: its repeats do not reach the game afterwards either
    if ( !s_chatOpen )
    {
        if ( e->type == SDL_KEYDOWN && e->key.repeat && s_heldScancodes.count(e->key.keysym.scancode) )
            return 0;
        if ( e->type == SDL_KEYUP )
            s_heldScancodes.erase(e->key.keysym.scancode);
        return 1;
    }
    switch ( e->type )
    {
    case SDL_KEYDOWN:
    {
        s_swallowed++;
        s_heldScancodes.insert(e->key.keysym.scancode);
        if ( e->key.repeat && e->key.keysym.sym != SDLK_BACKSPACE )
            return 0;
        const SDL_Keycode k = e->key.keysym.sym;
        if ( k == SDLK_ESCAPE )
            CloseChat("cancelled");
        else if ( k == SDLK_RETURN || k == SDLK_KP_ENTER )
        {
            if ( !s_chatText.empty() )
                s_chatSent.push_back(s_chatText);
            CloseChat("sent");
        }
        else if ( k == SDLK_BACKSPACE )
            Utf8PopBack(&s_chatText);
        return 0;
    }
    case SDL_KEYUP:
        s_heldScancodes.erase(e->key.keysym.scancode);
        return 1;   // releases reach the game: nothing stays held
    case SDL_TEXTINPUT:
    {
        const std::string in = e->text.text;
        for ( char c : in )
            if ( (unsigned char)c >= 0x20 && c != 0x7F && s_chatText.size() < P::CHAT_MAX )
                s_chatText += c;
        return 0;
    }
    case SDL_TEXTEDITING:
    case SDL_MOUSEWHEEL:
    case SDL_MOUSEBUTTONDOWN:
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_JOYBUTTONDOWN:
    case SDL_JOYHATMOTION:
        return 0;   // the line's: no game input while it is open
    default:
        return 1;
    }
}

// the key table's row of an ally action (src/ally_keys.h)
int AllySlot(int action)
{
    static const int slot[AllyKeys::COUNT] = {World::INPUT_BIND_ALLY_HELP, World::INPUT_BIND_ALLY_ATTACK,
                                             World::INPUT_BIND_ALLY_HOLD, World::INPUT_BIND_ALLY_TALK};
    return (action >= 0 && action < AllyKeys::COUNT) ? slot[action] : -1;
}

// a key code the player's key table gives to a game action other than the ally's (a button or a slider: a hotkey
// that shares the key wins by itself, the engine hands the frame the lowest hotkey id)
bool KeyTaken(NC_STACK_ypaworld *yw, int16_t kc)
{
    if ( !yw->_GameShell )
        return true;
    for ( size_t i = 1; i < yw->_GameShell->InputConfig.size(); i++ )
    {
        const auto &c = yw->_GameShell->InputConfig[i];
        // (the co-op ping's row too: it works only in a shared co-op mission, which never has an ally)
        if ( (int)i >= World::INPUT_BIND_ALLY_HELP && (int)i <= World::INPUT_BIND_COOP_PING )
            continue;
        if ( c.PKeyCode == kc || c.NKeyCode == kc )
            return true;
    }
    return false;
}

int AllyActionOfKey(NC_STACK_ypaworld *yw, int16_t k);

// the key that really reaches an ally action now (0 = none: unbound, or a game action has that key)
int16_t AllyKey(NC_STACK_ypaworld *yw, int action)
{
    if ( !yw || !yw->_GameShell || AllySlot(action) < 0 )
        return 0;
    const int16_t k = yw->_GameShell->InputConfig[AllySlot(action)].PKeyCode;
    if ( k <= 0 || (size_t)k >= Input::Engine.KeyTitle.size() || Input::Engine.KeyTitle.at(k).empty() )
        return 0;
    if ( Input::Engine.GetHotKeyID(k) >= 0 || KeyTaken(yw, k) || AllyActionOfKey(yw, k) != action )
        return 0;   // a game action has it (or an earlier ally row)
    return k;
}

// the ally action a key is bound to (the first row that has it), -1 = none
int AllyActionOfKey(NC_STACK_ypaworld *yw, int16_t k)
{
    if ( !yw || !yw->_GameShell || k <= 0 )
        return -1;
    for ( int a = 0; a < AllyKeys::COUNT; a++ )
        if ( yw->_GameShell->InputConfig[AllySlot(a)].PKeyCode == k )
            return a;
    return -1;
}

// the modifier state bits a modifier key sets by itself (0 for any other key)
unsigned OwnModifier(int16_t k)
{
    return k == Input::KC_SHIFT ? (unsigned)KMOD_SHIFT : k == Input::KC_CTRL ? (unsigned)KMOD_CTRL
         : k == Input::KC_ALT ? (unsigned)KMOD_ALT : 0u;
}

std::string AllyKeyName(NC_STACK_ypaworld *yw, int action)
{
    const int16_t k = AllyKey(yw, action);
    return k ? Input::Engine.KeyTitle.at(k) : std::string();
}

// "Your ally: 6 help me, 7 attack with me, 8 hold, T to talk." with the keys bound now (only those)
std::string KeysLine(NC_STACK_ypaworld *yw)
{
    static const int item[AllyKeys::COUNT] = {Locale::ADV_ALLY_KEY_HELP, Locale::ADV_ALLY_KEY_ATTACK,
                                             Locale::ADV_ALLY_KEY_HOLD, Locale::ADV_ALLY_KEY_TALK};
    std::vector<std::string> parts;
    for ( int a = 0; a < AllyKeys::COUNT; a++ )
    {
        const std::string k = AllyKeyName(yw, a);
        if ( !k.empty() )
            parts.push_back(AllyKeys::Fill(Adv(item[a]), k));
    }
    if ( parts.empty() )
        return Adv(Locale::ADV_ALLY_KEYS_NONE);
    return AllyKeys::Fill(Adv(Locale::ADV_ALLY_KEYS_LIST), AllyKeys::Join(parts, Adv(Locale::ADV_ALLY_KEY_SEP) + " "));
}

// the answer to words it does not understand, naming the request keys bound now
std::string UnknownLine(NC_STACK_ypaworld *yw)
{
    std::vector<std::string> keys;
    for ( int a = AllyKeys::HELP; a <= AllyKeys::HOLD; a++ )
        keys.push_back(AllyKeyName(yw, a));
    const std::string list = AllyKeys::Join(keys, Adv(Locale::ADV_ALLY_KEY_SEP) + " ");
    if ( list.empty() )
        return Adv(Locale::ADV_ALLY_REQ_UNKNOWN_NOKEYS);
    return AllyKeys::Fill(Adv(Locale::ADV_ALLY_REQ_UNKNOWN_KEYS), list);
}

// the keys as the log names them ("help=6 attack=7 hold=none talk=t")
std::string KeysForLog(NC_STACK_ypaworld *yw)
{
    static const char *const what[AllyKeys::COUNT] = {"help", "attack", "hold", "talk"};
    std::string out;
    for ( int a = 0; a < AllyKeys::COUNT; a++ )
    {
        const int16_t k = AllyKey(yw, a);
        out += std::string(a ? " " : "") + what[a] + "=" + (k ? Input::Engine.KeyNamesTable.at(k).Name : std::string("none"));
    }
    return out;
}

// ---------------------------------------------------------------- the ally
NC_STACK_yparobo *Ally(NC_STACK_ypaworld *yw)
{
    if ( !Relations::Any() || !yw || !yw->_userRobo || yw->_isNetGame )
        return nullptr;
    const int me = yw->_userRobo->_owner;
    NC_STACK_yparobo *first = nullptr;
    for ( NC_STACK_ypabact *u : yw->_unitsList )
        if ( u->_bact_type == BACT_TYPES_ROBO && u != yw->_userRobo && Alive(u) && Relations::Allied(me, u->_owner) )
        {
            if ( s.allyGid && u->_gid == s.allyGid )
                return static_cast<NC_STACK_yparobo *>(u);   // the station of this session, while it lives
            if ( !first )
                first = static_cast<NC_STACK_yparobo *>(u);
        }
    return first;
}

// the hooks speak only for the allied station of this session (another allied station is ignored)
bool IsAlly(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo)
{
    return yw && robo && yw->_userRobo && robo != yw->_userRobo && !yw->_isNetGame && s.allyGid &&
           robo->_gid == s.allyGid && Relations::Allied(yw->_userRobo->_owner, robo->_owner);
}

bool LinkAlive();
std::string Callsign()
{
    return Adv(LinkAlive() ? Locale::ADV_MATE_CALLSIGN : Locale::ADV_ALLY_CALLSIGN);
}

void Queue(int now, int prio, const std::string &text, const std::string &key, int quiet = SAME_LINE_QUIET,
           bool fromHelper = false)
{
    if ( text.empty() )
        return;
    if ( !key.empty() )
    {
        auto it = s.said.find(key);
        if ( it != s.said.end() && now >= it->second && now - it->second < quiet )
            return;
    }
    // a newer line of the same kind replaces an unshown older one
    for ( Line &l : s.pending )
        if ( !key.empty() && l.key == key )
        {
            l.t = now, l.text = text, l.prio = prio;
            return;
        }
    Line l;
    l.prio = prio;
    l.t = now;
    l.text = text;
    l.key = key;
    l.quiet = quiet;
    l.fromHelper = fromHelper;
    if ( (int)s.pending.size() >= PENDING_MAX )
    {
        // full: the least important (the oldest of those) goes, never a more important line for a less important one
        size_t worst = 0;
        for ( size_t k = 1; k < s.pending.size(); k++ )
            if ( s.pending[k].prio < s.pending[worst].prio ||
                 (s.pending[k].prio == s.pending[worst].prio && s.pending[k].t < s.pending[worst].t) )
                worst = k;
        if ( s.pending[worst].prio > prio )
            return;
        s.pending.erase(s.pending.begin() + worst);
    }
    s.pending.push_back(l);
}

void Show(NC_STACK_ypaworld *yw, const std::string &text, const char *src)
{
    const std::string full = Fmt(Locale::ADV_ALLY_LINE, Callsign(), text);
    if ( full.empty() )
        return;
    // rows that fit the ticker at 640x480 and the message log's row size
    TileMap *font = yw->_guiTiles[15];
    std::vector<std::string> rows = P::WrapRows(full, TICKER_WIDTH, TICKER_ROW_BYTES, [font](const std::string &r) {
        return font ? font->GetWidth(r) : (int)r.size() * 8;
    });
    std::string joined;
    for ( size_t k = 0; k < rows.size(); k++ )
        joined += (k ? "\n" : "") + rows[k];
    yw_arg159 msg;
    msg.unit = nullptr;
    msg.Priority = 60;
    msg.MsgID = 0;    // text only: no voice
    msg.txt = joined;
    yw->ypaworld_func159(&msg);
    if ( strcmp(src, "teammate") == 0 )   // the helper's words never go into the game's log or stdout
        printf("[ALLY] t=%d teammate line shown (%zu rows, %zu bytes)\n", yw->_timeStamp, rows.size(), full.size());
    else
        printf("[ALLY] t=%d %s (%zu rows): %s\n", yw->_timeStamp, src, rows.size(), full.c_str());
    fflush(stdout);
}

// one line at most every 6 s, the most important waiting line first; old ones go
void ShowNext(NC_STACK_ypaworld *yw)
{
    const int now = yw->_timeStamp;
    s.pending.erase(std::remove_if(s.pending.begin(), s.pending.end(),
                                   [now](const Line &l) { return now - l.t > PENDING_MAX_AGE || now < l.t; }),
                    s.pending.end());
    if ( s.pending.empty() || !s.gate.Ready(now) )
        return;
    size_t best = 0;
    for ( size_t k = 1; k < s.pending.size(); k++ )
        if ( s.pending[k].prio > s.pending[best].prio ||
             (s.pending[k].prio == s.pending[best].prio && s.pending[k].t > s.pending[best].t) )
            best = k;
    const Line l = s.pending[best];
    s.pending.erase(s.pending.begin() + best);
    Show(yw, l.text, l.fromHelper ? "teammate" : "line");
    s.gate.Shown(now);
    if ( !l.key.empty() )
        s.said[l.key] = now;
}

int SquadSize(NC_STACK_ypabact *sq)
{
    if ( !sq )
        return 0;
    int n = Alive(sq) ? 1 : 0;
    for ( NC_STACK_ypabact *k : sq->_kidList )
        n += Alive(k);
    return n;
}

const char *CommanderWord(NC_STACK_yparobo *a)
{
    switch ( a->_roboVehicleDuty )
    {
    case NC_STACK_yparobo::ROBOSTATE_BUILDCONQUER: return "conquer";
    case NC_STACK_yparobo::ROBOSTATE_BUILDDEFENSE: return "defence";
    case NC_STACK_yparobo::ROBOSTATE_BUILDRECON:   return "recon";
    case NC_STACK_yparobo::ROBOSTATE_BUILDROBO:    return "station_attack";
    default: break;
    }
    switch ( a->_roboBuildingDuty )
    {
    case NC_STACK_yparobo::ROBOSTATE_BUILDRADAR:   return "radar";
    case NC_STACK_yparobo::ROBOSTATE_BUILDPOWER:   return "power";
    case NC_STACK_yparobo::ROBOSTATE_BUILDSAFE:    return "safety";
    case NC_STACK_yparobo::ROBOSTATE_CHANGEPLACE:  return "change_place";
    default: break;
    }
    return nullptr;
}

// ---------------------------------------------------------------- the commander's desires (requests and plans)
void SaveBudgets(NC_STACK_yparobo *a)
{
    if ( s.budgetsSaved )
        return;
    s.base[0] = a->getROBO_epConquer();
    s.base[1] = a->getROBO_epDefense();
    s.base[2] = a->getROBO_epReconnoitre();
    s.base[3] = a->getROBO_epRobo();
    s.base[4] = a->getROBO_epPower();
    s.budgetsSaved = true;
}

// the level's budget, changed for a plan ("" = unchanged); through the commander's own budget setters
void ApplyDesires(NC_STACK_yparobo *a, const std::string &plan)
{
    if ( plan == s.appliedPlan )
        return;
    SaveBudgets(a);
    int c = s.base[0], d = s.base[1], r = s.base[2], o = s.base[3], p = s.base[4];
    if ( plan == "attack" )
        c = std::max(c, 80), o = std::max(o, 60);
    else if ( plan == "defend" )
        d = std::max(d, 90), c /= 2, o /= 2;
    else if ( plan == "expand" )
        c = std::max(c, 80), r = std::max(r, 50);
    else if ( plan == "build_up" )
        p = std::max(p, 80), c /= 2;
    else if ( plan == "hold" )
        c = 0, r = 0, o = 0;
    a->setROBO_epConquer(c);
    a->setROBO_epDefense(d);
    a->setROBO_epReconnoitre(r);
    a->setROBO_epRobo(o);
    a->setROBO_epPower(p);
    s.appliedPlan = plan;
    printf("[ALLY] desires: %s (conquer %d, defense %d, recon %d, station attack %d, power %d)\n",
           plan.empty() ? "the level's budget" : plan.c_str(), c, d, r, o, p);
}

#ifdef TEAMMATE_LINK_POSIX
// armed enemies in the 3x3 sectors around a station that this side sees now (the commander's own danger scan reads
// every unit; the teammate is told only what its side sees)
bool SeenDanger(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *station, int side)
{
    for ( int i = -1; i <= 1; i++ )
        for ( int j = -1; j <= 1; j++ )
        {
            const Common::Point p = station->_cellId + Common::Point(i, j);
            if ( !yw->IsGamePlaySector(p) )
                continue;
            for ( NC_STACK_ypabact *u : yw->SectorAt(p).unitsList )
                if ( !Relations::Friendly(u->_owner, side) && Alive(u) && u->_weapon != -1 && u->_mgun != -1 &&
                     Orders::SideSees(yw, u, side) )
                    return true;
        }
    return false;
}
#endif

// ---------------------------------------------------------------- teammate link
struct Reaped     // a helper that was told to stop: reaped when it exits, killed if it does not within 2 s
{
    int pid = -1;
    uint32_t killAt = 0;
};
std::vector<Reaped> s_reap;

struct Link
{
    bool tried = false;       // this mission
    bool alive = false;
    int pid = -1;
    int in = -1, out = -1;    // game writes to `in` (the helper's stdin), reads `out` (its stdout)
    P::OutQueue outq;         // whole lines to the helper, bounded (bytes, lines); the oldest unstarted goes first
    std::string rbuf;
    bool discarding = false;  // inside an over-long line: drop up to its newline
    int sid = 0, cid = 0, resultN = 0;
    int nextSnapT = 0, lastPollT = -1000;
    std::vector<P::Table> tables;
    std::map<uint32_t, int> sIds;  // squad leader gid -> S id (stable)
    int nextS = 1;
    std::vector<P::ResultLine> results;
    std::map<int, std::pair<int, int>> tagToSidI; // order tag -> (sid, i)
    std::map<int, std::string> tagCmd;
    std::map<int, int> openChats;  // chat id -> game time it was written; not answered yet (a reply must name one)
    int tagNext = 1;
    int buildReadyAt = 0, beamReadyAt = 0;
    P::PlanGuard guard;
    std::string planName;
    int planSince = 0;
    // log throttle: at most 40 lines in 10 s of game time
    int logWindowT = 0, logLines = 0, logSuppressed = 0;
    // counters for the log
    int snaps = 0, skipped = 0, maxBytes = 0, decisions = 0, stale = 0, unknownSid = 0, rubbish = 0, floods = 0,
        says = 0, sayDropped = 0, sayTemplate = 0, accepted = 0, refused = 0, overlong = 0;
} L;

bool LinkAlive() { return L.alive; }

int s_nowForLog = 0;
void LinkLog(const char *fmt, ...)
{
    if ( s_nowForLog - L.logWindowT >= 10000 || s_nowForLog < L.logWindowT )
    {
        if ( L.logSuppressed )
            printf("[MATE] (%d log lines left out in the last 10 s)\n", L.logSuppressed);
        L.logWindowT = s_nowForLog;
        L.logLines = 0;
        L.logSuppressed = 0;
    }
    if ( ++L.logLines > 40 )
    {
        L.logSuppressed++;
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    printf("[MATE] ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

void ReapTick(bool final)
{
#ifdef TEAMMATE_LINK_POSIX
    for ( auto it = s_reap.begin(); it != s_reap.end(); )
    {
        int st = 0;
        const pid_t r = waitpid(it->pid, &st, WNOHANG);
        if ( r == it->pid || (r < 0 && errno == ECHILD) )
        {
            if ( r == it->pid )
                printf("[MATE] helper %d ended (%s %d)\n", it->pid, WIFEXITED(st) ? "exit" : "signal",
                       WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? WTERMSIG(st) : 0);
            it = s_reap.erase(it);
            continue;
        }
        if ( final || SDL_GetTicks() >= it->killAt )
        {
            kill(it->pid, SIGKILL);
            if ( final )
            {
                waitpid(it->pid, &st, 0);   // after SIGKILL this returns at once
                it = s_reap.erase(it);
                continue;
            }
        }
        ++it;
    }
#else
    (void)final;
#endif
}

#ifdef TEAMMATE_LINK_POSIX
ssize_t SafeWrite(int fd, const void *p, size_t n);
#endif

void LinkClose(const char *why)
{
#ifdef TEAMMATE_LINK_POSIX
    if ( L.alive && L.in >= 0 && L.outq.Empty() )
    {
        const char bye[] = "{\"type\":\"bye\"}\n";
        ssize_t r = SafeWrite(L.in, bye, sizeof(bye) - 1);   // never a SIGPIPE, also at the game's closing
        (void)r;
    }
    if ( L.in >= 0 )
        close(L.in);
    if ( L.out >= 0 )
        close(L.out);
    if ( L.pid > 0 )
    {
        kill(L.pid, SIGTERM);   // it also reads the end of its input
        Reaped r;
        r.pid = L.pid;
        r.killAt = SDL_GetTicks() + 2000;
        s_reap.push_back(r);
    }
#endif
    if ( L.alive || L.pid > 0 )   // always printed (not limited like the other link lines)
        printf("[MATE] closed (%s): snapshots %d (skipped %d, largest %d bytes), lines to the helper dropped %d, decisions %d "
                "(stale %d, unknown snapshot %d), commands accepted %d refused %d, helper lines %d (shown as the plan's "
                "line or not at all %d, dropped %d), rubbish lines %d, over-long %d, flood drops %d\n",
                why, L.snaps, L.skipped, L.maxBytes, L.outq.dropped, L.decisions, L.stale, L.unknownSid, L.accepted,
                L.refused, L.says, L.sayTemplate, L.sayDropped, L.rubbish, L.overlong, L.floods);
    if ( L.logSuppressed )
        printf("[MATE] (%d log lines left out in the last 10 s)\n", L.logSuppressed);
    fflush(stdout);
    L.alive = false;
    L.in = L.out = -1;
    L.pid = -1;
    Orders::Cancel(Orders::SRC_TEAMMATE);   // its queued orders go with it
    L.tagToSidI.clear();
    L.tagCmd.clear();
}

#ifdef TEAMMATE_LINK_POSIX
// UA_MATE_CMD split on spaces (no shell, no quoting), at most 16 words, the program an absolute path (no PATH search);
// never anything from chat or from the helper
bool HelperArgv(std::vector<std::string> *argv)
{
    const char *c = getenv("UA_MATE_CMD");
    if ( !c || !*c )
        return false;
    std::string w;
    for ( char ch : std::string(c) + " " )
    {
        if ( ch == ' ' )
        {
            if ( !w.empty() )
                argv->push_back(w), w.clear();
        }
        else
            w += ch;
    }
    return !argv->empty() && argv->size() <= 16 && (*argv)[0][0] == '/';
}

bool CloExec(int fd)
{
    const int f = fcntl(fd, F_GETFD);
    return f >= 0 && fcntl(fd, F_SETFD, f | FD_CLOEXEC) == 0;
}
bool NonBlock(int fd)
{
    const int f = fcntl(fd, F_GETFL);
    return f >= 0 && fcntl(fd, F_SETFL, f | O_NONBLOCK) == 0;
}

// the helper process: stdin/stdout = the pipes, stderr = /dev/null, no other descriptor, its folder, a small fixed
// environment, the default signal handling; started directly (no shell, no PATH search)
pid_t SpawnHelper(std::vector<std::string> &args, const char *dir, int childIn, int childOut)
{
    std::vector<char *> av;
    for ( std::string &a : args )
        av.push_back(&a[0]);
    av.push_back(nullptr);
    static char env0[] = "PATH=/usr/bin:/bin", env1[] = "PYTHONIOENCODING=utf-8", env2[] = "PYTHONDONTWRITEBYTECODE=1";
    char *envp[] = {env0, env1, env2, nullptr};
#if defined(__APPLE__)
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    posix_spawn_file_actions_init(&fa);
    posix_spawnattr_init(&at);
    posix_spawn_file_actions_adddup2(&fa, childIn, 0);
    posix_spawn_file_actions_adddup2(&fa, childOut, 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    if ( dir && *dir )
        posix_spawn_file_actions_addchdir_np(&fa, dir);
    sigset_t none, def;
    sigemptyset(&none);
    sigemptyset(&def);
    sigaddset(&def, SIGPIPE);
    posix_spawnattr_setsigmask(&at, &none);
    posix_spawnattr_setsigdefault(&at, &def);
    // only 0, 1, 2 reach the helper: every other descriptor of the game is closed in it
    posix_spawnattr_setflags(&at, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = -1;
    const int r = posix_spawn(&pid, av[0], &fa, &at, av.data(), envp);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    return r == 0 ? pid : -1;
#else
    const pid_t pid = fork();
    if ( pid != 0 )
        return pid;
    // the child: only async-signal-safe calls until execve (which never falls back to a shell)
    prctl(PR_SET_PDEATHSIG, SIGKILL);   // the game gone in any way: the helper goes too
    dup2(childIn, 0);
    dup2(childOut, 1);
    const int nul = open("/dev/null", O_WRONLY);
    if ( nul >= 0 )
        dup2(nul, 2);
#ifdef SYS_close_range
    if ( syscall(SYS_close_range, 3, ~0U, 0) != 0 )
#endif
        for ( int fd = 3; fd < 65536; fd++ )
            close(fd);
    signal(SIGPIPE, SIG_DFL);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, nullptr);
    if ( dir && *dir && chdir(dir) != 0 )
        _exit(126);
    execve(av[0], av.data(), envp);
    _exit(127);
#endif
}

// a write that never raises SIGPIPE in the game (macOS: F_SETNOSIGPIPE on the descriptor; Linux: the signal is
// blocked for this thread around the write and a pending one taken away)
ssize_t SafeWrite(int fd, const void *p, size_t n)
{
#if defined(__APPLE__)
    return write(fd, p, n);
#else
    sigset_t pipeSet, old;
    sigemptyset(&pipeSet);
    sigaddset(&pipeSet, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipeSet, &old);
    const ssize_t r = write(fd, p, n);
    const int err = errno;
    if ( r < 0 && err == EPIPE )
    {
        const struct timespec zero = {0, 0};
        sigtimedwait(&pipeSet, nullptr, &zero);
    }
    pthread_sigmask(SIG_SETMASK, &old, nullptr);
    errno = err;
    return r;
#endif
}
#endif

void LinkStart(NC_STACK_ypaworld *yw, NC_STACK_yparobo *ally)
{
    L.tried = true;
#ifndef UA_TEST_HOOKS
    (void)yw;
    (void)ally;   // release builds: no link at all (a private test tool for now)
#else
    const char *on = getenv("UA_MATE");
    if ( !on || atoi(on) != 1 )
        return;   // off: nothing spawned, nothing allocated
#ifndef TEAMMATE_LINK_POSIX
    (void)yw;
    (void)ally;
    LinkLog("not available on this system");
#else
    std::vector<std::string> args;
    if ( !HelperArgv(&args) )
    {
        LinkLog("not started: UA_MATE_CMD must name the program by its full path, at most 16 words");
        return;
    }
    int toChild[2] = {-1, -1}, fromChild[2] = {-1, -1};
    bool ok;
#if defined(__APPLE__)
    // no pipe2 here: close-on-exec is set right away (the helper itself only ever gets 0, 1, 2)
    ok = pipe(toChild) == 0 && pipe(fromChild) == 0;
    for ( int fd : {toChild[0], toChild[1], fromChild[0], fromChild[1]} )
        ok = ok && CloExec(fd);
#else
    ok = pipe2(toChild, O_CLOEXEC) == 0 && pipe2(fromChild, O_CLOEXEC) == 0;
#endif
    // the game's ends never wait
    ok = ok && NonBlock(toChild[1]) && NonBlock(fromChild[0]);
#ifdef F_SETNOSIGPIPE
    ok = ok && fcntl(toChild[1], F_SETNOSIGPIPE, 1) == 0;
#endif
    pid_t pid = -1;
    if ( ok )
        pid = SpawnHelper(args, getenv("UA_MATE_DIR"), toChild[0], fromChild[1]);
    for ( int fd : {toChild[0], fromChild[1]} )
        if ( fd >= 0 )
            close(fd);
    if ( !ok || pid <= 0 )
    {
        for ( int fd : {toChild[1], fromChild[0]} )
            if ( fd >= 0 )
                close(fd);
        LinkLog("not started: %s", ok ? "the helper could not be started" : "the pipes could not be set up");
        return;   // the commander plays on
    }
    L.in = toChild[1];
    L.out = fromChild[0];
    L.pid = pid;
    L.alive = true;
    L.nextSnapT = yw->_timeStamp;
    SaveBudgets(ally);
    L.outq.Push(P::EncodeHello(Adv(Locale::ADV_MATE_CALLSIGN), ally->_owner, Faction(ally->_owner), yw->_userRobo->_owner,
                               Faction(yw->_userRobo->_owner), yw->_levelInfo.MapName, 4000) + "\n");
    LinkLog("started: pid %d, %zu words", (int)pid, args.size());
#endif
#endif
}

#ifdef TEAMMATE_LINK_POSIX
// write what fits without waiting, at most 16 KB a frame; the rest goes on a later frame
void LinkFlush()
{
    size_t budget = 16384;
    while ( L.alive && !L.outq.Empty() && budget > 0 )
    {
        const ssize_t n = SafeWrite(L.in, L.outq.Data(), std::min(L.outq.Left(), budget));
        if ( n > 0 )
        {
            L.outq.Wrote((size_t)n);
            budget -= std::min(budget, (size_t)n);
        }
        else if ( n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) )
            return;
        else
        {
            LinkClose("the helper stopped reading");
            return;
        }
    }
}
#endif

void Send(const std::string &line, int tag = 0)
{
    if ( L.alive )
        L.outq.Push(line + "\n", tag);   // bounded: the oldest unstarted line goes when it is full (counted)
}

// ---------------------------------------------------------------- the snapshot (only what the allied side sees)
#ifdef TEAMMATE_LINK_POSIX
// a unit's kind in the words the helper knows (the vehicle names of the scripts mean nothing to it)
const char *KindWord(int bactType)
{
    switch ( bactType )
    {
    case BACT_TYPES_TANK:  return "tank";
    case BACT_TYPES_CAR:   return "jeep";
    case BACT_TYPES_FLYER: return "flyer";
    case BACT_TYPES_BACT:  return "heli";
    case BACT_TYPES_UFO:   return "glider";
    default:               return "unit";
    }
}
#endif

// enemy units in a sector that this side sees now
int SeenDefenders(NC_STACK_ypaworld *yw, const cellArea &c, int me)
{
    if ( !Orders::SideSeesCell(c.view_mask, me) )
        return 0;
    int n = 0;
    for ( NC_STACK_ypabact *u : c.unitsList )
        if ( Alive(u) && u->_bact_type != BACT_TYPES_ROBO && u->_owner && !Relations::Friendly(me, u->_owner) &&
             Orders::SideSees(yw, u, me) )
            n++;
    return n;
}

#ifdef TEAMMATE_LINK_POSIX // the link's own parts: only where it can run
// Every field and the rule it follows (also in the evidence):
//   me.*            our own station: own data; under_attack only from enemies this side sees next to it
//   player.*        the allied (human) station: its sector and whether it lives (allies share that); under_attack
//                   only from enemies this side sees next to it
//   commander       our commander's own last decision
//   flags           station_attacked = me.under_attack; power_low = our own energy; enemy_station_seen from `seen`
//   squads          ours; a target sector only while this side sees the target (a sector target always: our order)
//   seen            enemy stations / squads / power stations in a sector in this side's sight, the unit not hidden
//   facts           made only from the fields above (a dead player station: no sector)
//   cands           attack: from `seen`; defend: our station, the living player station; expand: free sectors in
//                   sight; build: sites next to our station in sight; beam: none (the commander's site choice reads
//                   sectors this side does not see)
//   units           ours; results, cooldowns: ours
void BuildSnapshot(NC_STACK_ypaworld *yw, NC_STACK_yparobo *a, P::Snapshot *sn)
{
    const int me = a->_owner;
    const uint8_t sight = (uint8_t)Relations::SightMask(me);
    sn->sid = ++L.sid;
    sn->t = yw->_timeStamp;
    sn->me.owner = me;
    sn->me.faction = Faction(me);
    sn->me.hasStation = true;
    sn->me.x = a->_cellId.x, sn->me.y = a->_cellId.y;
    sn->me.energy = a->getROBO_battVehicle();
    sn->me.reserve = a->_energy_max / 5;
    sn->me.underAttack = SeenDanger(yw, a, me);
    NC_STACK_yparobo *pl = static_cast<NC_STACK_yparobo *>(yw->_userRobo);
    sn->player.owner = pl->_owner;
    sn->player.faction = Faction(pl->_owner);
    sn->player.hasStation = Alive(pl);
    sn->player.x = pl->_cellId.x, sn->player.y = pl->_cellId.y;
    sn->player.underAttack = sn->player.hasStation && SeenDanger(yw, pl, me);
    if ( const char *w = CommanderWord(a) )
        s.lastDuty = w;
    sn->commander = s.lastDuty;
    sn->fStationAttacked = sn->me.underAttack;
    sn->fPowerLow = a->_energy < a->_energy_max / 4;
    if ( !L.planName.empty() )
    {
        sn->plan.set = true;
        sn->plan.name = L.planName;
        sn->plan.sinceMs = yw->_timeStamp - L.planSince;
        sn->plan.target = 0;
    }

    int factN = 0;
    auto fact = [&](const std::string &t) { P::Fact f; f.id = ++factN; f.text = t; sn->facts.push_back(f); return f.id; };
    int candN = 0;
    // the target as offered (gid of an advertised unit, the sector's owner and purpose): checked again when it runs
    uint32_t tGid = 0;
    int tOwner = -1, tPurpose = -1;
    auto cand = [&](const char *act, int x, int y, const std::string &label, int f, int dist, int foes, int cost,
                    const char *kind, int btype) {
        const uint32_t g = tGid;
        const int o = tOwner, pu = tPurpose;
        tGid = 0, tOwner = -1, tPurpose = -1;
        if ( candN >= 10 )
            return;
        P::Cand c;
        c.id = ++candN;
        c.act = act;
        c.x = x, c.y = y;
        c.label = label;
        if ( f )
            c.facts.push_back(f);
        c.dist = dist, c.foes = foes, c.cost = cost;
        if ( kind )
            c.kind = kind;
        c.buildType = btype;
        c.gid = g, c.owner = o, c.purpose = pu;
        sn->cands.push_back(c);
    };

    char b[160];
    snprintf(b, sizeof(b), "Our energy for new squads and buildings: %d, reserve %d.", sn->me.energy, sn->me.reserve);
    fact(b);
    snprintf(b, sizeof(b), "Our host station is at %s%s.", SecText(a->_cellId).c_str(),
             sn->me.underAttack ? " with enemies next to it" : ", no enemies seen next to it");
    const int fOwn = fact(b);
    if ( sn->fPowerLow )
        fact("Our host station's own energy is below a quarter of its maximum.");   // every true flag is a fact too
    int fPlayer = 0;
    if ( sn->player.hasStation )
    {
        snprintf(b, sizeof(b), "The player's host station is at %s%s.", SecText(pl->_cellId).c_str(),
                 sn->player.underAttack ? " with enemies next to it" : "");
        fPlayer = fact(b);
    }
    else
        fact("The player's host station is gone.");

    // squads (ours; S ids stable, at most 999 in a mission)
    for ( NC_STACK_ypabact *c : a->_kidList )
    {
        if ( c->_bact_type == BACT_TYPES_GUN || !Alive(c) || c->_owner != me )
            continue;
        auto it = L.sIds.find(c->_gid);
        int id = it != L.sIds.end() ? it->second : 0;
        if ( !id && L.nextS <= 999 )
            id = L.sIds[c->_gid] = L.nextS++;
        if ( !id )
            continue;
        P::Squad q;
        q.id = id;
        q.type = KindWord(c->_bact_type);
        q.n = SquadSize(c);
        q.x = c->_cellId.x, q.y = c->_cellId.y;
        q.health = c->_energy_max > 0 ? std::max(0, std::min(100, c->_energy * 100 / c->_energy_max)) : 100;
        if ( c->_primTtype == BACT_TGT_TYPE_CELL && c->_primT.pcell )
        {
            q.hasTarget = true;
            q.tx = c->_primT.pcell->CellId.x, q.ty = c->_primT.pcell->CellId.y;
            // the sector's owner only when this side sees that sector; else just "move"
            q.task = Orders::SideSeesCell(c->_primT.pcell->view_mask, me) && !Relations::Friendly(me, c->_primT.pcell->owner)
                   ? "attack" : "move";
        }
        else if ( c->_primTtype == BACT_TGT_TYPE_UNIT && c->_primT.pbact )
        {
            q.task = "attack";
            if ( Orders::SideSees(yw, c->_primT.pbact, me) )
            {
                q.hasTarget = true;
                q.tx = c->_primT.pbact->_cellId.x, q.ty = c->_primT.pbact->_cellId.y;
            }
        }
        sn->squads.push_back(q);
        if ( sn->squads.size() >= 12 )
            break;
    }
    // the ids of squads that are gone are forgotten (a new squad never reuses one)
    for ( auto it = L.sIds.begin(); it != L.sIds.end(); )
    {
        bool live = false;
        for ( NC_STACK_ypabact *c : a->_kidList )
            live = live || (c->_gid == it->first && Alive(c));
        it = live ? std::next(it) : L.sIds.erase(it);
    }

    // what this side sees: enemy stations, squads and power stations, seen now
    std::vector<P::Thing> things;
    auto thing = [&](const NC_STACK_ypabact *u, const char *kind) {
        P::Thing t;
        t.owner = u->_owner;
        t.faction = Faction(u->_owner);
        t.kind = kind;
        t.x = u->_cellId.x, t.y = u->_cellId.y;
        t.viewMask = yw->SectorAt(u->_cellId).view_mask;
        t.hidden = !Orders::SideSees(yw, u, me);
        t.gid = u->_gid;
        t.dist = Cheb(a->_cellId, u->_cellId);
        things.push_back(t);
    };
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        if ( r->_bact_type != BACT_TYPES_ROBO || !Alive(r) || Relations::Friendly(me, r->_owner) )
            continue;
        if ( yw->IsGamePlaySector(r->_cellId) )
            thing(r, "station");
        for ( NC_STACK_ypabact *c : r->_kidList )
            if ( c->_bact_type != BACT_TYPES_GUN && Alive(c) && yw->IsGamePlaySector(c->_cellId) )
                thing(c, "squad");
    }
    std::vector<Common::Point> best;   // the two nearest free sectors in sight
    auto nearer = [&](const Common::Point &u, const Common::Point &v) {
        const int du = Cheb(a->_cellId, u), dv = Cheb(a->_cellId, v);
        return du != dv ? du < dv : (u.y != v.y ? u.y < v.y : u.x < v.x);
    };
    for ( int y = 0; y < yw->_mapSize.y; y++ )
        for ( int x = 0; x < yw->_mapSize.x; x++ )
        {
            const Common::Point p(x, y);
            if ( !yw->IsGamePlaySector(p) )
                continue;
            const cellArea &c = yw->SectorAt(p);
            if ( c.owner == me )
                sn->me.sectors++;
            if ( !(c.view_mask & sight) )
                continue;   // only sectors in this side's sight below
            if ( c.PurposeType == cellArea::PT_POWERSTATION && c.owner && !Relations::Friendly(me, c.owner) )
            {
                P::Thing t;
                t.owner = c.owner;
                t.faction = Faction(c.owner);
                t.kind = "power";
                t.x = x, t.y = y;
                t.viewMask = c.view_mask;
                t.dist = Cheb(a->_cellId, p);
                things.push_back(t);
            }
            if ( c.owner == 0 && c.PurposeType == cellArea::PT_NONE )
            {
                best.push_back(p);
                std::sort(best.begin(), best.end(), nearer);
                if ( best.size() > 2 )
                    best.pop_back();
            }
        }
    sn->seen = P::PickSeen(things, sight, (uint8_t)Relations::SightMask(me) | (uint8_t)(1 << me), 12);
    for ( const P::Seen &e : sn->seen )
    {
        sn->fEnemyStationSeen = sn->fEnemyStationSeen || e.kind == "station";
        const int foes = SeenDefenders(yw, yw->SectorAt(e.x, e.y), me);
        const int dist = Cheb(a->_cellId, Common::Point(e.x, e.y));
        if ( e.kind == "power" )
        {
            snprintf(b, sizeof(b), "%s power station at %s: %s, %d sectors from our station.", e.faction.c_str(),
                     SecText(e.x, e.y).c_str(), foes ? (std::to_string(foes) + " defenders seen").c_str() : "no defenders seen",
                     dist);
            const int f = fact(b);
            const cellArea &pc = yw->SectorAt(e.x, e.y);
            tOwner = pc.owner, tPurpose = pc.PurposeType;   // the same owner's power station must still be there
            cand("attack", e.x, e.y, "the " + e.faction + " power station at " + SecText(e.x, e.y), f, dist, foes, -1, nullptr, -1);
        }
        else if ( e.kind == "station" )
        {
            snprintf(b, sizeof(b), "%s host station at %s, %d sectors from our station.", e.faction.c_str(),
                     SecText(e.x, e.y).c_str(), dist);
            const int f = fact(b);
            tGid = e.gid;   // that host station must still be there, seen
            cand("attack", e.x, e.y, "the " + e.faction + " host station at " + SecText(e.x, e.y), f, dist, foes, -1, nullptr, -1);
        }
        else if ( sn->facts.size() < 18 )
        {
            snprintf(b, sizeof(b), "%s squad at %s, %d sectors from our station.", e.faction.c_str(), SecText(e.x, e.y).c_str(), dist);
            fact(b);
        }
    }
    cand("defend", a->_cellId.x, a->_cellId.y, "our host station at " + SecText(a->_cellId), fOwn, 0, -1, -1, nullptr, -1);
    if ( sn->player.hasStation )
        cand("defend", pl->_cellId.x, pl->_cellId.y, "the player's host station at " + SecText(pl->_cellId), fPlayer,
             Cheb(a->_cellId, pl->_cellId), -1, -1, nullptr, -1);
    for ( const Common::Point &p : best )
    {
        const int dist = Cheb(a->_cellId, p);
        snprintf(b, sizeof(b), "Free sector at %s, %d sectors from our station.", SecText(p).c_str(), dist);
        const int f = fact(b);
        tOwner = 0, tPurpose = cellArea::PT_NONE;   // still free
        cand("expand", p.x, p.y, "the free sector at " + SecText(p), f, dist, 0, -1, nullptr, -1);
    }
    // build sites next to the station that this side sees, one per kind the commander would build
    static const char *const kinds[3] = {"power", "flak", "radar"};
    static const char *const kindWords[3] = {"power station", "flak station", "radar station"};
    for ( int k = 0; k < 3; k++ )
    {
        const int proto = a->BestBuilding(k);
        if ( proto < 0 || (size_t)proto >= yw->_buildProtos.size() )
            continue;
        bool done = false;
        for ( int dy = -1; dy <= 1 && !done; dy++ )
            for ( int dx = -1; dx <= 1 && !done; dx++ )
            {
                const Common::Point p(a->_cellId.x + dx, a->_cellId.y + dy);
                if ( (!dx && !dy) || !yw->IsGamePlaySector(p) )
                    continue;
                const cellArea &c = yw->SectorAt(p);
                if ( !(c.view_mask & sight) || c.PurposeType != cellArea::PT_NONE || (c.owner && c.owner != me) )
                    continue;
                const int cost = (int)(yw->sub_4498F4() * yw->_buildProtos[proto].Energy);
                snprintf(b, sizeof(b), "Free build site at %s next to our station; a %s costs %d.", SecText(p).c_str(),
                         kindWords[k], cost);
                const int f = fact(b);
                tOwner = c.owner, tPurpose = cellArea::PT_NONE;   // the site still free, the same owner
                cand("build", p.x, p.y, std::string("a ") + kindWords[k] + " at " + SecText(p), f, 1, -1, cost, kinds[k], proto);
                done = true;
            }
    }
    // vehicle types this station can make
    int un = 0;
    for ( size_t i = 0; i < yw->_vhclProtos.size() && un < 6; i++ )
    {
        const World::TVhclProto &v = yw->_vhclProtos[i];
        if ( !(v.disable_enable_bitmask & (1 << me)) || v.energy <= 0 )
            continue;
        P::Unit u;
        u.id = ++un;
        u.name = KindWord(v.model_id);
        u.cost = (int)(yw->sub_4498F4() * 2 * v.energy);
        u.vtype = (int)i;
        sn->units.push_back(u);
    }
    for ( const P::ResultLine &r : L.results )
        sn->results.push_back(r);
    sn->buildMs = std::max(0, L.buildReadyAt - yw->_timeStamp);
    sn->beamMs = std::max(0, L.beamReadyAt - yw->_timeStamp);
}
#endif

void AddResult(int sid, int i, const std::string &cmd, bool ok, const std::string &why)
{
    P::ResultLine r;
    r.n = ++L.resultN;
    r.sid = sid;
    r.i = i;
    r.cmd = cmd;
    r.ok = ok;
    r.why = why;
    L.results.push_back(r);
    if ( L.results.size() > 8 )
        L.results.erase(L.results.begin());
    if ( ok )
        L.accepted++;
    else
        L.refused++;
    LinkLog("result n=%d sid=%d i=%d %s %s%s", r.n, sid, i, cmd.c_str(), ok ? "ok" : "refused: ", ok ? "" : why.c_str());
}

#ifdef TEAMMATE_LINK_POSIX
// a whitelisted command name for the logs, else "?" (nothing the helper wrote reaches a log line)
const char *CmdName(const std::string &c)
{
    static const char *const k[] = {"send_squad", "new_squad", "build", "beam_station", "set_aggression"};
    for ( const char *x : k )
        if ( c == x )
            return x;
    return "?";
}

void OnDecision(NC_STACK_ypaworld *yw, NC_STACK_yparobo *a, const P::JVal &v)
{
    L.decisions++;
    P::Decision d;
    std::string why;
    if ( !P::ParseDecision(v, &d, &why) )
    {
        L.rubbish++;
        LinkLog("decision refused: %s", why.c_str());   // fixed texts only
        return;
    }
    P::GameState g;
    g.now = yw->_timeStamp;
    g.energy = a->getROBO_battVehicle();
    g.reserve = a->_energy_max / 5;
    g.buildReadyAt = L.buildReadyAt;
    g.beamReadyAt = L.beamReadyAt;
    for ( const auto &kv : L.tagCmd )
    {
        g.buildPending += kv.second == "build";
        g.beamPending += kv.second == "beam_station";
    }
    g.queueRoom = std::max(0, (int)P::QUEUE_MAX - (int)L.tagToSidI.size());
    g.underAttack = SeenDanger(yw, a, a->_owner);
    g.playerHold = s.holdUntil >= 0;
    g.tables = L.tables;
    for ( NC_STACK_ypabact *c : a->_kidList )
    {
        if ( c->_bact_type == BACT_TYPES_GUN || !Alive(c) || c->_owner != a->_owner )
            continue;
        auto it = L.sIds.find(c->_gid);
        if ( it == L.sIds.end() )
            continue;
        P::SquadRef r;
        r.id = it->second;
        r.gid = c->_gid;
        r.byPlayer = false; // the allied station's squads are its commander's: the player never makes them
        g.squads.push_back(r);
    }
    std::vector<P::Checked> out;
    P::Verdict vd = P::CheckDecision(d, g, &out);
    if ( vd != P::V_OK )
    {
        (vd == P::V_STALE ? L.stale : vd == P::V_UNKNOWN_SID ? L.unknownSid : L.rubbish)++;
        LinkLog("decision on snapshot %d dropped: %s", d.sid,
                vd == P::V_STALE ? "stale" : vd == P::V_UNKNOWN_SID ? "unknown snapshot" : "a cited fact is not in it");
        for ( size_t i = 0; i < d.commands.size(); i++ )
        {
            const P::JVal *c = d.commands[i].Get("cmd");
            AddResult(d.sid, (int)i, c && c->IsStr() ? CmdName(c->s) : "?", false, vd == P::V_STALE ? "stale" : "not_allowed");
        }
        return;
    }
    // the plan: our own station first, no flip within 8 s (PlanGuard)
    bool changed = false;
    const char *guardWhy = "";
    const std::string plan = L.guard.Decide(d.plan, yw->_timeStamp, g.underAttack, &changed, &guardWhy);
    if ( changed )
    {
        L.planName = plan;
        L.planSince = yw->_timeStamp;
    }
    LinkLog("decision on snapshot %d: asked %s, in force %s%s%s", d.sid, d.plan.c_str(), plan.c_str(),
            *guardWhy ? " - " : "", guardWhy);
    // the commands are checked against the plan in force (a kept plan refuses commands that only fit the asked one)
    if ( plan != d.plan )
    {
        P::Decision kept = d;
        kept.plan = plan;
        vd = P::CheckDecision(kept, g, &out);
    }
    for ( const P::Checked &c : out )
    {
        if ( !c.ok )
        {
            AddResult(d.sid, c.i, CmdName(c.cmd.cmd), false, c.why);
            continue;
        }
        Orders::Order o;
        o.owner = a->_owner;
        o.stationGid = a->_gid;
        o.source = Orders::SRC_TEAMMATE;
        o.reserve = g.reserve;
        o.tag = L.tagNext++;
        o.decidedT = d.t;
        o.maxAgeMs = P::STALE_MS;   // checked again when it runs
        const int intent = c.cand.act == "attack" ? Orders::I_ATTACK : c.cand.act == "defend" ? Orders::I_DEFEND
                         : c.cand.act == "expand" ? Orders::I_EXPAND : Orders::I_NONE;
        o.targetGid = c.cand.gid;
        o.targetOwner = c.cand.owner;
        o.targetPurpose = c.cand.purpose;
        if ( c.cmd.cmd == "send_squad" )
            o.act = Orders::A_MOVE, o.squad = c.squadGid, o.sx = c.cand.x, o.sy = c.cand.y, o.intent = intent;
        else if ( c.cmd.cmd == "new_squad" )
            o.act = Orders::A_NEW, o.type = c.unit.vtype, o.count = c.cmd.count, o.sx = c.cand.x, o.sy = c.cand.y, o.intent = intent;
        else if ( c.cmd.cmd == "build" )
            o.act = Orders::A_BUILD, o.type = c.cand.buildType, o.sx = c.cand.x, o.sy = c.cand.y;
        else if ( c.cmd.cmd == "beam_station" )
            o.act = Orders::A_BEAM, o.sx = c.cand.x, o.sy = c.cand.y;
        else
            o.act = Orders::A_AGGR, o.squad = c.squadGid, o.level = c.cmd.level;
        L.tagToSidI[o.tag] = {d.sid, c.i};
        L.tagCmd[o.tag] = c.cmd.cmd;
        if ( !Orders::Push(o) )
        {
            L.tagToSidI.erase(o.tag);
            L.tagCmd.erase(o.tag);
            AddResult(d.sid, c.i, c.cmd.cmd, false, "queue_full");
        }
#ifdef UA_TEST_HOOKS
        else if ( s_testHoldAfter && (o.intent == Orders::I_ATTACK || o.intent == Orders::I_EXPAND) )
        {
            // test aid "holdafter": the player's hold on the frame after an accepted attack or expansion
            s_testHoldAfter = false;
            s_requestKeys.push_back(3);
            printf("[ALLY] t=%d test aid: hold on the next frame after accepted order %d (%s)\n", yw->_timeStamp, o.tag,
                   c.cmd.cmd.c_str());
        }
#endif
    }
}

// the plan in force as a fixed line (what is shown when the helper's own sentence is refused)
std::string PlanLine()
{
    const std::string &p = L.planName;
    const int id = p == "attack" ? Locale::ADV_MATE_PLAN_ATTACK : p == "defend" ? Locale::ADV_MATE_PLAN_DEFEND
                 : p == "expand" ? Locale::ADV_MATE_PLAN_EXPAND : p == "build_up" ? Locale::ADV_MATE_PLAN_BUILD
                 : p == "hold" ? Locale::ADV_MATE_PLAN_HOLD : -1;
    return id < 0 ? std::string() : Adv(id);
}

void OnLine(NC_STACK_ypaworld *yw, NC_STACK_yparobo *a, const std::string &line)
{
    P::JVal v;
    std::string err;
    if ( !P::ParseJson(line, &v, &err) || v.type != P::JVal::OBJ )
    {
        L.rubbish++;
        LinkLog("rubbish line refused (%s), %zu bytes", err.empty() ? "not an object" : err.c_str(), line.size());
        return;
    }
    const P::JVal *type = v.Get("type");
    const std::string t = type && type->IsStr() ? type->s : "";
    if ( t == "ready" )
        LinkLog("helper ready");
    else if ( t == "decision" )
        OnDecision(yw, a, v);
    else if ( t == "say" )
    {
        const P::JVal *text = v.Get("text"), *when = v.Get("t"), *rep = v.Get("reply_to");
        L.says++;
        // the time checked in range before it is narrowed; a line about an old moment is not shown
        if ( !when || !when->IsInt() || when->n < 0 || when->n > 0x7fffffff || P::IsStale(yw->_timeStamp, (int)when->n) )
        {
            L.sayDropped++;
            return;
        }
        // a reply only to a chat line that really went to the helper and has no answer yet
        int prio = 6;
        if ( rep && rep->IsInt() && rep->n > 0 && rep->n <= 0x7fffffff && L.openChats.count((int)rep->n) )
        {
            L.openChats.erase((int)rep->n);
            prio = 9;
        }
        // the helper's own sentence only when it is clean text the game's fonts draw (ASCII digits only) and every
        // number in it is one the facts of the latest snapshot state (before the first snapshot: no number at all);
        // else the game's line for the plan in force (or nothing)
        std::string clean = text && text->IsStr() ? P::CleanSay(text->s) : "";
        if ( !clean.empty() && !P::OnlyKnownNumbers(clean, L.tables.empty() ? std::string() : L.tables.back().factsText) )
            clean.clear();
        if ( clean.empty() )
        {
            clean = PlanLine();
            L.sayTemplate++;
            LinkLog("a helper line was not shown as written: %s", clean.empty() ? "nothing shown" : "the plan's line");
        }
        // one teammate line waits at most: a newer one replaces it (a fast helper never builds up a queue)
        for ( Line &l : s.pending )
            if ( l.fromHelper )
                l.t = -1, L.sayDropped++;
        s.pending.erase(std::remove_if(s.pending.begin(), s.pending.end(), [](const Line &l) { return l.t < 0; }),
                        s.pending.end());
        Queue(yw->_timeStamp, prio, clean, "", SAME_LINE_QUIET, true);
    }
    else
    {
        L.rubbish++;
        LinkLog("unknown message type refused");
    }
}
#endif

void LinkPump(NC_STACK_ypaworld *yw, NC_STACK_yparobo *a, bool hold)
{
#ifndef TEAMMATE_LINK_POSIX
    (void)yw, (void)a, (void)hold;
#else
    if ( !L.alive )
        return;
    // the helper gone? (its exit status: 126 its folder, 127 the program could not be started)
    int st = 0;
    if ( waitpid(L.pid, &st, WNOHANG) == L.pid )
    {
        LinkLog("the helper exited (%s %d)", WIFEXITED(st) ? "exit" : "signal",
                WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? WTERMSIG(st) : 0);
        L.pid = -1;
        LinkClose("the helper exited");
        return;
    }
    // a snapshot every 2 s of game time (not while paused); skipped while lines are still waiting to be written
    if ( !hold && yw->_timeStamp >= L.nextSnapT )
    {
        L.nextSnapT = yw->_timeStamp + P::SNAPSHOT_EVERY_MS;
        if ( !L.outq.Empty() )
            L.skipped++;
        else
        {
            P::Snapshot sn, sent;
            BuildSnapshot(yw, a, &sn);
            int dropped = 0;
            const std::string js = P::EncodeSnapshot(sn, P::SNAPSHOT_MAX, &dropped, &sent);
            L.tables.push_back(P::TableOf(sent));   // what the helper really got (after trimming)
            if ( L.tables.size() > P::TABLES_KEPT )
                L.tables.erase(L.tables.begin());
            // results that went out count as sent (each goes in RESULT_REPEATS snapshots)
            for ( P::ResultLine &r : L.results )
                for ( const P::ResultLine &x : sent.results )
                    if ( x.n == r.n )
                        r.sent++;
            L.results.erase(std::remove_if(L.results.begin(), L.results.end(),
                                           [](const P::ResultLine &r) { return r.sent >= P::RESULT_REPEATS; }),
                            L.results.end());
            Send(js);
            L.snaps++;
            L.maxBytes = std::max(L.maxBytes, (int)js.size());
            if ( L.snaps <= 3 || L.snaps % 30 == 0 )
                LinkLog("snapshot %d: %zu bytes, %zu squads, %zu seen, %zu facts, %zu candidates, %d dropped", sn.sid,
                        js.size(), sent.squads.size(), sent.seen.size(), sent.facts.size(), sent.cands.size(), dropped);
            if ( getenv("UA_MATE_DUMP") && (L.snaps <= 2 || L.snaps % 60 == 0) )
                LinkLog("snapshot json %s", js.c_str());   // game-made text only
        }
    }
    LinkFlush();
    if ( !L.alive )
        return;
    // chat lines written completely are outstanding until answered (or 60 s); dropped ones never were
    for ( int tag : L.outq.sentTags )
        L.openChats[tag] = yw->_timeStamp;
    L.outq.sentTags.clear();
    L.outq.droppedTags.clear();
    for ( auto it = L.openChats.begin(); it != L.openChats.end(); )
        it = yw->_timeStamp - it->second > 60000 || yw->_timeStamp < it->second ? L.openChats.erase(it) : std::next(it);
    // read without waiting, ~4 times a second
    if ( yw->_timeStamp - L.lastPollT < 250 && yw->_timeStamp >= L.lastPollT )
        return;
    L.lastPollT = yw->_timeStamp;
    char buf[4096];
    size_t got = 0;
    while ( got < 65536 )   // at most 64 KB a poll: a flood costs the frame nothing much
    {
        const ssize_t n = read(L.out, buf, sizeof(buf));
        if ( n > 0 )
        {
            got += (size_t)n;
            L.rbuf.append(buf, (size_t)n);
        }
        else if ( n == 0 )
        {
            LinkClose("the helper closed its output");
            return;
        }
        else
        {
            if ( errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR )
            {
                LinkClose("read error");
                return;
            }
            break;
        }
    }
    if ( got >= 65536 )
        L.floods++;
    // whole lines; an over-long line is dropped up to its newline; at most 16 lines a poll are looked at
    int lines = 0;
    size_t start = 0;
    while ( true )
    {
        const size_t nl = L.rbuf.find('\n', start);
        if ( nl == std::string::npos )
            break;
        if ( L.discarding )
            L.discarding = false;
        else if ( nl - start > P::MAX_LINE )
            L.overlong++;
        else if ( lines < 16 )
        {
            lines++;
            OnLine(yw, a, L.rbuf.substr(start, nl - start));
            if ( !L.alive )
                return;
        }
        else
            L.floods++;
        start = nl + 1;
    }
    L.rbuf.erase(0, start);
    if ( L.rbuf.size() > P::MAX_LINE )
    {
        L.overlong++;
        L.rbuf.clear();
        L.discarding = true;
    }
#endif
}

// ---------------------------------------------------------------- requests
void AnswerRequest(int now)
{
    ReqState &r = s.req;
    if ( !r.open )
        return;
    r.open = false;
    if ( r.ok <= 0 )
        Queue(now, 9, Adv(Locale::ADV_ALLY_REQ_NOSQUAD), "");
    else if ( r.kind == 1 )
        Queue(now, 9, Fmt(Locale::ADV_ALLY_REQ_HELP, r.sector, r.ok), "");
    else
        Queue(now, 9, Fmt(Locale::ADV_ALLY_REQ_ATTACK, r.sector, r.ok), "");
    if ( r.ok > 0 )
        s.requestOverAt = now + REQUEST_MS;
}

// results of the orders this module pushed
void TakeOrderResults(NC_STACK_ypaworld *yw)
{
    for ( const Orders::Result &r : Orders::TakeResults() )
    {
        if ( r.source == Orders::SRC_TEAMMATE )
        {
            auto it = L.tagToSidI.find(r.tag);
            if ( it == L.tagToSidI.end() )
                continue;
            const std::string cmd = L.tagCmd[r.tag];
            AddResult(it->second.first, it->second.second, cmd, r.ok(), Orders::WhyName(r.why));
            if ( r.ok() && cmd == "build" )
                L.buildReadyAt = yw->_timeStamp + P::BUILD_COOLDOWN_MS;
            if ( r.ok() && cmd == "beam_station" )
                L.beamReadyAt = yw->_timeStamp + P::BEAM_COOLDOWN_MS;
            L.tagToSidI.erase(it);
            L.tagCmd.erase(r.tag);
        }
        else if ( r.source == Orders::SRC_REQUEST )
        {
            printf("[ALLY] t=%d request order %s -> %s\n", yw->_timeStamp, Orders::Format(r.order).c_str(),
                   r.ok() ? "done" : Orders::WhyName(r.why));
            if ( s.req.open && s.req.tags.count(r.tag) )
            {
                s.req.done++;
                s.req.ok += r.ok();
                if ( s.req.done >= s.req.pushed )
                    AnswerRequest(yw->_timeStamp);   // said once the orders really went out
            }
        }
    }
    if ( s.req.open && yw->_timeStamp - s.req.startT > REQUEST_ANSWER_MS )
        AnswerRequest(yw->_timeStamp);
}

// the ally's squads that can take an order now, nearest to a sector first
std::vector<NC_STACK_ypabact *> FreeSquads(NC_STACK_yparobo *a, const Common::Point &to, size_t max)
{
    std::vector<NC_STACK_ypabact *> v;
    for ( NC_STACK_ypabact *c : a->_kidList )
        if ( c->_bact_type != BACT_TYPES_GUN && Alive(c) && c->_status != BACT_STATUS_CREATE && c->_owner == a->_owner &&
             c->_parent == a && !(c->_status_flg & BACT_STFLAG_ESCAPE) )
            v.push_back(c);
    std::stable_sort(v.begin(), v.end(), [&](NC_STACK_ypabact *x, NC_STACK_ypabact *y) {
        return Cheb(x->_cellId, to) < Cheb(y->_cellId, to);
    });
    if ( v.size() > max )
        v.resize(max);
    return v;
}

// where the player attacks: the selected squad's target if it is an enemy's, else the first player squad with one
bool PlayerTarget(NC_STACK_ypaworld *yw, Common::Point *out, uint32_t *gid)
{
    *gid = 0;
    NC_STACK_ypabact *u = yw->_userRobo;
    std::vector<NC_STACK_ypabact *> order;
    for ( NC_STACK_ypabact *c : u->_kidList )
        if ( c->_bact_type != BACT_TYPES_GUN && Alive(c) )
        {
            if ( yw->_activeCmdrRemapIndex >= 0 && (size_t)yw->_activeCmdrRemapIndex < yw->_cmdrsRemap.size() &&
                 yw->_cmdrsRemap[yw->_activeCmdrRemapIndex] == c )
                order.insert(order.begin(), c);
            else
                order.push_back(c);
        }
    for ( NC_STACK_ypabact *c : order )
    {
        if ( c->_primTtype == BACT_TGT_TYPE_CELL && c->_primT.pcell && c->_primT.pcell->owner &&
             !Relations::Friendly(u->_owner, c->_primT.pcell->owner) )
        {
            *out = c->_primT.pcell->CellId;
            return true;
        }
        if ( c->_primTtype == BACT_TGT_TYPE_UNIT && c->_primT.pbact && !Relations::Friendly(u->_owner, c->_primT.pbact->_owner) &&
             Orders::SideSees(yw, c->_primT.pbact, u->_owner) )
        {
            *out = c->_primT.pbact->_cellId;
            *gid = c->_primT.pbact->_gid;
            return true;
        }
    }
    return false;
}

void Request(NC_STACK_ypaworld *yw, NC_STACK_yparobo *a, int kind, const char *from)
{
    const int now = yw->_timeStamp;
    printf("[ALLY] t=%d request %s (%s)\n", now, kind == 1 ? "help" : kind == 2 ? "attack" : "hold", from);
    // our own station under attack comes first (the commander's own danger scan)
    if ( a->_roboState & NC_STACK_yparobo::ROBOSTATE_DANGER )
    {
        Queue(now, 9, Adv(Locale::ADV_ALLY_REQ_BUSY), "");
        return;
    }
    if ( kind == 3 )
    {
        ApplyDesires(a, "hold");
        s.holdUntil = now + REQUEST_MS;
        s.requestOverAt = now + REQUEST_MS;
        s.req.open = false;
        Queue(now, 9, Fmt(Locale::ADV_ALLY_REQ_HOLD, REQUEST_MS / 1000), "");   // in force from now on (Frame)
        return;
    }
    Common::Point to;
    uint32_t tGid = 0;
    if ( kind == 1 )
        to = yw->_userRobo->_cellId, tGid = yw->_userRobo->_gid;   // the player's station must still be there
    else if ( !PlayerTarget(yw, &to, &tGid) )
    {
        Queue(now, 9, Adv(Locale::ADV_ALLY_REQ_NOTARGET), "");
        return;
    }
    std::vector<NC_STACK_ypabact *> sq = FreeSquads(a, to, 3);
    if ( sq.empty() )
    {
        Queue(now, 9, Adv(Locale::ADV_ALLY_REQ_NOSQUAD), "");
        return;
    }
    // a hold ends with a new request
    if ( s.holdUntil >= 0 )
    {
        s.holdUntil = -1;
        ApplyDesires(a, L.alive ? L.planName : "");
    }
    s.req = ReqState();
    s.req.open = true;
    s.req.kind = kind;
    s.req.startT = now;
    s.req.sector = SecText(to);
    for ( NC_STACK_ypabact *c : sq )
    {
        Orders::Order o;
        o.owner = a->_owner;
        o.stationGid = a->_gid;
        o.source = Orders::SRC_REQUEST;
        o.act = Orders::A_MOVE;
        o.squad = c->_gid;
        o.sx = to.x, o.sy = to.y;
        o.tag = s.reqTag++;
        // what was asked for is checked again when the order runs: help = the player's station still there (a friend's
        // sector); attack = the same enemy unit still there, or the sector still that enemy's
        o.intent = kind == 1 ? Orders::I_DEFEND : Orders::I_ATTACK;
        o.targetGid = tGid;
        if ( kind == 2 && !tGid )
            o.targetOwner = yw->SectorAt(to).owner;
        if ( Orders::Push(o) )
        {
            s.req.tags.insert(o.tag);
            s.req.pushed++;
        }
    }
    if ( !s.req.pushed )
        AnswerRequest(now);   // nothing could be queued: "no squads free"
    // otherwise the answer comes when the orders ran (TakeOrderResults): it counts the squads that really went
}

std::string Lower(const std::string &t)
{
    std::string r = t;
    for ( char &c : r )
        if ( c >= 'A' && c <= 'Z' )
            c = c - 'A' + 'a';
    return r;
}

// the few phrases the ally understands (English and the game's language): 1 help, 2 attack, 3 hold, 0 none
int Understand(const std::string &line)
{
    const std::string l = Lower(line);
    std::vector<std::string> w[3] = {{"help", "defend me", "protect me"}, {"attack"}, {"hold", "wait", "stop"}};
    const std::string loc = Adv(Locale::ADV_ALLY_WORDS);
    size_t part = 0;
    std::string cur;
    for ( size_t i = 0; i <= loc.size(); i++ )
        if ( i == loc.size() || loc[i] == '|' )
        {
            if ( part < 3 && !cur.empty() )
                w[part].push_back(Lower(cur));
            cur.clear();
            part++;
        }
        else
            cur += loc[i];
    for ( int kind = 0; kind < 3; kind++ )
        for ( const std::string &x : w[kind] )
            if ( l.find(x) != std::string::npos )
                return kind + 1;
    return 0;
}

// ---------------------------------------------------------------- test aids (UA_TEST_HOOKS)
#ifdef UA_TEST_HOOKS
// UA_ALLY_REQ="<game s>:help|attack|hold|type:<text>|typeesc:<text>|presskey:<sdl key name>|bindt;..." (test runs):
// the request keys and the chat line through SDL's own event queue (the keyboard's path), each by the key bound to
// that action now (Input Settings; nothing pressed when none is bound); presskey presses any key; bindt gives T to a
// game action in the key table (the line must then not open). Whether a pressed ally key reached the ally's input is
// logged once ("[ALLY] test aid: the <action> key reached ..." / "did not reach ...").
void TestAids(NC_STACK_ypaworld *yw)
{
    static int level = -1;
    static std::vector<std::pair<int, std::string>> plan;
    static size_t next = 0;
    static std::string typing;
    static int typePos = -1, typeEnd = 0, typeWait = 0, typeStart = 0;
    if ( yw->_levelInfo.LevelID != level )
    {
        level = yw->_levelInfo.LevelID;
        plan.clear();
        next = 0;
        typePos = -1;
        if ( const char *e = getenv("UA_ALLY_REQ") )
        {
            std::string all = std::string(e) + ";", item;
            for ( char c : all )
                if ( c == ';' )
                {
                    const size_t colon = item.find(':');
                    if ( colon != std::string::npos )
                        plan.push_back({atoi(item.c_str()), item.substr(colon + 1)});
                    item.clear();
                }
                else
                    item += c;
        }
    }
    auto key = [](SDL_Keycode k) {
        SDL_Event e;
        SDL_zero(e);
        e.type = SDL_KEYDOWN;
        e.key.keysym.sym = k;
        e.key.keysym.scancode = SDL_GetScancodeFromKey(k);
        e.key.state = SDL_PRESSED;
        SDL_PushEvent(&e);
        e.type = SDL_KEYUP;
        e.key.state = SDL_RELEASED;
        SDL_PushEvent(&e);
    };
    // the key bound to an ally action now (src/ally_keys.h), as a keyboard sends it; 0 = none bound
    auto allyKey = [yw, &key](int action) -> SDL_Keycode {
        const int16_t kc = yw->_GameShell ? yw->_GameShell->InputConfig[AllySlot(action)].PKeyCode : 0;
        for ( const auto &m : NC_STACK_winp::KBDMapping )
            if ( kc > 0 && m.second == kc )
            {
                const SDL_Keycode sym = SDL_GetKeyFromScancode((SDL_Scancode)m.first);
                printf("[ALLY] test aid: the %s key %s pressed\n", AidName(action), Input::Engine.KeyNamesTable.at(kc).Name.c_str());
                key(sym);
                s_aidWant = action;
                s_aidFrames = 0;
                s_aidSeen = 0;
                return sym;
            }
        printf("[ALLY] test aid: no key bound to %s: nothing pressed\n", AidName(action));
        return 0;
    };
    if ( typePos >= 0 && ++typeStart > 3 )   // a few frames for the line to open
    {
        if ( typePos < (int)typing.size() )
        {
            // each letter as a keyboard sends it: the key, then its text
            const char ch = typing[typePos++];
            if ( ch >= 'a' && ch <= 'z' )
                key((SDL_Keycode)ch);
            SDL_Event e;
            SDL_zero(e);
            e.type = SDL_TEXTINPUT;
            e.text.text[0] = ch;
            SDL_PushEvent(&e);
        }
        else if ( ++typeWait >= 90 )   // the box stays open with the text for 1.5 s (captures)
        {
            if ( typeEnd )
                key(typeEnd);
            else
            {
                SDL_Event e;   // the window loses the focus while the line is open
                SDL_zero(e);
                e.type = SDL_WINDOWEVENT;
                e.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
                SDL_PushEvent(&e);
            }
            typePos = -1;
        }
    }
    while ( next < plan.size() && yw->_timeStamp >= plan[next].first * 1000 )
    {
        const std::string &a = plan[next].second;
        printf("[ALLY] t=%d test aid: %s\n", yw->_timeStamp, a.c_str());
        if ( a == "help" )
            allyKey(AllyKeys::HELP);
        else if ( a == "attack" )
            allyKey(AllyKeys::ATTACK);
        else if ( a == "hold" )
            allyKey(AllyKeys::HOLD);
        else if ( a.compare(0, 9, "presskey:") == 0 )
            key(SDL_GetKeyFromName(a.substr(9).c_str()));   // any key by its SDL name, pressed and released
        else if ( a == "bindt" && yw->_GameShell )
            yw->_GameShell->InputConfig[World::INPUT_BIND_LOG_WND].PKeyCode = Input::KC_T;
        else if ( a.compare(0, 5, "type:") == 0 || a.compare(0, 8, "typeesc:") == 0 || a.compare(0, 10, "typefocus:") == 0 )
        {
            const bool focus = a[4] == 'f';
            const bool esc = a[4] == 'e';
            typing = a.substr(focus ? 10 : esc ? 8 : 5);
            typeEnd = focus ? 0 : esc ? SDLK_ESCAPE : SDLK_RETURN;   // 0: the window loses the focus instead
            typePos = 0;
            typeWait = 0;
            typeStart = 0;
            const SDL_Keycode sym = allyKey(AllyKeys::TALK);
            if ( sym > 0 && sym < 128 )
            {
                SDL_Event e;    // the key's own text, as a keyboard sends it
                SDL_zero(e);
                e.type = SDL_TEXTINPUT;
                e.text.text[0] = (char)sym;
                SDL_PushEvent(&e);
            }
        }
        else if ( a.compare(0, 8, "holdkey:") == 0 || a.compare(0, 11, "releasekey:") == 0 )
        {
            // a key held down (no release) / released, as a keyboard sends it
            const bool down = a[0] == 'h';
            SDL_Event e;
            SDL_zero(e);
            e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
            e.key.keysym.sym = SDL_GetKeyFromName(a.substr(down ? 8 : 11).c_str());
            e.key.keysym.scancode = SDL_GetScancodeFromKey(e.key.keysym.sym);
            e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
            SDL_PushEvent(&e);
        }
        else if ( a == "focus" )
        {
            SDL_Event e;   // the window loses the focus
            SDL_zero(e);
            e.type = SDL_WINDOWEVENT;
            e.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
            SDL_PushEvent(&e);
        }
        else if ( a == "holdafter" )
            s_testHoldAfter = true;
        else if ( a.compare(0, 4, "key:") == 0 )
            key(SDL_GetKeyFromName(a.substr(4).c_str()));
        next++;
    }
}

void FrameStats(NC_STACK_ypaworld *yw, bool flush)
{
    static const bool on = getenv("UA_FRAME_STATS") != nullptr;
    if ( !on )
        return;
    const uint64_t c = SDL_GetPerformanceCounter();
    if ( s.lastFrameCounter && !flush )
        s.frameMs.push_back((float)((c - s.lastFrameCounter) * 1000.0 / SDL_GetPerformanceFrequency()));
    s.lastFrameCounter = c;
    if ( (flush || yw->_timeStamp - s.frameStatsT >= 60000) && s.frameMs.size() > 10 )
    {
        std::vector<float> v = s.frameMs;
        std::sort(v.begin(), v.end());
        printf("[FRAMES] t=%d n=%zu median=%.3f p99=%.3f max=%.3f ms\n", yw->_timeStamp, v.size(), v[v.size() / 2],
               v[std::min(v.size() - 1, v.size() * 99 / 100)], v.back());
        fflush(stdout);
        s.frameMs.clear();
        s.frameStatsT = yw->_timeStamp;
    }
}
#endif

void Reset(NC_STACK_ypaworld *yw, const char *why)
{
    if ( L.alive || L.pid > 0 )
        LinkClose(why);
    CloseChat(why);
    L = Link();
    s = State();
    s.level = yw ? yw->_levelInfo.LevelID : -1;
    s_chatSent.clear();
    s_requestKeys.clear();
    s_allyAvail = false;
    Orders::Clear();
}
}

// ---------------------------------------------------------------- hooks from the commander
void NoteDutyImpl(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, int duty, int cellId)
{
    if ( !IsAlly(yw, robo) )
        return;
    const Common::Point p(cellId % yw->_mapSize.x, cellId / yw->_mapSize.x);
    const std::string sec = SecText(p);
    int id = -1, prio = 1;
    switch ( duty )
    {
    case NC_STACK_yparobo::ROBOSTATE_BUILDPOWER:  id = Locale::ADV_ALLY_BUILD_POWER; break;   // the build started
    case NC_STACK_yparobo::ROBOSTATE_BUILDSAFE:   id = Locale::ADV_ALLY_BUILD_FLAK; break;
    case NC_STACK_yparobo::ROBOSTATE_BUILDRADAR:  id = Locale::ADV_ALLY_BUILD_RADAR; break;
    case NC_STACK_yparobo::ROBOSTATE_CHANGEPLACE: id = Locale::ADV_ALLY_RELOCATE; prio = 2; break;  // a plan: said as one
    default: return;
    }
    s.lastDuty = duty == NC_STACK_yparobo::ROBOSTATE_BUILDPOWER ? "power" : duty == NC_STACK_yparobo::ROBOSTATE_BUILDSAFE ? "safety"
               : duty == NC_STACK_yparobo::ROBOSTATE_BUILDRADAR ? "radar" : "change_place";
    Queue(yw->_timeStamp, prio, Fmt(id, sec), "duty" + std::to_string(duty) + "@" + sec);
}

void NoteForceImpl(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, const robo_loct1 *what, NC_STACK_ypabact *squad)
{
    if ( !squad || !what || !IsAlly(yw, robo) )
        return;
    const Common::Point p = World::PositionToSectorID(what->tgt_pos);
    if ( !yw->IsGamePlaySector(p) )
        return;
    const std::string sec = SecText(p);
    const cellArea &c = yw->SectorAt(p);
    int id = -1, prio = 1;
    switch ( robo->_roboVehicleDuty )
    {
    case NC_STACK_yparobo::ROBOSTATE_BUILDCONQUER:
        if ( c.PurposeType == cellArea::PT_POWERSTATION )
        {
            // "nobody is guarding it": the sector is in this side's sight and no enemy unit there is seen
            const bool seen = Orders::SideSeesCell(c.view_mask, robo->_owner);
            id = (seen && SeenDefenders(yw, c, robo->_owner) == 0) ? Locale::ADV_ALLY_TAKE_POWER_FREE : Locale::ADV_ALLY_TAKE_POWER;
            prio = 3;
        }
        else
            id = Locale::ADV_ALLY_TAKE_SECTOR, prio = 1;
        break;
    case NC_STACK_yparobo::ROBOSTATE_BUILDDEFENSE: id = Locale::ADV_ALLY_DEFEND; prio = 3; break;
    case NC_STACK_yparobo::ROBOSTATE_BUILDROBO:    id = Locale::ADV_ALLY_HIT_STATION; prio = 4; break;
    case NC_STACK_yparobo::ROBOSTATE_BUILDRECON:   id = Locale::ADV_ALLY_SCOUT; prio = 0; break;
    default: return;
    }
    s.lastDuty = CommanderWord(robo) ? CommanderWord(robo) : s.lastDuty;
    const std::string key = "force" + std::to_string(id) + "@" + sec;
    if ( robo->_roboState & NC_STACK_yparobo::ROBOSTATE_SETDOCKTARGET )
    {
        // a new unit at the dock: it gets this target when it leaves the dock (NoteDockImpl), said then
        s.dockForce.id = id, s.dockForce.prio = prio, s.dockForce.sector = sec, s.dockForce.key = key;
        return;
    }
    printf("[ALLY] t=%d the commander sends a squad of %d to %s (duty %s)\n", yw->_timeStamp, SquadSize(squad), sec.c_str(),
           s.lastDuty.c_str());
    Queue(yw->_timeStamp, prio, Fmt(id, SquadSize(squad), sec), key);   // the squad has its target now
}

void NoteDockImpl(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, NC_STACK_ypabact *unit)
{
    if ( !unit || !IsAlly(yw, robo) || s.dockForce.id < 0 )
        return;
    const PendingForce f = s.dockForce;
    s.dockForce = PendingForce();
    printf("[ALLY] t=%d a squad of %d leaves the dock for %s (made for that before)\n", yw->_timeStamp, SquadSize(unit),
           f.sector.c_str());
    Queue(yw->_timeStamp, f.prio, Fmt(f.id, SquadSize(unit), f.sector), f.key);
}

void NoteDangerImpl(NC_STACK_ypaworld *yw, NC_STACK_yparobo *robo, bool enemiesNear)
{
    if ( !IsAlly(yw, robo) || enemiesNear == s.danger )
        return;
    s.danger = enemiesNear;
    // what the commander's scan found: armed enemies in the sectors around its station (or none any more)
    if ( enemiesNear )
        Queue(yw->_timeStamp, 8, Fmt(Locale::ADV_ALLY_UNDER_ATTACK, SecText(robo->_cellId)), "danger");
    else
        Queue(yw->_timeStamp, 5, Adv(Locale::ADV_ALLY_ATTACK_OVER), "danger-over");
}

// ---------------------------------------------------------------- the mission's input
void InputFrame(NC_STACK_ypaworld *yw, TInputState *in, bool mission)
{
    ReapTick(false);   // every frame in every screen: a stopped helper is reaped (or killed) at the title too
    if ( !in )
        return;
    // the ally's keys (src/ally_keys.h) are not in the engine's hotkey table: the frame's hotkey and the controller's
    // queued hotkeys are decided exactly as before they existed, and only a mission with an ally reads them (below)
    const int allyAction = AllyActionOfKey(yw, in->KbdLastHit);
#ifdef UA_TEST_HOOKS
    if ( s_aidWant >= 0 )
    {
        // a key the test aid pressed for an ally action: say once whether it reached this function
        if ( in->KbdLastHit != Input::KC_NONE )
            s_aidSeen = in->KbdLastHit;
        if ( allyAction == s_aidWant )
        {
            printf("[ALLY] test aid: the %s key reached the ally's input after %d frames\n", AidName(s_aidWant), s_aidFrames);
            s_aidWant = -1;
        }
        else if ( ++s_aidFrames > 30 )
        {
            printf("[ALLY] test aid: the %s key did not reach the ally's input in 30 frames (last key in the frame's "
                   "input %d, hotkey %d, mission %d)\n", AidName(s_aidWant), (int)s_aidSeen, (int)in->HotKeyID, (int)mission);
            s_aidWant = -1;
        }
    }
#endif
    auto mask = [in]() {
        in->KbdLastHit = in->KbdLastDown = Input::KC_NONE;
        in->HotKeyID = -1;
        in->chr = 0;
        in->ClickInf.flag = 0;
        in->ClickInf.selected_btn = NULL;
        in->Buttons = Common::BitMan<32>();
        for ( float &v : in->Sliders )
            v = 0.0;
    };
    if ( s_chatOpen && (!mission || !Fresh()) )
        CloseChat("the mission went away");
    if ( s_chatOpen )
    {
        mask();   // the line has the input this frame: nothing reaches the game
        return;
    }
    // the frame the line closed on, and every frame while a control held from before the line opened is still down
    // (until its release comes, or the window loses the focus: EventFilter)
    const bool heldFromBefore = !s_suppressScancodes.empty() || s_suppressMouse != 0;
    if ( s_suppressing && !heldFromBefore && !s_chatOpen )
    {
        printf("[CHAT] held controls released: the game's input was masked on %d frames until then\n", s_maskedHeld);
        s_suppressing = false;
        s_maskedHeld = 0;
    }
    if ( heldFromBefore )
        s_suppressing = true;
    if ( s_maskNext || heldFromBefore )
    {
        unsigned buttons = 0;
        for ( int b = 0; b < 32; b++ )
            buttons |= in->Buttons.Is(b) ? 1u << b : 0u;
        int sliders = 0;
        for ( float v : in->Sliders )
            sliders += v != 0.0;
        if ( heldFromBefore )
            s_maskedHeld++;
        if ( s_maskNext )   // what the game would have seen: key, action buttons, axes (the game gets none of it)
            printf("[CHAT] closing frame: the game's input masked (key %d, buttons 0x%x, axes %d)\n", (int)in->KbdLastDown,
                   buttons, sliders);
        mask();
        s_maskNext = false;
        return;
    }
    if ( !mission || !yw || !s_allyAvail || !Fresh() || NC_STACK_winp::LastHitWasRepeat() ||
         (yw->_GameShell && yw->_GameShell->keyCatchMode) || yw_MenuHoldsMission(yw) )
    {   // (nothing of the frame is changed here: every mission without an ally reads its input as before)
#ifdef UA_TEST_HOOKS
        if ( allyAction >= 0 && mission && yw && s_allyAvail )
            printf("[CHAT] ally key not taken: %s\n", !Fresh() ? "the ally's world update is stale"
                   : NC_STACK_winp::LastHitWasRepeat() ? "a held key's repeat"
                   : (yw->_GameShell && yw->_GameShell->keyCatchMode) ? "the key page takes keys" : "a menu holds the mission");
#endif
        return;
    }
    const int16_t k = in->KbdLastHit;
    if ( allyAction < 0 )
        return;
    // a game action has this key too (a hotkey, a button or a slider), or the controller handed this frame a hotkey:
    // the game's (the ally does nothing this frame)
    if ( in->HotKeyID >= 0 || KeyTaken(yw, k) )
    {
        if ( Input::Engine.GetHotKeyID(k) >= 0 || KeyTaken(yw, k) )
            printf("[CHAT] key %d belongs to a game action: left to it\n", (int)k);
        return;
    }
    // Shift, Ctrl, Alt or the system key held: not the ally's (a modifier bound to an ally action counts alone)
    if ( !AllyKeys::ModifiersAllow(SDL_GetModState() & (KMOD_SHIFT | KMOD_CTRL | KMOD_ALT | KMOD_GUI), OwnModifier(k)) )
        return;
    in->KbdLastHit = in->KbdLastDown = Input::KC_NONE;
    if ( allyAction == AllyKeys::TALK )
    {
        s_chatOpen = true;
        s_chatText.clear();
        s_swallowed = 0;
        // the controls held now stay away from the game until released (the T itself included)
        s_suppressScancodes = s_downScancodes;
        s_suppressMouse = s_mouseDown;
        s_maskedHeld = 0;
        s_textWasOn = SDL_IsTextInputActive();
        SDL_StartTextInput();
        SDL_FlushEvent(SDL_TEXTINPUT);   // the T's own text (if still queued) is not typed into the line
        mask();                          // the opening frame's input is the line's too
        printf("[CHAT] opened (%zu keys and %d mouse buttons held: kept from the game until released)\n",
               s_suppressScancodes.size(), __builtin_popcount(s_suppressMouse));
    }
    else
        s_requestKeys.push_back(allyAction + 1);   // 1 help, 2 attack, 3 hold
}

namespace
{
// a new session for the station now chosen (the one before is gone): link, tables, budgets, dock, requests, lines
void NewSession(const char *why)
{
    if ( L.alive || L.pid > 0 )
        LinkClose(why);
    L = Link();
    s.budgetsSaved = false;
    s.appliedPlan.clear();
    s.dockForce = PendingForce();
    s.req = ReqState();
    s.holdUntil = -1;
    s.requestOverAt = -1;
    s.danger = false;
    s.energyLow = false;
    s.lastDuty = "idle";
    s.pending.clear();
    Orders::Cancel(Orders::SRC_TEAMMATE);
    Orders::Cancel(Orders::SRC_REQUEST);
    Orders::SetHold(false);
}

// the allied station of this session: the one chosen first, as long as it lives
NC_STACK_yparobo *Bind(NC_STACK_ypaworld *yw)
{
    NC_STACK_yparobo *a = Ally(yw);
    if ( s.allyGid && (!a || a->_gid != s.allyGid) )
    {
        printf("[ALLY] t=%d the allied station of this session is gone: %s\n", yw->_timeStamp,
               a ? "a new session for the next one" : "the session ends");
        NewSession("the allied station changed");
        s.allyGid = 0;
    }
    if ( a )
        s.allyGid = a->_gid;
    return a;
}
}

// before the order queue runs this frame (yw.cpp): the player's requests, a hold first of all
void BeforeOrders(NC_STACK_ypaworld *yw, bool hold)
{
    if ( !yw )
        return;
    s_nowForLog = yw->_timeStamp;
    if ( yw->_levelInfo.LevelID != s.level || yw->_timeStamp < s.lastT )
        Reset(yw, "a new mission");
    s.lastT = yw->_timeStamp;
    NC_STACK_yparobo *a = Bind(yw);
    // the chat line and the request keys: only with an allied computer station (never in a network game)
    s_allyAvail = a != nullptr;
    if ( !a )
        return;
    s_availTick = SDL_GetTicks();
    if ( !s_filterOn )
    {
        System::EventsAddHandler(EventFilter, true); // the typing, before the game's own input handling
        s_filterOn = true;
    }
#ifdef UA_TEST_HOOKS
    FrameStats(yw, false);
    TestAids(yw);
#endif
    (void)hold;

    // the chat line's sent lines
    std::vector<std::string> sent;
    sent.swap(s_chatSent);
    for ( const std::string &line : sent )
    {
        printf("[CHAT] t=%d sent (%zu bytes)\n", yw->_timeStamp, line.size());
        const std::string shown = P::CleanSay(line);
        if ( !shown.empty() )
        {
            yw_arg159 echo;
            echo.unit = nullptr;
            echo.Priority = 60;
            echo.MsgID = 0;
            echo.txt = Fmt(Locale::ADV_ALLY_LINE, Adv(Locale::ADV_ALLY_YOU), shown);
            if ( !echo.txt.empty() )
                yw->ypaworld_func159(&echo);
        }
        if ( L.alive )
            Send(P::EncodeChat(++L.cid, yw->_timeStamp, line), L.cid);   // outstanding once it was written
        else if ( const int k = Understand(line) )
            Request(yw, a, k, "chat");
        else
            Queue(yw->_timeStamp, 9, UnknownLine(yw), "");
    }

    // the request keys
    std::vector<int> keys;
    keys.swap(s_requestKeys);
    for ( int k : keys )
        Request(yw, a, k, "key");
    Orders::SetHold(s.holdUntil >= 0);   // a hold given this frame holds back what the queue runs next
}

// ---------------------------------------------------------------- once per world update
void Frame(NC_STACK_ypaworld *yw, bool hold)
{
    if ( !yw )
        return;
    s_nowForLog = yw->_timeStamp;
    NC_STACK_yparobo *a = Bind(yw);
    s_allyAvail = a != nullptr;
    if ( !a )
    {
        if ( L.alive )
            LinkClose("no allied station any more");
        Orders::Cancel(Orders::SRC_REQUEST);
        CloseChat("no allied station any more");
        return;
    }

    if ( !s.hintShown && yw->_timeStamp > 3000 )
    {
        s.hintShown = true;
        printf("[ALLY] keys bound: %s\n", KeysForLog(yw).c_str());
        Queue(yw->_timeStamp, 7, KeysLine(yw), "");
    }
    // energy state (read only)
    if ( yw->_timeStamp - s.energyCheckT >= 1000 || yw->_timeStamp < s.energyCheckT )
    {
        s.energyCheckT = yw->_timeStamp;
        const bool low = a->_energy_max > 0 && a->_energy < a->_energy_max / 5;
        if ( low && !s.energyLow )
            Queue(yw->_timeStamp, 2, Fmt(Locale::ADV_ALLY_ENERGY_LOW, a->_energy * 100 / a->_energy_max), "energy");
        s.energyLow = low;
    }
    // the player's "hold": no attack, scouting or station attack leaves, also one the commander had already chosen
    if ( s.holdUntil >= 0 )
    {
        const int d = a->_roboVehicleDuty;
        if ( d == NC_STACK_yparobo::ROBOSTATE_BUILDCONQUER || d == NC_STACK_yparobo::ROBOSTATE_BUILDROBO ||
             d == NC_STACK_yparobo::ROBOSTATE_BUILDRECON )
            a->_roboVehicleDuty = 0;
        // and the attack, station-attack and scouting scores it had already worked out (with those desires at 0 the
        // commander does not work out new ones), so it cannot pick one in this frame either
        a->_roboConqValue = 0;
        a->_roboDangerValue = 0;
        a->_roboExploreValue = 0;
        // a squad still at the dock with an attack or scouting target: it stays (no target), and nothing is said
        const int f = s.dockForce.id;
        if ( (a->_roboState & NC_STACK_yparobo::ROBOSTATE_SETDOCKTARGET) &&
             (f == Locale::ADV_ALLY_TAKE_POWER || f == Locale::ADV_ALLY_TAKE_POWER_FREE || f == Locale::ADV_ALLY_TAKE_SECTOR ||
              f == Locale::ADV_ALLY_HIT_STATION || f == Locale::ADV_ALLY_SCOUT) )
        {
            a->_roboState &= ~NC_STACK_yparobo::ROBOSTATE_SETDOCKTARGET;
            s.dockForce = PendingForce();
            printf("[ALLY] t=%d hold: the attack waiting at the dock is called off\n", yw->_timeStamp);
        }
    }
    // a request's time is up
    if ( s.requestOverAt >= 0 && yw->_timeStamp >= s.requestOverAt )
    {
        s.requestOverAt = -1;
        if ( s.holdUntil >= 0 )
        {
            s.holdUntil = -1;
            Orders::SetHold(false);
            ApplyDesires(a, L.alive ? L.planName : "");
        }
        Queue(yw->_timeStamp, 4, Adv(Locale::ADV_ALLY_REQ_OVER), "");
    }

    if ( !L.tried )
        LinkStart(yw, a);
    TakeOrderResults(yw);
    if ( L.alive )
    {
        LinkPump(yw, a, hold);
        if ( L.alive && s.holdUntil < 0 && !L.planName.empty() )
            ApplyDesires(a, L.planName);
        if ( !L.alive )
            ApplyDesires(a, s.holdUntil >= 0 ? "hold" : "");   // the link went: the level's budget again
    }
    ShowNext(yw);
}

void MissionEnd(NC_STACK_ypaworld *yw)
{
    Reset(yw, "the mission ended");
    s.level = -1;
    // the key filter goes with the mission: it cannot take keys on the next screen
    if ( s_filterOn )
    {
        System::EventsDeleteHandler(EventFilter);
        s_filterOn = false;
    }
    s_downScancodes.clear();
    s_heldScancodes.clear();
    s_suppressScancodes.clear();
    s_mouseDown = s_suppressMouse = 0;
    s_maskNext = false;
    s_maskedHeld = 0;
    s_suppressing = false;
    s_availTick = 0;
    s_testHoldAfter = false;
    Orders::SetHold(false);
    ReapTick(false);
}

bool ChatOpen() { return s_chatOpen && Fresh(); }

int16_t TalkKey(NC_STACK_ypaworld *yw) { return AllyKey(yw, AllyKeys::TALK); }

void DrawChat(NC_STACK_ypaworld *yw)
{
    if ( !ChatOpen() || !yw->_guiTiles[15] )
        return;
    CmdStream buf;
    buf.reserve(512);
    FontUA::select_tileset(&buf, 15);
    const int y = yw->_screenSize.y - yw->_downScreenBorder - yw->_fontH * 3;
    FontUA::set_xpos(&buf, 16);
    FontUA::set_ypos(&buf, y);
    FontUA::set_txtColor(&buf, 255, 255, 255);
    const bool blink = (SDL_GetTicks() / 400) & 1;
    // the end of a long line, so the cursor stays in view
    std::string shown = s_chatText;
    while ( shown.size() > 60 )
        shown.erase(0, 1);
    while ( !shown.empty() && ((unsigned char)shown[0] & 0xC0) == 0x80 )
        shown.erase(0, 1);
    FontUA::TextRelWidthItem(yw->_guiTiles[15], &buf, Fmt(Locale::ADV_CHAT_PROMPT, shown + (blink ? "_" : " ")), 100, 4);
    FontUA::next_line(&buf);
    FontUA::set_xpos(&buf, 16);
    FontUA::set_txtColor(&buf, yw->_iniColors[64].r, yw->_iniColors[64].g, yw->_iniColors[64].b);
    FontUA::TextRelWidthItem(yw->_guiTiles[15], &buf, Adv(Locale::ADV_CHAT_HINT), 100, 4);
    FontUA::next_line(&buf);
    FontUA::set_end(&buf);
    GFX::Engine.ProcessDrawSeq(buf);
}

void Shutdown()
{
    if ( L.alive || L.pid > 0 )
        LinkClose("the game is closing");
    ReapTick(true);   // stops and reaps every helper this game started (SIGKILL after SIGTERM, then a wait)
}

namespace
{
// the game is closing: the helper reads the end of its input (and is stopped) whatever path the exit takes. A crash
// skips this: the helper still sees the end of its input (and on Linux is killed with the game, PR_SET_PDEATHSIG).
struct AtExit
{
    ~AtExit() { Shutdown(); }
} s_atExit;
}
}
