// 2026-12-06: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the campaign
// folders of the Metropolis Dawn campaigns switched in a running game (the assigns, the start script, world.ini and
// the levels, as a start with "-env <folder>" sets them) without a new connection. src/coop_manifest.h says what is
// taken and what is done differently.
#include "coop_manifest_net.h"
#include "coop_save_net.h"

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstring>
#include <list>

#include "coop_control.h"
#include "coop_difficulty_game.h"
#include "coop_flow.h"
#include "coop_flow_net.h"
#include "coop_page.h"
#include "station_flight_game.h"
#include "station_turn_game.h"
#include "env.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "log.h"
#include "net_fingerprint.h"
#include "net_seats.h"
#include "net_shared.h"
#include "utils.h"
#include "yw_net.h"
#include "windp.h"
#include "yw.h"
#include "yw_internal.h"

void yw_setInitScriptLoc(NC_STACK_ypaworld *yw);   // src/yw.cpp
void sb_0x4e75e8__sub1(NC_STACK_ypaworld *yw, int mode);   // src/yw.cpp: the menu screen's map pictures for a mode
namespace World
{
bool ParseAssignFile(const std::string &file);     // src/yw.cpp
}

namespace CoopManifestNet
{
namespace
{
using namespace CoopManifest;

bool s_registered = false;
int s_start = -2;                      // the campaign this game started with (-2: not known yet)
int s_campaign = -2;                   // the campaign of the live state
uint32_t s_rulesCache = 0;
int s_lastSwitch = 0;                  // what the last failed switch left: 0 nothing touched, 1 undone, 2 the undo failed             // the rules digest of the folders mounted now (0: not known; every mount forgets it)

// ---- the host ----
Manifest s_cur;                        // the current manifest (s_cur.id = 0: none built yet)
std::vector<uint8_t> s_curBytes;
uint32_t s_nextId = 0;
struct SeatOut
{
    uint64_t conn = 0;
    uint32_t generation = 0;
    uint32_t sentId = 0;               // the manifest last sent to it
    uint32_t sentPieces = 0;           // ... in this many pieces
    uint32_t sentWall = 0;
    uint32_t heldLevel = 0, heldCheck = 0;   // the data check its HELD of the current manifest carried
    SeatView view;
    uint32_t sitRevSent = 0;           // the sit-out seats' revision last sent to it
    uint32_t sitWall = 0;              // ... when
    bool sitTold = false;              // it was told of a seat sitting out (it is told again while that may be shown)
};
SeatOut s_out[NetSeats::kSeats];
uint32_t s_built = 0, s_opens = 0, s_parts = 0;
uint8_t s_sitMask = 0;                 // the seats that sit out the current manifest (bit = seat), as last told
uint32_t s_sitId = 0;                  // ... that manifest
uint32_t s_sitGen[NetSeats::kSeats] = {0};   // ... and those seats' generations (0 for a seat not in the mask)
uint32_t s_sitRev = 0;                 // its revision (new on every change; keeps counting across sessions)
uint32_t s_sitChanged = 0;             // wall ms of the last change

// ---- a guest ----
Stage s_stage;
int s_verdict = MR_OK;                 // the held manifest against this computer's campaign data
uint32_t s_ackedHeld = 0;              // the manifest this guest last said it holds
uint8_t s_guestSitMask = 0;            // the seats the host says sit out its campaign (CK_MANIFEST_SITOUT)
uint32_t s_guestSitRev = 0;            // ... its revision (0: none taken this session)
uint32_t s_guestSitId = 0;             // ... the manifest it is about
uint32_t s_guestSitGen[NetSeats::kSeats] = {0};   // ... and the seats' generations it is about
bool s_crcWaiting = false;             // its data check was asked for before it held the host's campaign

uint32_t Now() { return SDL_GetTicks(); }

void Log(const std::string &s)
{
    printf("[MANIFEST] %s\n", s.c_str());
    fflush(stdout);
    ypa_log_out("[MANIFEST] %s\n", s.c_str());
}

bool ReadBytes(const std::string &path, std::string *out)
{
    out->clear();
    FSMgr::FileHandle *f = uaOpenFileAlloc(path, "rb");
    if ( !f )
        return false;
    char buf[4096];
    size_t got;
    while ( (got = f->read(buf, sizeof(buf))) > 0 && out->size() < (1u << 20) )
        out->append(buf, got);
    delete f;
    return true;
}

// the session's difficulty in a manifest line (test builds only: a release build's lines are as before)
std::string DiffNote(const Manifest &m)
{
#ifdef UA_TEST_HOOKS
    return fmt::sprintf("difficulty %s, scaling %s, station %s, turning %s, ", CoopDifficulty::Name(m.options.level),
                        m.options.Scaling() ? "on" : "off", StationFlight::Name(m.station), StationTurn::Name(m.turning));
#else
    (void)m;
    return std::string();
#endif
}

// the first "%s" of a localized line filled (any other '%' kept)
std::string Fill1(const std::string &t, const std::string &a)
{
    const size_t at = t.find("%s");
    return at == std::string::npos ? t : t.substr(0, at) + a + t.substr(at + 2);
}

// "1, 3" (the seats of a mask); "none"
std::string MaskText(uint8_t mask)
{
    std::string t;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        if ( mask & (1u << s) )
            t += fmt::sprintf("%s%d", t.empty() ? "" : ", ", s);
    return t.empty() ? std::string("none") : t;
}

uint32_t Fnv(uint32_t h, const std::string &s)
{
    for ( unsigned char c : s )
        h = (h ^ c) * 16777619u;
    return h;
}

void KnowStart()
{
    if ( s_start != -2 )
        return;
    // no "-env" folder: the game reads its settings from "env" (the Resistance's); a trailing separator is no part of it
    std::string env = Common::Env.GetPrefix("env");
    while ( !env.empty() && (env.back() == '/' || env.back() == '\\' || env.back() == ':') )
        env.pop_back();
    // "./Ghor_env", "game/Ghor_env": the folder's own name
    const size_t sep = env.find_last_of("/\\");
    if ( sep != std::string::npos )
        env = env.substr(sep + 1);
    s_start = CampaignOfEnv(env.empty() ? std::string("env") : env);
    s_campaign = s_start;
    if ( g_netShared.Active() )   // (asked outside a shared session too, by the profile-write guard: no line there)
        Log(fmt::sprintf("this game started with the settings folder \"%s\": campaign %s", env.empty() ? "env" : env,
                         ValidCampaign(s_start) ? Info(s_start).env : "of its own (no chain)"));
}

// ---- the transfer ----
void SendManifest(NC_STACK_ypaworld *yw, int seat, SeatOut &o)
{
    Open op;
    op.id = s_cur.id;
    op.total = (uint32_t)s_curBytes.size();
    op.sum = Sum(s_curBytes.data(), s_curBytes.size());
    op.campaign = s_cur.campaign;
    op.pieces = (uint8_t)((s_curBytes.size() + kPiece - 1) / kPiece);
    op.selRev = g_netShared.selectionRev;
    uint8_t ob[kOpenBytes];
    EncodeOpen(op, ob);
    if ( !CoopControl::SendToSeat(yw, seat, CK_MANIFEST_OPEN, ob, sizeof(ob), true) )
        return;
    s_opens++;
    uint8_t pb[kPartHead + kPiece];
    for ( uint8_t i = 0; i < op.pieces; i++ )
    {
        const size_t at = (size_t)i * kPiece, n = std::min<size_t>(kPiece, s_curBytes.size() - at);
        PutU32(pb, op.id);
        PutU16(pb + 4, i);
        PutU16(pb + 6, (uint16_t)n);
        memcpy(pb + kPartHead, s_curBytes.data() + at, n);
        if ( CoopControl::SendToSeat(yw, seat, CK_MANIFEST_PART, pb, (uint16_t)(kPartHead + n), true) )
            s_parts++;
    }
    o.sentPieces = op.pieces;
    if ( o.sentId != op.id )
        Log(fmt::sprintf("host: manifest %u (%u bytes, %d pieces) to %s (seat %d)", op.id, op.total, (int)op.pieces,
                         g_netShared.table.slots[seat].name, seat));
    o.sentId = op.id;
    o.sentWall = Now();
}

void SendAck(NC_STACK_ypaworld *yw, uint32_t id, uint8_t status, uint8_t reason)
{
    Ack a;
    a.id = id;
    a.status = status;
    a.reason = reason;
    a.held = s_stage.held;
    if ( status == ST_HELD && yw->_GameShell )
    {
        // the data check of the lobby's mission this computer just made in the manifest's campaign: the host takes it
        // with the HELD (a check sent earlier, from the last campaign, may still be on its way)
        a.level = (uint32_t)std::max<int32_t>(0, (int32_t)yw->_GameShell->netLevelID);
        a.check = yw->_GameShell->netCRC;
    }
    uint8_t b[kAckBytes];
    EncodeAck(a, b);
    CoopControl::SendToHost(yw, CK_MANIFEST_ACK, b, sizeof(b), true);
    yw->_netDriver->FlushBroadcastBuffer();
}

bool OnOpen(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() )
        return false;
    Open o;
    if ( !DecodeOpen(in.msg.payload, in.msg.payloadBytes, &o) )
    {
        Log("guest: a manifest announcement that does not fit was dropped");
        return false;
    }
    const int st = s_stage.OnOpen(o);
    if ( st == STEP_OPENED )
        Log(fmt::sprintf("guest: manifest %u announced (campaign %d, %u bytes, %d pieces): READY waits until it is here and checked",
                         o.id, (int)o.campaign, o.total, (int)o.pieces));
    else if ( st == STEP_STALE )
    {
        Log(fmt::sprintf("guest: manifest %u is older than the newest one told of (%u): nothing changes", o.id, s_stage.newest));
        if ( s_stage.Current() && o.id == s_stage.have.id )
            SendAck(in.yw, o.id, s_verdict == MR_OK ? ST_HELD : (s_verdict == MR_CAMPAIGN ? ST_MISSING : ST_REFUSED), (uint8_t)s_verdict);
    }
    else if ( st == STEP_REPEAT && s_stage.Current() && s_stage.have.id == o.id )
    {
#ifdef UA_TEST_HOOKS
        Log(fmt::sprintf("guest: manifest %u again: it is the one held, nothing changes", o.id));
#endif
        // the host did not hear the answer: say it again (held only once this computer is in that campaign)
        if ( s_verdict != MR_OK )
            SendAck(in.yw, o.id, s_verdict == MR_CAMPAIGN ? ST_MISSING : ST_REFUSED, (uint8_t)s_verdict);
        else if ( s_ackedHeld == o.id )
            SendAck(in.yw, o.id, ST_HELD, MR_OK);
    }
    return true;
}

bool OnPart(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.msg.payloadBytes <= kPartHead )
        return false;
    const uint8_t *p = in.msg.payload;
    const uint32_t id = GetU32(p);
    const uint16_t idx = GetU16(p + 4), n = GetU16(p + 6);
    if ( (size_t)n + kPartHead != in.msg.payloadBytes )
        return false;
    const int st = s_stage.OnPart(id, idx, p + kPartHead, n);
    if ( st == STEP_FAILED && s_stage.transfer )
        Log(fmt::sprintf("guest: manifest %u broke in the transfer (%s): received again when the host sends it again", id,
                         RefusalName(s_stage.reason)));
    else if ( st == STEP_FAILED )
    {
        Log(fmt::sprintf("guest: manifest %u refused whole: %s (the campaign state held stays %u)", id, RefusalName(s_stage.reason),
                         s_stage.have.id));
        SendAck(in.yw, id, ST_REFUSED, s_stage.reason);
    }
    else if ( st == STEP_COMPLETE )
    {
        bool installed[CAMP_COUNT];
        uint32_t content[CAMP_COUNT];
        for ( int c = 0; c < CAMP_COUNT; c++ )
        {
            installed[c] = Installed(c);
            content[c] = ContentId(c);
        }
        const Manifest &m = s_stage.have;
        s_verdict = CheckLocal(m, installed, content);
        int won = 0, open = 0;
        for ( uint8_t s : m.levels )
        {
            won += s == 3;
            open += s == 2;
        }
        Log(fmt::sprintf("guest: manifest %u held: campaign %s (identity %08x, here %08x%s), open campaigns %d, %s"
                         "%d levels won, %d open, %d vehicles, %d weapons, %d buildings, %d carried units, station %d/%d, beam %d: %s",
                         m.id, CampaignName(m.campaign), m.content, content[m.campaign], installed[m.campaign] ? "" : ", not installed",
                         (int)m.unlocked, DiffNote(m), won, open,
                         (int)m.vehicles.size(), (int)m.weapons.size(), (int)m.buildings.size(),
                         (int)m.buddies.size(), m.maxRoboEnergy, m.maxReloadConst, m.beamEnergy,
                         s_verdict == MR_OK ? (m.campaign == Campaign() ? "playable here" : "playable here after the switch")
                                            : RefusalName(s_verdict)));
        if ( s_verdict != MR_OK )
            SendAck(in.yw, m.id, s_verdict == MR_CAMPAIGN ? ST_MISSING : ST_REFUSED, (uint8_t)s_verdict);
        else if ( m.campaign == Campaign() )
            GuestSwitched(in.yw);
        // (another campaign: the page switches this computer's folders in its next lobby frame, then says held)
    }
    return true;
}

bool OnAck(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    Ack a;
    if ( !DecodeAck(in.msg.payload, in.msg.payloadBytes, &a) )
        return false;
    SeatOut &o = s_out[in.seat];
    if ( a.id != o.sentId || o.conn != in.conn || o.generation != in.binding.generation )
    {
        Log(fmt::sprintf("host: an acknowledgement of manifest %u from seat %d that was not sent to it now: nothing changes", a.id, in.seat));
        return true;
    }
    if ( a.status == ST_HELD && !HeldValid(a, o.sentId, o.sentPieces) )
    {
        Log(fmt::sprintf("host: a HELD of manifest %u from seat %d without every piece of it (%08x) or with a reason: not counted",
                         a.id, in.seat, a.held));
        return true;
    }
    const SeatView before = o.view;
    NoteAck(&o.view, a);
    if ( a.status == ST_HELD && a.id == s_cur.id )
    {
        o.heldLevel = a.level;
        o.heldCheck = a.check;
        UserData *gs = in.yw->_GameShell;
        if ( a.check && gs && gs->netCRC && (int)a.level == gs->netLevelID && a.check == gs->netCRC )
        {
            // its data check, made in this campaign, matches: confirmed (a late check from before cannot undo it)
            NetShared::Session::DataCheck &dc = g_netShared.dataByConnection[in.conn];
            dc.level = (int)a.level;
            dc.checksum = a.check;
        }
    }
    const std::string name = g_netShared.table.slots[in.seat].name;
    if ( a.status == ST_HELD && o.view.heldId != before.heldId )
    {
        Log(fmt::sprintf("host: %s (seat %d) holds manifest %u%s", name, in.seat, a.id, a.id == s_cur.id ? " (current)" : ""));
        if ( a.id == s_cur.id )
            CoopPage::SeatHoldsNow(in.seat);
    }
    else if ( (a.status == ST_MISSING || a.status == ST_REFUSED) && o.view.missingId != before.missingId )
    {
        Log(fmt::sprintf("host: %s (seat %d) cannot play manifest %u: %s; it sits out (told why), the others may go on", name,
                         in.seat, a.id, a.status == ST_MISSING ? "the campaign is not installed there" : RefusalName(a.reason)));
        if ( a.id == s_cur.id && g_netShared.table.slots[in.seat].state == NetSeats::JOINING )
        {
            // still joining: it cannot be admitted to this campaign; released now, told why (not after the joining limit)
            CoopFlowNet::ReleaseSeat(in.yw, in.seat, CoopFlow::REL_JOIN_NO_CAMPAIGN);
            return true;
        }
        if ( a.id == s_cur.id )
            CoopPage::Note(Fill1(Locale::Text::Advanced(a.reason == MR_CAMPAIGN ? Locale::ADV_MAN_SITS_OUT : Locale::ADV_MAN_SITS_OUT_FILES),
                                 name), false);
    }
    else if ( a.status == ST_REFUSED && a.id != s_cur.id )
        Log(fmt::sprintf("host: %s (seat %d) refused an older manifest %u: nothing to do", name, in.seat, a.id));
    return true;
}

// the seats that sit out (CK_MANIFEST_SITOUT): u32 manifest id, u32 revision (nonzero), u8 seat mask (bits 1..3),
// u8[3] 0, u32 generation of seats 1..3 (0 for a seat not in the mask)
void SendSitOut(NC_STACK_ypaworld *yw, int seat, SeatOut &o)
{
    uint8_t b[kSitOutBytes] = {0};
    PutU32(b, s_sitId);
    PutU32(b + 4, s_sitRev);
    b[8] = s_sitMask;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        PutU32(b + 12 + 4 * (s - 1), s_sitGen[s]);
    if ( CoopControl::SendToSeat(yw, seat, CK_MANIFEST_SITOUT, b, sizeof(b), true) )
    {
        o.sitRevSent = s_sitRev;
        o.sitWall = Now();
        if ( s_sitMask )
            o.sitTold = true;
    }
}

bool OnSitOut(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() )
        return false;
    const uint8_t *p = in.msg.payload;
    const uint32_t id = GetU32(p);
    const uint32_t rev = GetU32(p + 4);
    const uint8_t mask = p[8];
    if ( !rev || (mask & ~kSitOutSeats) || p[9] || p[10] || p[11] || (mask && !id) )
        return false;
    uint32_t gen[NetSeats::kSeats] = {0};
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        gen[s] = GetU32(p + 12 + 4 * (s - 1));
        if ( ((mask >> s) & 1) != (gen[s] != 0) )
            return false;   // a seat in the mask names its player; a seat not in it names nobody
    }
    // the same one again (a repeat) or an older one (late on the way) changes nothing
    if ( s_guestSitRev && (rev == s_guestSitRev || (int32_t)(rev - s_guestSitRev) < 0) )
        return true;
    if ( mask != s_guestSitMask || !s_guestSitRev )
        Log(fmt::sprintf("guest: the host says seat(s) %s sit out its campaign (manifest %u, revision %u)", MaskText(mask), id, rev));
    s_guestSitRev = rev;
    s_guestSitMask = mask;
    s_guestSitId = id;
    for ( int s = 0; s < NetSeats::kSeats; s++ )
        s_guestSitGen[s] = gen[s];
    return true;
}

void RegisterOne(uint8_t kind, uint16_t minP, uint16_t maxP, uint8_t phases, uint8_t dir, const char *name,
                 CoopControl::Handler h, bool liveness = true)
{
    NetMsgCheck::ControlKind k;
    k.kind = kind;
    k.version = 1;
    k.minPayload = minP;
    k.maxPayload = maxP;
    k.phases = phases;
    k.direction = dir;
    k.missionBound = false;
    k.reliable = true;
    k.liveness = liveness;
    k.name = name;
    if ( !CoopControl::Register(k, h) )
        Log(fmt::sprintf("the control kind %d (%s) could not be registered", (int)kind, name));
}

} // namespace

void RegisterKinds()
{
    if ( s_registered )
        return;
    s_registered = true;
    CoopControl::Registry();
    // a seat being checked (joining) gets the host's campaign first: its data check is for that campaign
    const uint8_t toGuest = NetMsgCheck::PB_LOBBY | NetMsgCheck::PB_JOINING | NetMsgCheck::PB_MISSION | NetMsgCheck::PB_LOADING;
    RegisterOne(CK_MANIFEST_OPEN, kOpenBytes, kOpenBytes, toGuest, NetMsgCheck::DIR_HOST_TO_GUEST, "MANIFEST_OPEN", OnOpen);
    RegisterOne(CK_MANIFEST_PART, kPartHead + 1, kPartHead + kPiece, toGuest, NetMsgCheck::DIR_HOST_TO_GUEST, "MANIFEST_PART", OnPart);
    RegisterOne(CK_MANIFEST_ACK, kAckBytes, kAckBytes, toGuest, NetMsgCheck::DIR_GUEST_TO_HOST, "MANIFEST_ACK", OnAck);
    RegisterOne(CK_MANIFEST_SITOUT, kSitOutBytes, kSitOutBytes, NetMsgCheck::PB_ANY, NetMsgCheck::DIR_HOST_TO_GUEST,
                "MANIFEST_SITOUT", OnSitOut, false);   // display only: no liveness credit for the host
}

void Reset()
{
    s_cur = Manifest();
    s_curBytes.clear();
    for ( SeatOut &o : s_out )
        o = SeatOut();
    s_built = s_opens = s_parts = 0;
    s_stage.Reset();
    s_verdict = MR_OK;
    s_ackedHeld = 0;
    s_crcWaiting = false;
    s_sitMask = 0;
    s_sitId = 0;
    s_sitChanged = 0;
    s_guestSitMask = 0;
    s_guestSitRev = 0;
    s_guestSitId = 0;
    for ( int s = 0; s < NetSeats::kSeats; s++ )
        s_sitGen[s] = s_guestSitGen[s] = 0;
    // (s_nextId and s_sitRev keep counting: a guest that stays connected through a new host session still sees newer ids)
}

// ---- campaign folders ----
int StartCampaign()
{
    KnowStart();
    return s_start;
}

int Campaign()
{
    KnowStart();
    return s_campaign;
}

bool Foreign()
{
    KnowStart();
    return s_campaign != s_start;
}

namespace
{
// A campaign's identity (ContentId) reads three to five files. The host's mission check asks for it every frame while a
// guest is not ready, and each file a folder does not have (most installs: the settings folder's world.ini, levels.def
// and startup.def) wrote a failed-open line to the log every frame: about 64 MB in two hours in the lobby. What was
// read is kept for five seconds. Reloading the world forgets it at once.
ContentCache s_contentKept[CAMP_COUNT];
ContentCache s_modContent;
void ForgetContent()
{
    for ( ContentCache &k : s_contentKept )
        k.valid = false;
    s_modContent.valid = false;
}

// What campaign c needs before this computer may change to it, read from its own folders as a start with them reads
// them (src/yw.cpp Init): its assign.txt (optional for the Resistance, whose built-in assigns are the defaults; required
// for the others), world.ini (the settings folder's, else the data folder's), the start script named by startup.def
// (default data:scripts/startup.scr) and levels.def (optional). `why` says what is missing.
struct Needs
{
    bool ok = false;
    std::string assign, world, levels, data, save, script, why;
};
Needs Read(int c)
{
    Needs n;
    if ( !ValidCampaign(c) )
    {
        n.why = "no such campaign";
        return n;
    }
    const bool haveAssign = ReadBytes(fmt::sprintf("%s/assign.txt", Info(c).env), &n.assign);
    if ( !haveAssign && c != CAMP_RESISTANCE )
    {
        n.why = fmt::sprintf("%s/assign.txt", Info(c).env);
        return n;
    }
    n.data = AssignOf(n.assign, "data", "data");
    n.save = AssignOf(n.assign, "save", "save");
    if ( !ReadBytes(fmt::sprintf("%s/world.ini", Info(c).env), &n.world) && !ReadBytes(fmt::sprintf("%s/world.ini", n.data), &n.world) )
    {
        n.why = "world.ini";
        return n;
    }
    ReadBytes(fmt::sprintf("%s/levels.def", Info(c).env), &n.levels);
    // the start script: startup.def's first line, "data:..." / "script:..." / "scripts:..." in that campaign's data folder
    std::string def;
    const std::string path = StartScript(ReadBytes(fmt::sprintf("%s/startup.def", Info(c).env), &def) ? def : std::string());
    const std::string file = ScriptFile(path, n.data);
    std::string bytes;
    if ( file.empty() || !ReadBytes(file, &bytes) || bytes.empty() )
    {
        n.why = file.empty() ? path : file;
        return n;
    }
    n.script = bytes;
    n.ok = true;
    return n;
}

// this computer's folders as they are (every prefix, the campaign) and the last state a switch left
struct Folders
{
    bool valid = false;
    std::list<Common::TKVPair> env;
    int campaign = -2;
};
Folders s_startFolders;   // the folders this game started with (taken before the first switch away)
Folders s_beforeSwitch;   // the folders before the last switch (UndoSwitch)

Folders Take()
{
    Folders f;
    f.valid = true;
    f.env = Common::Env.Pairs();
    f.campaign = s_campaign;
    return f;
}

// world.ini, the levels, the menu pictures of the screen shown and the texts from the folders the prefixes name now; the
// video mode and the resolution settings stay this computer's (world.ini's "shell_default_res" / "game_default_res"
// would set them: a Metropolis Dawn world.ini to 640x480)
bool ReloadWorld(NC_STACK_ypaworld *yw)
{
    s_rulesCache = 0;
    ForgetContent();
    const Common::Point shellRes = yw->_shellDefaultRes, gameRes = yw->_gameDefaultRes;
    const auto gfxMode = yw->_gfxMode;
    const auto shellGfx = yw->_shellGfxMode;
    const bool oneGameRes = yw->_oneGameRes;
    yw_setInitScriptLoc(yw);
    yw->_globalMapRegions.UnloadImages();
    yw->_globalMapRegions = TMapRegionsNet();
    const bool ok = yw->InitMapRegionsNet();
    if ( yw->_GameShell && yw->_GameShell->HasInited )
        sb_0x4e75e8__sub1(yw, yw->_GameShell->EnvMode);
    yw->_shellDefaultRes = shellRes;
    yw->_gameDefaultRes = gameRes;
    yw->_gfxMode = gfxMode;
    yw->_shellGfxMode = shellGfx;
    yw->_oneGameRes = oneGameRes;
    if ( yw->_GameShell && yw->_GameShell->default_lang_dll )
        yw->ypaworld_func166(*yw->_GameShell->default_lang_dll);
    yw->_levelInfo.Buddies.clear();
    return ok;
}

bool Restore(NC_STACK_ypaworld *yw, const Folders &f, const char *why)
{
    if ( !f.valid )
        return false;
    Common::Env.SetPairs(f.env);
    const bool ok = ReloadWorld(yw);
    s_campaign = f.campaign;
    Log(fmt::sprintf("this computer's folders put back (%s): campaign %s, world.ini %s", why,
                     ValidCampaign(f.campaign) ? Info(f.campaign).env : "of its own", ok ? "read" : "NOT read"));
    return ok;
}
} // namespace

namespace
{
uint32_t ContentIdRead(int c)
{
    const Needs n = Read(c);
    if ( !n.ok )
        return 0;
    // the campaign's own settings and its start script (the missions themselves are compared by each mission's check)
    uint32_t h = Fnv(2166136261u, Info(c).env);
    h = Fnv(Fnv(h, "assign"), EffectiveAssigns(n.assign));
    h = Fnv(Fnv(h, "world"), Normalized(n.world));
    h = Fnv(Fnv(h, "levels"), Normalized(n.levels));
    h = Fnv(Fnv(h, "script"), Normalized(n.script));
    static uint32_t logged[CAMP_COUNT] = {0};
    if ( logged[c] != h )
    {
        logged[c] = h;
        Log(fmt::sprintf("campaign %s's settings: assign.txt %d bytes (assigns %08x), world.ini %d bytes (%08x), levels.def %d bytes, start script "
                         "%d bytes: identity %08x", Info(c).env, (int)n.assign.size(), Fnv(2166136261u, EffectiveAssigns(n.assign)),
                         (int)n.world.size(), Fnv(2166136261u, Normalized(n.world)), (int)n.levels.size(), (int)n.script.size(), h ? h : 1));
    }
    return h ? h : 1;
}
} // namespace

uint32_t ContentId(int c)
{
    if ( !ValidCampaign(c) )
        return ContentIdRead(c);
    return s_contentKept[c].Get(SDL_GetTicks(), Info(c).env, [c]() { return ContentIdRead(c); });
}

bool Installed(int c)
{
    return ContentId(c) != 0;
}

const char *CampaignName(int c)
{
    static std::string n[CAMP_COUNT];
    if ( !ValidCampaign(c) )
        return "?";
    n[c] = Locale::Text::Advanced(Locale::ADV_MAN_RESISTANCE + c);
    return n[c].c_str();
}

bool SwitchFolders(NC_STACK_ypaworld *yw, int c)
{
    KnowStart();
    const Needs n = Read(c);
    if ( !n.ok )
    {
        Log(fmt::sprintf("campaign %s cannot be taken here: %s is missing (nothing changed)", ValidCampaign(c) ? Info(c).env : "?",
                         n.why));
        return false;
    }
    s_lastSwitch = 0;
    s_beforeSwitch = Take();
    if ( !s_startFolders.valid && s_campaign == s_start )
        s_startFolders = s_beforeSwitch;
    Common::Env.SetPrefix("env", Info(c).env);
    // the assigns as a start of the game sets them, then the campaign's own (src/yw.cpp Init)
    Common::Env.SetPrefix("rsrc", "mc2res");
    Common::Env.SetPrefix("data", "Data");
    Common::Env.SetPrefix("save", "Save");
    Common::Env.SetPrefix("help", "Help");
    Common::Env.SetPrefix("mov", "Data:mov");
    Common::Env.SetPrefix("levels", "Levels");
    Common::Env.SetPrefix("mbpix", "levels:mbpix");
    Common::Env.SetPrefix("locale", "locale");
    Common::Env.SetPrefix("scripts", "data:scripts");
    if ( !n.assign.empty() && !World::ParseAssignFile("env:assign.txt") )
        Log(fmt::sprintf("%s: assign.txt could not be read", Info(c).env));
    bool ok = ReloadWorld(yw);
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_SWITCH_FAIL=world: the new campaign's world counts as not read (after the old one was let go)
    if ( const char *f = getenv("UA_TEST_SWITCH_FAIL") )
        if ( !strcmp(f, "world") )
        {
            ok = false;
            Log("test aid: the new campaign's world counts as not read");
        }
#endif
    const int was = s_campaign;
    if ( !ok )
    {
        s_lastSwitch = Restore(yw, s_beforeSwitch, "the new campaign's world.ini could not be read") ? 1 : 2;
        return false;
    }
    s_campaign = c;
    int levels = 0;
    for ( const TMapRegionInfo &r : yw->_globalMapRegions.MapRegions )
        levels += !r.MapDirectory.empty();
    Log(fmt::sprintf("this computer's folders: %s -> %s (assigns, start script %s, world.ini read, %d levels)", ValidCampaign(was) ? Info(was).env : "?",
                     Info(c).env, yw->_initScriptFilePath, levels));
    return true;
}

bool UndoSwitch(NC_STACK_ypaworld *yw)
{
    return Restore(yw, s_beforeSwitch, "the switch did not complete");
}

int LastSwitchLeft()
{
    return s_lastSwitch;
}

bool RestoreStartFolders(NC_STACK_ypaworld *yw)
{
    KnowStart();
    s_lastSwitch = 0;
    if ( s_campaign == s_start || !s_startFolders.valid )
        return true;
    s_beforeSwitch = Take();   // (a switch home that cannot complete is undone like any other)
    const bool ok = Restore(yw, s_startFolders, "back to this game's own campaign");
    if ( !ok )
        s_lastSwitch = 2;
    return ok;
}

std::string SaveFolder(int c)
{
    return ValidCampaign(c) ? Read(c).save : std::string();
}

bool ProfileText(int c, const std::string &user, std::string *text)
{
    text->clear();
    if ( !ValidCampaign(c) || user.empty() )
        return false;
    // the save folder that campaign's assign.txt names (where a game started with it writes the profile)
    const std::string save = SaveFolder(c);
    return !save.empty() && ReadBytes(fmt::sprintf("%s/%s/user.txt", save, user), text) && !text->empty();
}

// the finale's status in a profile text: "begin_levelstatus <n>" ... "status = 3"
static bool FinaleWon(const std::string &text, int finale)
{
    const std::string key = fmt::sprintf("begin_levelstatus %d", finale);
    size_t at = 0;
    while ( (at = text.find(key, at)) != std::string::npos )
    {
        const size_t after = at + key.size();
        if ( after < text.size() && (text[after] == '\n' || text[after] == '\r' || text[after] == ' ' || text[after] == '\t') )
        {
            const size_t end = text.find("end", after);
            const std::string body = text.substr(after, end == std::string::npos ? std::string::npos : end - after);
            const size_t s = body.find("status");
            if ( s != std::string::npos )
            {
                const size_t eq = body.find('=', s);
                if ( eq != std::string::npos )
                    return atoi(body.c_str() + eq + 1) == 3;
            }
            return false;
        }
        at = after;
    }
    return false;
}

uint8_t OpenCampaigns(NC_STACK_ypaworld *yw, const std::string &user)
{
    bool installed[CAMP_COUNT], won[CAMP_COUNT];
    for ( int c = 0; c < CAMP_COUNT; c++ )
    {
        installed[c] = Installed(c);
        won[c] = false;
        if ( !installed[c] || Info(c).finale == 0 )
            continue;
        if ( c == Campaign() )
        {
            const int f = Info(c).finale;
            won[c] = f < (int)yw->_globalMapRegions.MapRegions.size() &&
                     yw->_globalMapRegions.MapRegions[f].Status == TMapRegionInfo::STATUS_COMPLETED;
        }
        else
        {
            std::string t;
            won[c] = ProfileText(c, user, &t) && FinaleWon(t, Info(c).finale);
        }
    }
    KnowStart();
    return SessionOpen(0, Unlocked(installed, won), Campaign(), s_start, ValidCampaign(s_start) && installed[s_start]);
}

// ---- the host ----
// The rules this computer's game runs the current campaign with: world.ini's game values as they were read (whatever
// file they came from) and the start script with every file it includes, through the live assigns
uint32_t RulesDigest(NC_STACK_ypaworld *yw)
{
    if ( s_rulesCache )
        return s_rulesCache;
    uint32_t h = 2166136261u;
    auto mix = [&h](uint32_t v) {
        for ( int i = 0; i < 4; i++ )
            h = (h ^ ((v >> (8 * i)) & 0xff)) * 16777619u;
    };
    uint32_t impulse;
    memcpy(&impulse, &yw->_maxImpulse, 4);
    mix(impulse);
    mix(yw->_defaultUnitLimit);
    mix(yw->_defaultUnitLimitType);
    mix(yw->_defaultUnitLimitArg);
    mix((uint32_t)yw->_beamEnergyStart);
    mix((uint32_t)yw->_beamEnergyAdd);
    mix(yw->_allowMultiBuildWorld ? 1 : 0);
    mix(yw->_worldHiddenFractions);
    mix(yw->_fixWeaponRadius ? 1 : 0);
    mix((uint32_t)yw->_stoudsonWaveVehicleId);
    mix((uint32_t)yw->_stoudsonCenterVehicleId);
    bool complete = true;
    mix(NetFingerprint::Compute(yw->_initScriptFilePath, std::vector<std::string>(),
                                [](const std::string &n, std::string *c) { return ReadBytes(n, c); }, &complete));
    mix(complete ? 1 : 0);
    s_rulesCache = h ? h : 1;
    return s_rulesCache;
}

static Manifest Build(NC_STACK_ypaworld *yw, uint8_t unlocked)
{
    Manifest m;
    m.campaign = (uint8_t)(ValidCampaign(Campaign()) ? Campaign() : CAMP_RESISTANCE);
    m.unlocked = (uint8_t)(unlocked | (1 << m.campaign));
    m.content = ValidCampaign(Campaign()) ? ContentId(Campaign()) : 0;
    if ( !m.content )
        m.content = DataIdentity();
    m.rules = RulesDigest(yw);
    m.options = CoopDifficultyGame::HostOptions();   // the session's difficulty and player scaling
    m.station = StationFlightGame::HostMode();       // the Host Station's movement
    m.turning = StationTurnGame::HostMode();         // ... and its turning
    m.resume = CoopSaveNet::HostOffer();             // the saved game the next start resumes (none: a fresh start)
    m.maxRoboEnergy = yw->_maxRoboEnergy;
    m.maxReloadConst = yw->_maxReloadConst;
    m.beamEnergy = yw->_beamEnergyCapacity;
    for ( int i = 0; i < 8; i++ )
        m.contact[i] = yw->_levelInfo.JodieFoster[i] ? 1 : 0;
    const auto &regs = yw->_globalMapRegions.MapRegions;
    size_t n = std::min<size_t>(regs.size(), (size_t)kMaxLevels);
    while ( n > 0 && regs[n - 1].Status == TMapRegionInfo::STATUS_NONE )
        n--;
    for ( size_t i = 0; i < n; i++ )
        m.levels.push_back((uint8_t)std::max(0, std::min(4, (int)regs[i].Status)));
    for ( size_t i = 0; i < yw->_vhclProtos.size() && i < (size_t)kMaxVehicles; i++ )
    {
        const World::TVhclProto &p = yw->_vhclProtos[i];
        if ( p.model_id == BACT_TYPES_NOPE )
            continue;
        Vehicle v;
        v.id = (uint16_t)i;
        v.mask = (uint8_t)(p.disable_enable_bitmask & 0xfe);
        v.hidden = p.hidden;
        v.shield = p.shield;
        v.energy = p.energy;
        v.numWeapons = p.num_weapons;
        v.weapon = p.weapon;
        v.radar = p.radar;
        v.fx = p.fire_x;
        v.fy = p.fire_y;
        v.fz = p.fire_z;
        v.unhideRadar = p.unhideRadar;
        m.vehicles.push_back(v);
    }
    for ( size_t i = 0; i < yw->_weaponProtos.size() && i < (size_t)kMaxWeapons; i++ )
    {
        const World::TWeapProto &p = yw->_weaponProtos[i];
        if ( !p.unitID )
            continue;
        Weapon w;
        w.id = (uint16_t)i;
        w.mask = (uint8_t)(p.enable_mask & 0xfe);
        w.shotTime = p.shot_time;
        w.shotTimeUser = p.shot_time_user;
        w.energy = p.energy;
        m.weapons.push_back(w);
    }
    for ( size_t i = 0; i < yw->_buildProtos.size() && i < (size_t)kMaxBuildings; i++ )
    {
        const World::TBuildingProto &p = yw->_buildProtos[i];
        if ( !p.TypeIcon )
            continue;
        Building d;
        d.id = (uint16_t)i;
        d.mask = (uint8_t)(p.EnableMask & 0xfe);
        m.buildings.push_back(d);
    }
    for ( const TMapBuddy &b : yw->_levelInfo.Buddies )
    {
        if ( (int)m.buddies.size() >= kMaxBuddies )
            break;
        Buddy d;
        d.commandId = b.CommandID;
        d.type = b.Type;
        d.energy = b.Energy;
        m.buddies.push_back(d);
    }
    return m;
}

bool HostFrame(NC_STACK_ypaworld *yw, bool sound, uint8_t unlocked)
{
    if ( !g_netShared.Host() || !yw->_netDriver )
        return false;
    bool changed = false;
    if ( sound )
    {
        Manifest m = Build(yw, unlocked);
        m.id = s_cur.id;
        if ( !s_cur.id || !(m == s_cur) )
        {
            m.id = ++s_nextId ? s_nextId : ++s_nextId;
            std::vector<uint8_t> bytes;
            Manifest check;
            if ( Encode(m, &bytes) && Decode(bytes.data(), bytes.size(), &check) == MR_OK )
            {
                s_cur = m;
                s_curBytes = bytes;
                s_built++;
                changed = true;
                int won = 0, open = 0;
                for ( uint8_t s : m.levels )
                {
                    won += s == 3;
                    open += s == 2;
                }
                Log(fmt::sprintf("host: manifest %u: campaign %s (identity %08x, open campaigns %d), %s%d levels won, "
                                 "%d open, %d vehicles, %d weapons, %d buildings, %d carried units, station %d/%d, beam %d; %d bytes, sum %08x",
                                 m.id, CampaignName(m.campaign), m.content, (int)m.unlocked, DiffNote(m), won, open, (int)m.vehicles.size(),
                                 (int)m.weapons.size(), (int)m.buildings.size(), (int)m.buddies.size(), m.maxRoboEnergy,
                                 m.maxReloadConst, m.beamEnergy, (int)bytes.size(), Sum(bytes.data(), bytes.size())));
            }
            else
            {
                // the last one no longer describes the host's state: nobody holds a current one (no READY, no start)
                s_cur = Manifest();
                s_curBytes.clear();
                changed = true;
                Log("host: the campaign state does not make a valid manifest: none is sent (guests cannot say READY)");
            }
        }
    }
    const uint32_t now = Now();
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[s];
        SeatOut &o = s_out[s];
        if ( !sl.conn || sl.state == NetSeats::FREE || sl.state == NetSeats::LEAVING )
        {
            o = SeatOut();
            continue;
        }
        if ( o.conn != sl.conn || o.generation != sl.generation )
        {
            o = SeatOut();   // a new player in that seat: nothing of the last one's acknowledgements counts
            o.conn = sl.conn;
            o.generation = sl.generation;
        }
        if ( !s_cur.id || !sl.seatAcked || SeatHolds(s) || SeatSitsOut(s) )
            continue;
        // a seat being checked, in the lobby, or joining a running mission (provisional): the host's campaign is part of
        // its join; seats playing the mission already hold the manifest it was started with
        const bool wants = sl.state == NetSeats::JOINING || sl.state == NetSeats::LOBBY || sl.provisional;
        if ( wants && (o.sentId != s_cur.id || now - o.sentWall >= kResendMs) )
            SendManifest(yw, s, o);
    }
    // the seats that sit out, to every guest (the lobby's rows and the enemy forces' player count), bound to the manifest
    // and the seats' generations (a guest shows a bit only while both still match): at once on a change and to a new
    // player, again every kSitOutRepeatMs while a seat sits out, to a player once told of one, and for a while after a
    // change
    uint8_t mask = 0;
    uint32_t gen[NetSeats::kSeats] = {0};
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        if ( SeatSitsOut(s) )
        {
            mask |= (uint8_t)(1u << s);
            gen[s] = g_netShared.table.slots[s].generation;
        }
    const uint32_t sitId = mask ? s_cur.id : 0;
    bool sameGen = true;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
        sameGen = sameGen && gen[s] == s_sitGen[s];
    if ( mask != s_sitMask || sitId != s_sitId || !sameGen || !s_sitRev )
    {
        if ( mask != s_sitMask )
            Log(fmt::sprintf("host: seat(s) %s sit out the campaign", MaskText(mask)));
        s_sitMask = mask;
        s_sitId = sitId;
        for ( int s = 0; s < NetSeats::kSeats; s++ )
            s_sitGen[s] = gen[s];
        if ( !++s_sitRev )
            ++s_sitRev;
        s_sitChanged = now;
    }
    const bool recent = s_sitMask != 0 || now - s_sitChanged < 3 * kSitOutRepeatMs;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[s];
        SeatOut &o = s_out[s];
        if ( !sl.conn || !sl.seatAcked || sl.state == NetSeats::FREE || sl.state == NetSeats::LEAVING || o.conn != sl.conn )
            continue;
        // a change, or a new player while a seat sits out (a player told nothing yet shows nobody sitting out)
        const bool due = o.sitRevSent != s_sitRev ? (o.sitRevSent != 0 || s_sitMask != 0)
                                                   : ((recent || o.sitTold) && now - o.sitWall >= kSitOutRepeatMs);
        if ( due )
            SendSitOut(yw, s, o);
    }
    return changed;
}

uint32_t HostCurrent()
{
    return s_cur.id;
}

CoopDifficulty::Options HostCurrentOptions()
{
    return s_cur.options;
}

uint8_t HostCurrentStation()
{
    return s_cur.station;
}

uint8_t HostCurrentTurning()
{
    return s_cur.turning;
}

CoopSave::Offer HostCurrentOffer()
{
    return s_cur.resume;
}

uint32_t RulesNow(NC_STACK_ypaworld *yw)
{
    return RulesDigest(yw);
}

uint32_t ContentNow()
{
    const uint32_t c = ValidCampaign(Campaign()) ? ContentId(Campaign()) : 0;
    return c ? c : DataIdentity();
}

#ifdef UA_TEST_HOOKS
int TestResendPlaying(NC_STACK_ypaworld *yw)
{
    int n = 0;
    if ( !g_netShared.Host() || !s_cur.id )
        return 0;
    for ( int s = 1; s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[s];
        if ( sl.conn && sl.Counted() && sl.state == NetSeats::MISSION )
        {
            SendManifest(yw, s, s_out[s]);
            n++;
        }
    }
    return n;
}
#endif

bool SeatHolds(int seat)
{
    return NetSeats::GuestSeat(seat) && CoopManifest::SeatHolds(s_out[seat].view, s_cur.id) &&
           s_out[seat].conn == g_netShared.table.slots[seat].conn && s_out[seat].generation == g_netShared.table.slots[seat].generation;
}

bool SeatSitsOut(int seat, int *reason)
{
    if ( !NetSeats::GuestSeat(seat) || s_out[seat].conn != g_netShared.table.slots[seat].conn ||
         s_out[seat].generation != g_netShared.table.slots[seat].generation )
        return false;
    if ( reason )
        *reason = s_out[seat].view.reason;
    return CoopManifest::SeatSitsOut(s_out[seat].view, s_cur.id);
}

bool SitsOutShown(int seat)
{
    if ( !NetSeats::GuestSeat(seat) )
        return false;
    if ( g_netShared.Host() )
        return SeatSitsOut(seat);
    if ( !g_netShared.Guest() )
        return false;
    if ( seat == NetSeats::SeatOfWire(g_netShared.mySeat) )
        return GuestMissing() != 0;
    // as the host told (an older host tells nothing), and only while it is about the manifest held here and the player
    // now in that seat (a late notice about another campaign or the seat's last player shows nothing)
    return (s_guestSitMask & (1u << seat)) != 0 && s_guestSitId == GuestHeldId() && s_stage.Current() &&
           g_netShared.table.slots[seat].generation == s_guestSitGen[seat] &&
           g_netShared.table.slots[seat].state != NetSeats::FREE && g_netShared.table.slots[seat].state != NetSeats::LEAVING;
}

bool SeatHeldCheck(int seat, int level, uint32_t check)
{
    return NetSeats::GuestSeat(seat) && CheckNotJudged(SeatHolds(seat), s_out[seat].heldLevel, s_out[seat].heldCheck, (uint32_t)level, check) &&
           SeatHolds(seat);
}

std::string HostCounts()
{
    return fmt::sprintf("%u built, %u announced, %u pieces", s_built, s_opens, s_parts);
}

// ---- a guest ----
bool GuestCurrent()
{
    return s_stage.Current() && s_verdict == MR_OK && s_stage.have.campaign == Campaign() && s_ackedHeld == s_stage.have.id;
}

int GuestWantsCampaign()
{
    if ( !s_stage.Current() || s_verdict != MR_OK || s_stage.have.campaign == Campaign() )
        return -1;
    return s_stage.have.campaign;
}

int GuestMissing()
{
    return s_stage.Current() && s_verdict != MR_OK ? s_verdict : 0;
}

uint32_t GuestHeldId()
{
    return s_stage.have.id;
}

bool GuestNewerAnnounced()
{
    return s_stage.newest != 0 && s_stage.newest != s_stage.have.id;
}

const Manifest &GuestHeld()
{
    return s_stage.have;
}

// Every record of the manifest against this computer's own tables of its campaign: each vehicle, weapon and building
// it names is defined here, each carried unit is of a vehicle defined here, each level state belongs to a level this
// campaign has. False (with what is missing): it is refused whole, never applied in part.
static bool FitsTables(NC_STACK_ypaworld *yw, const Manifest &m, std::string *why)
{
    for ( const Vehicle &v : m.vehicles )
        if ( v.id >= yw->_vhclProtos.size() || yw->_vhclProtos[v.id].model_id == BACT_TYPES_NOPE )
        {
            *why = fmt::sprintf("vehicle %d", (int)v.id);
            return false;
        }
    for ( const Weapon &w : m.weapons )
        if ( w.id >= yw->_weaponProtos.size() || !yw->_weaponProtos[w.id].unitID )
        {
            *why = fmt::sprintf("weapon %d", (int)w.id);
            return false;
        }
    for ( const Building &d : m.buildings )
        if ( d.id >= yw->_buildProtos.size() || !yw->_buildProtos[d.id].TypeIcon )
        {
            *why = fmt::sprintf("building %d", (int)d.id);
            return false;
        }
    for ( const Buddy &b : m.buddies )
        if ( b.type < 0 || (size_t)b.type >= yw->_vhclProtos.size() || yw->_vhclProtos[b.type].model_id == BACT_TYPES_NOPE )
        {
            *why = fmt::sprintf("carried unit of vehicle %d", (int)b.type);
            return false;
        }
    const auto &regs = yw->_globalMapRegions.MapRegions;
    for ( size_t i = 0; i < m.levels.size(); i++ )
        if ( m.levels[i] != TMapRegionInfo::STATUS_NONE && (i >= regs.size() || regs[i].Status == TMapRegionInfo::STATUS_NONE) )
        {
            *why = fmt::sprintf("level %d", (int)i);
            return false;
        }
    return true;
}

void GuestSwitched(NC_STACK_ypaworld *yw)
{
    if ( !s_stage.Current() || s_verdict != MR_OK || s_stage.have.campaign != Campaign() )
        return;
    std::string why;
    const uint32_t rules = RulesDigest(yw);
    if ( rules != s_stage.have.rules )
    {
        // the same settings files, other rules in what they read (an included file, another start script): other files
        s_verdict = MR_IDENTITY;
        SendAck(yw, s_stage.have.id, ST_REFUSED, MR_IDENTITY);
        Log(fmt::sprintf("guest: manifest %u: the campaign's rules here (%08x) are not the host's (%08x): refused whole", s_stage.have.id,
                         rules, s_stage.have.rules));
        return;
    }
    if ( !FitsTables(yw, s_stage.have, &why) )
    {
        // the same settings, other definitions: this computer cannot play the host's state (told why, sits out)
        s_verdict = MR_IDENTITY;
        SendAck(yw, s_stage.have.id, ST_REFUSED, MR_IDENTITY);
        Log(fmt::sprintf("guest: manifest %u names %s, which this computer's campaign %s does not have: refused whole", s_stage.have.id,
                         why, CampaignName(Campaign())));
        return;
    }
    s_ackedHeld = s_stage.have.id;
    // the data check of the lobby's mission in this campaign first, then HELD carrying it
    TakeCrcWaiting();
    yw_NetSharedRecheck(yw);
    SendAck(yw, s_stage.have.id, ST_HELD, MR_OK);
    Log(fmt::sprintf("guest: manifest %u held in campaign %s: said to the host", s_stage.have.id, CampaignName(Campaign())));
}

void GuestCannotSwitch(NC_STACK_ypaworld *yw)
{
    if ( !s_stage.Current() || s_verdict != MR_OK )
        return;
    s_verdict = MR_CAMPAIGN;
    SendAck(yw, s_stage.have.id, ST_MISSING, MR_CAMPAIGN);
    Log(fmt::sprintf("guest: campaign %s of manifest %u could not be taken here: said to the host", CampaignName(s_stage.have.campaign),
                     s_stage.have.id));
}

// the manifest this guest said it holds, in its campaign (the one the host checked at GO; a newer one announced since
// does not change the mission that starts)
static bool Acknowledged()
{
    return s_stage.have.id && s_ackedHeld == s_stage.have.id && s_verdict == MR_OK && s_stage.have.campaign == Campaign();
}

void GuestApplyForMission(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Guest() || !Acknowledged() )
    {
        Log("guest: the mission starts without a held manifest: this computer's own campaign state is used");
        return;
    }
    const Manifest &m = s_stage.have;
    int veh = 0, wpn = 0, bld = 0, lack = 0;
    for ( const Vehicle &v : m.vehicles )
    {
        if ( v.id >= yw->_vhclProtos.size() || yw->_vhclProtos[v.id].model_id == BACT_TYPES_NOPE )
        {
            lack++;
            continue;
        }
        World::TVhclProto &p = yw->_vhclProtos[v.id];
        p.disable_enable_bitmask = v.mask;
        p.hidden = v.hidden;
        p.shield = v.shield;
        p.energy = v.energy;
        p.num_weapons = v.numWeapons;
        p.weapon = v.weapon;
        p.radar = v.radar;
        p.fire_x = v.fx;
        p.fire_y = v.fy;
        p.fire_z = v.fz;
        p.unhideRadar = v.unhideRadar;
        veh++;
    }
    for ( const Weapon &w : m.weapons )
    {
        if ( w.id >= yw->_weaponProtos.size() || !yw->_weaponProtos[w.id].unitID )
        {
            lack++;
            continue;
        }
        World::TWeapProto &p = yw->_weaponProtos[w.id];
        p.enable_mask = w.mask;
        p.shot_time = w.shotTime;
        p.shot_time_user = w.shotTimeUser;
        p.energy = w.energy;
        wpn++;
    }
    for ( const Building &d : m.buildings )
    {
        if ( d.id >= yw->_buildProtos.size() || !yw->_buildProtos[d.id].TypeIcon )
        {
            lack++;
            continue;
        }
        yw->_buildProtos[d.id].EnableMask = d.mask;
        bld++;
    }
    auto &regs = yw->_globalMapRegions.MapRegions;
    for ( size_t i = 0; i < m.levels.size() && i < regs.size(); i++ )
        regs[i].Status = m.levels[i];
    yw->_maxRoboEnergy = m.maxRoboEnergy;
    yw->_maxReloadConst = m.maxReloadConst;
    yw->_beamEnergyCapacity = m.beamEnergy;
    for ( int i = 0; i < 8; i++ )
        yw->_levelInfo.JodieFoster[i] = m.contact[i];
    Log(fmt::sprintf("guest: mission %d starts with the host's manifest %u: %d vehicles, %d weapons, %d buildings, %d level states, "
                     "%d carried units, station %d/%d, beam %d%s", yw->_GameShell->netLevelID, m.id, veh, wpn, bld, (int)m.levels.size(),
                     (int)m.buddies.size(), m.maxRoboEnergy, m.maxReloadConst, m.beamEnergy,
                     lack ? fmt::sprintf(" (%d records name a definition this computer lacks: left out)", lack).c_str() : ""));
}

std::vector<TMapBuddy> GuestBuddies()
{
    std::vector<TMapBuddy> out;
    if ( !Acknowledged() )
        return out;
    for ( const Buddy &b : s_stage.have.buddies )
        out.push_back(TMapBuddy(b.commandId, b.type, b.energy));
    return out;
}

std::string GuestCompare(NC_STACK_ypaworld *yw)
{
    if ( !s_stage.have.id )
        return "no manifest";
    Manifest live = Build(yw, s_stage.have.unlocked);
    live.id = s_stage.have.id;
    live.content = s_stage.have.content;
    live.buddies = s_stage.have.buddies;   // (carried units are the mission's, not the tables')
    const Manifest &h = s_stage.have;
    int vdiff = 0, wdiff = 0, bdiff = 0;
    for ( const Vehicle &v : h.vehicles )
    {
        bool same = false;
        for ( const Vehicle &x : live.vehicles )
            same = same || x == v;
        vdiff += !same;
    }
    for ( const Weapon &w : h.weapons )
    {
        bool same = false;
        for ( const Weapon &x : live.weapons )
            same = same || x == w;
        wdiff += !same;
    }
    for ( const Building &d : h.buildings )
    {
        bool same = false;
        for ( const Building &x : live.buildings )
            same = same || x == d;
        bdiff += !same;
    }
    return fmt::sprintf("vehicles differing %d, weapons %d, buildings %d, station %s, beam %s", vdiff, wdiff, bdiff,
                        (live.maxRoboEnergy == h.maxRoboEnergy && live.maxReloadConst == h.maxReloadConst) ? "same" : "differs",
                        live.beamEnergy == h.beamEnergy ? "same" : "differs");
}

bool GuestDataCheckWaits()
{
    if ( !g_netShared.Guest() || GuestCurrent() )
        return false;
    if ( !s_crcWaiting )
        Log("guest: the data check waits for the host's campaign state");
    s_crcWaiting = true;
    return true;
}

bool TakeCrcWaiting()
{
    const bool w = s_crcWaiting;
    s_crcWaiting = false;
    return w;
}

std::string TablesDigest(NC_STACK_ypaworld *yw)
{
    Manifest m = Build(yw, 1);
    m.id = 1;
    m.content = 1;
    m.unlocked = 1;
    m.campaign = 0;
    m.levels.clear();   // (the guest's map table is its own outside the mission)
    m.buddies.clear();
    // the session's settings (difficulty, station movement, the saved game offered) are not tables, and a guest builds
    // them from its own state, not the host's: left out like the fields above
    m.options = CoopDifficulty::Options();
    m.station = StationFlight::TELEPORTS;
    m.turning = StationTurn::OFF;
    m.resume = CoopSave::Offer();
    std::vector<uint8_t> b;
    Encode(m, &b);
    return fmt::sprintf("%08x (%d vehicles, %d weapons, %d buildings, station %d/%d, beam %d, carried units %d)", Sum(b.data(), b.size()),
                        (int)m.vehicles.size(), (int)m.weapons.size(), (int)m.buildings.size(), m.maxRoboEnergy, m.maxReloadConst,
                        m.beamEnergy, (int)yw->_levelInfo.Buddies.size());
}

uint32_t DataIdentity()
{
    const int c = Campaign();
    if ( ValidCampaign(c) )
        return ContentId(c) * 31u + (uint32_t)c;
    // another settings folder (a modification's): its own settings
    return s_modContent.Get(SDL_GetTicks(), Common::Env.GetPrefix("env"), []() {
        uint32_t h = 2166136261u;
        for ( const char *f : {"env:assign.txt", "env:world.ini", "env:levels.def"} )
        {
            std::string bytes;
            ReadBytes(f, &bytes);
            h = Fnv(Fnv(h, f), bytes);
        }
        return h ? h : 1;
    });
}

std::string StartProfileFile(const std::string &profile, const std::string &name)
{
    const std::string rel = fmt::sprintf("save:%s/%s", profile, name);
    if ( !s_startFolders.valid )
        return Common::Env.ApplyPrefix(rel);   // never switched away: the live folders are this game's own
    // resolved with the folders this game started with, then the live ones put back exactly
    const std::list<Common::TKVPair> live = Common::Env.Pairs();
    Common::Env.SetPairs(s_startFolders.env);
    const std::string path = Common::Env.ApplyPrefix(rel);
    Common::Env.SetPairs(live);
    return path;
}
} // namespace CoopManifestNet
