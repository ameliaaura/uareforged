// The local co-op diagnostics (src/coop_diag.h): the session's event ring and the file the player writes by hand.
#include "coop_diag.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include <ctime>
#include <thread>

#include "includes.h"
#include "coop_chat.h"
#include "coop_combat.h"
#include "coop_control.h"
#include "coop_flow_net.h"
#include "coop_manifest_net.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "net_join.h"
#include "net_shared.h"
#include "pad_remap.h"
#include "winp.h"
#include "utils.h"
#include "env.h"
#include "system/fsmgr.h"
#include "version.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"

#ifndef UA_BUILD_ID
#define UA_BUILD_ID "dev"
#endif

namespace CoopDiag
{
namespace
{
bool s_active = false;
uint32_t s_t0 = 0;
Ring s_ring;
std::atomic<int> s_job(0);        // 0 none, 1 writing, 2 written, 3 failed (set by the worker; taken by TakeResult)
std::thread s_worker;             // the writer (joined before the next one starts and at shutdown)
std::string s_jobWhere;           // where the job writes ("env/<name>"), set on the frame before it starts
uint32_t s_jobFrozen = 0;         // the frozen report the job writes (its serial), 0 = a live report
uint32_t s_frozenSerial = 0;      // the frozen report kept now (0 = none)
uint32_t s_busyAt = 0;            // wall ms a request was turned away while a write was under way (shown a moment)
std::string s_frozen;             // the finished mission's report (bounded by Format's cap)
bool s_frozenExported = false;
bool s_missionSeen = false;       // a mission ran in this session (its report is frozen at the session's end too)
std::string s_debriefLine;
int s_debriefState = -1;          // what s_debriefLine says (made again only when it changes)
uint32_t s_padHeld = 0;
uint64_t s_frameSum = 0;
uint32_t s_frames = 0, s_frameMax = 0;
bool s_held = false;

uint32_t Since() { return SDL_GetTicks() - s_t0; }

const char *Platform()
{
#if defined(__ANDROID__)
    return "Android";
#elif defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#else
    return "Linux";
#endif
}

void Gather(NC_STACK_ypaworld *yw, CoopDiag::Facts *f)
{
    f->version = Common::PortVersion;
    f->build = UA_BUILD_ID;
    f->capability = NetJoin::kSharedCap;
    f->platform = Platform();
    f->role = g_netShared.Host() ? 1 : g_netShared.Guest() ? 2 : 0;
    f->mySeat = g_netShared.Host() ? NetSeats::kHostSeat : NetSeats::SeatOfWire(g_netShared.mySeat);
    const uint32_t now = SDL_GetTicks();
    const CoopControl::Traffic &sent = CoopControl::Sent();
    for ( int s = 0; s < kSeats && s < NetSeats::kSeats; s++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[s];
        SeatFacts &x = f->seat[s];
        x.state = sl.state == NetSeats::FREE ? 0 : sl.state == NetSeats::JOINING ? 1 : sl.state == NetSeats::LEAVING ? 3 : 2;
        x.me = s == f->mySeat;
        x.host = s == NetSeats::kHostSeat;
        x.provisional = sl.provisional;
        x.rttMs = CoopControl::RoundTrip(s);
        x.heardAgoMs = sl.lastHeardWall ? now - sl.lastHeardWall : 0;
        if ( g_netShared.Host() && NetSeats::GuestSeat(s) && sl.state != NetSeats::FREE )
            x.dataCheck = sl.dataOk ? 1 : 0;
        x.bytesTo = sent.bytesTo[s];
        x.messagesTo = sent.messagesTo[s];
    }
    f->level = yw ? yw->_levelInfo.LevelID : 0;
    f->campaign = CoopManifestNet::Campaign();
    f->manifest = g_netShared.Host() ? CoopManifestNet::HostCurrent() : CoopManifestNet::GuestHeldId();
    f->dataIdentity = CoopManifestNet::DataIdentity();
    f->selection = g_netShared.selectionRev;
    f->inMission = yw && yw->_isNetGameStarted && CoopFlowNet::InSharedMission();
    f->missionMs = f->inMission ? (uint32_t)yw->_timeStamp : 0;
    f->paused = CoopFlowNet::Held();
    bool fixed = false;
    f->ff = (uint8_t)CoopCombat::Shown(&fixed);
    f->ffFixed = fixed;
    f->ffSpared = CoopCombat::Spared();
    f->ffPlayerHits = CoopCombat::PlayerHits();
    const CoopChat::Counters &c = CoopChat::Counts();
    f->chatSent = c.sent;
    f->chatLines = c.lines;
    f->chatHeld = c.held;
    f->chatRepeats = c.repeats;
    f->chatScrollback = c.scrollback;
    f->frameMsAvg = s_frames ? (uint32_t)(s_frameSum / s_frames) : 0;
    f->frameMsMax = s_frameMax;
    f->sessionMs = Since();
}
} // namespace

void Event(uint16_t code, int32_t a, int32_t b)
{
    if ( !s_active )
        return;
    if ( code == EV_MISSION_START )
    {
        s_missionSeen = true;
        s_frameSum = 0;
        s_frames = s_frameMax = 0;
    }
    s_ring.Add(Since(), code, a, b);
}

void SessionStart(bool host)
{
    // a new session: the report of an earlier one is not kept
    s_frozen.clear();
    s_frozenExported = false;
    s_missionSeen = false;
    s_debriefState = -1;
    s_ring.Clear();
    s_active = true;
    s_t0 = SDL_GetTicks();
    s_frameSum = 0;
    s_frames = s_frameMax = 0;
    s_held = false;
    Event(EV_SESSION, host ? 1 : 2, 0);
}

void SessionEnd()
{
    // nothing of the session stays in memory but the finished mission's report (a disconnect's screen offers it)
    if ( s_active && s_missionSeen && s_frozen.empty() )
        FreezeMission(nullptr);
    s_active = false;
    s_ring.Clear();
    s_frameSum = 0;
    s_frames = s_frameMax = 0;
}

void Frame(uint32_t ms, bool held)
{
    if ( !s_active )
        return;
    if ( held != s_held )
    {
        s_held = held;
        Event(EV_PAUSE, held ? 1 : 0, 0);
    }
    if ( ms > 60000 )
        return;
    s_frameSum += ms;
    s_frames++;
    s_frameMax = std::max(s_frameMax, ms);
}

bool MenuRowShown()
{
    return g_netShared.Active();
}

std::string MenuRowLabel()
{
    return Locale::Text::Advanced(Locale::ADV_ST_DIAG_ROW);
}

// ---- the file, written on a worker (never on the frame) -----------------------------------------------------------
namespace
{

// the worker's write, to disk only (none of the game's file tables or save-safety state is touched): a temporary file
// written, flushed, synced and closed, each step checked, then put in place only where no file is (never over one)
bool DiskWrite(const std::string &full, const std::string &text)
{
    const std::string tmp = full + ".part";
    FILE *f = fopen(tmp.c_str(), "wb");
    if ( !f )
        return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size() && fflush(f) == 0;
#ifdef _WIN32
    ok = ok && _commit(_fileno(f)) == 0;
#else
    ok = ok && fsync(fileno(f)) == 0;
#endif
    ok = (fclose(f) == 0) && ok;
    if ( ok )
    {
#ifdef _WIN32
        ok = rename(tmp.c_str(), full.c_str()) == 0;   // (fails when the name is taken)
#else
        ok = link(tmp.c_str(), full.c_str()) == 0;       // (fails when the name is taken)
        if ( !ok && errno != EEXIST )
        {
            // a file system without hard links: put in place by name, only if still free
            FILE *e = fopen(full.c_str(), "rb");
            if ( e )
                fclose(e);
            else
                ok = rename(tmp.c_str(), full.c_str()) == 0;
        }
#endif
    }
    remove(tmp.c_str());
    return ok;
}

enum Start { W_NONE = 0, W_STARTED, W_BUSY };
// the request, on the frame: the name chosen against the files on disk now (the game folder's env), the place resolved
// here; then the worker writes it. Busy while a write runs or its result has not been shown yet (that result is kept)
Start StartWrite(const std::string &text, uint32_t frozen)
{
    if ( s_job.load() != 0 )
    {
        s_busyAt = SDL_GetTicks() ? SDL_GetTicks() : 1;
        printf("[DIAG] an export was asked for while the last one %s: refused, that one is kept\n",
               s_job.load() == 1 ? "is being written" : "has not been shown yet");
        fflush(stdout);
        return W_BUSY;
    }
    if ( s_worker.joinable() )
        s_worker.join();   // (finished: its result was taken)
    const time_t t = time(nullptr);
    struct tm lt;
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    // the game folder's env directory on disk (the file table is only read, here on the frame)
    std::string dir = correctSeparatorAndExt(Common::Env.ApplyPrefix("env:"));
    while ( !dir.empty() && (dir.back() == '\\' || dir.back() == '/') )
        dir.pop_back();
    FSMgr::iNode *node = FSMgr::iDir::findNode(dir);
    if ( !node || node->getType() != FSMgr::iNode::NTYPE_DIR )
    {
        printf("[DIAG] the game's env folder was not found: nothing written\n");
        fflush(stdout);
        s_jobWhere.clear();
        s_jobFrozen = frozen;
        s_job.store(3);
        return W_STARTED;
    }
#ifdef _WIN32
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    const std::string diskDir = node->getPath();
    std::string name, full;
    for ( int n = 1; n < 1000; n++ )
    {
        name = FileName(lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec, n);
        full = diskDir + sep + name;
        FILE *e = fopen(full.c_str(), "rb");   // a name a file on disk has is never taken
        if ( !e )
            break;
        fclose(e);
    }
    s_jobWhere = "env/" + name;
    s_jobFrozen = frozen;
    s_job.store(1);
    s_worker = std::thread([text, full]() {
        const bool ok = DiskWrite(full, text);
        s_job.store(ok ? 2 : 3);
    });
    printf("[DIAG] co-op diagnostics (%zu bytes) being written to %s off the frame\n", text.size(), s_jobWhere.c_str());
    fflush(stdout);
    return W_STARTED;
}

std::string LiveReport(NC_STACK_ypaworld *yw)
{
    CoopDiag::Facts f;
    Gather(yw, &f);
    return Format(f, s_ring);
}
} // namespace

bool TakeResult(std::string *line)
{
    const int j = s_job.load();
    if ( j != 2 && j != 3 )
        return false;
    int expect = j;
    if ( !s_job.compare_exchange_strong(expect, 0) )
        return false;
    if ( s_worker.joinable() )
        s_worker.join();
    Event(EV_EXPORT, j == 2 ? 1 : 0, 0);
    printf("[DIAG] co-op diagnostics %s %s\n", j == 2 ? "written to" : "could not be written to", s_jobWhere.c_str());
    fflush(stdout);
    if ( line )
        *line = j == 2 ? fmt::sprintf(Locale::Text::Advanced(Locale::ADV_ST_DIAG_SAVED), s_jobWhere)
                       : Locale::Text::Advanced(Locale::ADV_DIAG_FAILED);
    // only the frozen report this job wrote counts as exported (a live export, or an older frozen one, never does)
    if ( j == 2 && s_jobFrozen && s_jobFrozen == s_frozenSerial )
        s_frozenExported = true;
    s_debriefState = -1;
    return true;
}

void MenuRowClicked(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    if ( StartWrite(LiveReport(yw), 0) == W_BUSY )
        sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), Locale::Text::Advanced(Locale::ADV_DIAG_BUSY));
}

void MissionPoll(NC_STACK_ypaworld *yw)
{
    std::string line;
    if ( TakeResult(&line) )
        sub_4D0C24(yw, Locale::Text::Advanced(Locale::ADV_COMPUTER), line);   // the mission's message lines (this computer)
}

void FreezeMission(NC_STACK_ypaworld *yw)
{
    if ( !s_active )
        return;
    s_frozen = LiveReport(yw);
    s_frozenSerial = s_frozenSerial + 1 ? s_frozenSerial + 1 : 1;
    s_frozenExported = false;
    s_debriefState = -1;
    printf("[DIAG] the finished mission's report is kept for export (%zu bytes)\n", s_frozen.size());
    fflush(stdout);
}

bool HasFrozen()
{
    return !s_frozen.empty();
}

int ExportFrozen()
{
    if ( s_frozen.empty() )
        return EXPORT_NONE;
    return StartWrite(s_frozen, s_frozenSerial) == W_BUSY ? EXPORT_BUSY : EXPORT_STARTED;
}

void Shutdown()
{
    // the game is closing: a write under way finishes (its file complete or not placed at all) before anything goes
    if ( s_worker.joinable() )
    {
        printf("[DIAG] waiting for the co-op diagnostics being written before closing\n");
        fflush(stdout);
        s_worker.join();
    }
}

void Dismiss()
{
    if ( s_frozenExported )
    {
        s_frozen.clear();
        s_frozen.shrink_to_fit();
        s_frozenExported = false;
    }
}

void DebriefInput(NC_STACK_ypaworld *yw, const TInputState *in)
{
    (void)yw;
    const uint32_t held = NC_STACK_winp::PadHeld();
    const uint32_t y = 1u << PadRemap::BTN_Y;
    const bool pad = (held & y) && !(s_padHeld & y);
    s_padHeld = held;
    if ( s_frozen.empty() || !in )
        return;
    if ( (in->KbdLastHit == Input::KC_E && !NC_STACK_winp::LastHitWasRepeat()) || pad )
    {
        ExportFrozen();   // (busy: said on the block's line for a moment; a pending result is kept)
        s_debriefState = -1;
    }
}

const std::string &DebriefLine()
{
    std::string line;
    if ( TakeResult(&line) )
    {
        s_debriefLine = line;
        s_debriefState = 9;
        return s_debriefLine;
    }
    const bool busy = s_busyAt && SDL_GetTicks() - s_busyAt < 3000;
    const int st = s_frozen.empty() ? 0 : busy ? 3 : s_job.load() == 1 ? 2 : s_debriefState == 9 ? 9 : 1;
    if ( st != s_debriefState )
    {
        s_debriefState = st;
        if ( st == 0 )
            s_debriefLine.clear();
        else if ( st == 1 )
            s_debriefLine = "E / Y: " + Locale::Text::Advanced(Locale::ADV_ST_DIAG_ROW);
        else if ( st == 2 )
            s_debriefLine = Locale::Text::Advanced(Locale::ADV_ST_DIAG_ROW) + " ...";
        else if ( st == 3 )
            s_debriefLine = Locale::Text::Advanced(Locale::ADV_DIAG_BUSY);
    }
    return s_debriefLine;
}

} // namespace CoopDiag
