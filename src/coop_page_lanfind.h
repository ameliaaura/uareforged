// Games on your home network: the co-op page's part (the format and rules: src/lan_find.h; the sockets:
// src/lan_find_net.h). Included by src/coop_page.cpp once, inside its own namespace, right after its row helpers: it
// uses the page's rows, texts and state. Every place in coop_page.cpp that calls into this file is marked "lanfind hook".
//
// Join a friend (not in VR, not on its Network page, not while a reply code is shown): a section below the invite box,
// always kLanRows rows high so nothing below it moves while the list refreshes:
//     Games on your home network                         (heading)
//     THANDI                Hyde Park - 2/4              (a game; Enter, a click or the controller's A joins it)
//     PIETER                Hyde Park - 4/4 - full       (one that cannot be joined now: dim, Enter says why)
//     (or one quiet line while looking / when nothing answered / when finding is blocked, wrapped over two rows)
//     (blank)
// A game's row keeps its place while it keeps answering; the selected game stays selected when others come or go.
// Joining a listed game puts its home-network address in the box (Join with: Host address) and joins exactly as
// Connect does, so a failed join's Try again and a rejoin after a mission go to the same address; no join key is
// needed for a home-network source (src/netlib/zndNet.h OutsideSource). Usage stats: route home_list.
//
// The host: "Show to people on this network" (Off until the player turns it on: LanFind::kShowDefault; the profile's
// coopfind.def keeps the choice) on the lobby's main page. On: the lobby's state goes to the answer side
// (LanFindNet::HostSet) about twice a second. Off: no answers at all, and a joiner from the home network needs the
// invite's key like anybody else. A host in VR stays private whatever the option says.

const int kLanRows = 1 + (int)LanFind::kShown + 1;   // the heading, the games' rows, a blank row
LanFindNet::Finder s_lan;                             // Join a friend: the question rounds and the list
bool s_lanShowOn = LanFind::kShowDefault;             // the host's option (read when this profile hosts)
uint32_t s_lanRetryAt = 0;                            // the search socket could not be opened: tried again at this time
int s_lanStartFails = 0;                              // ... after this many failures in a row (src/lan_find.h RetryMs)
bool s_lanPreArmed = false;                           // the one pre-selection may still happen on this visit
int s_lanPreRow = -1;                                 // ... while the selection is still this row
uint32_t s_lanHostAt = 0;                             // the host's lobby state was last given to the answer side
bool s_lanTapIn = false;                              // the transport hands the questions to the answer side
uint32_t s_lanSession = 0;                            // the host: this hosted session's number (src/lan_find.h; 0: not hosting)

void SelectRow(int row);
int FirstSelectable();
bool ReadText(const std::string &path, std::string *out);
void Rebuild(NC_STACK_ypaworld *yw);
bool MsgUp();
// the game a list join chose (the box's address came from its row while s_inviteFrom is FROM_LIST): Try again joins
// only that very game, still listed (src/lan_find.h SameListing)
LanFind::Listing s_lanPicked;
bool s_lanKeyNeeded = false;   // the last join was refused for a missing key: the box is for the invite (LanRefused)
bool s_lanKeyless = false;     // ... refused without a key at all, a rejoin's try too (LanRejoinNotYet)
// the guest's rejoin after a mission (M4): the game a list join got into; the automatic rejoin goes only to that very
// game (src/lan_find.h RejoinGate). Empty: the join came by invite or address
LanFind::Listing s_lanJoined;
bool s_lanRjAsking = false;    // the rejoin's rows say the host's player is asked
bool s_lanNextSession = false; // the host: the next listener start is its own next session after a mission
bool ChooseRow(RowKind kind, const char *why);
void ToJoinPage(NC_STACK_ypaworld *yw, const char *why, const std::string &msg, const std::string &msg2, bool chooseBox,
                bool hostEnded);

// the host's requests (src/lan_ask.h): the network thread asks (LanHomeAsk), the lobby shows and answers
std::mutex s_askLock;
LanAsk::Table s_lanAsk;                                  // (only under s_askLock)
std::atomic<bool> s_askOpen{false};                   // the host's player can be asked now (the lobby's frame says)
uint32_t s_askSeen = 0;                               // the table's change count the lobby last looked at
uint32_t s_askShown = 0;                              // the request the lobby's rows show (0: none)
int s_askAt = -1;                                     // ... its first row
LanAsk::Focus s_visitFocus;                           // independent request IDs on return links
LanAsk::Focus s_askFocus;                             // ... and the choice around it (src/lan_ask.h Focus)
uint32_t s_askCommits = 0;                            // builds in which a new request took the choice
int s_askRowsNet = 0;                                 // ... the rows the request added to its page (its blank row reclaimed: one less)
bool s_activateByClick = false;                       // Activate runs for a click (PointerRows: pressed and released on that row)
static_assert((int)LanAsk::LET_IN == (int)ZNDNet::ZNDNet::HOME_LET_IN && (int)LanAsk::REFUSE == (int)ZNDNet::ZNDNet::HOME_REFUSE &&
                  (int)LanAsk::ASKING == (int)ZNDNet::ZNDNet::HOME_ASKING && (int)LanAsk::DENIED == (int)ZNDNet::ZNDNet::HOME_DENIED,
              "the requests' answers are the transport's");

// the section is on the page now
bool LanShown()
{
    // Keep the list stable while browsing. An offered invite already has a destination.
    return !VrUi() && s_mode == MODE_JOIN && s_sub == SUB_NONE && s_role == ROLE_NONE &&
           !(s_joinCode && s_invitePasted && !s_joinFailed) && !(s_gp.active && !s_gp.code.empty());
}

// this game's version id (src/lan_find.h Compat): the parts of its join identity a host compares
uint32_t LanCompat(NC_STACK_ypaworld *yw)
{
    NetJoin::Ident id;
    (void)yw;
    if ( !NetJoin::ParseIdent(NC_STACK_windp::LocalIdent(), &id) || id.build == NetJoin::kUnknownBuild )
        return 0;   // (unknown: a build without an id cannot join or be joined, src/net_join.h CheckJoin)
    return LanFind::Compat(id.protocol, id.build, NetJoin::ReleaseLabel(id.version));
}

// ---- the host's option
std::string LanFile(NC_STACK_ypaworld *yw)
{
    return CoopManifestNet::StartProfileFile(yw->_GameShell->UserName, "coopfind.def");
}

// the option's file, read whole to a clean end (a read error part way is no file: Off)
bool LanReadOption(const std::string &path, std::string *out)
{
    out->clear();
    FSMgr::FileHandle *f = uaOpenFileAlloc(path, "r");
    if ( !f )
        return false;
    char line[1024];
    while ( f->gets(line, sizeof(line) - 1) )
        *out += line;
    const bool clean = f->eof();
    delete f;
    return clean;
}

void LanLoadOption(NC_STACK_ypaworld *yw)
{
    std::string text;
    const bool read = uaFileExist(LanFile(yw)) && LanReadOption(LanFile(yw), &text);
    s_lanShowOn = LanFind::ShowOn(read, text);   // (no file, an unreadable one, no line: Off)
    Log(fmt::sprintf("show to people on this network: %s%s", s_lanShowOn ? "on" : "off", VrUi() ? " (VR: private all the same)" : ""));
}

void LanHostFrame(NC_STACK_ypaworld *yw);

// Enter, Left / Right or a click on the lobby row: for this session at once (Off reaches the answer side and the
// requests before the profile is written), then for the profile (false: not saved)
bool LanToggle(NC_STACK_ypaworld *yw)
{
    s_lanShowOn = !s_lanShowOn;
    if ( !s_lanShowOn )
    {
        s_askOpen = false;
        {
            std::lock_guard<std::mutex> lock(s_askLock);
            s_lanAsk.Open(false, s_lanSession, SDL_GetTicks());   // (every waiting and granted request goes now)
        }
        s_lanHostAt = 0;
        LanHostFrame(yw);   // (no answers from now on)
    }
    const bool ok = uaReplaceFile(LanFile(yw), std::string("; co-op host: answer the home network's question which co-op games are open "
                                                           "(friends at home see this game in their list)\nshow_on_home_network ") +
                                                   (s_lanShowOn ? "1" : "0") + "\n");
    Log(fmt::sprintf("show to people on this network: %s (the lobby row)%s", s_lanShowOn ? "on" : "off",
                     ok ? "" : "; the choice could not be written to the profile"));
    s_lanHostAt = 0;   // (given to the answer side at once)
    return ok;
}

// the lobby row: the change, and what the player is told when it could not be saved (an Off not saved may come back
// On when this profile hosts again)
void LanToggleRow(NC_STACK_ypaworld *yw)
{
    if ( LanToggle(yw) )
        SetMessage(std::string(), false);
    else
        SetMessage(Adv(s_lanShowOn ? Locale::ADV_UPNP_SAVE_FAILED : Locale::ADV_LF_SAVE_OFF), true);
}

// the host lobby's row (its main page, not in VR)
void LanPushShowRow()
{
    PushRow(ROW_LANSHOW, Adv(Locale::ADV_LF_SHOW_ROW), Adv(s_lanShowOn ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF));
}

// ---- the host: what its lobby shows goes to the answer side (Frame and MissionFrame, about twice a second)
void LanAskFrame(NC_STACK_ypaworld *yw);

bool LanAskEligible(NC_STACK_ypaworld *yw);

void LanHostFrame(NC_STACK_ypaworld *yw)
{
    LanAskFrame(yw);   // (every frame: a request waits for nobody's throttle)
    if ( !s_lanTapIn )
    {
        LanFindNet::Install();
        s_lanTapIn = true;
    }
    const uint32_t now = SDL_GetTicks();
    if ( s_lanHostAt && now - s_lanHostAt < 500 )
        return;
    s_lanHostAt = now ? now : 1;
    UserData *u = yw->_GameShell;
    const bool hosting = s_role == ROLE_HOST && s_stage != ST_NONE && u && u->netSelMode == UserData::NETSCREEN_INSESSION &&
                         yw->_netDriver->HostSocketOpen();
    LanFind::Answer a;
    // what the answers say comes from the same judgement as the requests' (LanAskEligible): open in the lobby's own page;
    // in a mission (or starting one): closed; anywhere else (the campaign map over the lobby, another page): no answer
    const bool eligible = LanAskEligible(yw);
    const bool inMission = hosting && (s_stage != ST_LOBBY || u->envAction.action == EnvAction::ACTION_NETPLAY);
    if ( hosting )
    {
        a.session = s_lanSession;   // (a new number at every listener start: LanSessionStarted)
        a.compat = LanCompat(yw);
        // (a join from the list is a request the host's player answers in the lobby: a running mission is closed to it)
        a.state = eligible ? LanFind::S_LOBBY : LanFind::S_RUNNING_CLOSED;
        a.seats = (uint8_t)NetSeats::kSeats;
        a.seated = (uint8_t)std::max(1, std::min((int)yw->_netDriver->GetPlayerCount(), (int)NetSeats::kSeats));
        a.mission = (uint16_t)std::max(0, std::min((int)u->netLevelID, 65535));
        a.missionName = u->netLevelID > 0 ? yw->GetLevelName(u->netLevelID) : std::string();
        a.callsign = LanFind::CallsignOk(u->netPlayerName) ? u->netPlayerName : s_callsign;
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_LANFIND_STATE=full|mission: this host's answers say its lobby is full / it is in a mission
        // (only what a guest's row shows; the lobby itself and the transport's admission are unchanged)
        if ( const char *t = getenv("UA_TEST_LANFIND_STATE") )
        {
            if ( !strcmp(t, "full") )
                a.seated = a.seats;
            else if ( !strcmp(t, "mission") )
                a.state = LanFind::S_RUNNING_CLOSED;
        }
#endif
    }
    LanFindNet::HostSet(hosting && s_lanShowOn && !VrUi() && (eligible || inMission) && a.session != 0 && a.mission != 0 &&
                            LanFind::CallsignOk(a.callsign), a);
}


// ---- Join a friend: the rows
int LanMeasure(NC_STACK_ypaworld *yw, const std::string &t)
{
    const int w = GFX::Engine.TextWidth(t);
    return w >= 0 ? w : yw->_guiTiles[0]->GetWidth(t);
}

// a game's right column: "<mission> - 2/4" and, when it cannot be joined now, what stops it; the mission's name is cut
// (with "...") so the count and the state always show
std::string LanRight(NC_STACK_ypaworld *yw, const LanFind::Game &g, uint32_t compat)
{
    // the mission in this game's own language when it knows the id (the table has 256 entries), else the host's text
    std::string mission = g.a.mission < 256 ? yw->GetLevelName(g.a.mission) : std::string();
    if ( mission.empty() || mission == " " )
        mission = g.a.missionName.empty() ? fmt::sprintf("%d", (int)g.a.mission) : g.a.missionName;
    std::string tail = fmt::sprintf(" - %d/%d", (int)g.a.seated, (int)g.a.seats);
    switch ( LanFind::CanJoin(g.a, compat) )
    {
    case LanFind::FULL: tail += " - " + Adv(Locale::ADV_LF_FULL); break;
    case LanFind::IN_MISSION: tail += " - " + Adv(Locale::ADV_LF_IN_MISSION); break;
    case LanFind::OTHER_VERSION: tail = " - " + Adv(Locale::ADV_LF_OTHER_VERSION); break;
    case LanFind::CAN_JOIN_RUNNING: tail += " - " + Adv(Locale::ADV_LF_RUNNING_OPEN); break;
    default: break;
    }
    const int room = (int)((s_list.entryWidth - 2 * yw->_fontBorderW) * (1.0f - kSplit)) - yw->_fontH;
    if ( LanMeasure(yw, mission + tail) <= room )
        return mission + tail;
    std::string cut = mission;
    while ( !cut.empty() && LanMeasure(yw, cut + "..." + tail) > room )
    {
        cut.pop_back();
        while ( !cut.empty() && ((uint8_t)cut.back() & 0xC0) == 0x80 )
            cut.pop_back();
        if ( !cut.empty() && ((uint8_t)cut.back() & 0xC0) == 0xC0 )
            cut.pop_back();
    }
    if ( !cut.empty() )
        return cut + "..." + tail;
    // not even the state fits beside a cut name (the longest languages at 640x480): the state alone, cut too if need be
    std::string t = tail.substr(3);
    if ( LanMeasure(yw, t) <= room )
        return t;
    while ( !t.empty() && LanMeasure(yw, t + "...") > room )
    {
        t.pop_back();
        while ( !t.empty() && ((uint8_t)t.back() & 0xC0) == 0x80 )
            t.pop_back();
        if ( !t.empty() && ((uint8_t)t.back() & 0xC0) == 0xC0 )
            t.pop_back();
    }
    return t + "...";
}

// a quiet line over the rows the section has left (wrapped between words)
void LanPushQuiet(NC_STACK_ypaworld *yw, const std::string &text, int *left)
{
    const int room = s_list.entryWidth - 2 * yw->_fontBorderW;
    if ( *left <= 0 )
        return;
    std::vector<std::string> lines = TextWrap::WrapLines(text, [yw](const std::string &t) { return LanMeasure(yw, t); }, room, *left);
    if ( lines.empty() )
        lines.push_back(text);
    for ( const std::string &l : lines )
        if ( !l.empty() && *left > 0 )
        {
            PushRow(ROW_INFO, l);
            s_rows.back().dim = true;
            (*left)--;
        }
}

// the search could not run, as actually seen: the socket could not be opened, or every send came back refused
bool LanCannotSearch()
{
    return s_lanStartFails > 0 || s_lan.Refused();
}

// BuildRows, Join a friend: the section below the invite box (nothing when it is not shown)
void LanPushRows(NC_STACK_ypaworld *yw)
{
    if ( !LanShown() )
        return;
    const size_t first = s_rows.size();
    PushRow(ROW_HEAD, Adv(Locale::ADV_LF_HEAD));
    const LanFind::List &l = s_lan.List();
    const uint32_t compat = s_lan.Compat();
    int left = (int)LanFind::kShown;
    size_t more = 0;
    for ( const LanFind::Game *g : LanFind::Rows(l, compat, &more) )   // (the ones that can be joined first)
    {
        PushRow(ROW_LANGAME, g->a.callsign, LanRight(yw, *g, compat));
        s_rows.back().level = (int)g->id;
        s_rows.back().dim = !LanFind::Joinable(LanFind::CanJoin(g->a, compat));
        left--;
    }
    if ( more )
    {
        PushRow(ROW_INFO, LanFind::Fill(Adv(Locale::ADV_LF_MORE), {std::to_string(more)}));
        s_rows.back().dim = true;
        left--;
    }
    switch ( LanFind::QuietLine(l, s_lan.Running() ? SDL_GetTicks() - s_lan.StartedAt() : 0, s_lan.NoInterface(), LanCannotSearch()) )
    {
    case LanFind::Q_LOOKING: LanPushQuiet(yw, Adv(Locale::ADV_LF_LOOKING), &left); break;
    case LanFind::Q_NOTHING:
        LanPushQuiet(yw, Adv(Locale::ADV_LF_NONE), &left);
        LanPushQuiet(yw, Adv(Locale::ADV_LF_NONE_DO), &left);
        break;
    case LanFind::Q_NO_NETWORK:
        LanPushQuiet(yw, Adv(Locale::ADV_LF_NO_NETWORK), &left);
        LanPushQuiet(yw, Adv(Locale::ADV_LF_NONE_DO), &left);
        break;
    case LanFind::Q_BLOCKED:
        if ( s_lanStartFails > 0 )
        {
            // (the search could not start at all: not the same as sends that the system refused)
            LanPushQuiet(yw, Adv(Locale::ADV_LF_START_FAILED), &left);
            break;
        }
#ifdef __APPLE__
        LanPushQuiet(yw, Adv(Locale::ADV_LF_BLOCKED_MAC), &left);
#else
        LanPushQuiet(yw, Adv(Locale::ADV_LF_BLOCKED), &left);
#endif
        break;
    default: break;
    }
    while ( (int)(s_rows.size() - first) < kLanRows )
        s_rows.push_back(Row());
}

// Rebuild: the selected game stays selected (found by its id), the invite box and Connect keep their places above it
struct LanKeep
{
    uint32_t game = 0;
    uint32_t ask = 0;   // the request the rows showed
    int askAt = -1;
    int askRows = 0;    // ... the rows it added
    uint32_t commits = 0;
};

LanKeep LanBefore(int keep)
{
    LanKeep k;
    if ( keep >= 0 && keep < (int)s_rows.size() && s_rows[keep].kind == ROW_LANGAME )
        k.game = (uint32_t)s_rows[keep].level;
    k.ask = s_askShown;
    k.askAt = s_askAt;
    k.askRows = s_askRowsNet;
    k.commits = s_askCommits;
    return k;
}

const int kAskRows = 4;   // a request's rows: the line, REFUSE, LET IN, the names waiting behind it (or a blank row)

// Rebuild: a new request took the choice in this build (LanAskBuilt chose REFUSE and set the barrier)
bool LanAskTook(const LanKeep &k)
{
    return s_askCommits != k.commits && (s_askShown || s_visitFocus.committed);
}

// Rebuild, the host's lobby: a new request has chosen its REFUSE row already; when one goes, the row chosen below it
// keeps its place (LanAskBuilt set the fresh-press barrier: a held Enter / A acts on nothing that moved). -2: no change
int LanAskAfter(const LanKeep &k, int keep)
{
    if ( LanAskTook(k) )
        return s_list.selectedEntry;
    if ( k.ask == s_askShown )
        return -2;
    if ( k.ask && keep >= k.askAt )
        return keep < k.askAt + kAskRows ? FirstSelectable() : keep - k.askRows;
    return keep;
}

int LanAfter(const LanKeep &k, int keep)
{
    const int asked = LanAskAfter(k, keep);
    if ( asked != -2 )
        return asked;
    if ( k.game )
    {
        for ( size_t i = 0; i < s_rows.size(); i++ )
            if ( s_rows[i].kind == ROW_LANGAME && (uint32_t)s_rows[i].level == k.game )
                return (int)i;
        // the selected game left (or another game took its address): the invite box, never another game
        Log("join page: the chosen game left the list; the invite box is chosen instead");
        s_fresh.Changed(s_pageFrame);   // (a held Enter / A does not act on the box that is chosen now)
        for ( int i = 0; i < (int)s_rows.size(); i++ )
            if ( s_rows[i].kind == ROW_ADDRESS )
                return i;
        for ( int i = 0; i < (int)s_rows.size(); i++ )
            if ( s_rows[i].kind != ROW_BLANK && s_rows[i].kind != ROW_INFO && s_rows[i].kind != ROW_HEAD && s_rows[i].kind != ROW_LANGAME )
                return i;
        return keep;
    }
    return keep;
}

// Where the join box's text came from: the one answer the clipboard offer, the pre-selection, the step strip, the status
// line and the usage stats' route all use (review C point 8)
enum LanBox
{
    BOX_EMPTY,     // nothing in it
    BOX_TYPED,     // the player typed (or edited) it
    BOX_OFFERED,   // an invite pasted, offered from the clipboard or brought by a join link (s_invitePasted)
    BOX_LIST,      // the address a game's row from the home network's list put there
};

LanBox LanBoxFrom()
{
    if ( (s_joinCode ? s_codeText : s_address).empty() )
        return BOX_EMPTY;
    if ( !s_joinCode && s_inviteFrom == FROM_LIST )
        return BOX_LIST;
    if ( s_invitePasted )
        return BOX_OFFERED;
    return BOX_TYPED;
}

bool LanBoxTyped()
{
    return LanBoxFrom() == BOX_TYPED;
}

// Join a friend opened (a new visit): an address the list put in the box last time is not kept (that game may be gone,
// and a new invite on the clipboard must be offered); a failed join's Try again within one visit still has it
void LanNewVisit()
{
    if ( LanBoxFrom() == BOX_LIST )
    {
        s_address.clear();
        InviteSource(FROM_TYPED);
        Log("join page: the address a listed game put in the box last time is cleared");
    }
    s_lanPicked = LanFind::Listing();
}

// a key that acts on a row, or the left button, is held now (the one that opened this page, say): no row is chosen for
// the player meanwhile, so letting it go and pressing again is always a deliberate choice
bool LanInputHeld()
{
    const Uint8 *k = SDL_GetKeyboardState(nullptr);
    const bool key = k && (k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_KP_ENTER] || k[SDL_SCANCODE_SPACE]);
    return key || (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) != 0;
}

// ---- Join a friend: the frame (the question rounds while the page is shown; the list's rows; the pre-selection)
void LanGuestFrame(NC_STACK_ypaworld *yw)
{
    const bool visible = s_open && LanShown() && !s_pad.open;
    // a list join's rejoin after a mission: the question rounds go on without rows, to find that very game (LanRejoinGate)
    const bool watch = !visible && s_rejoin && s_lanJoined.session != 0;
    if ( !visible && !watch )
    {
        if ( s_lan.Running() )
            s_lan.Stop();
        s_lanPreArmed = false;
        s_lanStartFails = 0;
        return;
    }
    if ( !s_lan.Running() )
    {
        const uint32_t now = SDL_GetTicks();
        if ( s_lanStartFails && (int32_t)(now - s_lanRetryAt) < 0 )
            return;   // (a socket that could not be opened: tried again later, never every frame)
        if ( !s_lan.Start(LanCompat(yw), NetPort()) )
        {
            s_lanStartFails++;
            s_lanRetryAt = now + LanFind::RetryMs(s_lanStartFails);
            if ( s_lanStartFails == 1 && visible )
                Rebuild(yw);   // "Could not search this network"
            return;
        }
        s_lanStartFails = 0;
        s_lanPreArmed = visible;   // (never a game chosen for the player after a rejoin: the list was running already)
        s_lanPreRow = s_list.selectedEntry;
        if ( visible )
            Rebuild(yw);
        else
            Log("rejoin: looking on the home network for the game joined from the list");
    }
    s_lan.Frame(SDL_GetTicks());
    if ( !visible )
        return;
    // the rows are built again only when what they show changed (an answer that changes nothing shown does not; the
    // looking line becomes "nothing found" after a while without an answer)
    static LanFind::Quiet shownQuiet = LanFind::Q_NONE;
    static uint64_t shownSig = 0;
    const LanFind::Quiet q = LanFind::QuietLine(s_lan.List(), SDL_GetTicks() - s_lan.StartedAt(), s_lan.NoInterface(), LanCannotSearch());
    const uint64_t sig = LanFind::ShownSig(s_lan.List(), s_lan.Compat()) ^ (uint64_t)s_lanStartFails << 60;
    if ( sig != shownSig || q != shownQuiet )
    {
        shownQuiet = q;
        shownSig = sig;
        Rebuild(yw);
    }
    if ( s_lanPreArmed )
    {
        if ( s_list.selectedEntry != s_lanPreRow )
            s_lanPreArmed = false;   // the player moved (or another offer chose a row): never taken back
        else
        {
            // something the player typed in the box (as easy join 3's offer judges it; an address a list join put there is not)
            const bool typed = LanBoxTyped();
            const uint32_t id = LanInputHeld() ? 0 : LanFind::PreSelect(s_lan.List(), s_lan.Compat(), LanBoxFrom() == BOX_OFFERED || s_gp.active, typed, false);
            if ( id )
                for ( size_t i = 0; i < s_rows.size(); i++ )
                    if ( s_rows[i].kind == ROW_LANGAME && (uint32_t)s_rows[i].level == id )
                    {
                        SelectRow((int)i);
                        s_fresh.Changed(s_pageFrame);   // (Enter / A join it only with a press made after it showed)
                        s_lanPreArmed = false;
                        Log("join page: the one game on the home network is chosen; Enter joins");
                        break;
                    }
        }
    }
}

void LanFrame(NC_STACK_ypaworld *yw)
{
    LanHostFrame(yw);
    LanGuestFrame(yw);
}

// why a listed game cannot be joined now (false: it can)
bool LanWhyNot(const LanFind::Game &g, std::string *why)
{
    // (the callsign is the host computer's own text: a value, never part of a format; src/lan_find.h Fill)
    const std::string name = g.a.callsign;
    switch ( LanFind::CanJoin(g.a, s_lan.Compat()) )
    {
    case LanFind::FULL:
        *why = LanFind::Fill(Adv(Locale::ADV_LF_WHY_FULL), {name, std::to_string(g.a.seated), std::to_string(g.a.seats)});
        return true;
    case LanFind::IN_MISSION:
        *why = LanFind::Fill(Adv(Locale::ADV_LF_WHY_MISSION), {name});
        return true;
    case LanFind::OTHER_VERSION:
        *why = LanFind::Fill(Adv(Locale::ADV_LF_WHY_VERSION), {name});
        return true;
    default:
        return false;
    }
}

// ---- Activate on a game's row: Enter (or a click, or A) joins it; false: nothing to join (the reason is on the status line)
bool LanPick(NC_STACK_ypaworld *yw, const Row &r, int dir)
{
    if ( dir != 0 || s_gp.active )
        return false;   // (arrows never join)
    const uint32_t id = (uint32_t)r.level;
    // only a deliberate press on this very game. A click reaches here only when it went down and came up on a row
    // showing this game (PointerRows: the row's RowId, whose level is the game's id, must be the one pressed); Enter / A
    // only as a fresh press (Handle: src/fresh_press.h)
    const LanFind::Game *g = s_lan.List().Fresh(id, SDL_GetTicks());
    if ( !g || !s_lan.StillHome(g->ip, g->port) )
    {
        Log("join page: that game is no longer on this computer's home network: nothing done");
        return false;
    }
    const std::string name = g->a.callsign;
    std::string why;
    if ( LanWhyNot(*g, &why) )
    {
        SetMessage(why, false);
        const LanFind::Can c = LanFind::CanJoin(g->a, s_lan.Compat());
        Log(fmt::sprintf("join page: a game on the home network that cannot be joined was chosen (%s): not joined",
                         c == LanFind::FULL ? "full" : c == LanFind::IN_MISSION ? "in a mission" : "other version"));
        return false;
    }
    // its address goes in the box (Host address), so Try again goes there too, and only while this very game is listed
    DropOffer("a game on the home network chosen");   // (an offered invite never stays behind the list's choice)
    s_joinCode = false;
    s_address = InviteCode::IPv4Text(g->ip) + (g->port != NetPort() ? fmt::sprintf(":%d", (int)g->port) : std::string());
    InviteSource(FROM_LIST, name);
    s_lanPicked = LanFind::ListingOf(*g);
    s_joinFailed = false;
    Log(fmt::sprintf("join page: a game on the home network chosen (%s); joining it like Connect", LogMask::V4(g->ip, g->port)));
    (void)yw;
    return true;
}

// "choose it again from the list": the list's first game row is chosen, so the chosen row and the strip ("Choose a
// game") agree; only a fresh press joins it (a held Enter / A acts on nothing), and that join asks the host as any list
// join does. Nothing listed: the box (the strip then names the invite)
void LanChooseAgain(const char *why)
{
    if ( ChooseRow(ROW_LANGAME, why) )
        s_fresh.Changed(s_pageFrame);
    else
        ChooseRow(ROW_ADDRESS, why);
}

// Connect (a first join, Try again) with the box from the list: that very game (its session, address and port) must
// still be listed now, fresh, on this computer's home network; otherwise the box is emptied and the player chooses again
// from the list (never a join to whatever answers at that address now). True: go on with the join.
bool LanStillListed(NC_STACK_ypaworld *yw)
{
    if ( LanBoxFrom() != BOX_LIST )
        return true;
    const LanFind::Game *g = LanFind::SameListing(s_lan.List(), s_lanPicked, SDL_GetTicks());
    if ( g && s_lan.StillHome(g->ip, g->port) )
        return true;
    s_address.clear();
    InviteSource(FROM_TYPED);
    s_lanPicked = LanFind::Listing();
    s_joinFailed = false;
    SetMessage(Adv(Locale::ADV_LF_RETRY_GONE), true);
    Log("join page: the listed game chosen before is not listed the same way any more: choose again (nothing joined)");
    Rebuild(yw);
    LanChooseAgain("the listed game is not listed the same way");
    return false;
}

// the page's facts for the step strip (src/coop_steps.h): joinable games listed, and whether the join's host came from
// the list (its address is still the one the list filled in)
// What Enter would do now on Join a friend, the one answer both the step strip (LanFacts) and the status line
// (LanStatus) are built from, so they never speak of different things: a listed game's row chosen (join it), else the
// box (an invite or typed address, or a list join's address), else choosing from the list
enum LanAct
{
    ACT_OTHER,      // not the join page's list part, or a join under way
    ACT_GAME_ROW,   // a game's row is chosen: Enter joins that game
    ACT_INVITE,     // another row is chosen and the box holds an invite or typed text: its steps
    ACT_LIST,       // nothing in the box but what the list put there: choose (or join) a listed game
};

LanAct LanAction(const CoopStatus::Facts &f)
{
    if ( !LanShown() || f.lookingSecs >= 0 || f.homeSecs >= 0 || f.replyLeft >= 0 )
        return ACT_OTHER;
    const int sel = s_list.selectedEntry;
    if ( !s_gp.active && sel >= 0 && sel < (int)s_rows.size() && s_rows[sel].kind == ROW_LANGAME &&
         s_lan.List().Find((uint32_t)s_rows[sel].level) )
        return ACT_GAME_ROW;
    if ( s_lanKeyNeeded && s_joinFailed )
        return ACT_INVITE;   // refused for a missing key: the invite's step (the box is chosen for it: LanRefused)
    const LanBox box = LanBoxFrom();
    // (a list join's address in the box, after Stop or a refusal: Connect goes to that very game, still listed, so the
    // box's steps; choosing from the list is for an empty box)
    return s_gp.active || box != BOX_EMPTY ? ACT_INVITE : ACT_LIST;
}

void LanFacts(CoopStatus::Facts *f)
{
    f->homeListJoin = LanBoxFrom() == BOX_LIST;
    switch ( LanAction(*f) )
    {
    case ACT_GAME_ROW:
        f->invitePasted = false;   // (Enter joins the chosen game, not the invite in the box: the strip says choose)
        f->tryAgain = false;       // (... not the Try again of the join before)
        f->homeGames = std::max(1, LanFind::JoinableCount(s_lan.List(), s_lan.Compat()));
        break;
    case ACT_LIST: f->homeGames = LanFind::JoinableCount(s_lan.List(), s_lan.Compat()); break;
    default: break;   // (an invite or address in the box, or a join under way: the invite's steps)
    }
}

// a join refused (JoinDone, before the row is chosen): a join without the key the host takes no request for (the
// option Off, its lobby not up) needs the invite. The box is chosen for it (src/lobby_guard.h RetryHelps: no Try
// again); an address the list put there is taken out (the same press would only be refused again), so the box, the
// strip ("Paste the invite") and the status line all speak of the invite. A rejoin keeps its own rule (LanRejoinRefused)
void LanRefused(NC_STACK_ypaworld *yw, const std::string &key)
{
    s_lanKeyless = key.empty() && yw->_netDriver->LastRefusal() == NetJoin::REFUSE_SECRET;
    s_lanKeyNeeded = s_lanKeyless && !s_rejoin;
    if ( s_lanKeyNeeded && LanBoxFrom() == BOX_LIST )
    {
        s_address.clear();
        InviteSource(FROM_TYPED);
        s_lanPicked = LanFind::Listing();
        Log("join page: refused without the invite: the listed game's address is taken out of the box");
    }
}

// the join's usage stats route, decided by this attempt's own box: home_list when its address came from the list
void LanStatsStart(bool pasted, bool codeMode)
{
    if ( LanBoxFrom() == BOX_LIST )
        CoopStats::JoinStartedHomeList();
    else
        CoopStats::JoinStarted(pasted, codeMode);
}

// the status line on Join a friend while games are listed and nothing else is going on: a join under way (its countdown)
// and typed input come first
bool LanStatus(const CoopStatus::Facts &f, std::string *line)
{
    if ( MsgUp() )
        return false;
    const LanFind::List &l = s_lan.List();
    const LanAct act = LanAction(f);   // (the same answer the strip was made from: LanFacts)
    if ( act == ACT_GAME_ROW )
    {
        // a game's row is chosen: the line speaks of that game, not of an invite in the box or on the clipboard
        const LanFind::Game *g = l.Find((uint32_t)s_rows[s_list.selectedEntry].level);
        if ( !LanWhyNot(*g, line) )
            *line = LanFind::Fill(Adv(Locale::ADV_LF_STATUS_JOIN), {g->a.callsign});
        return true;
    }
    if ( act != ACT_LIST )
        return false;   // another row is chosen and the box holds an invite or typed text: its line stays
    if ( LanFind::JoinableCount(l, s_lan.Compat()) > 0 )
    {
        *line = Adv(Locale::ADV_LF_STATUS_PICK);
        return true;
    }
    return false;
}

// the hint under the list for the section's and the option's rows, a request's rows; the host lobby's main page while
// the option is Off and nobody has come yet: how friends at home could find the game
bool LanHint(NC_STACK_ypaworld *yw, std::string *line)
{
    const int sel = s_list.selectedEntry;
    if ( sel < 0 || sel >= (int)s_rows.size() )
        return false;
    if ( s_rows[sel].kind == ROW_LANASK_OUT || s_rows[sel].kind == ROW_LANASK_IN )
    {
        *line = Adv(Locale::ADV_LF_ASK_TIP);
        return true;
    }
    if ( s_rows[sel].kind == ROW_LANGAME )
    {
        *line = Adv(Locale::ADV_LF_HINT);
        return true;
    }
    if ( s_rows[sel].kind == ROW_LANSHOW )
    {
        *line = Adv(Locale::ADV_LF_SHOW_TIP);
        return true;
    }
    if ( s_mode == MODE_LOBBY && s_role == ROLE_HOST && s_sub == SUB_NONE && !VrUi() && !s_lanShowOn && !s_rejoin &&
         yw->_netDriver->GetPlayerCount() < 2 )
    {
        *line = Adv(Locale::ADV_LF_HOST_OFF);
        return true;
    }
    return false;
}

// ---- the host: a keyless join (src/lan_ask.h). A joiner without the invite's key from the home network is seated only
// when the host's player chose LET IN for that very request (whatever "Friends outside need the invite code" says).
// Not open (the option Off, VR, the lobby's page not up, a mission starting): refused as private, the joiner is told to
// ask for the list or the invite. Open: a request on top of the lobby's rows, REFUSE chosen; LET IN takes the player's
// own choice of that row and a fresh press (Enter / A: src/fresh_press.h) or a click that went down and came up on it;
// no answer in 30 s after it showed refuses. The joiner gets no seat, roster, chat or manifest before LET IN, and the
// seat uses the grant up. A joiner with the invite's key is never asked about.

// the network thread (src/netlib/single.cpp HandleJoin): seat false asks, seat true is the seat being given now
int LanHomeAsk(const ZNDNet::NetAddr &from, const std::string &name, bool seat)
{
    const std::string ep = LanAsk::Endpoint(from.family, from.ip, from.port, from.scope);
    std::string src = LanAsk::Source(from.family, from.ip, from.scope);
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_LANASK_BY_PORT=1 counts each port as its own computer, so several guests on one test machine
    // (all from 127.0.0.1) can wait at once; never in a release build
    static const bool byPort = getenv("UA_TEST_LANASK_BY_PORT") && !strcmp(getenv("UA_TEST_LANASK_BY_PORT"), "1");
    if ( byPort )
        src = ep;
#endif
    std::lock_guard<std::mutex> lock(s_askLock);
    const uint32_t now = SDL_GetTicks();   // (inside the lock: the lobby's frame reads it the same way)
    return seat ? s_lanAsk.Admit(ep, name, now) : s_lanAsk.Ask(ep, src, name, LanFind::CallsignOk(name), now);
}

#ifdef UA_TEST_HOOKS
// key scripts: how many requests wait now (the one shown and those behind it)
size_t LanAskWaiting()
{
    std::lock_guard<std::mutex> lock(s_askLock);
    return s_lanAsk.Pending();
}
#endif

// StartHosting: every hosted session decides through the page (a session before it left nothing in the table)
void LanAskInstall(NC_STACK_ypaworld *yw)
{
    {
        std::lock_guard<std::mutex> lock(s_askLock);
        s_lanAsk.Clear();
        s_lanAsk.Open(false, 0, SDL_GetTicks());
    }
    s_askOpen = false;
    s_askShown = 0;
    s_askFocus = LanAsk::Focus();
    yw->_netDriver->SetHomeAsk(&LanHomeAsk);
}

// StartHosting, the listener open: a new hosted session (its number goes in the home network's answers, and no request
// or grant of another session counts in it)
void LanSessionStarted()
{
    // the host's own next session after a mission (the network game's session ends with every mission): the same game,
    // the same number, so a friend who joined it from the list rejoins it (src/lan_find.h RejoinGate); every other start
    // is a new game with a new number
    const bool next = s_lanNextSession;
    s_lanNextSession = false;
    if ( next && s_lanSession )
        return;
    uint32_t n = 0;
    if ( !ZNDNet::Secure::OsRandom(&n, sizeof(n)) || !n )
        n = (SDL_GetTicks() * 2654435761u) | 1u;
    if ( n == s_lanSession )
        n ^= 0x5a5a5a5au;
    s_lanSession = n ? n : 1;
}

// the host: the coming StartHosting is this game's next session after a mission (src/coop_page.cpp, after a mission)
void LanNextSession()
{
    s_lanNextSession = true;
}

// whether the host's player can be asked now: one answer for the transport's decider and for what the home network's
// answers say (LanHostFrame): hosting, the option On, not VR, the lobby's own page up, no mission starting
bool LanAskEligible(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    const bool hosting = s_role == ROLE_HOST && s_stage != ST_NONE && u && u->netSelMode == UserData::NETSCREEN_INSESSION;
    return hosting && s_lanShowOn && !VrUi() && s_open && s_mode == MODE_LOBBY && s_stage == ST_LOBBY &&
           u->envAction.action != EnvAction::ACTION_NETPLAY && s_lanSession != 0;
}

// every frame (the lobby and a mission): the table learns whether the player can be asked now (closed: every waiting
// and granted request goes); a new or answered request rebuilds the lobby's rows. Logs count, never a name or address
void LanAskFrame(NC_STACK_ypaworld *yw)
{
    const bool open = LanAskEligible(yw);
    s_askOpen = open;
    LanAsk::Request first;
    bool any = false;
    uint32_t changes = 0;
    size_t waiting = 0;
    LanAsk::Table::Counts c;
    {
        std::lock_guard<std::mutex> lock(s_askLock);
        s_lanAsk.Open(open, s_lanSession, SDL_GetTicks());
        any = s_lanAsk.First(&first);
        changes = s_lanAsk.Changes();
        waiting = s_lanAsk.Pending();
        c = s_lanAsk.Count();
    }
    if ( changes == s_askSeen )
        return;
    s_askSeen = changes;
    static uint32_t loggedAt = 0;
    const uint32_t now = SDL_GetTicks();
    if ( (any ? first.id : 0) != s_askShown || now - loggedAt >= 5000 )
    {
        loggedAt = now;
        Log(fmt::sprintf("home network requests: %d waiting; so far %u asked, %u let in, %u seated, %u refused, %u unanswered, "
                         "%u closed with the lobby, %u turned away (private %u, name %u, same computer %u, too soon %u, too "
                         "many %u)", (int)waiting, (unsigned)c.asked, (unsigned)c.letIn, (unsigned)c.admitted, (unsigned)c.refused,
                         (unsigned)c.timedOut, (unsigned)c.closed,
                         (unsigned)(c.privateRefused + c.badName + c.ambiguous + c.otherName + c.perSource + c.quiet + c.full + c.budget),
                         (unsigned)c.privateRefused, (unsigned)(c.badName + c.ambiguous + c.otherName), (unsigned)c.perSource,
                         (unsigned)c.quiet, (unsigned)(c.full + c.budget)));
    }
    if ( s_open && s_mode == MODE_LOBBY )
        Rebuild(yw);   // (the request on top, the names waiting behind it; a new first request takes the choice: LanAskBuilt)
}

// the host lobby's rows for the oldest waiting request (every lobby page, on top): its line, REFUSE, LET IN, and a row
// naming the requests waiting behind it (blank when none). reclaim: the blank row just pushed above gives its place
void LanPushAsk(bool reclaim = false)
{
    s_askShown = 0;
    s_askAt = -1;
    if ( s_role != ROLE_HOST || VrUi() || !s_askOpen )
        return;
    LanAsk::Request r;
    std::vector<std::string> behind;
    {
        std::lock_guard<std::mutex> lock(s_askLock);
        if ( !s_lanAsk.First(&r) )
            return;
        s_lanAsk.Show(r.id, SDL_GetTicks());   // (its 30 s start now that the player sees it)
        behind = s_lanAsk.Behind();
    }
    s_askRowsNet = kAskRows;
    if ( reclaim && !s_rows.empty() && s_rows.back().kind == ROW_BLANK && s_rows.back().left.empty() )
    {
        s_rows.pop_back();
        s_askRowsNet--;
    }
    s_askShown = r.id;
    s_askAt = (int)s_rows.size();
    // (the joiner's own text, a valid callsign (the table takes no other): a value, never part of a format)
    PushRow(ROW_INFO, LanFind::Fill(Adv(Locale::ADV_LF_ASK), {r.name}));
    PushRow(ROW_LANASK_OUT, Adv(Locale::ADV_LF_ASK_OUT));
    s_rows.back().level = (int)r.id;
    PushRow(ROW_LANASK_IN, Adv(Locale::ADV_LF_ASK_IN));
    s_rows.back().level = (int)r.id;
    if ( behind.empty() )
        s_rows.push_back(Row());
    else
    {
        std::string names;
        for ( const std::string &n : behind )
            names += (names.empty() ? "" : ", ") + n;
        PushRow(ROW_INFO, LanFind::Fill(Adv(Locale::ADV_LF_ASK_ALSO), {names}));
        s_rows.back().dim = true;
    }
}

// the rows of the request shown (-1: none)
int LanAskRow(RowKind kind)
{
    if ( !s_askShown )
        return -1;
    for ( size_t i = 0; i < s_rows.size(); i++ )
        if ( s_rows[i].kind == kind && (uint32_t)s_rows[i].level == s_askShown )
            return (int)i;
    return -1;
}

int VisitRow(RowKind kind)
{
    if ( !s_visits.empty() )
        for ( size_t i = 0; i < s_rows.size(); ++i )
            if ( s_rows[i].kind == kind && s_rows[i].level == s_visits.front().id ) return (int)i;
    return -1;
}

// the end of every BuildRows (also the direct ones after a router or diagnostics result): a request shown for the first
// time takes the choice (REFUSE) and the fresh-press barrier at once, before anything else chooses a row; a LET IN the
// player did not choose is never left chosen (src/lan_ask.h Focus)
void LanAskBuilt()
{
    bool commit = false;
    const int row = s_askFocus.AfterBuild(s_askShown, LanAskRow(ROW_LANASK_OUT), LanAskRow(ROW_LANASK_IN), s_list.selectedEntry, &commit);
    if ( commit )
    {
        s_fresh.Changed(s_pageFrame);   // (a key pressed before the rows changed does nothing on them)
        s_askCommits++;
        if ( s_askShown )
        {
            CoopChat::Unfocus();   // (typing in the chat line ends: the keys go to the request's rows now)
            Log("home network request: shown, REFUSE chosen");
        }
    }
    if ( row >= 0 )
        SelectRow(row);

    const int refuse = VisitRow(ROW_RETURN_NO);
    const uint32_t shown = refuse >= 0 ? s_visits.front().id : 0;
    const int visit = s_visitFocus.AfterBuild(shown, refuse, VisitRow(ROW_RETURN_YES), s_list.selectedEntry, &commit);
    if ( commit )
    {
        s_fresh.Changed(s_pageFrame);
        ++s_askCommits;
        if ( shown )
        {
            CoopChat::Unfocus();
            s_visitChanged = SDL_GetTicks();
            Log("return link request: shown, REFUSE chosen");
        }
    }
    if ( visit >= 0 ) SelectRow(visit);
}

// the player moved the choice (keys, the pointer): LET IN chosen this way may be pressed
void LanPlayerChose()
{
    s_askFocus.PlayerChose(s_list.selectedEntry, LanAskRow(ROW_LANASK_IN));
    s_visitFocus.PlayerChose(s_list.selectedEntry, VisitRow(ROW_RETURN_YES));
}

// the step strip leaves the choice alone while it is on a request's rows
bool LanAskHolds()
{
    const int sel = s_list.selectedEntry;
    return s_askShown && sel >= 0 && sel < (int)s_rows.size() && (s_rows[sel].kind == ROW_LANASK_OUT || s_rows[sel].kind == ROW_LANASK_IN);
}

// the key-cap beside the strip's row (ActRowCue) while a request's question shows: on the chosen answer (REFUSE or LET IN,
// what Enter or A does now), else none; never on another row such as "Copy the invite again". True: a question shows
// (*row: the answer's row, or -1)
bool LanAskCue(int *row)
{
    const bool shown = s_askShown && LanAskRow(ROW_LANASK_OUT) >= 0;   // (the question is on this page's rows)
    *row = LanAsk::CueRow(shown, LanAskHolds(), s_list.selectedEntry, *row);
    return shown;
}

// Activate on REFUSE / LET IN (arrows do nothing). byClick: a click that went down and came up on this very row
// (PointerRows: its RowId holds the answer as its kind and the request as its level)
void LanAskAnswer(NC_STACK_ypaworld *yw, const Row &r, int dir, bool byClick)
{
    const bool letIn = r.kind == ROW_LANASK_IN;
    const uint32_t id = (uint32_t)r.level;
    if ( dir != 0 )
        return;
    if ( letIn && !byClick && !s_askFocus.KeyMayLetIn(id) )
    {
        Log("home network request: LET IN was not chosen by the player: nothing done");
        SelectRow(LanAskRow(ROW_LANASK_OUT));
        return;
    }
    bool done;
    {
        std::lock_guard<std::mutex> lock(s_askLock);
        done = s_lanAsk.Decide(id, letIn, SDL_GetTicks());
    }
    Log(done ? (letIn ? "home network request: let in by the host's player" : "home network request: refused by the host's player")
             : "home network request: answered too late (it had been refused already)");
    Rebuild(yw);
}

// the guest's status line while the host's player is being asked
void LanAskingLine(NC_STACK_ypaworld *yw, std::string *line)
{
    static bool said = false;
    const bool asking = s_mode == MODE_JOIN && yw->_netDriver->JoinAsking();
    if ( asking && !said )
        Log("join: the host's player is asked to let this computer in");
    said = asking;
    if ( asking )
        *line = Adv(Locale::ADV_LF_ASKING);
}

// the join's log line names a game from the list as such, not by its address (src/join_target.h LogText for the rest)
std::string LanLogTarget(const std::string &host, const std::string &other)
{
    (void)host;
    return LanBoxFrom() == BOX_LIST ? std::string("a game from the home network's list") : other;
}

// ---- the guest's rejoin after a mission (M4; the rejoin itself: src/coop_page.cpp, its non-blocking tries and Stop)
// a join got in (JoinDone): a join the player started records whether it came from the list; a rejoin keeps that
void LanJoined()
{
    s_lanKeyless = false;
    s_lanKeyNeeded = false;
    if ( s_rejoin )
        return;
    s_lanJoined = LanBoxFrom() == BOX_LIST ? s_lanPicked : LanFind::Listing();
}

// before each automatic try: a list join's rejoin goes only to that very game, and only once it can be joined (its
// host back in the lobby); *line: what this round's look found (the rejoin's last event)
LanFind::Gate LanRejoinGate(NC_STACK_ypaworld *yw, std::string *line)
{
    (void)yw;
    if ( !s_lanJoined.session )
        return LanFind::G_TRY;
    const uint32_t now = SDL_GetTicks();
    LanFind::Gate g = s_lan.Running() ? LanFind::RejoinGate(s_lan.List(), s_lanJoined, now, s_lan.Compat()) : LanFind::G_UNSEEN;
    const LanFind::Game *game = LanFind::SameListing(s_lan.List(), s_lanJoined, now);
    if ( g == LanFind::G_TRY && !(game && s_lan.StillHome(game->ip, game->port)) )
        g = LanFind::G_UNSEEN;   // (no longer on this computer's home network)
    if ( g == LanFind::G_HOLD && game && LanWhyNot(*game, line) )
        ;   // (its row's reason: in a mission, full, another version)
    else if ( g != LanFind::G_TRY )
        *line = Adv(Locale::ADV_LF_LOOKING);
    static int said = -1;
    if ( (int)g != said )
        Log(std::string("rejoin: the game joined from the list ") +
            (g == LanFind::G_TRY ? "is listed and can be joined: a try" : g == LanFind::G_HOLD ? "is listed but cannot be joined now: no try"
             : g == LanFind::G_UNSEEN ? "is not seen on the home network now: no try" : "is replaced by another game at its address"));
    said = (int)g;
    return g;
}

// another game answers from the listed game's address (a new session or callsign): the rejoin ends, nothing is joined by
// itself; the box is emptied and the player chooses again from the list
void LanRejoinReplaced(NC_STACK_ypaworld *yw)
{
    Log("rejoin: ended: another game answers from the address of the game joined from the list (nothing joined)");
    s_lanJoined = LanFind::Listing();
    ToJoinPage(yw, "the listed game was replaced at its address", Adv(Locale::ADV_LF_RETRY_GONE), std::string(), true, false);
    s_address.clear();
    InviteSource(FROM_TYPED);
    s_lanPicked = LanFind::Listing();
    SetMessage(Adv(Locale::ADV_LF_RETRY_GONE), true);
    Rebuild(yw);
    LanChooseAgain("the listed game was replaced");
}

// a rejoin's try refused without the key (the host takes no request now: still finishing the mission, its lobby's page
// not up, or the option Off): not a final refusal. The automatic tries end (each would only be refused again) and the
// join page says so in plain words, with Connect chosen for the player's own retry once the host is back in the lobby. A
// plain denial (the host's player said no) stays final (DefiniteRefusal). True: handled
bool LanRejoinNotYet(NC_STACK_ypaworld *yw)
{
    if ( !s_rejoin || !s_lanKeyless || yw->_netDriver->LastRefusal() != NetJoin::REFUSE_SECRET )
        return false;
    s_lanKeyless = false;
    Log(fmt::sprintf("rejoin: try %d refused without the key: the host takes no request yet; not final, the join page "
                     "offers Connect", s_rejoinTries + 1));
    const std::string head = Adv(Locale::ADV_LF_RJ_NOT_YET), advice = Adv(Locale::ADV_LF_RJ_NOT_YET_DO);
    ToJoinPage(yw, "a rejoin without the key before the host takes requests", head, advice, false, false);
    SetMessage(head, true, advice);   // (shown as a refused join is: what happened, then what to do)
    return true;
}

// the join page after a rejoin (Stop, the tries ended, not yet): a list join's address is the list's again, so Connect
// goes only to that very game, still listed (LanStillListed); never by itself to whatever answers there now
void LanBackToJoin()
{
    if ( !s_lanJoined.session || s_joinCode )
        return;
    const std::string listed = InviteCode::IPv4Text(s_lanJoined.ip) +
                               (s_lanJoined.port != NetPort() ? fmt::sprintf(":%d", (int)s_lanJoined.port) : std::string());
    if ( s_address != listed )
        return;
    s_inviteFrom = FROM_LIST;   // (as InviteSource(FROM_LIST) does, keeping the page's host-ended line)
    s_inviteName = s_lanJoined.callsign;
    s_invitePasted = false;
    s_lanPicked = s_lanJoined;
}

// the rejoin's rows: a try under way that waits for the host's player says so (Stop still ends it)
void LanRejoinLine(NC_STACK_ypaworld *yw, std::string *line)
{
    s_lanRjAsking = s_rejoin && s_rjInFlight && yw->_netDriver->JoinAsking();
    if ( s_lanRjAsking )
        *line = Adv(Locale::ADV_LF_ASKING);
}

// each frame of a try under way: true when the rows must say something else now (asked, or no longer)
bool LanRejoinAskChanged(NC_STACK_ypaworld *yw)
{
    const bool asking = s_rejoin && s_rjInFlight && yw->_netDriver->JoinAsking();
    if ( asking == s_lanRjAsking )
        return false;
    if ( asking )
        Log("rejoin: the host's player is asked to let this computer in again (Stop ends the try)");
    return true;
}

static_assert(LanFind::kSeatsMax == NetSeats::kSeats, "the home network's answers carry the game's seats");

#ifdef UA_TEST_HOOKS
// Key scripts: row=langame@<CALLSIGN> chooses that host's row (the list keeps the order games answered in, which a
// script cannot know). -2: not such a name; -1: no row for that callsign.
int LanTestRow(const std::string &name)
{
    static const std::string kPrefix = "langame@";
    if ( name.compare(0, kPrefix.size(), kPrefix) != 0 )
        return -2;
    for ( size_t i = 0; i < s_rows.size(); i++ )
        if ( s_rows[i].kind == ROW_LANGAME && s_rows[i].left == name.substr(kPrefix.size()) )
            return (int)i;
    return -1;
}
#endif
