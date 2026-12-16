#include "coop_page.h"
#include "report_box.h"
#include "meet_client.h"
#include "return_links.h"
#include "coop_save_net.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_net.h>
#include <algorithm>
#include <set>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "windp.h"
#include "net_shared.h"
#include "net_join.h"
#include "net_fingerprint.h"
#include "button.h"
#include "font.h"
#include "lstvw.h"
#include "log.h"
#include "winp.h"
#include "utils.h"
#include "pad_remap.h"
#include "pad_script.h"
#include "coop_campaign.h"
#include "skirmish.h"
#include "save_safety.h"
#include "system/gfx.h"
#include "shared_play.h"
#include "coop_control.h"
#include "coop_flow.h"
#include "coop_flow_net.h"
#include "coop_map.h"
#include "coop_chat.h"
#include "coop_combat.h"
#include "net_helper_game.h"
#include "coop_diag.h"
#include "coop_manifest_net.h"
#include "coop_difficulty_game.h"
#include "station_flight_game.h"
#include "station_turn_game.h"
#include "text_wrap.h"
#include "join_run_net.h"
#include "invite_code.h"
#include "coop_keypad.h"
#include "menu_pointer.h"
#include "campaign_ui.h"
#include "join_target.h"
#include "reply_code.h"
#include "net_punch.h"
#include "netlib/netsecure.h"
#include "local6.h"
#include "code_mask.h"
#include "coop_prefs.h"
#include "coop_status.h"
#include "coop_steps.h"
#include "coop_netdefaults.h"
#include "coop_stats.h"   // anonymous usage stats (opt-in): co-op hosting and joining
#include "invite_message.h"
#include "home_join.h"
#include "lan_find_net.h"   // games on your home network (src/coop_page_lanfind.h)
#include "lan_ask.h"       // ... and the host's requests from it
#include <atomic>
#include <mutex>
#include "reply_step.h"
#include "join_link.h"
#include "join_offer.h"
#include "fresh_press.h"
#include "code_reveal.h"
#include "lobby_guard.h"
#include "log_mask.h"
#include "clip_quiet.h"
#include "version.h"
#ifdef UA_UPNP
#include "net_helper_net.h"
#endif
#include "ypabact.h"
#include "yparobo.h"
#include "yw_internal.h"
#include "system/sound.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif

// yw_func2.cpp: the two lines saying why the last join was refused (false: no refusal to tell)
bool yw_NetRefusalText(NC_STACK_windp *dp, std::string *l1, std::string *l2);
#ifdef UA_TEST_HOOKS
// yw_func2.cpp: the briefing's STEP FORWARD and REWIND buttons (the key script's brief=next / brief=restart)
void ShowInputSettings1(NC_STACK_ypaworld *yw);
void ShowInputSettings2(NC_STACK_ypaworld *yw);
#endif
void sub_44A1FC(NC_STACK_ypaworld *yw);   // src/yw_func2.cpp: a new profile's first missions (env:levels.def)

// the UDP port of network games, as windp.cpp's NetPort() has it (61234; test builds: UA_TEST_NET_PORT)
static uint16_t NetPort()
{
#ifdef UA_TEST_HOOKS
    if ( const char *p = getenv("UA_TEST_NET_PORT") )
    {
        const long v = strtol(p, nullptr, 10);
        if ( v > 1024 && v < 65536 )
            return (uint16_t)v;
    }
#endif
    return 61234;
}

namespace CoopPage
{
namespace
{
using namespace CoopCampaign;

// one panel over the title's button column, as the SKIRMISH page's (src/skirmish_page.cpp)
const float kCoverTop = 0.18f;
const float kCoverBottom = 0.905f;
const float kWidth = 0.74f;
const float kSplit = 0.44f;
const int kRows = 20;        // the lobby: mission, difficulty, more players stronger enemy, the players heading, four players, then the
                             // briefing, the map, friendly fire,
                             // the router port forwarding (the host), the station's movement and turning, chat, the saved game, the invite
                             // code (the host), internet without router setup (the host), can friends reach me (the host) and
                             // leave. Key scripts find rows by name (UA_COOP_KEYS "row=<name>"), never by counting
const int kLobbyTail = 12;
const int kChatRows = 3;
const int kChatField = kRows - 2;   // immediately above Leave
const int kSavesPerPage = 11;   // the saved games list: its heading, None, the entries, blank rows and BACK (as before the
                                // invite code's row made the page one row higher)
int s_savePage = 0, s_savePages = 1;    // ... the lobby's rows after the players (the players end at row kRows - kLobbyTail - 1)
int s_saveDelAsk = 0;                   // the saves list: the mission whose save the host asked to delete (0: none)
const size_t kAddressMax = 63;
const int kRejoinTries = 24;        // the guest joins the host's next session: ~2 s apart (each try waits up to ~5 s)

enum Mode { MODE_MENU, MODE_HOST, MODE_JOIN, MODE_LOBBY, MODE_SAVES };   // MODE_SAVES: the host's saved games (from the lobby)

enum RowKind
{
    ROW_BLANK,
    ROW_INFO,       // a line, not selectable
    ROW_HEAD,       // a heading, not selectable
    ROW_CALLSIGN,   // typed
    ROW_HOSTMENU,
    ROW_JOINMENU,
    ROW_MISSION,    // a value the host changes (Left / Right; Enter in the lobby: the shared campaign map)
    ROW_OPEN,
    ROW_JOINRUN,    // the host's switch: friends may join a running mission (Enter, Left / Right toggle it)
    ROW_ADDRESS,    // typed: the host's address, or the invite code (the "Join with" row's mode)
    ROW_JOINMODE,   // Join a mission: "Join with" Host address / Invite code (Enter, Left / Right change it)
    ROW_CONNECT,
    ROW_PLAYER,     // a player of the lobby, not selectable
    ROW_ME,         // the guest's own line in the lobby: Enter changes READY
    ROW_BRIEFING,
    ROW_BACK,
    ROW_LEAVE,
    ROW_MAP,        // the lobby: the shared campaign map (the host opens it for everyone; a guest goes back to it)
    ROW_QUICK, ROW_PHRASE, ROW_NEXT_PAGE, ROW_REMOVE, ROW_CONFIRM,
    ROW_CHAT,       // the lobby: the chat line (typed; Enter sends)
    ROW_DIFFICULTY, // the lobby: the host's difficulty (Left / Right; Enter: the next one); a guest's is a line
    ROW_SCALING,    // the lobby: the host's "More players, stronger enemy" (Enter, Left / Right toggle it); a guest's is a line
    ROW_FF,         // the lobby: direct friendly fire, the host's row (Enter, Left / Right change it; a guest's is a ROW_INFO)
    ROW_UPNP,       // the lobby: the host's router port forwarding (src/net_helper.h; Enter, Left / Right toggle it)
    ROW_STATION,    // the lobby: the Host Station's movement, the host's row (Enter, Left / Right change it; a guest's is a ROW_INFO)
    ROW_TURNING,    // the lobby: the Host Station's turning, the same way
    ROW_FEEDBACK,
    ROW_DIAG,       // the menu / join screen after a finished mission: write its co-op diagnostics (src/coop_diag.h)
    ROW_SAVE,       // the lobby: the host's saved game to resume (Enter: the list); a guest's is a ROW_INFO
    ROW_SAVEPICK,   // the host's list of saved games: one of them (or none: a new start)
    ROW_INVITE,     // the lobby: the host's invite code (src/invite_code.h; C, the controller's X or Enter copy it)
    ROW_PUNCH,      // Left / Right toggle automatic internet connections. VR opens the reply keypad here.
    ROW_REPLY_INPUT, // Network: type the reply your friend sent
    ROW_REPLY,      // Join a mission, while a join without router setup waits: this game's reply code (Enter, C, X copy it)
    ROW_REACH,      // the lobby: the host's "Can friends reach me?" (selectable for its lines under the list; no action)
    ROW_MORE,       // the lobby: "More options >" (the map, friendly fire, the station, saved games)
    ROW_NETWORK,    // the lobby and Join a friend: "Network (advanced) >" (router, codes, typed addresses)
    ROW_RETURN_COPY, ROW_RETURN_RETIRE, ROW_RETURN_SAVE, ROW_RETURN_PLAY, ROW_RETURN_FORGET,
    ROW_RETURN_YES, ROW_RETURN_NO,
    ROW_COPYINVITE, // the host's lobby: copy the invite again
    ROW_HELP,       // the menu: "How to play together" (the site's page in the browser)
    ROW_CONTINUE,   // the menu: "Continue a saved game" (Invite a friend, then the saved games)
    ROW_PASTEREPLY, // the host's lobby: paste a friend's reply (Enter or Ctrl+V; src/reply_step.h)
    ROW_ASK_SAFE,   // the lobby's question (src/lobby_guard.h): its safe answer (WAIT, STAY, KEEP), chosen when it opens
    ROW_ASK_GO,     // ... and the answer that changes something for the others
    ROW_OUTSIDE,    // the host's Network page: "Friends outside need the invite code" (turning it off is asked first)
    ROW_REJOIN_STOP, // a guest rejoining after a mission: Stop (back to the join page, the invite and callsign kept)
    ROW_GUEST,      // the host's lobby: a friend's player row (Enter / A or a click: "Remove NAME from the game?", asked
                    // first; src/lobby_guard.h RemoveOffered). level: its seat
    ROW_LANGAME,    // lanfind hook: Join a friend, a game on the home network (level: its id in the list; Enter joins it)
    ROW_LANSHOW,    // lanfind hook: the host's "Show to people on this network" (the lobby; Enter, Left / Right toggle it)
    ROW_LANASK_OUT, // lanfind hook: the host's lobby, a request from the home network: REFUSE (level: the request)
    ROW_LANASK_IN   // lanfind hook: ... LET IN
};

// the host's invite code as the lobby shows it (InviteNow, below)
struct Invite
{
    std::string code;            // "XXXX-XXXX-XXXX" (home), "XXXX-XXXX-XXXX-XXXX-XXXX" (keyed); "" without a usable address
    std::string address;         // what it holds, "address:port"
    bool keyed = false;          // the internet code: it holds the hosted game's join key, which joiners need
    bool internet = false;       // the invite contains at least one outside address
    bool privateRouter = false;  // forwarded, but the router's own address is private (a second router in front)
    bool punch = false;          // the outside address public STUN servers saw (Internet without router setup)
    bool has6 = false;           // the code holds this computer's IPv6 address too (or only that: no IPv4 address)
    bool v6Available = false;    // this computer has an IPv6 address for the code (S on the row: with it or IPv4 only)
    bool shorter = false;        // the IPv4 and IPv6 code: S on the row gives the shorter IPv4 one
    uint32_t home = 0;           // an internet code: the home-network address it holds too (0: none; friends at home then
                                 // need the home-network code)
};
Invite InviteNow();
void CopyWaitFrame();                  // a copy waiting for a fresh check of the outside address (below)
// The host's option "Friends outside need the invite code" (the profile's coopkey.def; On unless the profile turned it
// off): On, a joiner from outside the home (its source address: src/netlib/netsecure.h HomeSource) needs the join key,
// one at home does not (an address or the home code as before). Off: anyone who reaches the host joins with its address.
// Given to the transport before the session opens, and changed in the lobby on the invite row (Left / Right).
bool s_outsideNeedsCode = true;
// Internet without router setup (below: the host's row and the guest's reply code; src/net_punch.h)
bool s_punchOn = false;
std::string s_replyText;                  // the host: a friend's reply code being typed on its row
std::string PunchValue(NC_STACK_ypaworld *yw);   // the host's row's value: its state
NetPunch::Reach HostReach(NC_STACK_ypaworld *yw);   // the host's "Can friends reach me?" (below)
int ReachText(NetPunch::Reach r);
int ReachTip(NetPunch::Reach r);
int s_reachLogged = -1;   // the reach line last logged (-1: none yet; set back for each hosted session)
// the guest's side: a join without router setup waiting for the host
struct GuestPunch
{
    bool active = false;                  // the join waits here (ConnectBegin), the page stays on Join a mission
    uint32_t startedAt = 0;
    uint64_t key = 0;                     // the host's join key (from its invite code): the reply code's tag
    bool ask4 = false;
    ZNDNet::NetAddr six;
    bool lookupStarted = false, asked = false;
    int verdict = -1;
    std::string code;                     // this game's reply code ("" until the probe answered)
    std::string shortCode;
    bool resolving = false, posted = false, postedTwice = false;
    uint32_t postedAt = 0;
    Meet::Address outside;
    uint32_t seenPunches = 0;
    std::string copied;                   // the copy action's result line
    std::string copiedValue;              // ... what it copied ("" when it failed)
    uint32_t copiedAt = 0;
    bool copyOk = false;                  // the reply really went to the clipboard (a failed copy never counts as copied)
    uint32_t shownAt = 0;                 // when the reply code was shown
    bool quietTold = false;               // the "a host that quit sends nothing" hint was logged
    int noWay = 0;                        // no reply code can work from here (its line's id): the direct join only, until
                                          // the plain join's time limit (a host whose router forwarded the port still answers)
    bool plain = false;                   // an ordinary join (no reply code): the page only counts the seconds
    std::string joinKey;                  // ... and its join key, as the gate gave it
    // a friend in the host's home (src/home_join.h)
    uint32_t codeIp = 0;                  // the invite's outside IPv4 address
    uint32_t home = 0;                    // the invite's home-network address (0: the invite holds none)
    bool stunDone = false;                // this game's outside address is known (or no server answered)
    HomeJoin::Decision decision;          // the one release point of the home-network address (src/home_join.h)
    bool sameHome = false;                // ... and it is the invite's: one home, no reply code
    bool offline = false;                 // ... or none could be learned (no internet here): the home network as well
    uint32_t homeAt = 0;                  // when the home network's look started (SDL ticks; 0: not started)
    bool homeSlowTold = false;            // the "what to check" stage was logged
};
GuestPunch s_gp;
// a guest's join target as the join started: a retry or an automatic rejoin goes there, never to what the box holds
// later; and the way that worked (the invite's home-network address or not), kept with the session
struct JoinedRoute
{
    bool set = false;
    std::string host, key;
    JoinTarget::Result res;
    bool viaHome = false;        // the join went to the invite's home-network address
    std::string localAddrs;      // this computer's addresses then: while they are the same, it is still in that home
    bool boxCode = true;         // the join box as the player left it (its mode and text): Stop on a rejoin puts it back
    std::string boxText;
};
JoinedRoute s_route;      // the session's (set when a join the player started got in)
JoinedRoute s_pending;    // the join the player started, until it gets in
void OfferInvite(NC_STACK_ypaworld *yw);   // "Join a friend" opened: a join link or a copied invite in the box

struct Row
{
    RowKind kind = ROW_BLANK;
    std::string left, right;
    int level = -1;   // ROW_SAVEPICK: the saved game's mission (0: the single-player save, -1: none, a new start)
    bool dim = false; // drawn in the dim colour (VR: a row it cannot use there, with the reason as its value)
    NetSeats::Binding who;   // ROW_GUEST: the seat's connection when the row was built (only that one is ever removed)
};

// Headset menus use the ordinary lobby and transport. The laser selects a row,
// grip steps back and the keypad replaces the keyboard for codes.
bool VrUi()
{
#ifdef UA_VR_ENABLED
    return VR::Active();
#else
    return false;
#endif
}
bool s_quick = false;
bool s_remove = false;
int s_removeLevel = 0;
std::string s_removeLabel;

void ResetRemoval()
{
    s_remove = false;
    s_removeLevel = 0;
    s_removeLabel.clear();
}

CoopKeypad::Pad s_pad;          // the keypad (open: it takes the page's input and its rows)
int s_padReturnRow = 0;         // the row it was opened from (chosen again when it closes)
uint32_t s_pageFrame = 0;      // the page frames handled (src/fresh_press.h)
CodeReveal s_reveal;           // hidden codes shown by a click on a code row (src/code_reveal.h)
FreshPress s_fresh;            // Enter / A act only on a fresh press after what they act on changed
bool s_padLast = false;         // the last input came from a controller (key-caps then show its buttons)
Common::Point s_pointer;        // the pointer's last screen position (the key under it is lit)
MenuPointer::State s_ptr;       // the mouse on the rows (src/menu_pointer.h)
const int kPadFirstRow = 3;     // the keypad's rows: the field, its check line, a blank row, then the keys

// where the co-op session is on this computer
enum Stage
{
    ST_NONE,            // no session (the page may be open on its menu, host or join rows)
    ST_LOBBY,           // in a session, the page's lobby
    ST_BRIEF_PENDING,   // the briefing opens in a moment (the campaign screen must be set up first)
    ST_BRIEFING,        // the campaign's briefing screen shows the mission
    ST_MISSION,         // the mission is being loaded or played
    ST_AFTER,           // the mission ended: debriefing, then the lobby again
    ST_GO_WAIT          // the host: GO waits (a stated time) for a guest whose briefing is not on its screen yet
};

GuiList s_list;
bool s_inited = false;
bool s_open = false;
int s_diffShown = -1;               // the difficulty the lobby shows (-1: none yet)
int s_stationShown = -1;            // the station's movement the lobby shows (-1: none yet)
int s_turningShown = -1;            // ... and its turning
Mode s_mode = MODE_MENU;
// the lobby's and the join page's second pages (the lobby keeps everything; the rarely used rows moved there)
enum Sub { SUB_NONE, SUB_MORE, SUB_NET };
Sub s_sub = SUB_NONE;
std::vector<Row> s_rows;
// the player is typing in a row (a key, a Backspace or a plain paste went into it, and that row is still the chosen
// one): nothing the page does by itself takes the choice away from it (StripFrame, an offered reply, ChooseRow)
bool s_editing = false;
RowKind s_editKind = ROW_BLANK;
bool s_pasteFound = false;   // a paste this frame filled the join box with an invite
int s_stripSig = -1;   // the strip's state last frame (the step to do now and its row): a change chooses that row
int s_hintPad = 0;
CmdStream s_box;
std::string s_msg;
std::string s_msg2;                 // a second message line (the second line of a refusal)
bool s_msgError = false;
int s_msgRow = -1;                  // the row chosen when the message came (a short screen: ShortLobby)
// the status line under the page's title (src/coop_status.h)
std::string s_statusNote;           // the host: a friend's game of another version was turned away (shown for a while)
uint32_t s_statusNoteAt = 0;
bool s_statusNoteErr = false;       // ... drawn as a warning (a refused paste, a way that did not open)
uint32_t s_statusNoteMs = 20000;    // ... for this long
bool s_clipReply = false;           // the host: the clipboard holds a friend's reply for this game, not taken yet
bool s_clipLookMain = false;        // ... the lobby's main page was shown at the last look (a new showing looks again)
uint32_t s_clipLookGains = 0;       // ... the window's focus gains then (one more: the host came back: look again)

// the host's status line says this for a while (a refused paste, a reply taken, a friend that joined)
// the paste key as this system names it (src/reply_step.h): Cmd+V on a Mac, Ctrl+V elsewhere
std::string SysKeys(const std::string &t)
{
#ifdef __APPLE__
    return ReplyStep::PasteKeyFor(t, true);
#else
    return ReplyStep::PasteKeyFor(t, false);
#endif
}

void HostNote(const std::string &t, bool error, uint32_t ms = 10000)
{
    s_statusNote = t;
    s_statusNoteAt = SDL_GetTicks();
    s_statusNoteErr = error;
    s_statusNoteMs = ms;
}
bool s_joinFailed = false;          // the last join failed: its row reads "Try again"
bool s_lastJoinHomeOnly = false;   // scope of the attempted code, independent of later edits to the join box
bool s_lastJoinByAddress = false;   // ... it went to a typed address (not an invite code)
uint32_t s_hostedAt = 0;            // the host: when this session started (the network set-up's seconds)
// Invite a friend: the host's message is copied once the network set-up is done; the guest's pasted message
bool s_autoCopy = false;
std::string s_meetCode; // canonical while the current lobby is registered
bool s_meetStarted = false;
Meet::State s_meetState = Meet::Idle;
std::string s_meetFields;
Meet::Bookmarks s_links;
std::string s_hostRoom, s_meetInvite, s_visitSecret;
struct PendingVisit { int id; uint32_t at; };
std::vector<PendingVisit> s_visits;
uint32_t s_visitChanged = 0;
bool s_visiting = false;
uint32_t s_retireAsk = 0;

bool s_messageCopied = false;
bool s_copiedHomeOnly = false;   // describes the actual clipboard copy, even if the next network check differs
uint32_t s_messageCopiedAt = 0;
bool s_invitePasted = false;
std::string s_inviteName;           // the guest: the host's callsign from the pasted message ("" if none)
// where the join box's invite came from; set only with InviteSource, together with the callsign and the usage stats'
// route, so no change leaves an older invite's name or origin behind
// FROM_LIST (lanfind hook): a game's row on the home network's list filled the address box; any edit, paste or change
// of mode makes it FROM_TYPED again
enum InviteFrom { FROM_TYPED, FROM_LINK, FROM_OFFER, FROM_PASTE, FROM_LIST };
InviteFrom s_inviteFrom = FROM_TYPED;

bool s_hostEnded = false;    // the join page after the host ended the game (after a mission): the status line says so
std::string s_endedBy;       // ... who did ("": not known)
std::string s_deadInvite;    // ... and the ended game's invite: never offered from the clipboard again (a paste still works)

void InviteSource(InviteFrom from, const std::string &name = std::string())
{
    s_hostEnded = false;   // (something new in the box: the page's line is about it now)
    s_endedBy.clear();
    s_inviteFrom = from;
    s_inviteName = from == FROM_TYPED ? std::string() : name;
    s_invitePasted = from == FROM_LINK || from == FROM_OFFER || from == FROM_PASTE;
    UsageStats::CoopJoinLink(from == FROM_LINK);   // usage stats (opt-in): the join's route goes with its text
}

void DropOffer(const char *why);   // (below)

Role s_role = ROLE_NONE;
std::vector<uint64_t> s_resumeExtra;  // a resume's connections outside its ready group: excluded once the saved game is built
Stage s_stage = ST_NONE;
std::vector<int> s_missions;        // the host's open missions
int s_missionAt = 0;
std::set<int> s_together;           // the host profile's "played together" marks
std::string s_callsign;
NameEditor s_nameEdit;
std::string s_address;
// Join a mission: the box's mode, chosen by the player on the "Join with" row (src/join_target.h): the host's address
// (false, as before invite codes) or an invite code (true); each mode keeps its own text
bool s_joinCode = true;   // (an invite is what a player is most likely given; the address is under Network)
std::string s_codeText;
const size_t kCodeMax = JoinTarget::kCodeTextMax;   // (the internet code is 24 characters with its dashes)
int s_briefLevel = 0;
int s_briefDelay = 0;
Outcome s_outcome = OUT_NONE;
int s_outcomeMission = 0;
std::vector<int> s_passTo;          // the host: the missions the won gate opens
std::string s_hostName;             // the guest: the host's callsign (the result line)
bool s_rejoin = false;
std::string s_goneKept;   // a guest rejoining after the mission: how its connection first ended (the line if the tries end)
bool s_rjInFlight = false;  // a rejoin try is under way (ConnectBegin): ConnectStep each frame, Stop cancels it
std::string s_rjKey;        // ... its join key
bool s_afterLoss = false;  // the guest's connection had already ended when the mission was taken down: decided after
                           // the debriefing with the same rule as a loss during it (no rejoin armed before that)
int s_goneKind = 0;       // ... and its kind (NC_STACK_windp::END_*): the closed-way advice only after a loss, never a host quit
#ifdef UA_TEST_HOOKS
bool s_testDropLost = false;   // UA_TEST_GUEST_DROP_AFTER dropped this connection: it counts as lost (as a real drop would)
#endif
uint32_t s_rejoinAt = 0;   // the next rejoin try is not before this time (SDL ticks; the same at any frame rate)
const uint32_t kRejoinFirstMs = 1000, kRejoinGapMs = 2000;
int s_rejoinTries = 0;
std::string s_rejoinLast;   // the rejoin's last event (how the connection ended, then each failed try's line)
int s_rejoinSecsShown = -1; // the "next try in" seconds the rows show (rebuilt when it changes)
bool s_retryHelps = true;   // the last failed join: "Try again" can work (src/lobby_guard.h RetryHelps), else "Connect"
uint16_t s_lastLocalPort = 0;   // a guest: the local UDP port of its last joined session (a rejoin starts from it)
bool s_joinedPunched = false;   // a guest: its session was joined without router setup (the reply codes swapped)
int s_lastLevelSeen = 0;
decltype(NC_STACK_ypaworld::_playersStats) s_statsBefore;   // the host profile's totals when the mission started
bool s_haveStats = false;
bool s_arrived = false;             // back on the title after the mission (once)
bool s_backFromMission = false;     // in the lobby again after a shared mission, until the next start: the status line
                                    // says what happens next (src/coop_status.h)
// the campaign state (BaseTake / BaseRestore) and the profile's callsign, in this game's memory only
std::string s_base;
std::string s_baseUser;             // the profile the copy belongs to
bool s_haveBase = false;
bool s_dirty = false;               // the live tables may hold a briefing's, a mission's or a debriefing's rules
bool s_restoreFailed = false;       // a put-back failed: no profile file is written for the rest of this run
bool s_textOnly = false;            // the copy is being built
bool s_committing = false;          // the host's win is being saved
bool s_scoreFold = false;           // the host's win: its score is added now (once)
std::string s_profileCallsign;
bool s_holdCallsign = false;
uint8_t s_briefId = 0;              // the host: the id of the briefing shown last (each SHOW BRIEFING a new one)
int s_guestBriefId = 0;             // the guest: the id of the briefing it shows
uint32_t s_briefSerial = 0;         // the host: the last briefing open / close sent (each a new number, this session)
uint32_t s_guestBriefSerial = 0;    // the guest: the newest briefing open / close it took (older ones change nothing)
int s_advertised = 0;               // the host: the mission the open session was opened under (its name)
bool s_lossPending = false;         // the host: the shared station is lost (set after the frame)
bool s_notCoop = false;             // the last join found a session that is not a co-op mission
std::set<uint64_t> s_seenConns;     // the host: guest connections already told the mission
// the host: the guest connections (one to three) the briefing was shown to, frozen when it opened; each seat's
// acknowledgement (the briefing id and mission it shows) is kept in the seat registry (src/net_seats.h briefAck)
std::set<uint64_t> s_briefSet;
uint32_t s_deadAt = 0;              // the host: when the shared station was seen destroyed
std::string s_failMsg;              // shown on the page once the title is back
std::string s_resumeFailMsg;        // the host: its saved game could not be loaded (the lobby again, with this line)
std::string s_cancelMsg;            // the host: why the last start was cancelled (shown as the result line)
// the per-seat time limits and the restart (src/coop_flow.h): when each wait began (wall ms; 0 = none)
// Each wait takes a snapshot of the bindings it waits for when it begins: a player who joins during it has its own
// wait later (it never takes over somebody else's time), and only players of the snapshot can be left behind.
CoopFlow::WallWait s_readyWait;     // the host: SHOW BRIEFING waits for guests that are not READY
std::set<NetSeats::Binding> s_readySnap;
// the lobby's question (src/lobby_guard.h): while it is open the page shows only it; Back, Esc and B give the safe answer
enum AskKind { ASK_NONE, ASK_WITHOUT, ASK_END, ASK_LEAVE, ASK_RELAX, ASK_REMOVE };
AskKind s_ask = ASK_NONE;
RowKind s_askFrom = ROW_BLANK;   // the row chosen when the question opened (STAY goes back to it)
int s_askFromRow = -1;           // ... its place on the page (the changing answer is never put there: AnswerShift)
// every question that opens or closes is a new generation (src/lobby_guard.h AnswerClickCounts): a press of the pointer
// from another generation, from the poll that opened it, or the opening double-click's second click never answers it
uint32_t s_askGen = 1;
uint32_t s_askChangedFrame = 0xffffffffu;
uint32_t s_askChangedMs = 0;
void SetAsk(AskKind k);   // (below: the question opens or closes; pending pointer presses are dropped)
std::vector<NetSeats::Binding> s_askWho;   // ASK_WITHOUT: the friends not ready it names
int s_rmSeat = -1;                 // ASK_REMOVE: the seat pressed ...
NetSeats::Binding s_rmWho;         // ... its connection then (only that one is removed: src/lobby_guard.h RemoveHolds)
std::string s_rmName;              // ... and its name then (a value in the lines, never part of a format)
std::string s_askNames;
std::string StartWaitingText();   // (below)
CoopFlow::WallWait s_goWait;        // the host: GO waits for guests whose briefing does not show yet (snapshot: s_briefSet)
bool s_restartPending = false;      // the host: the mission starts again once every seat of it is back
CoopFlow::WallWait s_restartWait;
int s_restartLevel = 0;             // ... the ended mission's level (pinned: the selection cannot change meanwhile)
int s_afterNext = 0;                // the host: the mission the lobby offers after the last one (kept session)
// the campaign of the session (src/coop_manifest_net.h): this game's own campaign state while it plays another
// campaign's (in memory only), the campaigns open to the host, the next campaign after a won finale
std::string s_ownBase;
bool s_ownHave = false;
uint8_t s_unlocked = 1;
int s_chainTo = -1;
uint32_t s_missingShown = 0;        // a guest: the manifest whose "cannot play it" line was shown
std::string s_missingLine;          // ... its first line (it goes once a campaign this computer can play is current)
bool s_crcWaiting = false;          // a guest: its data check waits for the host's campaign
uint32_t s_switchFailedFor = 0;     // a guest: the manifest whose campaign could not be taken here (not tried again)
bool s_quitAsGuest = false;         // the game quits from a guest's session: no profile save on the way out
uint32_t s_readyHeldFor[NetSeats::kSeats] = {0};   // the host: a seat's READY held back for want of the current manifest
                                                   // (the selection it was for; it counts once the seat holds the state)
uint32_t s_readyHeldGen[NetSeats::kSeats] = {0};   // ... and the seat binding's generation it came from
uint32_t s_readyHeldId[NetSeats::kSeats] = {0};    // ... and the host's manifest that was current then
uint32_t s_readyManifest = 0;                      // a guest: the campaign manifest its READY was given on (0: not ready)
bool s_winSaved = false;
bool s_wonStateTried = false;       // the host: this mission's won state was written at the beam (and how it went)
bool s_wonStateOk = false;
bool s_hadFin = false;              // ... the won state there was before it, kept in memory until the profile is saved
std::string s_prevFin;            // the host: the last won mission is on disk (only then the next campaign opens)
#ifdef UA_TEST_HOOKS
uint32_t s_briefLateUntil = 0;      // test aid UA_TEST_BRIEF_LATE: this briefing opens no earlier than this (wall ms)
#endif
// a guest: a briefing open or close that arrived while the briefing's video played (taken once the player returned)
struct Deferred
{
    bool valid = false, open = false;
    int id = 0;
    uint32_t selRev = 0, serial = 0;
} s_deferred;

std::string Adv(int id)
{
    return Locale::Text::Advanced(id);
}

std::string Fill(int id, const std::string &a)
{
    std::string t = Adv(id);
    const size_t at = t.find("%s");
    if ( at != std::string::npos )
        t.replace(at, 2, a);
    return t;
}

void Log(const std::string &s)
{
    printf("[COOP] %s\n", s.c_str());
    fflush(stdout);
}

// this game is still in the co-op session's transport (a kept session after a mission)
bool u_InSession(NC_STACK_ypaworld *yw)
{
    return g_netShared.Active() && yw->_GameShell && yw->_GameShell->netSelMode == UserData::NETSCREEN_INSESSION &&
           (g_netShared.Host() || (yw->_netDriver && yw->_netDriver->IsConnected()));
}

// a guest the host left behind: why (the reason came on the disconnect, src/windp.h); empty when it was not that
std::string s_releasedKept;   // ... taken when the mission ended on it, shown once the title opens
std::string ReleasedLine(NC_STACK_ypaworld *yw)
{
    int id = CoopFlowNet::TakeReleased(yw);
    // this computer refused the host's mission state itself: said so even when the host's reason did not come
    if ( JoinRunNet::TakeGuestRefused() && !id )
        id = Locale::ADV_JOIN_LEFT_REFUSED;
    std::string line = id ? Adv(id) : std::string();
    if ( line.empty() )
        line.swap(s_releasedKept);
    s_releasedKept.clear();
    return line;
}

// an invite the page offered from the clipboard, not taken: Back declines it and every new offer replaces it; the box
// is left empty (a declined offer is never offered again from memory, never joined later by mistake)
void DropOffer(const char *why)
{
    if ( s_inviteFrom != FROM_OFFER )
        return;
    s_codeText.clear();
    InviteSource(FROM_TYPED);
    Log(fmt::sprintf("join page: the offered invite is dropped (%s)", why));
}

bool Selectable(const Row &r)
{
    return r.kind != ROW_BLANK && r.kind != ROW_INFO && r.kind != ROW_HEAD && r.kind != ROW_PLAYER;
}

// a join that waits for its host keeps its name and target: those boxes take no keys then (C and the controller's X
// copy the reply from any row, a paste or a key never changes what the waiting join goes to)
bool Typed(const Row &r)
{
    if ( (r.kind == ROW_CALLSIGN || r.kind == ROW_ADDRESS) && s_mode == MODE_JOIN && s_gp.active )
        return false;
    return r.kind == ROW_CALLSIGN || r.kind == ROW_ADDRESS || r.kind == ROW_CHAT;
}

void SetMessage(const std::string &m, bool error, const std::string &second = std::string())
{
    s_msg = SysKeys(m);   // (the paste key as this system names it)
    s_msgError = error;
    s_msg2 = second == " " ? std::string() : SysKeys(second);
    s_msgRow = s_list.selectedEntry;
}

// ---- the host's campaign
std::string TogetherFile(NC_STACK_ypaworld *yw)
{
    return fmt::sprintf("save:%s/coop.def", yw->_GameShell->UserName);
}

// false: the file is there but could not be read (its marks must not be lost by writing a new one)
bool ReadTogether(NC_STACK_ypaworld *yw)
{
    s_together.clear();
    if ( !uaFileExist(TogetherFile(yw)) )
        return true;
    FSMgr::FileHandle *f = uaOpenFileAlloc(TogetherFile(yw), "r");
    if ( !f )
        return false;
    std::string text;
    char line[256];
    while ( f->gets(line, sizeof(line) - 1) )
        text += line;
    const bool toEnd = f->eof();   // a read error also ends the loop: then the file was not read to its end
    delete f;
    if ( !TogetherReplaceAllowed(true, true, toEnd) )
        return false;
    s_together = ParseTogether(text);
    return true;
}

void MarkTogether(NC_STACK_ypaworld *yw, int mission)
{
    if ( !ReadTogether(yw) )
    {
        Log(fmt::sprintf("the played-together file could not be read: mission %d not marked (the older marks stay)", mission));
        return;
    }
    s_together.insert(mission);
    if ( uaReplaceFile(TogetherFile(yw), FormatTogether(s_together)) )
        Log(fmt::sprintf("mission %d marked as played together in %s's profile", mission, yw->_GameShell->UserName));
    else
        Log(fmt::sprintf("the played-together mark for mission %d could not be written", mission));
}

void GatherMissions(NC_STACK_ypaworld *yw)
{
    const auto &regions = yw->_globalMapRegions.MapRegions;
    std::vector<int> status(regions.size());
    std::vector<bool> has(regions.size());
    for ( size_t i = 0; i < regions.size(); i++ )
    {
        status[i] = regions[i].Status;
        has[i] = !regions[i].MapDirectory.empty();
    }
    s_missions = OpenMissions(status, has);
    ReadTogether(yw);
}

int MissionIndex(int id)
{
    for ( size_t i = 0; i < s_missions.size(); i++ )
        if ( s_missions[i] == id )
            return (int)i;
    return -1;
}

std::string MissionLabel(NC_STACK_ypaworld *yw, int id)
{
    if ( id <= 0 )
        return std::string(" ");
    std::string s = yw->GetLevelName(id);
    if ( s_together.count(id) )
        s += "  (" + Adv(Locale::ADV_COOP_TOGETHER) + ")";
    return s;
}

int CurrentMission()
{
    if ( s_missions.empty() )
        return 0;
    return s_missions[std::max(0, std::min(s_missionAt, (int)s_missions.size() - 1))];
}

// ---- the rows
void PushRow(RowKind kind, const std::string &left, const std::string &right = std::string())
{
    Row r;
    r.kind = kind;
    r.left = left;
    r.right = right;
    s_rows.push_back(r);
}

#include "coop_page_lanfind.h"   // lanfind hook: games on your home network (the page's part)

void FeedbackRow(NC_STACK_ypaworld *yw)
{
    if ( !VrUi() && ReportBox::CanShow(yw) )
        PushRow(ROW_FEEDBACK, Adv(s_mode == MODE_JOIN && s_joinFailed ? Locale::ADV_FB_PROBLEM : Locale::ADV_FB_TITLE),
                ReportBox::KeyName(yw));
}

// the lobby's rows after the players (not in VR): its main page, "More options" or "Network (advanced)". Every row of
// the older lobby is still there, on one of the three pages
void BuildLobbyShort(NC_STACK_ypaworld *yw)
{
    const bool host = s_role == ROLE_HOST;
    if ( s_sub == SUB_MORE )
    {
        s_rows.clear();
        LanPushAsk();   // lanfind hook: a request from the home network comes first on every lobby page
        if ( host || CoopMap::HostMapOpen() )
            PushRow(ROW_MAP, Adv(Locale::ADV_MAP_OPEN));
        PushRow(host ? ROW_FF : ROW_INFO, Adv(Locale::ADV_FF_ROW),
                Adv(CoopCombat::Shown() == CoopCombat::FF_ON ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF));
        PushRow(host ? ROW_STATION : ROW_INFO, Adv(Locale::ADV_STN_ROW),
                StationFlightGame::ShownKnown() ? StationFlightGame::ModeText(StationFlightGame::Shown()) : std::string());
        PushRow(host ? ROW_TURNING : ROW_INFO, Adv(Locale::ADV_TURN_ROW),
                StationTurnGame::ShownKnown() ? StationTurnGame::ModeText(StationTurnGame::Shown()) : std::string());
        if ( host )
            PushRow(ROW_SAVE, Adv(Locale::ADV_SAVE_ROW),
                    CoopSaveNet::HostChosen() ? CoopSaveNet::EntryText(yw, CoopSaveNet::HostChosenLevel(), CoopSaveNet::HostChosenHeader().date)
                                              : Adv(Locale::ADV_SAVE_NONE));
        else if ( CoopSaveNet::GuestOffer().id )
            PushRow(ROW_INFO, Adv(Locale::ADV_SAVE_GUEST_ROW),
                    CoopSaveNet::EntryText(yw, CoopSaveNet::GuestOffer().level, CoopSaveNet::GuestOffer().date));
        return;
    }
    if ( s_sub == SUB_NET && host )
    {
        s_rows.clear();
        LanPushAsk();   // lanfind hook
        PushRow(ROW_UPNP, Adv(Locale::ADV_UPNP_ROW), Adv(NetHelp::Describe(NetHelpGame::Shown(), NetHelpGame::External()).value));
        PushRow(ROW_PUNCH, Adv(Locale::ADV_PUNCH_ROW), PunchValue(yw));
        if ( s_punchOn )
            PushRow(ROW_REPLY_INPUT, Adv(Locale::ADV_MEET_REPLY), s_replyText);
        const Invite inv = InviteNow();
        PushRow(ROW_INVITE, Adv(!s_outsideNeedsCode ? Locale::ADV_INVITE_ADDRESS : inv.internet ? Locale::ADV_INVITE_ROW_NET : Locale::ADV_INVITE_ROW_HOME),
                inv.code.empty() ? std::string("-") : inv.code);
        PushRow(ROW_OUTSIDE, Adv(Locale::ADV_LG_OUTSIDE_ROW), Adv(s_outsideNeedsCode ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF));
        if ( !s_hostRoom.empty() && !s_links.secret.empty() )
            PushRow(ROW_RETURN_RETIRE, Adv(Locale::ADV_RETURN_RETIRE));
        PushRow(ROW_REACH, Adv(Locale::ADV_REACH_ROW), Adv(ReachText(HostReach(yw))));
        return;
    }
    s_rows.push_back(Row());
    LanPushAsk(true);
    // A pending home-network request temporarily occupies the invitation controls' space.
    if ( host && !s_askShown )
    {
        PushRow(ROW_COPYINVITE, Adv(Locale::ADV_ST_COPY_AGAIN));
        if ( !s_visits.empty() && s_ask == ASK_NONE )
        {
            PushRow(ROW_RETURN_NO, Adv(Locale::ADV_LF_ASK_OUT));
            s_rows.back().level = s_visits.front().id;
            if ( (int)yw->_netDriver->GetPlayerCount() < NetSeats::kSeats )
            {
                PushRow(ROW_RETURN_YES, Adv(Locale::ADV_LF_ASK_IN));
                s_rows.back().level = s_visits.front().id;
            }
        }
        else if ( !s_hostRoom.empty() )
            PushRow(ROW_RETURN_COPY, Adv(Locale::ADV_RETURN_COPY), Adv(Locale::ADV_RETURN_ASK));

        // friends outside get in with a reply: it is pasted right here (Ctrl+V, or Enter when the clipboard holds one)
        if ( (s_meetCode.empty() || s_clipReply) && HostReach(yw) == NetPunch::REACH_CODES && (int)yw->_netDriver->GetPlayerCount() < NetSeats::kSeats )
            PushRow(ROW_PASTEREPLY, Adv(s_meetCode.empty() ? Locale::ADV_HJ_ROW_PASTE : Locale::ADV_MEET_REPLY), SysKeys(Adv(s_clipReply ? Locale::ADV_HJ_ROW_PASTE_CLIP : Locale::ADV_HJ_ROW_PASTE_KEY)));
        LanPushShowRow();   // lanfind hook: "Show to people on this network"
    }
    else if ( !host && CoopMap::HostMapOpen() )
        PushRow(ROW_MAP, Adv(Locale::ADV_MAP_OPEN));   // (a guest: back to the host's open map at once)
    if ( !host && !Meet::Room(s_route.boxText).empty() && s_links.Find(s_route.boxText) < 0 )
        PushRow(ROW_RETURN_SAVE, Adv(Locale::ADV_RETURN_SAVE), s_hostName);
    PushRow(ROW_MORE, Adv(Locale::ADV_ST_MORE), Adv(host ? Locale::ADV_ST_MORE_TAG : Locale::ADV_ST_MORE_TAG_GUEST));
    if ( host )
        PushRow(ROW_NETWORK, Adv(Locale::ADV_ST_NETWORK), ">");

    FeedbackRow(yw);
    // The chat lives inside the fixed-height list. Leave and the editor stay put even at 640x480.
    // A pending admission can take the spacer and unused seats, never a player or an answer.
    const int room = kChatField - kChatRows;
    LanAsk::FitRows(s_rows, room, 0, [](const Row &r) { return r.kind == ROW_BLANK; });
    for ( int i = (int)s_rows.size() - 1; i >= 0 && (int)s_rows.size() > room; --i )
        if ( s_rows[i].kind == ROW_INFO && s_rows[i].dim && !s_askShown )
            s_rows.erase(s_rows.begin() + i);
    // An unusually busy lobby still has this action under More options. Never displace chat or an admission.
    if ( (int)s_rows.size() > room && s_rows.back().kind == ROW_FEEDBACK )
        s_rows.pop_back();
    while ( (int)s_rows.size() < kChatField )
        s_rows.push_back(Row());
    PushRow(ROW_CHAT, Adv(Locale::ADV_CHAT));
}

std::vector<LobbyGuard::Guest> GuardGuests();   // (below)

// "Waiting for 2 players" on the Start row while Start waits for friends not ready ("" otherwise)
// "Continue without ...?" still names exactly the friends not ready now (src/lobby_guard.h AskSameGroup)
bool AskedGroupHolds()
{
    std::vector<int> asked;
    for ( const NetSeats::Binding &b : s_askWho )
        asked.push_back(g_netShared.table.SeatOfBinding(b));
    return LobbyGuard::AskSameGroup(GuardGuests(), asked);
}

std::string NotReadyNames(const std::vector<LobbyGuard::Guest> &g);   // (below)

// the line while Start waits: who it waits for, and when another friend is ready how to start without them (the
// second press of Start asks first; on the map: back to the lobby for it)
std::string WaitLine()
{
    const std::vector<LobbyGuard::Guest> g = GuardGuests();
    switch ( LobbyGuard::WaitSays(g, CoopMap::Shown()) )
    {
    case LobbyGuard::WAIT_START_AGAIN: return Fill(Locale::ADV_LG_START_AGAIN, NotReadyNames(g));
    case LobbyGuard::WAIT_MAP_TO_LOBBY: return Fill(Locale::ADV_LG_MAP_START_AGAIN, NotReadyNames(g));
    default: return Fill(Locale::ADV_LG_WAIT_LINE, NotReadyNames(g));
    }
}

std::string StartWaitingText()
{
    if ( !s_readyWait.armed )
        return std::string();
    const std::vector<LobbyGuard::Guest> g = GuardGuests();
    const int n = (int)g.size() - LobbyGuard::ReadyCount(g);
    if ( n <= 0 )
        return std::string();
    return n == 1 ? Adv(Locale::ADV_LG_WAIT_ONE) : fmt::sprintf(Adv(Locale::ADV_LG_WAIT_MANY), n);
}

// the question's rows: the question, a blank row, the safe answer, the changing answer (the page shows nothing else)
// an info row's text wrapped between words over up to `rows` rows (a question or an event that may hold callsigns)
void PushInfoWrapped(NC_STACK_ypaworld *yw, const std::string &text, int rows)
{
    auto measure = [yw](const std::string &t) {
        const int w = GFX::Engine.TextWidth(t);
        return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
    };
    for ( const std::string &l : TextWrap::WrapLines(text, measure, s_list.entryWidth - 4 * yw->_fontBorderW, rows) )
        PushRow(ROW_INFO, l);
}

// the blank row between a question and its answers; one more when the changing answer would sit on the screen row that
// opened the question (a second click there is never taken for it: src/lobby_guard.h AnswerShift)
void AnswerGap()
{
    s_rows.push_back(Row());
    const int goRow = (int)s_rows.size() + 1;   // (the safe answer, then the changing one)
    for ( int i = 0; i < LobbyGuard::AnswerShift(s_askFromRow, goRow); i++ )
        s_rows.push_back(Row());
}

void AskRows(NC_STACK_ypaworld *yw)
{
    switch ( s_ask )
    {
    case ASK_WITHOUT:
        PushInfoWrapped(yw, Fill(Locale::ADV_LG_ASK_WITHOUT, s_askNames), 3);
        AnswerGap();
        PushRow(ROW_ASK_SAFE, Adv(Locale::ADV_LG_WAIT));
        PushRow(ROW_ASK_GO, Adv(Locale::ADV_LG_GO_WITHOUT));
        s_rows.push_back(Row());
        PushInfoWrapped(yw, Adv(Locale::ADV_LG_WITHOUT_TIP), 2);
        break;
    case ASK_END:
    case ASK_LEAVE:
        PushInfoWrapped(yw, Adv(s_ask == ASK_END ? Locale::ADV_LG_ASK_END : Locale::ADV_LG_ASK_LEAVE), 2);
        AnswerGap();
        PushRow(ROW_ASK_SAFE, Adv(Locale::ADV_LG_STAY));
        PushRow(ROW_ASK_GO, Adv(s_ask == ASK_END ? Locale::ADV_LG_END : Locale::ADV_LG_LEAVE));
        s_rows.push_back(Row());
        PushInfoWrapped(yw, Adv(Locale::ADV_LG_STAY_TIP), 2);
        break;
    case ASK_RELAX:
        PushInfoWrapped(yw, Adv(Locale::ADV_LG_ASK_RELAX), 2);
        AnswerGap();
        PushRow(ROW_ASK_SAFE, Adv(Locale::ADV_LG_KEEP));
        PushRow(ROW_ASK_GO, Adv(Locale::ADV_LG_RELAX));
        s_rows.push_back(Row());
        PushInfoWrapped(yw, Adv(Locale::ADV_LG_RELAX_TIP), 2);
        break;
    case ASK_REMOVE:
        PushInfoWrapped(yw, Fill(Locale::ADV_RM_ASK, s_rmName), 2);
        AnswerGap();
        PushRow(ROW_ASK_SAFE, Adv(Locale::ADV_RM_KEEP));
        PushRow(ROW_ASK_GO, Adv(Locale::ADV_RM_REMOVE));
        s_rows.push_back(Row());
        PushInfoWrapped(yw, Fill(Locale::ADV_RM_BACK_TIP, s_rmName), 2);   // (honest: there is no block)
        break;
    default:
        break;
    }
    while ( (int)s_rows.size() < kRows )
        s_rows.push_back(Row());
}

// a guest rejoining after a mission (src/lobby_guard.h Rejoin): the last event, the next step and Stop (the attempt is
// on the status line). The last event is wrapped between words over up to three rows (it may hold a callsign).
void RejoinRows(NC_STACK_ypaworld *yw)
{
    const LobbyGuard::RejoinView v = LobbyGuard::Rejoin(s_rejoinTries, kRejoinTries, s_rejoinAt, SDL_GetTicks());
    s_rejoinSecsShown = v.nextSecs;
    PushInfoWrapped(yw, Fill(Locale::ADV_RJ_LAST, s_rejoinLast.empty() ? Adv(Locale::ADV_COOP_HOST_LEFT) : s_rejoinLast), 3);
    std::string next = v.nextSecs > 0 ? Fill(Locale::ADV_RJ_NEXT, std::to_string(v.nextSecs)) : Adv(Locale::ADV_RJ_TRYING);
    LanRejoinLine(yw, &next);   // lanfind hook: a try that waits for the host's player says so
    PushRow(ROW_INFO, next);
    s_rows.push_back(Row());
    PushRow(ROW_REJOIN_STOP, Adv(Locale::ADV_RJ_STOP));
    while ( (int)s_rows.size() < kRows )
        s_rows.push_back(Row());
}

void BuildRows(NC_STACK_ypaworld *yw)
{
    s_rows.clear();
    UserData *u = yw->_GameShell;
    Row r;
    if ( s_ask != ASK_NONE && s_mode == MODE_LOBBY )
    {
        AskRows(yw);
        return;
    }
    if ( s_rejoin && s_mode == MODE_LOBBY )
    {
        RejoinRows(yw);
        return;
    }
    switch ( s_mode )
    {
    case MODE_MENU:
        PushRow(ROW_CALLSIGN, Adv(Locale::ADV_FIELD_NAME), s_callsign);
        if ( !VrUi() )
            PushRow(ROW_INFO, Adv(Locale::ADV_FIELD_VISIBLE));
        s_rows.push_back(Row());
        r.kind = ROW_HOSTMENU;
        r.left = Adv(Locale::ADV_ST_MENU_INVITE);
        r.right = VrUi() ? std::string() : Adv(Locale::ADV_ST_MENU_INVITE_TAG);
        s_rows.push_back(r);
        s_rows.push_back(Row());
        r = Row();
        r.kind = ROW_JOINMENU;
        r.left = Adv(Locale::ADV_ST_MENU_JOIN);
        r.right = VrUi() ? std::string() : Adv(Locale::ADV_ST_MENU_JOIN_TAG);
        s_rows.push_back(r);
        if ( !VrUi() && Meet::Enabled() )
            for ( size_t i = 0; i < s_links.saved.size(); ++i )
            {
                PushRow(ROW_RETURN_PLAY, Adv(Locale::ADV_RETURN_PLAY), s_links.saved[i].name);
                s_rows.back().level = (int)i;
            }
        s_rows.push_back(Row());
        if ( !VrUi() )
        {
            r = Row();
            r.kind = ROW_CONTINUE;
            r.left = Adv(Locale::ADV_ST_MENU_CONTINUE);
            s_rows.push_back(r);
            s_rows.push_back(Row());
        }
        if ( !VrUi() )
        {
            r = Row();
            r.kind = ROW_HELP;
            r.left = Adv(Locale::ADV_ST_MENU_HELP);
            s_rows.push_back(r);
            FeedbackRow(yw);
        }
        if ( CoopDiag::HasFrozen() )
        {
            // the screen a session's end (or a lost connection) comes back to: the finished mission's report
            s_rows.push_back(Row());
            r = Row();
            r.kind = ROW_DIAG;
            r.left = Adv(Locale::ADV_ST_DIAG_ROW);
            s_rows.push_back(r);
        }
        break;
    case MODE_HOST:
        if ( s_missions.empty() )
        {
            r.kind = ROW_INFO;
            r.left = Adv(Locale::ADV_COOP_HINT_HOST);
            s_rows.push_back(r);
        }
        else
        {
            r.kind = ROW_MISSION;
            r.left = Adv(Locale::ADV_COOP_MISSION);
            r.right = MissionLabel(yw, CurrentMission());
            s_rows.push_back(r);
            s_rows.push_back(Row());
            r = Row();
            r.kind = ROW_OPEN;
            r.left = Adv(Locale::ADV_COOP_OPEN);
            s_rows.push_back(r);
            // after OPEN, so the rows above keep their places (src/join_run_net.h; also in the in-mission menu)
            r = Row();
            r.kind = ROW_JOINRUN;
            r.left = JoinRunNet::MenuRowLabel();
            s_rows.push_back(r);
        }
        break;
    case MODE_JOIN:
        if ( s_sub == SUB_NET && !VrUi() )
        {
            // Network (advanced): what the box takes (an invite or a typed address)
            for ( size_t i = 0; i < s_links.saved.size(); ++i )
            {
                PushRow(ROW_RETURN_FORGET, Adv(Locale::ADV_RETURN_FORGET), s_links.saved[i].name);
                s_rows.back().level = (int)i;
            }
            r.kind = ROW_JOINMODE;
            r.left = Adv(Locale::ADV_INVITE_JOIN_WITH);
            r.right = Adv(s_joinCode ? Locale::ADV_INVITE_ADDRESS : Locale::ADV_COOP_ADDRESS);
            s_rows.push_back(r);
            break;
        }
        // Keep the invite and Connect at the top, even while nearby games appear or disappear.
        r.kind = ROW_ADDRESS;
        r.left = Adv(s_joinCode ? Locale::ADV_INVITE_ADDRESS : Locale::ADV_COOP_ADDRESS);
        r.right = s_joinCode ? s_codeText : s_address;
        s_rows.push_back(r);
        r = Row();
        if ( VrUi() )
        {
            r.kind = ROW_JOINMODE;
            r.left = Adv(Locale::ADV_INVITE_JOIN_WITH);
            r.right = Adv(s_joinCode ? Locale::ADV_INVITE_ADDRESS : Locale::ADV_COOP_ADDRESS);
            s_rows.push_back(r);
            r = Row();
        }
        r.kind = ROW_CONNECT;
        r.left = Adv(s_joinFailed && s_retryHelps ? Locale::ADV_ST_TRY_AGAIN : Locale::ADV_COOP_CONNECT);
        s_rows.push_back(r);
        FeedbackRow(yw);
        if ( s_gp.active && !s_gp.code.empty() )
        {
            // a join without router setup waits: this game's reply code for the host (Enter, C, X copy it)
            s_rows.push_back(Row());
            r = Row();
            r.kind = ROW_REPLY;
            r.left = Adv(VrUi() ? Locale::ADV_VR_REPLY_ROW : Locale::ADV_HJ_REPLY_ROW);   // (VR: no copy, the card)
            r.right = s_gp.code;
            s_rows.push_back(r);
        }
        if ( !VrUi() )
        {
            s_rows.push_back(Row());
            r = Row();
            // An invite link can open Join directly. The player can change their name without losing the invitation.
            if ( !s_gp.active )
            {
                PushRow(ROW_CALLSIGN, Adv(Locale::ADV_FIELD_NAME), s_callsign);
                s_rows.push_back(Row());
            }
            LanPushRows(yw);   // lanfind hook: nearby games follow the invitation and name
            r.kind = ROW_NETWORK;
            r.left = Adv(Locale::ADV_ST_NETWORK);
            r.right = ">";
            s_rows.push_back(r);
        }
        if ( CoopDiag::HasFrozen() )
        {
            s_rows.push_back(Row());
            r = Row();
            r.kind = ROW_DIAG;
            r.left = Adv(Locale::ADV_ST_DIAG_ROW);
            s_rows.push_back(r);
        }
        break;
    case MODE_LOBBY:
    {
        if ( s_quick )
        {
            r.kind = ROW_HEAD;
            r.left = Adv(Locale::ADV_VR_QUICK);
            s_rows.push_back(r);
            for ( int id : {Locale::ADV_COOP_READY, Locale::ADV_VR_HELP, Locale::ADV_VR_COMING, Locale::ADV_VR_THANKS} )
            {
                s_rows.push_back(Row());
                r.kind = ROW_PHRASE;
                r.left = Adv(id);
                s_rows.push_back(r);
            }
            break;
        }
        // a guest: "I'm ready" first (chosen when the guest arrives), the rest below it
        const bool guestTop = s_role == ROLE_GUEST;
        const bool hostTop = s_role == ROLE_HOST && !VrUi() && s_sub == SUB_NONE;
        const int upper = kRows - kLobbyTail + (guestTop ? 2 : hostTop ? 1 : 0);
        if ( hostTop )
            PushRow(ROW_BRIEFING, Adv(CoopSaveNet::HostChosen() ? Locale::ADV_SAVE_RESUME : Locale::ADV_ST_START));
        if ( guestTop )
        {
            r.kind = ROW_ME;
            r.left = Adv(Locale::ADV_ST_READY_ROW);
            r.right = Adv(g_netShared.myReady ? Locale::ADV_ST_READY_UNDO : Locale::ADV_ST_READY_KEY);
            s_rows.push_back(r);
            s_rows.push_back(Row());
            r = Row();
        }
        r.kind = s_role == ROLE_HOST ? ROW_MISSION : ROW_INFO;
        r.left = Adv(Locale::ADV_COOP_MISSION);
        if ( s_role == ROLE_HOST && !VrUi() )
            r.left += "  " + Adv(Locale::ADV_COOP_MISSION_MAPKEY);   // (Enter on the row opens the shared map)
        r.right = s_role == ROLE_HOST ? MissionLabel(yw, CurrentMission()) : yw->GetLevelName(u->netLevelID);
        s_rows.push_back(r);
        // the session's difficulty: the host chooses it, every guest sees the host's (src/coop_difficulty_game.h)
        r = Row();
        r.kind = s_role == ROLE_HOST ? ROW_DIFFICULTY : ROW_INFO;
        r.left = Adv(Locale::ADV_DIFF_ROW);
        r.right = CoopDifficultyGame::ShownKnown() ? CoopDifficultyGame::LevelText(CoopDifficultyGame::Shown().level) : std::string();
        s_rows.push_back(r);
        // ... and whether the enemy forces grow with the players (the lobby's description says what both mean)
        r = Row();
        r.kind = s_role == ROLE_HOST ? ROW_SCALING : ROW_INFO;
        r.left = Adv(Locale::ADV_SCALE_ROW);
        r.right = CoopDifficultyGame::ShownKnown() ? CoopDifficultyGame::ScalingText(CoopDifficultyGame::Shown().Scaling()) : std::string();
        s_rows.push_back(r);
        // the players: the host's seat registry (on a guest, the host's roster of it); before the first roster a guest
        // shows the session's player list as it is
        // a guest whose seat is not known yet shows the session's list as it is (it always has its own row there)
        const bool fromSeats = s_role == ROLE_HOST || (g_netShared.rosterSeen && g_netShared.mySeat != 0);
        int seated = 0;
        for ( const NetSeats::Slot &g : g_netShared.table.slots )
            if ( g.state != NetSeats::FREE && g.state != NetSeats::LEAVING )
                seated++;
        r = Row();
        r.kind = ROW_HEAD;
        r.left = fromSeats && seated > 0 ? fmt::sprintf(Adv(Locale::ADV_COOP_PLAYERS_COUNT), seated) : Adv(Locale::ADV_COOP_PLAYERS);
        s_rows.push_back(r);
        if ( s_stage == ST_LOBBY && fromSeats )
        {
            const int me = NetSeats::SeatOfWire(g_netShared.mySeat);
            for ( int st = 0; st < NetSeats::kSeats; st++ )
            {
                const NetSeats::Slot &g = g_netShared.table.slots[st];
                if ( g.state == NetSeats::FREE || g.state == NetSeats::LEAVING || (int)s_rows.size() >= upper )
                    continue;
                r = Row();
                const bool host = st == NetSeats::kHostSeat;
                const bool mine = st == me;
                r.kind = ROW_PLAYER;   // (a guest's own READY is the row at the top)
                r.left = "   " + ((mine && !host) ? Fill(Locale::ADV_ST_YOU, g.name) : g.name);
                // this guest's own READY shows at once from its session state; the others' from the host's roster
                const bool ready = (mine && !host) ? g_netShared.myReady : g.ready;
                // a player that cannot play the host's campaign sits it out: never waited for, so not "Not ready"
                r.right = host ? Adv(Locale::ADV_COOP_HOSTTAG)
                        : g.state == NetSeats::JOINING ? Adv(Locale::ADV_ST_JOINING_TAG)
                        : CoopManifestNet::SitsOutShown(st) ? Adv(Locale::ADV_MAN_SITS_OUT_TAG)
                        : Adv(ready ? Locale::ADV_COOP_READY : Locale::ADV_ST_NOT_READY_YET);
                // the host: a friend's row can be chosen; Enter / A or a click asks "Remove NAME from the game?"
                if ( LobbyGuard::RemoveOffered(s_role == ROLE_HOST, s_stage == ST_LOBBY && !s_rejoin, s_ask != ASK_NONE, host,
                                               g_netShared.table.BindingOf(st).Valid()) )
                {
                    r.kind = ROW_GUEST;
                    r.level = st;
                    r.who = g_netShared.table.BindingOf(st);
                }
                s_rows.push_back(r);
            }
            // the seats still free (the host's lobby and a guest's; not in VR)
            for ( int f = seated; f < NetSeats::kSeats && !VrUi() && (int)s_rows.size() < upper; f++ )
            {
                r = Row();
                r.kind = ROW_INFO;
                r.left = "   " + Adv(Locale::ADV_ST_FREE_SEAT);
                r.dim = true;
                s_rows.push_back(r);
            }
        }
        else if ( s_stage == ST_LOBBY )
        {
            std::vector<TDPPlayerData> players = yw->_netDriver->GetPlayersData();
            std::sort(players.begin(), players.end(), [](const TDPPlayerData &a, const TDPPlayerData &b) { return a.Index < b.Index; });
            for ( const TDPPlayerData &p : players )
            {
                if ( (int)s_rows.size() >= upper )
                    break;
                r = Row();
                const bool host = p.Index == 0;
                r.kind = ROW_PLAYER;   // (a guest's own READY is the row at the top)
                r.left = "   " + ((p.IsItMe() && !host) ? Fill(Locale::ADV_ST_YOU, p.name) : p.name);
                const bool ready = p.Index < u->lobbyPlayers.size() && u->lobbyPlayers[p.Index].Ready;
                r.right = host ? Adv(Locale::ADV_COOP_HOSTTAG) : Adv(ready ? Locale::ADV_COOP_READY : Locale::ADV_ST_NOT_READY_YET);
                s_rows.push_back(r);
            }
        }
        if ( !VrUi() )
        {
            BuildLobbyShort(yw);
            if ( s_sub != SUB_NONE )
                FeedbackRow(yw);
            break;
        }
        // SHOW BRIEFING (the host), the shared campaign map (the host: for everyone; a guest: back to the host's open
        // map), direct friendly fire (the host's option: the host changes it, a guest's row only shows it; after the
        // rows above, so the keys that reach them are as before: src/coop_combat.h), the host's router port forwarding
        // (src/net_helper.h; a guest's row is blank), the Host Station's movement, the chat line
        while ( (int)s_rows.size() < upper )
            s_rows.push_back(Row());
        r = Row();
        if ( s_role == ROLE_HOST )
        {
            r.kind = ROW_BRIEFING;
            r.left = Adv(CoopSaveNet::HostChosen() ? Locale::ADV_SAVE_RESUME : Locale::ADV_COOP_BRIEFING);   // a resume has no briefing
            r.right = StartWaitingText();
        }
        if ( !guestTop )
            s_rows.push_back(r);
        r = Row();
        if ( s_role == ROLE_HOST || CoopMap::HostMapOpen() )
        {
            r.kind = ROW_MAP;
            r.left = Adv(Locale::ADV_MAP_OPEN);
        }
        s_rows.push_back(r);
        r = Row();
        r.kind = s_role == ROLE_HOST ? ROW_FF : ROW_INFO;
        r.left = Adv(Locale::ADV_FF_ROW);
        r.right = Adv(CoopCombat::Shown() == CoopCombat::FF_ON ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF);
        s_rows.push_back(r);
        r = Row();
        if ( s_role == ROLE_HOST )
        {
            r.kind = ROW_UPNP;
            r.left = Adv(Locale::ADV_UPNP_ROW);
            r.right = Adv(NetHelp::Describe(NetHelpGame::Shown(), NetHelpGame::External()).value);
        }
        if ( !guestTop )
            s_rows.push_back(r);
        // the Host Station's movement: the host chooses it, every guest sees the host's (src/station_flight_game.h);
        // after the rows above, so the keys that reach them are as before
        r = Row();
        r.kind = s_role == ROLE_HOST ? ROW_STATION : ROW_INFO;
        r.left = Adv(Locale::ADV_STN_ROW);
        r.right = StationFlightGame::ShownKnown() ? StationFlightGame::ModeText(StationFlightGame::Shown()) : std::string();
        s_rows.push_back(r);
        // ... and its turning (src/station_turn_game.h)
        r = Row();
        r.kind = s_role == ROLE_HOST ? ROW_TURNING : ROW_INFO;
        r.left = Adv(Locale::ADV_TURN_ROW);
        r.right = StationTurnGame::ShownKnown() ? StationTurnGame::ModeText(StationTurnGame::Shown()) : std::string();
        s_rows.push_back(r);
        r = Row();
        r.kind = ROW_CHAT;
        r.left = Adv(Locale::ADV_CHAT);
        if ( VrUi() )
        {
            r.kind = ROW_QUICK;
            r.left = Adv(Locale::ADV_VR_QUICK);
        }
        s_rows.push_back(r);
        // the saved game the next start resumes (src/coop_save_net.h): the host chooses it, a guest sees the host's; after
        // the rows above, so the keys that reach them are as before
        r = Row();
        if ( s_role == ROLE_HOST )
        {
            r.kind = ROW_SAVE;
            r.left = Adv(Locale::ADV_SAVE_ROW);
            r.right = CoopSaveNet::HostChosen() ? CoopSaveNet::EntryText(yw, CoopSaveNet::HostChosenLevel(), CoopSaveNet::HostChosenHeader().date)
                                                : Adv(Locale::ADV_SAVE_NONE);
        }
        else if ( CoopSaveNet::GuestOffer().id )
        {
            r.kind = ROW_INFO;
            r.left = Adv(Locale::ADV_SAVE_GUEST_ROW);
            r.right = CoopSaveNet::EntryText(yw, CoopSaveNet::GuestOffer().level, CoopSaveNet::GuestOffer().date);
        }
        s_rows.push_back(r);
        // the host's invite code (src/invite_code.h): what it is good for in the label, the code as the value; a guest's
        // row is blank. After the rows above, so the keys that reach them are as before
        r = Row();
        if ( s_role == ROLE_HOST )
        {
            const Invite inv = InviteNow();
            static std::string logged;
            if ( inv.code + (inv.internet ? "+" : "") != logged )
            {
                logged = inv.code + (inv.internet ? "+" : "");
                Log(fmt::sprintf("invite code shown: %s (%s)", inv.code.empty() ? std::string("none") : InviteCode::LogText(inv.code),
                                 inv.punch ? "the outside address the STUN servers saw" : inv.internet ? "an internet address" : "the home-network address"));
            }
            r.kind = ROW_INVITE;
            // the option Off: the plain label (the game is not home-network only then, whatever address the code holds)
            r.left = Adv(!s_outsideNeedsCode ? Locale::ADV_INVITE_ADDRESS : inv.internet ? Locale::ADV_INVITE_ROW_NET : Locale::ADV_INVITE_ROW_HOME);
            r.right = inv.code.empty() ? std::string("-") : inv.code;   // (Draw shortens a code wider than the row)
        }
        s_rows.push_back(r);
        // Internet without router setup (the host; a guest's row is blank): its state as the value, or the reply code
        // being typed. After the rows above, so the keys that reach them are as before
        r = Row();
        if ( s_role == ROLE_HOST )
        {
            r.kind = ROW_PUNCH;
            r.left = Adv(Locale::ADV_PUNCH_ROW);
            r.right = !s_replyText.empty() ? s_replyText : PunchValue(yw);
        }
        s_rows.push_back(r);
        // "Can friends reach me?" (the host; a guest's row is blank): one plain line from the router row's result and
        // the STUN answer above, no address in it (src/net_punch.h ReachOf). After the rows above, so the keys that
        // reach them are as before
        r = Row();
        if ( s_role == ROLE_HOST )
        {
            r.kind = ROW_REACH;
            r.left = Adv(Locale::ADV_REACH_ROW);
            r.right = Adv(ReachText(HostReach(yw)));
        }
        s_rows.push_back(r);
        break;
    }
    case MODE_SAVES:
    {
        // the host's saved games of the session's campaign: none (a new start) first, then newest first; one that cannot
        // be resumed says why when chosen
        r.kind = ROW_HEAD;
        r.left = Fill(Locale::ADV_SAVE_LIST_HEAD, CoopManifestNet::CampaignName(CoopManifestNet::Campaign()));
        s_rows.push_back(r);
        r = Row();
        r.kind = ROW_SAVEPICK;
        r.left = Adv(Locale::ADV_SAVE_NONE);
        r.level = -1;
        s_rows.push_back(r);
        const std::vector<CoopSave::Entry> list = CoopSaveNet::HostList(yw);
        if ( list.empty() )
        {
            r = Row();
            r.kind = ROW_INFO;
            r.left = Adv(Locale::ADV_SAVE_LIST_EMPTY);
            s_rows.push_back(r);
        }
        // pages of kSavesPerPage (Left / Right on a row of the list): an old or refused save never hides another
        const int pages = std::max(1, ((int)list.size() + kSavesPerPage - 1) / kSavesPerPage);
        s_savePages = pages;
        s_savePage = std::max(0, std::min(s_savePage, pages - 1));
        if ( s_remove )
            s_rows[0].left = Adv(Locale::ADV_VR_DELETE_PICK);
        if ( pages > 1 && !VrUi() )
            s_rows[0].right = fmt::sprintf(Adv(Locale::ADV_SAVE_PAGE), s_savePage + 1, pages);
        for ( size_t i = (size_t)s_savePage * kSavesPerPage; i < list.size() && i < (size_t)(s_savePage + 1) * kSavesPerPage; i++ )
        {
            const CoopSave::Entry &e = list[i];
            r = Row();
            r.kind = ROW_SAVEPICK;
            if ( s_remove && e.level <= 0 )
                r.kind = ROW_INFO;
            r.level = e.level;
            r.left = "   " + CoopSaveNet::EntryText(yw, e.level, e.date);
            r.right = e.verdict == CoopSave::V_OK ? std::string() : std::string("-");
            s_rows.push_back(r);
        }
        if ( VrUi() )
        {
            // Keep these controls below the entries even on a short page. Confirmation
            // never appears under the trigger that picked the file.
            while ( (int)s_rows.size() < 14 )
                s_rows.push_back(Row());
            r = Row();
            if ( pages > 1 )
            {
                r.kind = ROW_NEXT_PAGE;
                r.left = Adv(Locale::ADV_VR_NEXT);
                r.right = fmt::sprintf("%d / %d", s_savePage + 1, pages);
            }
            s_rows.push_back(r);
            r = Row();
            if ( s_remove || std::any_of(list.begin(), list.end(), [](const CoopSave::Entry &e) { return e.level > 0; }) )
            {
                r.kind = ROW_REMOVE;
                r.left = Adv(s_remove ? Locale::ADV_VR_CANCEL : Locale::ADV_VR_DELETE);
            }
            s_rows.push_back(r);
            if ( s_remove )
            {
                s_rows[1].kind = ROW_INFO;
                if ( s_removeLevel > 0 )
                {
                    r = Row();
                    r.kind = ROW_CONFIRM;
                    r.left = Adv(Locale::ADV_VR_DELETE_CONFIRM);
                    r.right = s_removeLabel;
                    s_rows.push_back(r);
                }
            }
        }
        break;
    }
    }
    // the last row (Leave / Back) is always one of the kRows drawn: blank rows give their place when a page has more
    // (a request from the home network on a full lobby: src/lan_ask.h FitRows)
    if ( !LanAsk::FitRows(s_rows, kRows - 1, 0, [](const Row &x) { return x.kind == ROW_BLANK && x.left.empty() && x.right.empty(); }) )
        Log(fmt::sprintf("rows: %d before the last row, more than the %d drawn", (int)s_rows.size(), kRows - 1));
    while ( (int)s_rows.size() < kRows - 1 )
        s_rows.push_back(Row());
    r = Row();
    r.kind = s_mode == MODE_LOBBY && !s_quick && s_sub == SUB_NONE ? ROW_LEAVE : ROW_BACK;
    r.left = Adv(r.kind == ROW_LEAVE ? Locale::ADV_COOP_LEAVE : Locale::ADV_BACK);
    s_rows.push_back(r);
    LanAskBuilt();   // lanfind hook: a new request takes the choice (REFUSE) and the fresh-press barrier at once
}

void HostResume(NC_STACK_ypaworld *yw, const char *how);   // (below: the resume of the host's saved game)
int SaveListHint();   // (below: the saves list's hint)

// the host's saved game is chosen: the session's options are the save's (a change is refused with the reason)
bool FixedBySave(const char *what)
{
    if ( s_role != ROLE_HOST || !CoopSaveNet::HostChosen() )
        return false;
    Log(fmt::sprintf("%s change refused: the saved game chosen fixes it", what));
    SetMessage(Adv(Locale::ADV_SAVE_FIXED), false);
    return true;
}

int FirstSelectable()
{
    for ( size_t i = 0; i < s_rows.size(); i++ )
        if ( Selectable(s_rows[i]) )
            return (int)i;
    return 0;
}

void SelectRow(int row)
{
    s_list.selectedEntry = std::max(0, std::min(row, kRows - 1));
}

void SelectKind(RowKind kind)
{
    for ( size_t i = 0; i < s_rows.size(); i++ )
        if ( s_rows[i].kind == kind )
        {
            SelectRow((int)i);
            return;
        }
}

// The manual reply has its own alphabet and paste handling, but shares focus behaviour with other fields.
bool InputField(const Row &r)
{
    return Typed(r) || r.kind == ROW_REPLY_INPUT;
}

bool Editing()
{
    const int sel = s_list.selectedEntry;
    if ( s_editing && !(sel >= 0 && sel < (int)s_rows.size() && s_rows[sel].kind == s_editKind && InputField(s_rows[sel])) )
        s_editing = false;   // (the choice left the row typed in: that typing is over)
    return s_editing;
}

void EditStarted()
{
    const int sel = s_list.selectedEntry;
    s_editing = sel >= 0 && sel < (int)s_rows.size() && InputField(s_rows[sel]);
    s_editKind = s_editing ? s_rows[sel].kind : ROW_BLANK;
}

// the one way the page chooses a row by itself (the step to do now, an offered reply or invite): never while the
// player is typing in another row
bool ChooseRow(RowKind kind, const char *why)
{
    if ( Editing() )
    {
        Log(fmt::sprintf("%s: the row stays chosen while the player is typing", why));
        return false;
    }
    for ( size_t i = 0; i < s_rows.size(); i++ )
        if ( s_rows[i].kind == kind && Selectable(s_rows[i]) )
        {
            SelectRow((int)i);
            return true;
        }
    return false;
}

void MoveSelection(int dir)
{
    int at = s_list.selectedEntry;
    for ( int i = 0; i < kRows; i++ )
    {
        at = ((at + dir) % kRows + kRows) % kRows;
        if ( at < (int)s_rows.size() && Selectable(s_rows[at]) )
        {
            SelectRow(at);
            return;
        }
    }
}

// the rows again, the same row kept chosen when it can be
void Rebuild(NC_STACK_ypaworld *yw)
{
    const int keep = s_list.selectedEntry;
    // a guest's own row stays selected when the rows move (its seat arrived, a player joined or left)
    // ... and so does a row typed in (the chat line, the callsign, the join box): its focus survives the rows moving
    const RowKind keptKind = keep >= 0 && keep < (int)s_rows.size() ? s_rows[keep].kind : ROW_BLANK;
    const bool byKind = keptKind == ROW_FEEDBACK || keptKind == ROW_BRIEFING || keptKind == ROW_ME || keptKind == ROW_CHAT || keptKind == ROW_CALLSIGN || keptKind == ROW_ADDRESS ||
                        keptKind == ROW_REPLY_INPUT || (s_mode == MODE_LOBBY && (keptKind == ROW_MORE || keptKind == ROW_NETWORK)) ||
                        (s_mode == MODE_JOIN && (keptKind == ROW_NETWORK || keptKind == ROW_DIAG || keptKind == ROW_BACK));
    const LanKeep lanKeep = LanBefore(keep);   // lanfind hook: the chosen game stays chosen, the rows under the list keep theirs
    BuildRows(yw);
    // lanfind hook: a new request took the choice in this build (REFUSE, src/coop_page_lanfind.h LanAskBuilt): nothing
    // below chooses another row, not even the row typed in
    const bool asked = LanAskTook(lanKeep);
    SelectRow(LanAfter(lanKeep, keep));
    const int now = s_list.selectedEntry;
    if ( byKind && !asked && !(now >= 0 && now < (int)s_rows.size() && s_rows[now].kind == keptKind) )
        for ( size_t i = 0; i < s_rows.size(); i++ )
            if ( s_rows[i].kind == keptKind )
            {
                SelectRow((int)i);
                break;
            }
    if ( keep >= (int)s_rows.size() || !Selectable(s_rows[s_list.selectedEntry]) )
        SelectRow(FirstSelectable());
    LanAskBuilt();   // lanfind hook: never a LET IN the player did not choose
}

void ShowMode(NC_STACK_ypaworld *yw, Mode m)
{
    if ( m != MODE_MENU && m != MODE_JOIN )
        CoopDiag::Dismiss();   // the screen that offered the finished mission's report is left (once it was written)
    if ( m != MODE_JOIN )
    {
        s_hostEnded = false;   // (the ended game's line belongs to that one visit of the join page)
        s_endedBy.clear();
    }
    s_quick = false;
    s_sub = SUB_NONE;
    if ( m == MODE_MENU )
        s_autoCopy = false;
    ResetRemoval();
    SetAsk(ASK_NONE);   // (a page change answers the lobby's question with its safe answer)
    const Mode from = s_mode;
    s_mode = m;
    s_pad.open = false;
    s_fresh.Changed(s_pageFrame);   // a held Enter / A does not act on the new page
    if ( from == MODE_JOIN && m == MODE_MENU )
        DropOffer("the join page was left");
    s_reveal.Reset();               // shown codes are hidden again on every page
    if ( m == MODE_JOIN && VrUi() && !s_joinCode && s_codeText.empty() )
    {
        // VR: the box starts in its invite code mode (a code is what a VR player is most likely given)
        s_joinCode = true;
        if ( s_inviteFrom == FROM_LIST )
            InviteSource(FROM_TYPED);   // (another mode: the list's origin does not go with it)
        Log("join box: invite code (VR)");
    }
    BuildRows(yw);
    SelectRow(FirstSelectable());
    if ( m == MODE_LOBBY && s_role == ROLE_HOST && !VrUi() && !s_askShown )
        SelectKind(ROW_MISSION);   // a fresh Enter must not arm a start before a player has chosen it
    if ( m == MODE_MENU )
        SelectKind(ROW_HOSTMENU);   // keep the one-press host action, with the name directly above it
    s_editing = false;
    s_stripSig = -1;   // the step strip chooses its row on the new page (StripFrame)
    static const char *names[] = {"menu", "host", "join", "lobby", "saved games"};
    Log(fmt::sprintf("page: %s", names[m]));
}

void Allow6ForTests();   // (below)

bool Create(NC_STACK_ypaworld *yw)
{
    Allow6ForTests();   // (the code readers' test switches before anything on the page reads a code: all off in a release game)
    // (in VR too: the page is drawn on the VR panel like every 2D page; a VR player joins from it, VrUi below)
    if ( s_open )
        return true;
    if ( s_inited )
        s_list.Free();
    GuiList::tInit args;
    args.resizeable = false;
    args.numEntries = kRows;
    args.shownEntries = kRows;
    args.maxShownEntries = kRows;
    args.minShownEntries = kRows;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = yw->_screenSize.x * kWidth;
    args.minEntryWidth = args.entryWidth;
    args.maxEntryWidth = args.entryWidth;
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.instantInput = false;
    args.keyboardInput = true;
    args.withHelp = false;
    if ( !s_list.Init(yw, args) )
    {
        ypa_log_out("co-op: unable to create the page\n");
        return false;
    }
    s_inited = true;
    const int top = (int)(yw->_screenSize.y * kCoverTop);
    s_list.SetRect(yw, -1, top + s_list.upperVborder + yw->_fontH + s_list.lowerVborder);
    const int bottom = (int)(yw->_screenSize.y * kCoverBottom + 0.5f);
    const int hintTop = s_list.y + s_list.h;
    s_hintPad = 0;
    while ( s_hintPad < 32 && hintTop + s_list.upperVborder + (2 + s_hintPad) * yw->_fontH + s_list.lowerVborder < bottom )
        s_hintPad++;
    yw->GuiWinOpen(&s_list);
    s_open = true;
    MenuPointer::Reset(&s_ptr);   // (where the pointer is when the page opens is not a move onto a row)
    NC_STACK_winp::SetPadPage(true);
    return true;
}

void ClosePanel(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;
    yw->GuiWinClose(&s_list);
    s_reveal.Reset();
    s_open = false;
    NC_STACK_winp::SetPadPage(false);
    CoopDiag::Dismiss();
}

// ---- this computer's campaign state while it plays co-op
// Opening a briefing or a debriefing reads the mission's level file, which sets the mission's vehicle, weapon and
// building rules in the live tables (a `script =` line even reloads them); the network start clears the player totals.
// In co-op only the host's win may change a profile. So this game keeps, in memory, the campaign state of the profile
// it plays with (totals, carried units, mission states, the saved rules) as it was when the session was set up, and
// again right after the host's win was saved. The live tables are "dirty" from the moment a briefing opens or a mission
// starts until that state is put back (before a mission starts, after every debriefing, when a briefing closes, when
// the session ends, and before the game quits); while they are dirty, or after a put-back failed, no profile file is
// written (NC_STACK_ypaworld::SaveSettings asks ProfileWriteAllowed). The rules come back as a fresh start of the game
// with this profile has them: the start script, then the profile's saved rules.
const uint32_t kCampaignMask = World::SDF_USER | World::SDF_SCORE | World::SDF_BUDDY | World::SDF_PROTO;

bool BaseTake(NC_STACK_ypaworld *yw, const char *why)
{
    std::string text;
    s_textOnly = true;   // building the text writes no callsign file (yw_write_user)
    const bool ok = yw->SettingsText(yw->_GameShell, kCampaignMask, &text, "the co-op copy of the campaign");
    s_textOnly = false;
    if ( !ok || text.empty() )
    {
        Log(std::string("campaign state could NOT be taken (") + why + ")");
        return false;
    }
    s_base = text;
    s_baseUser = yw->_GameShell->UserName;
    s_haveBase = true;
    Log(fmt::sprintf("campaign state taken (%s): profile %s, %d bytes, in memory", why, s_baseUser, (int)text.size()));
    return true;
}

// The definition tables as a fresh start of the game has them before its start script: every vehicle (with its
// station definition), weapon and building slot destroyed with its own destructor and made new (as after a skirmish,
// skirmish.cpp ReloadDefinitions); nothing a briefing, a mission or a debriefing put into any slot stays.
void FreshTables(NC_STACK_ypaworld *yw)
{
    yw->ProtosFreeSounds();
    for ( World::TVhclProto &v : yw->_vhclProtos )
    {
        v.~TVhclProto();
        new (&v) World::TVhclProto();
    }
    for ( World::TWeapProto &w : yw->_weaponProtos )
    {
        w.~TWeapProto();
        new (&w) World::TWeapProto();
    }
    for ( World::TBuildingProto &b : yw->_buildProtos )
    {
        b.~TBuildingProto();
        new (&b) World::TBuildingProto();
    }
}

// The live campaign state as a fresh start of the game with this profile gives it: fresh tables, the start script,
// then the profile's campaign state (`text`, the profile's own settings text). The session's name stays (the user part
// reads the profile's callsign file into it).
const char *LoadCampaign(NC_STACK_ypaworld *yw, const std::string &text, bool restore)
{
    UserData *u = yw->_GameShell;
    FreshTables(yw);
    std::string script = yw->_initScriptFilePath;
#ifndef UA_TEST_HOOKS
    (void)restore;
#endif
#ifdef UA_TEST_HOOKS
    // test aid UA_COOP_RESTORE_FAIL=1: the start script cannot be read when the co-op page puts the campaign back
    if ( getenv("UA_COOP_RESTORE_FAIL") && restore )
        script = "data:scripts/no_such_start_script.scr";
#endif
    if ( !yw->LoadProtosScript(script) )
        return "the start script could not be read";
    const std::string name = u->netPlayerName;
    yw->_levelInfo.Buddies.clear();
    ScriptParser::HandlersList parsers;
    yw->AddSettingsParsers(parsers, kCampaignMask);
    const bool parsed = ScriptParser::ParseStringList(SaveSafety::SplitLines(text), parsers, ScriptParser::FLAG_WARN_UNKNOWN);
    u->netPlayerName = name;
    return parsed ? NULL : "the copy could not be read back";
}

// Put back and check: the state, written again, must be the copy byte for byte. A failure keeps the copy, blocks every
// profile write and every co-op start (GO, host, join, READY); a later put-back or a reload of the profile that succeeds
// clears it.
bool BaseRestore(NC_STACK_ypaworld *yw, const char *why)
{
    if ( !s_haveBase )
        return !s_dirty && !s_restoreFailed;
    UserData *u = yw->_GameShell;
    const char *fail = NULL;
    if ( u->UserName != s_baseUser )
        fail = "another profile is active";
    else
        fail = LoadCampaign(yw, s_base, true);
    if ( !fail )
    {
        std::string again;
        s_textOnly = true;
        const bool ok = yw->SettingsText(u, kCampaignMask, &again, "the co-op check of the campaign");
        s_textOnly = false;
        if ( !ok || again != s_base )
            fail = "the state read back differs from the copy";
    }
    if ( fail )
    {
        s_restoreFailed = true;
        Log(fmt::sprintf("campaign state could NOT be put back (%s: %s): the copy is kept, no profile file is written "
                         "and no co-op mission starts until a put-back or a reload of the profile succeeds", why, fail));
        return false;
    }
    if ( s_restoreFailed )
        Log("the campaign state is back: profile writes allowed again");
    s_dirty = false;
    s_restoreFailed = false;
    Log(std::string("campaign state put back and checked (") + why + ")");
    return true;
}

void BaseDrop()
{
    if ( s_restoreFailed )
        return;   // the copy stays until the state is back (a later put-back can still use it)
    s_base.clear();
    s_haveBase = false;
}

bool ReadText(const std::string &path, std::string *out);

// A commander that has never played campaign c: its first missions open (env:levels.def), nothing won, no station
// upgrades, no totals, the campaign's own beam capacity, no first contact (as a new profile of that campaign starts)
void FreshCommander(NC_STACK_ypaworld *yw)
{
    for ( TMapRegionInfo &mp : yw->_globalMapRegions.MapRegions )
        if ( mp.Status != TMapRegionInfo::STATUS_NONE && mp.Status != TMapRegionInfo::STATUS_NETWORK )
            mp.Status = TMapRegionInfo::STATUS_DISABLED;
    sub_44A1FC(yw);
    yw->_maxRoboEnergy = 0;
    yw->_maxReloadConst = 0;
    yw->_playersStats.fill(World::TPlayerStatus());
    yw->_beamEnergyCapacity = yw->_beamEnergyStart;
    yw->_levelInfo.JodieFoster.fill(0);
    yw->_levelInfo.Buddies.clear();
}

// This computer plays campaign c from now on (src/coop_manifest_net.h): its folders, then the campaign state that
// belongs to it, in memory. Back in the campaign this game started with: its own state as it was when it left it. In
// another one: the host its own profile of that campaign (read, never written here) or a new commander's state; a
// guest always a new commander's (its own profile is not there and nothing is made for it). The campaign copy
// (BaseTake / BaseRestore) is that campaign's from then on, so every put-back stays inside it. Only between missions.
bool SwitchCampaign(NC_STACK_ypaworld *yw, int c, const char *why)
{
    const int from = CoopManifestNet::Campaign();
    if ( c == from )
        return true;
    if ( s_dirty || s_restoreFailed )
    {
        Log(fmt::sprintf("campaign %s not taken (%s): the live state is not the campaign state now", CoopManifestNet::CampaignName(c), why));
        return false;
    }
    UserData *u = yw->_GameShell;
    const bool start = c == CoopManifestNet::StartCampaign();
    // everything the switch changes is kept until the new campaign's state is made and checked: a failure on the way
    // puts this computer back exactly where it was (folders, campaign copy, live state)
    const std::string prevBase = s_base;
    const bool prevHave = s_haveBase;
    // (back home: the folders exactly as this game started with them, not read again from its files)
    if ( !(start ? CoopManifestNet::RestoreStartFolders(yw) : CoopManifestNet::SwitchFolders(yw, c)) )
    {
        const int left = CoopManifestNet::LastSwitchLeft();
        if ( left == 0 )
            return false;   // (nothing changed: what the campaign needs is not here)
        // the world was let go and put back: the campaign copy over it again (its progress, contact flags, carried
        // units), checked; when the folders could not be put back either, nothing starts and nothing is written
        s_base = prevBase;
        s_haveBase = prevHave;
        s_baseUser = u->UserName;
        s_dirty = false;
        s_restoreFailed = false;
        if ( s_haveBase )
            BaseRestore(yw, "a switch that could not complete");
        if ( left == 2 )
        {
            s_restoreFailed = true;
            Log("this computer's folders could not be put back after a failed switch: no mission starts, no profile is written");
        }
        CoopMap::CampaignChanged();
        Log(fmt::sprintf("campaign %s could not be taken (%s): its world could not be read; this computer stays in %s", CoopManifestNet::CampaignName(c),
                         why, CoopManifestNet::CampaignName(CoopManifestNet::Campaign())));
        return false;
    }
    const char *fail = NULL;
    bool own = false;
    if ( start )
    {
        s_base = s_ownBase;
        s_haveBase = s_ownHave;
        s_baseUser = u->UserName;
        if ( !s_haveBase )
        {
            // (no copy was taken: the profile's file, read only)
            std::string text;
            fail = ReadText(fmt::sprintf("save:%s/user.txt", u->UserName), &text) ? LoadCampaign(yw, text, false)
                                                                               : "its file could not be read";
        }
        else if ( !BaseRestore(yw, why) )
            fail = "its own campaign state could not be put back";
    }
    else
    {
        std::string text;
        own = s_role == ROLE_HOST && CoopManifestNet::ProfileText(c, u->UserName, &text);
        fail = LoadCampaign(yw, own ? text : std::string(), false);
#ifdef UA_TEST_HOOKS
        // test aid UA_TEST_SWITCH_FAIL=1: the campaign state of another campaign cannot be made here (after its folders
        // were taken and its tables loaded: the point where only a complete undo helps)
        if ( !fail && getenv("UA_TEST_SWITCH_FAIL") && strcmp(getenv("UA_TEST_SWITCH_FAIL"), "world") )
            fail = "test aid: the new campaign's state cannot be made";
#endif
        if ( !fail )
        {
            if ( !own )
                FreshCommander(yw);
            s_haveBase = false;
            if ( !BaseTake(yw, why) )
                fail = "no copy of it";
        }
    }
    if ( fail )
    {
        // undone: the folders before the switch, the campaign copy and the live state from it, checked
        Log(fmt::sprintf("campaign %s could not be taken (%s: %s): this computer goes back to campaign %s", CoopManifestNet::CampaignName(c),
                         why, fail, CoopManifestNet::CampaignName(from)));
        const bool undone = CoopManifestNet::UndoSwitch(yw);
        s_base = prevBase;
        s_haveBase = prevHave;
        s_baseUser = u->UserName;
        s_restoreFailed = false;
        s_dirty = false;
        if ( s_haveBase )
            BaseRestore(yw, "the switch was undone");
        if ( !undone )
        {
            s_restoreFailed = true;
            Log("this computer's folders could not be put back after a failed switch: no mission starts, no profile is written");
        }
        CoopMap::CampaignChanged();
        return false;
    }
    if ( from == CoopManifestNet::StartCampaign() )
    {
        // this game's own campaign copy is kept aside until it is back in it
        s_ownBase = prevBase;
        s_ownHave = prevHave;
    }
    else if ( start )
    {
        s_ownBase.clear();
        s_ownHave = false;
    }
    if ( !start )
        Log(fmt::sprintf("campaign %s: %s", CoopManifestNet::CampaignName(c),
                         own ? "the host's own profile of it (read only)" : "a new commander's state (in memory only)"));
    CoopMap::CampaignChanged();
    if ( s_role == ROLE_HOST )
    {
        GatherMissions(yw);
        s_missionAt = 0;
        s_afterNext = 0;
        s_unlocked |= CoopManifestNet::OpenCampaigns(yw, u->UserName);   // what was open stays open for the session
    }
    Log(fmt::sprintf("this computer plays campaign %s now (%s)", CoopManifestNet::CampaignName(c), why));
    return true;
}

// the host: its campaign state to every guest (src/coop_manifest_net.h); when it changed, every guest's READY and
// briefing acknowledgement went with the old one
void ClearAcks();
void ManifestFrame(NC_STACK_ypaworld *yw, bool sound)
{
    if ( !CoopManifestNet::HostFrame(yw, sound, s_unlocked) )
        return;
    for ( int st = 1; st < NetSeats::kSeats; st++ )
    {
        g_netShared.table.SetReady(st, false);
        s_readyHeldFor[st] = 0;
    }
    if ( s_readyWait.armed )
    {
        // a READY wait of SHOW BRIEFING belongs to the campaign state it was started on
        s_readyWait.Disarm();
        s_readySnap.clear();
        Log("the READY wait of the last campaign state is cancelled: SHOW BRIEFING again once the guests are ready");
    }
    ClearAcks();
    Log(fmt::sprintf("the host's campaign state is manifest %u now: every guest says READY again on it", CoopManifestNet::HostCurrent()));
}

// back in the campaign this game started with, its own state (the session ends, the player leaves it, the game quits):
// its own folders exactly as they were, whatever state the other campaign is in, then its own campaign copy, checked
// (a failed check keeps the copy and blocks profile writes, as any failed put-back)
void BackToOwnCampaign(NC_STACK_ypaworld *yw, const char *why)
{
    if ( !CoopManifestNet::Foreign() )
        return;
    const bool folders = CoopManifestNet::RestoreStartFolders(yw);
    s_base = s_ownBase;
    s_haveBase = s_ownHave;
    s_baseUser = yw->_GameShell->UserName;
    s_dirty = false;
    s_restoreFailed = false;
    if ( s_haveBase && BaseRestore(yw, why) && folders )
    {
        s_ownBase.clear();
        s_ownHave = false;
    }
    if ( !folders )
    {
        // its own folders could not be read again: nothing is written until a reload of the profile succeeds
        s_restoreFailed = true;
        Log("this game's own folders could not be put back: no profile is written until the profile is loaded again");
    }
    CoopMap::CampaignChanged();
    Log(fmt::sprintf("back in this game's own campaign %s (%s)", CoopManifestNet::CampaignName(CoopManifestNet::Campaign()), why));
}

// the session's callsign is not the profile's: the profile's comes back whenever the session is over
void HoldCallsign(UserData *u)
{
    if ( s_holdCallsign )
        return;
    s_profileCallsign = u->netPlayerName;
    s_holdCallsign = true;
}

void ReleaseCallsign(UserData *u)
{
    if ( !s_holdCallsign )
        return;
    u->netPlayerName = s_profileCallsign;
    s_holdCallsign = false;
}

bool ReadText(const std::string &path, std::string *out)
{
    out->clear();
    FSMgr::FileHandle *f = uaOpenFileAlloc(path, "r");
    if ( !f )
        return false;
    char line[1024];
    while ( f->gets(line, sizeof(line) - 1) )
        *out += line;
    delete f;
    return true;
}

// This file lives beside this profile's co-op settings. Never write the campaign or multiplayer name.
std::string NameFile(NC_STACK_ypaworld *yw)
{
    return CoopManifestNet::StartProfileFile(yw->_GameShell->UserName, "coopname.def");
}

bool RememberName(NC_STACK_ypaworld *yw, const std::string &name)
{
    s_callsign = name;
    if ( uaReplaceFile(NameFile(yw), name + "\n") )
    {
        if ( s_msg == Adv(Locale::ADV_FIELD_FAIL) ) SetMessage({}, false);
        return true;
    }
    SetMessage(Adv(Locale::ADV_FIELD_FAIL), true);
    return false;
}

bool FinishName(NC_STACK_ypaworld *yw)
{
    if ( !s_nameEdit.active )
        return true;
    if ( !CallsignOk(s_nameEdit.text) )
    {
        SelectKind(ROW_CALLSIGN);
        SetMessage(Adv(Locale::ADV_FIELD_EMPTY), true);
        return false;
    }
    const bool saved = RememberName(yw, s_nameEdit.text);
    s_nameEdit = {};
    s_editing = false;
    for ( Row &row : s_rows )
        if ( row.kind == ROW_CALLSIGN ) row.right = s_callsign;
    return saved;   // allow time to see a failed save before starting or leaving the page
}

// ---- the host's router port forwarding (src/net_helper.h): the option in the profile, the lines under the list
NetHelp::SaveState s_upnpSave;   // a failed save of the choice: shown in the row's panel until a save works or the session ends
std::string s_upnpCopied;        // the copy action's result line, shown on the row's panel for a moment
std::string s_upnpCopiedValue;   // ... what it copied ("" when it failed): with codes hidden the line does not name it
uint32_t s_upnpCopiedAt = 0;
std::string s_inviteCopied;      // ... the same for the invite code's row
std::string s_inviteCopiedValue;
uint32_t s_inviteCopiedAt = 0;

}   // namespace (CodesHidden lives in CoopPage itself)
bool CodesHidden();
namespace
{

// a copy action's result line as drawn: with codes hidden on screen a done copy names no value (the code or address it
// copied stays off the screen: "Copied (hidden on screen)"); a failed copy, or codes shown, as it was made
std::string CopiedShown(const std::string &line, const std::string &value)
{
    return !value.empty() && CodesHidden() ? Adv(Locale::ADV_COPIED_HIDDEN) : line;
}
bool s_inviteV4Only = false;   // the host chose "IPv4 only (shorter)" on the invite row (S, the controller's RB): this session
// The hosted game's join key (src/invite_code.h, the internet code): 40 bits from the system's generator, made for every
// hosted game (kept when the host opens the next mission's session after a mission, so its guests' codes still work) and
// given to the transport before it starts. It is never logged and never shown but inside the code. Every host's invite
// row shows the code with the key.
uint64_t s_joinKey = 0;

// ---- Joining over the internet without router setup (src/net_punch.h, src/netlib/rendezvous.h, src/reply_code.h) ----
// The host's option (the profile's cooppunch.def; Off unless the profile turned it on): while it is On and the host is in
// its lobby, public STUN servers are asked from the session's own socket for its outside address and port; the invite
// code then holds them (unless the router row forwarded a port: then the router's address, as before). A friend whose
// direct join gets no answer shows a reply code (its own outside address, tagged with the join key); the host types or
// pastes it on its row and the host's game opens the way (src/netlib/punch.h). Players 3 and 4 do the same, at the same
// time if they like: one pending code per free seat. The join itself is unchanged: a friend coming this way is outside the home and needs the join key.
// Not inside the home network: a guest joining a home address, or a host whose code holds its home address, never
// sees a reply code. IPv4 only.
NetPunch::Lookup s_stunLookup;            // the STUN servers' names being looked up (the host's or the guest's)
std::vector<ZNDNet::Stun::Probe::Server> s_stunServers;   // ... once looked up (kept for the host's re-asks)
bool s_stunAsked = false;                 // the current transport's probe started
NetPunch::Keeper s_keep;                  // the host's keep-alive: what is out, the asks and their answers (src/net_punch.h)
// an invite copy that waits for a fresh answer first (NetPunch::Keeper::CopyNeedsCheck): 1 the invite message, 2 the code
struct CopyWait
{
    int kind = 0;
    std::string why;
    uint32_t at = 0;
};
CopyWait s_copyWait;
bool s_stunKeepAlive = false;             // the probe running now is a keep-alive (one server)
bool s_stunMissTold = false;              // ... a keep-alive's server did not answer: told once until one answers again
int s_stunAsks = 0;
// the host's last outside address from a probe that answered (kept while a re-ask runs, so the code does not flicker)
struct StunGood
{
    bool ok = false;                      // OK or ONE
    bool one = false;                     // ONE: not compared with a second server
    uint32_t ip = 0;
    uint16_t port = 0;
};
StunGood s_stunGood;
bool s_stunNoTransport = false;           // the last ask could not even start (no transport): not "no internet"
int s_stunVerdict = -1;                   // the last probe's verdict (ZNDNet::Stun::Probe::Verdict; -1 none yet)
std::string s_punchMsg;                   // the host: the last reply code's refusal (shown under the row)
uint32_t s_punchMsgAt = 0;
int s_punchShown = -1;                    // the punch state the row last showed (a change rebuilds the rows)
int s_punchSlotShown[ZNDNet::Punch::Set::kMaxPending] = {-1, -1, -1};   // each friend's punch as last logged


std::string PunchFile(NC_STACK_ypaworld *yw)
{
    return CoopManifestNet::StartProfileFile(yw->_GameShell->UserName, "cooppunch.def");
}

void LoadPunchOption(NC_STACK_ypaworld *yw)
{
    std::string text;
    const bool read = uaFileExist(PunchFile(yw)) && ReadText(PunchFile(yw), &text);
    s_punchOn = CoopNetDefaults::PunchOn(read, text);   // (on unless the player turned it off)
    Log(fmt::sprintf("internet without router setup: %s", s_punchOn ? "on" : "off (the profile's choice)"));
}

bool SavePunchOption(NC_STACK_ypaworld *yw)
{
    const bool ok = uaReplaceFile(PunchFile(yw), std::string("; co-op host: internet without router setup (asks public STUN servers for this computer's "
                                                             "internet address while hosting)\nwithout_router_setup ") + (s_punchOn ? "1" : "0") + "\n");
    if ( !ok )
        Log("internet without router setup: the choice could not be written to the profile");
    return ok;
}

// the STUN servers: the profile's coopstun.def ("server <name>:<port>" lines), else the defaults (src/net_punch.h)
std::vector<NetPunch::ServerName> StunServerNames(NC_STACK_ypaworld *yw)
{
    std::string text;
    const std::string f = CoopManifestNet::StartProfileFile(yw->_GameShell->UserName, "coopstun.def");
    if ( !(uaFileExist(f) && ReadText(f, &text)) )
        text.clear();
    int bad = 0;
    bool fromFile = false;
    const char *from = nullptr;   // (test builds: the stand-in list's source)
    std::vector<NetPunch::ServerName> list = NetPunch::ServersFromText(text, &bad, &fromFile);
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_STUN=<host:port>,<host:port>,... stands in for the list (stand-in servers on one computer)
    if ( const char *t = getenv("UA_TEST_STUN") )
    {
        std::string lines = t;
        for ( char &c : lines )
            if ( c == ',' )
                c = '\n';
        std::string withKey;
        size_t at = 0;
        while ( at <= lines.size() )
        {
            size_t e = lines.find('\n', at);
            if ( e == std::string::npos )
                e = lines.size();
            if ( e > at )
                withKey += "server " + lines.substr(at, e - at) + "\n";
            at = e + 1;
        }
        list = NetPunch::ServersFromText(withKey, &bad, &fromFile);
        from = "UA_TEST_STUN";
    }
#endif
    std::string names;
    for ( const NetPunch::ServerName &n : list )
        names += (names.empty() ? "" : ", ") + n.host + ":" + std::to_string(n.port);
    Log(fmt::sprintf("internet without router setup: STUN servers %s (%s%s)", names, from ? from : fromFile ? "the profile's coopstun.def" : "the defaults",
                     bad ? fmt::sprintf("; %d lines of coopstun.def not understood", bad) : std::string()));
    return list;
}

// test builds stand two computers in on one: loopback counts as an outside address (UA_TEST_LOOPBACK_OUTSIDE)
bool PunchLoopbackOk()
{
#ifdef UA_TEST_HOOKS
    return getenv("UA_TEST_LOOPBACK_OUTSIDE") != nullptr;
#else
    return false;
#endif
}

// the IPv6 address rule's test switches (src/invite_code.h TestAllow6): ::1 with the loopback-outside switch, the
// documentation prefix in test builds; both off in a release game
void Allow6ForTests()
{
    InviteCode::TestAllow6().loopback = PunchLoopbackOk();
    InviteCode::TestHomeLoopback() = PunchLoopbackOk();   // (two games on one computer: the home network is loopback)
#ifdef UA_TEST_HOOKS
    InviteCode::TestAllow6().documentation = true;
#endif
}

// this computer's IPv6 address for the invite code (src/local6.h Pick); false: none, or the host listens on IPv4 only.
// Read at most every 5 s (no network); logged when it changes, by its /64 only
bool HostIPv6(ZNDNet::NetAddr *out)
{
    static bool cached = false;
    static uint8_t ip[16];
    static uint32_t at = 0;
    static bool asked = false;
    const uint32_t now = SDL_GetTicks();
    if ( !asked || now - at >= 5000 )
    {
        asked = true;
        at = now;
        std::vector<Local6::Addr> list;
        Local6::Addr sys, pick;
        bool haveSys = false;
        std::string why;
        Local6::Gather(&list, &sys, &haveSys, &why);
        bool found = Local6::Pick(haveSys ? &sys : nullptr, list, &pick);
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_INVITE6=<IPv6 address> stands in for it (two games on one computer: ::1)
        if ( const char *t = getenv("UA_TEST_INVITE6") )
            found = ZNDNet::Parse6(t, strlen(t), pick.ip) && InviteCode::UsableAddress6(pick.ip, 1);
#endif
        static bool logged = false;
        if ( found != cached || (found && memcmp(ip, pick.ip, 16) != 0) || !logged )
            Log(found ? fmt::sprintf("invite code: IPv6 address in %s%s", ZNDNet::LogText6(pick.ip), pick.temporary ? " (temporary)" : "")
                      : std::string("invite code: no IPv6 address for the code"));
        logged = true;
        cached = found;
        if ( found )
            memcpy(ip, pick.ip, 16);
    }
    if ( !cached || !NC_STACK_windp::HostIPv6Open() )
        return false;
    *out = ZNDNet::NetAddr::V6(ip, NetPort());   // (the host's IPv6 socket has the game's port)
    return true;
}

void StunReset()
{
    s_stunLookup.Drop();
    s_stunServers.clear();
    s_stunAsked = false;
    s_stunAsks = 0;
    s_stunGood = StunGood();
    {
        // a new probe: its asks and answers start over; what is out (copies, exchanges) stays
        NetPunch::Keeper k;
        k.copied = s_keep.copied;
        k.copyAt = s_keep.copyAt;
        k.exchanged = s_keep.exchanged;
        k.exchangeAt = s_keep.exchangeAt;
        s_keep = k;
    }
    s_stunVerdict = -1;
    s_stunNoTransport = false;
    s_replyText.clear();
    s_punchMsg.clear();
    s_punchShown = -1;
    for ( int &v : s_punchSlotShown )
        v = -1;
}

const char *VerdictName(int v)
{
    switch ( v )
    {
    case ZNDNet::Stun::Probe::OK: return "two servers agree";
    case ZNDNet::Stun::Probe::CHANGES: return "the outside port changes with the destination";
    case ZNDNet::Stun::Probe::ONE: return "one server answered (not compared)";
    case ZNDNet::Stun::Probe::NONE: return "no server answered";
    default: return "asking";
    }
}

// one step of the asking (either side): the names looked up off the frame, then the probe on the transport's socket.
// True when a new verdict came this frame
bool StunStep(NC_STACK_ypaworld *yw, const char *who)
{
    if ( !s_stunAsked )
    {
        if ( !s_stunLookup.Started() )
            s_stunLookup.Start(StunServerNames(yw));
        if ( !s_stunLookup.Done() )
            return false;
        s_stunServers = s_stunLookup.Result();
        int named = 0;
        for ( const ZNDNet::Stun::Probe::Server &v : s_stunServers )
            named += v.ip ? 1 : 0;
        if ( !yw->_netDriver->StunStart(s_stunServers) )
        {
            s_stunVerdict = ZNDNet::Stun::Probe::NONE;
            s_stunNoTransport = true;
            Log(fmt::sprintf("internet without router setup (%s): no transport to ask from", who));
            s_stunAsked = true;
            return true;
        }
        s_stunAsked = true;
        s_keep.Started(SDL_GetTicks(), true);
        s_stunKeepAlive = false;
        s_stunAsks++;
        if ( s_stunAsks == 1 )
            Log(fmt::sprintf("internet without router setup (%s): asking STUN servers from the session's socket (%d of %d names looked up)",
                             who, named, (int)s_stunServers.size()));
        return false;
    }
    const ZNDNet::Rendezvous::StunView v = yw->_netDriver->StunNow();
    if ( !v.started || v.verdict == ZNDNet::Stun::Probe::RUNNING || v.verdict == s_stunVerdict )
        return false;
    s_stunVerdict = v.verdict;
    if ( v.verdict == ZNDNet::Stun::Probe::OK || v.verdict == ZNDNet::Stun::Probe::ONE )
    {
        const bool same = s_stunGood.ok && s_stunGood.ip == v.ip && s_stunGood.port == v.port;
        const bool moved = s_stunGood.ok && !same;
        const StunGood was = s_stunGood;
        // a keep-alive's one server naming another address: taken, but unconfirmed until the full check (asked at once)
        // agrees; meanwhile the row says it is checking and a copy waits for it (NetPunch::Keeper)
        const bool replace = s_keep.Answer(SDL_GetTicks(), !s_stunKeepAlive, true, same);
        if ( replace || !s_stunGood.ok )
        {
            s_stunGood.ok = true;
            s_stunGood.one = s_stunKeepAlive && was.ok ? was.one : v.verdict == ZNDNet::Stun::Probe::ONE;
            s_stunGood.ip = v.ip;
            s_stunGood.port = v.port;
        }
        s_stunMissTold = false;
        if ( moved && s_stunKeepAlive )
            Log(fmt::sprintf("internet without router setup (%s): a keep-alive names another outside address (%s); the full check "
                             "is asked now, and the invite is copied only once it agrees", who, LogMask::V4(v.ip, v.port).c_str()));
        else if ( moved )   // the invite copied from now on holds the new one (InviteNow reads s_stunGood)
            Log(fmt::sprintf("internet without router setup (%s): the outside address moved from %s to %s (the router made a new "
                             "mapping for the game's port); the invite holds the new one from its next copy", who,
                             LogMask::V4(was.ip, was.port).c_str(), LogMask::V4(v.ip, v.port).c_str()));
        else if ( !was.ok || s_stunAsks == 1 )
            Log(fmt::sprintf("internet without router setup (%s): %s; outside address %s (%u requests)", who, VerdictName(v.verdict),
                             LogMask::V4(v.ip, v.port).c_str(), (unsigned)v.requests));
    }
    else if ( s_stunKeepAlive )
    {
        // a keep-alive's server did not answer: the address found before stays; told once
        if ( !s_stunMissTold )
            Log(fmt::sprintf("internet without router setup (%s): a keep-alive got no answer (the outside address found before stays)", who));
        s_stunMissTold = true;
    }
    else if ( v.verdict == ZNDNet::Stun::Probe::CHANGES )
    {
        s_stunGood = StunGood();   // (asked again at the full check's pace while an invite or an exchange is out)
        Log(fmt::sprintf("internet without router setup (%s): %s (ports %d and %d): this way cannot work from here", who, VerdictName(v.verdict),
                         (int)v.port, (int)v.otherPort));
    }
    else
        Log(fmt::sprintf("internet without router setup (%s): %s (%u requests)", who, VerdictName(v.verdict), (unsigned)v.requests));
    return true;
}
std::string OutsideFile(NC_STACK_ypaworld *yw)
{
    return CoopManifestNet::StartProfileFile(yw->_GameShell->UserName, "coopkey.def");
}

void LoadOutsideOption(NC_STACK_ypaworld *yw)
{
    std::string text;
    s_outsideNeedsCode = !(uaFileExist(OutsideFile(yw)) && ReadText(OutsideFile(yw), &text)) || JoinTarget::ParseOutsideOption(text);
}

bool SaveOutsideOption(NC_STACK_ypaworld *yw)
{
    const bool ok = uaReplaceFile(OutsideFile(yw), JoinTarget::FormatOutsideOption(s_outsideNeedsCode));
    if ( !ok )
        Log("friends outside need the invite code: the choice could not be written to the profile");
    return ok;
}

// the transport's rule for the option (src/netlib/zndNet.h)
int OutsideRule()
{
    return s_outsideNeedsCode ? ZNDNet::ZNDNet::SECRET_OUTSIDE : ZNDNet::ZNDNet::SECRET_NOBODY;
}
// the option's file in this game's own profile folder: the same path whatever campaign's folders are live (a choice
// changed while another campaign is played still reaches the profile the next session reads)
std::string UpnpFile(NC_STACK_ypaworld *yw)
{
    return CoopManifestNet::StartProfileFile(yw->_GameShell->UserName, "coopnet.def");
}

// the profile's choice (Off when it never chose); read when this profile hosts
void LoadUpnpOption(NC_STACK_ypaworld *yw)
{
    std::string text;
    const bool read = uaFileExist(UpnpFile(yw)) && ReadText(UpnpFile(yw), &text);
    const bool on = CoopNetDefaults::RouterOn(read, text);   // (on unless the player turned it off)
    if ( on != NetHelpGame::Option() )
        Log(fmt::sprintf("router port forwarding: the profile's choice is %s", on ? "on" : "off"));
    NetHelpGame::SetOption(on);
}

// false: it could not be written (the host is told)
bool SaveUpnpOption(NC_STACK_ypaworld *yw)
{
    const bool ok = uaReplaceFile(UpnpFile(yw), NetHelp::FormatOption(NetHelpGame::Option()));
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_UPNP_SAVE=fail makes the profile write fail (the panel's warning, then a later save that works:
    // UA_TEST_UPNP_SAVE=fail1, the first write only)
    static int failed = 0;
    if ( const char *f = getenv("UA_TEST_UPNP_SAVE") )
        if ( (!strcmp(f, "fail") || (!strcmp(f, "fail1") && failed == 0)) && ++failed )
        {
            s_upnpSave.Saved(false);
            Log("router port forwarding: the choice could not be written to the profile (test)");
            return false;
        }
#endif
    s_upnpSave.Saved(ok);
    if ( !ok )
        Log("router port forwarding: the choice could not be written to the profile");
    return ok;
}

std::string UpnpLineText(const NetHelp::Line &l, const std::string &address)
{
    if ( !l.id )
        return std::string();
    const std::string t = Adv(l.id);
    const int port = (int)(NetHelpGame::Port() ? NetHelpGame::Port() : NetPort());
    if ( l.address && l.port )
        return fmt::sprintf(t, address, port);
    if ( l.address )
        return fmt::sprintf(t, address);
    if ( l.port )
        return fmt::sprintf(t, port);
    return t;
}

// this computer's home-network address (as the router saw it, else this computer's own list)
std::string UpnpLan()
{
    const std::string lan = NetHelpGame::RouterLan();
    return lan.empty() ? NC_STACK_windp::LocalAddresses() : lan;
}

// what the copy action copies: "address:port", the internet address the router reports when it is a public one, else
// the home-network address; "" when there is none. With "Friends outside need the invite code" On and a forwarded
// public address: the invite code instead (that address alone would only be refused)
std::string UpnpCopyTarget()
{
    if ( s_outsideNeedsCode )
    {
        const Invite inv = InviteNow();
        if ( inv.internet )
            return inv.code;
    }
    const int port = (int)(NetHelpGame::Port() ? NetHelpGame::Port() : NetPort());
    const std::string ext = NetHelpGame::External();
    // forwarded: the internet address the router reports (as the panel shows it); otherwise the home-network address
    if ( NetHelpGame::Shown() == NetHelp::ST_FORWARDED && NetHelp::Describe(NetHelp::ST_FORWARDED, ext).externalShown )
        return fmt::sprintf("%s:%d", ext, port);
    std::string lan = UpnpLan();
    lan = lan.substr(0, lan.find(','));
    return NetHelp::Classify(lan) == NetHelp::ADDR_NONE ? std::string() : fmt::sprintf("%s:%d", lan, port);
}

struct UpnpText
{
    std::string text;
    int colour = 0;   // as Box: 0 plain, 2 warning
    int part = 0;     // 0 the address line, 1 the state, 2 the advice, 3 the copy key
};

// the lines under the list while the row is selected: the home-network address and the port, the state, what to do /
// the internet address the router reports / the warning, then the copy key; each wrapped between words when wider
// than the box (at most two lines each)
std::vector<UpnpText> UpnpLines(NC_STACK_ypaworld *yw)
{
    const NetHelp::View v = NetHelp::Describe(NetHelpGame::Shown(), NetHelpGame::External(), NetHelpGame::Again(), s_upnpSave.Failed());
    const std::string lan = UpnpLan();
    auto measure = [yw](const std::string &s) {
        const int w = GFX::Engine.TextWidth(s);
        return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(s);
    };
    const int room = s_list.entryWidth - 4 * yw->_fontBorderW;
    std::vector<UpnpText> out;
    auto add = [&](const std::string &s, int colour, int part) {
        if ( s.empty() )
            return;
        if ( measure(s) <= room )
        {
            out.push_back(UpnpText{s, colour, part});
            return;
        }
        const std::pair<std::string, std::string> two = TextWrap::WrapTwoLines(s, std::string(), measure, room);
        out.push_back(UpnpText{two.first, colour, part});
        if ( !two.second.empty() )
            out.push_back(UpnpText{two.second, colour, part});
    };
    add(UpnpLineText(v.top, lan.empty() ? std::string("-") : lan), 0, 0);
    add(UpnpLineText(v.save, std::string()), 2, 1);   // the choice not saved: kept here until a save works
    add(UpnpLineText(v.state, std::string()), v.state.error ? 2 : 0, 1);
    add(UpnpLineText(v.advice, NetHelpGame::External()), v.advice.error ? 2 : 0, 2);
    const std::string target = UpnpCopyTarget();
    if ( !s_upnpCopied.empty() && (uint32_t)(SDL_GetTicks() - s_upnpCopiedAt) < 3000 )
        add(CopiedShown(s_upnpCopied, s_upnpCopiedValue), 0, 3);   // the copy action's result, here on the row, for 3 s
    else if ( !target.empty() && !VrUi() )   // (VR: no clipboard, so no copy line)
        add(Fill(Locale::ADV_UPNP_COPY_KEY, target), 0, 3);
    return out;
}

// the state on the page's message line (the host sees the result without selecting the row): the state line, then the
// advice (a warning that needs two lines takes both)
void UpnpMessage(NC_STACK_ypaworld *yw)
{
    const std::vector<UpnpText> lines = UpnpLines(yw);
    std::vector<UpnpText> msg;
    for ( const UpnpText &l : lines )
        if ( l.part == 1 || l.part == 2 )
            msg.push_back(l);
    int advice = 0;
    for ( const UpnpText &l : msg )
        advice += l.part == 2 && l.colour == 2;
    if ( advice >= 2 )
        msg.erase(msg.begin(), msg.begin() + (msg.size() - advice));
    const bool warn = !msg.empty() && (msg[0].colour == 2 || (msg.size() > 1 && msg[1].colour == 2));
    SetMessage(msg.empty() ? std::string() : msg[0].text, warn, msg.size() > 1 ? msg[1].text : std::string(" "));
}

// the copy action (C, or the controller's X, on the row): "address:port" to the clipboard, the result on the message line
void UpnpCopy()
{
    const std::string target = UpnpCopyTarget();
    const bool ok = !target.empty() && SDL_SetClipboardText(target.c_str()) == 0;
    Log(ok ? "router port forwarding: an address was copied" : "router port forwarding: the address could not be copied");
    s_upnpCopied = ok ? Fill(Locale::ADV_UPNP_COPIED, target) : Adv(Locale::ADV_UPNP_COPY_FAILED);
    s_upnpCopiedValue = ok ? target : std::string();
    s_upnpCopiedAt = SDL_GetTicks();
}

// this computer's address on the interface the default route goes out of (0: none, a tunnel or VPN, or a build without
// the router helper's link lookup); asked at most every 5 s (it reads the routing table, no network)
uint32_t DefaultRouteAddress()
{
    static uint32_t cached = 0, at = 0;
    static bool asked = false;
    const uint32_t now = SDL_GetTicks();
    if ( asked && now - at < 5000 )
        return cached;
    asked = true;
    at = now;
    uint32_t found = 0;
    std::string why = "this build has no link lookup";
#ifdef UA_UPNP
    NetHelp::SocketTransport t;
    NetHelp::Link l;
    if ( t.HomeLink(&l, &why) )
        found = l.local;
#endif
    static bool logged = false;
    if ( found != cached || !logged )
        Log(found ? fmt::sprintf("invite code: the default route's interface has %s", LogMask::V4(found))
                  : fmt::sprintf("invite code: no address on the default route's interface (%s)", why));
    logged = true;
    cached = found;
    return cached;
}

// the addresses now assigned to network hardware interfaces (src/net_helper_net.cpp HomeAddresses: no virtual or VPN
// adapter, no tunnel); the home-network code's address must be one of them. Read at most every 5 s (no network)
std::vector<uint32_t> HomeInterfaceAddresses()
{
    static std::vector<uint32_t> cached;
    static uint32_t at = 0;
    static bool asked = false;
    const uint32_t now = SDL_GetTicks();
    if ( asked && now - at < 5000 )
        return cached;
    asked = true;
    at = now;
    std::vector<uint32_t> found;
    std::string why = "this build has no interface lookup";
#ifdef UA_UPNP
    NetHelp::SocketTransport::HomeAddresses(&found, &why);
#endif
    static bool logged = false;
    if ( found != cached || !logged )
    {
        std::string list;
        for ( uint32_t a : found )
            list += (list.empty() ? "" : ", ") + LogMask::V4(a);
        Log(found.empty() ? fmt::sprintf("invite code: no address on a network hardware interface (%s)", why)
                          : fmt::sprintf("invite code: network hardware interfaces hold %s", list));
    }
    logged = true;
    cached = found;
    return cached;
}

// ---- the host's invite code (src/invite_code.h): the router's internet address when the router row reports a public one
// (forwarded), else this computer's home-network address; the same address the router row's copy key copies, as a code
// (InviteNow, below)

// an address LAN guests can reach (src/invite_code.h PickHomeAddress): the one the router saw this computer at while a
// network hardware interface still holds it (an older router reply about an address this computer no longer has is
// passed over), else this computer's address on the interface the default route goes out of when that is network
// hardware (the router helper's link lookup refuses tunnels and point-to-point interfaces; the interface check also
// refuses virtual and VPN adapters); never Tailscale's or another shared-range address, never the first of the system's
// list. 0: none
uint32_t HomeAddressNow()
{
    uint32_t saw = 0;
    InviteCode::ParseIPv4(NetHelpGame::RouterLan(), &saw);
    uint32_t home = InviteCode::PickHomeAddress(saw, DefaultRouteAddress(), HomeInterfaceAddresses());
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_INVITE_LAN=<address> stands in for the home-network address (two games on one computer
    // whose firewall lets only loopback in: 127.0.0.1)
    if ( const char *t = getenv("UA_TEST_INVITE_LAN") )
        InviteCode::ParseIPv4(t, &home);
#endif
    return home;
}

Invite InviteNow()
{
    Allow6ForTests();
    Invite inv;
    int port = (int)(NetHelpGame::Port() ? NetHelpGame::Port() : NetPort());
    const std::string ext = NetHelpGame::External();
    const uint32_t home = HomeAddressNow();
    std::string addr;
    if ( NetHelpGame::Shown() == NetHelp::ST_FORWARDED && NetHelp::Classify(ext) == NetHelp::ADDR_PUBLIC )
    {
        addr = ext;
        inv.internet = true;
    }
    else if ( s_punchOn && s_stunGood.ok )
    {
        // Internet without router setup: the outside address and port the STUN servers saw the session's socket at
        addr = InviteCode::IPv4Text(s_stunGood.ip);
        port = s_stunGood.port;
        inv.internet = true;
        inv.punch = true;
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_INVITE_OUTSIDE=<address> stands in for the outside address (a home's outside address that
        // does not answer from inside the home: a documentation address)
        if ( const char *t = getenv("UA_TEST_INVITE_OUTSIDE") )
            addr = t;
#endif
    }
    else
    {
        // the home-network address (HomeAddressNow). None: no code (the row's line says there is no network address)
        addr = home ? InviteCode::IPv4Text(home) : std::string();
        // a forwarded router whose own address is private (a second router in front): the router row's warning, here too
        inv.privateRouter = NetHelpGame::Shown() == NetHelp::ST_FORWARDED &&
                            (NetHelp::Classify(ext) == NetHelp::ADDR_PRIVATE || NetHelp::Classify(ext) == NetHelp::ADDR_SHARED);
    }
    // the code with the hosted game's join key (every host has one); an internet code holds the home-network address
    // too, so a friend in this home gets in with the same invite (src/home_join.h)
    uint32_t ip = 0;
    const bool parsed = InviteCode::ParseIPv4(addr, &ip) && port > 0 && port < 65536;
    const bool withHome = parsed && inv.internet && home && home != ip && InviteCode::HomeAddressOk(home);
    if ( withHome )
        inv.code = InviteCode::EncodeHome(ip, (uint16_t)port, home, s_joinKey);
    if ( parsed && inv.code.empty() )
        inv.code = InviteCode::EncodeKeyed(ip, (uint16_t)port, s_joinKey);
    else if ( !inv.code.empty() )
        inv.home = home;
    inv.keyed = !inv.code.empty();
    if ( !inv.code.empty() )
        inv.address = fmt::sprintf("%s:%d", addr, port) + (inv.home ? fmt::sprintf(", %s:%d", InviteCode::IPv4Text(home), (int)NetPort()) : std::string());
    else
        inv.internet = false;
    // this computer's IPv6 address too, unless the host chose the shorter IPv4 code: the IPv4 and IPv6 code (the same
    // IPv4 part as above), or the IPv6 code when there is no IPv4 address. A guest tries IPv6 first
    ZNDNet::NetAddr a6;
    inv.v6Available = HostIPv6(&a6);
    if ( inv.v6Available && (!s_inviteV4Only || inv.code.empty()) )
    {
        // the IPv4 part is the home-network address (no outside IPv4 address is known): it never goes into the IPv4 slot of
        // an IPv4 and IPv6 code (a friend elsewhere would try that address on the friend's own network). The IPv6 code
        // alone, when this computer's IPv6 address reaches outside the home; else the home code stays as it is
        const bool homeOnly4 = !inv.code.empty() && !inv.internet;
        const std::string c = inv.home ? InviteCode::EncodeHome(ip, (uint16_t)port, inv.home, s_joinKey, a6.ip, a6.Port())
                              : homeOnly4 ? (ReplyCode::Outside6(a6, PunchLoopbackOk()) ? InviteCode::Encode6(a6.ip, a6.Port(), s_joinKey)
                                                                                        : std::string())
                              : !inv.code.empty() ? InviteCode::EncodeBoth(ip, (uint16_t)port, a6.ip, a6.Port(), s_joinKey)
                                                  : InviteCode::Encode6(a6.ip, a6.Port(), s_joinKey);
        if ( !c.empty() )
        {
            inv.shorter = !inv.code.empty();
            inv.address = (inv.code.empty() || homeOnly4 ? std::string() : inv.address + ", ") + ZNDNet::Text(a6);
            inv.code = c;
            inv.keyed = true;
            inv.has6 = true;
            inv.internet = inv.internet || ReplyCode::Outside6(a6, PunchLoopbackOk());
        }
    }
    return inv;
}

// Wait for IPv4 discovery to finish so a newly copied code includes both
// families if possible. A failed IPv4 lookup cannot rule out a reply over IPv6.
// HostIPv6 uses the same cached interface choice as the invite row.
bool HostReply6Available()
{
    if ( !s_punchOn || s_inviteV4Only || s_stunVerdict < 0 )
        return false;
    ZNDNet::NetAddr local;
    return HostIPv6(&local) && ReplyCode::Outside6(local, PunchLoopbackOk());
}

// the host's row: what it shows
enum HostPunch { HP_OFF, HP_ASKING, HP_READY, HP_CHANGES, HP_NONE, HP_OPENING, HP_OPEN, HP_FAILED };

HostPunch HostPunchState(NC_STACK_ypaworld *yw)
{
    if ( !s_punchOn )
        return HP_OFF;
    // any friend's way still opening shows Opening; else how the last one started ended
    const ZNDNet::Rendezvous::PunchesView pv = yw->_netDriver->PunchNow();
    if ( pv.opening )
        return HP_OPENING;
    switch ( pv.latest >= 0 ? pv.slot[pv.latest].state : ZNDNet::Punch::Schedule::IDLE )
    {
    case ZNDNet::Punch::Schedule::OPENING: return HP_OPENING;
    case ZNDNet::Punch::Schedule::OPEN: return HP_OPEN;
    case ZNDNet::Punch::Schedule::FAILED: return HP_FAILED;
    default: break;
    }
    if ( s_stunGood.ok && s_keep.unconfirmed )
        return HP_ASKING;   // a keep-alive named another address: not shown as ready until the full check agrees
    if ( s_stunGood.ok || HostReply6Available() )
        return HP_READY;
    if ( s_stunVerdict == ZNDNet::Stun::Probe::CHANGES )
        return HP_CHANGES;
    if ( s_stunVerdict == ZNDNet::Stun::Probe::NONE )
        return HP_NONE;
    return HP_ASKING;
}

// the host lobby's "Can friends reach me?" from what the router row and the STUN answer already know (logged when it
// changes; no address in the log line either)
NetPunch::Reach HostReach(NC_STACK_ypaworld *yw)
{
    NetPunch::ReachFacts f;
    const NetHelp::State up = NetHelpGame::Shown();
    f.routerForwarded = up == NetHelp::ST_FORWARDED;
    f.routerPublic = NetHelp::Classify(NetHelpGame::External()) == NetHelp::ADDR_PUBLIC;
    f.routerAsking = up == NetHelp::ST_ASKING;
    f.punchOn = s_punchOn;
    f.stunOk = s_stunGood.ok;
    f.ipv6 = HostReply6Available();
    f.stunAsking = HostPunchState(yw) == HP_ASKING;
    const NetPunch::Reach r = NetPunch::ReachOf(f);
    if ( (int)r != s_reachLogged )
    {
        s_reachLogged = (int)r;
        static const char *what[] = {"still asking the router or the STUN servers", "no automatic port (a port forwarded by hand cannot be seen)",
                                     "the router says it forwards the game's port (not tested from outside)",
                                     "the two-code exchange is ready (not tested until a reply code comes)",
                                     "the port is forwarded by a router whose own address is private (an inner router)"};
        Log(fmt::sprintf("can friends reach me: %s", what[r]));
    }
    return r;
}

int ReachText(NetPunch::Reach r)
{
    switch ( r )
    {
    case NetPunch::REACH_CHECKING: return Locale::ADV_REACH_CHECKING;
    case NetPunch::REACH_ROUTER: return Locale::ADV_REACH_ROUTER;
    case NetPunch::REACH_CODES: return Locale::ADV_REACH_CODES;
    case NetPunch::REACH_INNER: return Locale::ADV_REACH_INNER;
    default: break;
    }
    return Locale::ADV_REACH_NOAUTO;
}

// the reach row selected: what its state means, and what the game cannot know (a port forwarded by hand, this
// computer's firewall)
int ReachTip(NetPunch::Reach r)
{
    switch ( r )
    {
    case NetPunch::REACH_CHECKING: return Locale::ADV_REACH_TIP_CHECKING;
    case NetPunch::REACH_ROUTER: return Locale::ADV_REACH_TIP_ROUTER;
    case NetPunch::REACH_CODES: return Locale::ADV_REACH_TIP_CODES;
    case NetPunch::REACH_INNER: return Locale::ADV_REACH_TIP_INNER;
    default: break;
    }
    return Locale::ADV_REACH_TIP_NOAUTO;
}

std::string PunchValue(NC_STACK_ypaworld *yw)
{
    switch ( HostPunchState(yw) )
    {
    case HP_OFF: return Adv(Locale::ADV_VAL_OFF);
    case HP_ASKING: return Adv(Locale::ADV_PUNCH_V_ASKING);
    case HP_READY: return Adv(Locale::ADV_PUNCH_V_READY);
    case HP_CHANGES: return Adv(Locale::ADV_PUNCH_V_CHANGES);
    case HP_NONE: return Adv(Locale::ADV_UPNP_TIMED_OUT);
    case HP_OPENING: return Adv(Locale::ADV_PUNCH_V_OPENING);
    case HP_OPEN: return Adv(Locale::ADV_PUNCH_V_OPEN);
    case HP_FAILED: return Adv(Locale::ADV_PUNCH_V_FAILED);
    }
    return std::string();
}

// the lines under the list while the row is selected: a refused reply code (for 6 s), then what the state means and
// the one thing to do next
std::vector<UpnpText> PunchLines(NC_STACK_ypaworld *yw, int maxLines)
{
    std::vector<UpnpText> out;
    auto measure = [yw](const std::string &t) {
        const int w = GFX::Engine.TextWidth(t);
        return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
    };
    const int room = s_list.entryWidth - 4 * yw->_fontBorderW;
    auto add = [&](const std::string &t, int colour) {
        for ( const std::string &l : TextWrap::WrapLines(t, measure, room, 3) )
            if ( (int)out.size() < maxLines )
                out.push_back(UpnpText{l, colour, 0});
    };
    if ( !s_punchMsg.empty() && (uint32_t)(SDL_GetTicks() - s_punchMsgAt) < 6000 )
    {
        add(s_punchMsg, 2);   // a refused reply code: its line alone for a few seconds (no tip cut off below it)
        return out;
    }
    switch ( HostPunchState(yw) )
    {
    case HP_OFF: add(Adv(Locale::ADV_PUNCH_TIP_OFF), 0); break;
    case HP_ASKING: add(Adv(Locale::ADV_PUNCH_ASKING), 0); break;
    case HP_READY: add(Adv(VrUi() ? Locale::ADV_VR_REPLY_HINT : Locale::ADV_PUNCH_TIP_READY), 0); break;
    case HP_CHANGES: add(Adv(Locale::ADV_PUNCH_CHANGES), 2); break;
    case HP_NONE: add(Adv(Locale::ADV_PUNCH_NO_SERVER), 2); break;
    case HP_OPENING: add(Adv(Locale::ADV_PUNCH_TIP_OPENING), 0); break;
    case HP_OPEN: add(Adv(Locale::ADV_PUNCH_TIP_OPEN), 0); break;
    case HP_FAILED: add(Adv(Locale::ADV_PUNCH_TIP_FAILED), 2); break;
    }
    return out;
}

// a friend's reply code, typed or pasted on the host's row: the way to it is opened, or the row says why not. The text
// is never logged (only the address of a code that was taken)
bool PunchTake(NC_STACK_ypaworld *yw, const std::string &text)
{
    ReplyCode::Code c;
    const ReplyCode::Result r = ReplyCode::Read(text, s_joinKey, &c, PunchLoopbackOk());
    s_replyText.clear();
    if ( r != ReplyCode::OK )
    {
        static const char *why[] = {"", "a typo (the checksum, the length or a character that is no symbol)", "another version of reply code",
                                    "an invite code, not a reply code", "made for another invite code (another join key)",
                                    "no outside address in it"};
        Log(fmt::sprintf("internet without router setup: a reply code was refused: %s", why[(int)r]));
        // in plain words, on the row and on the status line (src/reply_step.h)
        s_punchMsg = Adv(ReplyStep::Refusal(true, r));
        s_punchMsgAt = SDL_GetTicks();
        HostNote(s_punchMsg, true);
        return false;
    }
    s_punchMsg.clear();
    // one pending code per free seat (the host's own seat is taken)
    const int taken = (int)yw->_netDriver->GetPlayersData().size();
    const uint32_t freeSeats = taken < NetSeats::kSeats ? (uint32_t)(NetSeats::kSeats - std::max(taken, 1)) : 0;
    ZNDNet::NetAddr local;
    if ( c.six.Is6() && !HostIPv6(&local) )
    {
        if ( !c.ip )
        {
            s_punchMsg = Adv(Locale::ADV_PUNCH_REPLY_BAD);
            s_punchMsgAt = SDL_GetTicks();
            HostNote(s_punchMsg, true);
            return false;
        }
        c.six = {};
    }
    const int r2 = yw->_netDriver->PunchStart(c.ip, c.port, freeSeats, c.six, local);
    if ( r2 < 0 )
    {
        Log("internet without router setup: no hosted transport to open the way from");
        return false;
    }
    if ( r2 == ZNDNet::Punch::Set::FULL )
    {
        Log(fmt::sprintf("internet without router setup: %s not taken: every free seat (%u) has a friend's way opening already",
                         ReplyCode::LogText(c), (unsigned)freeSeats));
        s_punchMsg = Adv(Locale::ADV_PUNCH_ALL_PENDING);
        s_punchMsgAt = SDL_GetTicks();
        HostNote(s_punchMsg, true);
        return false;
    }
    Log(fmt::sprintf("internet without router setup: %s taken%s; opening the way (at most %d datagrams in %d s; %u of %u free seats opening)",
                     ReplyCode::LogText(c), r2 == ZNDNet::Punch::Set::RESTARTED ? " again" : "", (int)ZNDNet::Punch::kMaxSends,
                     (int)(ZNDNet::Punch::kWindowMs / 1000), (unsigned)yw->_netDriver->PunchNow().opening, (unsigned)freeSeats));
    HostNote(Adv(Locale::ADV_HJ_TAKEN), false, 20000);   // "Got your friend's reply. Letting them in..."
    return true;
}

// the clipboard can be read without the system asking the player (src/clip_quiet.h; test builds: UA_TEST_CLIP_QUIET=0
// stands in for a system that would ask)
bool ClipQuietNow()
{
#ifdef UA_TEST_HOOKS
    if ( const char *q = getenv("UA_TEST_CLIP_QUIET") )
        if ( q[0] == '0' )
            return false;
#endif
    return ClipQuiet::Allowed();
}

// the clipboard holds a reply for this hosted game that was not taken yet (a code for a friend a way was opened to
// already does not count: the next friend's reply is waited for). Never logs the text
bool ClipReplyFresh(NC_STACK_ypaworld *yw)
{
    if ( !SDL_HasClipboardText() )
        return false;
    char *clip = SDL_GetClipboardText();
    std::string t;
    const bool clean = clip && InviteCode::CleanPaste(clip, kCodeMax, true, JoinTarget::CodeTextOk, &t);
    SDL_free(clip);
    ReplyCode::Code rc;
    if ( !clean || ReplyCode::Read(t, s_joinKey, &rc, PunchLoopbackOk()) != ReplyCode::OK )
        return false;
    const ZNDNet::Rendezvous::PunchesView pv = yw->_netDriver->PunchNow();
    for ( const ZNDNet::Rendezvous::PunchView &v : pv.slot )
        if ( v.state != ZNDNet::Punch::Schedule::IDLE &&
             ((rc.ip && v.peerIp == rc.ip && v.peerPort == rc.port) || (rc.six.Is6() && ZNDNet::SameAddr(v.peer6, rc.six))) )
            return false;
    return true;
}

void PunchToggle(NC_STACK_ypaworld *yw, bool save);

// the host pastes a friend's reply (Ctrl+V anywhere on the lobby, Enter on its row, or the Network (advanced) row): the
// clipboard's text cleaned as a code (src/invite_code.h CleanPaste); a reply for this game turns "without router setup"
// on for this session if it was off and is taken; anything else is refused on the status line in plain words
void HostPasteReply(NC_STACK_ypaworld *yw, const char *where)
{
    std::string t;
    bool clean = false, inviteMessage = false;
    if ( char *clip = SDL_GetClipboardText() )
    {
        clean = InviteCode::CleanPaste(clip, kCodeMax, true, JoinTarget::CodeTextOk, &t);
        // the host's own invite message (its link or its words around the code) is the invite, not stray text
        inviteMessage = !clean && InviteMessage::Find(clip).found == InviteMessage::FOUND;
        SDL_free(clip);
    }
    ReplyCode::Code rc;
    const ReplyCode::Result r = inviteMessage ? ReplyCode::INVITE : clean ? ReplyCode::Read(t, s_joinKey, &rc, PunchLoopbackOk()) : ReplyCode::BAD;
    clean = clean || inviteMessage;
    const int refusal = ReplyStep::Refusal(clean, r);
    s_clipReply = false;
    if ( refusal )
    {
        s_replyText.clear();
        s_punchMsg = Adv(refusal);
        s_punchMsgAt = SDL_GetTicks();
        HostNote(s_punchMsg, true);
        Log(fmt::sprintf("lobby: a paste (%s) was refused: %s", where,
                         !clean ? "not text a code takes" : r == ReplyCode::INVITE ? "the host's own invite, not a reply" : "not a reply for this game"));
        return;
    }
    if ( !s_punchOn )
    {
        Log("internet without router setup: a pasted reply turns it on");
        PunchToggle(yw, false);
    }
    Log(fmt::sprintf("lobby: a friend's reply pasted (%s)", where));
    PunchTake(yw, t);
}

// `save`: the player changed the option (Left / Right, Enter): kept in the profile. A reply code pasted while it is Off
// turns it on for this session only (the saved choice stays as it was)
void PunchToggle(NC_STACK_ypaworld *yw, bool save = true)
{
    s_punchOn = !s_punchOn;
    yw->_netDriver->PunchStop();
    StunReset();
    Log(fmt::sprintf("internet without router setup: %s (changed in the lobby%s)", s_punchOn ? "on" : "off", save ? "" : "; for this session only, not saved"));
    if ( !save )
        SetMessage(Adv(Locale::ADV_PUNCH_ON_SESSION), false);
    else if ( SavePunchOption(yw) )
        SetMessage(std::string(), false);
    else
        SetMessage(Adv(Locale::ADV_UPNP_SAVE_FAILED), true);   // (changed for this session all the same)
}

// the host's lobby, each frame while the option is On: the asking, its re-asks while waiting for friends, the punch
bool RefreshHostStun(NC_STACK_ypaworld *yw, bool freeSeat)
{
    bool changed = StunStep(yw, "hosting");
    if ( s_stunAsked && s_stunVerdict >= 0 && !s_stunNoTransport )
    {
        // asked again while an internet invite is out (copied in the last 30 min, a seat free) or a friend's exchange is
        // recent: one server every 10 s keeps the router's mapping of the session's port, the full check every 25 s
        // notices a change (also after one that failed); a changed answer or a copy waiting for a fresh one asks the full
        // check at once; a start that sends nothing backs off (NetPunch::Keeper)
        const uint32_t now = SDL_GetTicks();
        const ZNDNet::Rendezvous::PunchesView pv0 = yw->_netDriver->PunchNow();
        const NetPunch::Keep k = s_keep.Ask(now, freeSeat, pv0.opening != 0);
        std::vector<ZNDNet::Stun::Probe::Server> one;
        for ( const ZNDNet::Stun::Probe::Server &v : s_stunServers )
            if ( v.ip && v.port && one.empty() )
                one.push_back(v);
        if ( k != NetPunch::KEEP_NONE )
        {
            const bool full = k == NetPunch::KEEP_FULL || one.empty();
            if ( yw->_netDriver->StunStart(full ? s_stunServers : one) )
            {
                s_keep.Started(now, full);
                s_stunKeepAlive = !full;
                s_stunAsks++;
                s_stunVerdict = -1;
            }
            else
            {
                if ( !s_keep.failures )
                    Log("internet without router setup (hosting): a re-ask could not start; tried again later (10 s, then longer)");
                s_keep.StartFailed(now);
            }
        }
    }
    return changed;
}

void HostPunchFrame(NC_STACK_ypaworld *yw)
{
    bool changed = RefreshHostStun(yw, (int)yw->_netDriver->GetPlayerCount() < NetSeats::kSeats);
    CopyWaitFrame();
    const ZNDNet::Rendezvous::PunchesView pv = yw->_netDriver->PunchNow();
    for ( uint32_t i = 0; i < ZNDNet::Punch::Set::kMaxPending; i++ )
    {
        const ZNDNet::Rendezvous::PunchView &v = pv.slot[i];
        if ( v.state == s_punchSlotShown[i] )
            continue;
        if ( v.state != ZNDNet::Punch::Schedule::IDLE )
            s_keep.Exchange(SDL_GetTicks());   // a friend's exchange counts for a while after each change, then expires
        if ( s_punchSlotShown[i] == ZNDNet::Punch::Schedule::OPENING &&
             (v.state == ZNDNet::Punch::Schedule::OPEN || v.state == ZNDNet::Punch::Schedule::FAILED) )
        {
            Log(fmt::sprintf("internet without router setup: the way to friend %u %s (%u datagrams sent)", (unsigned)(i + 1),
                             v.state == ZNDNet::Punch::Schedule::OPEN ? "is open: its join got in" : "did not open within 20 s", (unsigned)v.sends));
            if ( v.state == ZNDNet::Punch::Schedule::FAILED )
                HostNote(Adv(s_meetCode.empty() ? Locale::ADV_HJ_OPEN_FAILED : Locale::ADV_RETURN_FAILED), true, 30000);
        }
        s_punchSlotShown[i] = v.state;
    }
    bool selectPaste = false;
    // a friend's reply already on the clipboard is offered when the host looks at the lobby: the lobby's main page
    // opened (or came back from another page) and the game's window got the focus back (the host switched from the chat
    // where the reply came). Read once at those moments only, never in the background, and only where the system shows
    // the player nothing (src/clip_quiet.h, as the join page's invite offer: src/join_offer.h); the text is never
    // logged or kept, the offer names nobody, nothing is taken before the host presses Enter (or clicks)
    const bool mainPage = s_open && s_mode == MODE_LOBBY && s_sub == SUB_NONE && HostReach(yw) == NetPunch::REACH_CODES;
    const uint32_t gains = NC_STACK_winp::FocusGains();
    if ( gains != s_clipLookGains && s_open && s_mode == MODE_LOBBY )
        Log("lobby: the game's window has the focus again");
    if ( mainPage && (!s_clipLookMain || gains != s_clipLookGains) )
    {
        const bool fresh = ClipQuietNow() && ClipReplyFresh(yw);
        if ( fresh != s_clipReply )
        {
            s_clipReply = fresh;
            changed = true;
            if ( fresh )
                s_fresh.Changed(s_pageFrame);   // a held Enter / A does not take the offered reply
            selectPaste = fresh;
        }
        Log(fresh ? "lobby: a friend's reply is on the clipboard; offered on the lobby (Enter or a click)"
                  : fmt::sprintf("lobby: no friend's reply offered from the clipboard (%s)", ClipQuietNow() ? "none there" : "not read: the system would ask the player"));
    }
    s_clipLookMain = mainPage;
    s_clipLookGains = gains;
    const int shown = (int)HostPunchState(yw);
    if ( shown != s_punchShown )
    {
        s_punchShown = shown;
        changed = true;
    }
    if ( changed && s_open && s_mode == MODE_LOBBY )
    {
        Rebuild(yw);   // (the row chosen, and one typed in, stay chosen)
        if ( selectPaste )
            ChooseRow(ROW_PASTEREPLY, "a friend's reply offered");   // the row to press next is the chosen one
    }
}

// the lines under the list while the row is selected: what the code is good for (home network / friends outside too)
// or, with "Friends outside need the invite code" Off, that anyone with the address joins; the router row's warning when
// the router's own address is private; what the code holds; who needs it; the option's line; with the option On, that
// joining by a typed address needs it Off; the copy key. At most `maxLines` (the room above the chat lines): what the
// code holds goes first, then who needs it, then the copy key, then wrapped lines
std::vector<UpnpText> InviteLines(NC_STACK_ypaworld *yw, int maxLines)
{
    const Invite inv = InviteNow();
    std::vector<UpnpText> out;
    auto measure = [yw](const std::string &s) {
        const int w = GFX::Engine.TextWidth(s);
        return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(s);
    };
    const int room = s_list.entryWidth - 4 * yw->_fontBorderW;
    auto add = [&](const std::string &s, int colour) {
        if ( s.empty() )
            return;
        for ( const std::string &l : TextWrap::WrapLines(s, measure, room, 2) )
            out.push_back(UpnpText{l, colour, 0});
    };
    if ( inv.code.empty() )
    {
        add(Adv(Locale::ADV_INVITE_NONE), 2);
        return out;
    }
    if ( VrUi() )
    {
        // Keep complete groups visible, including all 50 symbols of a dual address.
        for ( size_t at = 0; at < inv.code.size(); at += 30 )
            out.push_back(UpnpText{inv.code.substr(at, 30), 0, 7});
        add(Adv(inv.shorter || (inv.v6Available && !inv.has6) ? Locale::ADV_VR_INVITE_HINT : Locale::ADV_VR_CARD_LINE), 0);
        if ( (int)out.size() > maxLines )
            out.resize(maxLines);
        return out;
    }
    // parts in order; when the room is short (at 640x480 four lines) part 2 (what the code holds) is left out first,
    // then part 3 (who needs the code: the option's own line says it too), then part 6 (the copy key: Enter, C and X
    // still copy, and the row's value is the code), then every part keeps only its first line. With an IPv6 address:
    // part 7 (a code longer than the internet code, in two lines) and part 8 (S: the shorter or the longer code) come
    // first and are never left out (the row's label already says where the code works)
    std::vector<UpnpText> parts[9];
    auto part = [&](int k, const std::string &t, int colour) {
        out.clear();
        add(t, colour);
        for ( UpnpText &l : out )
            l.part = k;
        parts[k] = out;
    };
    // the option "Friends outside need the invite code" On: where the code works (home network / friends outside), who
    // needs it; Off: in the warning colour, that anyone who reaches this computer joins with its address
    if ( s_outsideNeedsCode )
        part(0, Adv(inv.internet ? Locale::ADV_INVITE_NET : Locale::ADV_INVITE_HOME), 0);
    else
        part(0, Adv(Locale::ADV_INVITE_OUTSIDE_OFF), 2);
    if ( inv.privateRouter )
        part(1, Fill(Locale::ADV_UPNP_MSG_PRIVATE, NetHelpGame::External()), 2);
    part(2, Fill(Locale::ADV_INVITE_HOLDS_KEY, inv.address), 0);
    if ( s_outsideNeedsCode )
        part(3, Adv(Locale::ADV_INVITE_KEY_NEEDED), 0);   // at home the address or the code; outside only the code
    part(4, Fill(Locale::ADV_INVITE_OUTSIDE, Adv(s_outsideNeedsCode ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF)), 0);
    // On: friends who join by a typed address (a VPN tool, a port forwarded by hand) reach an address no code holds
    if ( s_outsideNeedsCode )
        part(5, Adv(Locale::ADV_INVITE_TYPED_ADDRESS), 0);
    const bool copiedNow = !s_inviteCopied.empty() && (uint32_t)(SDL_GetTicks() - s_inviteCopiedAt) < 3000;
    if ( copiedNow )
        part(6, CopiedShown(s_inviteCopied, s_inviteCopiedValue), 0);   // the copy action's result, here on the row, for 3 s (never left out)
    else
        part(6, Adv(Locale::ADV_INVITE_COPY_KEY), 0);
    // a code longer than the internet code: whole, in two lines of groups (the row shows only its start and end; never
    // left out)
    if ( inv.code.size() > 24 )
    {
        const size_t cut = 5 * ((inv.code.size() / 5 + 1) / 2);   // after a whole group, about half way
        parts[7] = {UpnpText{inv.code.substr(0, cut), 0, 7}, UpnpText{inv.code.substr(cut), 0, 7}};
    }
    // with this computer's IPv6 address: S (the controller's RB) chooses the longer code or the shorter IPv4 one
    if ( inv.shorter || (inv.v6Available && !inv.has6) )
        part(8, Adv(inv.shorter ? Locale::ADV_INVITE_SHORT_KEY : Locale::ADV_INVITE_BOTH_KEY), 0);
    auto total = [&]() {
        size_t n = 0;
        for ( const auto &p : parts )
            n += p.size();
        return (int)n;
    };
    if ( total() > maxLines )
        parts[2].clear();
    if ( total() > maxLines )
        parts[3].clear();
    if ( total() > maxLines && !copiedNow )
        parts[6].clear();
    for ( int k = 0; k < 7 && total() > maxLines; k++ )
        if ( parts[k].size() > 1 )
            parts[k].resize(1);
    out.clear();
    // the whole code and the S line first; with the long code, the copy action's result right after them (never cut by
    // the room). Without an IPv6 address: as before
    const std::vector<int> order = copiedNow && !parts[7].empty() ? std::vector<int>{7, 8, 6, 0, 1, 2, 3, 4, 5}
                                                                  : std::vector<int>{7, 8, 0, 1, 2, 3, 4, 5, 6};
    for ( int k : order )
        for ( const UpnpText &l : parts[k] )
            if ( (int)out.size() < maxLines )
                out.push_back(l);
    return out;
}

// S on the invite row (the controller's RB), when this computer has an IPv6 address: the IPv4 and IPv6 code or the
// shorter IPv4 one (for a friend who must type it), for this hosted game
void InviteShorter(NC_STACK_ypaworld *yw)
{
    const Invite inv = InviteNow();
    if ( !inv.v6Available || (inv.has6 && !inv.shorter) )
        return;
    s_inviteV4Only = !s_inviteV4Only;
    Log(fmt::sprintf("invite code: %s (changed in the lobby)", s_inviteV4Only ? "IPv4 only (shorter)" : "IPv4 and IPv6"));
    Rebuild(yw);
}

uint32_t VerifiedHome(const Meet::Address &a)
{
    if ( a.home && a.homePort == NetPort() )
    {
        std::vector<LanFind::Subnet> mine;
        std::string why;
        const auto own = HomeInterfaceAddresses();
        if ( LanFindNet::HomeSubnets(&mine, &why) && LanFind::FromHome(a.home, mine, false) &&
             std::find(own.begin(), own.end(), a.home) == own.end() &&
             std::none_of(mine.begin(), mine.end(), [&](const LanFind::Subnet &s) { return s.addr == a.home; }) )
            return a.home;
    }
    return 0;
}

void OpenForGuests(NC_STACK_ypaworld *yw, const std::vector<Meet::Address> &guests, int free)
{
    for ( const Meet::Address &guest : guests )
    {
        if ( free < 1 ) break;
        ZNDNet::NetAddr local, six = guest.six;
        if ( six.Is6() && !HostIPv6(&local) ) six = {};
        if ( !guest.ip && !six.Is6() ) continue;
        yw->_netDriver->PunchStart(guest.ip, guest.port, free, six, local);
        Log("short invite: guest received, opening the way");
    }
}

// the copy action (C, the controller's X or Enter on the row): the code to the clipboard, the result on the row's panel
// Invite a friend: the three-line message with the best code the host has now (src/invite_message.h)
// Refresh only after a confirmed change to the advertised socket. The
// long invite stays available on Network even when the site is down.
void MeetHostFrame(NC_STACK_ypaworld *yw)
{
    static uint32_t checkedAt = 0, retryAt = 0;
    static uint64_t hostedKey = 0;
    const bool lobby = s_stage == ST_LOBBY;
    if ( s_role != ROLE_HOST || s_stage == ST_NONE || !s_punchOn )
    {
        if ( s_meetStarted )
        {
            Meet::Stop();
            s_meetStarted = false;
            s_meetState = Meet::Idle;
            s_meetCode.clear(); s_hostRoom.clear(); s_visits.clear();
            s_messageCopied = false;
        }
        return;
    }
    if ( !Meet::Enabled() || VrUi() ) return;
    if ( hostedKey != s_joinKey )
    {
        hostedKey = s_joinKey;
        s_visitSecret = s_links.secret.empty() ? Meet::Bookmarks::NewSecret() : s_links.secret;
        if ( s_meetStarted ) Meet::Stop();
        s_meetStarted = false;
        s_meetCode.clear(); s_hostRoom.clear(); s_visits.clear();
        s_meetState = Meet::Idle;
    }
    const uint32_t now = SDL_GetTicks();
    if ( lobby && !s_keep.unconfirmed && (!s_meetStarted || now - checkedAt >= 1000) )
    {
        if ( HostReach(yw) == NetPunch::REACH_CHECKING && !s_meetStarted ) return;
        checkedAt = now;
        InviteCode::Code c;
        const Invite inv = InviteNow();
        Meet::Address addr;
        if ( inv.internet && InviteCode::Read(inv.code, &c) == InviteCode::OK )
        {
            if ( c.has4 && ReplyCode::OutsideAddress(c.ip, c.port, PunchLoopbackOk()) )
            {
                addr.ip = c.ip;
                addr.port = c.port;
                addr.home = c.home;
                addr.homePort = NetPort();
            }
            if ( c.has6 ) addr.six = ZNDNet::NetAddr::V6(c.ip6, c.port6);
        }
        const std::string signature = addr.Fields();
        if ( !s_meetStarted || s_meetFields != signature ||
             ((s_meetState == Meet::Expired || s_meetState == Meet::Busy || s_meetState == Meet::Unavailable) &&
              addr.Any() && (int32_t)(now - retryAt) >= 0) )
        {
            s_meetStarted = true;
            s_meetFields = signature;
            if ( !s_meetCode.empty() )
            {
                s_messageCopied = false;
                HostNote(Adv(Locale::ADV_RETURN_CHANGED), false, 12000);
            }
            s_meetCode.clear(); s_hostRoom.clear(); s_visits.clear();
            retryAt = now + 60000;
            if ( addr.Any() )
            {
                s_meetInvite = inv.code;
                Meet::Host(yw->_netDriver->JoinIdent(), s_joinKey, addr, s_visitSecret);
                s_meetState = Meet::Asking;
            }
            else
            {
                Meet::Stop();
                s_meetState = Meet::Unavailable;
            }
        }
    }
    if ( s_meetState != Meet::Asking && s_meetState != Meet::Open ) return;
    const Meet::Result r = Meet::Poll();
    if ( s_meetState != r.state )
    {
        s_meetState = r.state;
        if ( r.state == Meet::Busy || r.state == Meet::Unavailable ) retryAt = now + 60000;
        s_hostRoom = r.room;
        s_visits.clear();
        s_meetCode = r.state == Meet::Open ? r.code : std::string();
        s_messageCopied = false;
        Log(s_meetCode.empty() ? "short invite unavailable: use the long invite" : "short invite ready");
        if ( s_open && s_mode == MODE_LOBBY ) Rebuild(yw);
    }
    const int previous = s_visits.empty() ? 0 : s_visits.front().id;
    for ( int k : r.knocks )
        if ( s_visits.size() < 3 ) s_visits.push_back({k, now});
    while ( !s_visits.empty() && now - s_visits.front().at > 55000 )
        s_visits.erase(s_visits.begin());
    if ( previous != (s_visits.empty() ? 0 : s_visits.front().id) )
    {
        s_visitChanged = now;
        if ( lobby && s_open && s_mode == MODE_LOBBY ) Rebuild(yw);
    }
    if ( r.answerFailed && lobby ) HostNote(Adv(Locale::ADV_RETURN_RETRY), true);
    if ( !lobby && !JoinRunNet::AllowLate() ) return;
    OpenForGuests(yw, r.guests, NetSeats::kSeats - std::max(1, (int)yw->_netDriver->GetPlayersData().size()));
}

std::string InviteMessageText(const Invite &inv)
{
    const bool useShort = !s_meetCode.empty() && !s_keep.unconfirmed && s_meetInvite == inv.code;
    const std::string scope = inv.internet ? std::string() : Adv(Locale::ADV_LOCAL_INVITE) + "\n";
    return scope + InviteMessage::Build(Adv(Locale::ADV_ST_MSG_1), Adv(Locale::ADV_ST_MSG_2), Adv(Locale::ADV_ST_MSG_3),
                                        s_callsign, useShort ? s_meetCode : inv.code, Common::VersionText());
}

// an internet invite copied while the last answer for the outside address is old (an idle router may have dropped its
// mapping) or unconfirmed: the full check first, the copy once it answered (CopyWaitFrame); true: the copy waits
bool CopyWaitsForCheck(int kind, const char *why)
{
    const Invite inv = InviteNow();
    const uint32_t now = SDL_GetTicks();
    if ( !inv.punch || !s_punchOn || s_stunNoTransport || !s_keep.CopyNeedsCheck(now) )
        return false;
    if ( s_copyWait.kind )
    {
        s_copyWait.kind = kind;   // (the last copy asked is the one made)
        s_copyWait.why = why;
        return true;
    }
    s_copyWait.kind = kind;
    s_copyWait.why = why;
    s_copyWait.at = now;
    s_keep.WantFull();
    SetMessage(Adv(Locale::ADV_COPY_CHECKING), false);
    Log(fmt::sprintf("invite: the outside address is checked before it is copied (%s)",
                     s_keep.unconfirmed ? "a keep-alive named another one" : "its last answer is old"));
    return true;
}

void CopyInviteMessage(const char *why);
void InviteCopy();
bool s_copyChecked = false;   // the waiting copy is made now (CopyWaitFrame): no second wait

// the host's lobby, each frame: a copy waiting for the full check is made once a full check started after it ended, or
// after 8 s (then with the address held)
void CopyWaitFrame()
{
    if ( !s_copyWait.kind )
        return;
    const uint32_t now = SDL_GetTicks();
    const bool answered = s_stunVerdict >= 0 && !s_stunKeepAlive && s_keep.fullAt - s_copyWait.at < 0x80000000u && !s_keep.fullDue;
    const bool late = now - s_copyWait.at >= 8000;
    if ( !answered && !late )
        return;
    const CopyWait w = s_copyWait;
    s_copyWait = CopyWait();
    Log(answered ? "invite: the outside address was checked; copied now" : "invite: no fresh answer within 8 s; copied with the address held");
    SetMessage(std::string(), false);
    s_copyChecked = true;
    if ( w.kind == 1 )
        CopyInviteMessage(w.why.c_str());
    else
        InviteCopy();
    s_copyChecked = false;
}

void CopyInviteMessage(const char *why)
{
    if ( !s_copyChecked && CopyWaitsForCheck(1, why) )
        return;
    const Invite inv = InviteNow();
    const std::string text = inv.code.empty() ? std::string() : InviteMessageText(inv);
    const bool ok = !text.empty() && SDL_SetClipboardText(text.c_str()) == 0;
    Log(fmt::sprintf("invite message %s (%s; %s)", ok ? "copied" : "could not be copied", why,
                     inv.internet ? "an internet address" : "the home-network address"));
    if ( ok || !s_messageCopied )
    {
        s_copiedHomeOnly = ok && !inv.internet;
        s_messageCopied = ok;   // (a failed copy keeps the last successful one's time)
        s_messageCopiedAt = SDL_GetTicks();
    }
    if ( ok && inv.internet )
        s_keep.Copied(SDL_GetTicks());   // an internet invite is out from now (the keep-alive keeps its port)
    if ( ok )
        UsageStats::CoopInviteCopied();   // usage stats (opt-in)
    if ( !ok )
        SetMessage(Adv(Locale::ADV_INVITE_COPY_FAILED), false);
}

void InviteCopy()
{
    if ( !s_copyChecked && CopyWaitsForCheck(2, "the invite code's row") )
        return;
    const Invite inv = InviteNow();
    const bool ok = !inv.code.empty() && SDL_SetClipboardText(inv.code.c_str()) == 0;
    Log(ok ? fmt::sprintf("invite code: copied (%s%s)", inv.internet ? "an internet address" : "the home-network address",
                          inv.keyed ? ", with the join key" : "")
           : std::string("invite code: could not be copied"));
    s_inviteCopied = ok ? Fill(Locale::ADV_UPNP_COPIED, inv.code) : Adv(Locale::ADV_INVITE_COPY_FAILED);
    s_inviteCopiedValue = ok ? inv.code : std::string();
    s_inviteCopiedAt = SDL_GetTicks();
    if ( ok && inv.internet )
        s_keep.Copied(SDL_GetTicks());   // (the bare code is an invite out as much as the message)
    if ( ok )
        UsageStats::CoopInviteCopied();   // usage stats (opt-in)
}

// THE gate of every join (Activate before the campaign copy; Join before the network): the box's text in its chosen
// mode (src/join_target.h). Address mode accepts IPv4, IPv6 and computer names. Invite code mode: the code
// only; any refusal ends here with its line, so a text in that mode never reaches name lookup or a connect.
bool JoinGate(std::string *host, std::string *why, std::string *key = nullptr, JoinTarget::Result *res = nullptr)
{
    const std::string text = s_joinCode ? s_codeText : s_address;
    // Only the invite box accepts a bare short code. A six-letter
    // computer name in the address box remains a computer name.
    if ( s_joinCode && !Meet::Token(text).empty() )
    {
        if ( !Meet::Enabled() )
        {
            *why = Adv(Locale::ADV_MEET_ASK_LONG);
            return false;
        }
        if ( res ) res->kind = JoinTarget::CODE;
        return true; // resolved asynchronously on the join socket, never by DNS
    }
    Allow6ForTests();
    const JoinTarget::Result r = JoinTarget::Resolve(s_joinCode, text, (int)NetPort());
    if ( res )
        *res = r;
    if ( r.fromAddressBox )
    {
        // an invite code in the address box (src/join_target.h CodeLike): read as a code, and the box shows it as one
        // from now (Join with: Invite code), so the text is never looked up, connected to as a name, or logged
        s_joinCode = true;
        s_codeText = text.substr(0, std::min(text.find(':'), (size_t)JoinTarget::kCodeTextMax));
        s_address.clear();
        if ( s_inviteFrom == FROM_LIST )
            InviteSource(FROM_TYPED);
        Log("join box: the host address box held an invite code: read as one (Join with is now Invite code)");
    }
    if ( key )
        *key = JoinTarget::JoinKey(r);   // the internet code's join key; none for every other way of joining
    if ( JoinTarget::Connects(r) )
    {
        *host = r.host;
        if ( r.kind == JoinTarget::CODE )
            Log(fmt::sprintf("invite code: read as %s%s%s", r.host.empty() ? std::string() : JoinTarget::LogText(r.host),
                             r.has6 ? (r.host.empty() ? "" : " and ") + ZNDNet::LogText6(r.addr6.ip) : std::string(),
                             r.keyed ? " (an internet code: its join key goes with the join)" : ""));
        return true;
    }
    host->clear();
    switch ( r.kind )
    {
    case JoinTarget::CODE_EMPTY:
        *why = Adv(Locale::ADV_INVITE_HINT_JOIN);
        Log("invite code: nothing typed");
        break;
    case JoinTarget::CODE_OTHER_PORT:
        *why = fmt::sprintf(Adv(Locale::ADV_INVITE_OTHER_PORT), r.codePort, (int)NetPort());
        Log(fmt::sprintf("invite code: refused, it is for another port (%d)", r.codePort));
        break;
    case JoinTarget::CODE_NEWER:
        *why = Adv(Locale::ADV_INVITE_NEWER);
        Log("invite code: refused, a kind of code this version does not know");
        break;
    case JoinTarget::CODE_NO_ADDRESS:
        *why = Adv(Locale::ADV_INVITE_NO_ADDRESS);
        Log("invite code: refused, it holds no usable address");
        break;
    case JoinTarget::CODE_BAD:
        *why = Adv(Locale::ADV_INVITE_BAD);
        Log("invite code: refused, a typo (the checksum, the length or a character that is no symbol)");
        break;
    default:
        *why = fmt::sprintf(Adv(Locale::ADV_COOP_HINT_JOIN), (int)NetPort());   // the address box's line, as before
        break;
    }
    return false;
}

// ---- the session
void ResetSessionState()
{
    s_upnpSave.SessionEnded();   // (a failed save's warning belongs to the session it happened in)
    s_upnpCopied.clear();
    s_inviteCopied.clear();
    s_upnpCopiedValue.clear();
    s_inviteCopiedValue.clear();
    s_joinKey = 0;              // the join key belongs to its hosted game only (the transport's goes with the transport)
    StunReset();                // ... and so does the asking for its outside address
    s_role = ROLE_NONE;
    s_stage = ST_NONE;
    s_rejoin = false;
    s_afterLoss = false;
    s_backFromMission = false;
    s_lastLocalPort = 0;
    s_joinedPunched = false;
    s_seenConns.clear();
    s_briefSet.clear();
    s_cancelMsg.clear();   // a cancelled start's line belongs to that session only
    s_guestBriefId = 0;
    s_briefSerial = s_guestBriefSerial = 0;
    s_advertised = 0;
    s_lossPending = false;
    s_readyWait.Disarm();
    s_readySnap.clear();
    SetAsk(ASK_NONE);
    s_goWait.Disarm();
    s_restartPending = false;
    s_restartWait.Disarm();
    s_restartLevel = 0;
    s_deferred = Deferred();
    s_missingLine.clear();
    s_missingShown = 0;     // a new binding may get a manifest with the same number: its reason is told again
    s_switchFailedFor = 0;
    GFX::KeepModeFile(false);
    CoopMap::SessionEnd();   // the shared map's view, pointers, briefing steps and the chat
}

void EndSession(NC_STACK_ypaworld *yw, const char *why)
{
    UserData *u = yw->_GameShell;
    if ( s_rjInFlight )
        yw->_netDriver->ConnectCancel();   // a rejoin try under way ends with the session (before the transport goes)
    s_rjInFlight = false;
    s_rjKey.clear();
    if ( s_role == ROLE_HOST )
    {
        Meet::Stop();
        s_meetStarted = false;
        s_meetState = Meet::Idle;
        s_meetCode.clear(); s_hostRoom.clear(); s_visits.clear(); s_retireAsk = 0;
    }
    if ( s_role == ROLE_HOST )
        UsageStats::CoopHostEnd();   // usage stats (opt-in): the hosted session's coop_host
    if ( s_role == ROLE_HOST )
        NetHelpGame::HostEnded();   // the router's forwarding is removed (on the helper's worker; no wait here)
    if ( s_role == ROLE_GUEST )
        CoopControl::SayLeaving(yw);   // the host frees this seat at once (a clean leave), the others stay
    BaseRestore(yw, "the session ends");
    BackToOwnCampaign(yw, "the session ends");
    if ( u->netSelMode != UserData::NETSCREEN_MODE_SELECT || yw->_isNetGame )
        u->yw_netcleanup();
    ReleaseCallsign(u);
    BaseDrop();
    ResetSessionState();
    CoopFlowNet::SessionEnd();   // the flow's state, the shared report and the tally's roster go with the session
    yw->_netDriver->SetSharedJoin(false);   // ordinary network games carry no co-op capability
    Log(std::string("session ended: ") + why);
}

// the port the session uses, free on this computer (the network library does not say when it cannot open it); a
// session closed a moment ago may still hold it: a few tries
bool PortFree()
{
    for ( int i = 0; i < 20; i++ )
    {
        if ( UDPsocket s = SDLNet_UDP_Open(NetPort()) )
        {
            SDLNet_UDP_Close(s);
            return true;
        }
        SDL_Delay(50);
    }
    return false;
}

// the host: the guests of the session, from the seat registry (seats 1..3, bound to connections; src/net_seats.h).
// A seat still joining (its data not checked yet) is a guest too: it holds the briefing until it is checked.
struct GuestNow
{
    int seat = 0;
    uint64_t conn = 0;
    std::string name;
    bool ready = false;
    bool joining = false;
    uint32_t briefAck = 0;
    int briefAckLevel = 0;
};

std::vector<GuestNow> Guests()
{
    std::vector<GuestNow> out;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &g = g_netShared.table.slots[s];
        if ( g.state == NetSeats::FREE || g.state == NetSeats::LEAVING || !g.conn )
            continue;
        // a player whose computer cannot play the host's campaign sits out: it holds no READY wait, briefing or GO
        if ( CoopManifestNet::SeatSitsOut(s) )
            continue;
        GuestNow n;
        n.seat = s;
        n.conn = g.conn;
        n.name = g.name;
        n.ready = g.ready;
        // still being checked, or its seat not acknowledged yet (it cannot send anything the host would take): not
        // eligible for the briefing or GO
        n.joining = g.state == NetSeats::JOINING || !g.seatAcked || g.provisional;   // (a friend joining a running mission)
        n.briefAck = g.briefAck;
        n.briefAckLevel = g.briefAckLevel;
        out.push_back(n);
    }
    return out;
}

std::set<uint64_t> GuestConns(const std::vector<GuestNow> &gs)
{
    std::set<uint64_t> c;
    for ( const GuestNow &g : gs )
        c.insert(g.conn);
    return c;
}

// every guest's briefing acknowledgement cleared (a new briefing, a new mission, back in the lobby)
void ClearAcks()
{
    for ( NetSeats::Slot &g : g_netShared.table.slots )
    {
        g.briefAck = 0;
        g.briefAckLevel = 0;
    }
}

// the name the session knows this computer by: its own entry of the session's player list (a callsign another player
// already uses gets a suffix there; the driver's own copy may still hold the name asked for)
std::string SessionName(NC_STACK_ypaworld *yw)
{
    for ( const TDPPlayerData &p : yw->_netDriver->GetPlayersData() )
        if ( p.IsItMe() && !p.name.empty() )
            return p.name;
    return yw->_netDriver->GetMyName();
}

// opens the session on the current mission (callsign and campaign copy are the caller's). `keepKey`: the join key of
// the session that just ended (after a mission that did not keep its session: the guests rejoin with the code they
// have), else 0: a new key
bool StartHosting(NC_STACK_ypaworld *yw, uint64_t keepKey = 0)
{
    UserData *u = yw->_GameShell;
    const int mission = CurrentMission();
    if ( mission <= 0 )
        return false;
    if ( u->netSelMode != UserData::NETSCREEN_MODE_SELECT )
        u->yw_netcleanup();
    if ( !PortFree() )
    {
        Log(fmt::sprintf("hosting: UDP port %d is in use", (int)NetPort()));
        SetMessage(fmt::sprintf(Adv(Locale::ADV_COOP_PORT_BUSY), (int)NetPort()), true);
        return false;
    }
    if ( !yw->_netDriver->SetMode(true) )
    {
        Log("hosting: the network could not be set up");
        SetMessage(Adv(Locale::ADV_NET_SEND_FAILED_HINT), true);
        return false;
    }
    yw->_netDriver->SetSharedJoin(true);   // this co-op host attempt only: joiners must carry the four-seat capability
    // this hosted game's join key and the option "Friends outside need the invite code", both given to the transport
    // before it starts (the key cannot change while the host runs; the rule can, from the lobby's invite row): no join
    // is taken before they are in place
    LoadUpnpOption(yw);
    if ( !keepKey )
    {
        LoadOutsideOption(yw);   // (the next mission's session keeps the lobby's choice, also when it could not be saved)
        LoadPunchOption(yw);
        LanLoadOption(yw);       // lanfind hook: "Show to people on this network"
    }
    LanAskInstall(yw);           // lanfind hook: a keyless join from the home network: private, or a request
    StunReset();   // a new transport: its own socket, asked again
    s_keep = NetPunch::Keeper();   // ... and nothing of it is out yet
    s_copyWait = CopyWait();
    s_hostedAt = SDL_GetTicks();
    s_messageCopied = false;
    uint64_t key = keepKey;
    if ( !key && !ZNDNet::Secure::OsRandom(&key, sizeof(key)) )
    {
        Log("hosting: the system gave no random numbers for the join key");
        if ( u->netSelMode != UserData::NETSCREEN_MODE_SELECT )
            u->yw_netcleanup();
        SetMessage(Adv(Locale::ADV_NET_SEND_FAILED_HINT), true);
        return false;
    }
    s_joinKey = key & InviteCode::kKeyMask;
    if ( !keepKey )
        s_inviteV4Only = false;   // (a new hosted game shows the longer code again; the next mission's keeps the choice)
    yw->_netDriver->SetJoinSecret(InviteCode::KeyText(s_joinKey));
    yw->_netDriver->SetJoinSecretRule(OutsideRule());
    HoldCallsign(u);
    u->netPlayerName = s_callsign;
    yw->_netDriver->SetWantedName(u->netPlayerName);
    u->update_time_norm = 200;
    u->flush_time_norm = 200;
    u->isHost = true;
    yw_NetSharedSetSession(yw, true, mission);
    u->netLevelID = mission;
    u->netLevelName = yw->GetLevelName(mission);
    u->netSel = 0;
    u->netSelMode = UserData::NETSCREEN_CHOOSE_MAP;
    u->AfterMapChoose();
    if ( u->netSelMode != UserData::NETSCREEN_INSESSION )
    {
        Log("hosting: the session did not open");
        if ( u->netSelMode != UserData::NETSCREEN_MODE_SELECT )
            u->yw_netcleanup();
        SetMessage(Adv(Locale::ADV_NET_SEND_FAILED_HINT), true);
        return false;
    }
    if ( !yw->_netDriver->HostSocketOpen() )
    {
        // the port was taken between the check above and the network library's own bind
        Log(fmt::sprintf("hosting: UDP port %d could not be bound", (int)NetPort()));
        u->yw_netcleanup();
        SetMessage(fmt::sprintf(Adv(Locale::ADV_COOP_PORT_BUSY), (int)NetPort()), true);
        return false;
    }
    u->netPlayerName = SessionName(yw);   // the name the session knows this computer by
    LanSessionStarted();   // lanfind hook: the listener is open: a new hosted session's number
    s_role = ROLE_HOST;
    s_stage = ST_LOBBY;
    s_lastLevelSeen = mission;
    s_advertised = mission;
    s_seenConns.clear();
    s_reachLogged = -1;   // this session's "can friends reach me" is logged afresh
    Log(fmt::sprintf("hosting mission %d (%s) as %s; others join at %s", mission, u->netLevelName, u->netPlayerName,
                     LogMask::List(NC_STACK_windp::LocalAddresses())));
    Log(fmt::sprintf("hosting: friends outside need the invite code: %s%s", s_outsideNeedsCode ? "on (joiners from outside the home need its join key)"
                                                                                             : "off (anyone who reaches this computer joins with its address)",
                     keepKey ? "; the join key of the session before" : ""));
    // the host's router port forwarding (Off unless this profile turned it on; read above): asked now, off the frame
    NetHelpGame::HostStarted(NetPort());
    if ( NetHelpGame::Option() )
        UpnpMessage(yw);
    Log(fmt::sprintf("hosting: internet without router setup: %s", s_punchOn ? "on (public STUN servers are asked for this computer's outside address)" : "off"));
    return true;
}

// the host chose another mission in the lobby
void HostSetMission(NC_STACK_ypaworld *yw, int mission)
{
    UserData *u = yw->_GameShell;
    // a saved game is for its own mission: another mission is a new start
    if ( CoopSaveNet::HostChosen() && CoopSaveNet::HostChosenLevel() != mission )
    {
        CoopSaveNet::HostDrop("the host chose another mission");
        SetMessage(Adv(Locale::ADV_SAVE_DROPPED), false);
    }
    s_readyWait.Disarm();   // a READY wait belongs to the mission it was for
    s_readySnap.clear();
    SetAsk(ASK_NONE);       // ... and so does its question
    const int others = (int)Guests().size();
    // alone too: the open session is renamed in place (yw_NetSharedNewLevel), so the listener stays up and a friend
    // joining now is told this mission; its data check is for it
    if ( others == 0 )
        Log(fmt::sprintf("mission %d chosen while alone: the open session is renamed on it", mission));
    s_advertised = mission;
    u->netLevelID = mission;
    u->netLevelName = yw->GetLevelName(mission);
    yw_NetSharedNewLevel(yw, mission);
    // a new mission needs a new READY (the guest clears its own when it is told)
    for ( const TDPPlayerData &p : yw->_netDriver->GetPlayersData() )
        if ( !p.IsItMe() && p.Index < u->lobbyPlayers.size() )
            u->lobbyPlayers[p.Index].Ready = false;
    for ( int st = 1; st < NetSeats::kSeats; st++ )
        g_netShared.table.SetReady(st, false);
    ClearAcks();
}


bool JoinDone(NC_STACK_ypaworld *yw, const std::string &key, bool waitedForReply);
void GuestPunchCancel(NC_STACK_ypaworld *yw);   // (below: a join without router setup that waits)
void GuestReplyCopy();

// one try to join the host at s_address: JOIN_IN this computer is in its co-op lobby; JOIN_WAITING the join goes on
// (an internet code: GuestPunchFrame finishes it, the campaign copy stays); JOIN_FAILED it ended here (the page says why).
// again: a retry after a timed-out connect. rejoin: this game joins the host's session again by itself (after a
// mission): never the wait for a reply code (the way already opened is used again: the same local port)
enum JoinResult { JOIN_FAILED, JOIN_IN, JOIN_WAITING };

JoinResult Join(NC_STACK_ypaworld *yw, bool again, bool rejoin)
{
    UserData *u = yw->_GameShell;
    std::string host, why, key;
    JoinTarget::Result res;
    if ( rejoin && s_route.set )
    {
        // the session's own target (it passed the gate when the player joined): a box changed meanwhile is not read
        host = s_route.host;
        key = s_route.key;
        res = s_route.res;
    }
    else if ( !JoinGate(&host, &why, &key, &res) )   // the one gate: a refused text is never looked up or connected to
    {
        SetMessage(why, true);
        s_joinFailed = true;
        s_retryHelps = false;   // (the text in the box has to change: the box stays chosen)
        if ( !rejoin )
            ChooseRow(ROW_ADDRESS, "the box's text was refused");
        return JOIN_FAILED;
    }
    // a new connection starts: the ended game's line is over (the status line follows this join now)
    if ( s_hostEnded )
        Log("join page: the ended game's line is cleared (a new connection starts)");
    s_hostEnded = false;
    s_endedBy.clear();
    if ( !rejoin )
    {
        s_pending = JoinedRoute();
        s_pending.set = true;
        s_pending.host = host;
        s_pending.key = key;
        s_pending.res = res;
        s_pending.boxCode = s_joinCode;
        s_pending.boxText = s_joinCode ? s_codeText : s_address;
    }
    else
        s_pending = JoinedRoute();
    // a rejoin that got in by the home network before goes that way again from the start while this computer's
    // addresses are the ones it had then (else the home decision is not known to hold: only the outside way)
    const bool homeAgain = rejoin && s_route.set && s_route.viaHome && res.kind == JoinTarget::CODE && res.home &&
                           s_route.localAddrs == NC_STACK_windp::LocalAddresses();
    if ( rejoin && s_route.viaHome )
        Log(homeAgain ? "joining again: by the home network as before (this computer's addresses are the same)"
                      : "joining again: this computer's addresses changed since it joined by the home network: the outside way only");
    if ( u->netSelMode != UserData::NETSCREEN_MODE_SELECT )
        u->yw_netcleanup();
    if ( again )
    {
        // a timed-out connect leaves the network client half-started: built again (as the network game's retry does)
        SDL_Delay(100);
        yw->_netDriver->Reset(NULL);
    }
    yw->_netDriver->SetMode(false);
    // a rejoin starts from the local port of the last joined session: the routers on the way still know it (a host
    // joined without router setup lets in only the address it opened the way to)
    uint16_t localPort = rejoin ? s_lastLocalPort : 0;
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_REJOIN_ANY_PORT=1: a rejoin binds any port (as if this computer's router had forgotten the way)
    if ( getenv("UA_TEST_REJOIN_ANY_PORT") )
        localPort = 0;
#endif
    yw->_netDriver->SetConnectLocalPort(localPort);
    // an internet code may name another port than the game's (a host joined without router setup: its router's outside
    // port for the game); every other join goes to the game's port
    yw->_netDriver->SetConnectPort(res.kind == JoinTarget::CODE && res.port > 0 && res.port != (int)NetPort() ? (uint16_t)res.port : 0);
    yw->_netDriver->SetSharedJoin(true);   // this co-op join attempt only: it carries the four-seat capability
    yw->_netDriver->SetJoinSecret(key);    // the internet code's join key; none for an address or a home code
    yw->_netDriver->SetConnect6(res.has6 ? &res.addr6 : nullptr);   // a code's IPv6 address: tried first
    // an internet code's home-network address: held back until this computer is known to be in the host's home
    yw->_netDriver->SetConnectHome(homeAgain ? res.home : !again && !rejoin && res.kind == JoinTarget::CODE ? res.home : 0, homeAgain);
    yw->_netDriver->SetRefusal(NetJoin::REFUSE_NONE, std::string());
    HoldCallsign(u);
    u->netPlayerName = s_callsign;
    yw->_netDriver->SetWantedName(u->netPlayerName);
    u->update_time_norm = 200;
    u->flush_time_norm = 200;
    u->netSelMode = UserData::NETSCREEN_ENTER_IP;
    s_joinFailed = false;
    s_lastJoinHomeOnly = res.homeOnly;
    s_lastJoinByAddress = res.kind != JoinTarget::CODE;
    Log(fmt::sprintf("joining %s as %s", LanLogTarget(host, host.empty() && res.has6 ? ZNDNet::LogText6(res.addr6.ip) : JoinTarget::LogText(host)), s_callsign));   // (host is never a code: JoinGate; lanfind hook: LanLogTarget)
    s_notCoop = false;
    if ( !again && !rejoin && s_joinCode && !Meet::Token(s_codeText).empty() )
    {
        StunReset();
        s_gp = GuestPunch();
        s_gp.active = true;
        s_gp.shortCode = Meet::Token(s_codeText);
        s_gp.resolving = true;
        s_gp.startedAt = SDL_GetTicks();
        s_gp.ask4 = yw->_netDriver->ProbeJoinSocket();
        return JOIN_WAITING;
    }
    // an internet code with an outside address (src/net_punch.h): the join is not waited for here. The page goes on
    // drawing; a host that answers directly (its router forwarded the port) is joined as before, else this game asks
    // STUN servers for its outside address and shows a reply code for the host (GuestPunchFrame). Never for a home
    // address, never for a retry or a rejoin
    uint32_t codeIp = 0;
    InviteCode::ParseIPv4(res.host, &codeIp);
    const bool outside4 = !res.host.empty() && (!ZNDNet::Secure::HomeSource(codeIp) || ((codeIp >> 24) == 127 && PunchLoopbackOk()));
    const bool outside6 = res.has6 && ReplyCode::Outside6(res.addr6, PunchLoopbackOk());
    if ( !again && !rejoin && res.kind == JoinTarget::CODE && res.keyed && (outside4 || outside6) )
    {
        fmt::printf("Connecting to: %s\n", JoinTarget::LogText(host));
        StunReset();
        s_gp = GuestPunch();
        s_gp.key = res.key & InviteCode::kKeyMask;
        if ( yw->_netDriver->ConnectBegin(host, NetPunch::kGuestWaitMs) )
        {
            s_gp.active = true;
            s_gp.ask4 = outside4;
            s_gp.codeIp = outside4 ? codeIp : 0;
            s_gp.home = res.home;
            s_gp.decision.Begin(res.home, outside4 ? codeIp : 0);
            const ZNDNet::NetAddr bound = yw->_netDriver->Reply6();
            if ( outside6 && ReplyCode::Outside6(bound, PunchLoopbackOk()) )
                s_gp.six = bound;
            s_gp.startedAt = SDL_GetTicks();
            Log(fmt::sprintf("joining over the internet: direct first; without router setup if the host does not answer within %d ms%s",
                             (int)NetPunch::kGuestStunAfterMs, res.home ? "; the invite holds the host's home-network address too" : ""));
            // (the home-network address stays held until the outside-address decision: GuestPunchFrame)
            return JOIN_WAITING;   // (GuestPunchFrame finishes the join)
        }
        return JoinDone(yw, key, false) ? JOIN_IN : JOIN_FAILED;
    }
    if ( !again && !rejoin )
    {
        // a join the player started: not waited for here either (the status line counts the seconds, Esc stops it)
        fmt::printf("Connecting to: %s\n", JoinTarget::LogText(host));
        s_gp = GuestPunch();
        s_gp.plain = true;
        s_gp.joinKey = key;
        if ( yw->_netDriver->ConnectBegin(host, 0) )
        {
            s_gp.active = true;
            s_gp.startedAt = SDL_GetTicks();
            return JOIN_WAITING;   // (GuestPunchFrame finishes the join)
        }
        s_gp = GuestPunch();
        return JoinDone(yw, key, false) ? JOIN_IN : JOIN_FAILED;
    }
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_REJOIN_PORT_TAKEN=1: another program holds the last session's port during a rejoin
    UDPsocket taker = rejoin && localPort && getenv("UA_TEST_REJOIN_PORT_TAKEN") ? SDLNet_UDP_Open(localPort) : NULL;
    if ( taker )
        Log(fmt::sprintf("test: local port %d held by another socket for this rejoin", (int)localPort));
#endif
    // a rejoin is not waited for here either: the page goes on drawing ("Trying now"), Stop cancels the try (Frame
    // follows it with ConnectStep); a retry of a join the player started waits as before
    bool begun = false;
    if ( rejoin )
    {
        fmt::printf("Connecting to: %s\n", JoinTarget::LogText(host));
        begun = yw->_netDriver->ConnectBegin(host, 0);
    }
    else
        u->ConnectToServer(host);
#ifdef UA_TEST_HOOKS
    if ( taker )
        SDLNet_UDP_Close(taker);
#endif
    if ( rejoin )
    {
        // the port this attempt's socket really has (the last session's may have been taken meanwhile)
        const int used = (int)yw->_netDriver->ConnectLocalPort();
        if ( !used )
            Log("joining again: no socket could be opened on this computer (this try cannot reach the host)");
        else if ( !localPort )
            Log(fmt::sprintf("joining again from local port %d (any free port)", used));
        else if ( used == (int)localPort )
            Log(fmt::sprintf("joining again from local port %d (the last session's)", used));
        else
            Log(fmt::sprintf("joining again from local port %d: the last session's port %d was not free (a router that "
                             "opened the way for it may not let this one in)", used, (int)localPort));
        if ( begun )
        {
            s_rjInFlight = true;
            s_rjKey = key;
            return JOIN_WAITING;
        }
    }
    return JoinDone(yw, key, false) ? JOIN_IN : JOIN_FAILED;
}

std::string Said(const CoopStatus::Line &l)
{
    return l.id ? CoopStatus::Fill(Adv(l.id), l.args, l.n) : std::string();
}

// a version label a friend's game sent: printable, short (it is shown on the screen)
std::string CleanLabel(const std::string &t, size_t most)
{
    std::string o;
    for ( char c : t )
        if ( (unsigned char)c >= 0x20 && c != 0x7f && o.size() < most )
            o += c;
    return o;
}

// a refused join in plain words: what happened (the status line) and what to do (under the list). false: a refusal
// without its own plain line (the older two lines are shown)
bool PlainRefusal(NC_STACK_ypaworld *yw, const std::string &key, std::string *head, std::string *advice)
{
    using namespace CoopStatus;
    const int r = (int)yw->_netDriver->LastRefusal();
    Failure f;
    std::string hostVer, myVer;
    switch ( r )
    {
    case NetJoin::REFUSE_NO_ANSWER:
        f = s_lastJoinHomeOnly ? F_NO_ANSWER_HOME : s_lastJoinByAddress ? F_NO_ANSWER_ADDRESS : F_NO_ANSWER;
        break;
    case NetJoin::REFUSE_FULL: f = F_FULL; break;
    case NetJoin::REFUSE_STARTED: f = F_STARTED; break;
    case NetJoin::REFUSE_SECRET:
        if ( key.empty() )
        {
            // lanfind hook: a join without the key (a listed game, a typed address) the host takes no request for now
            *head = Adv(Locale::ADV_LF_KEYLESS);
            *advice = Adv(Locale::ADV_LF_KEYLESS_DO);
            return true;
        }
        f = F_OLD_INVITE;
        break;
    case NetJoin::REFUSE_VERSION:
    {
        f = F_VERSION;
        NetJoin::Ident h, m;
        const std::string older = Adv(Locale::ADV_NET_OLDER_VERSION);
        hostVer = NetJoin::ParseIdent(yw->_netDriver->LastRefusalDetail(), &h) && !h.version.empty() ? CleanLabel(h.version, 16) : older;
        myVer = NetJoin::ParseIdent(yw->_netDriver->JoinIdent(), &m) && !m.version.empty() ? m.version : Common::VersionText();
        break;
    }
    default:
        return false;
    }
    const Explained e = Explain(f, s_inviteName, hostVer, myVer, (int)NetPort(), NetSeats::kSeats);
    *head = Said(e.head);
    *advice = Said(e.advice);
    return true;
}

// the session's end for a guest: a host that quit in plain words, every other end as before
std::string HostGone(NC_STACK_ypaworld *yw, int kind)
{
    if ( kind == NC_STACK_windp::END_LOST || kind == NC_STACK_windp::END_TIMED_OUT || kind == NC_STACK_windp::END_REMOVED ||
         kind == NC_STACK_windp::END_RELEASED || kind == NC_STACK_windp::END_REFUSED )
        return CoopFlowNet::GoneLine(yw, kind, false);
    if ( s_hostName.empty() )
        return Adv(Locale::ADV_ST_HOST_ENDED_ANY);
    return Said(CoopStatus::Make(Locale::ADV_ST_HOST_ENDED, s_hostName));
}

// the join's outcome (the transport's join has ended, either way): the session, or the refusal's lines and nothing of
// the attempt left. waitedForReply: a join without router setup that showed its reply code and got no answer
bool JoinDone(NC_STACK_ypaworld *yw, const std::string &key, bool waitedForReply)
{
    UserData *u = yw->_GameShell;
    if ( u->netSelMode == UserData::NETSCREEN_INSESSION )
    {
        if ( !g_netShared.Guest() )
        {
            Log("joined a session that is not a co-op mission: left");
            s_notCoop = true;
            s_joinFailed = true;
            s_retryHelps = false;   // (the same press joins the same game again: the box has to change)
            UsageStats::CoopJoinEnd("other");   // usage stats (opt-in)
            u->yw_netcleanup();
            if ( s_stage != ST_AFTER )
                ReleaseCallsign(u);
            SetMessage(Adv(Locale::ADV_COOP_NOT_COOP), true);
            if ( !s_rejoin )
                ChooseRow(ROW_ADDRESS, "joined a game that is not co-op");
            return false;
        }
        u->netPlayerName = SessionName(yw);   // the name the session gave this computer
        CoopMap::NewTransport();   // a fresh session of the host's: the map's and the chat's numbers start again
        s_missingLine.clear();
        s_missingShown = 0;        // ... and its manifests' numbers: every reason is told again, every switch tried again
        s_switchFailedFor = 0;
        s_role = ROLE_GUEST;
        s_stage = ST_LOBBY;
        s_lastLevelSeen = u->netLevelID;
        s_hostName = yw->_netDriver->HostName();
        s_joinFailed = false;
        s_lastLocalPort = yw->_netDriver->ConnectLocalPort();
        if ( s_pending.set )
        {
            s_route = s_pending;
            s_route.viaHome = yw->_netDriver->ConnectHomeChosen();
            s_route.localAddrs = s_route.viaHome ? NC_STACK_windp::LocalAddresses() : std::string();
            s_pending = JoinedRoute();
        }
        Log(fmt::sprintf("joined %s's co-op session as %s: mission %d (%s)", s_hostName, u->netPlayerName, u->netLevelID,
                         u->netLevelName));
        UsageStats::CoopJoinEnd("joined");   // usage stats (opt-in; only a join the player started)
        LanJoined();   // lanfind hook: a join from the list: its rejoin goes only to that very game
        return true;
    }
    std::string l1, l2;
    s_joinFailed = true;
    s_retryHelps = LobbyGuard::RetryHelps((int)yw->_netDriver->LastRefusal(), !key.empty(), s_notCoop);
    LanRefused(yw, key);   // lanfind hook: a join without the key refused: the box is for the invite
    UsageStats::CoopJoinEnd(CoopStats::JoinOutcome((int)yw->_netDriver->LastRefusal(), s_notCoop));   // usage stats (opt-in)
    // (a plain "no answer" after the whole reply-code wait gets the line below, not the address / firewall advice)
    const bool noAnswer = yw->_netDriver->LastRefusal() == NetJoin::REFUSE_NO_ANSWER;
    std::string head, advice;
    if ( !(waitedForReply && noAnswer) && PlainRefusal(yw, key, &head, &advice) )
    {
        Log("join refused: " + head + " | " + advice);
        SetMessage(head, true, advice);
    }
    else if ( !(waitedForReply && noAnswer) && yw_NetRefusalText(yw->_netDriver, &l1, &l2) )
    {
        // a refused internet code: its key is not this host's (the code is from an earlier hosted game)
        if ( yw->_netDriver->LastRefusal() == NetJoin::REFUSE_SECRET && !key.empty() )
            l2 = Adv(Locale::ADV_INVITE_KEY_OLD);
        Log("join refused: " + l1 + " | " + l2);
        SetMessage(l1, true, l2);
    }
    else if ( waitedForReply )
    {
        // nothing came in the whole wait: most likely the host's game has closed or stopped hosting (a game that is
        // still hosting and got the code answers within seconds); the line says so and what to do
        Log(fmt::sprintf("join: no answer from the host's game in the %d s its reply code was shown for: the host is most likely gone",
                         (int)(NetPunch::kGuestWaitMs / 1000)));
        SetMessage(Adv(Locale::ADV_PUNCH_GUEST_GONE), true);
    }
    else
    {
        Log("join: no answer");
        SetMessage(Adv(Locale::ADV_NET_NO_ANSWER), true);
    }
    if ( u->netSelMode != UserData::NETSCREEN_MODE_SELECT )
        u->yw_netcleanup();
    if ( !s_retryHelps && !s_rejoin )
        ChooseRow(ROW_ADDRESS, "a join refused that the same press cannot fix");   // (the row says Connect)
    if ( s_stage != ST_AFTER )
    {
        // a refused or abandoned join: nothing of it stays (the profile's callsign is back)
        ReleaseCallsign(u);
        yw->_netDriver->SetSharedJoin(false);
        s_role = ROLE_NONE;
        s_stage = ST_NONE;
    }
    return false;
}

static_assert(LobbyGuard::RF_STARTED == (int)NetJoin::REFUSE_STARTED && LobbyGuard::RF_FULL == (int)NetJoin::REFUSE_FULL &&
                  LobbyGuard::RF_VERSION == (int)NetJoin::REFUSE_VERSION && LobbyGuard::RF_DATA == (int)NetJoin::REFUSE_DATA &&
                  LobbyGuard::RF_NAME == (int)NetJoin::REFUSE_NAME && LobbyGuard::RF_NO_ANSWER == (int)NetJoin::REFUSE_NO_ANSWER &&
                  LobbyGuard::RF_SEND_FAILED == (int)NetJoin::REFUSE_SEND_FAILED && LobbyGuard::RF_SECRET == (int)NetJoin::REFUSE_SECRET,
              "src/lobby_guard.h Refused follows NetJoin::Refusal");

bool DefiniteRefusal(NC_STACK_ypaworld *yw)
{
    const int r = (int)yw->_netDriver->LastRefusal();
    return r != NetJoin::REFUSE_NONE && r != NetJoin::REFUSE_NO_ANSWER && r != NetJoin::REFUSE_SEND_FAILED;
}

void SendBriefing(NC_STACK_ypaworld *yw, bool open)
{
    // (value 1: the briefing's id, the guest's acknowledgement echoes it; value 2: the lobby selection's revision it is
    // for; value 3: this open or close's number, rising: a guest takes only a newer one)
    s_briefSerial = s_briefSerial + 1 ? s_briefSerial + 1 : 1;
    uamessage_shared m;
    m.msgID = UAMSG_SHARED;
    m.owner = 0;
    m.kind = uamessage_shared::KIND_BRIEF;
    m.level = g_netShared.level;
    m.value[0] = open ? 1 : 0;
    m.value[1] = s_briefId;
    m.value[2] = (int32_t)g_netShared.selectionRev;
    m.value[3] = (int32_t)s_briefSerial;
    yw->NetBroadcastMessage(&m, sizeof(m), true);
    yw->_netDriver->FlushBroadcastBuffer();
    Log(fmt::sprintf("briefing %d %s on the guests' screens (mission %d, selection %u, number %u)", (int)s_briefId,
                     open ? "opened" : "closed", g_netShared.level, g_netShared.selectionRev, s_briefSerial));
}

// a guest: why it cannot play the host's campaign and what happens now, on two lines at its first sentence's end (a
// line wraps to two rows at most, and the whole translation on one line can lose its end)
void ShowCampaignWarning(int miss)
{
    const std::string why = Fill(miss == CoopManifest::MR_CAMPAIGN ? Locale::ADV_MAN_MISSING : Locale::ADV_MAN_DIFFERENT,
                                 CoopManifestNet::CampaignName(CoopManifestNet::GuestHeld().campaign));
    size_t cut = why.find(". ");
    size_t skip = 2;
    if ( cut == std::string::npos )
    {
        cut = why.find("\xE3\x80\x82");   // the Japanese full stop
        skip = 3;
    }
    if ( cut != std::string::npos && cut + skip < why.size() )
    {
        std::string rest = why.substr(cut + skip);
        rest.erase(0, rest.find_first_not_of(' '));
        SetMessage(why.substr(0, cut + (skip == 2 ? 1 : 3)), true, rest);
    }
    else
        SetMessage(why, true);
    s_missingLine = s_msg;
}

// READY (the guest); with a mission id it also says "the briefing of this mission is on my screen"
void SendReady(NC_STACK_ypaworld *yw, bool ready, int briefedLevel = 0, int briefingId = 0)
{
    UserData *u = yw->_GameShell;
    if ( ready && g_netShared.Guest() && !CoopManifestNet::GuestCurrent() )
    {
        // READY only on the host's newest campaign state, in its campaign (a lost, late or unplayable manifest: never)
        const int miss = CoopManifestNet::GuestMissing();
        if ( miss )
            ShowCampaignWarning(miss);
        else
            SetMessage(Adv(Locale::ADV_MAN_WAIT), false);
        Log(fmt::sprintf("READY refused: %s (manifest held %u)", miss ? "the host's campaign cannot be played here" : "the host's campaign state is not here yet",
                         CoopManifestNet::GuestHeldId()));
        if ( g_netShared.myReady )
            ready = false;   // (an earlier READY is taken back)
        else
            return;
    }
    uamessage_ready m;
    m.msgID = UAMSG_READY;
    m.owner = 0;
    m.rdy = ready ? 1 : 0;
    m.rp[0] = briefedLevel > 0 ? 1 : 0;
    m.rp[1] = (uint8_t)(briefedLevel & 0xff);
    m.rp[2] = (uint8_t)briefingId;
    u->rdyStart = ready;
    g_netShared.myReady = ready;   // this guest's own READY lives in its session state, not in a list row
    if ( g_netShared.Guest() )
    {
        // with the selection it is for, its own revision and the briefing it acknowledges: a late or repeated copy
        // cannot undo a newer decision (src/coop_campaign.h ReadRule)
        // ... and the campaign manifest it is ready on (the host takes a READY only for its current one)
        uint8_t b[20] = {0};
        b[0] = ready ? 1 : 0;
        b[1] = (uint8_t)briefingId;
        NetSeats::PutU32LE(b + 4, g_netShared.selectionRev);
        NetSeats::PutU32LE(b + 8, ++g_netShared.readyRev ? g_netShared.readyRev : ++g_netShared.readyRev);
        NetSeats::PutU32LE(b + 12, (uint32_t)std::max(0, briefedLevel));
        s_readyManifest = ready ? CoopManifestNet::GuestHeldId() : 0;
        NetSeats::PutU32LE(b + 16, s_readyManifest);
        CoopControl::SendToHost(yw, CoopControl::CK_READY, b, sizeof(b), true);
    }
    else
        yw->NetBroadcastMessage(&m, sizeof(m), true);
    yw->_netDriver->FlushBroadcastBuffer();
    Log(std::string("ready: ") + (ready ? "yes" : "no") + (briefedLevel > 0 ? fmt::sprintf(" (briefing of mission %d shown)", briefedLevel) : ""));
}

// the campaign's briefing screen, set up for the co-op mission (opened a couple of frames later: the screen change
// must be done first)
void OpenBriefing(NC_STACK_ypaworld *yw, int level)
{
    UserData *u = yw->_GameShell;
    ClosePanel(yw);
    s_briefLevel = level;
    s_briefDelay = 2;
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_BRIEF_LATE=<ms>[:<from>] on a guest: its briefings (from the <from>-th one on) open that many
    // milliseconds late (the host's GO waits)
    s_briefLateUntil = 0;
    if ( s_role == ROLE_GUEST && getenv("UA_TEST_BRIEF_LATE") )
    {
        static int opened = 0;
        int ms = 0, from = 1;
        sscanf(getenv("UA_TEST_BRIEF_LATE"), "%d:%d", &ms, &from);
        if ( ++opened >= from )
        {
            s_briefLateUntil = SDL_GetTicks() + (uint32_t)std::max(0, ms);
            Log(fmt::sprintf("test aid: this briefing opens %d ms late", ms));
        }
    }
#endif
    s_stage = ST_BRIEF_PENDING;
    s_dirty = true;   // the briefing reads the mission's level file
    u->titel_button->HideScreen();
    u->sub_bar_button->ShowScreen();
    u->EnvMode = ENVMODE_SINGLEPLAY;
    Log(fmt::sprintf("briefing of mission %d opens", level));
}

void OpenPanelLobby(NC_STACK_ypaworld *yw);
void OpenPanelMenu(NC_STACK_ypaworld *yw);

// back from the briefing screen to the title and the page's lobby (the briefing itself is freed by the caller or here)
void LeaveBriefingScreen(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    if ( yw->_levelInfo.State == TLevelInfo::STATE_BRIEFING )
        yw->FreeBriefing();
    yw->_levelInfo.State = TLevelInfo::STATE_MENU;
    u->sub_bar_button->HideScreen();
    u->titel_button->ShowScreen();
    u->EnvMode = ENVMODE_TITLE;
    u->DevEnvModePending = true;   // (also from after a briefing video, past the shell's own look for a mode change)
}

// the briefing ends without a mission on this computer: lobby with the reason (the host closes it on the guest too)
void BriefingToLobby(NC_STACK_ypaworld *yw, const std::string &reason, const char *why)
{
    LeaveBriefingScreen(yw);
    BaseRestore(yw, "the briefing closed");
    if ( s_role == ROLE_HOST )
        SendBriefing(yw, false);
    s_stage = ST_LOBBY;
    s_briefSet.clear();
    ClearAcks();
    CoopMap::ShowLobby(yw);   // the shared map when the host has it open, else the lobby page
    SetMessage(reason, !reason.empty());
    Log(std::string("briefing closed: ") + why);
}

void MissionStarting(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    if ( yw->_levelInfo.State == TLevelInfo::STATE_BRIEFING )
        yw->FreeBriefing();
    BaseRestore(yw, "the mission starts");   // the briefing's rules out before the mission loads its own
    s_dirty = true;
    if ( s_role == ROLE_GUEST )
        CoopManifestNet::GuestApplyForMission(yw);   // the host's campaign state for this mission (put back after it)
    Log(fmt::sprintf("mission %d: campaign %s, definition tables and station limits %s", u->netLevelID,
                     CoopManifestNet::CampaignName(CoopManifestNet::Campaign()), CoopManifestNet::TablesDigest(yw)));
    ClosePanel(yw);
    CoopMap::LeftScreen();
    NC_STACK_winp::SetPadPage(false);   // the mission's controller bindings act again
    u->sub_bar_button->HideScreen();
    u->titel_button->HideScreen();
    u->EnvMode = ENVMODE_NETPLAY;   // after the mission: the debriefing, then the title (as a network game)
    s_stage = ST_MISSION;
    s_deadAt = 0;
    s_cancelMsg.clear();
    s_readyWait.Disarm();
    s_readySnap.clear();
    SetAsk(ASK_NONE);
    s_goWait.Disarm();
    s_restartPending = false;
    s_restartWait.Disarm();
    if ( s_role == ROLE_HOST )
        CoopFlowNet::ClearEnd();   // the last mission's returns are not needed any more
    // the network start clears the player totals (a network game's own score); a co-op host's profile keeps its own
    s_statsBefore = yw->_playersStats;
    s_haveStats = s_role == ROLE_HOST;
    s_outcome = OUT_NONE;
    s_backFromMission = false;
    s_passTo.clear();
    s_lossPending = false;
    // a single-player practice replay played earlier in this run is not this mission's (its score, its won state); a
    // co-op mission the host's campaign has already won is built fresh, so it is a practice replay of it as in single
    // player: the won end state of the real win, the campaign progress and the score stay as they are
    const int lvl = u->netLevelID;
    yw->_practiceReplay = s_role == ROLE_HOST && lvl > 0 && lvl < (int)yw->_globalMapRegions.MapRegions.size() &&
                          yw->_globalMapRegions.MapRegions[lvl].Status == TMapRegionInfo::STATUS_COMPLETED;
    if ( yw->_practiceReplay )
        Log(fmt::sprintf("mission %d was won before in this campaign: a practice replay (its won state, progress and score stay)", lvl));
    // the won state this mission may write at its end: the one there is now is kept in memory until the win is saved
    s_wonStateTried = s_wonStateOk = false;
    s_prevFin.clear();
    s_hadFin = s_role == ROLE_HOST && !yw->_practiceReplay && ReadText(fmt::sprintf("save:%s/%d.fin", u->UserName, lvl), &s_prevFin);
    // the display mode's file is this computer's own: no co-op guest's mission and no practice replay writes it
    GFX::KeepModeFile(s_role == ROLE_GUEST || yw->_practiceReplay);
    Log(fmt::sprintf("mission %d starts (%s)", u->netLevelID, s_role == ROLE_HOST ? "host" : "guest"));
}

void DiffLog(const std::string &line);

// the lobby's friends as src/lobby_guard.h counts them (ready: READY and its seat checked)
std::vector<LobbyGuard::Guest> GuardGuests()
{
    std::vector<LobbyGuard::Guest> out;
    for ( const GuestNow &g : Guests() )
    {
        LobbyGuard::Guest x;
        x.seat = g.seat;
        x.name = g.name;
        x.ready = g.ready && !g.joining;
        out.push_back(x);
    }
    return out;
}

// "PIETER", "PIETER and SIPHO" (the friends not ready)
std::string NotReadyNames(const std::vector<LobbyGuard::Guest> &g)
{
    std::vector<std::string> n;
    for ( const LobbyGuard::Guest &x : g )
        if ( !x.ready )
            n.push_back(x.name);
    return LobbyGuard::Names(n, Adv(Locale::ADV_LG_AND));
}

void OpenAsk(NC_STACK_ypaworld *yw, AskKind kind);
void StopRejoin(NC_STACK_ypaworld *yw);   // (below: Stop while rejoining)
void ToJoinPage(NC_STACK_ypaworld *yw, const char *why, const std::string &msg, const std::string &msg2, bool chooseBox,
                bool hostEnded = false);

// press: the host's Start (the lobby row or the map); askable: on the lobby page, where the question can be shown
void HostShowBriefing(NC_STACK_ypaworld *yw, bool press = false, bool askable = false)
{
    UserData *u = yw->_GameShell;
    // the host's difficulty is the published manifest's (every guest READY on that one); never a briefing on another
    if ( !CoopManifestNet::HostCurrent() || !(CoopManifestNet::HostCurrentOptions() == CoopDifficultyGame::HostOptions()) )
    {
        DiffLog("briefing held: the host's difficulty is not the published campaign state's yet");
        return;
    }
    // ... nor its station movement (src/station_flight_game.h)
    if ( CoopManifestNet::HostCurrentStation() != StationFlightGame::HostMode() )
    {
        Log("briefing held: the host's station movement is not the published campaign state's yet");
        return;
    }
    if ( CoopManifestNet::HostCurrentTurning() != StationTurnGame::HostMode() )
    {
        Log("briefing held: the host's station turning is not the published campaign state's yet");
        return;
    }
    const std::vector<GuestNow> guests = Guests();
    if ( guests.empty() )
    {
        SetMessage(Adv(Locale::ADV_COOP_WAIT_PLAYER), false);
        Log("briefing held: no second player");
        return;
    }
    // friends not ready: Start waits for everyone, with no time limit (src/lobby_guard.h); only the host's confirmed
    // "Continue without ..." leaves anyone behind, and it is asked only on a second press while another friend is ready
    const std::vector<LobbyGuard::Guest> gg = GuardGuests();
    const LobbyGuard::StartAct act = LobbyGuard::StartPress(gg, s_readyWait.armed);
    if ( act != LobbyGuard::START_OPEN )
    {
        if ( !s_readyWait.armed )
        {
            s_readyWait.Arm(SDL_GetTicks());
            s_readySnap.clear();
            for ( const GuestNow &x : guests )
                s_readySnap.insert(g_netShared.table.BindingOf(x.seat));
            Log(fmt::sprintf("briefing held: %d friend(s) not ready: it opens once everyone is ready (nobody is left behind "
                             "without the host's say)", (int)(gg.size() - LobbyGuard::ReadyCount(gg))));
        }
        if ( act == LobbyGuard::START_ASK && press && askable )
        {
            OpenAsk(yw, ASK_WITHOUT);
            return;
        }
        SetMessage(WaitLine(), false);
        Rebuild(yw);   // (the Start row says how many it waits for)
        return;
    }
    s_readyWait.Disarm();
    s_readySnap.clear();
    std::string waiting;
    if ( s_restoreFailed )
    {
        SetMessage(Adv(Locale::ADV_COOP_RESTORE_FAILED), true);
        Log("briefing held: the campaign state could not be put back");
        return;
    }
    if ( u->netCRC == 0 )
    {
        SetMessage(Adv(Locale::ADV_SKIRMISH_LOADFAIL), true);
        Log("briefing held: this computer's mission data could not be checked");
        return;
    }
    if ( !yw_NetSharedDataConfirmed(yw, &waiting) )
    {
        SetMessage(Fill(Locale::ADV_NET_WAIT_DATA, waiting), false);
        Log("briefing held: the mission data of " + waiting + " is not confirmed yet");
        return;
    }
    SetMessage(std::string(), false);
    s_briefSet = GuestConns(guests);   // the set GO needs: exactly these connections
    ClearAcks();
    s_briefId = (uint8_t)NextBriefingId(s_briefId);
    Log(fmt::sprintf("briefing %d for %d guest(s)", (int)s_briefId, (int)guests.size()));
    SendBriefing(yw, true);
    OpenBriefing(yw, u->netLevelID);
}

// the guests of the briefing's snapshot (the connections it was shown to) that are still here; a player who joined
// meanwhile is not one of them (GO tells it the game has already started)
std::vector<GuestNow> SnapshotGuests()
{
    std::vector<GuestNow> out;
    for ( const GuestNow &g : Guests() )
        if ( s_briefSet.count(g.conn) )
            out.push_back(g);
    return out;
}

// the host's briefing still has its ready guests (empty: yes; else why not). A guest of the snapshot that left is
// pruned from it (the others keep their place); the briefing closes only when nobody of it is left or one is no longer
// ready.
std::string HostBriefingProblem(NC_STACK_ypaworld *yw)
{
    (void)yw;
    const std::vector<GuestNow> guests = SnapshotGuests();
    if ( guests.size() != s_briefSet.size() )
    {
        const std::set<uint64_t> here = GuestConns(guests);
        for ( auto it = s_briefSet.begin(); it != s_briefSet.end(); )
            if ( !here.count(*it) )
            {
                Log(fmt::sprintf("briefing: connection %llx of the briefing left: the others keep their place", (unsigned long long)*it));
                it = s_briefSet.erase(it);
            }
            else
                ++it;
    }
    if ( guests.empty() )
        return Adv(Locale::ADV_COOP_WAIT_PLAYER);
    for ( const GuestNow &g : guests )
        if ( !g.ready )
            return Fill(Locale::ADV_COOP_WAIT_READY, g.name);
    return std::string();
}

// The host's difficulty, from the lobby row or the shared map (dir: -1 / +1 a step, 0 the next one round). Only in the
// lobby with no start or restart under way and a sound campaign state: the new campaign manifest is published at once
// (every guest's READY is taken back in the same call), so no briefing can start on the old one; when no manifest can
// be published with it the change is put back.
// the difficulty's lines: test builds only (a release build notes nothing new)
void DiffLog(const std::string &line)
{
#ifdef UA_TEST_HOOKS
    Log(line);
#else
    (void)line;
#endif
}

bool HostDifficulty(NC_STACK_ypaworld *yw, int dir, const char *why)
{
    if ( s_role != ROLE_HOST || FixedBySave("difficulty") )
        return false;
    if ( s_stage != ST_LOBBY || s_restartPending )
    {
        // the agreed start (or a pending restart) keeps the difficulty it was agreed with
        DiffLog("difficulty change refused: a start is under way");
        SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
        return false;
    }
    if ( s_dirty || s_restoreFailed )
    {
        DiffLog("difficulty change refused: the campaign state cannot be published now");
        return false;
    }
    const int before = CoopDifficultyGame::HostOptions().level;
    const int want = dir == 0 ? (before + 1) % CoopDifficulty::LEVEL_COUNT : CoopDifficulty::Step((uint8_t)before, dir < 0 ? -1 : 1);
    if ( !CoopDifficultyGame::HostSet(want, why) )
        return false;
    ManifestFrame(yw, true);
    if ( !CoopManifestNet::HostCurrent() || !(CoopManifestNet::HostCurrentOptions() == CoopDifficultyGame::HostOptions()) )
    {
        CoopDifficultyGame::HostSet(before, "put back: no manifest could be published with it");
        ManifestFrame(yw, true);
        DiffLog("difficulty change put back: no manifest could be published with it");
        return false;
    }
    DiffLog(fmt::sprintf("difficulty %s published in manifest %u: every guest's READY taken back", CoopDifficulty::Name(want),
                     CoopManifestNet::HostCurrent()));
    SetMessage(Fill(Locale::ADV_DIFF_SET_HOST, CoopDifficultyGame::LevelText(want)), false);
    CoopPrefs::Current().hostLevel = want;   // the next hosted lobby starts from it
    if ( s_open )
        Rebuild(yw);
    return true;
}

// the host's "More players, stronger enemy" (the lobby row, a click on the shared map's line): as a difficulty change,
// published in a new manifest at once with every guest's READY taken back, refused while a start is under way
bool HostScaling(NC_STACK_ypaworld *yw, const char *why)
{
    if ( s_role != ROLE_HOST || FixedBySave("enemy forces by players") )
        return false;
    if ( s_stage != ST_LOBBY || s_restartPending )
    {
        DiffLog("enemy scaling change refused: a start is under way");
        SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
        return false;
    }
    if ( s_dirty || s_restoreFailed )
    {
        DiffLog("enemy scaling change refused: the campaign state cannot be published now");
        return false;
    }
    const bool before = CoopDifficultyGame::HostOptions().Scaling();
    if ( !CoopDifficultyGame::HostSetScaling(!before, why) )
        return false;
    ManifestFrame(yw, true);
    if ( !CoopManifestNet::HostCurrent() || !(CoopManifestNet::HostCurrentOptions() == CoopDifficultyGame::HostOptions()) )
    {
        CoopDifficultyGame::HostSetScaling(before, "put back: no manifest could be published with it");
        ManifestFrame(yw, true);
        DiffLog("enemy scaling change put back: no manifest could be published with it");
        return false;
    }
    DiffLog(fmt::sprintf("enemy scaling %s published in manifest %u: every guest's READY taken back", !before ? "on" : "off",
                         CoopManifestNet::HostCurrent()));
    SetMessage(Fill(Locale::ADV_SCALE_SET_HOST, CoopDifficultyGame::ScalingText(!before)), false);
    CoopPrefs::Current().hostScaling = !before;
    if ( s_open )
        Rebuild(yw);
    return true;
}

// the host's change of the Host Station's movement (the lobby row, the shared map): published in a new manifest at once,
// every guest's READY taken back with it; refused while a start is under way, put back when no manifest can carry it
bool HostStation(NC_STACK_ypaworld *yw, const char *why)
{
    if ( s_role != ROLE_HOST || FixedBySave("station movement") )
        return false;
    if ( !StationFlight::MayChange(true, s_stage == ST_LOBBY, s_restartPending) )
    {
        Log(fmt::sprintf("station movement change refused (%s): a start is under way", why));
        SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
        return false;
    }
    if ( s_dirty || s_restoreFailed )
    {
        Log(fmt::sprintf("station movement change refused (%s): the campaign state cannot be published now", why));
        return false;
    }
    const uint8_t before = StationFlightGame::HostMode();
    const uint8_t want = StationFlight::Other(before);
    if ( !StationFlightGame::HostSet(want, why) )
        return false;
    ManifestFrame(yw, true);
    if ( !CoopManifestNet::HostCurrent() || CoopManifestNet::HostCurrentStation() != StationFlightGame::HostMode() )
    {
        StationFlightGame::HostSet(before, "put back: no manifest could be published with it");
        ManifestFrame(yw, true);
        Log("station movement change put back: no manifest could be published with it");
        return false;
    }
    Log(fmt::sprintf("station movement %s published in manifest %u (%s): every guest's READY taken back", StationFlight::Name(want),
                     CoopManifestNet::HostCurrent(), why));
    SetMessage(Fill(Locale::ADV_STN_SET_HOST, StationFlightGame::ModeText(want)), false);
    if ( s_open )
        Rebuild(yw);
    return true;
}

// The station's turning: like its movement, but a saved game does not fix it (the heading is in the world; the option
// only says who may change it)
bool HostTurning(NC_STACK_ypaworld *yw, const char *why)
{
    if ( s_role != ROLE_HOST )
        return false;
    if ( !StationFlight::MayChange(true, s_stage == ST_LOBBY, s_restartPending) )
    {
        Log(fmt::sprintf("station turning change refused (%s): a start is under way", why));
        SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
        return false;
    }
    if ( s_dirty || s_restoreFailed )
    {
        Log(fmt::sprintf("station turning change refused (%s): the campaign state cannot be published now", why));
        return false;
    }
    const uint8_t before = StationTurnGame::HostMode();
    const uint8_t want = StationTurn::Other(before);
    if ( !StationTurnGame::HostSet(want, why) )
        return false;
    ManifestFrame(yw, true);
    if ( !CoopManifestNet::HostCurrent() || CoopManifestNet::HostCurrentTurning() != StationTurnGame::HostMode() )
    {
        StationTurnGame::HostSet(before, "put back: no manifest could be published with it");
        ManifestFrame(yw, true);
        Log("station turning change put back: no manifest could be published with it");
        return false;
    }
    Log(fmt::sprintf("station turning %s published in manifest %u (%s): every guest's READY taken back", StationTurn::Name(want),
                     CoopManifestNet::HostCurrent(), why));
    SetMessage(Fill(Locale::ADV_TURN_SET_HOST, StationTurnGame::ModeText(want)), false);
    if ( s_open )
        Rebuild(yw);
    return true;
}

void SaveDeleteKey(NC_STACK_ypaworld *yw, const Row &r, bool confirm);
void OpenKeypad(int row);   // (below: the VR keypad)

// the lobby's question opens: only it is shown, its safe answer chosen; a held Enter / A does not answer it
void OpenAsk(NC_STACK_ypaworld *yw, AskKind kind)
{
    s_askFrom = s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() ? s_rows[s_list.selectedEntry].kind : ROW_BLANK;
    s_askFromRow = s_list.selectedEntry;
    SetAsk(kind);
    s_sub = SUB_NONE;
    s_editing = false;
    if ( kind == ASK_WITHOUT )
    {
        const std::vector<LobbyGuard::Guest> g = GuardGuests();
        s_askWho.clear();
        for ( int seat : LobbyGuard::NotReadySeats(g) )
            s_askWho.push_back(g_netShared.table.BindingOf(seat));
        s_askNames = NotReadyNames(g);
        Log(fmt::sprintf("lobby question: continue without %d friend(s) not ready? (WAIT chosen)", (int)s_askWho.size()));
    }
    else if ( kind == ASK_REMOVE )
        Log(fmt::sprintf("lobby question: remove %s (seat %d) from the game? (KEEP chosen)", s_rmName, s_rmSeat));
    else
        Log(kind == ASK_END ? "lobby question: end this game for everyone? (STAY chosen)" : kind == ASK_LEAVE ? "lobby question: leave game? (STAY chosen)"
                                                                                                    : "lobby question: let anyone with the address join without the invite? (KEEP chosen)");
    s_fresh.Changed(s_pageFrame);
    SetMessage(std::string(), false);
    Rebuild(yw);
    SelectKind(ROW_ASK_SAFE);
}

// the question about a removal still holds: the host's lobby, the seat still holding the connection that was pressed
bool RemoveStillHolds()
{
    const NetSeats::Binding now = g_netShared.table.BindingOf(s_rmSeat);
    return LobbyGuard::RemoveHolds(s_role == ROLE_HOST && s_stage == ST_LOBBY && !s_rejoin, s_rmWho.conn, s_rmWho.generation,
                                   now.conn, now.generation);
}

// the host's press on a friend's row: "Remove NAME from the game?" (KEEP chosen) for exactly that seat and connection
void OpenRemove(NC_STACK_ypaworld *yw, const Row &r)
{
    if ( !LobbyGuard::RemoveOffered(s_role == ROLE_HOST, s_stage == ST_LOBBY && !s_rejoin, s_ask != ASK_NONE,
                                    r.level == NetSeats::kHostSeat, r.who.Valid()) )
        return;
    s_rmSeat = r.level;
    s_rmWho = r.who;
    if ( !RemoveStillHolds() )
    {
        s_rmSeat = -1;
        s_rmWho = NetSeats::Binding();
        return;   // (the row was built for somebody who is no longer in that seat: nothing is asked)
    }
    s_rmName = g_netShared.table.slots[r.level].name;
    OpenAsk(yw, ASK_REMOVE);
}

// REMOVE: that friend's seat is freed and its connection told "removed" (the existing kick reason: no new message on the
// wire); it goes to its join page and may come back with the same invite (no block). The host and the other friends
// get the same plain line (the host's as its lobby line, the others' as the host's chat line), never "lost connection"
void RemoveGuest(NC_STACK_ypaworld *yw)
{
    const std::string name = s_rmName;
    Log(fmt::sprintf("lobby question: REMOVE: %s (seat %d) removed by the host", name, s_rmSeat));
    // with a saved game chosen Resume waited for everyone: the host is told to press it again (it does not start by itself)
    const int note = CoopSaveNet::HostChosen() ? Locale::ADV_RM_NOTE_RESUME : Locale::ADV_RM_NOTE;
    CoopControl::Detach(yw, s_rmSeat, "removed by the host", note, true, NC_STACK_windp::kKickRemoved);
    CoopChat::PresenceNotice(yw, Fill(Locale::ADV_RM_NOTE, name));
}

void ForgetRemove()
{
    s_rmSeat = -1;
    s_rmWho = NetSeats::Binding();
    s_rmName.clear();
}

// back to the friend's row after KEEP (when it is still there), else Start
void ChooseRemovedRow(const NetSeats::Binding &who)
{
    SelectKind(ROW_BRIEFING);
    for ( size_t i = 0; i < s_rows.size(); i++ )
        if ( s_rows[i].kind == ROW_GUEST && s_rows[i].who == who )
        {
            SelectRow((int)i);
            return;
        }
}

// Stop (or Esc / B) while rejoining after a mission: the tries end, the join page opens with the box as the player left
// it (the invite or address) and the callsign kept; Connect starts again from there
// the session is over for this guest and the join page opens: the box as the player left it (the invite or address
// the session was joined with), the callsign kept, the lines given; `chooseBox`: the box is chosen, else Connect
// hostEnded: the host ended the game; its invite is not put back nor offered again, the status line says who ended it
void ToJoinPage(NC_STACK_ypaworld *yw, const char *why, const std::string &msg, const std::string &msg2, bool chooseBox,
                bool hostEnded)
{
    JoinedRoute route = s_route;
    const std::string callsign = s_callsign;
    const std::string endedBy = s_hostName;
    const std::string deadInvite = hostEnded && route.set && route.boxCode ? route.boxText : std::string();
    if ( hostEnded && route.boxCode )
        route.boxText.clear();   // (an address box keeps its address: the host may host there again)
    EndSession(yw, why);
    s_rejoinLast.clear();
    s_goneKept.clear();
    s_goneKind = 0;
    if ( route.set )
    {
        s_joinCode = route.boxCode;
        (route.boxCode ? s_codeText : s_address) = route.boxText;
    }
    s_callsign = callsign;
    s_joinFailed = false;
    if ( !s_open )
        OpenPanelMenu(yw);
    if ( !deadInvite.empty() )
        s_deadInvite = deadInvite;
    ShowMode(yw, MODE_JOIN);
    if ( route.set )
    {
        s_joinCode = route.boxCode;   // (opening the page never replaces a box the player filled; kept all the same)
        (route.boxCode ? s_codeText : s_address) = route.boxText;
    }
    if ( hostEnded )
    {
        if ( route.boxCode )
            s_codeText.clear();
        InviteSource(FROM_TYPED);   // (the box holds no offered invite now)
        s_hostEnded = true;
        s_endedBy = endedBy;
    }
    SetMessage(msg, false, msg2.empty() ? std::string(" ") : msg2);
    Rebuild(yw);
    LanBackToJoin();   // lanfind hook: a list join's address stays the list's (Connect checks that very game again)
    if ( chooseBox )
        ChooseRow(ROW_ADDRESS, why);
    else
        ChooseRow(ROW_CONNECT, why);
}

// Stop (or Esc / B) while rejoining after a mission: the tries end, the join page opens with the box as the player left
// it (the invite or address) and the callsign kept; Connect starts again from there
void StopRejoin(NC_STACK_ypaworld *yw)
{
    if ( s_rjInFlight )
    {
        // the try under way ends now (it never joins after the player said stop)
        yw->_netDriver->ConnectCancel();
        s_rjInFlight = false;
        s_rjKey.clear();
        Log(fmt::sprintf("rejoin: the try under way (attempt %d) cancelled", s_rejoinTries + 1));
    }
    Log(fmt::sprintf("rejoin: stopped by the player after %d of %d tries", s_rejoinTries, kRejoinTries));
    ToJoinPage(yw, "the rejoin was stopped by the player", Adv(Locale::ADV_RJ_STOPPED), std::string(), false);
}

// the host's option "Friends outside need the invite code", for this session from now and for the profile
void SetOutsideOption(NC_STACK_ypaworld *yw, bool on)
{
    s_outsideNeedsCode = on;
    yw->_netDriver->SetJoinSecretRule(OutsideRule());
    Log(fmt::sprintf("hosting: friends outside need the invite code: %s (changed in the lobby)", on ? "on" : "off"));
    if ( SaveOutsideOption(yw) )
        SetMessage(std::string(), false);
    else
        SetMessage(Adv(Locale::ADV_UPNP_SAVE_FAILED), true);   // (changed for this session all the same)
}

void AskAnswer(NC_STACK_ypaworld *yw, LobbyGuard::Answer a)
{
    if ( a == LobbyGuard::ANS_NONE || s_ask == ASK_NONE )
        return;
    const AskKind kind = s_ask;
    SetAsk(ASK_NONE);
    s_fresh.Changed(s_pageFrame);   // (a held Enter / A does not act on the page that comes back)
    if ( kind == ASK_WITHOUT )
    {
        if ( a == LobbyGuard::ANS_SAFE )
        {
            Log("lobby question: WAIT (nobody is left behind)");
            Rebuild(yw);
            SelectKind(ROW_BRIEFING);
            SetMessage(WaitLine(), false);
            return;
        }
        std::vector<int> asked;
        for ( const NetSeats::Binding &b : s_askWho )
            asked.push_back(g_netShared.table.SeatOfBinding(b));
        if ( !AskedGroupHolds() )
        {
            // the group changed between the drawing and the press: nobody is left behind on a stale promise
            Log("lobby question: CONTINUE WITHOUT THEM, but the friends not ready changed: back to WAIT");
            Rebuild(yw);
            SelectKind(ROW_BRIEFING);
            SetMessage(WaitLine(), false);
            return;
        }
        const std::vector<int> leave = LobbyGuard::LeaveBehind(GuardGuests(), asked);
        Log(fmt::sprintf("lobby question: CONTINUE WITHOUT THEM: %d friend(s) left behind by the host", (int)leave.size()));
        for ( int seat : leave )
            CoopFlowNet::ReleaseSeat(yw, seat, CoopFlow::REL_NOT_READY);
        s_readyWait.Disarm();
        s_readySnap.clear();
        Rebuild(yw);
        SelectKind(ROW_BRIEFING);
        HostShowBriefing(yw);   // (everyone left is ready: it opens; a friend who came meanwhile is waited for)
        return;
    }
    if ( kind == ASK_END || kind == ASK_LEAVE )
    {
        if ( a == LobbyGuard::ANS_SAFE )
        {
            Log(kind == ASK_END ? "lobby question: STAY (the game goes on)" : "lobby question: STAY (still in the game)");
            Rebuild(yw);
            const RowKind back = s_askFrom;
            SelectKind(ROW_LEAVE);
            if ( back != ROW_BLANK && back != ROW_CHAT )
                SelectKind(back);   // where the player was (the chat row not: a key would go on typing in it)
            return;
        }
        Log(kind == ASK_END ? "lobby question: END GAME (the host ends it for everyone)" : "lobby question: LEAVE (this guest leaves)");
        EndSession(yw, "left the lobby");
        SetMessage(std::string(), false);
        ShowMode(yw, MODE_MENU);
        return;
    }
    if ( kind == ASK_REMOVE )
    {
        const NetSeats::Binding who = s_rmWho;
        const std::string name = s_rmName;
        const bool holds = RemoveStillHolds();
        if ( LobbyGuard::RemoveActs(a, holds) )
            RemoveGuest(yw);
        else if ( a == LobbyGuard::ANS_GO )
        {
            Log(fmt::sprintf("lobby question: REMOVE, but %s is no longer in that seat: nobody is removed", name));
            SetMessage(Fill(Locale::ADV_RM_GONE, name), false);
        }
        else
            Log("lobby question: KEEP (nobody is removed)");
        ForgetRemove();
        Rebuild(yw);
        ChooseRemovedRow(who);
        return;
    }
    if ( kind == ASK_RELAX )
    {
        s_sub = SUB_NET;   // (the question was asked from the Network page: it comes back)
        if ( a == LobbyGuard::ANS_GO )
            SetOutsideOption(yw, false);
        else
            Log("lobby question: KEEP THE INVITE (friends outside still need it)");
        Rebuild(yw);
        SelectKind(ROW_OUTSIDE);
        return;
    }
    Rebuild(yw);
}

// what a row is, beyond its place: the page it is on and the item it stands for. A press keeps it; a release on the
// same place that now holds something else (the list paged, the page changed, the row was replaced) does nothing
struct RowId
{
    int mode = -1, sub = 0, page = 0, kind = 0, level = 0;
    uint32_t ask = 0;   // the question's generation (a press on one question never answers the next)
    NetSeats::Binding who;   // (a friend's row: a click that went down on one player does not act on the seat's next one)
    bool operator==(const RowId &o) const
    {
        return mode == o.mode && sub == o.sub && page == o.page && kind == o.kind && level == o.level && ask == o.ask &&
               who == o.who;
    }
};
RowId IdOf(int row)
{
    RowId id;
    if ( row < 0 || row >= (int)s_rows.size() )
        return id;
    id.mode = (int)s_mode;
    id.sub = (int)s_sub;
    id.page = s_mode == MODE_SAVES ? s_savePage : 0;
    id.kind = (int)s_rows[row].kind;
    id.level = s_rows[row].level;
    id.ask = s_askGen;
    id.who = s_rows[row].who;
    return id;
}
RowId s_pressId;   // the row the left button went down on (src/menu_pointer.h has its place)
uint32_t s_pressMs = 0;   // ... and when

void SetAsk(AskKind k)
{
    if ( s_ask == k )
        return;
    s_ask = k;
    s_askGen++;
    s_askChangedFrame = s_pageFrame;
    s_askChangedMs = SDL_GetTicks();
    MenuPointer::Reset(&s_ptr);   // a press pending from the page before never lands on an answer
    s_pressId = RowId();
}

// the page as a whole: one action per frame may change it; a second one in the same frame (a key and a click together)
// meant the page that was there before, and is dropped
int PageSig()
{
    return (((((int)s_mode * 8 + (int)s_sub) * 64 + s_savePage) * 8 + (int)s_role) * 16 + (int)s_stage) * 2 + (s_gp.active ? 1 : 0);
}
uint32_t s_actFrame = 0xffffffffu;   // the page frame of this frame's first action (s_pageFrame) ...
int s_actSig = 0;      // ... and the page it acted on
int s_actDepth = 0;    // an action's own next step (Host opens the session at once) is part of that action

void ActivateRow(NC_STACK_ypaworld *yw, int row, int dir);

void Activate(NC_STACK_ypaworld *yw, int row, int dir)
{
    if ( row < 0 || row >= (int)s_rows.size() || !Selectable(s_rows[row]) )
        return;
    if ( s_actDepth == 0 )
    {
        if ( s_actFrame == s_pageFrame && PageSig() != s_actSig )
        {
            Log(fmt::sprintf("row %d not acted on: an action this frame already changed the page", row));
            return;
        }
        if ( s_actFrame != s_pageFrame )
        {
            s_actFrame = s_pageFrame;
            s_actSig = PageSig();
        }
    }
    if ( s_rows[row].kind != ROW_CALLSIGN && !FinishName(yw) )
        return;
    s_actDepth++;
    ActivateRow(yw, row, dir);
    s_actDepth--;
}

void ActivateRow(NC_STACK_ypaworld *yw, int row, int dir)
{
    const Row r = s_rows[row];
    // VR: a click on a typed row opens the keypad for it (a join that waits for its host is not changed)
    if ( VrUi() && dir == 0 && (r.kind == ROW_CALLSIGN || r.kind == ROW_ADDRESS) && !s_gp.active )
    {
        if ( yw->_GameShell )
            SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
        OpenKeypad(row);
        return;
    }
    const bool value = r.kind == ROW_MISSION || r.kind == ROW_JOINRUN || r.kind == ROW_DIFFICULTY || r.kind == ROW_SCALING || r.kind == ROW_FF || r.kind == ROW_UPNP ||
                       r.kind == ROW_STATION || r.kind == ROW_TURNING || r.kind == ROW_SAVEPICK || r.kind == ROW_JOINMODE || r.kind == ROW_INVITE ||
                       r.kind == ROW_PUNCH || r.kind == ROW_OUTSIDE || r.kind == ROW_LANSHOW;
    // Left / Right act only on a row that holds a value; a row that does something (Start, Leave, Copy) never does on an
    // arrow (src/lobby_guard.h ArrowActs). Right still opens a ">" page (nothing changes for the others there)
    const bool page = (r.kind == ROW_MORE || r.kind == ROW_NETWORK) && dir > 0;
    if ( !LobbyGuard::ArrowActs(value || page, dir) )
        return;
    if ( Typed(r) && dir != 0 )
        return;     // Left / Right on a typed row do nothing
    if ( yw->_GameShell )
        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    const int d = dir < 0 ? -1 : 1;
    switch ( r.kind )
    {
    case ROW_CALLSIGN:
        if ( !s_nameEdit.active )
        {
            s_nameEdit.Begin(s_callsign);
            EditStarted();
        }
        else if ( FinishName(yw) )
            SelectKind(s_mode == MODE_MENU ? ROW_HOSTMENU : (s_joinCode ? s_codeText : s_address).empty() ? ROW_ADDRESS : ROW_CONNECT);
        return;
    case ROW_REPLY:
        if ( !VrUi() )
            GuestReplyCopy();   // Enter copies (as C and the controller's X); VR: no copy, the card shows the code
        return;
    case ROW_REPLY_INPUT:
        if ( s_role == ROLE_HOST && s_punchOn && !s_replyText.empty() )
        {
            PunchTake(yw, s_replyText);
            Rebuild(yw);
        }
        return;
    case ROW_PUNCH:
        if ( s_role != ROLE_HOST )
            return;
        if ( VrUi() && !dir && s_punchOn )
        {
            OpenKeypad(row);
            return;
        }
        if ( dir != 0 || !s_punchOn )
        {
            s_replyText.clear();
            PunchToggle(yw);              // Left / Right (and Enter while Off): the option
        }
        Rebuild(yw);
        return;
    case ROW_LANGAME:   // lanfind hook: a game on the home network: its address in the box, then joined as Connect does
        if ( !LanPick(yw, r, dir) )
        {
            Rebuild(yw);
            return;
        }
        // fall through
    case ROW_ADDRESS:
    case ROW_CONNECT:
        if ( s_gp.active )
            return;   // a join is already waiting for its host
        if ( !LanStillListed(yw) )
            return;   // lanfind hook: a listed game's Try again needs that very game still listed (else: choose again)
    {
        // the one gate (JoinGate): a refused text ends here with its line, before the campaign copy and the network
        std::string host, why;
        JoinTarget::Result gate;
        if ( !JoinGate(&host, &why, nullptr, &gate) )
        {
            if ( gate.kind >= JoinTarget::CODE_BAD )
                CoopStats::JoinCodeRefused(s_invitePasted);   // usage stats (opt-in)
            SetMessage(why, true);
            Rebuild(yw);   // (an invite code in the address box moved to the code box)
            return;
        }
    }
        SetMessage(std::string(), false);
        if ( s_restoreFailed )
        {
            SetMessage(Adv(Locale::ADV_COOP_RESTORE_FAILED), true);
            return;
        }
        // the campaign copy first: no session without it
        if ( !BaseTake(yw, "joining") )
        {
            SetMessage(Adv(Locale::ADV_SAVEBUSY), true);
            return;
        }
        if ( s_inviteFrom == FROM_OFFER )
            s_inviteFrom = FROM_PASTE;   // the offer was taken: it is the player's own input now
        LanStatsStart(s_invitePasted, s_joinCode);   // usage stats (opt-in): one join attempt (lanfind hook: route home_list)
        switch ( Join(yw, false, false) )
        {
        case JOIN_IN:
            SetMessage(std::string(), false);
            ShowMode(yw, MODE_LOBBY);
            break;
        case JOIN_WAITING:
            Rebuild(yw);   // the campaign copy stays: the waiting join ends in GuestPunchEnd (which drops it on a failure)
            break;
        case JOIN_FAILED:
            BaseDrop();
            Rebuild(yw);
            break;
        }
        return;
    case ROW_HOSTMENU:
    case ROW_CONTINUE:
        if ( !CallsignOk(s_callsign) )
        {
            SelectKind(ROW_CALLSIGN);
            return;
        }
        GatherMissions(yw);
        if ( MissionIndex(CurrentMission()) < 0 )
            s_missionAt = 0;
        SetMessage(std::string(), false);
        ShowMode(yw, MODE_HOST);
        if ( VrUi() || s_missions.empty() )
            return;   // (VR keeps its page: the mission is chosen there first)
        // Invite a friend: one action. The session opens on the next open mission, the network set-up runs, and the
        // message is copied once it is done (Frame); Continue a saved game shows the saved games next
        for ( size_t i = 0; i < s_rows.size(); i++ )
            if ( s_rows[i].kind == ROW_OPEN )
            {
                Activate(yw, (int)i, 0);
                break;
            }
        if ( s_mode != MODE_LOBBY || s_role != ROLE_HOST )
            return;   // (the page says why it could not open)
        s_autoCopy = true;
        Log(fmt::sprintf("invite a friend: the session is open on mission %d; the invite is copied once the network set-up is done",
                         CurrentMission()));
        if ( r.kind == ROW_CONTINUE )
        {
            s_savePage = 0;
            s_saveDelAsk = 0;
            ShowMode(yw, MODE_SAVES);
            SetMessage(Adv(SaveListHint()), false);
        }
        return;
    case ROW_RETURN_PLAY:
        if ( dir != 0 ) return;
        if ( !CallsignOk(s_callsign) ) { SelectKind(ROW_CALLSIGN); return; }
        if ( r.level < 0 || r.level >= (int)s_links.saved.size() || s_gp.active ) return;
        LanNewVisit();
        s_joinCode = true;
        s_codeText = s_links.saved[r.level].id;
        InviteSource(FROM_LINK, s_links.saved[r.level].name);
        s_joinFailed = false;
        s_fresh.Changed(s_pageFrame);
        SetMessage({}, false);
        ShowMode(yw, MODE_JOIN);
        SelectKind(ROW_CONNECT);
        return;
    case ROW_RETURN_FORGET:
    case ROW_RETURN_SAVE:
    {
        if ( dir != 0 ) return;
        Meet::Bookmarks next = s_links;
        if ( r.kind == ROW_RETURN_FORGET )
        {
            if ( r.level < 0 || r.level >= (int)next.saved.size() ) return;
            next.saved.erase(next.saved.begin() + r.level);
        }
        else
        {
            if ( s_role != ROLE_GUEST || Meet::Room(s_route.boxText).empty() || next.Find(s_route.boxText) >= 0 ) return;
            if ( next.saved.size() >= 4 ) { SetMessage(Adv(Locale::ADV_RETURN_LIMIT), true); return; }
            next.saved.insert(next.saved.begin(), {s_route.boxText, InviteMessage::CleanName(s_hostName)});
        }
        if ( !next.Write() ) { SetMessage(Adv(Locale::ADV_RETURN_ERROR), true); return; }
        s_links = next;
        Rebuild(yw);
        SelectRow(FirstSelectable());
        SetMessage(Adv(r.kind == ROW_RETURN_FORGET ? Locale::ADV_RETURN_GONE : Locale::ADV_RETURN_SAVED), false);
        return;
    }
    case ROW_RETURN_COPY:
    {
        if ( dir != 0 || s_role != ROLE_HOST || s_hostRoom.empty() || s_visitSecret.empty() ) return;
        Meet::Bookmarks next = s_links;
        next.secret = s_visitSecret;
        if ( next.secret != s_links.secret && !next.Write() ) { SetMessage(Adv(Locale::ADV_RETURN_ERROR), true); return; }
        s_links = next;
        std::string id = s_hostRoom;
#ifdef UA_TEST_HOOKS
        id[1] = '/';
#endif
        if ( SDL_SetClipboardText((std::string(InviteMessage::kJoinLink) + id).c_str()) != 0 )
            SetMessage(Adv(Locale::ADV_INVITE_COPY_FAILED), true);
        else
            HostNote(Adv(Locale::ADV_RETURN_COPIED), false);
        return;
    }
    case ROW_RETURN_RETIRE:
    {
        if ( dir != 0 || s_role != ROLE_HOST || s_links.secret.empty() ) return;
        const uint32_t now = SDL_GetTicks();
        if ( !s_retireAsk || now - s_retireAsk > 5000 )
        {
            s_retireAsk = now;
            SetMessage(Adv(Locale::ADV_RETURN_CONFIRM), false);
            return;
        }
        if ( now - s_retireAsk < 500 ) return;
        auto next = s_links;
        next.secret.clear();
        if ( !next.Write() ) { SetMessage(Adv(Locale::ADV_RETURN_ERROR), true); return; }
        s_links = next;
        s_retireAsk = 0;
        s_visitSecret = Meet::Bookmarks::NewSecret();
        Meet::Stop();
        s_visits.clear(); s_meetCode.clear(); s_hostRoom.clear();
        s_meetStarted = false; s_meetState = Meet::Idle; s_messageCopied = false;
        Rebuild(yw);
        SetMessage(Adv(Locale::ADV_MEET_CLOSING), false);
        return;
    }
    case ROW_RETURN_YES:
    case ROW_RETURN_NO:
        if ( dir != 0 ) return;
        if ( r.kind == ROW_RETURN_YES && !s_activateByClick && !s_visitFocus.KeyMayLetIn(r.level) )
        {
            SelectKind(ROW_RETURN_NO);
            return;
        }
        if ( !s_visits.empty() && s_visits.front().id == r.level && SDL_GetTicks() - s_visitChanged >= 500 &&
             Meet::Respond(r.level, r.kind == ROW_RETURN_YES) )
        {
            s_visits.erase(s_visits.begin());
            s_visitChanged = SDL_GetTicks();
            Rebuild(yw);
            if ( s_visits.empty() ) SelectKind(ROW_COPYINVITE);
        }
        return;
    case ROW_JOINMENU:
        if ( !CallsignOk(s_callsign) )
        {
            SelectKind(ROW_CALLSIGN);
            return;
        }
        SetMessage(std::string(), false);
        LanNewVisit();   // lanfind hook: a listed game's address from last time is not kept
        ShowMode(yw, MODE_JOIN);
        OfferInvite(yw);
        return;
    case ROW_MISSION:
    {
        if ( dir == 0 && s_role == ROLE_HOST && s_mode == MODE_LOBBY )
        {
            // the host's lobby: Enter (A, a click) chooses the mission on the shared campaign map, as the map row under
            // More options does; Left / Right still change it here
            Log("mission row: Enter opens the shared campaign map");
            CoopMap::HostOpen(yw);
            return;
        }
        const int n = (int)s_missions.size();
        if ( n == 0 )
            return;
        if ( s_role == ROLE_HOST && s_stage != ST_LOBBY )
        {
            // the agreed mission stays while a start is under way (GO waits): the same rule as the shared map's
            Log(fmt::sprintf("mission change refused: the start of mission %d is under way", CurrentMission()));
            SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
            return;
        }
        if ( s_restartPending )
        {
            // a restart is pinned to the ended mission: the selection cannot change until it started or was given up
            Log(fmt::sprintf("mission change refused: the restart of mission %d is pending", s_restartLevel));
            return;
        }
        s_missionAt = ((s_missionAt + d) % n + n) % n;
        if ( s_stage == ST_LOBBY && s_role == ROLE_HOST )
        {
            HostSetMission(yw, CurrentMission());
            s_lastLevelSeen = CurrentMission();
            if ( s_role == ROLE_NONE )
                return;   // the session could not open again (the page says so)
        }
        Log(fmt::sprintf("mission: %d (%s)", CurrentMission(), yw->GetLevelName(CurrentMission())));
        SetMessage(std::string(), false);
        Rebuild(yw);
        return;
    }
    case ROW_JOINRUN:
        JoinRunNet::SetAllowLate(yw, !JoinRunNet::AllowLate());
        Rebuild(yw);
        return;
    case ROW_LANASK_OUT:   // lanfind hook
    case ROW_LANASK_IN:
        LanAskAnswer(yw, r, dir, s_activateByClick);
        return;
    case ROW_LANSHOW:   // lanfind hook
        if ( dir != 0 && NC_STACK_winp::LastHitWasRepeat() )
            return;   // (a held Left / Right does not flip the option back and forth: one press, one change)
        LanToggleRow(yw);
        Rebuild(yw);
        return;
    case ROW_DIFFICULTY:
        HostDifficulty(yw, dir, dir == 0 ? "the lobby row: Enter" : "the lobby row: Left / Right");
        return;
    case ROW_SCALING:
        HostScaling(yw, dir == 0 ? "the lobby row: Enter" : "the lobby row: Left / Right");
        return;
    case ROW_MORE:
    case ROW_NETWORK:
        s_sub = r.kind == ROW_MORE ? SUB_MORE : SUB_NET;
        Log(fmt::sprintf("page: %s", r.kind == ROW_MORE ? "more options" : "network (advanced)"));
        BuildRows(yw);
        SelectRow(FirstSelectable());
        return;
    case ROW_COPYINVITE:
        s_autoCopy = false;
        CopyInviteMessage("the lobby row");
        return;
    case ROW_PASTEREPLY:
        HostPasteReply(yw, "the lobby row: Enter or a click");
        return;
    case ROW_FEEDBACK:
        ReportBox::Open(yw, "coop");
        return;
    case ROW_HELP:
        Log("how to play together: the site's page");
        yw_OpenHowToPlay();
        return;
    case ROW_JOINMODE:
        if ( s_gp.active )
            return;   // a join that waits for its host keeps its target
        s_joinCode = !s_joinCode;
        InviteSource(FROM_TYPED);   // the other box: no invite's callsign or origin goes with it
        Log(fmt::sprintf("join box: %s", s_joinCode ? "invite code" : "host address"));
        SetMessage(std::string(), false);
        Rebuild(yw);
        return;
    case ROW_INVITE:
        if ( s_role != ROLE_HOST )
            return;
        if ( dir == 0 )
        {
            if ( !VrUi() )
                InviteCopy();
            return;
        }
        if ( VrUi() )
        {
            // A grip changes only the displayed code. Never disable the join key by accident.
            const Invite inv = InviteNow();
            if ( inv.shorter || (inv.v6Available && !inv.has6) )
                InviteShorter(yw);
            return;
        }
        return;   // Left / Right: nothing (the option "Friends outside need the invite code" has its own row: ROW_OUTSIDE)
    case ROW_OUTSIDE:
        if ( s_role != ROLE_HOST )
            return;
        if ( LobbyGuard::RelaxNeedsAsk(s_outsideNeedsCode, !s_outsideNeedsCode) )
            OpenAsk(yw, ASK_RELAX);   // turning it off: asked first, KEEP THE INVITE chosen
        else
        {
            SetOutsideOption(yw, true);
            Rebuild(yw);
        }
        return;
    case ROW_UPNP:
        if ( s_role != ROLE_HOST )
            return;
        if ( !NetHelpGame::Built() )
        {
            UpnpMessage(yw);   // this build has no router helper: what to do instead
            return;
        }
        NetHelpGame::SetOption(!NetHelpGame::Option());
        if ( !SaveUpnpOption(yw) )
            SetMessage(Adv(Locale::ADV_UPNP_SAVE_FAILED), true);   // (the row still changed, for this session; the warning
                                                                  // stays in the row's panel: s_upnpSave)
        else if ( NetHelpGame::Option() )
            UpnpMessage(yw);
        else
            SetMessage(std::string(), false);
        Rebuild(yw);
        return;
    case ROW_STATION:
        HostStation(yw, dir == 0 ? "the lobby row: Enter" : "the lobby row: Left / Right");
        return;
    case ROW_TURNING:
        HostTurning(yw, dir == 0 ? "the lobby row: Enter" : "the lobby row: Left / Right");
        return;
    case ROW_DIAG:
        // written on a worker; the page's message line says where once it is written (Frame)
        if ( CoopDiag::ExportFrozen() == CoopDiag::EXPORT_BUSY )
            SetMessage(Adv(Locale::ADV_DIAG_BUSY), false);   // the earlier write's result stays and is shown when taken
        return;
    case ROW_FF:
        if ( s_role != ROLE_HOST || FixedBySave("direct friendly fire") )
            return;
        if ( s_stage != ST_LOBBY )
        {
            Log("direct friendly fire change refused: a start is under way");
            SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
            return;
        }
        CoopCombat::HostSet(yw, CoopCombat::Shown() == CoopCombat::FF_ON ? CoopCombat::FF_OFF : CoopCombat::FF_ON);
        Rebuild(yw);
        return;
    case ROW_OPEN:
        if ( s_restoreFailed )
        {
            SetMessage(Adv(Locale::ADV_COOP_RESTORE_FAILED), true);
            return;
        }
        if ( !BaseTake(yw, "hosting") )
        {
            SetMessage(Adv(Locale::ADV_SAVEBUSY), true);
            return;
        }
        s_unlocked = CoopManifestNet::OpenCampaigns(yw, yw->_GameShell->UserName);
        if ( StartHosting(yw) )
        {
            UsageStats::CoopHostBegin();   // usage stats (opt-in): one hosted session from here
            SetMessage(std::string(), false);
            ShowMode(yw, MODE_LOBBY);
        }
        else
        {
            ReleaseCallsign(yw->_GameShell);
            BaseDrop();
            Rebuild(yw);
        }
        return;
    case ROW_ME:
    {
        const bool now = g_netShared.myReady;
        if ( !now && s_restoreFailed )
        {
            SetMessage(Adv(Locale::ADV_COOP_RESTORE_FAILED), true);
            return;
        }
        SendReady(yw, !now);
        Rebuild(yw);
        return;
    }
    case ROW_BRIEFING:
        if ( s_stage != ST_LOBBY )
        {
            Log("briefing refused: a start is under way");
            SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
            return;
        }
        if ( s_restartPending )
        {
            Log(fmt::sprintf("briefing refused: the restart of mission %d is pending", s_restartLevel));
            return;
        }
        if ( CoopSaveNet::HostChosen() )
            HostResume(yw, "the lobby row");   // a saved game resumes without a briefing
        else
            HostShowBriefing(yw, true, true);
        return;
    case ROW_SAVE:
        if ( s_role != ROLE_HOST )
            return;
        if ( s_stage != ST_LOBBY || s_restartPending )
        {
            Log("saved games refused: a start is under way");
            SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
            return;
        }
        s_savePage = 0;
        s_saveDelAsk = 0;
        ShowMode(yw, MODE_SAVES);
        SetMessage(Adv(SaveListHint()), false);
        return;
    case ROW_NEXT_PAGE:
        if ( s_mode == MODE_SAVES && s_savePages > 1 )
        {
            s_savePage = (s_savePage + 1) % s_savePages;
            ResetRemoval();
            Rebuild(yw);
        }
        return;
    case ROW_REMOVE:
    {
        const bool arm = !s_remove;
        ResetRemoval();
        s_remove = arm;
        SetMessage(Adv(arm ? Locale::ADV_VR_DELETE_PICK : Locale::ADV_VR_HINT), false);
        Rebuild(yw);
        return;
    }
    case ROW_CONFIRM:
        if ( VrUi() && s_mode == MODE_SAVES && s_remove && s_removeLevel > 0 )
        {
            const int level = s_removeLevel;
            const std::string label = s_removeLabel;
            ResetRemoval();
            // Re-read the list to ensure the selected entry has not disappeared or changed.
            BuildRows(yw);
            for ( const Row &entry : s_rows )
                if ( entry.kind == ROW_SAVEPICK && entry.level == level && entry.left == label )
                {
                    const Row chosen = entry;
                    s_saveDelAsk = level;
                    SaveDeleteKey(yw, chosen, true);
                    return;
                }
            SetMessage(Adv(Locale::ADV_VR_HINT), false);
        }
        return;
    case ROW_SAVEPICK:
    {
        if ( s_role != ROLE_HOST || s_stage != ST_LOBBY || s_restartPending )
            return;
        if ( s_remove && !dir && r.level > 0 )
        {
            s_removeLevel = r.level;
            s_removeLabel = r.left;
            SetMessage(Adv(Locale::ADV_VR_DELETE_CONFIRM), true, r.left);
            Rebuild(yw);
            return;
        }
        if ( dir != 0 )
        {
            ResetRemoval();
            // Left / Right: the list's other page
            if ( s_savePages > 1 )
            {
                s_savePage = ((s_savePage + d) % s_savePages + s_savePages) % s_savePages;
                Log(fmt::sprintf("saved games: page %d of %d", s_savePage + 1, s_savePages));
                Rebuild(yw);
            }
            return;
        }
        std::string why;
        if ( r.level < 0 )
        {
            const bool had = CoopSaveNet::HostChosen();
            CoopSaveNet::HostChoose(yw, -1, &why);
            if ( had )
                HostReadyInvalidate(yw);
            SetMessage(Adv(Locale::ADV_SAVE_CLEARED), false);
            ShowMode(yw, MODE_LOBBY);
            return;
        }
        // its mission must be one the host's campaign offers now (else the campaign has moved on)
        GatherMissions(yw);
        if ( MissionIndex(r.level) < 0 )
        {
            Log(fmt::sprintf("saved game of mission %d refused: that mission is not open in the host's campaign", r.level));
            SetMessage(fmt::sprintf(Adv(Locale::ADV_SAVE_REFUSED), CoopSaveNet::VerdictText(CoopSave::V_PROGRESS)), true);
            Rebuild(yw);
            return;
        }
        const CoopSave::Offer before = CoopSaveNet::HostOffer();
        bool taken = false;
        if ( !CoopSaveNet::HostChoose(yw, r.level, &why, &taken) )
        {
            SetMessage(fmt::sprintf(Adv(Locale::ADV_SAVE_REFUSED), why), true);
            Rebuild(yw);
            return;
        }
        // one change for everybody, in this frame: the mission (when it is another), the save's options and the offer in a new
        // manifest; READY is asked again once (by the mission or friendly fire when they change, else here); choosing the
        // save that is already chosen changes nothing
        if ( CoopSaveNet::HostOffer() == before )
        {
            Log("the saved game chosen is the one already chosen: nothing changes");
            SetMessage(Fill(Locale::ADV_SAVE_CHOSEN, CoopSaveNet::EntryText(yw, r.level, CoopSaveNet::HostChosenHeader().date)), false);
            ShowMode(yw, MODE_LOBBY);
            return;
        }
        const bool otherMission = CurrentMission() != r.level;
        if ( otherMission )
        {
            s_missionAt = MissionIndex(r.level);
            HostSetMission(yw, r.level);
            s_lastLevelSeen = r.level;
            if ( s_role == ROLE_NONE )
                return;
        }
        ManifestFrame(yw, true);   // the offer in a new manifest at once
        if ( !otherMission && !taken )
            HostReadyInvalidate(yw);   // every guest READY again, for the saved game
        SetMessage(Fill(Locale::ADV_SAVE_CHOSEN, CoopSaveNet::EntryText(yw, r.level, CoopSaveNet::HostChosenHeader().date)), false);
        ShowMode(yw, MODE_LOBBY);
        return;
    }
    case ROW_MAP:
        if ( s_role == ROLE_HOST )
            CoopMap::HostOpen(yw);
        else
            CoopMap::GuestShow(yw);
        return;
    case ROW_QUICK:
        s_quick = true;
        Rebuild(yw);
        SelectRow(FirstSelectable());
        return;
    case ROW_PHRASE:
        if ( s_quick && s_stage == ST_LOBBY )
        {
            CoopChat::Quick(yw, r.left);
            ShowMode(yw, MODE_LOBBY);
        }
        return;
    case ROW_CHAT:
        CoopChat::EnterKey(yw);
        return;
    case ROW_REJOIN_STOP:
        if ( dir == 0 )   // (a press; Left / Right never get here: not a value row)
            StopRejoin(yw);
        break;
    case ROW_ASK_SAFE:
    case ROW_ASK_GO:
        // Enter / A reach here only as a fresh press, a click only when it went down and came up on this row; arrows
        // never answer (src/lobby_guard.h AskKey)
        AskAnswer(yw, LobbyGuard::AskKey(r.kind == ROW_ASK_GO, dir, true, false));
        return;
    case ROW_LEAVE:
        OpenAsk(yw, s_role == ROLE_HOST ? ASK_END : ASK_LEAVE);   // (STAY chosen; src/lobby_guard.h)
        return;
    case ROW_GUEST:
        if ( dir == 0 )   // (a press or a click; Left / Right never get here: not a value row)
            OpenRemove(yw, r);
        return;
    case ROW_BACK:
        if ( s_quick )
        {
            ShowMode(yw, MODE_LOBBY);
            return;
        }
        if ( s_sub != SUB_NONE )
        {
            const RowKind from = s_sub == SUB_MORE ? ROW_MORE : ROW_NETWORK;
            s_sub = SUB_NONE;
            BuildRows(yw);
            SelectKind(from);
            return;
        }
        if ( s_gp.active )
        {
            GuestPunchCancel(yw);   // the waiting join stops first (the page stays on Join a mission)
            return;
        }
        if ( s_mode == MODE_SAVES )
        {
            SetMessage(std::string(), false);
            ShowMode(yw, MODE_LOBBY);
        }
        else if ( s_mode == MODE_MENU )
            Close(yw);
        else
        {
            SetMessage(std::string(), false);
            ShowMode(yw, MODE_MENU);
        }
        return;
    default:
        return;
    }
}

// Back, Esc, B and the controller's Start: one step at a time (src/lobby_guard.h Back): the question's safe answer, a
// start or join in progress stops, typing stops, a child page closes; leaving a session is asked first (STAY chosen)
void Back(NC_STACK_ypaworld *yw)
{
    if ( s_nameEdit.active )
    {
        s_nameEdit = {};
        s_editing = false;
        if ( s_msg == Adv(Locale::ADV_FIELD_EMPTY) ) SetMessage({}, false);
        return;
    }
    LobbyGuard::BackFacts f;
    f.asking = s_ask != ASK_NONE;
    f.waiting = (s_role == ROLE_HOST && (s_stage == ST_GO_WAIT || s_stage == ST_BRIEF_PENDING)) || s_gp.active ||
                (s_rejoin && s_mode == MODE_LOBBY);
    // typing: a typed row (Editing), or the chat row chosen with unsent text in it (the system's committed text comes
    // to the chat line whole, past the page's own key path: it is typing all the same)
    const int sel = s_list.selectedEntry;
    const bool chatText = s_mode == MODE_LOBBY && sel >= 0 && sel < (int)s_rows.size() && s_rows[sel].kind == ROW_CHAT &&
                          CoopChat::HasText();
    f.typing = Editing() || chatText;
    f.child = s_sub != SUB_NONE || s_quick || s_mode == MODE_SAVES;
    f.inSession = s_mode == MODE_LOBBY && s_role != ROLE_NONE;
    f.host = s_role == ROLE_HOST;
    switch ( LobbyGuard::Back(f) )
    {
    case LobbyGuard::BACK_ANSWER_SAFE:
        AskAnswer(yw, LobbyGuard::AskKey(false, 0, false, true));
        return;
    case LobbyGuard::BACK_STOP_WAIT:
        // a waiting start is cancelled (the guests' briefings close and they are told, as Back on the shared map); a join
        // waiting for its host stops (the page stays on Join a friend)
        if ( s_rejoin && s_mode == MODE_LOBBY )
            StopRejoin(yw);   // the rejoin stops (Stop's own step)
        else if ( !HostCancelStart(yw) && s_gp.active )
            GuestPunchCancel(yw);
        return;
    case LobbyGuard::BACK_STOP_TYPING:
    {
        const RowKind k = chatText ? ROW_CHAT : s_editKind;
        s_editing = false;
        if ( k == ROW_CHAT )
            CoopChat::Unfocus();
        MoveSelection(1);   // (off the row: a key typed now does not go into it; its text stays)
        Log("Back: typing stopped (the text stays)");
        return;
    }
    case LobbyGuard::BACK_ASK_END:
        OpenAsk(yw, ASK_END);
        return;
    case LobbyGuard::BACK_ASK_LEAVE:
        OpenAsk(yw, ASK_LEAVE);
        return;
    default:
        break;
    }
    // a child page closes, or the page before: the BACK row (a press, not an arrow)
    for ( size_t i = 0; i < s_rows.size(); i++ )
        if ( s_rows[i].kind == ROW_BACK )
        {
            Activate(yw, (int)i, 0);
            return;
        }
}

// the saves list's hint: with Delete when a save of the list can be deleted (the single-player save and None cannot)
int SaveListHint()
{
    if ( VrUi() )
        return Locale::ADV_VR_HINT;
    for ( const Row &r : s_rows )
        if ( r.kind == ROW_SAVEPICK && r.level > 0 )
            return Locale::ADV_SAVE_LIST_HINT_DEL;
    return Locale::ADV_SAVE_LIST_HINT;
}

// Delete (Backspace, the controller's X) on a save of the host's list: the first press asks, a second separate press on
// the same row deletes that one save file (src/coop_save_net.h HostDelete); any other key in between keeps it. Which
// one it is comes from SaveSafety::DeleteKey (a held key's auto-repeat is neither).
void SaveDeleteKey(NC_STACK_ypaworld *yw, const Row &r, bool confirm)
{
    if ( s_role != ROLE_HOST || s_stage != ST_LOBBY || s_restartPending || r.level <= 0 )
        return;
    std::string entry = r.left;
    entry.erase(0, entry.find_first_not_of(' '));
    if ( !confirm || s_saveDelAsk != r.level )
    {
        s_saveDelAsk = r.level;
        Log(fmt::sprintf("saved games: deleting the save of mission %d (%s) asked; a second press deletes it", r.level, entry));
        SetMessage(Fill(Locale::ADV_SAVE_DELETE_ASK, entry), true);
        return;
    }
    s_saveDelAsk = 0;
    const bool wasChosen = CoopSaveNet::HostChosen() && CoopSaveNet::HostChosenLevel() == r.level;
    std::string why;
    if ( !CoopSaveNet::HostDelete(yw, r.level, &why) )
    {
        SetMessage(why, true);
        Rebuild(yw);
        return;
    }
    Log(fmt::sprintf("saved games: the save of mission %d (%s) deleted", r.level, entry));
    if ( wasChosen )
        HostReadyInvalidate(yw);   // the chosen save is gone: a new start, as when None is chosen
    const int at = s_list.selectedEntry;
    Rebuild(yw);
    // the row above when the deleted one leaves a gap (the last of its page)
    if ( s_list.selectedEntry != at && at - 1 >= 0 && at - 1 < (int)s_rows.size() && Selectable(s_rows[at - 1]) )
        SelectRow(at - 1);
    SetMessage(Fill(Locale::ADV_SAVE_DELETED, entry), false);
}

// this frame's typed character and every one still queued behind it (src/winp.h TakeChar), in typing order; a Backspace
// in the same frame comes after them (a slow frame with "A" then Backspace: the A is typed and taken back, and no
// character before it is lost)
std::string TypedRun(int first, bool backspace = false)
{
    std::string run;
    if ( first )
        run += (char)first;
    while ( const int c = NC_STACK_winp::TakeChar() )
        run += (char)c;
    if ( backspace )
        run += '\b';
    return run;
}

void ClearInput(TInputState *inpt)
{
    inpt->KbdLastHit = Input::KC_NONE;
    inpt->KbdLastDown = Input::KC_NONE;
    inpt->HotKeyID = -1;
    inpt->chr = 0;
    inpt->Buttons = Common::BitMan<32>();
    inpt->Sliders.fill(0.0);
    const Common::Point pos = inpt->ClickInf.move.ScreenPos;
    inpt->ClickInf = TClickBoxInf();
    inpt->ClickInf.move.ScreenPos = pos;
}

// ---- the VR keypad (src/coop_keypad.h): opened by a click on the callsign or the join box, it takes the page's rows
// until DONE (the text goes to the field; the join box's DONE connects, as Connect) or CANCEL (the field as it was)
const char *FieldName(CoopKeypad::Field f)
{
    if ( f == CoopKeypad::F_REPLY )
        return "reply code";
    return f == CoopKeypad::F_CALLSIGN ? "callsign" : f == CoopKeypad::F_CODE ? "invite code" : "host address";
}

void OpenKeypad(int row)
{
    const Row &r = s_rows[row];
    if ( r.kind == ROW_PUNCH )
    {
        s_padReturnRow = row;
        CoopKeypad::Open(&s_pad, CoopKeypad::F_REPLY, std::string());
        s_fresh.Changed(s_pageFrame);
        Log("keypad: opened for the reply code");
        return;
    }
    const CoopKeypad::Field f = r.kind == ROW_CALLSIGN ? CoopKeypad::F_CALLSIGN : s_joinCode ? CoopKeypad::F_CODE : CoopKeypad::F_ADDRESS;
    CoopKeypad::Open(&s_pad, f, f == CoopKeypad::F_CALLSIGN ? s_callsign : s_joinCode ? s_codeText : s_address);
    s_fresh.Changed(s_pageFrame);
    s_padReturnRow = row;
    Log(fmt::sprintf("keypad: opened for the %s (%d characters)", FieldName(f), (int)s_pad.text.size()));
}

// the screen rectangle of a list row (its click box)
bool RowRect(int row, int *x, int *y, int *w, int *h)
{
    if ( row < 0 || row >= kRows || (size_t)(8 + row) >= s_list.buttons.size() )
        return false;
    const ButtonBox &b = s_list.buttons[8 + row];
    *x = s_list.x + b.x;
    *y = s_list.y + b.y;
    *w = b.w;
    *h = b.h;
    return b.w > 0 && b.h > 0;
}

// the list row under a screen point (-1: none)
int RowAt(const Common::Point &p)
{
    for ( int i = 0; i < kRows; i++ )
    {
        int x, y, w, h;
        if ( RowRect(i, &x, &y, &w, &h) && p.x >= x && p.x < x + w && p.y >= y && p.y < y + h )
            return i;
    }
    return -1;
}

// the keys' area of a row: inside the row's frame (as DrawRow lays its text out)
void KeyArea(NC_STACK_ypaworld *yw, int row, int *left, int *width)
{
    int x, y, w, h;
    if ( !RowRect(row, &x, &y, &w, &h) )
    {
        *left = s_list.x;
        *width = s_list.entryWidth;
        return;
    }
    *left = x + yw->_fontBorderW;
    *width = s_list.entryWidth - 2 * yw->_fontBorderW + 1;
}

// the key under a screen point (K_NONE: none)
CoopKeypad::Cell KeyUnder(NC_STACK_ypaworld *yw, const Common::Point &p, int *keyRow = nullptr, int *col = nullptr)
{
    const int row = RowAt(p);
    const int kr = CoopKeypad::KeyRowOf(row, kPadFirstRow);
    int left = 0, width = 0;
    KeyArea(yw, row, &left, &width);
    const int c = kr < 0 ? -1 : CoopKeypad::ColumnAt(p.x, left, width);
    if ( keyRow )
        *keyRow = kr;
    if ( col )
        *col = c;
    return CoopKeypad::At(kr, c);
}

void Activate(NC_STACK_ypaworld *yw, int row, int dir);

// DONE or CANCEL: the field takes the text (DONE) or stays as it was; the join box's DONE connects
void KeypadClosed(NC_STACK_ypaworld *yw, bool done)
{
    const CoopKeypad::Field f = s_pad.field;
    const std::string t = CoopKeypad::Result(s_pad);
    s_pad.open = false;
    bool connect = false;
    if ( !done )
        Log(fmt::sprintf("keypad: cancelled (the %s as it was)", FieldName(f)));
    else if ( f == CoopKeypad::F_REPLY )
    {
        if ( s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_punchOn && !t.empty() )
            PunchTake(yw, t);
    }
    else if ( f == CoopKeypad::F_CALLSIGN )
    {
        if ( CallsignOk(t) )
        {
            RememberName(yw, t);
            Log(fmt::sprintf("keypad: done: callsign of %d characters", (int)t.size()));
        }
        else
            Log("keypad: done with an empty callsign: the callsign as it was");
    }
    else
    {
        // (no character of a code is logged: an internet code holds the host's join key)
        if ( f == CoopKeypad::F_CODE )
        {
            static const char *checks[] = {"empty", "still typing", "looks right", "a newer kind", "check it for a typo"};
            if ( t != s_codeText )
                InviteSource(FROM_TYPED);
            s_codeText = t;
            s_joinCode = true;
            Log(fmt::sprintf("keypad: done: invite code of %d symbols (%s)", (int)s_pad.text.size(), checks[CoopKeypad::CodeCheck(s_pad.text)]));
        }
        else
        {
            if ( t != s_address || s_joinCode || s_inviteFrom == FROM_LIST )
                InviteSource(FROM_TYPED);   // (the keypad used on the box: the player's own text, even unchanged)
            s_address = t;
            s_joinCode = false;
            Log(fmt::sprintf("keypad: done: host address of %d characters", (int)t.size()));
        }
        connect = !t.empty();
    }
    SetMessage(std::string(), false);
    Rebuild(yw);
    SelectRow(s_padReturnRow);
    if ( connect )
        for ( size_t i = 0; i < s_rows.size(); i++ )
            if ( s_rows[i].kind == ROW_CONNECT )
            {
                SelectRow((int)i);
                Activate(yw, (int)i, 0);   // DONE joins, as Connect does
                break;
            }
}

// the page's input while the keypad is open: a click types the key under the pointer, a right click (grip, B) takes a
// character back, Menu (Esc) cancels; a keyboard's keys work too (Enter = DONE, Backspace = BACK)
void KeypadHandle(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    const uint32_t presses = NC_STACK_winp::TakePadPresses();
    NC_STACK_winp::TakePasteChord();   // (taken: no paste on the keypad)
    const int key = inpt->KbdLastHit;
    s_pointer = inpt->ClickInf.move.ScreenPos;
    CoopKeypad::Outcome o = CoopKeypad::O_NONE;
    CoopKeypad::Cell pressed;
    auto press = [&](CoopKeypad::Key k) {
        pressed = CoopKeypad::Cell();
        pressed.key = k;
        o = CoopKeypad::Press(&s_pad, pressed);
    };
    if ( key == Input::KC_ESCAPE || (presses & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START))) )
        press(CoopKeypad::K_CANCEL);
    else if ( key == Input::KC_RETURN || key == Input::KC_NUMENTER )
    {
        if ( s_fresh.Takes(s_pageFrame, NC_STACK_winp::LastHitWasRepeat()) )
            press(CoopKeypad::K_DONE);   // (a held Enter's repeats, or one held when the keypad opened, do not close it)
    }
    else if ( key == Input::KC_BACKSPACE || (inpt->ClickInf.flag & TClickBoxInf::FLAG_RM_DOWN) )
        press(CoopKeypad::K_BACK);
    else if ( inpt->chr )
    {
        pressed.key = CoopKeypad::K_CHAR;
        for ( char c : TypedRun(inpt->chr) )
            o = CoopKeypad::Typed(&s_pad, c);
    }
    else
    {
        inpt->KbdLastHit = Input::KC_NONE;
        s_list.InputHandle(yw, inpt);
        if ( s_list.listFlags & GuiList::GLIST_FLAG_SEL_DONE )
        {
            s_list.listFlags &= ~GuiList::GLIST_FLAG_SEL_DONE;
            // Key coordinates reveal the typed text just as surely as its characters.
            o = CoopKeypad::Press(&s_pad, KeyUnder(yw, s_pointer));
        }
    }
    if ( o != CoopKeypad::O_NONE && yw->_GameShell )
        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    if ( o == CoopKeypad::O_DONE || o == CoopKeypad::O_CANCEL )
        KeypadClosed(yw, o == CoopKeypad::O_DONE);
    if ( s_open )
    {
        s_list.firstShownEntries = 0;
        s_list.Formate(yw);
    }
    ClearInput(inpt);
}

// the host's Network page's option rows (they share one value column: see the page's drawing)
bool NetRow(RowKind k)
{
    return s_sub == SUB_NET && (k == ROW_UPNP || k == ROW_PUNCH || k == ROW_INVITE || k == ROW_OUTSIDE || k == ROW_REACH);
}

void DrawRow(NC_STACK_ypaworld *yw, CmdStream *c, int width, const std::string &left, const std::string &right, bool sel,
             bool dim = false, float split = kSplit)
{
    FontUA::ColumnItem col[2];
    const int w = width - 2 * yw->_fontBorderW + 1;
    const int lw = right.empty() ? w : (int)(w * split);
    const uint8_t pre = sel ? 98 : 102, post = sel ? 100 : 102, font = sel ? 9 : 0, space = sel ? 99 : 102;

    col[0].txt = left.empty() ? std::string(" ") : left;
    col[0].width = lw;
    col[0].fontID = font;
    col[0].spaceChar = space;
    col[0].prefixChar = pre;
    col[0].postfixChar = right.empty() ? post : 0;
    col[0].flags = 37;

    col[1].txt = right;
    col[1].width = w - lw;
    col[1].fontID = font;
    col[1].spaceChar = space;
    col[1].prefixChar = 0;
    col[1].postfixChar = post;
    col[1].flags = 38;

    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '{');
    const SDL_Color &clr = dim ? yw->_iniColors[60] : (sel ? yw->_iniColors[62] : yw->_iniColors[61]);
    FontUA::set_txtColor(c, clr.r, clr.g, clr.b);
    FontUA::FormateColumnItem(yw, c, right.empty() ? 1 : 2, col);
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '}');
    FontUA::next_line(c);
}

void Box(NC_STACK_ypaworld *yw, int top, const std::string *texts, const int *colour, int n, int pad)
{
    CmdStream &box = s_box;
    box.clear();
    const int bw = s_list.w;
    FontUA::reset_tileset(&box, 0);
    FontUA::set_center_xpos(&box, s_list.x - yw->_screenSize.x / 2);
    FontUA::set_center_ypos(&box, top - yw->_screenSize.y / 2);
    FontUA::set_yheight(&box, s_list.upperVborder);
    FontUA::store_s8(&box, 'u');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'v');
    FontUA::store_s8(&box, 'w');
    FontUA::next_line(&box);
    static const std::string kBlank(" ");
    for ( int i = 0; i < n; i++ )
    {
        if ( colour[i] == 2 )
            DrawRow(yw, &box, bw, texts[i], std::string(), true);
        else
            DrawRow(yw, &box, bw, texts[i], std::string(), false, colour[i] == 1);
    }
    for ( int i = 0; i < pad; i++ )
        DrawRow(yw, &box, bw, kBlank, std::string(), false);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_yoff(&box, yw->_guiTiles[0]->h - s_list.lowerVborder);
    FontUA::store_s8(&box, 'x');
    FontUA::op17(&box, bw - yw->_fontBorderW);
    FontUA::store_s8(&box, 'y');
    FontUA::store_s8(&box, 'z');
    FontUA::set_end(&box);
    GFX::Engine.ProcessDrawSeq(box);
}

// the hint line under the list: how to use this part of the page, or what the lobby waits for
std::string Hint(NC_STACK_ypaworld *yw)
{
    if ( s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() )
    {
        const auto kind = s_rows[s_list.selectedEntry].kind;
        if ( !VrUi() && kind == ROW_CALLSIGN )
            return Adv(s_nameEdit.active ? Locale::ADV_FIELD_EDIT : Locale::ADV_FIELD_CHOOSE);
        if ( !VrUi() && kind == ROW_CHAT ) return Adv(Locale::ADV_FIELD_CHAT);
        if ( kind == ROW_RETURN_SAVE ) return Adv(Locale::ADV_RETURN_SAVE_TIP);
        if ( kind == ROW_RETURN_PLAY || kind == ROW_RETURN_FORGET ) return Adv(Locale::ADV_RETURN_TIP);
        if ( kind == ROW_CONNECT && s_joinCode && !s_joinFailed )
        {
            if ( s_gp.active ) return " ";
            if ( !Meet::Room(s_codeText).empty() )
                return Adv(s_links.Find(s_codeText) >= 0 ? Locale::ADV_RETURN_TIP : Locale::ADV_RETURN_SAVE_TIP);
            if ( s_invitePasted || !Meet::Code(s_codeText).empty() ) return Adv(Locale::ADV_RETURN_CONNECT_TIP);
        }
        if ( kind == ROW_RETURN_COPY ) return Adv(Locale::ADV_RETURN_HOST_TIP);
        if ( kind == ROW_COPYINVITE && !s_meetCode.empty() ) return Adv(Locale::ADV_MEET_HINT);
        if ( kind == ROW_RETURN_YES || kind == ROW_RETURN_NO ) return Adv(Locale::ADV_RETURN_CAUTION);
    }
    // VR: the laser's way of using the page (the lobby's own lines below stay as they are)
    if ( VrUi() && s_pad.open )
        return Adv(Locale::ADV_VR_PAD_HINT);
    {
        std::string lan;
        if ( LanHint(yw, &lan) )   // lanfind hook: a game's row, the host's option row, the option Off while alone
            return lan;
    }
    // the reply step: the status line says it all (the numbered steps); the invite's hint would point elsewhere
    if ( !VrUi() && s_mode == MODE_JOIN && s_gp.active && !s_gp.code.empty() )
        return std::string(" ");
    if ( VrUi() && s_mode == MODE_JOIN && !s_joinCode && JoinTarget::CodeLike(s_address) )
        return Adv(Locale::ADV_INVITE_LOOKS_LIKE);
    if ( VrUi() && s_mode == MODE_JOIN )
        return Adv(Locale::ADV_VR_HINT_JOIN);
    if ( VrUi() && (s_mode == MODE_MENU || s_mode == MODE_SAVES) )
        return Adv(Locale::ADV_VR_HINT);
    if ( s_mode == MODE_MENU && !VrUi() && s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() &&
         s_rows[s_list.selectedEntry].kind == ROW_HOSTMENU )
        return Adv(Locale::ADV_ST_INVITE_HINT);
    if ( s_sub == SUB_NET && (s_mode == MODE_JOIN || s_list.selectedEntry < 0 || s_list.selectedEntry >= (int)s_rows.size() ||
                              s_rows[s_list.selectedEntry].kind == ROW_BACK) )
        return Adv(s_mode == MODE_LOBBY && s_role == ROLE_HOST ? Locale::ADV_ST_NET_HINT_HOST : Locale::ADV_ST_NET_HINT);
    switch ( s_mode )
    {
    case MODE_HOST: return Adv(Locale::ADV_COOP_HINT_HOST);
    case MODE_JOIN:
        if ( s_joinCode )
            return Adv(Locale::ADV_INVITE_HINT_JOIN);
        // the address box as before; a text that reads as an invite code gets a pointer to the code mode (Enter reads it
        // as a code in either mode: JoinGate)
        if ( JoinTarget::CodeLike(s_address) )
            return Adv(Locale::ADV_INVITE_LOOKS_LIKE);
        return fmt::sprintf(Adv(Locale::ADV_COOP_HINT_JOIN), (int)NetPort());
    case MODE_LOBBY:
        // a question: its tip is under its answers (AskRows), wrapped over two rows
        if ( s_ask != ASK_NONE )
            return std::string(" ");
        if ( s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() && s_rows[s_list.selectedEntry].kind == ROW_GUEST &&
             NetSeats::Valid(s_rows[s_list.selectedEntry].level) )
            return Fill(Locale::ADV_RM_ROW_TIP, g_netShared.table.slots[s_rows[s_list.selectedEntry].level].name);
        // Start waits and nobody is ready ("Continue without" is not offered then): the way out is a friend's row
        if ( s_readyWait.armed && s_role == ROLE_HOST && s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() &&
             s_rows[s_list.selectedEntry].kind == ROW_BRIEFING && !GuardGuests().empty() && LobbyGuard::ReadyCount(GuardGuests()) == 0 )
            return Adv(Locale::ADV_RM_WAIT_TIP);
        if ( s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() && s_rows[s_list.selectedEntry].kind == ROW_OUTSIDE )
            return Adv(Locale::ADV_LG_OUTSIDE_TIP);
        if ( s_rejoin )
            return Adv(Locale::ADV_RJ_TIP);
        if ( s_readyWait.armed && s_role == ROLE_HOST && s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() &&
             s_rows[s_list.selectedEntry].kind == ROW_BRIEFING && LobbyGuard::ReadyCount(GuardGuests()) > 0 )
            return Adv(Locale::ADV_LG_WAIT_HINT);
        if ( !VrUi() && s_list.selectedEntry == 0 && !s_rows.empty() && s_rows.front().kind == ROW_BRIEFING &&
             !CoopSaveNet::HostChosen() && !GuardGuests().empty() )
            return Adv(Locale::ADV_LG_START_HINT);
        // the friendly-fire row selected: what it does (the rule's whole scope)
        if ( s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() && s_rows[s_list.selectedEntry].kind == ROW_FF )
            return Adv(Locale::ADV_FF_TIP);
        // the station's movement row selected: what the two do
        if ( s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() && s_rows[s_list.selectedEntry].kind == ROW_STATION )
            return Adv(Locale::ADV_STN_TIP);
        if ( s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() && s_rows[s_list.selectedEntry].kind == ROW_TURNING )
            return Adv(Locale::ADV_TURN_TIP);
        if ( s_role == ROLE_HOST )
        {
            // the main page: who can come in, once the automatic network set-up is done (what the lobby waits for is on the
            // status line)
            const NetPunch::Reach reach = HostReach(yw);
            if ( s_sub == SUB_NONE && reach != NetPunch::REACH_CHECKING )
            {
                // friends at home are called ready only when the invite reaches them: a home code, or an internet code
                // that holds the home-network address too
                if ( !s_meetCode.empty() ) return Adv(Locale::ADV_MEET_HINT);
                const Invite inv = InviteNow();
                if ( !inv.internet && !inv.code.empty() ) return Adv(Locale::ADV_LOCAL_INVITE);
                return Said(CoopStatus::NetSummary(reach == NetPunch::REACH_ROUTER ? CoopStatus::NR_DIRECT
                                                   : reach == NetPunch::REACH_CODES ? CoopStatus::NR_REPLY : CoopStatus::NR_HOME,
                                                   !inv.code.empty() && (!inv.internet || inv.home != 0 || inv.has6)));
            }
            return Adv(Locale::ADV_SKIRMISH_HINT);
        }
        return s_hostName.empty() ? Adv(Locale::ADV_ST_GUEST_HINT_ANY) : Fill(Locale::ADV_ST_GUEST_HINT, s_hostName);
    default:
        return Adv(Locale::ADV_SKIRMISH_HINT);
    }
}

std::string ResultLine()
{
    if ( !s_cancelMsg.empty() )
        return s_cancelMsg;   // the start was cancelled (src/yw_net.cpp, the load barrier)
    if ( s_outcome == OUT_WON )
        return Fill(Locale::ADV_COOP_RESULT_WON, s_role == ROLE_HOST || s_hostName.empty() ? s_callsign : s_hostName);
    if ( s_outcome == OUT_LOST || s_outcome == OUT_LEFT || s_outcome == OUT_HOST_ENDED )
        return Adv(Locale::ADV_COOP_RESULT_NONE);
    if ( s_outcome == OUT_RESTART )
        return Adv(Locale::ADV_FLOW_RESULT_RESTART);
    if ( s_outcome == OUT_RETURNED )
        return Adv(Locale::ADV_FLOW_END_RETURN);
    return std::string();
}

// an error takes the status line (its advice stays under the list)
bool MsgUp()
{
    return s_msgError && !s_msg.empty();
}

// what the page knows now (src/coop_status.h): the status line and the step strip (src/coop_steps.h) follow it
CoopStatus::Facts PageFacts(NC_STACK_ypaworld *yw)
{
    CoopStatus::Facts f;
    f.vr = VrUi();
    f.asking = s_mode == MODE_LOBBY && (s_ask != ASK_NONE || (!s_visits.empty() && !s_askShown));
    f.retryHelps = !s_joinFailed || s_retryHelps;
    // (after a problem, Connect or Try again is the row chosen when the box holds something and a retry can work)
    f.tryAgain = s_mode == MODE_JOIN && (!s_joinFailed || s_retryHelps) && !(s_joinCode ? s_codeText : s_address).empty();
    switch ( s_mode )
    {
    case MODE_MENU: f.page = CoopStatus::P_MENU; break;
    case MODE_HOST: f.page = CoopStatus::P_HOST; break;
    case MODE_JOIN: f.page = CoopStatus::P_JOIN; break;
    case MODE_SAVES: f.page = CoopStatus::P_SAVES; break;
    default: f.page = CoopStatus::P_LOBBY; break;
    }
    if ( s_mode == MODE_JOIN && s_gp.active )
        f.lookingSecs = (int)((SDL_GetTicks() - s_gp.startedAt) / 1000);
    if ( s_mode == MODE_JOIN && s_gp.active && !s_gp.code.empty() && !VrUi() )
    {
        // the reply step: the numbered steps, then what is left to do once the reply is copied, then that it came
        const uint32_t gone = SDL_GetTicks() - s_gp.startedAt;
        f.replyLeft = gone >= NetPunch::kGuestWaitMs ? 0 : (int)((NetPunch::kGuestWaitMs - gone + 999) / 1000);
        f.replyCopied = s_gp.copyOk;   // copied, never "sent": this computer cannot know that
        f.replyCame = s_gp.seenPunches != 0;
    }
    if ( s_mode == MODE_JOIN && s_gp.active && s_gp.sameHome && s_gp.home )
    {
        const uint32_t since = SDL_GetTicks() - s_gp.homeAt;
        f.homeSecs = (int)(since / 1000);
        f.homeSlow = HomeJoin::StageAt(since) != HomeJoin::LOOKING;
        f.homeOffline = s_gp.offline;
    }
    f.host = s_role == ROLE_HOST;
    f.guest = s_role == ROLE_GUEST;
    f.hostName = s_mode == MODE_JOIN || s_hostName.empty() ? s_inviteName : s_hostName;
    f.invitePasted = s_invitePasted && s_mode == MODE_JOIN;
    f.hostEnded = s_hostEnded && s_mode == MODE_JOIN;
    f.endedBy = s_endedBy;
    f.inviteCopied = s_messageCopied && f.host;
    f.rejoining = s_rejoin;
    if ( s_rejoin )
    {
        const LobbyGuard::RejoinView v = LobbyGuard::Rejoin(s_rejoinTries, kRejoinTries, s_rejoinAt, SDL_GetTicks());
        f.rejoinAttempt = v.attempt;
        f.rejoinOf = v.of;
    }
    f.backFromMission = s_backFromMission && s_mode == MODE_LOBBY;
    if ( f.backFromMission && f.host && CurrentMission() > 0 )
        f.nextMission = yw->GetLevelName(CurrentMission());
    if ( f.guest )
    {
        f.myReady = g_netShared.myReady;
        const int me = NetSeats::SeatOfWire(g_netShared.mySeat);
        f.joining = g_netShared.rosterSeen && me > 0 && me < NetSeats::kSeats && g_netShared.table.slots[me].state == NetSeats::JOINING;
    }
    if ( f.host && s_mode == MODE_LOBBY )
    {
        const uint32_t secs = (SDL_GetTicks() - s_hostedAt) / 1000;
        if ( HostReach(yw) == NetPunch::REACH_CHECKING && secs < 30 )
            f.netCheckingSecs = (int)secs;
        f.players = yw->_netDriver->GetPlayerCount();
        f.homeOnly = f.inviteCopied && s_copiedHomeOnly && !f.vr;
        if ( s_sub == SUB_NONE )
            f.hostPrompt = (int)ReplyStep::HostPrompt((s_meetCode.empty() || s_clipReply) && HostReach(yw) == NetPunch::REACH_CODES, f.players < NetSeats::kSeats, f.players < 2,
                                                      SDL_GetTicks() - s_hostedAt, s_clipReply);
        for ( int st = 1; st < NetSeats::kSeats && f.returningName.empty(); st++ )
            if ( CoopFlowNet::SeatWasInEnd(st) && !CoopFlowNet::SeatReturned(st) )
                f.returningName = g_netShared.table.slots[st].name;
        for ( const GuestNow &g : Guests() )
        {
            if ( g.joining && f.joiningName.empty() )
                f.joiningName = g.name;
            else if ( !g.ready && f.notReadyName.empty() )
                f.notReadyName = g.name;
        }
    }
    LanFacts(&f);   // lanfind hook: the home network's list (the step strip's first step)
    // Only presentation changes as they type. Never query the helper or change how a guest was invited.
    if ( f.page == CoopStatus::P_JOIN && !f.homeListJoin && f.homeGames == 0 && !s_gp.active )
    {
        f.manualAddress = !s_joinCode;
        if ( s_joinCode && !s_codeText.empty() )
        {
            const JoinTarget::Result target = JoinTarget::Resolve(true, s_codeText, NetPort());
            f.homeOnly = target.homeOnly;
            f.typedInvite = !f.invitePasted && (JoinTarget::Connects(target) || (Meet::Enabled() && !Meet::Code(s_codeText).empty()));
        }
    }
    return f;
}

// usage stats (opt-in): the host's settled reach and its seated guests, each lobby frame from Frame (not from the drawing:
// a notice or another page over the status line must not hide a guest who came and left, or delay one's arrival)
void HostStatsFrame(NC_STACK_ypaworld *yw)
{
    int seated = 0;
    for ( const GuestNow &g : Guests() )
        seated += g.joining ? 0 : 1;
    CoopStats::HostFrame(HostReach(yw), NetHelpGame::Option(), s_punchOn, s_stunVerdict == ZNDNet::Stun::Probe::NONE, seated);
}

// the line under the page's title: what is happening now and what to do next (src/coop_status.h)
std::string StatusLine(NC_STACK_ypaworld *yw, bool *error)
{
    *error = MsgUp();
    if ( *error )
        return s_msg;
    if ( s_ask != ASK_NONE && s_mode == MODE_LOBBY )
        return std::string();   // a question: only its own words (no note, no next step)
    if ( s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_sub == SUB_NONE && !s_visits.empty() && !s_askShown )
        return Adv(Locale::ADV_RETURN_KNOCK);
    if ( s_mode == MODE_JOIN && !Meet::Room(s_codeText).empty() && s_joinCode && !s_joinFailed &&
         (!s_gp.active || s_gp.resolving) )
        return Adv(s_gp.active ? (s_visiting ? Locale::ADV_RETURN_WAIT : Locale::ADV_MEET_CONNECT) : Locale::ADV_RETURN_READY);
    if ( !s_statusNote.empty() && (uint32_t)(SDL_GetTicks() - s_statusNoteAt) < s_statusNoteMs && s_mode == MODE_LOBBY )
    {
        *error = s_statusNoteErr;
        return s_statusNote;
    }
    if ( s_mode == MODE_JOIN && s_gp.active && !s_gp.shortCode.empty() && (s_gp.resolving || (s_gp.posted && !s_gp.sameHome && s_gp.code.empty())) )
        return Adv(s_gp.resolving ? Locale::ADV_MEET_LOOKUP : Locale::ADV_MEET_CONNECT);
    if ( s_role == ROLE_HOST && s_mode == MODE_LOBBY && s_sub == SUB_NONE && !s_askShown && !s_clipReply && !s_backFromMission &&
         yw->_netDriver->GetPlayerCount() < 2 )
    {
        if ( Meet::CloseUnconfirmed() ) return Adv(Locale::ADV_MEET_CLOSING);
        if ( s_meetState == Meet::Asking ) return Adv(Locale::ADV_MEET_OPENING);
        if ( s_meetState == Meet::Open && (s_keep.unconfirmed || s_meetInvite != InviteNow().code) )
            return Adv(Locale::ADV_COPY_CHECKING);
        if ( s_meetState == Meet::Open )
            return Adv(s_messageCopied ? Locale::ADV_MEET_COPIED : Locale::ADV_MEET_READY);
        if ( s_meetStarted && InviteNow().internet && !InviteNow().code.empty() ) return Adv(Locale::ADV_MEET_LONG);
    }
    CoopStatus::Facts f = PageFacts(yw);
    std::string line = Said(CoopStatus::Pick(f));
    if ( s_mode == MODE_JOIN )
        LanStatus(f, &line);   // lanfind hook: a game listed on the home network is the first way in
    LanAskingLine(yw, &line);   // lanfind hook: a join waiting for the host's player to let this computer in
    // the status line is one row and loses its end when wider than the box: a long mission name (or a long
    // translation) gives the line without the name (the mission row under it names the mission)
    if ( !f.nextMission.empty() && !line.empty() )
    {
        const int w = GFX::Engine.TextWidth(line);
        const int width = w >= 0 ? w : yw->_guiTiles[0]->GetWidth(line);
        if ( width > s_list.w - 4 * yw->_fontBorderW )
        {
            f.nextMission.clear();
            line = Said(CoopStatus::Pick(f));
        }
    }
    return line;
}

void OpenPanelLobby(NC_STACK_ypaworld *yw)
{
    if ( !Create(yw) )
        return;
    ShowMode(yw, MODE_LOBBY);
}

void OpenPanelMenu(NC_STACK_ypaworld *yw)
{
    if ( !Create(yw) )
        return;
    ShowMode(yw, MODE_MENU);
}

const char *OutcomeName(Outcome o)
{
    switch ( o )
    {
    case OUT_WON: return "won";
    case OUT_LOST: return "lost";
    case OUT_LEFT: return "left";
    case OUT_HOST_LEFT: return "the host left";
    case OUT_HOST_ENDED: return "ended by the host";
    case OUT_RESTART: return "restart";
    case OUT_RETURNED: return "return to the lobby";
    default: return "none";
    }
}

// "Join a friend" opened (src/join_offer.h): a pending join link's code, else an invite the player copied before, put in
// the box as a paste would (the status line: "Invite from NAME found. Press Enter or A to join."). The clipboard is
// read here only, once per opening, and only where that shows the player nothing (src/clip_quiet.h); its text is never
// logged or kept, and anything but one valid invite leaves the page as it was, without a word
void OfferInvite(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_NONE || s_mode != MODE_JOIN || s_gp.active )
        return;
    const bool boxTyped = LanBoxTyped();   // lanfind hook: typed by the player (not an address the home list put there)
    bool quiet = ClipQuiet::Allowed();
    const char *why = ClipQuiet::Why();
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_CLIP_QUIET=0 = the system would ask before a read (macOS 15.4 and later): nothing is read
    if ( const char *q = getenv("UA_TEST_CLIP_QUIET") )
        if ( q[0] == '0' )
        {
            quiet = false;
            why = "test: the system would ask the player first";
        }
#endif
    switch ( JoinOffer::Pick(JoinLink::Pending(), boxTyped, quiet) )
    {
    case JoinOffer::SRC_LINK:
        DropOffer("a join link's invite replaces it");
        s_joinCode = true;
        s_codeText = JoinLink::Take();
        InviteSource(FROM_LINK);
        s_fresh.Changed(s_pageFrame);   // a held Enter / A does not take it
        s_joinFailed = false;
        SetMessage(std::string(), false);
        Log("join page: the invite from a join link waits for Enter");
        break;
    case JoinOffer::SRC_CLIPBOARD:
    {
        char *clip = SDL_HasClipboardText() ? SDL_GetClipboardText() : nullptr;
        InviteMessage::Result m;
        if ( clip )
        {
            m = InviteMessage::Find(clip);
            SDL_free(clip);
        }
        DropOffer("the page looks at the clipboard again");
        if ( JoinOffer::Take(m) && !s_deadInvite.empty() && m.code.substr(0, kCodeMax) == s_deadInvite )
        {
            Log("join page: the invite on the clipboard is the ended game's: not offered");
            Rebuild(yw);
            return;
        }
        if ( !JoinOffer::Take(m) )
        {
            Log("join page: no invite on the clipboard (nothing offered)");
            Rebuild(yw);
            return;
        }
        s_joinCode = true;
        s_codeText = m.code.substr(0, kCodeMax);
        InviteSource(FROM_OFFER, m.name);
        s_fresh.Changed(s_pageFrame);   // a held Enter / A does not take it
        s_joinFailed = false;
        SetMessage(std::string(), false);
        Log(fmt::sprintf("join page: an invite on the clipboard is offered (%s); Enter joins",
                         m.name.empty() ? "no callsign" : "with the host's callsign"));
        break;
    }
    case JoinOffer::SRC_NONE:
        Log(boxTyped ? "join page: the box keeps what was typed (the clipboard is not read)"
                     : fmt::sprintf("join page: the clipboard is not read (%s)", why));
        return;
    }
    Rebuild(yw);
    s_editing = false;
    ChooseRow(ROW_CONNECT, "an invite offered");   // the box is filled: Connect is the row to press
}
} // namespace

// A versus lobby borrows the socket discovery and short-code worker only.
// It keeps the ordinary join identity, player slots and match handshake.
namespace Versus
{
namespace
{
enum Phase { Off, Hosting, Editing, Discovering, LookingUp, Connecting };
struct Session
{
    Phase phase = Off;
    uint64_t key = 0;
    std::string code, signature;
    int message = 0;
    bool probing = false, checked = false, copied = false;
    uint32_t checkedAt = 0, retryAt = 0;
    Meet::Address outside;
    bool retry = false;
};
Session session;

void ResetDiscovery()
{
    StunReset();
    s_keep = NetPunch::Keeper();
}

Meet::Address Outside(NC_STACK_ypaworld *yw, bool host)
{
    Meet::Address a;
    if ( s_stunGood.ok && ReplyCode::OutsideAddress(s_stunGood.ip, s_stunGood.port, PunchLoopbackOk()) )
    {
        a.ip = s_stunGood.ip;
        a.port = s_stunGood.port;
        if ( host )
        {
            a.home = HomeAddressNow();
            a.homePort = NetPort();
        }
    }
    ZNDNet::NetAddr six;
    if ( host ) HostIPv6(&six);
    else six = yw->_netDriver->Reply6();
    if ( ReplyCode::Outside6(six, PunchLoopbackOk()) ) a.six = six;
    return a;
}

void HostFrame(NC_STACK_ypaworld *yw)
{
    auto driver = yw->_netDriver;
    auto u = yw->_GameShell;
    if ( u->netSelMode != UserData::NETSCREEN_INSESSION ) return;
    const int seats = std::max(2, std::min(4, (int)yw->_globalMapRegions.MapRegions[u->netLevelID].RoboCount));
    const int free = seats - std::max(1, (int)driver->GetPlayerCount());
    const bool answered = RefreshHostStun(yw, free > 0);
    const uint32_t now = SDL_GetTicks();
    if ( s_keep.unconfirmed || (!session.checked && !answered) ) return;
    if ( answered || now - session.checkedAt >= 1000 )
    {
        session.checkedAt = now;
        session.checked = true;
        const auto a = Outside(yw, true);
        const auto fields = a.Fields();
        if ( !a.Any() )
        {
            if ( !session.signature.empty() ) Meet::Stop();
            session.signature.clear();
            session.code.clear();
            session.message = Locale::ADV_VS_SWAP;
            return;
        }
        if ( fields != session.signature || (session.message == Locale::ADV_VS_UNAVAILABLE &&
                                             (int32_t)(now - session.retryAt) >= 0) )
        {
            session.signature = fields;
            session.code.clear();
            session.copied = false;
            session.retryAt = now + 60000;
            session.message = Locale::ADV_MEET_OPENING;
            Meet::Host(driver->JoinIdent(), session.key, a);
        }
    }
    if ( session.signature.empty() ) return;
    const auto result = Meet::Poll();
    if ( result.state == Meet::Asking ) return;
    if ( result.state != Meet::Open )
    {
        session.code.clear();
        session.message = Locale::ADV_VS_UNAVAILABLE;
        return;
    }
    session.code = Meet::Display(result.code);
    s_keep.Copied(now);
    if ( free > 0 ) OpenForGuests(yw, result.guests, free);
}

void Fail(NC_STACK_ypaworld *yw, int message)
{
    Meet::Stop();
    auto driver = yw->_netDriver;
    driver->ConnectCancel();
    driver->Reset(nullptr);
    driver->SetMode(false);
    driver->SetWantedName(yw->_GameShell->netPlayerName);
    ResetDiscovery();
    session = Session();
    session.phase = Editing;
    session.message = message;
}
} // namespace

bool Available() { return Meet::Enabled() && !VrUi(); }
bool Active() { return session.phase != Off; }
bool Busy() { return session.phase >= Discovering; }

void Stop()
{
    if ( !Active() ) return;
    Meet::Stop();
    ResetDiscovery();
    session = Session();
}

bool Select(NC_STACK_ypaworld *yw, bool host)
{
    if ( !Available() || s_role != ROLE_NONE || s_gp.active || s_open || s_meetStarted ) return false;
    Stop();
    ResetDiscovery();
    if ( host )
    {
        if ( !ZNDNet::Secure::OsRandom(&session.key, sizeof(session.key)) ) return false;
        session.key &= InviteCode::kKeyMask;
        yw->_netDriver->SetJoinSecret(InviteCode::KeyText(session.key));
        session.message = Locale::ADV_MEET_OPENING;
    }
    session.phase = host ? Hosting : Editing;
    return true;
}

void Join(NC_STACK_ypaworld *yw, const std::string &input)
{
    if ( session.phase != Editing ) return;
    session.code = Meet::Code(input);
    if ( session.code.empty() )
    {
        session.message = Locale::ADV_VS_ENTER;
        return;
    }
    session.probing = yw->_netDriver->ProbeJoinSocket();
    session.phase = Discovering;
    session.message = Locale::ADV_MEET_LOOKUP;
}

void Tick(NC_STACK_ypaworld *yw)
{
    if ( session.phase == Hosting ) return HostFrame(yw);
    if ( !Busy() ) return;
    auto driver = yw->_netDriver;
    if ( session.phase == Discovering )
    {
        driver->ProbeJoinFrame();
        if ( session.probing && !StunStep(yw, "versus guest") ) return;
        session.outside = Outside(yw, false);
        Meet::Join(driver->JoinIdent(), session.code, session.outside);
        session.phase = LookingUp;
        return;
    }
    if ( session.phase == LookingUp )
    {
        const auto r = Meet::Poll();
        if ( r.state == Meet::Asking ) return;
        if ( r.state != Meet::Joined )
            return Fail(yw, r.state == Meet::Version ? Locale::ADV_VS_MISMATCH :
                            r.state == Meet::Expired ? Locale::ADV_MEET_EXPIRED :
                            r.state == Meet::Full ? Locale::ADV_NET_REFUSED_FULL : Locale::ADV_VS_UNAVAILABLE);
        const auto &a = r.host;
        driver->SetJoinSecret(InviteCode::KeyText(r.key));
        driver->SetConnectPort(a.port);
        driver->SetConnect6(a.six.Is6() ? &a.six : nullptr);
        driver->SetConnectHome(VerifiedHome(a), true);
        // This lobby has no manual reply step. Allow two automatic exchanges.
        if ( !driver->ConnectBegin(a.ip ? InviteCode::IPv4Text(a.ip) : std::string(), 20000) )
            return Fail(yw, Locale::ADV_VS_WAIT);
        session.retry = r.posted;
        session.retryAt = SDL_GetTicks() + 10000;
        session.phase = Connecting;
        session.message = Locale::ADV_MEET_CONNECT;
        return;
    }
    const int step = driver->ConnectStep();
    if ( !step && session.retry && (int32_t)(SDL_GetTicks() - session.retryAt) >= 0 )
    {
        // Ask the host to send again, keeping the same socket, key and destination.
        session.retry = false;
        Meet::Join(driver->JoinIdent(), session.code, session.outside);
    }
    if ( step < 0 )
    {
        switch ( driver->LastRefusal() )
        {
        case NetJoin::REFUSE_FULL: return Fail(yw, Locale::ADV_NET_REFUSED_FULL);
        case NetJoin::REFUSE_STARTED: return Fail(yw, Locale::ADV_NET_REFUSED_STARTED);
        case NetJoin::REFUSE_VERSION: return Fail(yw, Locale::ADV_VS_MISMATCH);
        case NetJoin::REFUSE_SECRET: return Fail(yw, Locale::ADV_MEET_EXPIRED);
        case NetJoin::REFUSE_NAME: return Fail(yw, Locale::ADV_NET_REFUSED_NAME);
        default: return Fail(yw, Locale::ADV_VS_WAIT);
        }
    }
    if ( step > 0 )
    {
        auto u = yw->_GameShell;
        u->ConnectedToServer();
        if ( u->netSelMode == UserData::NETSCREEN_ENTER_IP ) return Fail(yw, Locale::ADV_VS_WAIT);
        Stop();
    }
}

std::string Shown(const std::string &value)
{
    if ( CoopPrefs::Current().hideCodes && !Input::Engine.GetKeyState(Input::KC_ALT) )
        return CodeMask::Dots(value, "*");
    return value;
}

std::string Title()
{
    if ( session.phase != Hosting ) return Adv(Locale::ADV_VS_JOIN);
    if ( s_keep.unconfirmed ) return Adv(Locale::ADV_MEET_OPENING);
    return session.code.empty() ? Adv(session.message) : Adv(Locale::ADV_VS_CODE) + "   " + Shown(session.code);
}

std::string Hint()
{
    if ( session.phase != Hosting ) return Adv(session.message ? session.message : Locale::ADV_VS_ENTER);
    if ( session.code.empty() || s_keep.unconfirmed ) return Adv(Locale::ADV_VS_HELPER);
    if ( session.copied ) return Adv(Locale::ADV_VS_COPIED);
#ifdef __APPLE__
    return fmt::sprintf(Adv(Locale::ADV_VS_COPY), "Cmd");
#else
    return fmt::sprintf(Adv(Locale::ADV_VS_COPY), "Ctrl");
#endif
}

std::string Detail()
{
    return Adv(session.message == Locale::ADV_VS_WAIT ? Locale::ADV_VS_SWAP : Locale::ADV_VS_HELPER);
}

void Copy()
{
    if ( session.phase == Hosting && !session.code.empty() && !s_keep.unconfirmed )
        session.copied = SDL_SetClipboardText(session.code.c_str()) == 0;
}
// A code can be refused before a transport exists. Only expose a known, static reason.
int JoinProblem()
{
    if ( session.phase != Editing ) return 0;
    switch ( session.message )
    {
    case Locale::ADV_VS_WAIT: case Locale::ADV_VS_MISMATCH: case Locale::ADV_VS_UNAVAILABLE:
    case Locale::ADV_MEET_EXPIRED: case Locale::ADV_NET_REFUSED_FULL:
    case Locale::ADV_NET_REFUSED_STARTED: case Locale::ADV_NET_REFUSED_NAME:
        return session.message;
    default: return 0;
    }
}
} // namespace Versus

std::string JoinFeedback(NC_STACK_ypaworld *yw)
{
    if ( !yw || !yw->_GameShell || !yw->_netDriver ) return {};
    const auto u = yw->_GameShell;
    const int refusal = yw->_netDriver->LastRefusal();
    int source, reason = 0;
    if ( s_open )
    {
        if ( s_mode != MODE_JOIN || !s_joinFailed || !s_msgError ) return {};
        source = s_joinCode ? Locale::ADV_FB_COOP_CODE : Locale::ADV_FB_COOP_IP;
        // The displayed message can include names or network data. Never copy it into a report.
        for ( int id : { Locale::ADV_MEET_EXPIRED, Locale::ADV_MEET_BUSY, Locale::ADV_MEET_FULL,
                         Locale::ADV_MEET_ASK_LONG, Locale::ADV_RETURN_AWAY, Locale::ADV_RETURN_NO,
                         Locale::ADV_RETURN_TIMEOUT, Locale::ADV_ST_NOANSWER, Locale::ADV_LF_KEYLESS,
                         Locale::ADV_COOP_NOT_COOP } )
            if ( s_msg == Adv(id) ) { reason = id; break; }
    }
    else
    {
        if ( u->EnvMode != ENVMODE_NETPLAY || u->netSelMode != UserData::NETSCREEN_ENTER_IP ) return {};
        if ( Versus::Active() )
        {
            source = Locale::ADV_FB_VS_CODE;
            reason = Versus::JoinProblem();
            if ( !reason ) return {};
        }
        else
        {
            if ( refusal == NetJoin::REFUSE_NONE ) return {};
            source = Locale::ADV_FB_VS_IP;
        }
    }
    if ( !reason )
    {
        switch ( refusal )
        {
        case NetJoin::REFUSE_NO_ANSWER: reason = Locale::ADV_NET_NO_ANSWER; break;
        case NetJoin::REFUSE_VERSION: reason = Locale::ADV_NET_REFUSED_VERSION; break;
        case NetJoin::REFUSE_FULL: reason = Locale::ADV_NET_REFUSED_FULL; break;
        case NetJoin::REFUSE_NAME: reason = Locale::ADV_NET_REFUSED_NAME; break;
        case NetJoin::REFUSE_STARTED: reason = Locale::ADV_NET_REFUSED_STARTED; break;
        case NetJoin::REFUSE_DATA: reason = Locale::ADV_NET_REFUSED_DATA; break;
        case NetJoin::REFUSE_SECRET: reason = Locale::ADV_NET_REFUSED_SECRET; break;
        case NetJoin::REFUSE_DENIED: reason = Locale::ADV_NET_REFUSED_DENIED; break;
        default: reason = Locale::ADV_FB_CONNECT_FAIL; break;
        }
    }
    return Adv(source) + " - " + Adv(reason) + "\n";
}

bool IsOpen()
{
    return s_open;
}

bool IsHost()
{
    return s_role == ROLE_HOST;
}

bool IsGuest()
{
    return s_role == ROLE_GUEST;
}

bool InBriefing()
{
    return s_stage == ST_BRIEF_PENDING || s_stage == ST_BRIEFING;
}

bool GuestBriefing()
{
    return InBriefing() && s_role == ROLE_GUEST;
}

void Open(NC_STACK_ypaworld *yw)
{
    if ( s_role == ROLE_NONE && !VrUi() && Meet::Enabled() ) s_links.Load(yw->_GameShell->UserName);
    CoopMap::RegisterKinds();   // the shared map's, briefing's and chat's control kinds (once)
    s_nameEdit = {};
    bool freshName = false;
    if ( s_role == ROLE_NONE )
    {
        s_callsign.clear();
        const std::string file = NameFile(yw);
        if ( uaFileExist(file) )
        {
            if ( FSMgr::FileHandle *f = uaOpenFileAlloc(file, "rb") )
            {
                char bytes[23];   // 20 characters, CRLF and one byte to reject oversized files
                const size_t n = f->read(bytes, sizeof(bytes));
                delete f;
                if ( n < sizeof(bytes) ) s_callsign = SavedName(std::string(bytes, n));
            }
        }
        freshName = s_callsign.empty();
        if ( freshName )
        {
            s_callsign = CallsignOk(yw->_GameShell->netPlayerName) ? yw->_GameShell->netPlayerName : Adv(Locale::ADV_COOP_CALLSIGN_DEFAULT);
            if ( !CallsignOk(s_callsign) ) s_callsign = "Player";
        }
    }
    // VR: with no network name of the player's own (none, or a new profile's "Unnamed"), the profile's name is the
    // callsign at first (no keyboard: one less thing to type)
    auto unset = [](const std::string &a, const std::string &b) {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return tolower((uint8_t)x) == tolower((uint8_t)y); });
    };
    if ( freshName && VrUi() && CallsignOk(yw->_GameShell->UserName) &&
         (s_callsign == Adv(Locale::ADV_COOP_CALLSIGN_DEFAULT) || s_callsign == "Player" || unset(s_callsign, "Unnamed") ||
          unset(s_callsign, Locale::Text::Dialogs(Locale::DLG_P_UNNAMED))) )
        s_callsign = yw->_GameShell->UserName;
    if ( !Create(yw) )
        return;
    SetMessage(std::string(), false);
    if ( s_role != ROLE_NONE && s_stage == ST_LOBBY )
        ShowMode(yw, MODE_LOBBY);
    else if ( s_role == ROLE_NONE && JoinLink::Pending() )
    {
        // the game was started by a join link (src/join_link.h): the join page with its code, waiting for Enter
        ShowMode(yw, MODE_JOIN);
        s_joinCode = true;
        s_codeText = JoinLink::Take();
        InviteSource(FROM_LINK);   // (usage stats, opt-in: a join from this code started by a link)
        s_fresh.Changed(s_pageFrame);   // a held Enter / A does not take it
        Log("join page: the invite from a join link waits for Enter");
        Rebuild(yw);
    }
    else
        ShowMode(yw, MODE_MENU);
}

void Close(NC_STACK_ypaworld *yw)
{
    if ( s_gp.active )
        GuestPunchCancel(yw);   // a join without router setup that waits: stopped, nothing of it left
    if ( s_role != ROLE_NONE && (s_stage == ST_LOBBY || s_stage == ST_NONE || s_stage == ST_AFTER) )
        EndSession(yw, "the page was closed");
    else if ( s_role == ROLE_NONE && (s_haveBase || s_holdCallsign) )
    {
        BaseRestore(yw, "the page was closed");
        ReleaseCallsign(yw->_GameShell);
        BaseDrop();
    }
    if ( s_role == ROLE_NONE && yw->_netDriver )
        yw->_netDriver->SetSharedJoin(false);   // nothing of a co-op attempt stays for an ordinary game
    s_pad.open = false;
    if ( !s_open )
        return;
    ClosePanel(yw);
    Log("page closed");
}

// "Hide invite codes on screen" (src/code_mask.h): the page draws codes and addresses as dots while the player holds
// Alt or after a click on a hidden code (s_reveal, until the choice leaves its row); what is copied or joined with is
// never changed

bool CodeRow(const Row &r)
{
    return (r.kind == ROW_INVITE && r.right != "-") || r.kind == ROW_REPLY || (r.kind == ROW_ADDRESS && !r.right.empty()) ||
           (r.kind == ROW_REPLY_INPUT && !s_replyText.empty());
}

bool CodesHidden()
{
    return CoopPrefs::Current().hideCodes && !s_reveal.Shown() && !Input::Engine.GetKeyState(Input::KC_ALT);
}

const std::string &MaskDot()
{
    static const std::string bullet = "\xE2\x80\xA2", star = "*";
    return GFX::Engine.TextNeedsFallback(bullet) ? star : bullet;
}

std::string Masked(const std::string &text)
{
    return CodesHidden() ? CodeMask::Line(text, MaskDot()) : text;
}

// the status line may take up to three lines: a long text wraps between words (the longest languages at 640x480) and a
// '\n' in its text starts a new line (the reply step's numbered steps); the box then grows upward, never past the top of
// the screen
// ---- the step strip, the "do this now" band and the who-sends-what cue (src/coop_steps.h) ----
// Rectangles, lines and text only (no image files). The page's frame and background come from Box with blank rows; the
// strip's shapes go on top of it, then its text.

CoopSteps::Strip PageStrip(NC_STACK_ypaworld *yw, bool error)
{
    return CoopSteps::Make(PageFacts(yw), error, s_sub != SUB_NONE);
}

// the row the step to do now acts on (ROW_BLANK: none)
RowKind ActRow(CoopSteps::Act a)
{
    switch ( a )
    {
    case CoopSteps::A_COPY: return ROW_COPYINVITE;
    case CoopSteps::A_PASTE_INVITE: return ROW_ADDRESS;
    case CoopSteps::A_CONNECT: return ROW_CONNECT;
    case CoopSteps::A_REPLY: return ROW_REPLY;
    case CoopSteps::A_PASTE_REPLY: return ROW_PASTEREPLY;
    case CoopSteps::A_START: return ROW_BRIEFING;
    case CoopSteps::A_READY: return ROW_ME;
    default: return ROW_BLANK;
    }
}


// each frame: when the step to do now changes, its row is chosen (lit) — unless the player is typing in another row
void StripFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_open || s_pad.open || VrUi() )
        return;
    const bool error = MsgUp() || (s_statusNoteErr && !s_statusNote.empty() && s_mode == MODE_LOBBY &&
                                   (uint32_t)(SDL_GetTicks() - s_statusNoteAt) < s_statusNoteMs);
    const CoopStatus::Facts f = PageFacts(yw);
    const CoopSteps::Strip st = CoopSteps::Make(f, error, s_sub != SUB_NONE);
    const int sig = st.Shown() ? (int)s_mode * 1000 + st.NowAt() * 100 + (int)st.act * 10 + (int)st.steps.size() : -1;
    if ( sig == s_stripSig )
        return;
    s_stripSig = sig;
    const RowKind want = ActRow(st.act);
    if ( want == ROW_BLANK || LanAskHolds() )
        return;   // (lanfind hook: never away from a request's rows while they are chosen)
    const int sel = s_list.selectedEntry;
    // A guest becoming ready must not turn the next chat Enter into a mission start.
    if ( sel >= 0 && sel < (int)s_rows.size() && (s_rows[sel].kind == want || s_rows[sel].kind == ROW_CHAT) )
        return;
    if ( ChooseRow(want, "step strip") )
        Log(fmt::sprintf("step strip: step %d is the one to do now; its row %d is chosen", st.NowAt() + 1, s_list.selectedEntry));
}

// filled rectangles and lines in the page's coordinates on the 2D layer (marked for upload)
struct Paint
{
    SDL_Surface *s = nullptr;
    float sx = 1.0f, sy = 1.0f;
    explicit Paint(NC_STACK_ypaworld *yw)
    {
        s = GFX::Engine.Screen();
        if ( s && yw->_screenSize.x > 0 && yw->_screenSize.y > 0 )
        {
            sx = (float)s->w / yw->_screenSize.x;
            sy = (float)s->h / yw->_screenSize.y;
        }
    }
    void Fill(float x, float y, float w, float h, uint32_t c) const
    {
        if ( !s || w <= 0 || h <= 0 )
            return;
        const int x0 = (int)(x * sx), y0 = (int)(y * sy);
        SDL_Rect r = {x0, y0, std::max(1, (int)((x + w) * sx) - x0), std::max(1, (int)((y + h) * sy) - y0)};
        SDL_FillRect(s, &r, SDL_MapRGB(s->format, (c >> 16) & 255, (c >> 8) & 255, c & 255));
        GFX::Engine.MarkScreen(r);
    }
    void Frame(float x, float y, float w, float h, float t, uint32_t c) const
    {
        Fill(x, y, w, t, c);
        Fill(x, y + h - t, w, t, c);
        Fill(x, y, t, h, c);
        Fill(x + w - t, y, t, h, c);
    }
    void Line(float x0, float y0, float x1, float y1, float t, uint32_t c) const
    {
        const int steps = std::max(1, (int)(std::max(std::fabs(x1 - x0) * sx, std::fabs(y1 - y0) * sy)));
        for ( int i = 0; i <= steps; i++ )
            Fill(x0 + (x1 - x0) * i / steps - t / 2, y0 + (y1 - y0) * i / steps - t / 2, t, t, c);
    }
};

namespace StripLook
{
const uint32_t kAmber = 0xffb938, kAmberBg = 0x4a3508, kAmberText = 0xffd98a;
const uint32_t kGreen = 0x58c27d, kGreenBg = 0x173a26, kGreenText = 0x8fe0a8;
const uint32_t kRed = 0xe2685d, kRedBg = 0x4a1712, kRedText = 0xffb3aa;
const uint32_t kDim = 0x35555e, kDimText = 0x6f8f97;
const uint32_t kCap = 0xe9f3f4, kCapEdge = 0x8aa7ad, kCapText = 0x0b161c;
const uint32_t kMeBg = 0x1d3a42, kMe = 0x9fd6df, kWho = 0xcfe6ea;
const uint32_t kBand[3] = {0x2e2610, 0x15301f, 0x3a1612};   // waiting, good, a problem
const uint32_t kBandBar[3] = {kAmber, kGreen, kRed};
const uint32_t kBandText[3] = {0xfff3d6, 0xe2ffe9, 0xffd6d0};

// a slow, gentle pulse (0..1, one beat in 2.4 s)
float Pulse()
{
    const float t = (float)(SDL_GetTicks() % 2400) / 2400.0f;
    return 0.5f - 0.5f * std::cos(t * 6.2831853f);
}

uint32_t Mix(uint32_t a, uint32_t b, float k)
{
    auto ch = [k](uint32_t x, uint32_t y, int sh) {
        const float v = ((x >> sh) & 255) * (1.0f - k) + ((y >> sh) & 255) * k;
        return ((uint32_t)(v + 0.5f) & 255) << sh;
    };
    return ch(a, b, 16) | ch(a, b, 8) | ch(a, b, 0);
}
}

int TextW(NC_STACK_ypaworld *yw, const std::string &t)
{
    if ( t.empty() )
        return 0;
    const int w = GFX::Engine.TextWidth(t);
    return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
}

void TextAt(NC_STACK_ypaworld *yw, CmdStream *c, int x, int y, int w, const std::string &t, uint32_t colour, int align = 0)
{
    if ( t.empty() )
        return;
    FontUA::select_tileset(c, 0);
    FontUA::set_xpos(c, x);
    FontUA::set_ypos(c, y);
    FontUA::copy_position(c);
    FontUA::set_txtColor(c, (colour >> 16) & 255, (colour >> 8) & 255, colour & 255);
    FontUA::add_txt(c, std::max(1, w), align, t);
}

// is a key name the one the player uses now? The controller's buttons (A, X) when the last input came from a
// controller, the keyboard's keys otherwise; keys a controller has no button for are always shown
bool KeyShown(const std::string &k)
{
    const bool pad = k == "A" || k == "X";
    const bool board = k == "C" || k == "Enter" || k == "Eingabe" || k == "Entr\xc3\xa9" "e";
    if ( pad )
        return s_padLast;
    if ( board )
        return !s_padLast;
    return true;
}

const int kCapPad = 3;   // a key-cap's room on each side of its name

// a line's width as drawn: the shown key-caps take a little more room
int DrawnW(NC_STACK_ypaworld *yw, const std::string &t)
{
    int w = TextW(yw, t);
    for ( const auto &k : CoopSteps::KeySpans(t) )
        if ( KeyShown(t.substr(k.first, k.second)) )
            w += 2 * kCapPad + 2;
    return w;
}

// one line of the band: the key names as key-caps, the waiting dots moving
void BandLine(NC_STACK_ypaworld *yw, const Paint &p, CmdStream *c, int x, int y, int h, int room, const std::string &t,
              uint32_t colour, bool dots)
{
    using namespace StripLook;
    std::vector<std::pair<size_t, size_t>> keys = CoopSteps::KeySpans(t);
    const std::pair<size_t, size_t> d = dots ? CoopSteps::DotsAt(t) : std::make_pair(std::string::npos, (size_t)0);
    size_t at = 0, ki = 0;
    int cx = x;
    const int right = x + room;
    auto plain = [&](size_t from, size_t to) {
        if ( to <= from )
            return;
        const std::string part = t.substr(from, to - from);
        TextAt(yw, c, cx, y, right - cx, part, colour);
        cx += TextW(yw, part);
    };
    while ( at < t.size() && cx < right )
    {
        const size_t nextKey = ki < keys.size() ? keys[ki].first : std::string::npos;
        const size_t nextDots = d.second && d.first >= at ? d.first : std::string::npos;
        const size_t next = std::min(nextKey, nextDots);
        if ( next == std::string::npos )
        {
            plain(at, t.size());
            break;
        }
        plain(at, next);
        if ( next == nextDots )
        {
            // three dots, lit one after another (the line keeps its width)
            const int lit = (int)((SDL_GetTicks() / 450) % 4);
            const std::string one = d.second == 3 && t.compare(next, 3, "...") == 0 ? "." : std::string();
            const int dw = std::max(2, TextW(yw, "."));
            for ( int i = 0; i < 3; i++ )
            {
                TextAt(yw, c, cx, y, dw + 2, ".", i < lit ? colour : Mix(colour, kBand[0], 0.65f));
                cx += dw;
            }
            (void)one;
            at = next + d.second;
            continue;
        }
        const std::string k = t.substr(keys[ki].first, keys[ki].second);
        const int kw = TextW(yw, k);
        if ( KeyShown(k) )
        {
            cx += 1;
            p.Fill(cx, y + 1, kw + 2 * kCapPad, h - 3, kCap);
            p.Fill(cx, y + h - 3, kw + 2 * kCapPad, 2, kCapEdge);
            TextAt(yw, c, cx + kCapPad, y - 1, kw + 2, k, kCapText);
            cx += kw + 2 * kCapPad + 1;
        }
        else
        {
            TextAt(yw, c, cx, y, kw + 2, k, colour);
            cx += kw;
        }
        at = keys[ki].first + keys[ki].second;
        ki++;
    }
}

// the strip's row: a marker per step (a tick when done; the step to do now filled, framed twice and pulsing; a
// diamond with "!" for the warning; a thin outline for later ones), the labels that fit, a line between the steps
void StripRow(NC_STACK_ypaworld *yw, const Paint &p, CmdStream *c, const CoopSteps::Strip &st, int x, int y, int h, int room)
{
    using namespace StripLook;
    using CoopSteps::Step;
    const int m = std::max(8, h - 6), gap = std::max(4, h / 3), link = std::max(12, h);
    std::vector<int> widths;
    for ( const Step &s : st.steps )
        widths.push_back(TextW(yw, Adv(s.id)));
    const std::vector<bool> show = CoopSteps::Fit(st, widths, m, link, room);
    int cx = x;
    const int my = y + (h - m) / 2;
    for ( size_t i = 0; i < st.steps.size(); i++ )
    {
        const Step &s = st.steps[i];
        const std::string num = std::to_string(i + 1);
        switch ( s.mark )
        {
        case CoopSteps::DONE:
            p.Fill(cx, my, m, m, kGreenBg);
            p.Frame(cx, my, m, m, 1, kGreen);
            p.Line(cx + m * 0.22f, my + m * 0.52f, cx + m * 0.42f, my + m * 0.74f, 2, kGreenText);
            p.Line(cx + m * 0.42f, my + m * 0.74f, cx + m * 0.80f, my + m * 0.26f, 2, kGreenText);
            break;
        case CoopSteps::NOW:
        {
            const float k = Pulse();
            p.Frame(cx - 2, my - 2, m + 4, m + 4, 1, Mix(kAmberBg, kAmber, 0.35f + 0.65f * k));
            p.Fill(cx, my, m, m, kAmberBg);
            p.Frame(cx, my, m, m, 2, kAmber);
            TextAt(yw, c, cx, y, m, num, kAmberText, 4);
            break;
        }
        case CoopSteps::WARN:
        {
            const float hm = m / 2.0f, mx = cx + hm, mcy = my + hm;
            for ( float r = 0; r < hm; r += 0.5f )   // a filled diamond, then its edge
            {
                p.Fill(mx - (hm - r), mcy - r - 0.5f, 2 * (hm - r), 1, kRedBg);
                p.Fill(mx - (hm - r), mcy + r - 0.5f, 2 * (hm - r), 1, kRedBg);
            }
            p.Line(mx, my, cx + m, mcy, 1.5f, kRed);
            p.Line(cx + m, mcy, mx, my + m, 1.5f, kRed);
            p.Line(mx, my + m, cx, mcy, 1.5f, kRed);
            p.Line(cx, mcy, mx, my, 1.5f, kRed);
            TextAt(yw, c, cx, y, m, "!", kRedText, 4);
            break;
        }
        default:
            p.Frame(cx, my, m, m, 1, kDim);
            TextAt(yw, c, cx, y, m, num, kDimText, 4);
            break;
        }
        cx += m;
        if ( show[i] )
        {
            const uint32_t col = s.mark == CoopSteps::DONE ? kGreenText : s.mark == CoopSteps::NOW ? kAmberText
                                 : s.mark == CoopSteps::WARN ? kRedText : kDimText;
            cx += gap / 2;
            TextAt(yw, c, cx, y, std::max(1, x + room - cx), Adv(s.id), col);
            if ( s.mark == CoopSteps::NOW )   // (and underlined: the step to do now never by colour alone)
                p.Fill(cx, y + h - 2, std::min(widths[i], x + room - cx), 1, kAmber);
            cx += widths[i];
        }
        if ( i + 1 < st.steps.size() )
        {
            p.Fill(cx + 4, y + h / 2, link - 8, s.mark == CoopSteps::DONE ? 2 : 1, s.mark == CoopSteps::DONE ? kGreen : kDim);
            cx += link;
        }
    }
}

// the who-sends-what cue: [You] -- your invite --> [Friend]; "You" is filled and framed twice
void WhoRow(NC_STACK_ypaworld *yw, const Paint &p, CmdStream *c, const CoopSteps::Strip &st, int x, int y, int h, int room)
{
    using namespace StripLook;
    using namespace CoopSteps;
    if ( st.who == W_NONE )
        return;
    const std::string you = Adv(Locale::ADV_WHO_YOU);
    const std::string host = s_inviteName.empty() ? Adv(Locale::ADV_WHO_HOST) : s_inviteName;
    std::string from, to, what;
    bool fromMe = false;
    switch ( st.who )
    {
    case W_INVITE_OUT: from = you; fromMe = true; to = Adv(Locale::ADV_WHO_FRIEND); what = Adv(Locale::ADV_WHO_YOUR_INVITE); break;
    case W_INVITE_IN: from = host; to = you; what = Adv(Locale::ADV_WHO_THEIR_INVITE); break;
    case W_REPLY_OUT: from = you; fromMe = true; to = host; what = Adv(Locale::ADV_WHO_YOUR_REPLY); break;
    default: from = Adv(Locale::ADV_WHO_FRIEND); to = you; what = Adv(Locale::ADV_WHO_THEIR_REPLY); break;
    }
    const int pad = 4, line = std::max(10, h);
    const int fw = TextW(yw, from) + 2 * pad, tw = TextW(yw, to) + 2 * pad, ww = TextW(yw, what);
    int cx = x;
    if ( fw + tw + ww + 2 * line + 16 > room )
        return;   // (too narrow for the cue: the band says it in words)
    auto name = [&](const std::string &n, int w, bool me) {
        if ( me )
        {
            p.Fill(cx, y + 1, w, h - 2, kMeBg);
            p.Frame(cx, y + 1, w, h - 2, 2, kMe);
        }
        else
            p.Frame(cx, y + 1, w, h - 2, 1, kDim);
        TextAt(yw, c, cx + pad, y, w, n, me ? 0xffffff : kWho);
        cx += w;
    };
    name(from, fw, fromMe);
    const int mid = y + h / 2;
    p.Fill(cx + 4, mid, line, 1, kAmber);
    cx += line + 8;
    TextAt(yw, c, cx, y, ww + 2, what, kAmberText);
    cx += ww + 4;
    p.Fill(cx, mid, line, 1, kAmber);
    p.Line(cx + line - 4, mid - 3, cx + line, mid, 1, kAmber);
    p.Line(cx + line - 4, mid + 3, cx + line, mid, 1, kAmber);
    cx += line + 6;
    name(to, tw, !fromMe);
}

// the key-cap beside the row the step to do now acts on (where the row has room for it), and that row framed while
// chosen (a slow pulse, as the strip's step)
void ActRowCue(NC_STACK_ypaworld *yw, const CoopSteps::Strip &st)
{
    using namespace StripLook;
    const RowKind want = ActRow(st.act);
    if ( want == ROW_BLANK )
        return;
    int row = -1;
    for ( size_t i = 0; i < s_rows.size() && row < 0; i++ )
        if ( s_rows[i].kind == want )
            row = (int)i;
    const bool asked = LanAskCue(&row);   // lanfind hook: a request's question shows: the chosen answer, or no key-cap
    // Enter sends text in the chat field. Never advertise a different action for that key.
    if ( !VrUi() && !asked && s_mode == MODE_LOBBY && row != s_list.selectedEntry &&
         (want == ROW_BRIEFING || want == ROW_ME || (s_list.selectedEntry == kChatField && s_sub == SUB_NONE)) )
        return;
    int x, y, w, h;
    if ( row < 0 || !RowRect(row, &x, &y, &w, &h) )
        return;
    const Paint p(yw);
    if ( row == s_list.selectedEntry )
        p.Frame(x + 1, y, w - 2, h, 1, Mix(kAmberBg, kAmber, 0.4f + 0.6f * Pulse()));
    if ( want == ROW_ADDRESS && !VrUi() && !asked )
        return;   // the entry field has its own paste prompt and focus border
    std::string k = s_padLast ? "A" : "Enter";
    if ( asked )
        ;   // (Enter or A answers the chosen REFUSE / LET IN)
    else if ( st.act == CoopSteps::A_PASTE_INVITE )
    {
        // the empty invite box: only the paste chord fills it (Enter or A would check an empty box); a controller has no
        // paste of its own, so no key-cap then; VR: A opens the keypad to type it
        if ( VrUi() )
            k = "A";
        else if ( s_padLast )
            return;
        else
            k = SysKeys("Ctrl+V");
    }
    else if ( st.act == CoopSteps::A_PASTE_REPLY && !s_padLast )
        k = SysKeys("Ctrl+V");
    else if ( st.act == CoopSteps::A_REPLY )
        k = s_padLast ? "X" : "C";
    const std::string &right = s_rows[row].right;
    const int kw = TextW(yw, k), cw = kw + 2 * kCapPad;
    const int rightStart = x + yw->_fontBorderW + (int)((s_list.entryWidth - 2 * yw->_fontBorderW) * kSplit);
    const int capX = x + w - yw->_fontBorderW - cw - 4;
    bool named = false;   // the row's own words name the key already
    for ( const std::string *t : {(const std::string *)&s_rows[row].left, &right} )
        for ( const auto &sp : CoopSteps::KeySpans(*t) )
            named = named || t->compare(sp.first, sp.second, k) == 0;
    if ( named || (right.empty() ? x + TextW(yw, s_rows[row].left) + 3 * yw->_fontBorderW
                                                              : rightStart + TextW(yw, right) + 6) > capX )
        return;   // (the row names its key already, or has no room for the cap)
    CmdStream c;
    c.reserve(256);
    p.Fill(capX, y + 2, cw, h - 4, kCap);
    p.Fill(capX, y + h - 4, cw, 2, kCapEdge);
    TextAt(yw, &c, capX + kCapPad, y, kw + 2, k, kCapText);
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
}

void DrawTitle(NC_STACK_ypaworld *yw)
{
    static std::string texts[6];
    static int colours[6];
    bool error = false;
    texts[0] = Adv(Locale::ADV_COOP);
    if ( s_sub != SUB_NONE )
        texts[0] += "  >  " + Adv(s_sub == SUB_MORE ? Locale::ADV_ST_MORE : Locale::ADV_ST_NETWORK);
    colours[0] = 1;
    std::string status = SysKeys(StatusLine(yw, &error));
    // While fixing a name on Join, Enter saves it. Do not tell the player that Enter will join.
    const bool naming = s_mode == MODE_JOIN && s_nameEdit.active;
    if ( naming && !error ) status = Adv(Locale::ADV_FIELD_VISIBLE);
    if ( CodesHidden() )
        status = CodeMask::Line(status, MaskDot());
    const CoopSteps::Strip st = VrUi() || naming ? CoopSteps::Strip() : PageStrip(yw, error);
    auto measure = [yw, &st](const std::string &t) { return st.Shown() ? DrawnW(yw, t) : TextW(yw, t); };
    const int room = s_list.entryWidth - 4 * yw->_fontBorderW - (st.Shown() ? 8 : 0);
    // the strip takes the title's row; the status lines (up to three) follow; the cue under them
    const int lines = 3;
    int n = 1;
    size_t from = 0;
    while ( n < 1 + lines && from <= status.size() )
    {
        const size_t nl = status.find('\n', from);
        const std::string part = status.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
        const int later = nl == std::string::npos ? 0 : (int)std::count(status.begin() + nl, status.end(), '\n');   // lines kept for the rest
        for ( const std::string &l : TextWrap::WrapLines(part, measure, room, std::max(1, 1 + lines - n - later)) )
            if ( n < 1 + lines )
                texts[n++] = l;
        if ( nl == std::string::npos )
            break;
        from = nl + 1;
    }
    if ( n == 1 )
        texts[n++] = status.empty() ? std::string(" ") : status;
    for ( int i = 1; i < n; i++ )
        colours[i] = error ? 2 : 0;
    if ( !st.Shown() )
    {
        const int h = s_list.upperVborder + n * yw->_fontH + s_list.lowerVborder;
        Box(yw, std::max(0, s_list.y - h), texts, colours, n, 0);
        return;
    }
    const int statusN = n - 1;
    // (the cue only where the box stays as tall as the old title's at most: a status line of three rows says it in words)
    const bool who = st.who != CoopSteps::W_NONE && statusN <= 2;
    const int rowsN = 1 + statusN + (who ? 1 : 0);
    static std::string blanks[6];
    static int plain[6];
    for ( int i = 0; i < rowsN; i++ )
    {
        blanks[i] = " ";
        plain[i] = 0;
    }
    const int h = s_list.upperVborder + rowsN * yw->_fontH + s_list.lowerVborder;
    const int top = std::max(0, s_list.y - h);
    Box(yw, top, blanks, plain, rowsN, 0);

    using namespace StripLook;
    const Paint p(yw);
    CmdStream c;
    c.reserve(4096);
    const int fh = yw->_fontH;
    const int x = s_list.x + 2 * yw->_fontBorderW;
    const int y0 = top + s_list.upperVborder;
    StripRow(yw, p, &c, st, x, y0, fh, room);
    // the "do this now" band: its colour says waiting, good or a problem; a bar on its left edge
    const int tone = error ? 2 : (int)st.tone;
    const int bandX = s_list.x + yw->_fontBorderW + 1, bandW = s_list.entryWidth - 2 * yw->_fontBorderW - 2;
    p.Fill(bandX, y0 + fh, bandW, statusN * fh, kBand[tone]);
    p.Fill(bandX, y0 + fh, 3, statusN * fh, kBandBar[tone]);
    bool dotsDone = false;
    for ( int i = 0; i < statusN; i++ )
    {
        const bool dots = tone == 0 && !dotsDone && CoopSteps::DotsAt(texts[1 + i]).second > 0;
        dotsDone = dotsDone || dots;
        BandLine(yw, p, &c, x + 6, y0 + (1 + i) * fh, fh, room - 2, texts[1 + i], kBandText[tone], dots);
    }
    if ( who )
        WhoRow(yw, p, &c, st, x, y0 + (1 + statusN) * fh, fh, room);
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
    ActRowCue(yw, st);
}

// H on the host's invite row turns the option over; codes a click showed are hidden again when the choice leaves that
// row (the click itself: PointerRows, src/code_reveal.h)
void CodeMaskInput(TInputState *inpt)
{
    const int sel = s_list.selectedEntry;
    const bool onCode = sel >= 0 && sel < (int)s_rows.size() && CodeRow(s_rows[sel]);
    if ( s_reveal.Shown() )
    {
        s_reveal.Chosen(sel, onCode);
        if ( !s_reveal.Shown() )
            Log("codes hidden again (the choice left the code's row)");
    }
    if ( sel >= 0 && sel < (int)s_rows.size() && s_rows[sel].kind == ROW_INVITE && s_mode == MODE_LOBBY && s_role == ROLE_HOST &&
         (inpt->chr == 'h' || inpt->chr == 'H') )
    {
        CoopPrefs::Current().hideCodes = !CoopPrefs::Current().hideCodes;
        s_reveal.Reset();
        inpt->chr = 0;
        inpt->KbdLastHit = Input::KC_NONE;
        Log(fmt::sprintf("hide invite codes on screen: %s (H on the invite row)", CoopPrefs::OnOff(CoopPrefs::Current().hideCodes)));
    }
}

// the choosable row under a screen point: on the page's rows, with no other click box in front of them (-1: none)
int ChoosableAt(const Common::Point &p)
{
    for ( ClickBox *box : Input::Engine.ClickCheck.CBoxList )
        if ( p.x >= box->x && p.x < box->x + box->w && p.y >= box->y && p.y < box->y + box->h )
        {
            if ( box != &s_list )
                return -1;
            break;
        }
    const int at = RowAt(p);
    return at >= 0 && at < (int)s_rows.size() && Selectable(s_rows[at]) ? at : -1;
}

// The same geometry positions the visible button and handles the mouse release.
int NameButtonWidth(NC_STACK_ypaworld *yw)
{
    return 12 + std::max(TextW(yw, Adv(Locale::ADV_FIELD_CHANGE)), TextW(yw, Adv(Locale::ADV_FIELD_DONE)));
}

int FieldEnd(NC_STACK_ypaworld *yw)
{
    return s_list.x + s_list.entryWidth - 2 * yw->_fontBorderW - 2;
}

// The chat history uses actual list coordinates, including in a letterboxed menu.
struct ChatBox
{
    int x = 0, y = 0, w = 0, h = 0, rows = 0;
    bool Contains(Common::Point pos) const
    {
        return rows && pos.x >= x && pos.x < x + w && pos.y >= y && pos.y < y + (rows + 1) * h;
    }
    int Arrow(Common::Point pos) const
    {
        if ( !Contains(pos) || pos.x < x + w - h || pos.y >= y + rows * h ) return 0;
        if ( pos.y < y + h ) return 1;
        return pos.y >= y + (rows - 1) * h ? -1 : 0;
    }
};

ChatBox LobbyChatBox()
{
    ChatBox b;
    if ( s_mode != MODE_LOBBY || VrUi() || s_sub != SUB_NONE || s_ask != ASK_NONE ||
         (int)s_rows.size() <= kChatField || s_rows[kChatField].kind != ROW_CHAT )
        return b;
    int at = kChatField;
    while ( at > kChatField - kChatRows && s_rows[at - 1].kind == ROW_BLANK ) --at;
    if ( kChatField - at >= 2 && RowRect(at, &b.x, &b.y, &b.w, &b.h) )
        b.rows = kChatField - at;
    return b;
}

int s_chatArrow = 0;

// the mouse and the VR laser on the rows (src/menu_pointer.h): a move onto a row chooses it, a click acts on the row pressed
void PointerRows(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    const TClickBoxInf &c = inpt->ClickInf;
    if ( s_askChangedFrame == s_pageFrame )
    {
        // a question opened or closed in this poll: its pointer events were meant for the page before (a down and Back
        // together, a fast tap): none of them lands on the new rows
        if ( c.flag & (TClickBoxInf::FLAG_LM_DOWN | TClickBoxInf::FLAG_LM_UP) )
            Log("pointer press of the poll that opened or closed a question: not taken");
        MenuPointer::Reset(&s_ptr);
        s_pressId = RowId();
        s_chatArrow = 0;
        return;
    }
    const ChatBox chat = LobbyChatBox();
    if ( !chat.rows ) s_chatArrow = 0;
    if ( chat.Contains(c.move.ScreenPos) ) CoopChat::Scroll(NC_STACK_winp::WheelRows());
    if ( c.flag & TClickBoxInf::FLAG_LM_DOWN ) s_chatArrow = chat.Arrow(c.ldw_pos.ScreenPos);
    if ( c.flag & TClickBoxInf::FLAG_LM_UP )
    {
        if ( s_chatArrow && s_chatArrow == chat.Arrow(c.lup_pos.ScreenPos) )
            CoopChat::Scroll(s_chatArrow);
        s_chatArrow = 0;
    }
    MenuPointer::Frame f;
    f.x = c.move.ScreenPos.x;
    f.y = c.move.ScreenPos.y;
    f.rowAt = ChoosableAt(c.move.ScreenPos);
    f.held = (c.flag & TClickBoxInf::FLAG_LM_HOLD) != 0;
    f.down = (c.flag & TClickBoxInf::FLAG_LM_DOWN) != 0;
    f.up = (c.flag & TClickBoxInf::FLAG_LM_UP) != 0;
    f.rowDown = f.down ? ChoosableAt(c.ldw_pos.ScreenPos) : -1;
    f.rowUp = f.up ? ChoosableAt(c.lup_pos.ScreenPos) : -1;
    const bool wasHeld = s_ptr.pressRow >= 0;
    MenuPointer::Result r = MenuPointer::Step(&s_ptr, f);
    // a release of an earlier press: the row there must still be the one pressed (a press and its release in one frame
    // see the same rows, nothing to compare)
    if ( r.activate >= 0 && wasHeld && !(f.down && !(f.up && f.held)) && !(IdOf(r.activate) == s_pressId) )
    {
        Log(fmt::sprintf("click on row %d dropped: the row pressed is not there any more (the page or the row changed)", r.activate));
        r.activate = -1;
        r.select = -1;
    }
    if ( f.down && f.rowDown >= 0 )
    {
        s_pressId = IdOf(f.rowDown);
        s_pressMs = SDL_GetTicks();
    }
    // a question's answer: only a down and an up on it in its own generation, not the opening double-click's second click
    if ( r.activate >= 0 && r.activate < (int)s_rows.size() &&
         (s_rows[r.activate].kind == ROW_ASK_SAFE || s_rows[r.activate].kind == ROW_ASK_GO) &&
         !LobbyGuard::AnswerClickCounts(s_pressId.ask, IdOf(r.activate).ask, s_askGen, s_pressMs, s_askChangedMs) )
    {
        Log(fmt::sprintf("click on the question's answer (row %d) not taken: pressed before it opened, or as the second "
                         "click of the double-click that opened it", r.activate));
        r.activate = -1;
    }
    // Moving over a neighbouring action must not steal the keyboard while the player is typing.
    if ( !VrUi() && r.activate < 0 && Editing() )
        return;
    if ( r.activate >= (int)s_rows.size() ) return;
    if ( r.activate >= 0 && s_rows[r.activate].kind != ROW_CALLSIGN && !FinishName(yw) )
        return;
    if ( r.select >= 0 )
    {
        SelectRow(r.select);
        LanPlayerChose();   // lanfind hook: the pointer chose this row
    }
    if ( r.activate >= 0 && r.activate < (int)s_rows.size() &&
         s_reveal.Click(CoopPrefs::Current().hideCodes, CodeRow(s_rows[r.activate]), r.activate) )
    {
        // a click on a hidden code (pressed and released on its row) shows it, or hides it again; nothing else
        Log(s_reveal.Shown() ? "hidden codes shown (a click on a code)" : "codes hidden again (a click on a code)");
    }
    else if ( r.activate >= 0 )
    {
        Log(fmt::sprintf("click on row %d", r.activate));
        // A click in a text field focuses it. Only Connect or Enter submits an invite, and Enter sends chat.
        const Row &hit = s_rows[r.activate];
        if ( hit.kind == ROW_CALLSIGN && s_nameEdit.active && c.lup_pos.ScreenPos.x < FieldEnd(yw) - NameButtonWidth(yw) )
        {
            s_nameEdit.selected = false;   // a second click in the text puts the cursor at the end
            return;
        }
        if ( !VrUi() && hit.kind != ROW_CALLSIGN && InputField(hit) )
        {
            EditStarted();
            return;
        }
        s_activateByClick = true;   // (lanfind hook: a request's answer knows it came by a click on its own row)
        Activate(yw, r.activate, 0);
        s_activateByClick = false;
    }
}

void Handle(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( !s_open )
        return;
    if ( yw->_GameShell )
        yw->_GameShell->lastInputEvent = yw->_GameShell->GlobalTime;   // no idle demo while the page is up
    s_pageFrame++;
    if ( !Input::Engine.ClickCheck.SelectedCbox && !Input::Engine.ClickCheck.CBoxList.empty() &&
         Input::Engine.ClickCheck.CBoxList.front() != &s_list )
    {
        // The mouse and the VR laser must reach the page's rows first (the title's buttons, shown again behind the page after a
        // join, are click boxes too: the lower rows' clicks went to them)
        Input::Engine.RemClickBox(&s_list);
        Input::Engine.AddClickBoxFront(&s_list);
        Log("the page's rows in front of the title's buttons again");
    }
    if ( s_pad.open )
    {
        KeypadHandle(yw, inpt);   // the VR keypad takes the page's input while it is open
        return;
    }
    StripFrame(yw);   // the step to do now changed: its row is chosen

    CodeMaskInput(inpt);
    const uint32_t presses = NC_STACK_winp::TakePadPresses();
    const int key = inpt->KbdLastHit;
    const bool pasteChord = NC_STACK_winp::TakePasteChord();   // taken every frame: a chord pressed elsewhere is dropped
    if ( presses )
        s_padLast = true;   // (the page names the controller's buttons: src/coop_steps.h key-caps)
    else if ( key != Input::KC_NONE || inpt->chr || (inpt->ClickInf.flag & TClickBoxInf::FLAG_LM_DOWN) )
        s_padLast = false;
    const int before = s_list.selectedEntry;
    const bool typed = s_list.selectedEntry < (int)s_rows.size() && Typed(s_rows[s_list.selectedEntry]);

    // the saves list: Delete (Backspace, the controller's X) on a save; any other key gives up a delete asked before
    const bool padX = (presses & (1u << PadRemap::BTN_X)) != 0;
    const bool kbdDel = key == Input::KC_DELETE || key == Input::KC_BACKSPACE;
    const bool delKey = !typed && s_mode == MODE_SAVES && s_list.selectedEntry < (int)s_rows.size() &&
                        s_rows[s_list.selectedEntry].kind == ROW_SAVEPICK && s_rows[s_list.selectedEntry].level > 0 &&
                        (kbdDel || padX);
    // a held Delete / Backspace repeats as new presses: those neither delete nor give up (the controller's X is an edge)
    const bool delRepeat = delKey && kbdDel && !padX && NC_STACK_winp::LastHitWasRepeat();
    const SaveSafety::DeleteKeyStep delStep =
        SaveSafety::DeleteKey(s_saveDelAsk, delKey ? s_rows[s_list.selectedEntry].level : 0, delKey, delRepeat,
                              key != Input::KC_NONE || presses);
    if ( delStep == SaveSafety::DK_GIVE_UP )
    {
        Log(fmt::sprintf("saved games: deleting the save of mission %d given up (another key)", s_saveDelAsk));
        s_saveDelAsk = 0;
        if ( s_mode == MODE_SAVES )
            SetMessage(Adv(SaveListHint()), false);
    }
    if ( typed && s_rows[s_list.selectedEntry].kind == ROW_CHAT )
        CoopChat::Focus();   // the system's committed text comes to the chat line whole while it is chosen
    // VR: a right click (grip, B) on a value row steps it back (Left on the desktop); the row under the pointer is chosen
    const int rightAt = VrUi() && (inpt->ClickInf.flag & TClickBoxInf::FLAG_RM_DOWN) ? RowAt(inpt->ClickInf.move.ScreenPos) : -1;
    // Back, Esc, B, Start: they win over Enter / A in the same poll; a held Esc's repeats step back no further
    const bool backPressed = (presses & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START))) || key == Input::KC_ESCAPE;
    const bool backRepeat = key == Input::KC_ESCAPE && !(presses & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START))) &&
                            NC_STACK_winp::LastHitWasRepeat();
    if ( s_ask != ASK_NONE && s_mode == MODE_LOBBY )
    {
        // a question is open: only its answers are chosen and answered, and Back gives the safe one (no campaign switch,
        // no paste, no copy behind it)
        if ( backPressed )
        {
            if ( LobbyGuard::BackTakes(backPressed, backRepeat) )
                Back(yw);
        }
        else if ( presses & ((1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP)) || key == Input::KC_UP )
            MoveSelection(-1);
        else if ( presses & ((1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN)) || key == Input::KC_DOWN )
            MoveSelection(1);
        else if ( presses & (1u << PadRemap::BTN_A) || key == Input::KC_RETURN || key == Input::KC_NUMENTER || key == Input::KC_SPACE )
        {
            const bool repeat = !(presses & (1u << PadRemap::BTN_A)) && NC_STACK_winp::LastHitWasRepeat();
            if ( s_fresh.Takes(s_pageFrame, repeat) )
                Activate(yw, s_list.selectedEntry, 0);
            else if ( !repeat )
                Log("Enter / A right after the question opened: not taken (a fresh press answers)");
        }
    }
    else if ( backPressed && LobbyGuard::BackTakes(backPressed, backRepeat) && !typed )
        Back(yw);
    else if ( backPressed && backRepeat )
        ;   // (a held Esc: one step back only)
    else if ( rightAt >= 0 )
    {
        if ( rightAt < (int)s_rows.size() && Selectable(s_rows[rightAt]) )
        {
            SelectRow(rightAt);
            Log(fmt::sprintf("right click on row %d: a value back", rightAt));
            Activate(yw, rightAt, -1);
        }
    }
    else if ( ((typed && s_rows[s_list.selectedEntry].kind == ROW_CHAT) ||
               (s_mode == MODE_LOBBY && !VrUi() && s_sub == SUB_NONE && s_ask == ASK_NONE)) &&
              (key == Input::KC_PGUP || key == Input::KC_PGDOWN ||
               (presses & ((1u << PadRemap::BTN_LEFTSHOULDER) | (1u << PadRemap::BTN_RIGHTSHOULDER)))) )
        CoopChat::Scroll(key == Input::KC_PGUP || (presses & (1u << PadRemap::BTN_LEFTSHOULDER)) ? kChatRows : -kChatRows);
    else if ( typed && s_rows[s_list.selectedEntry].kind == ROW_CHAT && (inpt->chr || key == Input::KC_BACKSPACE) )
    {
        if ( key == Input::KC_BACKSPACE )
            CoopChat::Backspace();
        else
            CoopChat::Typed((uint8_t)inpt->chr);
        EditStarted();
    }
    else if ( delKey )
    {
        if ( delStep == SaveSafety::DK_ASK || delStep == SaveSafety::DK_DELETE )
            SaveDeleteKey(yw, s_rows[s_list.selectedEntry], delStep == SaveSafety::DK_DELETE);
    }
    else if ( !typed && s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_list.selectedEntry < (int)s_rows.size() &&
              s_rows[s_list.selectedEntry].kind == ROW_UPNP && (inpt->chr == 'c' || inpt->chr == 'C' || (presses & (1u << PadRemap::BTN_X))) )
        UpnpCopy();   // the router row: C (the controller's X) copies the address friends type
    else if ( !typed && s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_list.selectedEntry < (int)s_rows.size() &&
              s_rows[s_list.selectedEntry].kind == ROW_INVITE && (inpt->chr == 'c' || inpt->chr == 'C' || (presses & (1u << PadRemap::BTN_X))) )
        InviteCopy();   // the invite code's row: C (the controller's X) copies the code
    else if ( !typed && s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_list.selectedEntry < (int)s_rows.size() &&
              s_rows[s_list.selectedEntry].kind == ROW_INVITE &&
              (inpt->chr == 's' || inpt->chr == 'S' || (presses & (1u << PadRemap::BTN_RIGHTSHOULDER))) )
        InviteShorter(yw);   // ... S (the controller's RB): the IPv4 and IPv6 code or the shorter IPv4 one
    else if ( !typed && s_mode == MODE_JOIN && ((s_list.selectedEntry < (int)s_rows.size() && s_rows[s_list.selectedEntry].kind == ROW_REPLY) ||
                                                (s_gp.active && !s_gp.code.empty() && !VrUi())) &&
              (inpt->chr == 'c' || inpt->chr == 'C' || (presses & (1u << PadRemap::BTN_X))) )
        GuestReplyCopy();   // the guest's reply: C (the controller's X) copies it, whichever row is chosen during the reply step
    else if ( !typed && s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_list.selectedEntry < (int)s_rows.size() &&
              s_rows[s_list.selectedEntry].kind == ROW_PUNCH && pasteChord )
    {
        // a friend's reply pasted on the host's row (as anywhere on the lobby: HostPasteReply)
        HostPasteReply(yw, "the Network (advanced) row");
        s_fresh.Changed(s_pageFrame);
        Rebuild(yw);
    }
    else if ( !typed && s_mode == MODE_LOBBY && s_role == ROLE_HOST && pasteChord )
    {
        // Ctrl+V anywhere on the host's lobby (no typed row chosen): a friend's reply is taken right here
        HostPasteReply(yw, "the lobby");
        s_fresh.Changed(s_pageFrame);
        Rebuild(yw);
    }
    else if ( !typed && s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_punchOn && s_list.selectedEntry < (int)s_rows.size() &&
              (s_rows[s_list.selectedEntry].kind == ROW_PUNCH || s_rows[s_list.selectedEntry].kind == ROW_REPLY_INPUT) && (key == Input::KC_BACKSPACE ||
              (inpt->chr && inpt->chr != ' ' && (inpt->chr == '-' || InviteCode::SymbolValue((char)inpt->chr) >= 0))) )
    {
        // a friend's reply code typed on the host's row (symbols, look-alikes and dashes; Enter takes it); every
        // character still queued comes in this frame too (a slow frame loses none)
        const std::string run = TypedRun(inpt->chr, key == Input::KC_BACKSPACE);
        SelectKind(ROW_REPLY_INPUT);
        EditStarted();
        s_replyText = TypeRun(s_replyText, run, kCodeMax, [](const std::string &t) { return JoinTarget::CodeTextOk(t); });
        Rebuild(yw);
    }
    else if ( typed && s_rows[s_list.selectedEntry].kind == ROW_ADDRESS && pasteChord )
    {
        // paste (Ctrl+V; macOS also Cmd+V: src/winp.cpp judges the chord on its key-down event with the layout's own
        // V) into the box in its mode, only while the join box is chosen: the clipboard's text cleaned and bounded
        // (src/invite_code.h CleanPaste: codes lose their whitespace, addresses are trimmed and refused with whitespace
        // inside; in code mode typographic dashes read as '-'); text the box does not take empties it and says so, so
        // Enter cannot go on with an older text
        char *clip = SDL_GetClipboardText();
        const InviteMessage::Result m = clip ? InviteMessage::Find(clip) : InviteMessage::Result();
        if ( clip && m.found != InviteMessage::NONE )
        {
            // an invite message, its link or its code: the code goes to the invite box (the box's mode follows)
            SDL_free(clip);
            clip = nullptr;
            s_joinFailed = false;
            if ( m.found == InviteMessage::FOUND )
            {
                s_joinCode = true;
                s_codeText = m.code.substr(0, kCodeMax);
                InviteSource(FROM_PASTE, m.name);   // (usage stats, opt-in: pasted, not from a link)
                s_fresh.Changed(s_pageFrame);   // a held Enter / A does not take it
                SetMessage(std::string(), false);
                s_editing = false;
                s_pasteFound = true;   // (Connect is chosen once the rows are built again, below)
                Log(fmt::sprintf("paste into the join box: an invite (%s)", m.name.empty() ? "no callsign" : "with the host's callsign"));
            }
            else
            {
                // refused: the box is emptied, so Connect cannot go on with the invite it held before
                (s_joinCode ? s_codeText : s_address).clear();
                InviteSource(FROM_TYPED);
                SetMessage(Adv(m.found == InviteMessage::TWO ? Locale::ADV_ST_PASTE_TWO : Locale::ADV_ST_PASTE_LONG), true);
                Log(m.found == InviteMessage::TWO ? "paste into the join box: two different invites (refused)"
                                                  : "paste into the join box: too long for an invite (refused)");
            }
        }
        if ( clip )
        {
            // an invite code pasted into the address box goes to the code box (Join with: Invite code): it is never kept
            // as an address (src/join_target.h CodeLike)
            std::string t;
            if ( !s_joinCode && InviteCode::CleanPaste(clip, kCodeMax, true, JoinTarget::CodeTextOk, &t) && JoinTarget::CodeLike(t) )
            {
                s_joinCode = true;
                s_address.clear();
                Log("paste into the address box: an invite code, moved to the invite code box (Join with is now Invite code)");
            }
            std::string &field = s_joinCode ? s_codeText : s_address;
            const bool ok = InviteCode::CleanPaste(clip, s_joinCode ? kCodeMax : kAddressMax, s_joinCode,
                                                   s_joinCode ? JoinTarget::CodeTextOk : JoinTarget::AddressTextOk, &t);
            SDL_free(clip);
            InviteSource(FROM_TYPED);   // a plain text pasted: no invite message's callsign or origin goes with it
            if ( ok )
            {
                field = t;
                s_joinFailed = false;
                SetMessage(std::string(), false);
                EditStarted();   // (a plain text: the player may go on typing in it)
                Log(fmt::sprintf("paste into the %s box (%d characters)", s_joinCode ? "invite code" : "address", (int)t.size()));
            }
            else
            {
                field.clear();
                SetMessage(Adv(Locale::ADV_INVITE_PASTE_BAD), true);
                Log(fmt::sprintf("paste into the %s box: refused (not text the box takes)", s_joinCode ? "invite code" : "address"));
            }
        }
        Rebuild(yw);
        if ( s_pasteFound )
            ChooseRow(ROW_CONNECT, "an invite pasted");   // the box is filled: Connect is the row to press
        s_pasteFound = false;
    }
    else if ( typed && (inpt->chr || key == Input::KC_BACKSPACE) )
    {
        const std::string run = TypedRun(inpt->chr, key == Input::KC_BACKSPACE);
        if ( s_rows[s_list.selectedEntry].kind == ROW_CALLSIGN )
        {
            if ( !s_nameEdit.active ) s_nameEdit.Begin(s_callsign);
            s_nameEdit.Type(run);
            if ( s_msg == Adv(Locale::ADV_FIELD_EMPTY) && !s_nameEdit.text.empty() ) SetMessage({}, false);
        }
        else
        {
            std::string &field = s_joinCode ? s_codeText : s_address;
            // A saved link is one item, not editable secret text. Replace offered or pasted invitations
            // on the first valid key. Backspace clears the whole offer. Invalid keys leave its origin intact.
            const bool replace = s_joinCode && (s_invitePasted || !Meet::Room(field).empty());
            const std::string next = TypeRun(replace ? std::string() : field, run, s_joinCode ? kCodeMax : kAddressMax,
                [](const std::string &value) { return s_joinCode ? JoinTarget::CodeTextOk(value) : AddressOk(value); });
            const bool changed = replace ? !next.empty() || run.find('\b') != std::string::npos : next != field;
            if ( changed )
            {
                field = next;
                InviteSource(FROM_TYPED);
            }
            if ( changed && s_msgError )
            {
                s_joinFailed = false;
                SetMessage(std::string(), false);
            }
        }
        EditStarted();
        Rebuild(yw);
    }
    else if ( presses & ((1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP)) || key == Input::KC_UP )
    {
        if ( FinishName(yw) ) MoveSelection(-1);
        LanPlayerChose();   // lanfind hook: the player chose this row
    }
    else if ( presses & ((1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN)) || key == Input::KC_DOWN )
    {
        if ( FinishName(yw) ) MoveSelection(1);
        LanPlayerChose();
    }
    else if ( presses & (1u << PadRemap::BTN_DPLEFT) || key == Input::KC_LEFT )
        Activate(yw, s_list.selectedEntry, -1);
    else if ( presses & (1u << PadRemap::BTN_DPRIGHT) || key == Input::KC_RIGHT )
        Activate(yw, s_list.selectedEntry, 1);
    else if ( presses & (1u << PadRemap::BTN_A) || key == Input::KC_RETURN || key == Input::KC_NUMENTER || (key == Input::KC_SPACE && !typed) )
    {
        // only a fresh press acts: a held key's repeats, and a press read before a new page, offer or paste could be
        // seen, do nothing (src/fresh_press.h; the controller's A comes as edges, never repeated)
        const bool repeat = !(presses & (1u << PadRemap::BTN_A)) && NC_STACK_winp::LastHitWasRepeat();
        if ( s_fresh.Takes(s_pageFrame, repeat) )
            Activate(yw, s_list.selectedEntry, 0);
        else if ( !repeat )
            Log("Enter / A right after the page changed: not taken (a fresh press acts)");
    }
    else if ( presses & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START)) || key == Input::KC_ESCAPE )
        Back(yw);
    else if ( s_role == ROLE_HOST && s_mode == MODE_LOBBY && (key == Input::KC_TAB || (presses & (1u << PadRemap::BTN_Y))) )
        MapCampaign(yw);   // the next open campaign (as on the shared map)

    if ( s_open )
    {
        // the list's own mouse handling runs for its click box, but the choice and the click are the page's
        // (PointerRows): the list's drag rule chose its top or bottom row when a held pointer left the rows, and it
        // lost a click whose press and release came in the same frame
        const int keyed = s_list.selectedEntry;
        inpt->KbdLastHit = Input::KC_NONE;
        s_list.InputHandle(yw, inpt);
        s_list.listFlags &= ~GuiList::GLIST_FLAG_SEL_DONE;
        SelectRow(keyed);
        PointerRows(yw, inpt);
    }
    if ( s_open )
    {
        s_list.firstShownEntries = 0;
        s_list.Formate(yw);
    }
    if ( s_open && s_list.selectedEntry != before )
    {
        Log(fmt::sprintf("row %d", s_list.selectedEntry));
        // off the chat line: its field loses the keyboard at once (a key typed now goes to the row now chosen)
        if ( before >= 0 && before < (int)s_rows.size() && s_rows[before].kind == ROW_CHAT )
            CoopChat::Unfocus();
    }
    ClearInput(inpt);
}


namespace
{
bool ReadBytes(const std::string &path, std::string *out)
{
    out->clear();
    FSMgr::FileHandle *f = uaOpenFileAlloc(path, "rb");
    if ( !f )
        return false;
    char buf[8192];
    size_t got;
    while ( (got = f->read(buf, sizeof(buf))) > 0 && out->size() < (32u << 20) )
        out->append(buf, got);
    delete f;
    return true;
}

uint32_t Fnv(uint32_t h, const std::string &s)
{
    for ( unsigned char c : s )
        h = (h ^ c) * 16777619u;
    return h;
}
}

uint32_t MissionDataSum(NC_STACK_ypaworld *yw, const std::string &levelFile, bool *ok)
{
    *ok = true;
    std::string text;
    if ( !ReadBytes(levelFile, &text) )
    {
        *ok = false;
        return 0;
    }
    // what the shared loader reads beside the level file: map pictures named by typ/own/hgt/blg (stock missions carry
    // their maps in the level file itself), the level's prototype script and the start script (with their includes)
    struct Item { std::string path; bool script; };
    std::vector<Item> items;
    items.push_back({yw->_initScriptFilePath, true});
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t end = text.find('\n', at);
        if ( end == std::string::npos )
            end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        const size_t semi = line.find(';');
        if ( semi != std::string::npos )
            line.resize(semi);
        const size_t eq = line.find('=');
        if ( eq == std::string::npos )
            continue;
        std::string key = line.substr(0, eq), val = line.substr(eq + 1);
        auto trim = [](std::string &v) {
            const size_t a = v.find_first_not_of(" \t\r");
            if ( a == std::string::npos ) { v.clear(); return; }
            v = v.substr(a, v.find_last_not_of(" \t\r") - a + 1);
        };
        trim(key);
        trim(val);
        for ( char &c : key )
            c = (char)tolower((unsigned char)c);
        const size_t sp = val.find_first_of(" \t");
        if ( sp != std::string::npos )
            val.resize(sp);
        if ( val.empty() )
            continue;
        if ( key == "typ" || key == "own" || key == "hgt" || key == "blg" )
            items.push_back({val.find(':') != std::string::npos ? val : "levels:" + val, false});
        else if ( key == "script" )
            items.push_back({val, true});
    }
    uint32_t h = 2166136261u;
    for ( const Item &it : items )
    {
        std::string bytes;
        if ( !ReadBytes(it.path, &bytes) )
        {
            printf("[COOP] mission data: %s cannot be read\n", it.path.c_str());
            fflush(stdout);
            *ok = false;
            return 0;
        }
        h = Fnv(h, it.path);
        if ( it.script )
        {
            bool complete = true;
            const uint32_t sum = NetFingerprint::Compute(it.path, std::vector<std::string>(),
                                                         [](const std::string &n, std::string *c) { return ReadBytes(n, c); }, &complete);
            h = (h ^ sum) * 16777619u;
        }
        else
            h = Fnv(h, bytes);
    }
    return h;
}

namespace
{

// a guest in its lobby: into the host's campaign once its manifest is held (its READY taken back first), told when it
// cannot play it; its data check goes once it is in the host's campaign
void GuestCampaignFrame(NC_STACK_ypaworld *yw)
{
    const int want = CoopManifestNet::GuestWantsCampaign();
    const uint32_t held = CoopManifestNet::GuestHeldId();
    if ( want >= 0 && !s_dirty && s_switchFailedFor != held )
    {
        if ( g_netShared.myReady )
            SendReady(yw, false);
        if ( SwitchCampaign(yw, want, "the host's campaign") )
        {
            CoopManifestNet::GuestSwitched(yw);
            SetMessage(Fill(Locale::ADV_MAN_SWITCHED, CoopManifestNet::CampaignName(want)), false);
            yw_NetSharedRecheck(yw);
        }
        else
        {
            // still in its own campaign (the switch was undone): the host learns it cannot play this one
            s_switchFailedFor = held;
            CoopManifestNet::GuestCannotSwitch(yw);
            SetMessage(Adv(Locale::ADV_MAN_SWITCH_FAILED), true);
        }
    }
    // a READY given on another campaign state than the newest one told of goes back (a newer one is coming), also when
    // the new one arrived whole in one update (the manifest held is not the one the READY was given on)
    if ( g_netShared.myReady && (!CoopManifestNet::GuestCurrent() || CoopManifestNet::GuestHeldId() != s_readyManifest) )
    {
        Log(fmt::sprintf("READY taken back: the host's campaign state changed (READY on manifest %u, now %u)", s_readyManifest,
                         CoopManifestNet::GuestHeldId()));
        SendReady(yw, false);
    }
    const int miss = CoopManifestNet::GuestMissing();
    if ( miss && s_missingShown != held )
    {
        s_missingShown = held;
        if ( g_netShared.myReady )
            SendReady(yw, false);
        ShowCampaignWarning(miss);
        Log(fmt::sprintf("the host's campaign %s cannot be played here (%s): this computer goes back to the main menu when "
                         "the mission starts, nothing is downloaded",
                         CoopManifestNet::CampaignName(CoopManifestNet::GuestHeld().campaign), CoopManifest::RefusalName(miss)));
    }
    else if ( !miss && s_missingShown && held && held != s_missingShown && !CoopManifestNet::GuestNewerAnnounced() )
    {
        // the host went on to a campaign this computer can play: its warning goes (a notice shown since stays)
        if ( s_msg == s_missingLine )
            SetMessage(std::string(), false);
        Log(fmt::sprintf("the host's campaign (manifest %u) can be played here: the warning about manifest %u is gone", held,
                         s_missingShown));
        s_missingShown = 0;
        s_missingLine.clear();
    }
    if ( CoopManifestNet::GuestCurrent() && CoopManifestNet::TakeCrcWaiting() )
        yw_NetSharedRecheck(yw);
}


// ---- a join without router setup, each frame while it waits (Join started it)
// The guest's lines while its reply code is shown: what to do and the seconds left; under it the copy's result for a
// while, then (kGuestQuietHintMs after the code was shown, nothing from the host's game) that a host that quit sends
// nothing and Esc stops the wait. The log says once when the hint shows
void GuestWaitLine(NC_STACK_ypaworld *yw)
{
    (void)yw;
    const uint32_t now = SDL_GetTicks();
    const uint32_t gone = now - s_gp.startedAt;
    const int left = gone >= NetPunch::kGuestWaitMs ? 0 : (int)((NetPunch::kGuestWaitMs - gone + 999) / 1000);
    std::string second;
    if ( !s_gp.copied.empty() && now - s_gp.copiedAt < 10000 )
        second = CopiedShown(s_gp.copied, s_gp.copiedValue);
    else if ( !s_gp.seenPunches && now - s_gp.shownAt >= NetPunch::kGuestQuietHintMs )
    {
        second = Adv(Locale::ADV_PUNCH_GUEST_QUIET);
        if ( !s_gp.quietTold )
            Log(fmt::sprintf("joining over the internet: nothing from the host's game %d s after the reply code was shown (%d s left)",
                             (int)((now - s_gp.shownAt) / 1000), left));
        s_gp.quietTold = true;
    }
    if ( VrUi() )
        SetMessage(fmt::sprintf(Adv(Locale::ADV_PUNCH_GUEST_WAIT), left), false, second.empty() ? std::string(" ") : second);
    else   // the status line says the numbered steps and the time left (CoopStatus P_JOIN): only the note goes here
        SetMessage(second.empty() ? std::string(" ") : second, false);
}

void GuestPunchEnd(NC_STACK_ypaworld *yw, bool cancelled)
{
    const bool shown = !s_gp.code.empty();
    s_visiting = false;
    if ( !s_gp.shortCode.empty() ) Meet::Stop();
    const bool punchCame = s_gp.seenPunches != 0;   // the host's punch reached this game (not a forwarded host's direct answer)
    const std::string key = s_gp.plain ? s_gp.joinKey : InviteCode::KeyText(s_gp.key);
    s_gp = GuestPunch();
    StunReset();
    const bool in = JoinDone(yw, key, shown && !cancelled);   // (stopped by the player: no "host gone" line)
    if ( in )
    {
        s_joinedPunched = punchCame;
        SetMessage(std::string(), false);
        ShowMode(yw, MODE_LOBBY);
        return;
    }
    if ( cancelled )
        SetMessage(std::string(), false);
    if ( s_stage != ST_AFTER )
        BaseDrop();   // the join's campaign copy (ROW_CONNECT took it); never in the middle of a session
    Rebuild(yw);
}

void GuestPunchCancel(NC_STACK_ypaworld *yw)
{
    Log("joining over the internet: stopped by the player");
    UsageStats::CoopJoinEnd("cancelled");   // usage stats (opt-in)
    yw->_netDriver->ConnectCancel();
    GuestPunchEnd(yw, true);
}

// Reserve the actual game socket before asking STUN. No host packets
// leave until the helper has returned a checked candidate and join key.
void MeetGuestFrame(NC_STACK_ypaworld *yw)
{
    auto *driver = yw->_netDriver;
    if ( !s_gp.stunDone )
    {
        driver->ProbeJoinFrame();
        if ( s_gp.ask4 && !StunStep(yw, "short invite") ) return;
        s_gp.stunDone = true;
        if ( s_stunGood.ok && ReplyCode::OutsideAddress(s_stunGood.ip, s_stunGood.port, PunchLoopbackOk()) )
        {
            s_gp.outside.ip = s_stunGood.ip;
            s_gp.outside.port = s_stunGood.port;
        }
        const auto local = driver->Reply6();
        if ( ReplyCode::Outside6(local, false) ) s_gp.outside.six = local;
        Meet::Join(driver->JoinIdent(), s_gp.shortCode, s_gp.outside);
        return;
    }
    const Meet::Result r = Meet::Poll();
    if ( r.state == Meet::Knocking ) { s_visiting = true; return; }
    s_visiting = false;
    if ( r.state == Meet::Asking ) return;
    if ( r.state != Meet::Joined )
    {
        UsageStats::CoopJoinEnd(r.state == Meet::Version ? "version" : r.state == Meet::Full ? "full" :
                                r.state == Meet::Expired ? "stale_invite" : r.state == Meet::NoAnswer ? "no_answer" : "other");
        driver->ConnectCancel();
        GuestPunchEnd(yw, true);
        s_joinFailed = true;
        s_retryHelps = false;
        ChooseRow(ROW_ADDRESS, "short invite unavailable");
        if ( r.state == Meet::Version )
        {
            const auto e = CoopStatus::Explain(CoopStatus::F_VERSION, s_inviteName, CleanLabel(r.version, 16),
                                               Common::VersionText(), (int)NetPort(), NetSeats::kSeats);
            SetMessage(Said(e.head), true, Said(e.advice));
        }
        else
            SetMessage(Adv(r.state == Meet::Refused ? Locale::ADV_RETURN_NO :
                           r.state == Meet::Away ? Locale::ADV_RETURN_AWAY :
                           r.state == Meet::NoAnswer ? Locale::ADV_RETURN_TIMEOUT :
                           r.state == Meet::Expired ? Locale::ADV_MEET_EXPIRED :
                           r.state == Meet::Full ? Locale::ADV_MEET_FULL :
                           r.state == Meet::Busy ? Locale::ADV_MEET_BUSY : Locale::ADV_MEET_ASK_LONG), true);
        Log("short invite unavailable: the join box stays open");
        return;
    }
    const Meet::Address &a = r.host;
    auto &target = s_pending.res;
    target.kind = JoinTarget::CODE;
    target.keyed = true;
    target.key = s_gp.key = r.key;
    target.host = s_pending.host = a.ip ? InviteCode::IPv4Text(a.ip) : std::string();
    target.port = a.port;
    target.has6 = a.six.Is6();
    target.addr6 = a.six;
    s_pending.key = InviteCode::KeyText(r.key);
    target.home = VerifiedHome(a);
    driver->SetJoinSecret(s_pending.key);
    driver->SetConnectPort(a.port);
    driver->SetConnect6(target.has6 ? &a.six : nullptr);
    driver->SetConnectHome(target.home, true);
    s_gp.resolving = false;
    if ( !driver->ConnectBegin(target.host, NetPunch::kGuestWaitMs) )
    {
        driver->ConnectCancel();
        GuestPunchEnd(yw, false);
        SetMessage(Adv(Locale::ADV_MEET_ASK_LONG), true);
        return;
    }
    s_gp.startedAt = s_gp.postedAt = SDL_GetTicks();
    // On a verified local subnet the transport races the home and
    // outside addresses. Keep its existing home timeout and guidance.
    s_gp.home = target.home;
    s_gp.sameHome = s_gp.home != 0;
    s_gp.homeAt = s_gp.startedAt;
    s_gp.posted = r.posted && !s_gp.sameHome;
    const auto local = driver->Reply6();
    if ( ReplyCode::Outside6(local, PunchLoopbackOk()) ) s_gp.six = local;
    Log(r.posted ? "short invite: details exchanged, joining" : "short invite: direct join only");
}

void GuestPunchFrame(NC_STACK_ypaworld *yw)
{
    if ( s_gp.resolving )
    {
        MeetGuestFrame(yw);
        return;
    }
    UserData *u = yw->_GameShell;
    const int r = yw->_netDriver->ConnectStep();
    if ( r > 0 )
    {
        if ( yw->_netDriver->ConnectHomeChosen() )
            Log("joining: the host's game answered on the home network");
        else if ( !s_gp.code.empty() )
            Log("joining over the internet: the host's game answered over the opened way");
        u->ConnectedToServer();
        GuestPunchEnd(yw, false);
        return;
    }
    if ( r < 0 )
    {
        GuestPunchEnd(yw, false);
        // "Try again" chosen only when the same press can work; else the box (JoinDone chose it: a new invite goes there)
        if ( s_mode == MODE_JOIN && s_retryHelps )
            for ( size_t i = 0; i < s_rows.size(); i++ )
                if ( s_rows[i].kind == ROW_CONNECT )
                    SelectRow((int)i);
        return;
    }
    if ( s_gp.plain )
        return;
    const uint32_t seen = yw->_netDriver->PunchesSeen();
    if ( seen && !s_gp.seenPunches )
        Log("joining over the internet: the host's game reached this one (its punch came)");
    s_gp.seenPunches = seen;
    if ( s_gp.posted )
    {
        // Keep the current handshake and socket alive during a second
        // exchange. Never change the destination of a running join.
        const uint32_t now = SDL_GetTicks();
        if ( now - s_gp.postedAt < 10000 ) return;
        if ( !s_gp.postedTwice && Meet::Room(s_gp.shortCode).empty() )
        {
            Meet::Join(yw->_netDriver->JoinIdent(), s_gp.shortCode, s_gp.outside);
            s_gp.postedTwice = true;
            s_gp.postedAt = now;
            Log("short invite: no handshake yet, posting once more");
            return;
        }
        s_gp.posted = false;
        Meet::Stop();
        Log("short invite: no handshake, switching to manual reply");
    }
    if ( !s_gp.code.empty() )
    {
        GuestWaitLine(yw);   // the time left, counted down; after a while the hint that a host that quit sends nothing
        return;
    }
    if ( s_gp.noWay )
    {
        // the direct join keeps its old time limit; then the line why no reply code can help
        if ( (uint32_t)(SDL_GetTicks() - s_gp.startedAt) < (uint32_t)NC_STACK_windp::CONF_CONN_WAIT )
            return;
        const int line = s_gp.noWay;
        Log("joining over the internet: no direct answer within the plain join's time either");
        yw->_netDriver->ConnectCancel();
        GuestPunchEnd(yw, true);
        SetMessage(Adv(line), true);
        return;
    }
    // this computer's outside address is asked as soon as the join starts (not only once the direct try got no answer):
    // the same outside address as the invite's means one home, and the host is looked for on the home network instead
    if ( s_gp.ask4 && !s_gp.stunDone && StunStep(yw, "joining") )
    {
        s_gp.stunDone = true;
        bool otherHome = false;
#ifdef UA_TEST_HOOKS
        // test builds: two games on one computer share its outside address; UA_TEST_OTHER_HOME=1 makes this guest a
        // friend outside the host's home all the same (the reply step can then be run through on one computer)
        otherHome = getenv("UA_TEST_OTHER_HOME") != nullptr;
#endif
        // (no transport to ask from is not "no internet": the home address stays held then)
        const bool answered = s_stunVerdict != ZNDNet::Stun::Probe::NONE || s_stunNoTransport || otherHome;
        const bool release = s_gp.decision.Verdict(answered, s_stunGood.ok && !otherHome ? s_stunGood.ip : 0);
        const HomeJoin::Place where = s_gp.decision.place;
        if ( release && where == HomeJoin::OFFLINE )
        {
            // no outside address could be learned: no internet here, so the friends can only meet on a home network; the
            // invite's home-network address is tried as well (same race, same join key), the reply step never shown
            s_gp.sameHome = true;
            s_gp.offline = true;
            s_gp.homeAt = SDL_GetTicks();
            yw->_netDriver->ConnectReleaseHome();
            Log(fmt::sprintf("joining: no outside address could be learned (no internet here?); looking for the host's game on the home "
                             "network (%s) as well, no reply code", LogMask::V4(s_gp.home)));
        }
        else if ( where == HomeJoin::SAME )
        {
            s_gp.sameHome = true;
            s_gp.homeAt = SDL_GetTicks();
            if ( release )
            {
                yw->_netDriver->ConnectReleaseHome();
                Log(fmt::sprintf("joining: this computer's outside address is the invite's: the host seems to be in this home; looking for its "
                                 "game on the home network (%s) as well, no reply code", LogMask::V4(s_gp.home)));
            }
            else
            {
                // an invite without the home-network address: only the direct way (some routers pass it back in)
                s_gp.noWay = Locale::ADV_HJ_HOME_NOADDR;
                Log("joining: this computer's outside address is the invite's: the host seems to be in this home, but the invite holds no "
                    "home-network address; the direct join goes on, no reply code");
            }
        }
    }
    if ( s_gp.sameHome && s_gp.home )
    {
        const HomeJoin::Stage st = HomeJoin::StageAt(SDL_GetTicks() - s_gp.homeAt);
        if ( st == HomeJoin::SLOW && !s_gp.homeSlowTold )
        {
            s_gp.homeSlowTold = true;
            SetMessage(Adv(Locale::ADV_HJ_HOME_CHECK), false);   // (what to check, under the list; the status line counts on)
            Log(fmt::sprintf("joining: nothing from the host's game on the home network after %d s", (int)(HomeJoin::kSlowMs / 1000)));
        }
        if ( st == HomeJoin::GIVE_UP )
        {
            Log(fmt::sprintf("joining: the host's game did not answer on the home network within %d s: stopped", (int)(HomeJoin::kGiveUpMs / 1000)));
            yw->_netDriver->ConnectCancel();
            GuestPunchEnd(yw, true);
            SetMessage(Adv(Locale::ADV_HJ_HOME_FAIL), true, Adv(Locale::ADV_HJ_HOME_FAIL_DO));
            for ( size_t i = 0; i < s_rows.size(); i++ )
                if ( s_rows[i].kind == ROW_CONNECT )
                    SelectRow((int)i);   // "Try again"
        }
        return;   // (never a reply code in one home)
    }
    if ( s_gp.noWay )
        return;   // (the same home without a home-network address: handled above on the next frames)
    if ( (uint32_t)(SDL_GetTicks() - s_gp.startedAt) < NetPunch::kGuestStunAfterMs || !s_gp.code.empty() )
        return;
    // IPv6 uses the source address and port of the actual join socket. Only an
    // outside IPv4 candidate needs discovery, and its failure never erases IPv6.
    if ( s_gp.ask4 && !s_gp.stunDone )
        return;
    ReplyCode::Code reply;
    reply.six = s_gp.six;
    if ( s_gp.ask4 && s_stunGood.ok && ReplyCode::OutsideAddress(s_stunGood.ip, s_stunGood.port, PunchLoopbackOk()) )
    {
        reply.ip = s_stunGood.ip;
        reply.port = s_stunGood.port;
    }
    s_gp.code = ReplyCode::Encode(reply, s_gp.key, PunchLoopbackOk());
    if ( !s_gp.code.empty() )
    {
        Log(fmt::sprintf("joining over the internet: no direct answer; reply code shown (%s), waiting up to %d s for the host",
                         ReplyCode::LogText(reply), (int)(NetPunch::kGuestWaitMs / 1000)));
        s_gp.shownAt = SDL_GetTicks();
        GuestWaitLine(yw);
        Rebuild(yw);
        for ( size_t i = 0; i < s_rows.size(); i++ )
            if ( s_rows[i].kind == ROW_REPLY )
                SelectRow((int)i);
        return;
    }
    // the router changes its port per destination, or no STUN server answered: no reply code can work from here. The
    // direct join goes on to the plain join's time limit (a forwarded host's answer may still come)
    const bool changes = s_stunVerdict == ZNDNet::Stun::Probe::CHANGES;
    s_gp.noWay = changes ? Locale::ADV_PUNCH_GUEST_CHANGES : Locale::ADV_PUNCH_NO_SERVER;
    Log(fmt::sprintf("joining over the internet: no reply code can work from here; the direct join goes on up to %d s",
                     (int)(NC_STACK_windp::CONF_CONN_WAIT / 1000)));
}

void GuestReplyCopy()
{
    const bool ok = !s_gp.code.empty() && SDL_SetClipboardText(s_gp.code.c_str()) == 0;
    Log(ok ? std::string("reply code: copied") : std::string("reply code: could not be copied"));
    s_gp.copied = ok ? Fill(Locale::ADV_UPNP_COPIED, s_gp.code) : Adv(Locale::ADV_INVITE_COPY_FAILED);
    s_gp.copiedValue = ok ? s_gp.code : std::string();
    s_gp.copiedAt = SDL_GetTicks();
    s_gp.copyOk = s_gp.copyOk || ok;
}

void HostLobbyLimits(NC_STACK_ypaworld *yw);
void GoWaitFrame(NC_STACK_ypaworld *yw);
std::string SeatsLine();
}

void Frame(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    if ( !u )
        return;
    {
        // a co-op diagnostics file written since the last frame (on a worker): where it is
        std::string done;
        if ( s_open && CoopDiag::TakeResult(&done) )
        {
            SetMessage(done, false);
            BuildRows(yw);
        }
    }
    // the host's router port forwarding: the worker's answers and the time limit (src/net_helper_game.h); the result on
    // the lobby's message line. Not the host (any more): the forwarding ends (no-op when it never started)
    if ( s_role != ROLE_HOST )
        NetHelpGame::HostEnded();
    if ( NetHelpGame::Frame() && s_open && s_mode == MODE_LOBBY && s_role == ROLE_HOST )
    {
        if ( s_sub == SUB_NET )
            UpnpMessage(yw);   // (the router's answer is told on the Network page only: elsewhere it never reads as an error)
        BuildRows(yw);
    }
    Versus::Tick(yw);
    LanFrame(yw);   // lanfind hook: the host's answers, Join a friend's list
    // internet without router setup: a guest's join waiting for its host; the host's asking and punch in its lobby
    if ( s_gp.active )
    {
        GuestPunchFrame(yw);
        return;
    }
    if ( s_role == ROLE_HOST && s_stage == ST_LOBBY && s_punchOn )
        HostPunchFrame(yw);
    if ( s_role == ROLE_HOST && s_stage == ST_LOBBY )
        HostStatsFrame(yw);   // (every lobby frame, whatever the page draws or a notice covers)
    MeetHostFrame(yw);
    if ( s_autoCopy && s_role == ROLE_HOST && s_stage == ST_LOBBY &&
         (s_meetState != Meet::Asking || SDL_GetTicks() - s_hostedAt >= 8000) &&
         (HostReach(yw) != NetPunch::REACH_CHECKING || (uint32_t)(SDL_GetTicks() - s_hostedAt) >= 8000) )
    {
        s_autoCopy = false;
        CopyInviteMessage("invite a friend");
    }
    {
        std::string who, ident;
        if ( s_role == ROLE_HOST && yw->_netDriver->TakeVersionRefusal(&who, &ident) )
        {
            NetJoin::Ident id;
            const std::string ver = NetJoin::ParseIdent(ident, &id) && !id.version.empty() ? CleanLabel(id.version, 16)
                                                                                          : Adv(Locale::ADV_NET_OLDER_VERSION);
            who = CleanLabel(who, 24);
            HostNote(Said(CoopStatus::VersionTried(who.empty() ? std::string("?") : who, ver)), false, 20000);
            SetMessage(Adv(Locale::ADV_ST_VERSION_DO), false);
            Log("a friend's game of another version was turned away: " + ver);
        }
    }

    // the start came (the guest: the host's start message; the host: its own GO): the mission loads now
    if ( s_role != ROLE_NONE && s_stage != ST_MISSION && s_stage != ST_AFTER && u->envAction.action == EnvAction::ACTION_NETPLAY )
    {
        MissionStarting(yw);
        return;
    }

    // the host's saved game could not be loaded: its lobby again (the session stays), with the reason
    if ( !s_resumeFailMsg.empty() && s_stage == ST_LOBBY && u->EnvMode == ENVMODE_TITLE && yw->_levelInfo.State == TLevelInfo::STATE_MENU )
    {
        u->titel_button->ShowScreen();
        OpenPanelLobby(yw);
        SetMessage(s_resumeFailMsg, true);
        s_resumeFailMsg.clear();
    }

    // a start that could not be built, a session that ended while this game was elsewhere: the page says why
    if ( !s_failMsg.empty() && s_stage == ST_NONE && u->EnvMode == ENVMODE_TITLE && yw->_levelInfo.State == TLevelInfo::STATE_MENU )
    {
        u->titel_button->ShowScreen();
        OpenPanelMenu(yw);
        SetMessage(s_failMsg, true);
        s_failMsg.clear();
    }

    // the host's map goes to every guest binding until confirmed: in the lobby, while the briefing opens or shows and
    // while GO waits
    if ( s_role == ROLE_HOST && (s_stage == ST_LOBBY || s_stage == ST_BRIEF_PENDING || s_stage == ST_BRIEFING || s_stage == ST_GO_WAIT) )
        CoopMap::HostFrame(yw);
    // the host's campaign state to every guest (a new manifest only from a sound state in the lobby); a guest follows it
    if ( s_role == ROLE_HOST && s_stage != ST_NONE && s_stage != ST_AFTER )
        ManifestFrame(yw, s_stage == ST_LOBBY && !s_dirty && !s_restoreFailed);
    if ( s_role == ROLE_GUEST && s_stage == ST_LOBBY )
        GuestCampaignFrame(yw);
    // a guest: the saved game the host offers (the held manifest's): shown in the lobby and said once when it changes
    if ( s_role == ROLE_GUEST && s_stage == ST_LOBBY )
    {
        static uint32_t shownOffer = 0;
        const CoopSave::Offer o = CoopSaveNet::GuestOffer();
        if ( o.id != shownOffer )
        {
            shownOffer = o.id;
            Log(o.id ? fmt::sprintf("the host offers its saved game of mission %d (saved %s, offer %08x)", (int)o.level,
                                    CoopSaveNet::DateText(o.date), o.id)
                     : std::string("the host offers no saved game: a new start"));
            if ( o.id )
                SetMessage(Adv(Locale::ADV_SAVE_GUEST_HINT), false);
            if ( s_open && s_mode == MODE_LOBBY )
                Rebuild(yw);
        }
    }
    // the difficulty this computer shows (a guest: the held manifest's); a change in the lobby is said and shown
    if ( s_role != ROLE_NONE )
    {
        // (the level in bits 0-1, the enemy scaling in bit 2)
        const CoopDifficulty::Options o = CoopDifficultyGame::Shown();
        const int shown = CoopDifficultyGame::ShownKnown() ? o.level | (o.Scaling() ? 4 : 0) : -1;
        if ( shown != s_diffShown )
        {
            if ( s_role == ROLE_GUEST && s_stage == ST_LOBBY && s_diffShown >= 0 && shown >= 0 && (shown & 3) != (s_diffShown & 3) )
                SetMessage(Fill(Locale::ADV_DIFF_SET_GUEST, CoopDifficultyGame::LevelText(shown & 3)), false);
            else if ( s_role == ROLE_GUEST && s_stage == ST_LOBBY && s_diffShown >= 0 && shown >= 0 )
                SetMessage(Fill(Locale::ADV_SCALE_SET_GUEST, CoopDifficultyGame::ScalingText((shown & 4) != 0)), false);
            if ( shown >= 0 )
            {
#ifdef UA_TEST_HOOKS
                Log(fmt::sprintf("difficulty shown: %s, enemy scaling %s (%s)", CoopDifficulty::Name(shown & 3), (shown & 4) ? "on" : "off",
                                 CoopDifficultyGame::PanelLine()));
#endif
            }
            s_diffShown = shown;
            if ( s_open && s_mode == MODE_LOBBY )
                Rebuild(yw);
        }
    }
    else
        s_diffShown = -1;
#ifdef UA_TEST_HOOKS
    // the map panel's difficulty line (with the enemy forces' player count) as it changes
    {
        static std::string panelLogged;
        const std::string panel = s_role != ROLE_NONE ? CoopDifficultyGame::PanelLine() : std::string();
        if ( panel != panelLogged )
        {
            panelLogged = panel;
            if ( !panel.empty() )
                Log(fmt::sprintf("difficulty line: %s", panel));
        }
    }
#endif
    // the same for the Host Station's movement
    if ( s_role != ROLE_NONE )
    {
        const int shown = StationFlightGame::ShownKnown() ? StationFlightGame::Shown() : -1;
        if ( shown != s_stationShown )
        {
            if ( s_role == ROLE_GUEST && s_stage == ST_LOBBY && s_stationShown >= 0 && shown >= 0 )
                SetMessage(Fill(Locale::ADV_STN_SET_GUEST, StationFlightGame::ModeText(shown)), false);
            if ( shown >= 0 )
                Log(fmt::sprintf("station movement shown: %s", StationFlight::Name(shown)));
            s_stationShown = shown;
            if ( s_open && s_mode == MODE_LOBBY )
                Rebuild(yw);
        }
    }
    else
        s_stationShown = -1;
    // ... and its turning
    if ( s_role != ROLE_NONE )
    {
        const int shown = StationTurnGame::ShownKnown() ? StationTurnGame::Shown() : -1;
        if ( shown != s_turningShown )
        {
            if ( s_role == ROLE_GUEST && s_stage == ST_LOBBY && s_turningShown >= 0 && shown >= 0 )
                SetMessage(Fill(Locale::ADV_TURN_SET_GUEST, StationTurnGame::ModeText(shown)), false);
            if ( shown >= 0 )
                Log(fmt::sprintf("station turning shown: %s", StationTurn::Name(shown)));
            s_turningShown = shown;
            if ( s_open && s_mode == MODE_LOBBY )
                Rebuild(yw);
        }
    }
    else
        s_turningShown = -1;
    // "Remove NAME from the game?" closes as KEEP by itself when it no longer means what it said: that friend left, the
    // seat holds somebody else, or the lobby is over (the mission starts); nobody is removed then
    if ( s_ask == ASK_REMOVE && !RemoveStillHolds() )
    {
        Log(fmt::sprintf("lobby question \"remove %s\": no longer applies; closed as KEEP, nobody removed", s_rmName));
        const std::string name = s_rmName;
        SetAsk(ASK_NONE);
        s_fresh.Changed(s_pageFrame);
        ForgetRemove();
        if ( s_role == ROLE_HOST && s_stage == ST_LOBBY )
            SetMessage(Fill(Locale::ADV_RM_GONE, name), false);
        if ( s_open && s_mode == MODE_LOBBY )
        {
            Rebuild(yw);
            ChooseRow(ROW_BRIEFING, "the question closed");
        }
    }

    switch ( s_stage )
    {
    case ST_LOBBY:
    {
        if ( s_role == ROLE_GUEST )
            CoopControl::TakeStagedSelection(yw);   // a selection that came during a briefing the host cancelled
        const bool gone = u->netSelMode != UserData::NETSCREEN_INSESSION ||
                          (s_role == ROLE_GUEST && !yw->_netDriver->IsConnected());
        if ( gone )
        {
            std::string l1, l2;
            const std::string released = s_role == ROLE_GUEST ? ReleasedLine(yw) : std::string();
            const bool refused = s_role == ROLE_GUEST && released.empty() && DefiniteRefusal(yw) && yw_NetRefusalText(yw->_netDriver, &l1, &l2);
            const Role was = s_role;
            const bool onMap = CoopMap::Shown();   // (the shared map's screen goes with the session: the page's menu)
            if ( was == ROLE_GUEST && released.empty() && !refused && yw->_netDriver->Ended() == NC_STACK_windp::END_REMOVED )
            {
                // the host removed this player from its lobby: said plainly, no rejoin; the join page with the invite or
                // address still in the box (it is no block: the same invite gets back in)
                const std::string line = HostGone(yw, NC_STACK_windp::END_REMOVED);
                Log("removed from the host's lobby: the join page, no rejoin");
                ToJoinPage(yw, "removed by the host", line, std::string(), true);
                SetMessage(line, true);
                break;
            }
            EndSession(yw, !released.empty() ? "left behind by the host" : refused ? "refused by the host" : "the session closed");
            if ( onMap && !s_open )
                OpenPanelMenu(yw);
            if ( !released.empty() )
                SetMessage(released, true);
            else if ( refused )
                SetMessage(l1, true, l2);
            else if ( was == ROLE_GUEST )
                SetMessage(HostGone(yw, yw->_netDriver->Ended()), true);
            if ( s_open )
                ShowMode(yw, MODE_MENU);
            break;
        }
        if ( s_role == ROLE_HOST )
        {
            // a guest connection the host has not told the mission yet: told now, before its data check counts
            std::set<uint64_t> now;
            for ( const TDPPlayerData &p : yw->_netDriver->GetPlayersData() )
                if ( !p.IsItMe() )
                    if ( const uint64_t c = yw->_netDriver->ConnectionId(p.name) )
                    {
                        now.insert(c);
                        if ( !s_seenConns.count(c) )
                        {
                            Log(fmt::sprintf("%s joined (the seat registry told it mission %d)", p.name, u->netLevelID));
                            // Replace the desktop invite notice with the live joining / ready state.
                            if ( VrUi() ) HostNote(Fill(Locale::ADV_HJ_JOINED, p.name), false, 8000);
                            else s_statusNote.clear();
                        }
                    }
            s_seenConns.swap(now);
            // the seats' news (joined, left, lost, a joiner refused): the latest on the page's message line
            std::string note;
            while ( CoopControl::TakeNote(&note) )
            {
                SetMessage(note, false);
                Log("lobby: " + note);
            }
            // alone again after a mission change with a guest present: the session opens again under the chosen mission,
            // so the next friend is told the right one by the session name
            if ( now.empty() && s_seenConns.empty() && CurrentMission() > 0 && CurrentMission() != s_advertised )
            {
                HostSetMission(yw, CurrentMission());
                if ( s_role == ROLE_NONE )
                    break;
            }
            HostLobbyLimits(yw);
            if ( s_role == ROLE_NONE || s_stage != ST_LOBBY )
                break;
        }
        CoopMap::LobbyFrame(yw);   // the shared map: the host's snapshots; a guest follows the host's map
        if ( s_role == ROLE_GUEST && u->netLevelID != s_lastLevelSeen )
        {
            s_lastLevelSeen = u->netLevelID;
            Log(fmt::sprintf("the host chose mission %d (%s)", u->netLevelID, u->netLevelName));
            if ( g_netShared.myReady )
                SendReady(yw, false);   // ready for the old mission is not ready for the new one
        }
        if ( s_open && s_mode == MODE_LOBBY )
            Rebuild(yw);   // players, ready and the mission as they are now
        break;
    }
    case ST_BRIEF_PENDING:
        if ( u->EnvMode != ENVMODE_SINGLEPLAY )
        {
            // Esc in the frame the briefing was asked for (the title came back before the briefing opened): a co-op
            // cancel, as BACK in the briefing
            if ( s_role == ROLE_GUEST )
                SendReady(yw, false);
            BriefingToLobby(yw, std::string(), "cancelled before it opened");
            break;
        }
        if ( s_role == ROLE_HOST && !HostBriefingProblem(yw).empty() )
        {
            BriefingToLobby(yw, HostBriefingProblem(yw), "the guest left or is no longer ready");
            break;
        }
        if ( --s_briefDelay > 0 )
            break;
#ifdef UA_TEST_HOOKS
        if ( s_briefLateUntil && (int32_t)(SDL_GetTicks() - s_briefLateUntil) < 0 )
            break;
#endif
        if ( !yw->InitBriefing(s_briefLevel) )
        {
            Log(fmt::sprintf("the briefing of mission %d could not be opened", s_briefLevel));
            if ( s_role == ROLE_GUEST )
                SendReady(yw, false);   // the host closes the briefing on both: this guest is not ready
            BriefingToLobby(yw, Adv(Locale::ADV_SKIRMISH_LOADFAIL), "the briefing could not be opened here");
            break;
        }
        s_stage = ST_BRIEFING;
        CoopMap::BriefingShown(yw, s_role == ROLE_HOST ? (int)s_briefId : s_guestBriefId, s_briefLevel,
                               s_role == ROLE_HOST ? s_briefSerial : s_guestBriefSerial);
        if ( s_role == ROLE_GUEST )
            SendReady(yw, true, s_briefLevel, s_guestBriefId);
        Log(fmt::sprintf("briefing of mission %d shown (%s)", s_briefLevel, s_role == ROLE_HOST ? "host: GO starts" : "guest: waits for the host"));
        break;
    case ST_BRIEFING:
        if ( s_role == ROLE_GUEST && (!yw->_netDriver->IsConnected() || u->netSelMode != UserData::NETSCREEN_INSESSION) )
        {
            const std::string released = ReleasedLine(yw);
            LeaveBriefingScreen(yw);
            EndSession(yw, released.empty() ? "the host left during the briefing" : "left behind by the host during the briefing");
            OpenPanelMenu(yw);
            SetMessage(!released.empty() ? released : HostGone(yw, yw->_netDriver->Ended()), true);
            break;
        }
        if ( s_role == ROLE_HOST && !HostBriefingProblem(yw).empty() )
            BriefingToLobby(yw, HostBriefingProblem(yw), "the guest left or is no longer ready");
        else
            CoopMap::BriefFrame(yw);   // the host publishes its page and video, a guest follows them
        break;
    case ST_GO_WAIT:
        GoWaitFrame(yw);
        break;
    case ST_AFTER:
    {
        // a restart or a return to the lobby shows no debriefing: the menus came back on the campaign screen; the co-op
        // lobby is on the title
        if ( u->EnvMode == ENVMODE_SINGLEPLAY && yw->_levelInfo.State == TLevelInfo::STATE_MENU && u->returnToTitle &&
             CoopFlowNet::SessionKept() && !CoopFlowNet::ShowsDebriefing() )
        {
            u->sub_bar_button->HideScreen();
            u->titel_button->ShowScreen();
            u->EnvMode = ENVMODE_TITLE;
            u->returnToTitle = false;
        }
        if ( u->EnvMode != ENVMODE_TITLE || yw->_levelInfo.State != TLevelInfo::STATE_MENU )
            break;
        // back on the title after the debriefing: the debriefing's rules out (after the host's win: the won state)
        if ( !s_arrived )
        {
            s_arrived = true;
            if ( s_role == ROLE_HOST )
                GFX::KeepModeFile(false);   // the menu's mode is back: the host's own play writes the mode file again
            BaseRestore(yw, "back from the debriefing");
        }
        if ( s_role == ROLE_NONE )
        {
            const std::string released = ReleasedLine(yw);   // removed at the start (did not load / answer in time)
            BackToOwnCampaign(yw, "out of the session");
            ReleaseCallsign(u);
            BaseDrop();
            ResetSessionState();
            yw->_netDriver->SetSharedJoin(false);
            OpenPanelMenu(yw);
            if ( !released.empty() )
                SetMessage(released, true);
            else if ( s_outcome == OUT_HOST_LEFT )
            {
                const int reason = yw_netSharedGoneKind();
                const bool lost = reason == NC_STACK_windp::END_LOST || reason == NC_STACK_windp::END_TIMED_OUT;
                SetMessage(HostGone(yw, reason), true, lost && !VrUi() ? Adv(Locale::ADV_FIELD_LOST) : std::string());
                if ( lost && !VrUi() ) SelectKind(ROW_JOINMENU);
            }
            else
                SetMessage(ResultLine(), false);
            break;
        }
        if ( s_role == ROLE_HOST && CoopFlowNet::SessionKept() && u_InSession(yw) )
        {
            // the kept session's lobby: the same players in the same seats; the next mission is offered (each guest is
            // told it again when it is back from its debriefing); a restart starts once every seat is back
            s_stage = ST_LOBBY;
            std::string chained;
            if ( s_chainTo >= 0 )
            {
                // the next campaign of the chain, for everybody: its manifest goes out from the next frame on
                const int c = s_chainTo;
                s_chainTo = -1;
                if ( SwitchCampaign(yw, c, "the next campaign after the finale") )
                {
                    chained = Fill(Locale::ADV_MAN_NEXT, CoopManifestNet::CampaignName(c));
                    ManifestFrame(yw, true);   // its manifest before its selection
                }
                else
                    chained = Adv(Locale::ADV_MAN_SWITCH_FAILED);
            }
            CoopMap::BackFromEnd(g_netShared.endSerial);   // the host's map from now on names this mission end
            CoopMap::ShowLobby(yw);   // the shared map when the host had it open, else the lobby page
            const int next = s_afterNext > 0 ? s_afterNext : CurrentMission();
            if ( MissionIndex(next) >= 0 )
                s_missionAt = MissionIndex(next);
            HostSetMission(yw, CurrentMission());
            s_lastLevelSeen = CurrentMission();
            if ( s_role == ROLE_NONE )
                break;   // alone, and the session could not open again (the page says so)
            // the seats' news queued during the mission (a friend joining it, a connection lost) is old now: the roster
            // shows where everyone is; the mission's result is the line
            if ( const size_t stale = CoopControl::DropMissionNotes() )
                Log(fmt::sprintf("lobby again: %d seat notice(s) from the mission dropped", (int)stale));
            SetMessage(chained.empty() ? ResultLine() : chained, false);
            s_backFromMission = s_outcome != OUT_RESTART;   // (a restart starts by itself once everyone is back)
            if ( s_outcome == OUT_RESTART )
            {
                int closed = NC_STACK_windp::LOCK_STARTED;   // a late friend waits for the mission after this one
                yw->_netDriver->LockSession(&closed);
                s_restartPending = true;
                s_restartWait.Arm(SDL_GetTicks());
                s_restartLevel = CurrentMission();
                Log(fmt::sprintf("restart of mission %d: waiting up to %u s for every seat of the ended mission", CurrentMission(),
                                 CoopFlow::kRestartLimitMs / 1000));
            }
            Log(fmt::sprintf("lobby again after mission %d (%s): the session kept, seats %s", s_outcomeMission, OutcomeName(s_outcome),
                             SeatsLine().c_str()));
            break;
        }
        if ( s_role == ROLE_HOST )
        {
            s_stage = u->netSelMode == UserData::NETSCREEN_INSESSION ? ST_LOBBY : ST_NONE;
            if ( s_stage == ST_NONE )
            {
                const std::string msg = s_msg.empty() ? Adv(Locale::ADV_NET_SEND_FAILED_HINT) : s_msg;
                EndSession(yw, "the next session did not open");
                OpenPanelMenu(yw);
                SetMessage(msg, true);
                break;
            }
            OpenPanelLobby(yw);
            SetMessage(ResultLine(), false);
            s_backFromMission = s_outcome != OUT_RESTART;
            break;
        }
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_GUEST_DROP_AFTER=<n>: after each of the first n missions this guest loses its connection
        // on the way back to the lobby (its transport closes, the host frees its seat): the automatic rejoin follows
        if ( const char *drop = getenv("UA_TEST_GUEST_DROP_AFTER") )
        {
            static int dropped = 0;
            if ( dropped < atoi(drop) && CoopFlowNet::SessionKept() && !s_rejoin && u_InSession(yw) )
            {
                dropped++;
                Log(fmt::sprintf("test: this guest's connection is dropped after mission %d", s_outcomeMission));
                u->yw_netcleanup();
                s_testDropLost = true;
            }
        }
#endif
        if ( (CoopFlowNet::SessionKept() || s_afterLoss) && !s_rejoin )
        {
            const bool early = s_afterLoss;
            s_afterLoss = false;
            if ( !early && u_InSession(yw) )
            {
                // the guest: still in the host's session, in the same seat: its lobby again, and the host is told
                s_stage = ST_LOBBY;
                s_lastLevelSeen = u->netLevelID;
                if ( s_outcome == OUT_WON )
                    CoopMap::WonReturn();   // after a win everyone is back on the host's map when it is open
                CoopMap::BackFromEnd(g_netShared.endSerial);   // the map held is from before the mission: wait for the host's
                CoopMap::ShowLobby(yw);   // the host's map when it is open, else the lobby page
                SetMessage(ResultLine(), false);
                s_backFromMission = s_outcome != OUT_RESTART;
                CoopFlowNet::GuestBackInLobby(yw);
                Log(fmt::sprintf("back in %s's lobby without reconnecting (seat %d)", s_hostName, (int)g_netShared.mySeat - 1));
                break;
            }
            // the connection really was lost during the debriefing: removed by the host (told why), or the old
            // automatic rejoin as the fallback
            const std::string released = ReleasedLine(yw);
            if ( !released.empty() )
            {
                EndSession(yw, "left behind by the host");
                OpenPanelMenu(yw);
                SetMessage(released, true);
                break;
            }
            // how it ended is kept for the end of the tries (each try starts the transport afresh); an end seen while the
            // mission was taken down was kept then
            if ( !early || yw->_netDriver->Ended() != NC_STACK_windp::END_NONE )
                s_goneKind = yw->_netDriver->Ended();
#ifdef UA_TEST_HOOKS
            if ( s_goneKind == NC_STACK_windp::END_NONE && s_testDropLost )
                s_goneKind = NC_STACK_windp::END_LOST;
            s_testDropLost = false;
#endif
            s_goneKept = s_goneKind != NC_STACK_windp::END_NONE ? HostGone(yw, s_goneKind) : std::string();
            // only a lost connection is joined again by itself (src/lobby_guard.h RejoinsAfter): a host that ended the
            // session on purpose (it says so on its close), removed or refused this player gets the join page with what
            // happened, no attempts
            {
                const int k = s_goneKind;
                const LobbyGuard::GoneHow how =
                    k == NC_STACK_windp::END_LOST || k == NC_STACK_windp::END_TIMED_OUT ? LobbyGuard::GONE_LOST
                    : k == NC_STACK_windp::END_HOST_LEFT                                ? LobbyGuard::GONE_HOST_ENDED
                    : k == NC_STACK_windp::END_REMOVED || k == NC_STACK_windp::END_RELEASED ? LobbyGuard::GONE_REMOVED
                    : k == NC_STACK_windp::END_REFUSED                                  ? LobbyGuard::GONE_REFUSED
                                                                                        : LobbyGuard::GONE_UNKNOWN;
                if ( !LobbyGuard::RejoinsAfter(how) )
                {
                    const std::string line = s_goneKept;
                    Log("the session ended after the mission (" + (line.empty() ? std::string("no cause recorded") : line) +
                        (early ? ", already while the mission was taken down" : "") + "): no rejoin; the join page");
                    if ( how == LobbyGuard::GONE_UNKNOWN )
                        // no cause came with the end: a plain line, and Connect for the player to try when they choose
                        ToJoinPage(yw, "the connection ended without a cause", Adv(Locale::ADV_RJ_UNKNOWN), std::string(), false);
                    else if ( how == LobbyGuard::GONE_HOST_ENDED )
                    {
                        // the status line: who ended the game; under the list: what counted and what to do next
                        const std::string counted = s_hostName.empty() ? Adv(Locale::ADV_RJ_COUNTED_ANY)
                                                                       : Fill(Locale::ADV_RJ_COUNTED, s_hostName);
                        ToJoinPage(yw, "the host ended the session", counted + " " + Adv(Locale::ADV_RJ_ENDED_NEXT),
                                   std::string(), true, true);
                    }
                    else
                        ToJoinPage(yw, "the host ended this player's place", line, std::string(), true);
                    break;
                }
            }
            Log("the connection to the host was lost after the mission (" + s_goneKept + "): this game joins the host again by itself");
            s_rejoin = true;
            s_rejoinAt = SDL_GetTicks() + kRejoinFirstMs;
            s_rejoinTries = 0;
            s_rejoinLast = s_goneKept;
        }
        // the guest joins the host's next session
        if ( !s_open )
        {
            OpenPanelLobby(yw);
            SetMessage(ResultLine(), false);
        }
        // a try under way: one look a frame; it counts once it has ended (src/lobby_guard.h RejoinNext)
        bool in = false;
        const int step = s_rjInFlight ? yw->_netDriver->ConnectStep() : 0;
        const LobbyGuard::RejoinAct act =
            LobbyGuard::RejoinNext(s_rjInFlight, step, (int32_t)(SDL_GetTicks() - s_rejoinAt) >= 0);
        if ( act == LobbyGuard::RJ_WAIT )
        {
            if ( !s_rjInFlight && s_mode == MODE_LOBBY && s_ask == ASK_NONE &&
                 LobbyGuard::Rejoin(s_rejoinTries, kRejoinTries, s_rejoinAt, SDL_GetTicks()).nextSecs != s_rejoinSecsShown )
                Rebuild(yw);   // "next try in N s" counts down
            else if ( s_rjInFlight && s_mode == MODE_LOBBY && s_ask == ASK_NONE && LanRejoinAskChanged(yw) )
                Rebuild(yw);   // lanfind hook: "Waiting for the host to let you in"
            break;
        }
        if ( act == LobbyGuard::RJ_BEGIN )
        {
            std::string held;
            const LanFind::Gate gate = LanRejoinGate(yw, &held);   // lanfind hook: a list join rejoins only that very game
            if ( gate == LanFind::G_OTHER )
            {
                LanRejoinReplaced(yw);
                break;
            }
            if ( gate != LanFind::G_TRY )
            {
                // no try this time (the game is not listed now, or cannot be joined yet): it counts as one
                yw->_netDriver->SetRefusal(NetJoin::REFUSE_NONE, std::string());
                SetMessage(held, false);   // (the rejoin's last event)
            }
            else
            {
                const JoinResult jr = Join(yw, s_rejoinTries > 0, true);
                if ( jr == JOIN_WAITING )
                {
                    Log(fmt::sprintf("rejoin: attempt %d of %d under way", s_rejoinTries + 1, kRejoinTries));
                    if ( s_mode == MODE_LOBBY && s_ask == ASK_NONE )
                        Rebuild(yw);   // "Trying now"
                    break;
                }
                in = jr == JOIN_IN;
            }
        }
        else
        {
            s_rjInFlight = false;
            if ( act == LobbyGuard::RJ_ENDED_IN )
                yw->_GameShell->ConnectedToServer();
            in = JoinDone(yw, s_rjKey, false);
            s_rjKey.clear();
        }
        if ( !in && LanRejoinNotYet(yw) )
            break;   // lanfind hook: refused without the key before the host takes requests: not final (Connect)
        s_rejoinTries++;
        if ( in )
        {
            s_rejoin = false;
            s_goneKept.clear();
            s_goneKind = 0;
            ShowMode(yw, MODE_LOBBY);
            SetMessage(ResultLine(), false);
            s_backFromMission = s_outcome != OUT_RESTART;
            Log(fmt::sprintf("back in the host's session after %d tries (local port %d)", s_rejoinTries,
                             (int)yw->_netDriver->ConnectLocalPort()));
        }
        else if ( DefiniteRefusal(yw) || s_notCoop || s_rejoinTries >= kRejoinTries )
        {
            // a definite refusal (or a session that is not a co-op one) is not tried again; it is shown as it is
            const std::string m1 = s_msg, m2 = s_msg2;
            const bool refused = DefiniteRefusal(yw) || s_notCoop;
            // joined without router setup and the connection was lost (not ended by the host): the way the reply codes
            // opened has closed (a router forgot it). A host that quit or ended the session gets its own line only
            const bool wayClosed = LobbyGuard::AdviseNewReply(
                s_joinedPunched, s_goneKind == NC_STACK_windp::END_LOST || s_goneKind == NC_STACK_windp::END_TIMED_OUT, refused);
            if ( refused )
            {
                // an explicit refusal of a try (full, started, version, data, key) is shown as it is
                EndSession(yw, "the host refused the next session");
                ShowMode(yw, MODE_MENU);
                SetMessage(m1, true, m2);
                Log("the rejoin tries ended: " + m1);
                s_goneKept.clear();
                s_goneKind = 0;
            }
            else
            {
                // every try failed: said plainly, with the last try's line and what to do next; the join page keeps the
                // invite or address (Connect tries again). The reply code's advice is worded for a host still playing
                // (no answer cannot tell a host that quit from a way that closed)
                const std::string last = !m1.empty() ? m1 : !s_rejoinLast.empty() ? s_rejoinLast
                                       : !s_goneKept.empty() ? s_goneKept : Adv(Locale::ADV_COOP_HOST_LEFT);
                Log(fmt::sprintf("the rejoin tries ended: %d of %d failed; last: %s%s", s_rejoinTries, kRejoinTries, last,
                                 wayClosed ? " (joined without router setup: the reply advice is shown)" : ""));
                const std::string gaveUp = Fill(Locale::ADV_RJ_GAVE_UP, std::to_string(kRejoinTries));
                const std::string next = Fill(wayClosed ? Locale::ADV_RJ_GAVE_UP_REPLY : Locale::ADV_RJ_GAVE_UP_NEXT, last);
                ToJoinPage(yw, "the rejoin tries ended", gaveUp, next, false);
                // shown as a refused join is: what happened on the status line, what to do under the list
                SetMessage(gaveUp, true, next);
            }
        }
        else
        {
            s_rejoinAt = SDL_GetTicks() + kRejoinGapMs;
            if ( !s_msg.empty() )
                s_rejoinLast = s_msg;   // this try's own line (no answer, ...) is the last event now
            Log(fmt::sprintf("rejoin: attempt %d of %d failed (%s); the next in %d s", s_rejoinTries, kRejoinTries,
                             s_msg.empty() ? "no line" : s_msg.c_str(), (int)(kRejoinGapMs / 1000)));
            SetMessage(ResultLine(), false);
            Rebuild(yw);
        }
        break;
    }
    default:
        break;
    }
}

void BriefingFromHost(NC_STACK_ypaworld *yw, bool open, int id, uint32_t selRev, uint32_t serial)
{
    if ( s_role != ROLE_GUEST )
        return;
    if ( CoopMap::InMovie() )
    {
        // the briefing's video plays (the movie player owns the screen): the open or close is kept, the video stops and
        // the page takes it once the player has returned (AfterMovie); a newer one replaces a kept one
        if ( !s_deferred.valid || CoopCampaign::RevNewer(serial, s_deferred.serial) )
        {
            s_deferred.valid = true;
            s_deferred.open = open;
            s_deferred.id = id;
            s_deferred.selRev = selRev;
            s_deferred.serial = serial;
            Log(fmt::sprintf("a briefing %s from the host during the video: kept until the video has stopped (number %u)",
                             open ? "open" : "close", serial));
        }
        return;
    }
    UserData *u = yw->_GameShell;
    // an older open or close than the newest taken (a late copy of an earlier briefing) changes nothing; so does one for
    // an older lobby selection than the one this computer has
    if ( !serial || !CoopCampaign::RevNewer(serial, s_guestBriefSerial) ||
         (selRev && g_netShared.selectionRev && CoopCampaign::RevNewer(g_netShared.selectionRev, selRev)) )
    {
        Log(fmt::sprintf("an older briefing %s from the host ignored (briefing %d, number %u, selection %u; taken %u, selection %u)",
                         open ? "open" : "close", id, serial, selRev, s_guestBriefSerial, g_netShared.selectionRev));
        return;
    }
    if ( open && CoopManifestNet::GuestMissing() )
    {
        // this computer cannot play the host's campaign: it sits the mission out, so the briefing (sent to everyone) is not
        // shown here; the lobby keeps the warning (taken: a repeat of this open changes nothing)
        s_guestBriefSerial = serial;
        Log(fmt::sprintf("a briefing from the host not shown: this computer cannot play the host's campaign (briefing %d, number %u)", id,
                         serial));
        return;
    }
    if ( open )
    {
        // only in the lobby, for the mission agreed here, when this computer has it
        if ( s_stage == ST_LOBBY && u->netLevelID == g_netShared.level && !g_netShared.levelMissing && id > 0 )
        {
            s_guestBriefSerial = serial;
            s_guestBriefId = id;
            CoopMap::BriefingOpened(id, u->netLevelID, serial, selRev);
            OpenBriefing(yw, u->netLevelID);
        }
        else if ( InBriefing() && s_briefLevel == g_netShared.level && id > 0 )
        {
            // a newer open of the same mission's briefing while one shows: the briefing on screen goes and the new one is
            // opened from its start; it is acknowledged once it shows (ST_BRIEF_PENDING), never before
            s_guestBriefSerial = serial;
            const int old = s_guestBriefId;
            s_guestBriefId = id;
            CoopMap::BriefingOpened(id, s_briefLevel, serial, selRev);
            if ( yw->_levelInfo.State == TLevelInfo::STATE_BRIEFING )
                yw->FreeBriefing();
            yw->_levelInfo.State = TLevelInfo::STATE_MENU;
            s_stage = ST_BRIEF_PENDING;
            s_briefDelay = 2;
            Log(fmt::sprintf("a newer briefing %d from the host replaces briefing %d (number %u): opened again", id, old, serial));
        }
        else
            Log(fmt::sprintf("a briefing from the host ignored (stage %d, mission %d / %d)", (int)s_stage, u->netLevelID, g_netShared.level));
        return;
    }
    s_guestBriefSerial = serial;
    if ( InBriefing() && (id == s_guestBriefId || id == 0) )
        BriefingToLobby(yw, Adv(Locale::ADV_BRIEF_CANCELLED), "the host closed it");
}

namespace
{
// the host's GO check against the briefing it showed: the same ready guests, on the same connections, show this very
// briefing (its id) of this mission; their data is checked for it; this computer's campaign state is sound
GoVerdict GoEvaluate(NC_STACK_ypaworld *yw, const std::vector<GuestNow> &guests, GoState *g, std::string *waiting)
{
    UserData *u = yw->_GameShell;
    g->blocked = s_restoreFailed;
    g->others = (int)guests.size();
    g->sameConnection = !guests.empty() && GuestConns(guests) == s_briefSet;
    g->guests.clear();
    for ( const GuestNow &gn : guests )
    {
        GoGuest x;
        x.ready = gn.ready && !gn.joining && CoopManifestNet::SeatHolds(gn.seat);   // ready on the host's current campaign state
        x.acked = gn.briefAck != 0;
        x.ackBriefing = (int)gn.briefAck;
        x.ackMission = gn.briefAckLevel;
        g->guests.push_back(x);
    }
    g->briefing = s_briefId;
    g->mission = u->netLevelID;
    g->dataConfirmed = yw_NetSharedDataConfirmed(yw, waiting, &s_briefSet);   // the checked set's seats only
    return GoCheck(*g);
}

// GO starts exactly the checked set (s_briefSet): admission closes, the transport's members this moment are compared
// with the set; anybody else is told the game has already started (on the disconnect itself, src/windp.h) and removed
// before the start goes out. `fromBriefing`: the host's briefing screen is still up (a restart starts from the lobby).
// a connection that is not in the checked set at GO: a seat that sits out the campaign is released and told why, any
// other is told the game has already started and disconnected (at GO; for a resume once its saved game is built)
void ExcludeAtGo(NC_STACK_ypaworld *yw, NC_STACK_windp *dp, uint64_t id, const char *when)
{
    const int sitSeat = g_netShared.table.SeatOf(id);
    if ( sitSeat != NetSeats::kNone && CoopManifestNet::SeatSitsOut(sitSeat) )
    {
        // it cannot play this campaign: told why on the disconnect, the others start
        CoopFlowNet::ReleaseSeat(yw, sitSeat, CoopFlow::REL_NO_CAMPAIGN);
        Log(fmt::sprintf("%s: connection %llx (seat %d) does not have the campaign: left out of this mission, told why",
                         when, (unsigned long long)id, sitSeat));
        return;
    }
    uamessage_refuse rf;
    rf.msgID = UAMSG_REFUSE;
    rf.owner = 0;
    rf.reason = NetJoin::REFUSE_STARTED;
    if ( yw_NetSharedOutgoing(yw, &rf) )
        dp->SendTo(id, &rf, sizeof(rf), true);
    const int seat = g_netShared.table.SeatOf(id);
    if ( seat != NetSeats::kNone )
        CoopControl::Detach(yw, seat, "not in the checked briefing at GO", Locale::ADV_COOP_REFUSED_RUNNING, false,
                            NC_STACK_windp::kKickStarted);
    dp->KickIdNow(id, NC_STACK_windp::kKickStarted);   // told on the disconnect itself: the game has already started
    Log(fmt::sprintf("%s: connection %llx is not in the checked set: told the game has already started, disconnected",
                     when, (unsigned long long)id));
}

void HostLaunch(NC_STACK_ypaworld *yw, const std::vector<GuestNow> &guests, bool fromBriefing, bool resume = false, bool alone = false)
{
    UserData *u = yw->_GameShell;
    NC_STACK_windp *dp = yw->_netDriver;
    int lock = NC_STACK_windp::LOCK_STARTED;
    dp->LockSession(&lock);
    std::vector<uint64_t> fresh = dp->FreshMemberIds();
#ifdef UA_TEST_HOOKS
    // UA_TEST_GO_GONE=1 on the host: the checked guest in the highest seat counts as gone at this final check (as one
    // whose connection dropped in the very frame of GO)
    if ( getenv("UA_TEST_GO_GONE") && s_briefSet.size() >= 2 )
    {
        int top = -1;
        for ( const GuestNow &gn : guests )
            if ( s_briefSet.count(gn.conn) && gn.seat > top )
                top = gn.seat;
        const uint64_t gone = top >= 0 ? g_netShared.table.slots[top].conn : 0;
        fresh.erase(std::remove(fresh.begin(), fresh.end(), gone), fresh.end());
        Log(fmt::sprintf("test aid: connection %llx (seat %d) counts as gone at the final check", (unsigned long long)gone, top));
    }
#endif
    const GoMembers gm = CompareMembers(s_briefSet, fresh, dp->MyId());
    // admission is closed now: a checked guest that is gone is left out (the others start), an extra one is refused below
    std::vector<GuestNow> starting;
    for ( const GuestNow &gn : guests )
        if ( std::find(gm.missing.begin(), gm.missing.end(), gn.conn) == gm.missing.end() )
            starting.push_back(gn);
    for ( uint64_t id : gm.missing )
    {
        s_briefSet.erase(id);
        const int seat = g_netShared.table.SeatOf(id);
        if ( seat != NetSeats::kNone )
            CoopControl::Detach(yw, seat, "gone at GO", Locale::ADV_COOP_WAIT_PLAYER);
        Log(fmt::sprintf("GO: checked connection %llx is gone: the start goes on without it", (unsigned long long)id));
    }
    if ( starting.empty() && !resume && !alone )   // (a saved game may be resumed by the host alone; a restart alone starts fresh)
    {
        int open = NC_STACK_windp::LOCK_OPEN;
        dp->LockSession(&open);
        if ( fromBriefing )
            BriefingToLobby(yw, Adv(Locale::ADV_COOP_WAIT_PLAYER), fmt::sprintf("GO refused: %d checked guest(s) no longer connected",
                                                                             (int)gm.missing.size()).c_str());
        else
        {
            s_stage = ST_LOBBY;
            SetMessage(Adv(Locale::ADV_COOP_WAIT_PLAYER), false);
            Log(fmt::sprintf("start refused: %d checked guest(s) no longer connected", (int)gm.missing.size()));
        }
        return;
    }
    s_resumeExtra.clear();
    for ( uint64_t id : gm.extra )
    {
        if ( resume )
        {
            // a resume removes nobody before its load succeeded (on a failed load everyone stays in the lobby); the same
            // exclusions run once the saved game is built, before the roster goes on (HostResumeBuilt)
            Log(fmt::sprintf("resume: connection %llx is not in the ready group: left as it is until the saved game is built",
                             (unsigned long long)id));
            s_resumeExtra.push_back(id);
            continue;
        }
        ExcludeAtGo(yw, dp, id, "GO");
    }
    g_netShared.startSet.clear();
    if ( resume )
    {
        // a saved game: the host starts alone, its guests join the running mission once it is in play
        std::vector<int> seats;
        for ( const GuestNow &gn : starting )
            seats.push_back(gn.seat);
        CoopSaveNet::HostStartResume(yw, seats);
    }
    else
        for ( const GuestNow &gn : starting )
            g_netShared.startSet.push_back(g_netShared.table.BindingOf(gn.seat));
    if ( fromBriefing )
        LeaveBriefingScreen(yw);
    s_stage = ST_LOBBY;
    Log(fmt::sprintf("GO: the host %s the mission with %d guest(s)", resume ? "resumes" : "starts", (int)starting.size()));
    u->sub_46DC1C();
    if ( u->envAction.action == EnvAction::ACTION_NETPLAY )
    {
        HostStatsFrame(yw);   // (a quick start: the guests seated until now are seen, with their wait, before the mission)
        UsageStats::CoopHostMission(1 + (int)starting.size());   // usage stats (opt-in): a shared mission started
        MissionStarting(yw);
        return;
    }
    // held (a player's data is not confirmed): admission opens again; the guests' briefing closes, the lobby says why
    {
        int open = NC_STACK_windp::LOCK_OPEN;
        dp->LockSession(&open);
    }
    g_netShared.startSet.clear();
    if ( resume )
        CoopSaveNet::HostStartUndone(yw);   // the resume's guests are lobby seats again
    std::string waiting;
    yw_NetSharedDataConfirmed(yw, &waiting);
    if ( fromBriefing )
    {
        s_stage = ST_BRIEFING;
        BriefingToLobby(yw, Fill(Locale::ADV_NET_WAIT_DATA, waiting), "the start was held");
    }
    else
        SetMessage(Fill(Locale::ADV_NET_WAIT_DATA, waiting), false);
}

// the host waits (a stated time) for guests whose briefing does not show yet; then the mission starts without them
void GoWaitFrame(NC_STACK_ypaworld *yw)
{
    const std::string problem = HostBriefingProblem(yw);
    if ( !problem.empty() )
    {
        s_goWait.Disarm();
        BriefingToLobby(yw, problem, "a guest left or is no longer ready while GO waited");
        return;
    }
    const std::vector<GuestNow> guests = SnapshotGuests();
    std::string waiting;
    GoState g;
    const GoVerdict v = GoEvaluate(yw, guests, &g, &waiting);
    if ( v == GO_OK )
    {
        Log(fmt::sprintf("GO: every briefing shows now (after %u ms)", s_goWait.Elapsed(SDL_GetTicks())));
        s_goWait.Disarm();
        s_stage = ST_BRIEFING;   // (as GO in the briefing: a held start closes the guests' briefings, the lobby says why)
        HostLaunch(yw, guests, true);
        return;
    }
    if ( v != GO_NOT_SHOWN )
    {
        s_goWait.Disarm();
        BriefingToLobby(yw, v == GO_DATA ? Fill(Locale::ADV_NET_WAIT_DATA, waiting) : Adv(Locale::ADV_COOP_WAIT_PLAYER),
                        fmt::sprintf("GO refused while waiting (verdict %d)", (int)v).c_str());
        return;
    }
    // the guests whose briefing is not there yet
    std::vector<CoopFlow::BarrierMember> m;
    for ( size_t i = 0; i < guests.size(); i++ )
    {
        CoopFlow::BarrierMember b;
        b.seat = guests[i].seat;
        b.present = true;
        b.done = g.guests[i].acked && g.guests[i].ackBriefing == g.briefing && g.guests[i].ackMission == (g.mission & 0xff);
        m.push_back(b);
    }
    const uint32_t now = SDL_GetTicks();
    const CoopFlow::BarrierPlan plan = CoopFlow::BarrierDecide(m, s_goWait.Expired(now, CoopFlow::kBriefAckLimitMs));
    if ( plan.step == CoopFlow::BAR_WAIT )
    {
        const int seat = plan.waitingFor.front();
        SetMessage(fmt::sprintf(Adv(Locale::ADV_FLOW_BRIEF_LIMIT), g_netShared.table.slots[seat].name,
                                (int)s_goWait.Left(now, CoopFlow::kBriefAckLimitMs)), false);
        if ( s_open && s_mode == MODE_LOBBY )
            Rebuild(yw);
        return;
    }
    for ( int seat : plan.leftBehind )
    {
        s_briefSet.erase(g_netShared.table.slots[seat].conn);
        CoopFlowNet::ReleaseSeat(yw, seat, CoopFlow::REL_NO_BRIEFING);
    }
    if ( plan.step == CoopFlow::BAR_CANCEL || s_briefSet.empty() )
    {
        s_goWait.Disarm();
        BriefingToLobby(yw, Adv(Locale::ADV_COOP_WAIT_PLAYER), "no guest's briefing showed in time");
    }
    // else: the next frame starts with the guests that are left (the check above, with the smaller set)
}

// The host's START with a saved game chosen (src/coop_save_net.h): every guest of the lobby READY on the manifest that
// offers it and its data checked (the host may be alone); the save checked again before anything is taken down; then
// the host starts alone and the guests enter the running mission as friends joining it do. No briefing.
void HostResume(NC_STACK_ypaworld *yw, const char *how)
{
    UserData *u = yw->_GameShell;
    if ( s_role != ROLE_HOST || s_stage != ST_LOBBY || s_restartPending || !CoopSaveNet::HostChosen() )
        return;
    if ( s_restoreFailed )
    {
        SetMessage(Adv(Locale::ADV_COOP_RESTORE_FAILED), true);
        Log("resume held: the campaign state could not be put back");
        return;
    }
    // the published manifest must be the one that offers this save (every READY below was given for it)
    const CoopSave::Offer offer = CoopSaveNet::HostOffer();
    if ( !CoopManifestNet::HostCurrent() || !(CoopManifestNet::HostCurrentOffer() == offer) )
    {
        Log("resume held: the saved game is not in the published campaign state yet");
        return;
    }
    const std::vector<GuestNow> guests = Guests();
    int ready = 0;
    for ( const GuestNow &g : guests )
    {
        if ( g.ready && !g.joining && CoopManifestNet::SeatHolds(g.seat) )
        {
            ready++;
            continue;
        }
        SetMessage(Adv(Locale::ADV_LG_SAVE_WAIT), false);   // (no time limit here: nobody is left behind by a resume)
        Log(fmt::sprintf("resume held (%s): %s (seat %d) is not ready for the saved game", how, g.name, g.seat));
        return;
    }
    if ( !CoopSave::ResumeMayStart(offer.id, CoopManifestNet::HostCurrentOffer().id, (int)guests.size(), ready) )
        return;
    std::string waiting;
    if ( u->netCRC == 0 )
        yw->SendCRC(u->netLevelID);   // the host's own data check of the mission (alone, nobody asked for it yet)
    if ( u->netCRC == 0 )
    {
        SetMessage(Adv(Locale::ADV_SKIRMISH_LOADFAIL), true);
        Log("resume held: this computer's mission data could not be checked");
        return;
    }
    if ( !guests.empty() && !yw_NetSharedDataConfirmed(yw, &waiting) )
    {
        SetMessage(Fill(Locale::ADV_NET_WAIT_DATA, waiting), false);
        Log("resume held: the mission data of " + waiting + " is not confirmed yet");
        return;
    }
    // the save again, before anything is taken down: the same file, still a save this campaign can resume
    std::string why;
    if ( !CoopSaveNet::HostCheckAgain(yw, &why) )
    {
        SetMessage(why, true);
        HostReadyInvalidate(yw);   // (no save chosen any more: a new manifest; every READY again)
        if ( s_open )
            Rebuild(yw);
        return;
    }
    SetMessage(std::string(), false);
    s_briefSet = GuestConns(guests);   // the set the start compares the transport with: exactly these connections
    ClearAcks();
    Log(fmt::sprintf("resume (%s): mission %d from the saved game with %d guest(s)", how, CoopSaveNet::HostChosenLevel(), (int)guests.size()));
    HostLaunch(yw, guests, false, true);
}
} // namespace

namespace
{
std::string SeatsLine()
{
    std::string line;
    for ( int i = 0; i < NetSeats::kSeats; i++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[i];
        if ( sl.state == NetSeats::FREE )
            continue;
        line += fmt::sprintf("%s%d:%s(%s, generation %u)", line.empty() ? "" : ", ", i, sl.name, NetSeats::StateName(sl.state), sl.generation);
    }
    return line.empty() ? std::string("(none)") : line;
}

// a guest seat's data is checked for the lobby's mission (as yw_NetSharedDataConfirmed has it for every seat)
bool SeatDataOk(NC_STACK_ypaworld *yw, int seat)
{
    const NetSeats::Slot &g = g_netShared.table.slots[seat];
    auto it = g_netShared.dataByConnection.find(g.conn);
    return g.conn && yw->_GameShell->netCRC && it != g_netShared.dataByConnection.end() && it->second.level == yw->_GameShell->netLevelID &&
           it->second.checksum == yw->_GameShell->netCRC && g.state == NetSeats::LOBBY && g.seatAcked && CoopManifestNet::SeatHolds(seat);
}

// the host's lobby, every frame: the READY wait for everyone (no time limit: only the host's confirmed "Continue
// without ..." leaves anyone behind), and a restart waiting for every seat of the ended mission (src/coop_flow.h: one
// slow, silent or gone player never holds the rest beyond its limit; it is told why)
void HostLobbyLimits(NC_STACK_ypaworld *yw)
{
    const uint32_t now = SDL_GetTicks();
    if ( s_readyWait.armed )
    {
        // the snapshot taken when the wait began: a departure is pruned, a newcomer is not in it (its own wait comes)
        std::vector<CoopFlow::BarrierMember> m;
        for ( const NetSeats::Binding &bd : s_readySnap )
        {
            CoopFlow::BarrierMember b;
            b.seat = g_netShared.table.SeatOfBinding(bd);
            // (a seat that cannot play the host's campaign is out of this wait: it is left out at GO with its own reason)
            b.present = b.seat != NetSeats::kNone && !CoopManifestNet::SeatSitsOut(b.seat);
            if ( b.present )
            {
                const NetSeats::Slot &sl = g_netShared.table.slots[b.seat];
                b.done = sl.ready && sl.state != NetSeats::JOINING && sl.seatAcked;
            }
            m.push_back(b);
        }
        // (no deadline: the wait for everyone never leaves a friend behind by itself; src/lobby_guard.h)
        const CoopFlow::BarrierPlan plan = CoopFlow::BarrierDecide(m, false);
        if ( Guests().empty() )
        {
            s_readyWait.Disarm();
            s_readySnap.clear();
        }
        else if ( plan.step == CoopFlow::BAR_WAIT )
        {
            // (set only when its words change: the message stays where it was put, under the row it came with)
            const std::string line = SysKeys(WaitLine());
            if ( s_ask == ASK_NONE && !MsgUp() && (s_msg != line || !s_msg2.empty()) )
                SetMessage(line, false);
        }
        else
        {
            // (with no deadline nobody is left behind here: everyone in the wait is ready, or nobody of it is left)
            s_readyWait.Disarm();
            s_readySnap.clear();
            if ( plan.step == CoopFlow::BAR_GO )
            {
                Log(fmt::sprintf("the READY wait is over: everyone is ready, the briefing opens for %d", plan.done));
                HostShowBriefing(yw);
                return;
            }
            SetMessage(Adv(Locale::ADV_COOP_WAIT_PLAYER), false);
        }
    }
    if ( s_ask == ASK_WITHOUT && (s_stage != ST_LOBBY || !AskedGroupHolds()) )
    {
        // the question no longer says the truth (a named friend got ready or left, a new friend is not ready, nobody is
        // ready): back to WAIT with the names as they are now; the host decides again
        Log("lobby question \"continue without\": the friends not ready changed; closed as WAIT");
        SetAsk(ASK_NONE);
        s_fresh.Changed(s_pageFrame);
        Rebuild(yw);
        ChooseRow(ROW_BRIEFING, "the question closed");
        if ( s_stage == ST_LOBBY && !GuardGuests().empty() )
            SetMessage(WaitLine(), false);
    }
    if ( s_restartPending )
    {
        std::vector<CoopFlow::BarrierMember> m;
        for ( int st = 1; st < NetSeats::kSeats; st++ )
        {
            if ( !CoopFlowNet::SeatWasInEnd(st) )
                continue;   // not in the ended mission, or gone since (its seat is free: not waited for)
            CoopFlow::BarrierMember b;
            b.seat = st;
            b.present = yw->_netDriver->Connected(g_netShared.table.slots[st].conn);
            b.done = CoopFlowNet::SeatReturned(st) && SeatDataOk(yw, st);
            m.push_back(b);
        }
        if ( m.empty() )
        {
            // nobody else played the ended mission (the host resumed it alone, or every guest left): a fresh start alone,
            // through the host's start alone (a saved game it came from stays as it is)
            s_restartPending = false;
            s_restartWait.Disarm();
            if ( yw->_GameShell->netLevelID != s_restartLevel || s_restoreFailed )
            {
                int open = NC_STACK_windp::LOCK_OPEN;
                yw->_netDriver->LockSession(&open);
                SetMessage(Adv(s_restoreFailed ? Locale::ADV_COOP_RESTORE_FAILED : Locale::ADV_FLOW_RESTART_TIMEOUT), true);
                return;
            }
            Log(fmt::sprintf("restart of mission %d alone: a fresh start of the host only", s_restartLevel));
            s_briefSet.clear();
            SetMessage(std::string(), false);
            CoopSaveNet::HostAloneFresh();
            HostLaunch(yw, std::vector<GuestNow>(), false, false, true);
            return;
        }
        const CoopFlow::BarrierPlan plan = CoopFlow::BarrierDecide(m, s_restartWait.Expired(now, CoopFlow::kRestartLimitMs));
        if ( plan.step == CoopFlow::BAR_WAIT )
        {
            SetMessage(fmt::sprintf(Adv(Locale::ADV_FLOW_RESTART_WAIT), g_netShared.table.slots[plan.waitingFor.front()].name,
                                    (int)s_restartWait.Left(now, CoopFlow::kRestartLimitMs)), false);
            return;
        }
        for ( int seat : plan.leftBehind )
            CoopFlowNet::ReleaseSeat(yw, seat, CoopFlow::REL_NO_RETURN);
        s_restartPending = false;
        const uint32_t waited = s_restartWait.Elapsed(now);
        s_restartWait.Disarm();
        // the restart starts exactly the ended mission, from a sound campaign state; else the host stays in its lobby
        const bool sameLevel = yw->_GameShell->netLevelID == s_restartLevel;
        if ( plan.step != CoopFlow::BAR_CANCEL && (!sameLevel || s_restoreFailed) )
        {
            int open = NC_STACK_windp::LOCK_OPEN;
            yw->_netDriver->LockSession(&open);
            SetMessage(Adv(s_restoreFailed ? Locale::ADV_COOP_RESTORE_FAILED : Locale::ADV_FLOW_RESTART_TIMEOUT), true);
            Log(fmt::sprintf("the restart of mission %d is not started: %s", s_restartLevel,
                             s_restoreFailed ? "the campaign state could not be put back" : "the lobby's mission is not the ended one"));
            return;
        }
        if ( plan.step == CoopFlow::BAR_CANCEL )
        {
            int open = NC_STACK_windp::LOCK_OPEN;
            yw->_netDriver->LockSession(&open);
            SetMessage(Adv(Locale::ADV_FLOW_RESTART_TIMEOUT), true);
            Log("the restart timed out: no seat of the ended mission came back; the host stays in its lobby");
            return;
        }
        // every seat that came back starts the same mission again through the normal start (no briefing)
        std::vector<GuestNow> back;
        s_briefSet.clear();
        for ( const GuestNow &g : Guests() )
            if ( CoopFlowNet::SeatWasInEnd(g.seat) && CoopFlowNet::SeatReturned(g.seat) && SeatDataOk(yw, g.seat) )
            {
                back.push_back(g);
                s_briefSet.insert(g.conn);
            }
        Log(fmt::sprintf("restart of mission %d with %d guest(s) after %u ms (%d left behind)", yw->_GameShell->netLevelID, (int)back.size(),
                         waited, (int)plan.leftBehind.size()));
        SetMessage(std::string(), false);
        HostLaunch(yw, back, false);
    }
}
} // namespace

void BriefingGo(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_HOST )
    {
        // the guest's GO waits for the host (only reached when the briefing could not show its map)
        BriefingToLobby(yw, std::string(), "GO on the guest");
        return;
    }
    HostBriefingProblem(yw);   // a guest of the briefing that left is pruned first
    const std::vector<GuestNow> guests = SnapshotGuests();
    std::string waiting;
    GoState g;
    const GoVerdict v = GoEvaluate(yw, guests, &g, &waiting);
    const std::string guest = (g.holder >= 0 && g.holder < (int)guests.size()) ? guests[g.holder].name
                            : guests.empty() ? std::string() : guests.front().name;
    if ( v == GO_NOT_SHOWN )
    {
        // a guest's briefing is not on its screen yet: GO waits for it a stated time (src/coop_flow.h kBriefAckLimitMs),
        // then the mission starts without it (it is told why); the guests' briefings stay open meanwhile
        LeaveBriefingScreen(yw);
        s_stage = ST_GO_WAIT;
        s_goWait.Arm(SDL_GetTicks());
        CoopMap::ShowLobby(yw);
        SetMessage(fmt::sprintf(Adv(Locale::ADV_FLOW_BRIEF_LIMIT), guest, (int)(CoopFlow::kBriefAckLimitMs / 1000)), false);
        Log(fmt::sprintf("GO waits up to %u s for the briefing of %s (briefing %d)", CoopFlow::kBriefAckLimitMs / 1000, guest, (int)s_briefId));
        return;
    }
    if ( v != GO_OK )
    {
        const std::string why = v == GO_BLOCKED ? Adv(Locale::ADV_COOP_RESTORE_FAILED)
                              : v == GO_NO_GUEST ? Adv(Locale::ADV_COOP_WAIT_PLAYER)
                              : v == GO_DATA ? Fill(Locale::ADV_NET_WAIT_DATA, waiting)
                              : Fill(Locale::ADV_COOP_WAIT_READY, guest);
        BriefingToLobby(yw, why, fmt::sprintf("GO refused (verdict %d: briefing %d, %d guest(s), held by %s)", (int)v, (int)s_briefId, (int)guests.size(),
                                                         guest.empty() ? "nobody" : guest.c_str()).c_str());
        return;
    }
    HostLaunch(yw, guests, true);
}

void BriefingCancelled(NC_STACK_ypaworld *yw)
{
    if ( !InBriefing() )
        return;
    if ( s_role == ROLE_GUEST )
        SendReady(yw, false);   // the host learns it: its GO is refused until this guest is ready again
    BriefingToLobby(yw, std::string(), "BACK");
}

void NoteReadyRev(NC_STACK_ypaworld *yw, int seat, bool rdy, int briefId, int briefLevel, uint32_t selRev, uint32_t readyRev,
                  uint32_t manifestId)
{
    NetSeats::Slot *sl = g_netShared.table.At(seat);
    if ( s_role != ROLE_HOST || !sl || !NetSeats::GuestSeat(seat) )
        return;
    if ( rdy && manifestId != CoopManifestNet::HostCurrent() )
    {
        // a READY (or briefing acknowledgement) given on another campaign state than the host's current one (it was on
        // its way when the host changed it): it counts for nothing, neither now nor when that seat's HELD comes
        Log(fmt::sprintf("%s (seat %d): READY given on manifest %u, the host's is %u: not ready", sl->name, seat, manifestId,
                         CoopManifestNet::HostCurrent()));
        rdy = false;
    }
    const ReadyNote n = ReadRule(selRev, g_netShared.selectionRev, readyRev, sl->readyRev, rdy, briefId, s_briefId,
                                 briefLevel, yw->_GameShell->netLevelID);
    if ( !n.apply )
    {
        Log(fmt::sprintf("%s (seat %d): an older READY (revision %u, last %u) changes nothing", sl->name, seat, readyRev, sl->readyRev));
        return;
    }
    sl->readyRev = readyRev;
    bool ready = n.ready;
    s_readyHeldFor[seat] = 0;
    if ( ready && !CoopManifestNet::SeatHolds(seat) )   // (given on the current manifest, its HELD not heard yet)
    {
        // READY before the host heard that the seat holds its current campaign state: not ready yet; it counts as soon
        // as the seat's acknowledgement of the current manifest arrives (CoopPage::SeatHoldsNow), unless anything changed
        ready = false;
        s_readyHeldFor[seat] = g_netShared.selectionRev ? g_netShared.selectionRev : 1;
        s_readyHeldGen[seat] = sl->generation;
        s_readyHeldId[seat] = CoopManifestNet::HostCurrent();
        Log(fmt::sprintf("%s (seat %d): READY without the host's current campaign state (manifest %u): not ready", sl->name, seat,
                         CoopManifestNet::HostCurrent()));
    }
    g_netShared.table.SetReady(seat, ready);
    sl->briefAck = n.ack ? (uint32_t)briefId : 0;
    sl->briefAckLevel = n.ack ? (briefLevel & 0xff) : 0;
    if ( n.ack )
        Log(fmt::sprintf("%s (seat %d) has briefing %d of mission %d on its screen", sl->name, seat, briefId, briefLevel));
    else if ( rdy && selRev != g_netShared.selectionRev )
        Log(fmt::sprintf("%s (seat %d): READY for an older selection (%u, now %u): not ready", sl->name, seat, selRev, g_netShared.selectionRev));
}

void NoteReady(NC_STACK_ypaworld *yw, uint64_t conn, const std::string &sender, int rdy, const uint8_t *rp)
{
    if ( s_role != ROLE_HOST )
        return;
    // by the sender's connection: its seat's READY and briefing acknowledgement (two players may share a name)
    const int seat = g_netShared.table.SeatOf(conn);
    NetSeats::Slot *sl = g_netShared.table.At(seat);
    if ( !sl || !NetSeats::GuestSeat(seat) )
        return;
    g_netShared.table.SetReady(seat, rdy != 0);
    if ( rdy && rp[0] == 1 )
    {
        sl->briefAck = rp[2];
        sl->briefAckLevel = rp[1];
        Log(fmt::sprintf("%s (seat %d) has briefing %d of mission %d on its screen", sender, seat, (int)rp[2], (int)rp[1]));
    }
    else if ( !rdy )
    {
        sl->briefAck = 0;
        sl->briefAckLevel = 0;
    }
    (void)yw;
}

void StartCancelled(NC_STACK_ypaworld *yw, const std::string &reason)
{
    (void)yw;
    if ( s_role != ROLE_HOST )
        return;
    s_cancelMsg = reason;
    Log("the start was cancelled: " + reason);
}

bool AcceptsLevelChange()
{
    return s_role != ROLE_GUEST || s_stage == ST_LOBBY;
}

void HostReadyInvalidate(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_HOST || !g_netShared.Host() || g_netShared.level <= 0 )
        return;
    // at once on the host: every guest's READY, its briefing receipt, a READY held for the campaign state and the READY
    // wait go, so no briefing opens on a READY given before the change (as a change of mission does)
    s_readyWait.Disarm();
    s_readySnap.clear();
    UserData *u = yw->_GameShell;
    for ( const TDPPlayerData &p : yw->_netDriver->GetPlayersData() )
        if ( !p.IsItMe() && p.Index < u->lobbyPlayers.size() )
            u->lobbyPlayers[p.Index].Ready = false;
    for ( int st = 1; st < NetSeats::kSeats; st++ )
    {
        g_netShared.table.SetReady(st, false);
        s_readyHeldFor[st] = 0;
    }
    ClearAcks();
    // the same mission under a new selection revision: a READY given for the one before is not one for this one (the
    // host's READY rule compares revisions; each guest takes the new revision and is asked again)
    g_netShared.selectionRev = g_netShared.selectionRev + 1 ? g_netShared.selectionRev + 1 : 1;
    uint8_t sel[8];
    NetSeats::PutU32LE(sel, (uint32_t)g_netShared.level);
    NetSeats::PutU32LE(sel + 4, g_netShared.selectionRev);
    CoopControl::SendToGuests(yw, CoopControl::CK_SELECTION, sel, sizeof(sel), true);
    yw->_netDriver->FlushBroadcastBuffer();
    Log(fmt::sprintf("a lobby option changed: every guest READY again for mission %d (selection revision %u)", g_netShared.level,
                     g_netShared.selectionRev));
}

void GuestOptionChanged(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_GUEST || !g_netShared.myReady )
        return;
    Log("the host changed a lobby option: this computer's READY is taken back");
    SendReady(yw, false);
}

void MissionEnded(NC_STACK_ypaworld *yw)
{
    if ( s_role == ROLE_NONE || s_stage != ST_MISSION )
        return;
    const TLevelInfo &li = yw->GetLevelInfo();
    Outcome out = OUT_LEFT;
    if ( s_role == ROLE_HOST )
    {
        if ( li.State == TLevelInfo::STATE_COMPLETED )
        {
            out = OUT_WON;
            if ( li.GateCompleteID >= 0 && li.GateCompleteID < (int)li.Gates.size() )
                s_passTo = li.Gates[li.GateCompleteID].PassToLevels;
        }
        else if ( yw->_playerHSDestroyed )
            out = OUT_LOST;
    }
    else
    {
        // the one record of how the host's mission ended here (src/shared_play.h): set when the host's end message
        // arrived (also with this guest's menu open) or when the host went away without one; nothing there = this
        // player left the mission itself
        int lvl = 0;
        const uint8_t o = SharedPlay::g_guestOutcome.Peek(&lvl);
        if ( o != SharedPlay::OUTCOME_NONE && lvl != li.LevelID )
            Log(fmt::sprintf("the host's result is for mission %d, not %d: not taken", lvl, li.LevelID));
        else if ( o == SharedPlay::OUTCOME_WON )
            out = OUT_WON;
        else if ( o == SharedPlay::OUTCOME_LOST )
            out = OUT_LOST;
        else if ( o == SharedPlay::OUTCOME_HOST_LEFT )
            out = OUT_HOST_LEFT;
        else if ( o == SharedPlay::OUTCOME_HOST_ENDED )
            out = OUT_HOST_ENDED;   // Exit Mission on the host: its lobby reopens, this game rejoins it
        else if ( o == SharedPlay::OUTCOME_RESTART )
            out = OUT_RESTART;      // the host restarts this mission: back to the lobby, the same mission again
        else if ( o == SharedPlay::OUTCOME_RETURN )
            out = OUT_RETURNED;     // the host returned everyone to the lobby
    }
    if ( s_role == ROLE_HOST && s_haveStats )
    {
        // the profile's totals as they were (a win adds its own score and time once, before the debriefing)
        yw->_playersStats = s_statsBefore;
        s_haveStats = false;
    }
    s_outcome = out;
    s_arrived = false;
    s_outcomeMission = li.LevelID;
    s_stage = ST_AFTER;
    const EndRule rule = EndFor(s_role, out);
    Log(fmt::sprintf("mission %d ended on the %s: %s (this profile: progress %s, played-together mark %s)", li.LevelID,
                     s_role == ROLE_HOST ? "host" : "guest", OutcomeName(out), rule.saveProgress ? "kept" : "not changed",
                     rule.markTogether ? "set" : "not set"));
}

// right after the mission was taken down, before the menus (and the debriefing) load anything
namespace
{
// a text file's bytes as the game wrote them (the save writer adds the line ends of the system again)
std::string AsWritten(const std::string &bytes)
{
    std::string o;
    o.reserve(bytes.size());
    for ( size_t i = 0; i < bytes.size(); i++ )
        if ( !(bytes[i] == '\r' && i + 1 < bytes.size() && bytes[i + 1] == '\n') )
            o += bytes[i];
    return o;
}
}

// The host's won co-op mission on disk, whole or not at all: its won state (written at the beam, the earlier one kept
// in memory) and the profile (one atomic replace). The profile of another campaign that exists keeps its own controls,
// video, sound and window layout; only the campaign state is the win's. When the profile cannot be written the won
// state goes back to what it was (none, or the earlier one). The start-up profile pointer and the marks follow only a
// profile that is on disk.
bool CommitWin(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    const bool foreign = CoopManifestNet::Foreign();
    const std::string fin = fmt::sprintf("save:%s/%d.fin", u->UserName, s_outcomeMission);
    if ( s_wonStateTried && !s_wonStateOk )
    {
        Log(fmt::sprintf("the won state %s could not be written: the win is not saved", fin));
        if ( s_hadFin )
            uaReplaceFile(fin, AsWritten(s_prevFin));
        else
            uaDeleteFile(fin);
        return false;
    }
    std::string text;
    s_textOnly = true;
    std::string existing;
    const bool mounted = foreign && CoopManifestNet::ProfileText(CoopManifestNet::Campaign(), u->UserName, &existing);
    bool built;
    if ( mounted )
    {
        std::string campaign;
        built = yw->SettingsText(u, kCampaignMask, &campaign, "user.txt");
        text = KeepOwnSettings(campaign, existing);
    }
    else
        built = yw->SettingsText(u, World::SDF_ALL, &text, "user.txt");
    s_textOnly = false;
    if ( foreign )
    {
        uaCreateDir("save:");
        uaCreateDir(fmt::sprintf("save:%s", u->UserName));
    }
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_WIN_SAVE_FAIL=profile: the first win's profile write fails at its flush to disk (the writer's own
    // fault switch: the new file is not put in place, the old one stays)
    static bool profileFaulted = false;
    if ( const char *f = getenv("UA_TEST_WIN_SAVE_FAIL") )
        if ( !strcmp(f, "profile") && !profileFaulted )
        {
            profileFaulted = true;
            SaveSafety::SetTestFault(SaveSafety::TF_SYNC);
            Log("test aid: the profile write of this win fails at its flush to disk");
        }
#endif
    const bool saved = built && uaReplaceFile(fmt::sprintf("save:%s/user.txt", u->UserName), text);
    if ( !saved )
    {
        // the won state goes back to what it was: none, or the earlier one
        if ( s_wonStateTried )
        {
            if ( s_hadFin )
                uaReplaceFile(fin, AsWritten(s_prevFin));
            else
                uaDeleteFile(fin);
        }
        SaveSafety::NoteFailure("user.txt", SDL_GetTicks());   // the notice is shown as for any failed save
        Log(fmt::sprintf("the profile could not be written: the won state %s %s", fin,
                         s_hadFin ? "is the earlier one again" : (uaFileExist(fin) ? "could NOT be removed" : "is removed")));
        return false;
    }
    if ( FSMgr::FileHandle *fil = uaOpenFileAlloc(fmt::sprintf("save:%s/sgisold.txt", u->UserName), "w") )
        delete fil;
    if ( !foreign && !u->KeepStartDefault && !uaReplaceFile("env:user.def", u->UserName) )
        Log("the start-up profile pointer could not be written (the win itself is saved)");
    Log(fmt::sprintf("the win of mission %d is saved in %s's profile%s", s_outcomeMission, u->UserName,
                     mounted ? " (that profile's own settings kept)" : ""));
#ifdef UA_TEST_HOOKS
    std::string disk;
    if ( ReadText(fmt::sprintf("save:%s/user.txt", u->UserName), &disk) )
    {
        uint32_t h = 2166136261u;
        for ( unsigned char c : disk )
            h = (h ^ c) * 16777619u;
        Log(fmt::sprintf("user.txt after the win: %d bytes, fnv %08x", (int)disk.size(), h));
    }
#endif
    MarkTogether(yw, s_outcomeMission);
    return true;
}

void AfterTeardown(NC_STACK_ypaworld *yw)
{
    if ( s_stage != ST_AFTER )
        return;
    UserData *u = yw->_GameShell;
    // the host's menu asked for a restart or a return (the END said so, src/coop_flow_net.h): nothing is saved
    if ( s_role == ROLE_HOST && CoopFlowNet::LastResult() == CoopFlow::RES_RESTART )
        s_outcome = OUT_RESTART;
    else if ( s_role == ROLE_HOST && CoopFlowNet::LastResult() == CoopFlow::RES_RETURN )
        s_outcome = OUT_RETURNED;
    s_winSaved = false;
    if ( s_role == ROLE_HOST && s_outcome == OUT_WON && yw->_practiceReplay )
    {
        Log(fmt::sprintf("practice replay of mission %d won: nothing is saved, the campaign stays as it was", s_outcomeMission));
        BaseRestore(yw, "the practice replay ended");
        s_dirty = true;   // the debriefing reads the level file again
        return;
    }
    if ( !(s_role == ROLE_HOST && EndFor(ROLE_HOST, s_outcome).saveProgress) )
    {
        BaseRestore(yw, "the mission ended");
        s_dirty = true;   // the debriefing reads the level file again
        return;
    }
    // the host's win: its score and play time once, the player's own restart file back, then one save
    s_scoreFold = true;
    yw_calcPlayerScore(yw);
    s_scoreFold = false;
    if ( s_restoreFailed )
    {
        // the state the win was played from is not sound: nothing is saved from it
        Log(fmt::sprintf("the win of mission %d is NOT saved: the campaign state could not be put back before", s_outcomeMission));
        s_dirty = true;
        return;
    }
    if ( !CommitWin(yw) )
    {
        // not on disk: the campaign stays as it was before the mission (the session goes on, nothing opens)
        Log(fmt::sprintf("the win of mission %d could NOT be saved: nothing of it is on disk, no played-together mark, the campaign stays "
                         "as before it", s_outcomeMission));
        BaseRestore(yw, "the win could not be saved");
        s_dirty = true;   // the debriefing reads the level file again
        return;
    }
    s_winSaved = true;
    // the won state is the campaign state from now on (taken before the debriefing reads anything)
    if ( !BaseTake(yw, "after the win") )
        s_restoreFailed = true;
    s_unlocked |= CoopManifestNet::OpenCampaigns(yw, u->UserName);
    s_dirty = true;   // the debriefing reads the level file again
}

void AfterMission(NC_STACK_ypaworld *yw)
{
    if ( s_stage != ST_AFTER )
        return;
    if ( s_role == ROLE_HOST )
    {
        GatherMissions(yw);
        std::vector<int> status;
        for ( const TMapRegionInfo &r : yw->_globalMapRegions.MapRegions )
            status.push_back(r.Status);
        const int next = s_outcome == OUT_WON ? NextMission(s_missions, s_passTo, status, s_outcomeMission)
                                              : (MissionIndex(s_outcomeMission) >= 0 ? s_outcomeMission : NextMission(s_missions, {}, status, 0));
        s_missionAt = std::max(0, MissionIndex(next));
        // a won finale: the next campaign opens for everyone in the lobby (when it is installed here)
        const int chain = s_outcome == OUT_WON ? CoopManifest::NextAfterWin(CoopManifestNet::Campaign(), s_outcomeMission) : -1;
        bool installed[CoopManifest::CAMP_COUNT];
        for ( int c = 0; c < CoopManifest::CAMP_COUNT; c++ )
            installed[c] = CoopManifestNet::Installed(c);
        s_chainTo = s_outcome == OUT_WON && !s_restoreFailed
                  ? CoopManifest::ChainAfterWin(CoopManifestNet::Campaign(), s_outcomeMission, yw->_practiceReplay, s_winSaved, installed)
                  : -1;
        if ( chain >= 0 )
            Log(fmt::sprintf("the finale of %s is won: the next campaign %s %s", CoopManifestNet::CampaignName(CoopManifestNet::Campaign()),
                             CoopManifestNet::CampaignName(chain), s_chainTo >= 0 ? "opens in the lobby" : "does not open (not installed here, the win not on disk, or a practice replay): the session stays"));
        if ( CoopFlowNet::SessionKept() && u_InSession(yw) )
        {
            // the session was kept (src/coop_flow_net.h): no new session; the lobby opens on the title after the
            // debriefing with the same players in the same seats, on the next mission (a restart: the same one)
            s_afterNext = s_outcome == OUT_RESTART ? s_outcomeMission : CurrentMission();
            s_stage = ST_AFTER;
            Log(fmt::sprintf("after mission %d (%s): the session is kept; the lobby offers mission %d%s", s_outcomeMission,
                             OutcomeName(s_outcome), s_afterNext, s_outcome == OUT_RESTART ? " (restart)" : ""));
            return;
        }
        // the guest's game joins this new session by itself (the network game's session ends with every mission); the
        // router helper's session ends with the old listener first, so no answer queued for it is applied to the new one
        NetHelpGame::HostEnded();
        LanNextSession();   // lanfind hook: the same game on the home network's list (its number kept)
        StartHosting(yw, s_joinKey);   // the same join key: the guests' codes still work
        s_stage = ST_AFTER;   // the lobby opens on the title after the debriefing
        Log(fmt::sprintf("after mission %d (%s): the session is open again on mission %d", s_outcomeMission,
                         OutcomeName(s_outcome), CurrentMission()));
        return;
    }
    if ( s_role == ROLE_GUEST )
    {
        s_afterLoss = false;
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_GUEST_GONE_EARLY=lost|left|released|none: the connection to the host ends while this
        // guest takes the mission down (before the debriefing), with that cause (none: no cause recorded)
        int earlyKind = -1;
        if ( const char *e = getenv("UA_TEST_GUEST_GONE_EARLY") )
        {
            static bool once = false;
            if ( !once && GuestRejoins(s_outcome) )
            {
                once = true;
                earlyKind = !strcmp(e, "lost") ? NC_STACK_windp::END_LOST : !strcmp(e, "left") ? NC_STACK_windp::END_HOST_LEFT
                          : !strcmp(e, "released") ? NC_STACK_windp::END_RELEASED : NC_STACK_windp::END_NONE;
                Log(fmt::sprintf("test: the connection to the host ends while the mission is taken down (%s)", e));
                yw->_GameShell->yw_netcleanup();
            }
        }
#endif
        if ( GuestRejoins(s_outcome) && CoopFlowNet::SessionKept() && u_InSession(yw) )
        {
            // the session was kept: this game is still in it, in the same seat; it goes back to the lobby after the
            // debriefing (no rejoin)
            s_rejoin = false;
            Log("after the mission: the session is kept; back to the host's lobby from the title");
        }
        else if ( GuestRejoins(s_outcome) )
        {
            // the connection had already ended while the mission was taken down: nothing is armed here; after the
            // debriefing the same rule as for a loss during it decides (src/lobby_guard.h RejoinsAfter): a release or an
            // end on purpose never rejoins, only a lost or timed-out connection does, no cause gets a plain line
            s_goneKind = yw->_netDriver->Ended();
#ifdef UA_TEST_HOOKS
            if ( earlyKind >= 0 )
                s_goneKind = earlyKind;
#endif
            const std::string released = ReleasedLine(yw);
            s_releasedKept = released;   // (shown once the title opens)
            s_rejoin = false;
            s_afterLoss = true;
            Log(fmt::sprintf("after the mission: the connection to the host had already ended (end kind %d%s): decided after "
                             "the debriefing", s_goneKind, released.empty() ? "" : ", released"));
        }
        else
        {
            s_role = ROLE_NONE;
            s_releasedKept = ReleasedLine(yw);   // removed from the session at the mission's end (the END never came)
            Log(std::string("after the mission: ") + (!s_releasedKept.empty() ? "the host left this computer behind"
                                                      : s_outcome == OUT_HOST_LEFT ? "the host is gone (" + CoopFlowNet::GoneLine(yw, yw_netSharedGoneKind(), false) + ")"
                                                      : "this player left") +
                ": back to the title");
        }
    }
}


#ifdef UA_TEST_HOOKS
namespace
{
// UA_COOP_GATE=<s>[:<beam s>] on a co-op host: at <s> s of mission the first gate and its key sectors become the shared
// station's (the game opens the gate itself) and the station's first squad is sent there; at <beam s> (default <s>+40)
// the station beams into the gate through the beam command a click gives: the game's own gate code ends the mission
// (won state, carried units, the restart file) as when a player does it
void GateAid(NC_STACK_ypaworld *yw)
{
    static int openAt = -2, beamAt = -1;
    static bool opened = false, beamed = false;
    if ( openAt == -2 )
    {
        openAt = -1;
        if ( const char *v = getenv("UA_COOP_GATE") )
        {
            openAt = atoi(v);
            const char *c = strchr(v, ':');
            beamAt = c ? atoi(c + 1) : openAt + 40;
        }
    }
    if ( openAt < 0 || yw->_levelInfo.Gates.empty() || !yw->_userRobo )
        return;
    const int sec = (int)(yw->_timeStamp / 1000);
    if ( sec < 2 )
        opened = beamed = false;   // a new mission
    TMapGate &gate = yw->_levelInfo.Gates[0];
    const int owner = yw->_userRobo->_owner;
    if ( !opened && sec >= openAt && gate.PCell )
    {
        opened = true;
        yw->CellSetOwner(gate.PCell, owner);
        for ( TMapKeySector &ks : gate.KeySectors )
            if ( ks.PCell )
                yw->CellSetOwner(ks.PCell, owner);
        NC_STACK_ypabact *sq = NULL;
        for ( NC_STACK_ypabact *c : yw->_userRobo->_kidList )
            if ( c->_bact_type != BACT_TYPES_GUN && c->_status != BACT_STATUS_DEAD )
            {
                sq = c;
                break;
            }
        if ( NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo) )
            if ( sq )
            {
                update_msg m = yw->_updateMessage;
                m.user_action = World::DOACTION_2;
                m.selectBact = sq;
                m.target_Bact = NULL;
                m.target_Sect = gate.PCell;
                m.target_point = World::SectorIDToCenterPos3(gate.CellId);
                m.protoID = 0;
                m.energy = 0;
                robo->QueuedCommand(&m);
            }
        printf("[COOP-TEST] t=%d s: gate %d,%d and %d key sectors given to the shared station; %s\n", sec,
               gate.CellId.x, gate.CellId.y, (int)gate.KeySectors.size(), sq ? "its first squad sent there" : "no squad to send");
        fflush(stdout);
    }
    // held for the shared station while it is not open (enemy units nearby take the sectors back), until the mission
    // ends, also after the beam order: an enemy
    // retaking a key sector in the two seconds of the exit would close the gate under the station and the exit would
    // never finish
    if ( opened && gate.PCell && gate.PCell->PurposeType != cellArea::PT_GATEOPENED )
    {
        yw->CellSetOwner(gate.PCell, owner);
        for ( TMapKeySector &ks : gate.KeySectors )
            if ( ks.PCell )
                yw->CellSetOwner(ks.PCell, owner);
    }
    // a few seconds before the beam: the first squad's vehicles stand on the gate sector (the units it carries)
    static bool placed = false;
    if ( sec < 2 )
        placed = false;
    if ( opened && !beamed && !placed && sec >= beamAt - 3 && gate.PCell )
    {
        placed = true;
        int moved = 0;
        const vec3d at = World::SectorIDToCenterPos3(gate.CellId);
        for ( NC_STACK_ypabact *c : yw->_userRobo->_kidList )
            if ( c->_bact_type != BACT_TYPES_GUN && c->_status != BACT_STATUS_DEAD )
            {
                std::vector<NC_STACK_ypabact *> units{c};
                for ( NC_STACK_ypabact *k : c->_kidList )
                    units.push_back(k);
                for ( NC_STACK_ypabact *u : units )
                {
                    u->_position.x = at.x + 60.0 * (moved % 3 - 1);
                    u->_position.z = at.z + 60.0 * (moved / 3 % 3 - 1);
                    u->_old_pos = u->_position;
                    moved++;
                }
                break;
            }
        printf("[COOP-TEST] t=%d s: %d vehicles of the first squad put on the gate sector\n", sec, moved);
        fflush(stdout);
    }
    if ( opened && !beamed && sec >= beamAt && gate.PCell && gate.PCell->PurposeType == cellArea::PT_GATEOPENED )
    {
        beamed = true;
        NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
        int carried = 0;
        for ( NC_STACK_ypabact *u : gate.PCell->unitsList )
            if ( u->_owner == owner && u->_bact_type != BACT_TYPES_ROBO && u->_status != BACT_STATUS_DEAD )
                carried++;
        if ( robo )
        {
            update_msg m = yw->_updateMessage;
            vec3d to = World::SectorIDToCenterPos3(gate.CellId);
            ypaworld_arg136 probe;
            probe.vect = vec3d(0, 50000.0, 0);
            probe.flags = 0;
            probe.stPos = vec3d(to.x, -25000.0, to.z);
            yw->ypaworld_func136(&probe);
            to.y = (probe.isect ? (float)probe.isectPos.y : to.y) - robo->_height;
            m.user_action = World::DOACTION_10;
            m.energy = 0;
            m.selectBact = NULL;
            m.target_Bact = NULL;
            m.target_Sect = gate.PCell;
            m.target_point = to;
            robo->QueuedCommand(&m);
        }
        printf("[COOP-TEST] t=%d s: the station beams into the gate (gate %s, %d of its units in the gate sector)\n", sec,
               gate.PCell->PurposeType == cellArea::PT_GATEOPENED ? "open" : "NOT open", carried);
        fflush(stdout);
    }
}
}
#endif

void MissionFrame(NC_STACK_ypaworld *yw)
{
    if ( s_role == ROLE_HOST && s_stage == ST_MISSION ) MeetHostFrame(yw);
    LanHostFrame(yw);   // lanfind hook: the home network's answers say "in a mission" (and whether friends may join)
    // (also while the host's in-mission menu is open: the shared world goes on there)
    if ( s_role != ROLE_HOST || s_stage != ST_MISSION || !yw->_isNetGame || !g_netShared.Host() ||
         (yw->_levelInfo.State != TLevelInfo::STATE_PLAYING && yw->_levelInfo.State != TLevelInfo::STATE_PAUSED) )
        return;
#ifdef UA_TEST_HOOKS
    GateAid(yw);
#endif
    // the shared station destroyed: after a few seconds of its death the mission is lost for both (the end message
    // tells the guest); the station's own state decides, not who destroyed it
    const bool dead = !yw->_userRobo || yw->_userRobo->_status == BACT_STATUS_DEAD;
    if ( !dead )
        return;
    const uint32_t t = (uint32_t)yw->_timeStamp;
    if ( !s_deadAt )
    {
        s_deadAt = t ? t : 1;
        Log(fmt::sprintf("the shared station is destroyed at t=%u s", t / 1000));
        return;
    }
    if ( t - s_deadAt >= 4000 && !s_lossPending )
    {
        // set after the frame (AfterProcess): the open menu sets its own state during the frame
        s_lossPending = true;
        Log("the mission is lost: the shared station was destroyed");
    }
}

#ifdef UA_TEST_HOOKS
namespace
{
// UA_COOP_MGUN_LOG=<s> in a co-op mission (host and guest): every <s> s of mission, per owner, how many units fired
// their machine gun in how many frames since the last line (the unit's fire flag, or its last minigun frame under the
// high-rate rules, src/frame_rate.h)
void MinigunLog(NC_STACK_ypaworld *yw)
{
    static int every = -1, nextAt = 0;
    static uint32_t frames[8] = {}, shots[8] = {};
    static std::set<uint32_t> units[8];
    static uint32_t gates = 0;
    if ( every == -1 )
        every = getenv("UA_COOP_MGUN_LOG") ? std::max(1, atoi(getenv("UA_COOP_MGUN_LOG"))) : 0;
    if ( !every || s_stage != ST_MISSION || yw->_levelInfo.State != TLevelInfo::STATE_PLAYING &&
                                             yw->_levelInfo.State != TLevelInfo::STATE_PAUSED )
        return;
    bool fired[8] = {};
    auto look = [&](NC_STACK_ypabact *u) {
        // the fire flag a machine gun sets while it fires (any frame rate), or the high-rate rules' own record of it
        const bool flag = u->_mgun != -1 && (u->_status_flg & BACT_STFLAG_FIRE);
        const bool gate = u->_mgunGate.live && u->_mgunGate.frame == yw->_fireFrame;
        if ( (flag || gate) && u->_owner < 8 )
        {
            fired[u->_owner] = true;
            shots[u->_owner]++;
            units[u->_owner].insert(u->_gid);
            gates += gate;
        }
    };
    for ( NC_STACK_ypabact *r : yw->_unitsList )
    {
        look(r);
        for ( NC_STACK_ypabact *sq : r->_kidList )
        {
            look(sq);
            for ( NC_STACK_ypabact *f : sq->_kidList )
                look(f);
        }
    }
    for ( int o = 0; o < 8; o++ )
        frames[o] += fired[o];
    const int sec = (int)(yw->_timeStamp / 1000);
    if ( sec < nextAt )
        return;
    nextAt = sec + every;
    std::string line;
    for ( int o = 0; o < 8; o++ )
        if ( shots[o] )
            line += fmt::sprintf("  owner %d: %d units, %u unit-frames, %u frames", o, (int)units[o].size(), shots[o], frames[o]);
    Log(fmt::sprintf("minigun fire at t=%d s (%s, this side's owner %d, %s rules, %u unit-frames in the high-rate record):%s",
                     sec, s_role == ROLE_HOST ? "host" : "guest", yw->_userRobo ? yw->_userRobo->_owner : -1,
                     yw->HighRate() ? "high-rate" : "1998", gates, line.empty() ? " none" : line.c_str()));
    gates = 0;
    for ( int o = 0; o < 8; o++ )
    {
        frames[o] = shots[o] = 0;
        units[o].clear();
    }
}
}
#endif

void AfterProcess(NC_STACK_ypaworld *yw)
{
#ifdef UA_TEST_HOOKS
    MinigunLog(yw);
#endif
    if ( !s_lossPending || s_role != ROLE_HOST || s_stage != ST_MISSION )
        return;
    TLevelInfo &li = yw->_levelInfo;
    if ( li.State != TLevelInfo::STATE_PLAYING && li.State != TLevelInfo::STATE_PAUSED )
        return;
    s_lossPending = false;
    yw->_playerHSDestroyed = true;
    li.State = TLevelInfo::STATE_ABORTED;
}

bool KeepsRestartFile()
{
    return s_role == ROLE_HOST && s_stage == ST_MISSION;
}

void ProfileLoaded(NC_STACK_ypaworld *yw, const std::string &userName)
{
    if ( !s_restoreFailed || s_role != ROLE_NONE )
        return;
    // the player loaded a profile again after a failed put-back: the tables as a fresh start has them, then that
    // profile's campaign from its file; that is the complete reload the block waits for
    std::string text;
    const char *fail = NULL;
    if ( !ReadText(fmt::sprintf("save:%s/user.txt", userName), &text) )
        fail = "its file could not be read";
    else
        fail = LoadCampaign(yw, text, false);
    if ( fail )
    {
        Log(std::string("the profile reload did not clear the block: ") + fail);
        return;
    }
    s_restoreFailed = false;
    s_dirty = false;
    s_base.clear();
    s_haveBase = false;
    ReleaseCallsign(yw->_GameShell);
    Log(fmt::sprintf("profile %s loaded again: the campaign state is sound, profile writes allowed again", userName));
}

void HostResumeBuilt(NC_STACK_ypaworld *yw)
{
    // the saved game is built: GO's exclusions now, before the roster goes on to the mission (a seat that sits out the
    // campaign is never counted as playing it)
    NC_STACK_windp *dp = yw->_netDriver;
    const std::vector<uint64_t> ids = s_resumeExtra;
    s_resumeExtra.clear();
    if ( !dp )
        return;
    const std::vector<uint64_t> now = dp->FreshMemberIds();
    for ( uint64_t id : ids )
        if ( std::find(now.begin(), now.end(), id) != now.end() )
            ExcludeAtGo(yw, dp, id, "resume built");
}

void LoadFailed(NC_STACK_ypaworld *yw)
{
    if ( s_role == ROLE_NONE )
        return;
    UserData *u = yw->_GameShell;
    if ( s_role == ROLE_HOST && CoopSaveNet::LoadFailed() )
    {
        s_resumeExtra.clear();   // nobody was excluded: everyone stays in the lobby
        // the host's saved game could not be loaded: nobody got a start (the guests wait in their lobby), so the session
        // stays; everyone is in the lobby again and is told why
        Log("the saved game could not be loaded here: back to the lobby, the session stays");
        CoopSaveNet::ClearLoadFailed();
        CoopSaveNet::HostTellLoadFailed(yw);   // every guest says why too
        BaseRestore(yw, "the saved game could not be loaded");
        s_dirty = false;
        s_haveStats = false;
        s_stage = ST_LOBBY;
        s_outcome = OUT_NONE;
        u->EnvMode = ENVMODE_TITLE;
        g_netShared.loaded = false;
        g_netShared.startSet.clear();
        int open = NC_STACK_windp::LOCK_OPEN;
        yw->_netDriver->LockSession(&open);
        HostReadyInvalidate(yw);
        s_resumeFailMsg = Adv(Locale::ADV_SAVE_LOAD_FAILED);
        return;
    }
    Log("the mission could not be built here: back to the title");
    if ( s_role == ROLE_HOST )
        s_haveStats = false;
    EndSession(yw, "the mission could not be built");
    u->EnvMode = ENVMODE_TITLE;
    s_failMsg = Adv(Locale::ADV_SKIRMISH_LOADFAIL);
}

void Shutdown(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    if ( !u || (s_role == ROLE_NONE && !s_haveBase && !s_holdCallsign && !s_dirty) )
        return;
    // a guest's game quits from the host's session: its profile, start-up profile pointer and callsign are not written
    // on the way out (nothing of the session may reach them)
    if ( s_role == ROLE_GUEST )
        s_quitAsGuest = true;
    if ( InBriefing() )
    {
        if ( yw->_levelInfo.State == TLevelInfo::STATE_BRIEFING )
            yw->FreeBriefing();
        yw->_levelInfo.State = TLevelInfo::STATE_MENU;
    }
    else if ( yw->_levelInfo.State == TLevelInfo::STATE_DEBRIEFING )
    {
        yw->FreeDebrief();
        yw->_levelInfo.State = TLevelInfo::STATE_MENU;
    }
    EndSession(yw, "the game quits");
    ClosePanel(yw);
}

bool ProfileWriteAllowed(const std::string &fileName)
{
    if ( CoopManifestNet::Foreign() && !s_committing )
    {
        // another campaign's folders: only the host's won mission is saved there (its own profile of that campaign)
        Log(fmt::sprintf("%s not written: this game plays another campaign than its own now", fileName));
        return false;
    }
    if ( s_committing || fileName == "settings.tmp" )
        return true;   // (settings.tmp is a single-player mission's own pre-mission copy, not a profile file)
    if ( !s_restoreFailed && !s_dirty )
        return true;
    Log(fmt::sprintf("%s not written: %s", fileName, s_restoreFailed ? "the campaign state could not be put back"
                                                                      : "the live campaign state holds a co-op mission's rules"));
    return false;
}

void SeatHoldsNow(int seat)
{
    if ( s_role != ROLE_HOST || !NetSeats::GuestSeat(seat) || !s_readyHeldFor[seat] )
        return;
    const bool same = s_readyHeldFor[seat] == (g_netShared.selectionRev ? g_netShared.selectionRev : 1u) &&
                      s_readyHeldGen[seat] == g_netShared.table.slots[seat].generation &&
                      s_readyHeldId[seat] == CoopManifestNet::HostCurrent();
    s_readyHeldFor[seat] = 0;
    if ( !same || !CoopManifestNet::SeatHolds(seat) )
        return;
    g_netShared.table.SetReady(seat, true);
    Log(fmt::sprintf("%s (seat %d) holds the host's campaign state now: its READY counts", g_netShared.table.slots[seat].name, seat));
}

void PrepareWinFolder(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_HOST || s_stage != ST_MISSION || !CoopManifestNet::Foreign() || yw->_practiceReplay )
        return;
    // the campaign's save folder and the profile folder in it (each made when it is not there)
    uaCreateDir("save:");
    if ( uaCreateDir(fmt::sprintf("save:%s", yw->_GameShell->UserName)) )
        Log(fmt::sprintf("the host's profile folder of campaign %s is there for the won state", CoopManifestNet::CampaignName(CoopManifestNet::Campaign())));
}

void NoteWonState(NC_STACK_ypaworld *yw, bool ok)
{
    (void)yw;
    if ( s_role != ROLE_HOST || s_stage != ST_MISSION )
        return;
    s_wonStateTried = true;
    s_wonStateOk = ok;
    Log(fmt::sprintf("the won state of this mission %s", ok ? "is written" : "could NOT be written"));
}

bool SkipsQuitSave()
{
    if ( s_quitAsGuest )
        Log("the game quits from a guest's co-op session: the profile is not saved on the way out");
    return s_quitAsGuest;
}

bool KeepsCallsignFile()
{
    return s_textOnly || s_holdCallsign;
}

bool KeepsTipOfDay()
{
    return s_role != ROLE_NONE;
}

uint32_t CampaignDigest()
{
    return s_haveBase ? CoopSave::Fnv(s_base) : 0;
}

bool OwnsRestore()
{
    return s_role != ROLE_NONE && (s_stage == ST_MISSION || s_stage == ST_AFTER);
}

bool HostCommitsWin()
{
    return s_role == ROLE_HOST && s_stage == ST_AFTER && s_outcome == OUT_WON;
}

bool HostWonNow(NC_STACK_ypaworld *yw)
{
    (void)yw;
    return HostCommitsWin();
}

bool HostCountsScore()
{
    return s_scoreFold;
}

// ---- the shared campaign map's hooks into the lobby (src/coop_map.h): the page stays the session's owner
void HidePanel(NC_STACK_ypaworld *yw)
{
    ClosePanel(yw);
}

void ShowPanel(NC_STACK_ypaworld *yw)
{
    OpenPanelLobby(yw);
}

bool InLobbyStage()
{
    return s_stage == ST_LOBBY;
}

int LobbyMission()
{
    return s_role == ROLE_HOST ? CurrentMission() : g_netShared.level;
}

bool MissionOffered(int region)
{
    return s_role == ROLE_HOST && MissionIndex(region) >= 0;
}

bool MapChoose(NC_STACK_ypaworld *yw, int region)
{
    if ( s_role != ROLE_HOST || MissionIndex(region) < 0 || region == CurrentMission() )
        return false;
    if ( s_stage != ST_LOBBY )
    {
        // the agreed mission stays while a start is under way: the same rule as the list's
        Log(fmt::sprintf("mission change on the map refused: the start of mission %d is under way", CurrentMission()));
        SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
        return false;
    }
    if ( s_restartPending )
    {
        Log(fmt::sprintf("mission change on the map refused: the restart of mission %d is pending", s_restartLevel));
        return false;
    }
    s_missionAt = MissionIndex(region);
    HostSetMission(yw, CurrentMission());
    s_lastLevelSeen = CurrentMission();
    if ( s_role == ROLE_NONE )
        return false;
    Log(fmt::sprintf("mission: %d (%s), chosen on the map", CurrentMission(), yw->GetLevelName(CurrentMission())));
    SetMessage(std::string(), false);
    if ( s_open )
        Rebuild(yw);
    return true;
}

void MapStep(NC_STACK_ypaworld *yw, int dir)
{
    const int n = (int)s_missions.size();
    if ( s_role != ROLE_HOST || n == 0 )
        return;
    MapChoose(yw, s_missions[((s_missionAt + (dir < 0 ? -1 : 1)) % n + n) % n]);
}

void MapBriefing(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_HOST )
        return;
    if ( s_stage != ST_LOBBY )
    {
        Log("briefing on the map refused: a start is under way");
        SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
        return;
    }
    if ( s_restartPending )
    {
        Log(fmt::sprintf("briefing refused: the restart of mission %d is pending", s_restartLevel));
        return;
    }
    SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    if ( CoopSaveNet::HostChosen() )
        HostResume(yw, "the shared map");   // a saved game resumes without a briefing
    else
        HostShowBriefing(yw, true, false);   // (the question is asked on the lobby page only)
}

void MapReady(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_GUEST || s_stage != ST_LOBBY )
        return;
    const bool now = g_netShared.myReady;
    if ( !now && CoopManifestNet::GuestMissing() )
    {
        // the host's campaign cannot be played here, and no selection changes that: the lobby page instead of the map, where
        // the warning shows whole on its two lines (why, then when to join again)
        Log("READY refused on the map: the host's campaign cannot be played here: the lobby page shows why");
        CoopMap::Back(yw);
        SendReady(yw, true);
        return;
    }
    if ( !now && !CoopMap::ReadyAllowed() )
    {
        // the map shows a mission this computer has not got as its lobby selection yet: READY would be for another one
        Log(fmt::sprintf("READY refused on the map: the host's choice has not arrived (checked mission %d, selection %u)",
                         g_netShared.level, g_netShared.selectionRev));
        SetMessage(Adv(Locale::ADV_MAP_READY_WAIT), false);
        return;
    }
    if ( !now && s_restoreFailed )
    {
        SetMessage(Adv(Locale::ADV_COOP_RESTORE_FAILED), true);
        return;
    }
    SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    SendReady(yw, !now);
}

void MapBack(NC_STACK_ypaworld *yw)
{
    CoopMap::Back(yw);
}

void MapDifficulty(NC_STACK_ypaworld *yw, int dir, const char *how)
{
    HostDifficulty(yw, dir, how);
}

void MapScaling(NC_STACK_ypaworld *yw, const char *how)
{
    HostScaling(yw, how);
}

void MapStation(NC_STACK_ypaworld *yw, const char *how)
{
    if ( s_role != ROLE_HOST )
        return;
    SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    HostStation(yw, how);
}

void MapTurning(NC_STACK_ypaworld *yw, const char *how)
{
    if ( s_role != ROLE_HOST )
        return;
    SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    HostTurning(yw, how);
}

void MapFriendlyFire(NC_STACK_ypaworld *yw, const char *how)
{
    if ( s_role != ROLE_HOST || FixedBySave("direct friendly fire") )
        return;
    if ( s_stage != ST_LOBBY || s_restartPending )
    {
        Log(fmt::sprintf("direct friendly fire change refused (%s): a start is under way", how));
        SetMessage(Adv(Locale::ADV_MAP_START_UNDERWAY), false);
        return;
    }
    SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    Log(fmt::sprintf("direct friendly fire changed from %s", how));
    CoopCombat::HostSet(yw, CoopCombat::Shown() == CoopCombat::FF_ON ? CoopCombat::FF_OFF : CoopCombat::FF_ON);
    Rebuild(yw);
}

void MapCampaign(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_HOST || s_stage != ST_LOBBY || s_restartPending )
        return;
    const int cur = CoopManifestNet::Campaign();
    const int next = CoopManifest::CycleCampaign(cur, s_unlocked);
    if ( next == cur || !CoopManifest::ValidCampaign(next) )
    {
        Log(fmt::sprintf("campaign key: no other open campaign (open %d)", (int)s_unlocked));
        return;
    }
    SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_BUTTON);
    CoopSaveNet::HostDrop("the host changed the campaign");   // (a saved game belongs to its campaign)
    if ( !SwitchCampaign(yw, next, "the host's choice on the map") )
    {
        SetMessage(Adv(Locale::ADV_MAN_SWITCH_FAILED), true);
        return;
    }
    // the new campaign's manifest goes out before the new selection: no guest checks the new mission in the old campaign
    ManifestFrame(yw, true);
    // a new selection: every guest's READY and data check start again (src/net_shared.h selection revision)
    HostSetMission(yw, CurrentMission());
    s_lastLevelSeen = CurrentMission();
    if ( s_open )
        Rebuild(yw);
    SetMessage(Fill(Locale::ADV_MAN_CAMPAIGN, CoopManifestNet::CampaignName(next)), false);
}

std::string CampaignLine()
{
    const int c = CoopManifestNet::Campaign();
    if ( !CoopManifest::ValidCampaign(c) || s_role == ROLE_NONE )
        return std::string();
    int open = 0;
    for ( int i = 0; i < CoopManifest::CAMP_COUNT; i++ )
        open += (s_unlocked >> i) & 1;
    return Fill(s_role == ROLE_HOST && open > 1 ? Locale::ADV_MAN_CAMPAIGN_HOST : Locale::ADV_MAN_CAMPAIGN, CoopManifestNet::CampaignName(c));
}

bool HostCancelStart(NC_STACK_ypaworld *yw)
{
    if ( s_role != ROLE_HOST || (s_stage != ST_GO_WAIT && s_stage != ST_BRIEF_PENDING) )
        return false;
    s_goWait.Disarm();
    Log("the waiting start is cancelled (Back): the guests' briefings close");
    BriefingToLobby(yw, Adv(Locale::ADV_BRIEF_CANCEL_HOST), "the host cancelled the start with Back");
    return true;
}

bool BriefingDeferred()
{
    return s_deferred.valid;
}

int BriefingGuestsLeft()
{
    return (int)SnapshotGuests().size();
}

void AfterMovie(NC_STACK_ypaworld *yw)
{
    // the movie player has returned: a briefing open or close that came meanwhile is taken now, once
    if ( s_deferred.valid )
    {
        const Deferred d = s_deferred;
        s_deferred = Deferred();
        Log(fmt::sprintf("the briefing %s kept during the video is taken now (number %u)", d.open ? "open" : "close", d.serial));
        BriefingFromHost(yw, d.open, d.id, d.selRev, d.serial);
    }
    // the start came while the video played (the host's GO): the page starts the mission now, as it does in a frame
    if ( yw->_GameShell->envAction.action == EnvAction::ACTION_NETPLAY )
        Frame(yw);
}

const std::string &MessageLine(bool *error)
{
    *error = s_msgError;
    static std::string shown;
    shown = Masked(s_msg);
    return shown;
}

void Note(const std::string &text, bool error)
{
    SetMessage(text, error);
}

void DrawOverlay(NC_STACK_ypaworld *yw)
{
    if ( !GuestBriefing() || s_stage != ST_BRIEFING || yw->_GameShell->EnvMode != ENVMODE_SINGLEPLAY )
        return;
    // the guest's waiting line, in the bottom bar between BACK and the (disabled) start button (one buffer, reused)
    static CmdStream buf;
    buf.clear();
    FontUA::select_tileset(&buf, 0);
    FontUA::set_center_xpos(&buf, (int16_t)(yw->_screenSize.x / 4 - yw->_screenSize.x / 2));
    FontUA::set_center_ypos(&buf, (int16_t)(yw->_screenSize.y - yw->_fontH - 1 - yw->_screenSize.y / 2));
    FontUA::copy_position(&buf);
    static std::string line, made, first, second;
    static uint64_t madeFont = 0;
    static int madeW = 0;
    if ( CoopMap::GuestOverlay(&line) )
    {
        // a line about the host's video: the whole room between BACK and the start button; measured, and split over
        // two rows (the second above the bar) when a language's sentence is wider than that room
        const int room = yw->_screenSize.x * 56 / 100;
        if ( line != made || madeFont != GFX::Engine.UiArtGen() || madeW != room )
        {
            made = line;
            madeFont = GFX::Engine.UiArtGen();
            madeW = room;
            auto measure = [yw](const std::string &t) {
                const int w = GFX::Engine.TextWidth(t);
                return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
            };
            const std::pair<std::string, std::string> two = TextWrap::WrapTwoLines(line, std::string(), measure, room);
            first = two.second.empty() ? std::string() : two.first;
            second = two.second.empty() ? two.first : two.second;
        }
        FontUA::set_center_xpos(&buf, (int16_t)(yw->_screenSize.x * 22 / 100 - yw->_screenSize.x / 2));
        if ( !first.empty() )
        {
            FontUA::set_center_ypos(&buf, (int16_t)(yw->_screenSize.y - 2 * yw->_fontH - 3 - yw->_screenSize.y / 2));
            FontUA::copy_position(&buf);
            FontUA::add_txt(&buf, (int16_t)room, 4, first);
            FontUA::set_center_ypos(&buf, (int16_t)(yw->_screenSize.y - yw->_fontH - 1 - yw->_screenSize.y / 2));
        }
        FontUA::copy_position(&buf);
        FontUA::add_txt(&buf, (int16_t)room, 4, second);
    }
    else
        FontUA::add_txt(&buf, (int16_t)(yw->_screenSize.x / 2), 4, Adv(Locale::ADV_COOP_WAIT_GO));
    FontUA::set_end(&buf);
    GFX::Engine.ProcessDrawSeq(buf);
}

#ifdef UA_TEST_HOOKS
namespace
{
// test builds' key scripts (UA_COOP_KEYS "row=<name>"): the first selectable row of the current page with that name
// (-1: none). The names: mission, difficulty, briefing, map, ff, router, station, chat, save, invite, punch, leave, back,
// me, callsign, host, join, open, joinrun, address, joinmode, connect, diag, reply, savepick
int TestRowByName(const std::string &name)
{
    const int lanAt = LanTestRow(name); // lanfind hook: row=langame@<CALLSIGN>
    if ( lanAt != -2 )
        return lanAt;
    static const struct { const char *name; RowKind kind; } names[] = {
        {"mission", ROW_MISSION}, {"difficulty", ROW_DIFFICULTY}, {"scaling", ROW_SCALING}, {"briefing", ROW_BRIEFING}, {"map", ROW_MAP}, {"ff", ROW_FF},
        {"router", ROW_UPNP}, {"station", ROW_STATION}, {"turning", ROW_TURNING}, {"chat", ROW_CHAT}, {"save", ROW_SAVE}, {"invite", ROW_INVITE},
        {"punch", ROW_PUNCH}, {"replyinput", ROW_REPLY_INPUT}, {"leave", ROW_LEAVE}, {"back", ROW_BACK}, {"me", ROW_ME}, {"callsign", ROW_CALLSIGN},
        {"host", ROW_HOSTMENU}, {"join", ROW_JOINMENU}, {"open", ROW_OPEN}, {"joinrun", ROW_JOINRUN}, {"address", ROW_ADDRESS},
        {"joinmode", ROW_JOINMODE}, {"connect", ROW_CONNECT}, {"feedback", ROW_FEEDBACK}, {"diag", ROW_DIAG}, {"reply", ROW_REPLY}, {"savepick", ROW_SAVEPICK},
        {"quick", ROW_QUICK}, {"phrase", ROW_PHRASE}, {"remove", ROW_REMOVE}, {"confirm", ROW_CONFIRM},
        {"nextpage", ROW_NEXT_PAGE}, {"reach", ROW_REACH}, {"more", ROW_MORE}, {"network", ROW_NETWORK},
        {"playagain", ROW_RETURN_PLAY}, {"savehost", ROW_RETURN_SAVE}, {"copyroom", ROW_RETURN_COPY},
        {"roomyes", ROW_RETURN_YES}, {"roomno", ROW_RETURN_NO}, {"forget", ROW_RETURN_FORGET}, {"retire", ROW_RETURN_RETIRE},
        {"copyinvite", ROW_COPYINVITE}, {"pastereply", ROW_PASTEREPLY}, {"asksafe", ROW_ASK_SAFE}, {"askgo", ROW_ASK_GO}, {"outside", ROW_OUTSIDE}, {"stop", ROW_REJOIN_STOP}, {"help", ROW_HELP}, {"continue", ROW_CONTINUE},
        {"guest", ROW_GUEST}, {"langame", ROW_LANGAME}, {"lanshow", ROW_LANSHOW},
        {"lanrefuse", ROW_LANASK_OUT}, {"lanletin", ROW_LANASK_IN}};   // (lanfind hook: the first listed game, the host's option, a request)
    if ( name == "guest2" )   // the second friend's row
    {
        int seen = 0;
        for ( size_t i = 0; i < s_rows.size(); i++ )
            if ( s_rows[i].kind == ROW_GUEST && ++seen == 2 )
                return (int)i;
        return -1;
    }
    for ( const auto &n : names )
        if ( name == n.name )
        {
            for ( size_t i = 0; i < s_rows.size(); i++ )
                if ( s_rows[i].kind == n.kind && Selectable(s_rows[i]) )
                    return (int)i;
            return -1;
        }
    return -1;
}

void Shot(NC_STACK_ypaworld *yw, const std::string &name, int frame)
{
    GFX::Engine.SaveScreenshot(name);
    static const char *stages[] = {"none", "lobby", "briefing pending", "briefing", "mission", "after", "go wait"};
    static const char *modes[] = {"menu", "host", "join", "lobby", "saved games"};
    printf("[COOP] shot %s at menu frame %d (page %s, %s, stage %s, screen %d, %dx%d)\n", name.c_str(), frame,
           s_open ? "open" : "closed", modes[s_mode], stages[s_stage], (int)yw->_GameShell->EnvMode, yw->_screenSize.x,
           yw->_screenSize.y);
    fflush(stdout);
}

// UA_COOP_KEYS: the condition a step of the key script waits for
bool StepHolds(NC_STACK_ypaworld *yw, const std::string &c)
{
    UserData *u = yw->_GameShell;
    const bool lobby = s_open && s_mode == MODE_LOBBY && s_stage == ST_LOBBY;
    if ( c == "any" )
        return true;
    if ( c == "title" )
        return u->EnvMode == ENVMODE_TITLE && yw->_levelInfo.State == TLevelInfo::STATE_MENU && !s_open && !u->confirmMode;
    if ( c == "menu" )
        return s_open && s_mode == MODE_MENU && !s_pad.open;
    if ( c == "keypad" )
        return s_open && s_pad.open;   // the VR keypad is open
    if ( c == "host" )
        return s_open && s_mode == MODE_HOST;
    if ( c == "join" )
        return s_open && s_mode == MODE_JOIN && !s_pad.open;
    if ( c == "lobby" )
        return lobby;
    if ( c == "roomask" ) return lobby && !s_visits.empty();
    if ( c == "lanask" )   // lanfind hook: the host's lobby shows a request from the home network
        return lobby && s_askShown != 0;
    if ( c == "lanwait" )   // lanfind hook: ... and another waits behind it
        return lobby && s_askShown != 0 && LanAskWaiting() > 1;
    if ( c == "asking" )   // lanfind hook: this join waits for the host's player to let it in
        return s_open && s_mode == MODE_JOIN && yw->_netDriver->JoinAsking();
    if ( c == "joinmsg" )   // lanfind hook: Join a friend shows a message (a refusal, say)
        return s_open && s_mode == MODE_JOIN && MsgUp();
    // lobby<n>: in the lobby with at least n players (lobby2 as before)
    if ( c.size() == 6 && c.compare(0, 5, "lobby") == 0 && c[5] >= '2' && c[5] <= '4' )
        return lobby && (int)yw->_netDriver->GetPlayerCount() >= c[5] - '0';
    // go / go<n>: the host may show the briefing: a second player (go<n>: n players), every guest ready and checked
    if ( c == "go" || (c.size() == 3 && c.compare(0, 2, "go") == 0 && c[2] >= '2' && c[2] <= '4') )
    {
        const int want = c.size() == 3 ? c[2] - '0' : 2;
        const std::vector<GuestNow> gs = Guests();
        if ( !lobby || s_role != ROLE_HOST || (int)gs.size() + 1 < want || gs.empty() )
            return false;
        for ( const GuestNow &g : gs )
            if ( !g.ready || g.joining )
                return false;
        return yw_NetSharedDataConfirmed(yw, nullptr);
    }
    // rejoin: a guest rejoins after a mission (its page shows the attempt and Stop); rejoin<n>: n tries have failed
    if ( c == "rejoin" )
        return s_rejoin && s_open && s_mode == MODE_LOBBY;
    if ( c == "trying" )   // ... a rejoin try is under way (it waits for the host)
        return s_rejoin && s_rjInFlight && s_open && s_mode == MODE_LOBBY;
    if ( c == "rjasking" )   // lanfind hook: ... and the host's player is asked to let it in
        return s_rejoin && s_rjInFlight && s_open && s_mode == MODE_LOBBY && yw->_netDriver->JoinAsking();
    if ( c.size() == 7 && c.compare(0, 6, "rejoin") == 0 && c[6] >= '1' && c[6] <= '9' )
        return s_rejoin && s_open && s_mode == MODE_LOBBY && s_rejoinTries >= c[6] - '0';
    if ( c == "notready" )   // the guest in the host's lobby, not ready yet
    {
        return lobby && s_role == ROLE_GUEST && !g_netShared.myReady;
    }
    // readyable: as notready, and the host's newest campaign state is here (a READY now is taken; on a slow link the
    // state can come seconds after the lobby opens)
    if ( c == "readyable" )
        return lobby && s_role == ROLE_GUEST && !g_netShared.myReady && CoopManifestNet::GuestCurrent();
    // saves: the host's list of saved games is shown; offer: a guest in the lobby, not ready, the host offers a saved
    // game; resume / resume<n>: the host's lobby with a saved game chosen (n players), every guest ready on the manifest
    // that offers it and checked (the host alone: resume1)
    if ( c == "saves" )
        return s_open && s_mode == MODE_SAVES;
    if ( c == "offer" )
        return lobby && s_role == ROLE_GUEST && !g_netShared.myReady && CoopSaveNet::GuestOffer().id != 0 && CoopManifestNet::GuestCurrent();
    if ( c == "resume" || (c.size() == 7 && c.compare(0, 6, "resume") == 0 && c[6] >= '1' && c[6] <= '4') )
    {
        const int want = c.size() == 7 ? c[6] - '0' : 1;
        const std::vector<GuestNow> gs = Guests();
        if ( !lobby || s_role != ROLE_HOST || !CoopSaveNet::HostChosen() || (int)gs.size() + 1 != want ||
             !(CoopManifestNet::HostCurrentOffer() == CoopSaveNet::HostOffer()) )
            return false;
        for ( const GuestNow &g : gs )
            if ( !g.ready || g.joining || !CoopManifestNet::SeatHolds(g.seat) )
                return false;
        return gs.empty() || yw_NetSharedDataConfirmed(yw, nullptr);
    }
    // reply: a guest shows its reply code (joining without router setup); punchready / punchopen: the host's lobby
    // with its outside address from the STUN servers / with the way to a friend open; replyclip: the clipboard holds a
    // reply code for this hosted game (another friend than the one the way was last opened to)
    if ( c == "reply" )
        return s_open && s_mode == MODE_JOIN && s_gp.active && !s_gp.code.empty();
    if ( c == "punchready" )
        return lobby && s_role == ROLE_HOST && HostPunchState(yw) == HP_READY;
    if ( c == "punchopen" )
        return lobby && s_role == ROLE_HOST && HostPunchState(yw) == HP_OPEN;
    if ( c == "replyclip" )
        return lobby && s_role == ROLE_HOST && ClipReplyFresh(yw);
    if ( c == "briefing" )
        return s_stage == ST_BRIEFING && yw->_levelInfo.State == TLevelInfo::STATE_BRIEFING;
    // spmap: the single-player campaign map; spbrief: a single-player mission's briefing
    if ( c == "spmap" )
        return u->EnvMode == ENVMODE_SINGLEPLAY && yw->_levelInfo.State == TLevelInfo::STATE_MENU && !s_open && !CoopMap::Shown();
    if ( c == "spbrief" )
        return u->EnvMode == ENVMODE_SINGLEPLAY && yw->_levelInfo.State == TLevelInfo::STATE_BRIEFING;
    if ( c == "debrief" )
        return yw->_levelInfo.State == TLevelInfo::STATE_DEBRIEFING;
    // map: the shared campaign map is on this screen (lobby stage); mapready: ... and this guest is ready; mapgo<n>: the
    // host's map with n players, every guest ready and checked
    if ( c == "map" )
        return CoopMap::Shown() && s_stage == ST_LOBBY && yw->_levelInfo.State == TLevelInfo::STATE_MENU;
    if ( c == "mapready" )
        return CoopMap::Shown() && s_stage == ST_LOBBY && g_netShared.myReady;
    // mappending: a guest on the map whose mission is not yet its checked selection; gowait: the host's GO waits
    if ( c == "mappending" )
        return CoopMap::Shown() && s_stage == ST_LOBBY && s_role == ROLE_GUEST && !CoopMap::ReadyAllowed();
    if ( c == "gowait" )
        return s_stage == ST_GO_WAIT;
    // camp<n>: in the lobby, this computer plays campaign n (0 Resistance, 1 Ghorkov, 2 Taerkasten); a guest also holds
    // the host's newest manifest there; sitout: a guest that cannot play the host's campaign was told so
    if ( c.size() == 5 && c.compare(0, 4, "camp") == 0 && c[4] >= '0' && c[4] <= '2' )
        return s_stage == ST_LOBBY && CoopManifestNet::Campaign() == c[4] - '0' && (s_role == ROLE_HOST || CoopManifestNet::GuestCurrent());
    if ( c == "sitout" )
        return s_stage == ST_LOBBY && s_role == ROLE_GUEST && CoopManifestNet::GuestMissing() != 0;
    // mapsel<n>: a guest on the map, not ready, the host's mission is n and it is this computer's checked selection
    if ( c.compare(0, 6, "mapsel") == 0 && c.size() > 6 )
        return CoopMap::Shown() && s_stage == ST_LOBBY && !g_netShared.myReady && CoopMap::TestSelected() == atoi(c.c_str() + 6) &&
               CoopMap::ReadyAllowed();
    if ( c.size() == 6 && c.compare(0, 5, "mapgo") == 0 && c[5] >= '2' && c[5] <= '4' )
    {
        const std::vector<GuestNow> gs = Guests();
        if ( !CoopMap::Shown() || s_stage != ST_LOBBY || s_role != ROLE_HOST || (int)gs.size() + 1 < c[5] - '0' )
            return false;
        for ( const GuestNow &g : gs )
            if ( !g.ready || g.joining )
                return false;
        return yw_NetSharedDataConfirmed(yw, nullptr);
    }
    return false;
}

// a point of the menu's logical screen given in thousandths of it, as a window position (the inverse of the click
// path's scaling, as UA_CLICK_ID's)
Common::Point MapPoint(NC_STACK_ypaworld *yw, int fx, int fy)
{
    const int lx = (int)((long long)fx * (yw->_screenSize.x - 1) / 1000), ly = (int)((long long)fy * (yw->_screenSize.y - 1) / 1000);
    int bx, by, bw, bh;
    GFX::Engine.FrameBox(&bx, &by, &bw, &bh);
    const Common::Point lg = GFX::Engine.GetScreenSize(), ds = System::GetResolution(), ws = System::GetWindowSize();
    const int dx = bx + (int)((long long)lx * bw / std::max(1, (int)lg.x));
    const int dy = by + (int)((long long)ly * bh / std::max(1, (int)lg.y));
    return Common::Point((int)((long long)dx * ws.x / std::max(1, (int)ds.x)), (int)((long long)dy * ws.y / std::max(1, (int)ds.y)));
}

void PushMouse(Uint32 type, const Common::Point &w)
{
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = type;
    SDL_Window *win = SDL_GL_GetCurrentWindow();
    if ( type == SDL_MOUSEMOTION )
    {
        e.motion.windowID = win ? SDL_GetWindowID(win) : 0;
        e.motion.x = w.x;
        e.motion.y = w.y;
    }
    else
    {
        e.button.windowID = win ? SDL_GetWindowID(win) : 0;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.state = type == SDL_MOUSEBUTTONDOWN ? SDL_PRESSED : SDL_RELEASED;
        e.button.clicks = 1;
        e.button.x = w.x;
        e.button.y = w.y;
    }
    SDL_PushEvent(&e);
}

void PushKey(SDL_Keycode sym, SDL_Scancode scan, bool down, uint16_t mod = 0)
{
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.sym = sym;
    e.key.keysym.scancode = scan;
    e.key.keysym.mod = mod;
    SDL_PushEvent(&e);
}
}

// Test aids (menu frames, any screen):
//   UA_COOP_SHOT=<frame>:<name>[,...]  a screenshot (UA_SHOT_DIR) at that menu frame
//   UA_COOP_KEYS=<step>;<step>...      keys pressed as a player would, each step once its condition holds:
//       <condition>[+<frames>]:<token>,<token>...   the condition must hold for <frames> (default 30) menu frames, then
//       the tokens go one every 8 frames: up down left right enter esc bksp tab home end keye (a key press through SDL's
//       event queue),
//       type=<text> (one character at a time, as typed), clip=<text> (the clipboard holds it), paste (Ctrl+V), paste-cmd (Cmd+V),
//       paste-quick (Ctrl+V, both let go in the same frame), paste-dvorak (Ctrl + the key that types V on Dvorak),
//       shot=<name> (a screenshot), row=<name> (the page's row of that kind is chosen: TestRowByName; scripts name rows,
//       never count them with up / down), quit (the game quits through its normal Exit), close (the window's close button),
//       coop (the page, as its title button opens it), defs (a digest of the definition tables in the log), loadprofile=<name> (the profile page's LOAD of it),
//       solo=<level> (that single-player mission started as the campaign map starts it), single (the single-player
//       campaign map, as the title's SINGLE PLAYER opens it),
//       move=<x>:<y> / click=<x>:<y> (the pointer to that point of the screen in thousandths, a left click there),
//       hover=<row> / press=<row> / tap=<row> (the pointer onto a row; press: the button stays down; tap: down and up in
//       one frame), release (the button up), sel (the chosen row in the log), rows (every row and its box in the log),
//       titlerects / titlefocus / titlehover=<i> / titlepress=<i> / titletap=<i> (the same for the title's buttons),
//       comeback (the window gets the focus and the pointer again, after leave), wmove=<x>:<y> (the pointer to that
//       point of the window, in its own units),
//       point=<region> / pick=<region> (the pointer onto that campaign map region, a click there), say=<text> (a chat line
//       typed whole and sent), brief=next / brief=restart (the briefing's buttons), mapview (the shared map's view and
//       this computer's own campaign table in the log). Conditions: any, title, menu, host,
//       join, lobby, lobby2..lobby4 (that many players in the lobby), go (the host may show the briefing: every guest
//       ready and checked), go3 / go4 (... with three / four players), notready (the guest in the lobby, not ready),
//       rejoin / rejoin<n> (a guest rejoining after a mission; ... after n failed tries),
//       readyable (... and the host's newest campaign state is here),
//       briefing, debrief, map (the shared map shown), mapready (... this guest ready), mapgo2..mapgo4 (the host's map,
//       that many players, all ready and checked), mapsel<n> (a guest on the map, not ready, the host's mission n),
//       camp0..camp2 (in the lobby on that campaign; a guest holding the host's newest manifest there), sitout (a guest
//       told it cannot play the host's campaign), saves (the host's list of saved games), offer (a guest, not ready, offered
//       the host's saved game), resume1..resume4 (the host's lobby with a saved game chosen, that many players, all ready),
//       reply (a guest shows its reply code), punchready / punchopen (the host's outside address known / the way to a
//       friend open), replyclip (the host's clipboard holds a reply code for its game, for another friend than the last one),
//       keypad (the VR keypad is open; menu and join hold only while it is closed), spmap / spbrief (the single-player
//       campaign map / a single-player briefing). Token leave: the window loses the focus and the system cursor; state:
//       the log gets the menu environment and the level state;
//       headset=away / headset=back: the Quest app's activity pause / resume.
//   VR (UA_VR=sim) tokens, the right hand's laser and its trigger or B (src/vr/vr.h TestLaserClick): vrclick=<x>:<y> and
//       vrright=<x>:<y> (thousandths of the screen), vrrow=<name> and vrrowright=<name> (a row's middle), vrtitle=coop (the
//       title's CO-OP CAMPAIGN), vrpick=<region> (that campaign map region), vrpad=<text> (each key of the open keypad in turn), vrkey=back|clear|cancel|done,
//       vrclick=eyes (both eyes captured at the next frame, as the headset shows them: UA_VR_SHOT_DIR).
void ShotAid(NC_STACK_ypaworld *yw)
{
    static bool parsed = false;
    static std::vector<std::pair<int, std::string>> shots;
    struct Step { std::string cond; int settle = 30; std::vector<std::string> tokens; };
    static std::vector<Step> steps;
    static size_t stepAt = 0, tokenAt = 0;
    static int held = 0, gap = 0;
    static int frame = 0;
    static SDL_Keycode upSym = 0;
    static SDL_Scancode upScan = SDL_SCANCODE_UNKNOWN;
    static SDL_Keycode modUp = 0;   // a "paste" token's Ctrl (or Cmd), let go after its V
    static SDL_Scancode modUpScan = SDL_SCANCODE_UNKNOWN;
    static bool mouseUp = false;
    static Common::Point mouseAt;
    static std::string padUp;
    if ( !parsed )
    {
        parsed = true;
        if ( const char *v = getenv("UA_COOP_SHOT") )
            for ( const char *c = v; c && *c; )
            {
                const int f = atoi(c);
                std::string name;
                const char *end = strchr(c, ',');
                const char *colon = strchr(c, ':');
                if ( colon && (!end || colon < end) )
                    name = std::string(colon + 1, end ? end - colon - 1 : strlen(colon + 1));
                shots.push_back({f, name.empty() ? "coop-" + std::to_string(f) : name});
                c = end ? end + 1 : NULL;
            }
        if ( const char *v = getenv("UA_COOP_KEYS") )
        {
            std::string all(v);
            size_t at = 0;
            while ( at < all.size() )
            {
                size_t semi = all.find(';', at);
                const std::string st = all.substr(at, semi == std::string::npos ? std::string::npos : semi - at);
                at = semi == std::string::npos ? all.size() : semi + 1;
                const size_t colon = st.find(':');
                if ( colon == std::string::npos )
                    continue;
                Step s;
                s.cond = st.substr(0, colon);
                const size_t plus = s.cond.find('+');
                if ( plus != std::string::npos )
                {
                    s.settle = std::max(1, atoi(s.cond.c_str() + plus + 1));
                    s.cond.resize(plus);
                }
                std::string toks = st.substr(colon + 1);
                size_t t = 0;
                while ( t <= toks.size() )
                {
                    size_t comma = toks.find(',', t);
                    const std::string tk = toks.substr(t, comma == std::string::npos ? std::string::npos : comma - t);
                    if ( tk.compare(0, 5, "type=") == 0 )
                        for ( char ch : tk.substr(5) )
                            s.tokens.push_back(std::string("chr:") + ch);
                    else if ( tk.compare(0, 6, "vrpad=") == 0 )
                        for ( char ch : tk.substr(6) )
                            s.tokens.push_back(std::string("vrkey:") + ch);   // each key clicked by the laser
                    else if ( !tk.empty() )
                        s.tokens.push_back(tk);
                    if ( comma == std::string::npos )
                        break;
                    t = comma + 1;
                }
                steps.push_back(s);
            }
            printf("[COOP] key script: %d steps\n", (int)steps.size());
        }
    }
    frame++;
    for ( const auto &s : shots )
        if ( s.first == frame )
            Shot(yw, s.second, frame);

    if ( upSym )
    {
        PushKey(upSym, upScan, false);
        upSym = 0;
    }
    else if ( modUp )
    {
        PushKey(modUp, modUpScan, false);
        modUp = 0;
    }
    if ( mouseUp )
    {
        PushMouse(SDL_MOUSEBUTTONUP, mouseAt);
        mouseUp = false;
    }
    if ( !padUp.empty() )
    {
        PadScript::TestPress(padUp.c_str(), false);
        padUp.clear();
    }
    if ( stepAt >= steps.size() )
        return;
    Step &st = steps[stepAt];
    if ( tokenAt == 0 && held < st.settle )
    {
        held = StepHolds(yw, st.cond) ? held + 1 : 0;
        return;
    }
    if ( gap > 0 )
    {
        gap--;
        return;
    }
#ifdef UA_VR_ENABLED
    if ( VR::TestLaserBusy() )
        return;   // a laser click of the last token is still under way
#endif
    if ( tokenAt < st.tokens.size() )
    {
        const std::string &tk = st.tokens[tokenAt++];
        gap = 8;
        static const struct { const char *name; SDL_Keycode sym; SDL_Scancode scan; } keys[] = {
            {"pgup", SDLK_PAGEUP, SDL_SCANCODE_PAGEUP}, {"pgdown", SDLK_PAGEDOWN, SDL_SCANCODE_PAGEDOWN},
            {"up", SDLK_UP, SDL_SCANCODE_UP}, {"down", SDLK_DOWN, SDL_SCANCODE_DOWN}, {"left", SDLK_LEFT, SDL_SCANCODE_LEFT},
            {"right", SDLK_RIGHT, SDL_SCANCODE_RIGHT}, {"enter", SDLK_RETURN, SDL_SCANCODE_RETURN},
            {"esc", SDLK_ESCAPE, SDL_SCANCODE_ESCAPE}, {"bksp", SDLK_BACKSPACE, SDL_SCANCODE_BACKSPACE}, {"tab", SDLK_TAB, SDL_SCANCODE_TAB},
            {"keye", SDLK_e, SDL_SCANCODE_E}, {"home", SDLK_HOME, SDL_SCANCODE_HOME}, {"end", SDLK_END, SDL_SCANCODE_END}};
        bool done = false;
        for ( const auto &k : keys )
            if ( tk == k.name )
            {
                PushKey(k.sym, k.scan, true);
                upSym = k.sym;
                upScan = k.scan;
                done = true;
            }
        if ( tk.compare(0, 5, "shot=") == 0 )
        {
            Shot(yw, tk.substr(5), frame);
            done = true;
        }
        else if ( tk == "wheelup" || tk == "wheeldown" )
        {
            SDL_Event e{};
            e.type = SDL_MOUSEWHEEL;
            e.wheel.y = tk == "wheelup" ? 1 : -1;
            SDL_PushEvent(&e);
            done = true;
        }
        else if ( tk.compare(0, 9, "clickrow=") == 0 )
        {
            // Click through SDL, including the normal hit test against other windows.
            const int at = TestRowByName(tk.substr(9));
            int x, y, w, h;
            if ( at >= 0 && RowRect(at, &x, &y, &w, &h) )
            {
                mouseAt = MapPoint(yw, (x + w / 2) * 1000 / std::max(1, (int)yw->_screenSize.x - 1),
                                    (y + h / 2) * 1000 / std::max(1, (int)yw->_screenSize.y - 1));
                PushMouse(SDL_MOUSEMOTION, mouseAt);
                PushMouse(SDL_MOUSEBUTTONDOWN, mouseAt);
                mouseUp = true;
                done = true;
            }
        }
        else if ( tk.compare(0, 9, "downback=") == 0 )
        {
            // downback=<row>: the left button down on a row and Esc in the same frame (the button comes up the frame after):
            // a press meant for the page before a question opens never answers that question
            const std::string ref = tk.substr(9);
            const int at = ref.size() > 1 && ref[0] == '#' ? atoi(ref.c_str() + 1) : TestRowByName(ref);
            int x, y, w, h;
            if ( at >= 0 && RowRect(at, &x, &y, &w, &h) )
            {
                mouseAt = MapPoint(yw, (x + w / 2) * 1000 / std::max(1, (int)yw->_screenSize.x - 1),
                                    (y + h / 2) * 1000 / std::max(1, (int)yw->_screenSize.y - 1));
                PushMouse(SDL_MOUSEMOTION, mouseAt);
                PushMouse(SDL_MOUSEBUTTONDOWN, mouseAt);
                mouseUp = true;
                PushKey(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, true);
                upSym = SDLK_ESCAPE;
                upScan = SDL_SCANCODE_ESCAPE;
            }
            printf("[COOP-TEST] down and Esc on row %d (%s)\n", at, ref.c_str());
            fflush(stdout);
            done = true;
        }
        else if ( tk.compare(0, 6, "hover=") == 0 || tk.compare(0, 6, "press=") == 0 || tk.compare(0, 4, "tap=") == 0 )
        {
            // hover=<row> (the pointer onto the row's middle, no click), press=<row> (... and the left button down; it stays
            // down until a release token), tap=<row> (down and up in the same frame, as a fast click); <row> is a row name
            // (TestRowByName) or #<n> (that row of the page, counted from 0: information rows too)
            const bool tap = tk[0] == 't', press = tk[0] == 'p';
            const std::string ref = tk.substr(tap ? 4 : 6);
            const int at = ref.size() > 1 && ref[0] == '#' ? atoi(ref.c_str() + 1) : TestRowByName(ref);
            int x, y, w, h;
            if ( at >= 0 && RowRect(at, &x, &y, &w, &h) )
            {
                mouseAt = MapPoint(yw, (x + w / 2) * 1000 / std::max(1, (int)yw->_screenSize.x - 1),
                                    (y + h / 2) * 1000 / std::max(1, (int)yw->_screenSize.y - 1));
                PushMouse(SDL_MOUSEMOTION, mouseAt);
                if ( press || tap )
                    PushMouse(SDL_MOUSEBUTTONDOWN, mouseAt);
                if ( tap )
                    PushMouse(SDL_MOUSEBUTTONUP, mouseAt);
            }
            printf("[COOP-TEST] %s row %d (%s): %s\n", tap ? "tap" : press ? "press" : "hover", at, ref.c_str(),
                   at >= 0 && RowRect(at, &x, &y, &w, &h) ? fmt::sprintf("at %d,%d of %dx%d (row %d,%d %dx%d)", (int)mouseAt.x,
                   (int)mouseAt.y, (int)yw->_screenSize.x, (int)yw->_screenSize.y, x, y, w, h).c_str() : "no such row");
            fflush(stdout);
            done = true;
        }
        else if ( tk.compare(0, 11, "titlehover=") == 0 || tk.compare(0, 11, "titlepress=") == 0 || tk.compare(0, 9, "titletap=") == 0 ||
                  tk == "titlerects" || tk == "titlefocus" )
        {
            // the title's buttons: titlerects (each button's click rectangle and its kind in the log), titlefocus (the
            // highlighted button in the log), titlehover=<i> / titlepress=<i> / titletap=<i> (the pointer onto button i of
            // the title, counted from 0; press: the button stays down; tap: down and up in one frame)
            NC_STACK_button *t = yw->_GameShell->titel_button;
            if ( tk == "titlerects" )
            {
                printf("[COOP-TEST] title box at %d,%d %dx%d, %s\n", t->x, t->y, t->w, t->h, t->visible ? "shown" : "hidden");
                for ( size_t i = 0; i < t->field_d8.size() && i < t->buttons.size(); i++ )
                    printf("[COOP-TEST] title button %d id %d type %d flags %d at %d,%d %dx%d\n", (int)i, t->field_d8[i].button_id,
                           t->field_d8[i].button_type, t->field_d8[i].flags, t->x + t->buttons[i].x, t->y + t->buttons[i].y,
                           t->buttons[i].w, t->buttons[i].h);
            }
            else if ( tk == "titlefocus" )
            {
                const int f = CampaignUI::TitleFocus(yw, t);
                printf("[COOP-TEST] title highlight: button %d (id %d)\n", f, f >= 0 ? t->field_d8[f].button_id : -1);
            }
            else
            {
                const bool tap = tk[5] == 't', press = tk[5] == 'p';
                const int i = atoi(tk.c_str() + tk.find('=') + 1);
                if ( i >= 0 && i < (int)t->buttons.size() )
                {
                    const ButtonBox &b = t->buttons[i];
                    mouseAt = MapPoint(yw, (t->x + b.x + b.w / 2) * 1000 / std::max(1, (int)yw->_screenSize.x - 1),
                                        (t->y + b.y + b.h / 2) * 1000 / std::max(1, (int)yw->_screenSize.y - 1));
                    PushMouse(SDL_MOUSEMOTION, mouseAt);
                    if ( press || tap )
                        PushMouse(SDL_MOUSEBUTTONDOWN, mouseAt);
                    if ( tap )
                        PushMouse(SDL_MOUSEBUTTONUP, mouseAt);
                }
                printf("[COOP-TEST] %s title button %d at %d,%d\n", tap ? "tap" : press ? "press" : "hover", i, (int)mouseAt.x, (int)mouseAt.y);
            }
            fflush(stdout);
            done = true;
        }
        else if ( tk.compare(0, 6, "wmove=") == 0 )
        {
            // wmove=<x>:<y>: the pointer to that point of the window (its own units; outside it too, as a pointer leaving it)
            const std::string v = tk.substr(6);
            const size_t colon = v.find(':');
            mouseAt = Common::Point(atoi(v.c_str()), colon != std::string::npos ? atoi(v.c_str() + colon + 1) : 0);
            PushMouse(SDL_MOUSEMOTION, mouseAt);
            done = true;
        }
        else if ( tk == "comeback" )
        {
            // comeback: the window gets the focus and the pointer again (after leave), as when the player switches back
            SDL_Window *win = SDL_GL_GetCurrentWindow();
            for ( Uint8 ev : {(Uint8)SDL_WINDOWEVENT_ENTER, (Uint8)SDL_WINDOWEVENT_FOCUS_GAINED} )
            {
                SDL_Event e;
                memset(&e, 0, sizeof(e));
                e.type = SDL_WINDOWEVENT;
                e.window.windowID = win ? SDL_GetWindowID(win) : 0;
                e.window.event = ev;
                SDL_PushEvent(&e);
            }
            done = true;
        }
        else if ( tk == "release" )
        {
            PushMouse(SDL_MOUSEBUTTONUP, mouseAt);   // the left button up where the pointer is
            done = true;
        }
        else if ( tk == "sel" )
        {
            const int s = s_list.selectedEntry;
            printf("[COOP-TEST] selected row %d (%s)\n", s, s >= 0 && s < (int)s_rows.size() && Selectable(s_rows[s]) ? "selectable" : "not selectable");
            fflush(stdout);
            done = true;
        }
        else if ( tk == "rows" )
        {
            for ( size_t i = 0; i < s_rows.size(); i++ )
            {
                int x = 0, y = 0, w = 0, h = 0;
                RowRect((int)i, &x, &y, &w, &h);
                printf("[COOP-TEST] row %d kind %d %s at %d,%d %dx%d\n", (int)i, (int)s_rows[i].kind,
                       Selectable(s_rows[i]) ? "selectable" : "information", x, y, w, h);
            }
            fflush(stdout);
            done = true;
        }
        else if ( tk.compare(0, 4, "row=") == 0 )
        {
            // row=<name>: the page's row of that kind is chosen (scripts name rows, never count them: a row added to
            // the page does not move what a script reaches)
            const int at = TestRowByName(tk.substr(4));
            if ( at >= 0 )
                SelectRow(at);
            printf("[COOP-TEST] row %s: %s\n", tk.substr(4).c_str(), at >= 0 ? fmt::sprintf("row %d chosen", at).c_str() : "not on this page");
            fflush(stdout);
            done = true;
        }
        else if ( tk.compare(0, 5, "clip=") == 0 )
        {
            // the system clipboard holds this text (as another program copied it)
            SDL_SetClipboardText(tk.substr(5).c_str());
            printf("[COOP-TEST] clipboard set (%d characters)\n", (int)tk.size() - 5);
            done = true;
        }
        else if ( tk == "paste" || tk == "paste-cmd" || tk == "paste-quick" || tk == "paste-dvorak" )
        {
            // the paste chord through SDL's event queue, as a player's keys, each key-down with the modifiers it carries:
            //   paste        Ctrl+V (V let go the next frame, then Ctrl)
            //   paste-cmd    Cmd+V (the macOS chord), same timing
            //   paste-quick  Ctrl+V with V and Ctrl let go in the same frame as they went down
            //   paste-dvorak Ctrl plus the key in the QWERTY "." position, which types V on Dvorak (logical V, scancode
            //                PERIOD)
            if ( char *c = SDL_GetClipboardText() )
            {
                // (a text that reads as an invite code is named by its kind and address only: its symbols may hold a join key)
                printf("[COOP-TEST] %s: the clipboard holds \"%s\"\n", tk.c_str(), JoinTarget::LogText(c).c_str());
                SDL_free(c);
            }
            const bool cmd = tk == "paste-cmd";
            const SDL_Keycode m = cmd ? SDLK_LGUI : SDLK_LCTRL;
            const SDL_Scancode ms = cmd ? SDL_SCANCODE_LGUI : SDL_SCANCODE_LCTRL;
            const uint16_t mm = cmd ? KMOD_LGUI : KMOD_LCTRL;
            const SDL_Scancode vs = tk == "paste-dvorak" ? SDL_SCANCODE_PERIOD : SDL_SCANCODE_V;
            PushKey(m, ms, true, mm);
            PushKey(SDLK_v, vs, true, mm);
            if ( tk == "paste-quick" )
            {
                PushKey(SDLK_v, vs, false, mm);
                PushKey(m, ms, false);
            }
            else
            {
                upSym = SDLK_v;
                upScan = vs;
                modUp = m;
                modUpScan = ms;
            }
            done = true;
        }
        else if ( tk.compare(0, 4, "chr:") == 0 && tk.size() == 5 )
        {
            // one typed character, as the system's text input gives it
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_TEXTINPUT;
            e.text.text[0] = tk[4];
            SDL_PushEvent(&e);
            done = true;
        }
        else if ( tk == "coop" )
        {
            Open(yw);   // as the title's CO-OP CAMPAIGN button
            done = true;
        }
        else if ( tk == "defs" )
        {
            printf("[COOP-TEST] definitions now: %s\n", Skirmish::DefinitionsDigest(yw).c_str());
            done = true;
        }
        else if ( tk.compare(0, 12, "loadprofile=") == 0 )
        {
            // the profile page's own load of that profile (as its LOAD does)
            UserData *u = yw->_GameShell;
            int index = 0, i = 1;
            for ( const auto &pr : u->profiles )
            {
                if ( !StriCmp(pr.name, tk.substr(12)) )
                    index = i;
                i++;
            }
            if ( index )
            {
                u->diskListActiveElement = index;
                u->sub_46C914();
            }
            done = index != 0;
        }
        else if ( tk == "single" )
        {
            // the single-player campaign map, as the title's SINGLE PLAYER opens it (its button's release)
            UserData *u = yw->_GameShell;
            u->sub_bar_button->ShowScreen();
            u->titel_button->HideScreen();
            u->EnvMode = ENVMODE_SINGLEPLAY;
            u->DevEnvModePending = true;   // (this runs after the frame's own check for a new screen: the map's pictures)
            done = true;
        }
        else if ( tk.compare(0, 5, "solo=") == 0 )
        {
            // a single-player mission started as the campaign map starts a won one (its region clicked)
            UserData *u = yw->_GameShell;
            u->titel_button->HideScreen();
            u->sub_bar_button->ShowScreen();
            u->EnvMode = ENVMODE_SINGLEPLAY;
            u->envAction.action = EnvAction::ACTION_PLAY;
            u->envAction.params[0] = u->envAction.params[1] = atoi(tk.c_str() + 5);
            done = true;
        }
        else if ( tk.compare(0, 5, "move=") == 0 || tk.compare(0, 6, "click=") == 0 )
        {
            // move=<x>:<y> / click=<x>:<y>: the pointer to that point of the map picture (thousandths), a left click there
            const bool click = tk[0] == 'c';
            const std::string v = tk.substr(click ? 6 : 5);
            const size_t colon = v.find(':');
            if ( colon != std::string::npos )
            {
                mouseAt = MapPoint(yw, atoi(v.c_str()), atoi(v.c_str() + colon + 1));
                PushMouse(SDL_MOUSEMOTION, mouseAt);
                if ( click )
                {
                    PushMouse(SDL_MOUSEBUTTONDOWN, mouseAt);
                    mouseUp = true;
                }
                done = true;
            }
        }
        else if ( tk.compare(0, 4, "say=") == 0 )
        {
            CoopChat::TestSay(yw, tk.substr(4));   // a whole line as an input method types it, then Enter
            done = true;
        }
        else if ( tk.compare(0, 6, "point=") == 0 || tk.compare(0, 5, "pick=") == 0 )
        {
            // point=<region> / pick=<region>: the pointer onto that region of the campaign map, a left click there
            const bool click = tk[1] == 'i';
            int fx = 0, fy = 0;
            if ( CoopMap::TestRegionPoint(yw, atoi(tk.c_str() + (click ? 5 : 6)), &fx, &fy) )
            {
                mouseAt = MapPoint(yw, fx, fy);
                PushMouse(SDL_MOUSEMOTION, mouseAt);
                if ( click )
                {
                    PushMouse(SDL_MOUSEBUTTONDOWN, mouseAt);
                    mouseUp = true;
                }
                printf("[COOP] test: the pointer to region %s at %d,%d thousandths\n", tk.c_str(), fx, fy);
                done = true;
            }
        }
#ifdef UA_VR_ENABLED
        else if ( tk.compare(0, 8, "vrclick=") == 0 || tk.compare(0, 8, "vrright=") == 0 || tk.compare(0, 6, "vrrow=") == 0 ||
                  tk.compare(0, 11, "vrrowright=") == 0 || tk.compare(0, 8, "vrtitle=") == 0 || tk.compare(0, 6, "vrkey:") == 0 ||
                  tk.compare(0, 6, "vrkey=") == 0 || tk.compare(0, 7, "vrpick=") == 0 )
        {
            // VR (UA_VR=sim): the right hand's laser aimed and its trigger (or B: a right click) pressed, as a player's hand
            // does (src/vr/vr.h TestLaserClick):
            //   vrclick=<x>:<y> / vrright=<x>:<y>  at that point of the screen (thousandths)
            //   vrrow=<name> / vrrowright=<name>   on the middle of the page's row of that kind (TestRowByName)
            //   vrtitle=coop                       on the title's CO-OP CAMPAIGN button
            //   vrkey:<c> (from vrpad=<text>) / vrkey=back|clear|cancel|done   on that key of the open keypad
            const bool right = tk.compare(0, 8, "vrright=") == 0 || tk.compare(0, 11, "vrrowright=") == 0;
            int x = -1, y = -1;
            if ( tk.compare(0, 8, "vrclick=") == 0 || tk.compare(0, 8, "vrright=") == 0 )
            {
                const std::string v = tk.substr(8);
                const size_t colon = v.find(':');
                if ( colon != std::string::npos )
                {
                    x = (int)((long long)atoi(v.c_str()) * (yw->_screenSize.x - 1) / 1000);
                    y = (int)((long long)atoi(v.c_str() + colon + 1) * (yw->_screenSize.y - 1) / 1000);
                }
            }
            else if ( tk.compare(0, 6, "vrrow=") == 0 || tk.compare(0, 11, "vrrowright=") == 0 )
            {
                const int at = TestRowByName(tk.substr(tk.find('=') + 1));
                int rx, ry, rw, rh;
                if ( at >= 0 && RowRect(at, &rx, &ry, &rw, &rh) )
                {
                    x = rx + rw / 2;
                    y = ry + rh / 2;
                }
            }
            else if ( tk == "vrtitle=coop" && yw->_GameShell && yw->_GameShell->titel_button )
            {
                NC_STACK_button *b = yw->_GameShell->titel_button;
                for ( const NC_STACK_button::button_str2 &e : b->field_d8 )
                    if ( e.button_id == UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_COOP )
                    {
                        x = b->getBTN_x() + e.xpos + e.width / 2;
                        y = b->getBTN_y() + e.ypos + e.height / 2;
                    }
            }
            else if ( tk.compare(0, 7, "vrpick=") == 0 )
            {
                // vrpick=<region>: on that campaign map region (its point farthest from the others)
                int fx = 0, fy = 0;
                if ( CoopMap::TestRegionPoint(yw, atoi(tk.c_str() + 7), &fx, &fy) )
                {
                    x = (int)((long long)fx * yw->_screenSize.x / 1000);
                    y = (int)((long long)fy * yw->_screenSize.y / 1000);
                }
                printf("[COOP] test: map region %s at %d,%d; pointer inside the window before the laser: %d\n", tk.c_str() + 7,
                       x, y, NC_STACK_winp::PointerInside() ? 1 : 0);
            }
            else if ( s_pad.open )
            {
                // the key's middle (its upper row: the caption's)
                for ( int kr = 0; kr < CoopKeypad::kKeyRows && x < 0; kr++ )
                    for ( int col = 0; col < CoopKeypad::kCols && x < 0; col++ )
                    {
                        const CoopKeypad::Cell c = CoopKeypad::At(kr, col);
                        const std::string want = tk.substr(6);
                        const bool hit = tk[5] == ':' ? (c.key == CoopKeypad::K_CHAR && c.ch == want[0])
                                                      : ((want == "back" && c.key == CoopKeypad::K_BACK) || (want == "clear" && c.key == CoopKeypad::K_CLEAR) ||
                                                         (want == "cancel" && c.key == CoopKeypad::K_CANCEL) || (want == "done" && c.key == CoopKeypad::K_DONE));
                        int rx, ry, rw, rh, left, width;
                        const int row = kPadFirstRow + kr * CoopKeypad::kRowsPerKey;
                        if ( hit && RowRect(row, &rx, &ry, &rw, &rh) )
                        {
                            KeyArea(yw, row, &left, &width);
                            const int kw = CoopKeypad::KeyWidth(kr);
                            x = left + (int)((long long)width * (2 * col + kw) / (2 * CoopKeypad::kCols));
                            y = ry + rh;   // between the key's two rows
                        }
                    }
            }
            if ( tk == "vrclick=eyes" )
            {
                VR::TestEyeShot();   // both eyes at the next frame, as the headset shows it (UA_VR_SHOT_DIR)
                done = true;
            }
            else if ( x >= 0 && y >= 0 )
            {
                VR::TestLaserClick(x, y, right);
                done = true;
            }
            // (a key of a code is never named in the log: an internet code holds the host's join key)
            printf("[COOP] test: laser %s for %s\n", right ? "right click" : "click",
                   tk.compare(0, 6, "vrkey:") == 0 ? "one keypad key" : tk.c_str());
        }
#endif
        else if ( tk == "headset=away" || tk == "headset=back" )
        {
            // headset=away / headset=back: the Quest app's activity pause / resume (src/coop_flow_net.h HeadsetActive)
            CoopFlowNet::HeadsetActive(tk == "headset=back");
            printf("[COOP] test: %s\n", tk.c_str());
            done = true;
        }
        else if ( tk == "state" )
        {
            // state: the screen the game is on (the menu environment, the level state), for a test's log
            printf("[COOP] test: state env %d level %d (briefing %d, menu %d)\n", (int)yw->_GameShell->EnvMode,
                   (int)yw->_levelInfo.State, (int)TLevelInfo::STATE_BRIEFING, (int)TLevelInfo::STATE_MENU);
            fflush(stdout);
        }
        else if ( tk == "leave" )
        {
            // leave: the window loses the focus and the system cursor, as when the player switches to another window
            SDL_Window *win = SDL_GL_GetCurrentWindow();
            for ( Uint8 ev : {(Uint8)SDL_WINDOWEVENT_FOCUS_LOST, (Uint8)SDL_WINDOWEVENT_LEAVE} )
            {
                SDL_Event e;
                memset(&e, 0, sizeof(e));
                e.type = SDL_WINDOWEVENT;
                e.window.windowID = win ? SDL_GetWindowID(win) : 0;
                e.window.event = ev;
                SDL_PushEvent(&e);
            }
            done = true;
        }
        else if ( tk == "brief=next" || tk == "brief=restart" )
        {
            // the briefing's STEP FORWARD / REWIND buttons, as their press calls them
            if ( tk == "brief=next" )
                ::ShowInputSettings1(yw);
            else
                ::ShowInputSettings2(yw);
            done = true;
        }
        else if ( tk.compare(0, 4, "pad=") == 0 )
        {
            // pad=<button>: that button of the virtual controller (UA_PAD_SCRIPT attaches it), released a frame later
            padUp = tk.substr(4);
            done = PadScript::TestPress(padUp.c_str(), true);
            if ( !done )
                padUp.clear();
        }
        else if ( tk.compare(0, 5, "text=") == 0 || tk.compare(0, 7, "commit=") == 0 || tk.compare(0, 8, "compose=") == 0 )
        {
            // the system's text input as an input method gives it, through SDL's own events (whole committed texts of
            // up to 31 bytes each, cut between characters): text=<t> the text; commit=<t> the text and Enter in the
            // same frame; compose=<t> a composition shown, the Enter that ends it, then the committed text
            const bool compose = tk[2] == 'm' && tk[3] == 'p';
            const bool enter = tk[0] == 'c' && !compose;
            const std::string t = tk.substr(tk.find('=') + 1);
            auto pushText = [](Uint32 type, const std::string &part) {
                SDL_Event e;
                memset(&e, 0, sizeof(e));
                e.type = type;
                if ( type == SDL_TEXTEDITING )
                    memcpy(e.edit.text, part.data(), std::min(part.size(), sizeof(e.edit.text) - 1));
                else
                    memcpy(e.text.text, part.data(), std::min(part.size(), sizeof(e.text.text) - 1));
                SDL_PushEvent(&e);
            };
            if ( compose )
            {
                pushText(SDL_TEXTEDITING, t.substr(0, std::min<size_t>(t.size(), 30)));
                PushKey(SDLK_RETURN, SDL_SCANCODE_RETURN, true);
                PushKey(SDLK_RETURN, SDL_SCANCODE_RETURN, false);
            }
            for ( size_t at = 0; at < t.size(); )
            {
                size_t n = std::min<size_t>(31, t.size() - at);
                while ( n > 0 && at + n < t.size() && ((uint8_t)t[at + n] & 0xC0) == 0x80 )
                    n--;
                pushText(SDL_TEXTINPUT, t.substr(at, n));
                at += n ? n : 1;
            }
            if ( enter )
            {
                PushKey(SDLK_RETURN, SDL_SCANCODE_RETURN, true);
                PushKey(SDLK_RETURN, SDL_SCANCODE_RETURN, false);
            }
            done = true;
        }
        else if ( tk == "pagelog" )
        {
            printf("[COOP-TEST] briefing page here: %d (stage %d, element %d)\n", CoopMap::TestPage(), yw->_briefScreen.Stage,
                   yw->_briefScreen.ActiveElementID);
            done = true;
        }
        else if ( tk == "fieldlog" )
        {
            const std::string &f = CoopChat::TestField();
            printf("[COOP-TEST] chat field now: %d bytes \"%s\"\n", (int)f.size(), f.c_str());
            done = true;
        }
        else if ( tk == "mapview" )
        {
            CoopMap::LogView(yw, "key script");
            done = true;
        }
        else if ( tk == "close" )
        {
            // the window's close button, as the system sends it
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_WINDOWEVENT;
            e.window.event = SDL_WINDOWEVENT_CLOSE;
            if ( SDL_Window *w = SDL_GL_GetCurrentWindow() )
                e.window.windowID = SDL_GetWindowID(w);
            SDL_PushEvent(&e);
            done = true;
        }
        else if ( tk == "quit" )
        {
            yw->_GameShell->envAction.action = EnvAction::ACTION_QUIT;
            done = true;
        }
        printf("[COOP] key script step %d (%s) frame %d: %s%s\n", (int)stepAt + 1, st.cond.c_str(), frame,
               tk.compare(0, 6, "vrkey:") == 0 || tk.compare(0, 4, "chr:") == 0 || tk.compare(0, 5, "clip=") == 0
                   ? "(text input)" : tk.c_str(), done ? "" : " (unknown token)");
        fflush(stdout);
    }
    if ( tokenAt >= st.tokens.size() )
    {
        stepAt++;
        tokenAt = 0;
        held = 0;
    }
}
#endif

// a code as wide as `room` allows: whole, or its first and last groups with ".." between them (at least one each)
std::string FitCode(NC_STACK_ypaworld *yw, const std::string &code, int room)
{
    auto width = [yw](const std::string &t) {
        const int w = GFX::Engine.TextWidth(t);
        return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
    };
    if ( code.size() <= 24 || width(code) <= room )
        return code;
    std::vector<std::string> g;
    for ( size_t at = 0; at <= code.size(); )
    {
        const size_t d = std::min(code.find('-', at), code.size());
        g.push_back(code.substr(at, d - at));
        at = d + 1;
    }
    for ( int keep = (int)g.size() / 2; keep >= 1; keep-- )
    {
        std::string head, tail;
        for ( int i = 0; i < keep; i++ )
            head += g[i] + "-";
        for ( int i = (int)g.size() - keep; i < (int)g.size(); i++ )
            tail += "-" + g[i];
        const std::string t = head + ".." + tail;
        if ( keep == 1 || width(t) <= room )
            return t;
    }
    return code;
}

// one line of text in the middle of a row (the VR keypad's check line, the reply code's card); colour: 0 normal, 1 dim,
// 2 the chosen row's colour
void DrawCentered(NC_STACK_ypaworld *yw, CmdStream *c, int width, const std::string &text, int colour)
{
    FontUA::ColumnItem col;
    col.txt = text.empty() ? std::string(" ") : text;
    col.width = width - 2 * yw->_fontBorderW + 1;
    col.fontID = 0;
    col.spaceChar = 102;
    col.prefixChar = 102;
    col.postfixChar = 102;
    col.flags = 0x20 | 1 | 2;   // text, centred, with its edges
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '{');
    const SDL_Color &clr = colour == 1 ? yw->_iniColors[60] : colour == 2 ? yw->_iniColors[62] : yw->_iniColors[61];
    FontUA::set_txtColor(c, clr.r, clr.g, clr.b);
    FontUA::FormateColumnItem(yw, c, 1, &col);
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '}');
    FontUA::next_line(c);
}

std::string KeyCaption(const CoopKeypad::Cell &c)
{
    switch ( c.key )
    {
    case CoopKeypad::K_CHAR: return c.ch == ' ' ? Adv(Locale::ADV_VR_KEY_SPACE) : std::string(1, c.ch);
    case CoopKeypad::K_BACK: return Adv(Locale::ADV_VR_KEY_BACK);
    case CoopKeypad::K_CLEAR: return Adv(Locale::ADV_VR_KEY_CLEAR);
    case CoopKeypad::K_CANCEL: return Adv(Locale::ADV_VR_KEY_CANCEL);
    case CoopKeypad::K_DONE: return Adv(Locale::ADV_VR_KEY_DONE);
    default: return std::string(" ");
    }
}

// one list row of a key row: the captions on its upper row, the key under the pointer lit on both (a key is two rows
// tall), a key the field cannot take now in the dim colour. The page's own row parts only (no new art).
void DrawKeyRow(NC_STACK_ypaworld *yw, CmdStream *c, int width, int keyRow, bool upper, int hoverRow, int hoverCol)
{
    const int w = width - 2 * yw->_fontBorderW + 1;
    const int kw = CoopKeypad::KeyWidth(keyRow), n = CoopKeypad::kCols / kw;
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '{');
    for ( int k = 0; k < n; k++ )
    {
        const CoopKeypad::Cell cell = CoopKeypad::At(keyRow, k * kw);
        const bool lit = hoverRow == keyRow && hoverCol >= k * kw && hoverCol < (k + 1) * kw;
        FontUA::ColumnItem col;
        col.txt = upper ? KeyCaption(cell) : std::string(" ");
        col.width = k == n - 1 ? w - k * (w / n) : w / n;
        col.fontID = lit ? 9 : 0;
        col.spaceChar = lit ? 99 : 102;
        col.prefixChar = lit ? 98 : 102;
        col.postfixChar = lit ? 100 : 102;
        col.flags = 0x20 | 1 | 2;
        const SDL_Color &clr = !CoopKeypad::Usable(s_pad, cell) ? yw->_iniColors[60] : lit ? yw->_iniColors[62] : yw->_iniColors[61];
        FontUA::set_txtColor(c, clr.r, clr.g, clr.b);
        FontUA::FormateColumnItem(yw, c, 1, &col);
    }
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '}');
    FontUA::next_line(c);
}

// the hint under the list: one row; in VR wrapped between words into at most two (the laser's hints are longer, and
// the panel's text is larger to read)
// the page's hint, wrapped between words (at most two rows). maxRows: the rows it may take (the room under the list
// less the message's); a hint that needs more takes its short form when it has one (the address box's: the port only)
std::vector<std::string> HintLines(NC_STACK_ypaworld *yw, int maxRows = 2)
{
    const std::string h = SysKeys(Hint(yw));   // (the paste key as this system names it)
    auto measure = [yw](const std::string &t) {
        const int w = GFX::Engine.TextWidth(t);
        return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
    };
    const int room = s_list.entryWidth - 4 * yw->_fontBorderW;
    maxRows = std::max(1, std::min(2, maxRows));
    std::vector<std::string> lines = TextWrap::WrapLines(h, measure, room, 2);
    if ( lines.empty() )
        lines.push_back(h);
    if ( (int)lines.size() <= maxRows )
        return lines;
    if ( s_mode == MODE_JOIN && !s_joinCode && h == fmt::sprintf(Adv(Locale::ADV_COOP_HINT_JOIN), (int)NetPort()) )
    {
        const std::vector<std::string> shortLines =
            TextWrap::WrapLines(fmt::sprintf(Adv(Locale::ADV_JOIN_HINT_SHORT), (int)NetPort()), measure, room, maxRows);
        if ( !shortLines.empty() )
            return shortLines;
    }
    lines.resize(maxRows);
    return lines;
}

// the keypad in the page's rows: the field (its text, a code in groups of four), its check line, the keys
void DrawKeypad(NC_STACK_ypaworld *yw)
{
    int hoverRow = -1, hoverCol = -1;
    KeyUnder(yw, s_pointer, &hoverRow, &hoverCol);
    const CoopKeypad::Field f = s_pad.field;
    const int label = f == CoopKeypad::F_REPLY ? Locale::ADV_VR_REPLY :
                      f == CoopKeypad::F_CALLSIGN ? Locale::ADV_FIELD_NAME : f == CoopKeypad::F_CODE ? Locale::ADV_INVITE_ADDRESS
                                                                                                         : Locale::ADV_COOP_ADDRESS;
    std::string check;
    int checkColour = 1;
    if ( f == CoopKeypad::F_REPLY )
    {
        ReplyCode::Code reply;
        if ( s_pad.text.size() < CoopKeypad::ReplyLength(s_pad.text) )
            check = fmt::sprintf(Adv(Locale::ADV_VR_PAD_TYPING), (int)s_pad.text.size());
        else
        {
            const bool ok = ReplyCode::Read(s_pad.text, s_joinKey, &reply, PunchLoopbackOk()) == ReplyCode::OK;
            check = Adv(ok ? Locale::ADV_VR_PAD_OK : Locale::ADV_VR_PAD_TYPO);
            checkColour = ok ? 0 : 2;
        }
    }
    if ( f == CoopKeypad::F_CODE )
        switch ( CoopKeypad::CodeCheck(s_pad.text) )
        {
        case CoopKeypad::C_TYPING: check = fmt::sprintf(Adv(Locale::ADV_VR_PAD_TYPING), (int)s_pad.text.size()); break;
        case CoopKeypad::C_OK: check = Adv(Locale::ADV_VR_PAD_OK); checkColour = 0; break;
        case CoopKeypad::C_NEWER: check = Adv(Locale::ADV_VR_PAD_NEWER); checkColour = 2; break;
        case CoopKeypad::C_TYPO: check = Adv(Locale::ADV_VR_PAD_TYPO); checkColour = 2; break;
        default: break;
        }
    const std::string shown = CoopKeypad::Shown(f, s_pad.text);
    const std::string caret = (SDL_GetTicks() / 400) % 2 == 0 ? "_" : " ";
    // Use the spare row above the keys for the rest of a long code. Keep the hit boxes fixed.
    const bool split = (f == CoopKeypad::F_CODE || f == CoopKeypad::F_REPLY) && shown.size() > 24;
    const size_t cut = 5 * ((shown.size() / 5 + 1) / 2);
    s_list.itemBlock.clear();
    s_list.ItemsPreLayout(yw, &s_list.itemBlock, 0, "uvw");
    for ( int i = 0; i < kRows; i++ )
    {
        const int kr = CoopKeypad::KeyRowOf(i, kPadFirstRow);
        if ( i == 0 && split )
            DrawCentered(yw, &s_list.itemBlock, s_list.entryWidth, shown.substr(0, cut), 2);
        else if ( i == 0 )
            DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, Adv(label), shown + caret, true);
        else if ( i == 1 && split )
            DrawCentered(yw, &s_list.itemBlock, s_list.entryWidth, shown.substr(cut) + caret, 2);
        else if ( i == (split ? 2 : 1) )
            DrawCentered(yw, &s_list.itemBlock, s_list.entryWidth, check, checkColour);
        else if ( kr >= 0 )
            DrawKeyRow(yw, &s_list.itemBlock, s_list.entryWidth, kr, (i - kPadFirstRow) % CoopKeypad::kRowsPerKey == 0, hoverRow, hoverCol);
        else
            DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, std::string(), std::string(), false);
    }
    s_list.ItemsPostLayout(yw, &s_list.itemBlock, 0, "xyz");
    FontUA::set_end(&s_list.itemBlock);
    GFX::Engine.ProcessDrawSeq(s_list.cmdCommands, &s_list.cmdInclude);
    static std::string texts[3];
    static int colours[3];
    DrawTitle(yw);
    const std::vector<std::string> hint = HintLines(yw);
    for ( int i = 0; i < 3; i++ )
    {
        texts[i] = i < (int)hint.size() ? SysKeys(hint[i]) : std::string(" ");
        colours[i] = 0;
    }
    for ( int i = 0; i < 3; i++ )
        texts[i] = Masked(texts[i]);
    Box(yw, s_list.y + s_list.h, texts, colours, 3, std::max(0, s_hintPad - 1));
}

// VR, a join that waits for its host with a reply code: the code on a card in the free rows under its row, every
// symbol apart and four to a group, two groups a line, with the line saying what to do with it (no copy in VR)
std::vector<std::string> ReplyCard()
{
    std::vector<std::string> lines;
    if ( (!VrUi() && s_gp.code.size() <= 24) || s_mode != MODE_JOIN || !s_gp.active || s_gp.code.empty() )
        return lines;
    std::vector<std::string> groups;
    std::string g;
    for ( char ch : s_gp.code + "-" )
    {
        if ( ch == '-' || ch == ' ' )
        {
            if ( !g.empty() )
                groups.push_back(g);
            g.clear();
            continue;
        }
        if ( !g.empty() )
            g += ' ';
        g += ch;
    }
    // A long code still fits between the reply row and Back, even after
    // the optional diagnostics row. Its heading is already on the reply row.
    if ( groups.size() <= 8 )
    {
        lines.push_back(Adv(Locale::ADV_VR_CARD_HEAD));
        lines.push_back(std::string());
    }
    for ( size_t i = 0; i < groups.size(); i += 2 )
        lines.push_back(groups[i] + (i + 1 < groups.size() ? "     " + groups[i + 1] : std::string()));
    if ( VrUi() )
        lines.push_back(Adv(Locale::ADV_VR_CARD_LINE));
    return lines;
}

// An editable value is always framed, even when the row is not highlighted. Headings, toggles and
// read-only invite codes retain the normal row style. Draw from the masked text, never from a hidden code.
void DrawFields(NC_STACK_ypaworld *yw, float netSplit)
{
    const Paint p(yw);
    CmdStream c;
    for ( int i = 0; i < (int)s_rows.size(); ++i )
    {
        const Row &r = s_rows[i];
        if ( r.kind == ROW_FEEDBACK )
        {
            int x, y, w, h;
            if ( !RowRect(i, &x, &y, &w, &h) ) continue;
            // Use a compact action beside the shortcut. The whole row remains clickable.
            const bool focus = i == s_list.selectedEntry;
            const int pad = std::max(3, h / 4);
            const int bw = std::min(w - 2 * pad, 4 * pad + TextW(yw, r.left));
            const int key = std::max(x + bw + 3 * pad, x + int(w * kSplit));
            p.Fill(x + pad, y + 1, bw, h - 2, focus ? StripLook::kAmber : 0x163942);
            p.Frame(x + pad, y + 1, bw, h - 2, 1, focus ? StripLook::kAmber : 0x69afb7);
            TextAt(yw, &c, x + 3 * pad, y, bw - 3 * pad, r.left, focus ? StripLook::kCapText : 0xc5f5f7);
            if ( !r.right.empty() && x + w - key > 0 )
                TextAt(yw, &c, key, y, x + w - key, r.right, 0xc5f5f7);
            continue;
        }
        if ( !InputField(r) ) continue;
        int x, y, w, h;
        if ( !RowRect(i, &x, &y, &w, &h) ) continue;
        const bool name = r.kind == ROW_CALLSIGN, chat = r.kind == ROW_CHAT;
        const bool focus = i == s_list.selectedEntry;
        const bool editing = name && s_nameEdit.active;
        const float split = r.kind == ROW_REPLY_INPUT ? netSplit : kSplit;
        const int left = s_list.x + 2 * yw->_fontBorderW + (int)((s_list.entryWidth - 2 * yw->_fontBorderW) * split);
        const int end = FieldEnd(yw);
        const int bw = name ? NameButtonWidth(yw) : 0;
        const int width = end - left - (name ? bw + 5 : 0);
        const int pad = std::max(4, h / 4), room = width - 2 * pad - 3;
        if ( room < 1 ) continue;
        if ( name )
        {
            const std::string label = Adv(editing ? Locale::ADV_FIELD_DONE : Locale::ADV_FIELD_CHANGE);
            p.Fill(end - bw, y + 1, bw, h - 2, focus ? StripLook::kAmber : 0x9bd9db);
            TextAt(yw, &c, end - bw + (bw - TextW(yw, label)) / 2, y, bw, label, StripLook::kCapText);
        }
        p.Fill(left, y + 1, width, h - 2, 0x0b1c23);
        p.Frame(left, y + 1, width, h - 2, 1, focus ? StripLook::kAmber : 0x63a7ab);
        std::string value = editing ? s_nameEdit.text : r.right;
        const bool link = r.kind == ROW_ADDRESS && s_joinCode && !Meet::Room(s_codeText).empty();
        if ( chat ) value = CoopChat::FieldText(yw, room);
        else if ( link ) value = Adv(Locale::ADV_RETURN_LINK);
        if ( CodesHidden() && !link )
            value = CodeRow(r) ? CodeMask::Dots(value, MaskDot()) : CodeMask::Line(value, MaskDot());
        if ( value.empty() )
        {
            const int prompt = name ? Locale::ADV_FIELD_NEW : chat ? Locale::ADV_CHAT_TYPE :
                r.kind == ROW_REPLY_INPUT ? Locale::ADV_FIELD_REPLY : s_joinCode ? Locale::ADV_FIELD_CODE : Locale::ADV_FIELD_ADDRESS;
            value = Adv(prompt);
            if ( TextW(yw, value) > room && (r.kind == ROW_ADDRESS || r.kind == ROW_REPLY_INPUT) )
                value = SysKeys("Ctrl+V");
            TextAt(yw, &c, left + pad, y, room, value, 0xa5c2ca);
            if ( focus && !VrUi() && (SDL_GetTicks() / 450) % 2 == 0 )
                p.Fill(left + pad - 3, y + 3, 2, h - 6, StripLook::kAmber);
        }
        else
        {
            // Keep the typed end visible without splitting a multi-byte mask character.
            while ( !value.empty() && TextW(yw, value) > room )
            {
                size_t next = 1;
                while ( next < value.size() && (value[next] & 0xc0) == 0x80 ) ++next;
                value.erase(0, next);
            }
            const int len = TextW(yw, value);
            const bool selected = (editing && s_nameEdit.selected) || (focus && r.kind == ROW_ADDRESS && s_joinCode && (link || s_invitePasted));
            if ( selected ) p.Fill(left + pad - 2, y + 2, len + 4, h - 4, 0x265d78);
            TextAt(yw, &c, left + pad, y, room, value, 0xf1fcff);
            if ( focus && !VrUi() && !link && !selected && (!name || editing) && (SDL_GetTicks() / 450) % 2 == 0 )
                p.Fill(left + pad + len + 1, y + 3, 2, h - 6, StripLook::kAmber);
        }
    }
    if ( c.empty() ) return;
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
}

// Keep the main action visible when the keyboard or pointer is on a different row.
// The glow means a fresh press can proceed. It never selects or activates the button.
void DrawLobbyAction(NC_STACK_ypaworld *yw)
{
    if ( s_mode != MODE_LOBBY || VrUi() || s_rows.empty() || s_sub != SUB_NONE || s_ask != ASK_NONE ) return;
    const Row &row = s_rows.front();
    const bool host = row.kind == ROW_BRIEFING;
    if ( !host && row.kind != ROW_ME ) return;
    int x, y, w, h;
    if ( !RowRect(0, &x, &y, &w, &h) ) return;
    const bool selected = s_list.selectedEntry == 0;
    bool ready = !host && g_netShared.myReady;
    std::string detail = !host && !ready && !selected ? std::string() : row.right;
    if ( host )
    {
        const auto guests = GuardGuests();
        const int waiting = (int)guests.size() - LobbyGuard::ReadyCount(guests);
        const bool resume = CoopSaveNet::HostChosen();
        const bool current = CoopManifestNet::HostCurrent() &&
            (resume ? CoopManifestNet::HostCurrentOffer() == CoopSaveNet::HostOffer() :
             CoopManifestNet::HostCurrentOptions() == CoopDifficultyGame::HostOptions() &&
             CoopManifestNet::HostCurrentStation() == StationFlightGame::HostMode() &&
             CoopManifestNet::HostCurrentTurning() == StationTurnGame::HostMode());
        ready = current && s_stage == ST_LOBBY && !s_restartPending && !s_rejoin && !s_restoreFailed &&
                !s_askShown && s_visits.empty() && !waiting && !guests.empty() &&
                PageFacts(yw).returningName.empty() && yw->_GameShell->netCRC &&
                yw_NetSharedDataConfirmed(yw, nullptr);
        for ( const auto &g : guests )
            if ( !CoopManifestNet::SeatHolds(g.seat) ) ready = false;
        if ( ready ) detail = Adv(Locale::ADV_COOP_READY);
        else if ( guests.empty() && !resume ) detail = Adv(Locale::ADV_ST_START_WAIT);
        else if ( waiting ) detail = waiting == 1 ? Adv(Locale::ADV_LG_WAIT_ONE) : fmt::sprintf(Adv(Locale::ADV_LG_WAIT_MANY), waiting);
    }
    using namespace StripLook;
    const Paint p(yw);
    const int pad = std::max(2, h / 5);
    x += pad; w -= pad * 2;
    const float pulse = host && ready ? Pulse() : 0.0f;
    const uint32_t edge = ready ? Mix(kGreen, kGreenText, pulse) : kMe;
    p.Fill(x, y, w, h, ready ? Mix(kGreenBg, 0x236241, pulse) : selected ? kAmberBg : kMeBg);
    p.Frame(x, y, w, h, selected ? 2 : 1, selected ? kAmber : edge);
    const int mid = y + h / 2;
    if ( host )
    {
        const int r = std::max(3, h / 4);
        for ( int i = 0; i < r; ++i ) p.Fill(x + 2 * pad + i, mid - r + i, 1, 2 * (r - i), edge);
    }
    else if ( ready )
    {
        p.Line(x + pad, mid, x + 2 * pad, mid + pad, 2, edge);
        p.Line(x + 2 * pad, mid + pad, x + 4 * pad, mid - pad, 2, edge);
    }
    CmdStream c;
    const int split = (int)(w * kSplit);
    TextAt(yw, &c, x + h, y, split - h, row.left, selected ? kAmberText : kCap);
    TextAt(yw, &c, x + split, y, w - split - pad, detail, ready ? kGreenText : kWho);
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
}

void DrawLobbyChat(NC_STACK_ypaworld *yw, const ChatBox &b)
{
    using namespace StripLook;
    const Paint p(yw);
    const int pad = std::max(2, b.h / 5);
    const int x = b.x + pad, y = b.y, w = b.w - 2 * pad, h = b.rows * b.h;
    p.Fill(x, y, w, h, 0x0c1b20);
    p.Frame(x, y, w, h, 1, kDim);
    const auto range = CoopChat::DrawInLobby(yw, x + pad, y, w - 2 * pad - b.h, b.rows, true);
    const int left = b.x + b.w - b.h;
    for ( int dir : {1, -1} )
    {
        const int top = dir > 0 ? y : y + h - b.h;
        const bool enabled = dir > 0 ? range.older > 0 : range.newer > 0;
        p.Fill(left, top, b.h - pad, b.h, enabled ? kDim : kMeBg);
        const int mid = left + (b.h - pad) / 2, tip = top + b.h / 2 - dir * b.h / 9;
        const uint32_t col = enabled ? kCap : kDimText;
        for ( int d : {-1, 1} ) p.Line(mid, tip, mid + d * b.h / 5, tip + dir * b.h / 5, 2, col);
    }
    if ( range.newer > 0 ) p.Fill(x, y + h - 2, w - b.h, 2, kAmber);
}

void Draw(NC_STACK_ypaworld *yw)
{
    if ( !s_open )
        return;
    if ( s_pad.open )
    {
        DrawKeypad(yw);
        return;
    }
    // the reply code's card: from the second free row after the reply code's row, where enough free rows follow
    std::vector<std::string> card = ReplyCard();
    int cardAt = -1;
    if ( !card.empty() )
        for ( int i = 0; i < (int)s_rows.size() && cardAt < 0; i++ )
            if ( s_rows[i].kind == ROW_REPLY )
                for ( int j = i + 2; j + (int)card.size() <= (int)s_rows.size() && cardAt < 0; j++ )
                {
                    bool free = true;
                    for ( int k = j - 1; k < j + (int)card.size() && free; k++ )
                        free = s_rows[k].kind == ROW_BLANK;
                    if ( free )
                        cardAt = j;
                }
    const bool hide = CodesHidden();
    const std::string showWord = hide ? "  " + Adv(Locale::ADV_HIDE_CODES_SHOW) : std::string();
    if ( hide )
        for ( std::string &l : card )
            if ( !l.empty() && l != Adv(Locale::ADV_VR_CARD_HEAD) && l != Adv(Locale::ADV_VR_CARD_LINE) )
                l = CodeMask::Dots(l, MaskDot());

    // the Network page: one value column after its longest option name (the longer languages' names ran into their
    // values at the usual split), never past 70 % of the row
    float netSplit = kSplit;
    {
        const int w = s_list.entryWidth - 2 * yw->_fontBorderW + 1;
        for ( const Row &r : s_rows )
            if ( (NetRow(r.kind) || r.kind == ROW_REPLY_INPUT) && w > 0 )
                netSplit = std::max(netSplit, std::min(0.7f, (float)(TextW(yw, r.left) + yw->_fontH) / (float)w));
    }
    s_list.itemBlock.clear();
    s_list.ItemsPreLayout(yw, &s_list.itemBlock, 0, "uvw");
    for ( int i = 0; i < kRows; i++ )
    {
        const bool sel = i == s_list.selectedEntry;
        if ( i >= (int)s_rows.size() )
        {
            DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, std::string(), std::string(), false);
            continue;
        }
        const Row &r = s_rows[i];
        std::string right = r.right;
        const bool hidden = hide && CodeRow(r);
        right = hidden ? CodeMask::Dots(right, MaskDot()) : hide ? CodeMask::Line(right, MaskDot()) : right;
        if ( r.kind == ROW_INVITE || r.kind == ROW_REPLY )   // a code wider than the row: its start and end (the lines below show it whole)
        {
            const int showW = hidden ? std::max(0, GFX::Engine.TextWidth(showWord)) : 0;
            right = FitCode(yw, right, (int)((s_list.entryWidth - 2 * yw->_fontBorderW) * (1.0f - (NetRow(r.kind) ? netSplit : kSplit))) -
                                       yw->_fontH - showW);
            if ( hidden )
                right += showWord;
        }
        // A pending connection freezes the field. Never draw the reusable secret as a read-only value either.
        if ( r.kind == ROW_ADDRESS && s_joinCode && !Meet::Room(s_codeText).empty() )
            right = Adv(Locale::ADV_RETURN_LINK);
        if ( r.kind == ROW_COPYINVITE && !s_meetCode.empty() && !s_keep.unconfirmed && s_meetInvite == InviteNow().code )
            right = hide ? CodeMask::Dots(Meet::Display(s_meetCode), MaskDot()) : Meet::Display(s_meetCode);
        else if ( r.kind == ROW_COPYINVITE && s_messageCopied && (uint32_t)(SDL_GetTicks() - s_messageCopiedAt) < 6000 )
            right = Adv(Locale::ADV_ST_COPIED_TAG);
        if ( InputField(r) )
            right = " ";   // DrawFields draws the editable column after the row backgrounds
        if ( sel && (r.kind == ROW_MISSION || r.kind == ROW_DIFFICULTY || r.kind == ROW_SCALING || r.kind == ROW_STATION || r.kind == ROW_TURNING) )
            right = "< " + right + " >";
        if ( cardAt >= 0 && i >= cardAt && i < cardAt + (int)card.size() )
            DrawCentered(yw, &s_list.itemBlock, s_list.entryWidth, card[i - cardAt], i == cardAt ? 1 : i - cardAt == (int)card.size() - 1 ? 0 : 2);
        else if ( r.kind == ROW_BLANK || r.kind == ROW_FEEDBACK || (i == 0 && !VrUi() && (r.kind == ROW_BRIEFING || r.kind == ROW_ME)) )
            DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, std::string(), std::string(), false);
        else
        {
            // the left column too: a lobby row's is a player's name, and a name is that player's to choose (one written
            // as an address or a code is hidden like any other)
            const std::string left = hide ? CodeMask::Line(r.left, MaskDot()) : r.left;
            const float split = NetRow(r.kind) || r.kind == ROW_REPLY_INPUT ? netSplit : kSplit;
            if ( r.kind == ROW_HEAD )
                DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, left, std::string(), false, true);
            else
                DrawRow(yw, &s_list.itemBlock, s_list.entryWidth, left, right, sel && Selectable(r), r.dim, split);
        }
    }
    s_list.ItemsPostLayout(yw, &s_list.itemBlock, 0, "xyz");
    FontUA::set_end(&s_list.itemBlock);
    GFX::Engine.ProcessDrawSeq(s_list.cmdCommands, &s_list.cmdInclude);

    DrawFields(yw, netSplit);
    DrawLobbyAction(yw);
    const ChatBox chat = LobbyChatBox();
    if ( chat.rows ) DrawLobbyChat(yw, chat);
    static std::string texts[8];
    static int colours[8];
    DrawTitle(yw);
    int n = 0;
    // an error is on the status line: only its advice stays here, in the ordinary colour
    const bool up = MsgUp();
    const std::string &msg1 = up ? s_msg2 : s_msg;
    static const std::string kNone;
    const std::string &msg2 = up ? kNone : s_msg2;
    const bool msgErr = s_msgError && !up;
    // a screen too short for the hint, the message and a chat row under the lobby's list (640x480): the two share one
    // row, the message until another row is chosen, then that row's hint
    const int rowsUnder = (yw->_screenSize.y - (s_list.y + s_list.h + s_list.upperVborder) - s_list.lowerVborder - yw->_fontH / 2) /
                          std::max(1, yw->_fontH);
    const bool shortLobby = s_mode == MODE_LOBBY && !VrUi() && rowsUnder < 3;
    const bool msgFirst = shortLobby && !msg1.empty() && s_msgRow == s_list.selectedEntry;
    // the rows the message may take (on the join page a long one alone takes the hint's row)
    int msgMost = up ? 3 : 2;
    bool hintShown = true;
    if ( !shortLobby && !msg1.empty() )
    {
        auto measureFit = [yw](const std::string &t) {
            const int w = GFX::Engine.TextWidth(t);
            return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
        };
        const int needed = (int)TextWrap::WrapLines(msg1, measureFit, s_list.entryWidth - 4 * yw->_fontBorderW, 3).size();
        msgMost = LobbyGuard::MsgRows(up, s_mode == MODE_JOIN, msg2.empty(), needed);
        hintShown = LobbyGuard::HintShown(up, s_mode == MODE_JOIN, msg2.empty(), needed);
    }
    if ( msgFirst )
    {
        // (wider than its row: a second row from the chat while it is shown)
        auto measureShort = [yw](const std::string &t) {
            const int w = GFX::Engine.TextWidth(t);
            return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
        };
        const int roomShort = s_list.entryWidth - 4 * yw->_fontBorderW;
        const int needed = (int)TextWrap::WrapLines(msg1, measureShort, roomShort, 2).size();
        if ( LobbyGuard::ShortLobbyMsgRows(needed) > 1 )
            for ( const std::string &l : TextWrap::WrapLines(msg1, measureShort, roomShort, 2) )
            {
                texts[n] = l;
                colours[n++] = msgErr ? 2 : 0;
            }
        else
        {
            texts[n] = msg1;
            colours[n++] = msgErr ? 2 : 0;
        }
    }
    else
    {
        // the hint's rows: what is left under the list after the message's (a short lobby: one)
        int msgRows = 0;
        if ( !shortLobby )
        {
            auto measureMsg = [yw](const std::string &t) {
                const int w = GFX::Engine.TextWidth(t);
                return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
            };
            const int roomMsg = s_list.entryWidth - 4 * yw->_fontBorderW;
            msgRows += msg1.empty() ? 1 : (int)TextWrap::WrapLines(msg1, measureMsg, roomMsg, msgMost).size();
            msgRows += msg2.empty() ? 0 : (int)TextWrap::WrapLines(msg2, measureMsg, roomMsg, 2).size();
        }
        for ( const std::string &l : hintShown ? HintLines(yw, shortLobby ? 1 : rowsUnder - msgRows) : std::vector<std::string>() )
        {
            texts[n] = l;
            colours[n++] = 0;
        }
    }
    // the message and its second line, each wrapped between words when it is wider than the box (at most two rows each;
    // the rows past the usual two move the chat lines down); an empty second line is not shown as an error
    {
        auto measure = [yw](const std::string &t) {
            const int w = GFX::Engine.TextWidth(t);
            return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
        };
        const int room = s_list.entryWidth - 4 * yw->_fontBorderW;
        for ( const std::string *m : {&msg1, &msg2} )
        {
            if ( shortLobby && !(m == &msg1 && msg1.empty() && msg2.empty()) )
                continue;   // (shown in the hint's row above, or not at all)
            if ( m->empty() )
            {
                // no message in the lobby: what the difficulty and the enemy forces mean, in its free rows, while a chat
                // row still fits under them (on a small screen: while the host has one of the two rows chosen)
                const std::string about = m == &msg1 && msg2.empty() && s_mode == MODE_LOBBY && s_role != ROLE_NONE
                                              ? CoopDifficultyGame::Description() : std::string();
                const std::vector<std::string> aboutLines =
                    about.empty() ? std::vector<std::string>() : TextWrap::WrapLines(about, measure, room, 3);
                const int below = (yw->_screenSize.y - (s_list.y + s_list.h + s_list.upperVborder) - s_list.lowerVborder - yw->_fontH / 2) /
                                  std::max(1, yw->_fontH);
                const int sel = s_list.selectedEntry;
                const bool chosen = sel >= 0 && sel < (int)s_rows.size() && (s_rows[sel].kind == ROW_DIFFICULTY || s_rows[sel].kind == ROW_SCALING);
                if ( !aboutLines.empty() && (chosen || n + (int)aboutLines.size() + 1 <= below) )
                    for ( const std::string &l : aboutLines )
                    {
                        texts[n] = l;
                        colours[n++] = 0;
                    }
                else if ( m == &msg1 && !shortLobby )
                {
                    texts[n] = std::string(" ");
                    colours[n++] = msgErr ? 2 : 0;
                }
                continue;
            }
            for ( const std::string &l : TextWrap::WrapLines(*m, measure, room, m == &msg1 ? msgMost : up ? 3 : 2) )
            {
                texts[n] = l;
                colours[n++] = msgErr ? 2 : 0;
            }
        }
        // (the lobby keeps one free row less: its list has the row "More players, stronger enemy" more)
        while ( n < (shortLobby ? 1 : s_mode == MODE_LOBBY ? 2 : 3) )
        {
            texts[n] = std::string(" ");
            colours[n++] = 0;
        }
    }
    // the host's router port forwarding selected: its address, port, state, what to do and the copy key, in as many
    // lines as they need (src/net_helper.h); the chat lines below move down by the extra lines
    if ( s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size()
         && s_rows[s_list.selectedEntry].kind == ROW_UPNP )
    {
        const std::vector<UpnpText> lines = UpnpLines(yw);
        n = std::max(3, std::min((int)lines.size(), 8));
        for ( int i = 0; i < n; i++ )
        {
            texts[i] = i < (int)lines.size() ? lines[i].text : std::string(" ");
            colours[i] = i < (int)lines.size() ? lines[i].colour : 0;
        }
    }
    // the host's invite code selected: what it is good for, what it holds and the copy key (the same way)
    if ( s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size()
         && s_rows[s_list.selectedEntry].kind == ROW_INVITE )
    {
        // the room under the list down to the screen's edge, less two rows kept for reading the chat (at 640x480 the
        // longest panel would otherwise leave no chat row)
        const int below = (yw->_screenSize.y - (s_list.y + s_list.h + s_list.upperVborder) - s_list.lowerVborder - yw->_fontH / 2) /
                          std::max(1, yw->_fontH);
        // (codes hidden: the code's own lines left out, the row shows it as dots; the room goes to how to see it)
        std::vector<UpnpText> lines;
        for ( const UpnpText &l : InviteLines(yw, std::max(3, std::min(8, below - 2))) )
            if ( !(hide && l.part == 7) )
                lines.push_back(l);
        n = std::max(3, std::min((int)lines.size(), 8));
        for ( int i = 0; i < n; i++ )
        {
            texts[i] = i < (int)lines.size() ? lines[i].text : std::string(" ");
            colours[i] = i < (int)lines.size() ? lines[i].colour : 0;
            if ( hide && i < (int)lines.size() && (lines[i].part == 2 || lines[i].part == 7) )   // the code, what it holds
                texts[i] = CodeMask::Dots(texts[i], MaskDot());
        }
    }
    // Internet without router setup selected: what its state means and the one thing to do next (the same way)
    if ( s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size()
         && (s_rows[s_list.selectedEntry].kind == ROW_PUNCH || s_rows[s_list.selectedEntry].kind == ROW_REPLY_INPUT) )
    {
        const int below = (yw->_screenSize.y - (s_list.y + s_list.h + s_list.upperVborder) - s_list.lowerVborder - yw->_fontH / 2) /
                          std::max(1, yw->_fontH);
        const std::vector<UpnpText> lines = PunchLines(yw, std::max(3, std::min(8, below - 2)));
        n = std::max(3, std::min((int)lines.size(), 8));
        for ( int i = 0; i < n; i++ )
        {
            texts[i] = i < (int)lines.size() ? lines[i].text : std::string(" ");
            colours[i] = i < (int)lines.size() ? lines[i].colour : 0;
        }
    }
    // "Can friends reach me?" selected: what its state means and what the game cannot know (the same way)
    if ( s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size()
         && s_rows[s_list.selectedEntry].kind == ROW_REACH )
    {
        const int below = (yw->_screenSize.y - (s_list.y + s_list.h + s_list.upperVborder) - s_list.lowerVborder - yw->_fontH / 2) /
                          std::max(1, yw->_fontH);
        auto measure = [yw](const std::string &t) {
            const int w = GFX::Engine.TextWidth(t);
            return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
        };
        const int room = s_list.entryWidth - 4 * yw->_fontBorderW;
        const int most = std::max(3, std::min(8, below - 2));
        const std::vector<std::string> lines = TextWrap::WrapLines(Adv(ReachTip(HostReach(yw))), measure, room, most);
        n = std::max(3, std::min((int)lines.size(), 8));
        for ( int i = 0; i < n; i++ )
        {
            texts[i] = i < (int)lines.size() ? lines[i] : std::string(" ");
            colours[i] = 0;
        }
    }
    // codes hidden: every line as dots where it shows a code or an address; on a code row how to see it, and on the
    // host's invite row the H key that turns the option over
    for ( int i = 0; i < n; i++ )
        texts[i] = hide ? CodeMask::Line(texts[i], MaskDot()) : texts[i];
    if ( s_list.selectedEntry >= 0 && s_list.selectedEntry < (int)s_rows.size() )
    {
        const Row &r = s_rows[s_list.selectedEntry];
        const int below = (yw->_screenSize.y - (s_list.y + s_list.h + s_list.upperVborder) - s_list.lowerVborder - yw->_fontH / 2) /
                          std::max(1, yw->_fontH);
        const int most = std::max(3, std::min(8, below - 2));
        std::vector<std::string> add;
        if ( hide && CodeRow(r) )
            add.push_back(Fill(Locale::ADV_HIDE_CODES_HINT, Input::Engine.KeyTitle[Input::KC_ALT]));
        if ( r.kind == ROW_INVITE && s_mode == MODE_LOBBY && s_role == ROLE_HOST && !VrUi() )
            add.push_back(Fill(Locale::ADV_HIDE_CODES_KEY, Adv(CoopPrefs::Current().hideCodes ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF)));
        if ( !add.empty() )
        {
            while ( n > 1 && texts[n - 1] == " " )
                n--;   // the blank rows that fill the box: these lines take them
            for ( size_t i = 0; i < add.size() && n < most; i++ )
            {
                texts[n] = add[i];
                colours[n++] = 0;
            }
            while ( n < 3 )
            {
                texts[n] = std::string(" ");
                colours[n++] = 0;
            }
        }
    }
    // Subpages and VR retain the compact transcript under the hints. The main desktop lobby
    // has already drawn its three rows above the editor.
    int pad = std::max(0, s_hintPad - 1 - (n - 3));
    if ( s_mode == MODE_LOBBY && !chat.rows )
    {
        const int top = s_list.y + s_list.h + s_list.upperVborder + n * yw->_fontH;
        const int fit = (yw->_screenSize.y - top - s_list.lowerVborder - yw->_fontH / 2) / std::max(1, yw->_fontH);
        pad = std::max(pad, std::min(3, std::max(0, fit)));
    }
    // names and messages can hold a code or an address: hidden like the rows above
    for ( int i = 0; i < n; i++ )
        texts[i] = Masked(texts[i]);
    Box(yw, s_list.y + s_list.h, texts, colours, n, pad);
    if ( s_mode == MODE_LOBBY && !chat.rows && pad > 0 )
        CoopChat::DrawInLobby(yw, s_list.x + 2 * yw->_fontBorderW, s_list.y + s_list.h + s_list.upperVborder + n * yw->_fontH,
                              s_list.w - 4 * yw->_fontBorderW, pad);
}

}
