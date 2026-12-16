#include "report_box.h"
#include "title_boxes.h"
#include "report_logic.h"
#include "report_list.h"
#include "report_check.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "font.h"
#include "gfxsettings.h"
#include "look_switch.h"
#include "look_logic.h"
#include "cinema_page.h"
#include "import_page.h"
#include "pad_page.h"
#include "coop_page.h"
#ifndef __ANDROID__
#include "stick_page.h" // not in the Quest build
#endif
#include "save_safety.h"
#include "usage_stats.h"
#include "version.h"
#include "system/gfx.h"
#include "system/inpt.h"
#include "system/system.h"
#include "system/fsmgr.h"
#include "utils.h"
#include "env.h"
#include "winp.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif

// IMG_SaveJPG_RW: SDL_image 2.0.2 and later
#ifdef SDL_IMAGE_VERSION_ATLEAST
#if SDL_IMAGE_VERSION_ATLEAST(2, 0, 2)
#define UA_REPORT_JPEG 1
#endif
#endif

namespace ReportBox
{

namespace
{
enum State { ST_CLOSED = 0, ST_CAPTURE, ST_EDIT, ST_SENDING, ST_SENT, ST_FAILED, ST_CANCELLED, ST_LIST };
enum Focus { F_TYPE = 0, F_TEXT, F_SHOT, F_SEND, F_CANCEL, F_RETRY, F_WEB, F_CLOSE, F_NONE, F_CREDIT, F_LIST,
             // the "Your reports" view
             F_PREV, F_OPEN, F_NEXT, F_REFRESH, F_FORGET, F_BACK, F_ROWS,
             // the row under the buttons: the public board in the browser
             F_BOARD };
const int kRowHit = 300; // click targets of the list's rows: kRowHit + index in the list
enum Note { N_NONE = 0, N_SHORT, N_FULL, N_COPIED, N_NOREF, N_CREDIT_REFUSED, N_CREDIT_NOTCLEARED, N_BOARD_OPENED, N_BOARD_FAILED };

State s_state = ST_CLOSED;
int s_captureWait = 0;          // ST_CAPTURE: frames left before the screenshot (the menu leaves the screen)
std::string s_from;
bool s_mpNote = false;          // multiplayer: the battle goes on (said in the box)
int s_type = ReportLogic::TYPE_BUG;
std::string s_text;             // kept until sent or cancelled
bool s_withShot = true;
bool s_shotAllowed = false;     // this screen may be pictured (ShotAllowed); otherwise no frame is ever read
int s_focus = F_TEXT;
int s_note = N_NONE;
std::string s_ref;              // this report's reference (same on every try)
ReportLogic::Info s_info;       // as it was when the box was opened
std::string s_url;
uint32_t s_rateUntil = 0;       // SDL ticks: no new try before this (after 429)
ReportLogic::Outcome s_outcome = ReportLogic::OUT_SENT;
int s_status = 0;
ReportLogic::Answer s_answer;   // the board's last reply
bool s_shotDropped = false;     // the board refused the picture (413 / 400): sent again without it
std::string s_lastBody;         // the body of the last refused try (not sent unchanged again)

// the name to credit (optional): typed in the box, kept per profile in SAVE/<profile>/fbname.txt
std::string s_credit;
std::string s_creditSaved;      // what the profile's file holds (written again only when it changes)
std::string s_profile;          // the profile the box was opened with (its folder keeps the list and the name)
bool s_recorded = false;        // the sent report is on "Your reports"

// "Your reports" (src/report_list.h)
State s_listReturn = ST_EDIT;   // the view the list was opened from (BACK goes there)
int s_listFocusReturn = F_LIST;
ReportList::List s_list;
int s_sel = 0;                  // the selected report (index in the list)
int s_rowsShown = 1;            // rows per page (last drawn frame)
std::vector<std::string> s_askedNow; // references asked since the list was opened (each at most once per opening)
enum ListMsg { LM_NONE = 0, LM_ASKING, LM_DONE, LM_NOANSWER, LM_WAIT, LM_NOTHING };
int s_listMsg = LM_NONE;
enum ListNote { LN_NONE = 0, LN_NOTSAVED, LN_NOTDELETED, LN_DELETED, LN_DAMAGED, LN_OPENED, LN_NOTOPENED };
int s_listNote = LN_NONE;
std::string s_notOpenedUrl;
bool s_forgetArmed = false;     // FORGET THIS LIST pressed once: the next press deletes
std::shared_ptr<ReportCheck::Job> s_check;    // the round running now (the list is open)
std::string s_checkProfile;
std::shared_ptr<ReportCheck::Job> s_oldCheck; // a stopped round whose worker had not finished yet (its answers still count)
std::string s_oldCheckProfile;
int s_checkTotal = 0, s_checkDone = 0;
bool s_checkChanged = false;
int s_lastCheck = ReportList::CK_OK;
// the wait the board asked for, on the game's own clock (wall-clock changes cannot shorten or lengthen it); the profile
// file keeps it for the next start as wall-clock time, converted once per opening (ReportList::Reconcile)
ReportList::WaitState s_wait;
// the remembered name could not be cleared in this run (per profile): never offered or sent again; the box does not
// close silently over that failure (said once, then Esc / Cancel close)
std::string s_creditStuckProfile;
bool s_creditWarned = false;

// screenshot: the frame as it was when the box was opened goes straight to the encoder (worker); the thumbnail is
// made from the encoded JPEG itself (decoded again), so the box shows exactly the picture that will be sent
std::vector<uint8_t> s_thumbRgb; // the decoded JPEG, top-down RGB
int s_thumbSrcW = 0, s_thumbSrcH = 0;
struct EncodeJob
{
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    ReportLogic::Shot shot;     // result
    std::atomic<bool> done{false};
};
std::shared_ptr<EncodeJob> s_enc;
bool s_sendWhenEncoded = false;
SDL_Surface *s_thumb = nullptr; // in the 2D layer's format, at the layer's density
int s_thumbW = 0, s_thumbH = 0, s_thumbScale = 0;

// the request (worker thread; the job outlives the box if the game closes meanwhile)
struct SendJob
{
    std::string url, body, reply; // reply: written by the worker before done
    bool withShot = false;
    std::atomic<bool> cancel{false}; // the player cancelled: the sender stops at once, the result is never used
    std::atomic<int> status{0};
    long retryAfter = -1;         // the answer's Retry-After header (written by the worker before done)
    std::atomic<bool> done{false};
};
std::shared_ptr<SendJob> s_send;

// input while open: events taken from SDL before the game sees them (main thread, ProcessEvents)
bool s_filterOn = false;
std::vector<SDL_Event> s_events;
uint32_t s_swallowedButtons = 0; // mouse buttons whose press the box took (their release too)

// click targets of the last drawn frame (logical pixels)
struct Hit
{
    int x, y, w, h, what; // what: Focus value, or 100 + type
};
std::vector<Hit> s_hits;

int s_frames = 0; // frame counter (dev aid clock in test builds)
// the last frame a co-op page or session was on this computer (lobby, invite, join, chat, the reply step, the shared
// map, its briefing): the frame on screen may still show it for a few frames after it closed (ShotAllowed)
int s_coopSeen = -1000;
const int kCoopQuietFrames = 30;
bool s_inMission = false;

std::string Adv(int id) { return Locale::Text::Advanced(id); }

// "a|b|c" locale texts (one id, several short parts)
std::string Part(int id, size_t i)
{
    const std::string s = Adv(id);
    size_t a = 0;
    for (size_t k = 0; k < i; k++)
    {
        a = s.find('|', a);
        if ( a == std::string::npos )
            return std::string();
        a++;
    }
    const size_t b = s.find('|', a);
    return s.substr(a, b == std::string::npos ? std::string::npos : b - a);
}

std::string Fill(const std::string &f, const std::string &a, const std::string &b = std::string())
{
    std::string s = f;
    size_t p = s.find("%s");
    if ( p != std::string::npos )
    {
        s.replace(p, 2, a);
        p = s.find("%s", p + a.size());
        if ( p != std::string::npos )
            s.replace(p, 2, b);
    }
    return s;
}

bool Editable() { return s_state == ST_EDIT || s_state == ST_FAILED; }

const char *PlatformKey()
{
#if defined(__APPLE__)
    return "mac";
#elif defined(_WIN32)
    return "windows";
#else
    return "linux";
#endif
}

std::string PlatformName()
{
#if defined(__APPLE__)
    return "Mac";
#elif defined(_WIN32)
    return "Windows";
#else
    return "Linux";
#endif
}

bool Available(NC_STACK_ypaworld *yw)
{
#ifdef __ANDROID__
    (void)yw;
    return false;
#else
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return false; // VR: the pause menu's browser form
#endif
    return yw && yw->_GameShell && !GfxSettings::BenchRunning() && !LookSwitch::HoldsMission();
#endif
}

// ------------------------------------------------------------------ screenshot
size_t RwWrite(SDL_RWops *ctx, const void *ptr, size_t size, size_t num)
{
    std::vector<uint8_t> *v = (std::vector<uint8_t> *)ctx->hidden.unknown.data1;
    const uint8_t *p = (const uint8_t *)ptr;
    v->insert(v->end(), p, p + size * num);
    return num;
}
Sint64 RwSize(SDL_RWops *) { return -1; }
Sint64 RwSeek(SDL_RWops *ctx, Sint64, int) { return (Sint64)((std::vector<uint8_t> *)ctx->hidden.unknown.data1)->size(); }
size_t RwRead(SDL_RWops *, void *, size_t, size_t) { return 0; }
int RwClose(SDL_RWops *ctx) { SDL_FreeRW(ctx); return 0; }

// A baseline JPEG of top-down RGB; empty on failure, and always empty when this SDL_image has no JPEG writer (then no
// screenshot at all: never PNG bytes under a JPEG label). No metadata is written.
bool Encode(const std::vector<uint8_t> &rgb, int w, int h, bool jpeg, int quality, std::vector<uint8_t> *out)
{
    out->clear();
#ifndef UA_REPORT_JPEG
    (void)rgb; (void)w; (void)h; (void)jpeg; (void)quality;
    return false;
#endif
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom((void *)rgb.data(), w, h, 24, w * 3, SDL_PIXELFORMAT_RGB24);
    SDL_RWops *rw = SDL_AllocRW();
    bool ok = false;
    if ( s && rw )
    {
        rw->type = SDL_RWOPS_UNKNOWN;
        rw->hidden.unknown.data1 = out;
        rw->write = RwWrite;
        rw->size = RwSize;
        rw->seek = RwSeek;
        rw->read = RwRead;
        rw->close = RwClose;
#ifdef UA_REPORT_JPEG
        ok = jpeg && IMG_SaveJPG_RW(s, rw, 1, quality) == 0 && !out->empty();
#endif
        rw = nullptr; // freed by the save
    }
    if ( rw )
        SDL_FreeRW(rw);
    if ( s )
        SDL_FreeSurface(s);
    if ( !ok )
        out->clear();
    return ok;
}

void EncodeWork(std::shared_ptr<EncodeJob> job)
{
    const uint32_t t0 = SDL_GetTicks();
    // a plain (baseline) JPEG, as the board asks: full size (at most 1920 wide, 4096 a side, 8.4 M pixels) at
    // quality 85, then 60, then smaller sizes at 60 until it fits the byte limit. No JPEG writer: no screenshot.
    // (SDL_image's own writer knows three levels: below 33, below 66, the rest; 60 is its middle one.)
    for (int attempt = 0; attempt < 9; attempt++)
    {
        const int step = attempt == 0 ? 0 : attempt - 1;
        const int quality = attempt == 0 ? 85 : 60;
        int w, h;
        ReportLogic::ShotSize(job->w, job->h, step, &w, &h);
        if ( !w )
            break;
        std::vector<uint8_t> px;
        const std::vector<uint8_t> *src = &job->rgb;
        if ( w != job->w || h != job->h )
        {
            ReportLogic::Downscale(job->rgb.data(), job->w, job->h, w, h, &px);
            src = &px;
        }
        std::vector<uint8_t> data;
        Encode(*src, w, h, true, quality, &data);
        if ( data.empty() )
            break;
        if ( data.size() <= ReportLogic::kShotTarget )
        {
            job->shot.type = "image/jpeg";
            job->shot.data.swap(data);
            job->shot.w = w;
            job->shot.h = h;
            break;
        }
    }
    printf("report box: screenshot %s %dx%d, %u KB, %u ms (background)\n",
           job->shot.data.empty() ? "NOT encoded (no JPEG writer, or too large at every size)" : "JPEG", job->shot.w,
           job->shot.h, (unsigned)(job->shot.data.size() / 1024), SDL_GetTicks() - t0);
    job->rgb.clear();
    job->rgb.shrink_to_fit();
    job->done = true;
}

void DropThumb()
{
    if ( s_thumb )
        SDL_FreeSurface(s_thumb);
    s_thumb = nullptr;
    s_thumbW = s_thumbH = s_thumbScale = 0;
}

// only called where ShotAllowed said yes, at the start of a frame (the last finished frame is on screen)
bool CoopShotBlocked();

void Capture()
{
    if ( CoopShotBlocked() ) // never read a frame that may show a co-op page (ShotAllowed said so already)
    {
        printf("report box: no screenshot (co-op screen): no frame read\n");
        s_withShot = false;
        s_shotAllowed = false;
        return;
    }
    s_thumbRgb.clear();
    s_thumbSrcW = s_thumbSrcH = 0;
    DropThumb();
    s_enc.reset();
    std::shared_ptr<EncodeJob> job = std::make_shared<EncodeJob>();
    int bw = 0, bh = 0;
    uint8_t *buf = GFX::Engine.MakeScreenCopy(&bw, &bh); // the frame on screen: bottom-up RGB
    const bool ok = buf && bw > 0 && bh > 0 && LookLogic::FlipRows(buf, bw, bh, (size_t)bw * 3, &job->rgb);
    free(buf);
    if ( !ok )
    {
        printf("report box: no screenshot (the frame could not be read)\n");
        s_withShot = false;
        s_shotAllowed = false;
        return;
    }
    job->w = bw;
    job->h = bh;
    s_enc = job;
    std::thread(EncodeWork, job).detach();
}

// 0 not on this screen, 1 unticked, 2 being prepared, 3 ready, 4 could not be made
int ShotState()
{
    if ( !s_shotAllowed ) return 0;
    if ( !s_withShot ) return 1;
    if ( !s_enc ) return 4;
    if ( !s_enc->done ) return 2;
    return s_enc->shot.data.empty() ? 4 : 3;
}

const ReportLogic::Shot *ShotNow()
{
    return ShotState() == 3 ? &s_enc->shot : nullptr;
}

// the thumbnail's source: the JPEG that will be sent, decoded (once, when the encoder is done)
void DecodeForThumb()
{
    if ( !s_thumbRgb.empty() || ShotState() < 3 || s_enc->shot.data.empty() )
        return;
    SDL_RWops *rw = SDL_RWFromConstMem(s_enc->shot.data.data(), (int)s_enc->shot.data.size());
    SDL_Surface *img = rw ? IMG_Load_RW(rw, 1) : nullptr;
    SDL_Surface *rgb = img ? SDL_ConvertSurfaceFormat(img, SDL_PIXELFORMAT_RGB24, 0) : nullptr;
    if ( rgb && SDL_LockSurface(rgb) == 0 )
    {
        s_thumbSrcW = rgb->w;
        s_thumbSrcH = rgb->h;
        s_thumbRgb.resize((size_t)rgb->w * rgb->h * 3);
        for (int y = 0; y < rgb->h; y++)
            memcpy(s_thumbRgb.data() + (size_t)y * rgb->w * 3, (const uint8_t *)rgb->pixels + (size_t)y * rgb->pitch, (size_t)rgb->w * 3);
        SDL_UnlockSurface(rgb);
    }
    if ( rgb ) SDL_FreeSurface(rgb);
    if ( img ) SDL_FreeSurface(img);
}

// a co-op page or session is up now, or was within the last kCoopQuietFrames frames
bool CoopShotBlocked()
{
    if ( CoopPage::IsOpen() || CoopPage::IsHost() || CoopPage::IsGuest() )
        s_coopSeen = s_frames;
    return s_frames - s_coopSeen <= kCoopQuietFrames;
}

// Where a screenshot may be taken: only screens that cannot show personal text. A single-player mission (the 3D view
// and its HUD: unit and mission messages only; no player names, no chat) and the title screen with nothing over it.
// Every other screen, and any screen added later, gets none: profile and save lists, the import page and its folder
// path, the multiplayer lobby (names, addresses, chat), Options (graphics device), Input (and its STICK AND THROTTLE /
// CONTROLLER BUTTONS pages), the language list, briefing and debriefing, the Cinema, and multiplayer missions.
bool ShotAllowed(NC_STACK_ypaworld *yw, bool mission)
{
    if ( !yw || !yw->_GameShell )
        return false;
    // co-op: never a picture (invites, replies, callsigns and chat are on the co-op pages, which lie over the title);
    // also not in the frames just after one closed (the frame on screen may still be the page's last one)
    if ( CoopShotBlocked() )
        return false;
    if ( mission )
    {
        const int st = yw->_levelInfo.State;
        return !yw->_isNetGame && (st == TLevelInfo::STATE_PLAYING || st == TLevelInfo::STATE_PAUSED) && !PadPage::IsOpen();
    }
#ifndef __ANDROID__
    if ( StickPage::IsOpen() )
        return false;
#endif
    return yw->_GameShell->EnvMode == ENVMODE_TITLE && !CinemaPage::IsOpen() && !ImportPage::IsOpen() && !PadPage::IsOpen();
}

// the thumbnail at w x h logical pixels, made once per size / density (box filter from the frame)
void MakeThumb(int w, int h)
{
    const int n = GFX::Engine.UiScale();
    SDL_Surface *scr = GFX::Engine.Screen();
    if ( s_thumb && s_thumbW == w && s_thumbH == h && s_thumbScale == n )
        return;
    DropThumb();
    DecodeForThumb();
    if ( s_thumbRgb.empty() || !scr || w <= 0 || h <= 0 )
        return;
    std::vector<uint8_t> px;
    ReportLogic::Downscale(s_thumbRgb.data(), s_thumbSrcW, s_thumbSrcH, w * n, h * n, &px);
    SDL_Surface *rgb = SDL_CreateRGBSurfaceWithFormatFrom(px.data(), w * n, h * n, 24, w * n * 3, SDL_PIXELFORMAT_RGB24);
    if ( rgb )
    {
        s_thumb = SDL_ConvertSurface(rgb, scr->format, 0);
        SDL_FreeSurface(rgb);
    }
    if ( s_thumb )
    {
        SDL_SetSurfaceBlendMode(s_thumb, SDL_BLENDMODE_NONE);
        s_thumbW = w;
        s_thumbH = h;
        s_thumbScale = n;
    }
}

// ------------------------------------------------------------------ what is sent

ReportLogic::Info GatherInfo(NC_STACK_ypaworld *yw, bool mission)
{
    ReportLogic::Info in;
    in.app = "desktop";
    in.version = Common::PortVersion;
    in.platform = PlatformKey();
    const std::string q = yw_StatsPreset();
    in.quality = q;
    in.look = q == "original" ? "1998" : "reforged";
    const Common::Point r = System::GetResolution();
    in.resW = r.x;
    in.resH = r.y;
    in.uiScale = ReportLogic::UiScaleKey(GFX::Engine.UiSizeSetting());
    if ( mission && yw )
    {
        const int st = yw->_levelInfo.State;
        if ( st == TLevelInfo::STATE_PLAYING || st == TLevelInfo::STATE_PAUSED )
            in.mission = yw->_levelInfo.LevelID;
    }
    return in; // nothing from the usage stats: a report and the stats never share a reference or an id
}

std::string QualityName(const std::string &q)
{
    if ( q == "low" ) return Adv(Locale::ADV_GFX_Q_LOW);
    if ( q == "medium" ) return Adv(Locale::ADV_GFX_Q_MEDIUM);
    if ( q == "high" ) return Adv(Locale::ADV_GFX_Q_HIGH);
    if ( q == "ultra" ) return Adv(Locale::ADV_GFX_Q_ULTRA);
    if ( q == "original" ) return Adv(Locale::ADV_VAL_1998);
    return q;
}

std::string UiScaleName(const std::string &s)
{
    return s == "auto" ? Adv(Locale::ADV_GFX_Q_AUTO) : s;
}

// The "What is sent" lines: every field of the body (ReportLogic::Fields), in plain words and a fixed order. The
// body's own format number and the "desktop" app go on the version / system lines; a key not named here is shown
// as it is (never silently left off the list).
std::vector<std::pair<std::string, std::string>> SentLines(const std::vector<ReportLogic::Field> &f)
{
    std::vector<std::pair<std::string, std::string>> out;
    auto label = [](int i) { return Part(Locale::ADV_FB_LABELS, i); };
    auto value = [](int i) { return Part(Locale::ADV_FB_VALUES, i); };
    auto get = [&f](const char *k) -> const ReportLogic::Field * {
        for (const ReportLogic::Field &x : f)
            if ( x.key == k )
                return &x;
        return nullptr;
    };
    const ReportLogic::Field *v = get("v"), *x;
    if ( get("type") ) out.push_back({label(0), Part(Locale::ADV_FB_TYPES, s_type)});
    if ( get("text") ) out.push_back({label(1), Fill(value(2), std::to_string(ReportLogic::Utf16Length(ReportLogic::Clean(s_text))))});
    if ( get("text") ) // the name to credit, or that none goes (anonymous)
        out.push_back({Part(Locale::ADV_FB_CREDIT_SHOWN, 0), (x = get("credit")) ? x->shown : Part(Locale::ADV_FB_CREDIT_SHOWN, 1)});
    if ( (x = get("version")) ) out.push_back({label(2), x->shown + " (" + Fill(value(4), v ? v->shown : "1") + ")"});
    if ( get("platform") ) out.push_back({label(3), PlatformName() + (get("app") ? ", " + value(3) : std::string())});
    if ( (x = get("look")) ) out.push_back({label(4), Adv(x->shown == "1998" ? Locale::ADV_VAL_1998 : Locale::ADV_VAL_REFORGED)});
    if ( (x = get("quality")) ) out.push_back({label(5), QualityName(x->shown)});
    if ( (x = get("resolution")) ) out.push_back({label(6), x->shown});
    if ( (x = get("ui_scale")) ) out.push_back({label(7), UiScaleName(x->shown)});
    out.push_back({label(8), (x = get("mission")) ? x->shown : value(0)});
    if ( (x = get("ref")) ) out.push_back({label(9), ReportLogic::ShowRef(x->shown)});
    // the screenshot as it stands (Draw lists the fields without the picture's bytes; the line says what will go)
    {
        const int ss = ShotState();
        out.push_back({label(11), (x = get("screenshot")) ? x->shown
                                  : ss == 2 ? value(6) : ss == 3 ? ReportLogic::ShotShown(s_enc->shot) : value(1)});
    }
    static const char *const kNamed[] = {"v", "ref", "type", "text", "credit", "app", "version", "platform", "look", "quality",
                                         "resolution", "ui_scale", "mission", "screenshot", nullptr};
    for (const ReportLogic::Field &y : f)
        if ( !ReportLogic::ValidEnum(y.key, kNamed) )
            out.push_back({y.key, y.shown});
    return out;
}

// ------------------------------------------------------------------ text layout
int TextW(NC_STACK_ypaworld *yw, const std::string &s)
{
    int w = GFX::Engine.TextWidth(s);
    if ( w < 0 )
        w = yw->_guiTiles[0]->GetWidth(s);
    return w;
}

// word wrap to lines of at most `width` logical pixels (a word longer than a line is cut between characters);
// explicit newlines start new lines
std::vector<std::string> Wrap(NC_STACK_ypaworld *yw, const std::string &text, int width)
{
    std::vector<std::string> lines;
    std::string line;
    size_t i = 0;
    auto cpLen = [&text](size_t at) {
        const unsigned char c = (unsigned char)text[at];
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        return std::min(n, text.size() - at);
    };
    while ( i <= text.size() )
    {
        if ( i == text.size() || text[i] == '\n' )
        {
            lines.push_back(line);
            line.clear();
            i++;
            continue;
        }
        // next word (with the spaces after it)
        size_t j = i;
        while ( j < text.size() && text[j] != ' ' && text[j] != '\n' )
            j += cpLen(j);
        while ( j < text.size() && text[j] == ' ' )
            j++;
        const std::string word = text.substr(i, j - i);
        if ( TextW(yw, line + word) <= width || line.empty() )
        {
            if ( TextW(yw, word) <= width )
            {
                line += word;
                i = j;
                continue;
            }
            // too long for any line: as many characters as fit
            size_t k = i;
            while ( k < j )
            {
                const size_t n = cpLen(k);
                if ( !line.empty() && TextW(yw, line + text.substr(k, n)) > width )
                    break;
                line += text.substr(k, n);
                k += n;
            }
            i = k;
            if ( i < j )
            {
                lines.push_back(line);
                line.clear();
            }
            continue;
        }
        lines.push_back(line);
        line.clear();
    }
    return lines;
}

// ------------------------------------------------------------------ drawing
struct Col
{
    std::string txt;
    int w;
    int color;      // yw->_iniColors index
    bool center;
    int hit;        // -1: none
};

// one 1998 list row of columns (the row's own borders, the list fill), as the CONTROLLER BUTTONS page's box
void RowCols(NC_STACK_ypaworld *yw, CmdStream *c, int x, int y, const std::vector<Col> &cols)
{
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '{');
    int cx = x + yw->_fontBorderW;
    for (size_t i = 0; i < cols.size(); i++)
    {
        FontUA::ColumnItem col;
        col.txt = cols[i].txt;
        col.width = cols[i].w;
        col.fontID = 0;
        col.spaceChar = 102;
        col.prefixChar = 102;
        col.postfixChar = 102;
        col.flags = 0x20 | (cols[i].center ? 0 : 4) | (i == 0 ? 1 : 0);
        const SDL_Color &clr = yw->_iniColors[cols[i].color];
        FontUA::set_txtColor(c, clr.r, clr.g, clr.b);
        FontUA::FormateColumnItem(yw, c, 1, &col);
        if ( cols[i].hit >= 0 )
            s_hits.push_back({cx, y, cols[i].w, yw->_fontH, cols[i].hit});
        cx += cols[i].w;
    }
    FontUA::select_tileset(c, 0);
    FontUA::store_s8(c, '}');
    FontUA::next_line(c);
}

const int kNormal = 61, kHigh = 60, kDim = 62, kTitle = 63;

std::vector<int> FocusOrder()
{
    switch ( s_state )
    {
    case ST_EDIT: return {F_TYPE, F_TEXT, F_CREDIT, F_SHOT, F_SEND, F_LIST, F_CANCEL, F_BOARD};
    case ST_FAILED: return {F_TYPE, F_TEXT, F_CREDIT, F_SHOT, F_RETRY, F_WEB, F_CANCEL, F_BOARD};
    case ST_SENT: return {F_CLOSE, F_LIST, F_BOARD};
    case ST_SENDING: return {F_CANCEL};
    case ST_CANCELLED: return {F_CLOSE};
    default: return {};
    }
}

std::string FailText()
{
    using namespace ReportLogic;
    switch ( s_outcome )
    {
    case OUT_TIMEOUT: return Adv(Locale::ADV_FB_FAIL_TIME);
    case OUT_TOO_LARGE: return Adv(Locale::ADV_FB_FAIL_SIZE);
    case OUT_RATE_LIMITED:
    {
        const uint32_t now = SDL_GetTicks();
        const uint32_t leftS = s_rateUntil > now ? (s_rateUntil - now) / 1000 : 0;
        if ( s_answer.Daily() )
            return Fill(Part(Locale::ADV_FB_FAIL_RATE, 1), std::to_string(std::max<uint32_t>(1, (leftS + 1799) / 3600)));
        return Fill(Part(Locale::ADV_FB_FAIL_RATE, 0), std::to_string(std::max<uint32_t>(1, (leftS + 59) / 60)));
    }
    case OUT_CLOSED: return Part(Locale::ADV_FB_FAIL_DOWN, 1);
    case OUT_REFUSED: return Fill(Adv(Locale::ADV_FB_FAIL_REFUSED), std::to_string(s_status));
    case OUT_SITE_DOWN:
    {
        const uint32_t now = SDL_GetTicks();
        const uint32_t leftS = s_rateUntil > now ? (s_rateUntil - now) / 1000 : 0;
        return leftS >= 60 ? Fill(Part(Locale::ADV_FB_FAIL_DOWN, 2), std::to_string((leftS + 59) / 60)) : Part(Locale::ADV_FB_FAIL_DOWN, 0);
    }
    default: return Adv(Locale::ADV_FB_FAIL_NET);
    }
}

std::string NoteText()
{
    switch ( s_note )
    {
    case N_SHORT: return Part(Locale::ADV_FB_NOTES, 1);
    case N_FULL: return Fill(Part(Locale::ADV_FB_NOTES, 4), std::to_string(ReportLogic::kTextMax));
    case N_COPIED: return Part(Locale::ADV_FB_NOTES, 3);
    case N_NOREF: return Adv(Locale::ADV_FB_FAIL_NET);
    case N_CREDIT_REFUSED: return Part(Locale::ADV_FB_CREDIT_ERR, 0);
    case N_CREDIT_NOTCLEARED: return Part(Locale::ADV_FB_CREDIT_ERR, 1);
    case N_BOARD_OPENED: return Part(Locale::ADV_FB_LIST_DETAIL, 4);
    case N_BOARD_FAILED: return Fill(Part(Locale::ADV_FB_LIST_DETAIL, 5), UsageStats::BoardUrl());
    default: return std::string();
    }
}
} // namespace

// ------------------------------------------------------------------ public
bool CanShow(NC_STACK_ypaworld *yw) { return Available(yw); }
bool IsOpen() { return s_state != ST_CLOSED; }

bool HoldsMission() { return s_state != ST_CLOSED && !s_mpNote; }

std::string KeyName(NC_STACK_ypaworld *yw)
{
    if ( !yw || !yw->_GameShell )
        return std::string();
    const int16_t k = yw->_GameShell->InputConfig[World::INPUT_BIND_REPORT].PKeyCode;
    if ( k == Input::KC_NONE || k < 0 || (size_t)k >= Input::Engine.KeyTitle.size() )
        return std::string();
    if ( Input::Engine.GetHotKeyID(k) != kHotkeyId )
        return std::string(); // an earlier action has the same key and wins: this key does not open the box
    const std::string &t = Input::Engine.KeyTitle.at(k);
    return t;
}

std::string CopyProfileFiles(const std::string &from, const std::string &to)
{
    std::string said;
    for (const char *name : {ReportList::kFile, ReportList::kNameFile})
    {
        const std::string src = fmt::sprintf("save:%s/%s", from, name), dst = fmt::sprintf("save:%s/%s", to, name);
        std::string what;
        FSMgr::FileHandle *f = uaFileExist(src) ? uaOpenFileAlloc(src, "rb") : nullptr;
        if ( !f )
            what = "none";
        else
        {
            const std::string data = ReportList::ReadBounded([f](char *buf, size_t n) { return f->read(buf, n); });
            delete f;
            int stage = -1, err = 0;
            if ( data.empty() )
                what = "empty, not copied";
            else if ( data.size() > ReportList::kFileMax )
                what = "over 64 KB (damaged), not copied";
            else if ( FSMgr::iDir::replaceFile(correctSeparatorAndExt(Common::Env.ApplyPrefix(dst)), data, &stage, &err, true) )
                what = "copied";
            else
            {
                what = fmt::sprintf("NOT copied (error %d)", err);
                SaveSafety::NoteFailure(dst, SDL_GetTicks());
            }
        }
        said += (said.empty() ? "" : ", ") + std::string(name) + " " + what;
    }
    return said;
}

std::string MenuLabel(NC_STACK_ypaworld *yw)
{
    const std::string k = KeyName(yw);
    const std::string s = Adv(Locale::ADV_FB_TITLE);
    return k.empty() ? s : s + " (" + k + ")";
}

namespace
{
int EventFilter(void *, SDL_Event *e)
{
    if ( s_state == ST_CLOSED )
        return 1;
    switch ( e->type )
    {
    case SDL_KEYDOWN:
    case SDL_TEXTINPUT:
    case SDL_TEXTEDITING:
    case SDL_MOUSEWHEEL:
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_JOYBUTTONDOWN:
        if ( s_events.size() < 256 )
            s_events.push_back(*e);
        return 0; // the box's: the game never sees it
    case SDL_MOUSEBUTTONDOWN:
        if ( s_events.size() < 256 )
            s_events.push_back(*e);
        if ( e->button.button < 32 )
            s_swallowedButtons |= 1u << e->button.button;
        return 0;
    case SDL_MOUSEBUTTONUP:
        if ( e->button.button < 32 && (s_swallowedButtons & (1u << e->button.button)) )
        {
            s_swallowedButtons &= ~(1u << e->button.button);
            return 0; // the release of a press the box took
        }
        return 1;     // a press from before the box opened: its release goes to the game (nothing stays held)
    default:
        return 1;     // key releases, mouse moves, window events: as always
    }
}

// ------------------------------------------------------------------ the profile's files (list, name)
// SAVE/<profile>/<name>, read and written the way the saves are (src/save_safety.h: a temp file renamed over the old
// one). A failed write never touches the old file and is not a save failure (no "saving failed" notice).
ReportList::Io ProfileIo(const char *name, const std::string &profile)
{
    ReportList::Io io;
    if ( profile.empty() )
        return io; // no profile: nothing is kept
    const std::string path = fmt::sprintf("save:%s/%s", profile, name);
    io.read = [path](std::string *out) {
        out->clear();
        if ( !uaFileExist(path) )
            return false;
        FSMgr::FileHandle *f = uaOpenFileAlloc(path, "rb");
        if ( !f )
            return false;
        // at most ReportList::kFileMax bytes, whatever the file holds (NUL bytes included)
        *out = ReportList::ReadBounded([f](char *buf, size_t n) { return f->read(buf, n); });
        delete f;
        return true;
    };
    io.write = [path](const std::string &data) {
        int stage = -1, err = 0;
        // owner-only (0600 on Mac/Linux): the references are the keys to the reports' status
        const bool ok = FSMgr::iDir::replaceFile(correctSeparatorAndExt(Common::Env.ApplyPrefix(path)), data, &stage, &err, true);
        if ( !ok )
            printf("report box: %s not written (%s, error %d); the old file is kept\n", path.c_str(),
                   stage < 0 ? "folder not found" : SaveSafety::StageName((SaveSafety::WriteStage)stage), err);
        return ok;
    };
    io.remove = [path]() { return !uaFileExist(path) || uaDeleteFile(path); };
    return io;
}

ReportList::Io ProfileIo(const char *name) { return ProfileIo(name, s_profile); }

int64_t Now() { return (int64_t)time(nullptr); }

std::string LocalDate(int64_t t)
{
    time_t tt = (time_t)t;
    struct tm lt;
#if defined(_WIN32)
    if ( localtime_s(&lt, &tt) != 0 )
        return ReportList::Date(t);
#else
    if ( !localtime_r(&tt, &lt) )
        return ReportList::Date(t);
#endif
    char b[32];
    snprintf(b, sizeof(b), "%04d-%02d-%02d", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    return b;
}

void LoadCredit()
{
    std::string text;
    const ReportList::Io io = ProfileIo(ReportList::kNameFile);
    s_creditSaved = io.read && io.read(&text) ? ReportList::ParseName(text) : std::string();
    // a name the player cleared but that could not be removed in this run is never offered again
    s_credit = (!s_creditStuckProfile.empty() && s_creditStuckProfile == s_profile) ? std::string() : s_creditSaved;
    s_creditWarned = false;
}

// the name as it is now, kept for the next report (an emptied field forgets it)
// false only when the player emptied the name and it could not be cleared at all (removed, or overwritten empty)
bool KeepCredit()
{
    const std::string name = ReportLogic::CleanCredit(s_credit);
    if ( name == s_creditSaved )
        return true;
    const ReportList::Io io = ProfileIo(ReportList::kNameFile);
    if ( name.empty() )
    {
        const int r = ReportList::ClearName(io);
        printf("report box: name to credit %s\n", r == ReportList::CLEAR_REMOVED ? "cleared"
                                                  : r == ReportList::CLEAR_EMPTIED ? "cleared (the file could not be removed: it now holds no name)"
                                                                                   : "NOT cleared (the file can be neither removed nor overwritten)");
        if ( r != ReportList::CLEAR_FAILED )
        {
            s_creditSaved.clear();
            return true;
        }
        s_note = N_CREDIT_NOTCLEARED; // the player asked to forget it: say that it is still on the computer
        s_creditStuckProfile = s_profile; // never offered or sent again in this run
        return false;
    }
    const bool ok = io.write && io.write(ReportList::SerializeName(name));
    if ( ok )
        s_creditSaved = name;
    printf("report box: name to credit kept for the next report%s\n", ok ? "" : " (could not be written)");
    return true;
}

void Close(const char *why);

// Esc / Cancel / Close by the player: a name the player emptied that could not be cleared keeps the box open once on the
// name field with the line saying so (never closed silently); the next Esc / Cancel closes
void UserClose(const char *why)
{
    if ( !KeepCredit() && !s_creditWarned )
    {
        s_creditWarned = true;
        if ( Editable() )
            s_focus = F_CREDIT;
        printf("report box: not closed: the name to credit could not be cleared (said in the box)\n");
        return;
    }
    Close(why);
}

// ------------------------------------------------------------------ "Your reports"
std::string StatusWord(const std::string &ts)
{
    const int i = ts == "looking" ? 1 : ts == "planned" ? 2 : ts == "fixed" ? 3 : ts == "not_planned" ? 4 : 0;
    return Part(Locale::ADV_FB_LIST_STWORDS, i);
}

// the status in plain words; shortForm: the narrow row form ("#12: planned")
std::string StatusText(const ReportList::Entry &e, bool shortForm)
{
    switch ( ReportList::Describe(e, Now()) )
    {
    case ReportList::SH_ON_BOARD:
        return Fill(Part(Locale::ADV_FB_LIST_STATUS, shortForm ? 4 : 1), std::to_string(e.ticket), StatusWord(e.ticketStatus));
    case ReportList::SH_FIXED: return Fill(Part(Locale::ADV_FB_LIST_STATUS, 2), e.fixedIn);
    case ReportList::SH_NOT_ON_BOARD: return Part(Locale::ADV_FB_LIST_STATUS, 3);
    default: return Part(Locale::ADV_FB_LIST_STATUS, 0);
    }
}

const ReportList::Entry *Selected()
{
    return s_sel >= 0 && (size_t)s_sel < s_list.entries.size() ? &s_list.entries[s_sel] : nullptr;
}

std::string SelectedPage()
{
    const ReportList::Entry *e = Selected();
    if ( !e || e->state != ReportList::ST_PUBLIC )
        return std::string();
    return ReportList::TicketUrl(ReportList::SiteOf(s_url), e->ticket);
}

void SaveList()
{
    if ( s_profile.empty() )
        return;
    if ( !ReportList::Save(ProfileIo(ReportList::kFile), s_list) )
        s_listNote = LN_NOTSAVED;
}

uint64_t Ticks() { return SDL_GetTicks64(); }

// What a round handed over goes on the list: every reference a request went out for counts as asked in this opening,
// a wait is kept on the game's clock and in the list (written by the caller). `loaded`: the list on screen is this
// profile's; otherwise the profile's file is read, changed and written here (an old round finishing later).
void ApplyTaken(const ReportCheck::Taken &t, const std::string &profile, bool loaded)
{
    ReportList::List fileList;
    ReportList::List *l = &s_list;
    if ( !loaded )
    {
        fileList = ReportList::Load(ProfileIo(ReportList::kFile, profile));
        l = &fileList;
    }
    bool changed = false;
    if ( loaded )
        for (const std::string &ref : t.started)
            if ( std::find(s_askedNow.begin(), s_askedNow.end(), ref) == s_askedNow.end() )
                s_askedNow.push_back(ref);
    const int64_t now = Now();
    for (const auto &r : t.answers)
    {
        const ReportList::Answer &a = r.second;
        if ( a.check == ReportList::CK_CANCELLED )
            continue;
        if ( a.check == ReportList::CK_WAIT || a.check == ReportList::CK_FAILED )
            ReportList::NoteWait(&s_wait, a.wait, Ticks(), profile);
        changed = ReportList::Apply(l, r.first, a, now) || changed;
        if ( !loaded )
            continue;
        s_checkDone++;
        s_lastCheck = a.check;
        // the reference is never written to the log
        if ( a.check == ReportList::CK_OK )
            printf("report list: answer %d of %d: %s\n", s_checkDone, s_checkTotal,
                   a.isPublic ? fmt::sprintf("on the board (#%d, %s%s%s)", a.ticket, a.ticketStatus,
                                             a.fixedIn.empty() ? "" : " in ", a.fixedIn).c_str() : "not on the board");
        else if ( a.check == ReportList::CK_WAIT )
            printf("report list: answer %d of %d: the board asked to wait (%d, %lld s)\n", s_checkDone, s_checkTotal, a.http, (long long)a.wait);
        else if ( a.check == ReportList::CK_BAD_REF )
            printf("report list: answer %d of %d: reference refused (400)\n", s_checkDone, s_checkTotal);
        else
            printf("report list: answer %d of %d: no answer from the board (%d)\n", s_checkDone, s_checkTotal, a.http);
    }
    if ( loaded )
        s_checkChanged = s_checkChanged || changed;
    else if ( changed && !profile.empty() )
    {
        ReportList::Save(ProfileIo(ReportList::kFile, profile), fileList);
        printf("report list: a stopped round's late answer was written to the list\n");
    }
}

bool ListLoadedFor(const std::string &profile) { return s_state == ST_LIST && profile == s_profile; }

// A stopped round whose worker was still running: take what it left; release it once it has finished.
void CollectOldCheck()
{
    if ( !s_oldCheck )
        return;
    const ReportCheck::Taken t = s_oldCheck->Poll();
    ApplyTaken(t, s_oldCheckProfile, ListLoadedFor(s_oldCheckProfile));
    if ( ListLoadedFor(s_oldCheckProfile) && s_checkChanged )
    {
        SaveList();
        s_checkChanged = false;
    }
    if ( t.done )
        s_oldCheck.reset();
}

// BACK, FORGET THIS LIST, closing the box, quitting: cancel the round, wait for its worker (300 ms at most; its curl
// child is killed at once), apply and write whatever it left (a wait included), and only then let it go. A worker that
// has not finished by then is kept (s_oldCheck): no new round starts until it has.
void StopCheck()
{
    if ( !s_check )
        return;
    const ReportCheck::Taken t = s_check->Stop(300);
    ApplyTaken(t, s_checkProfile, ListLoadedFor(s_checkProfile));
    if ( s_checkChanged )
    {
        SaveList();
        s_checkChanged = false;
    }
    if ( !t.done )
    {
        s_oldCheck = s_check;
        s_oldCheckProfile = s_checkProfile;
        printf("report list: the stopped round is still finishing (kept until it has)\n");
    }
    s_check.reset();
}

// seconds the board asked to wait that are still left (the game's clock)
int64_t WaitLeft()
{
    return s_wait.profile == s_profile ? ReportList::WaitLeftS(&s_wait, Ticks()) : 0;
}

// One round: the reports Plan picks, one GET after another on a worker; the first answer that asks to wait (or no
// answer) ends the round. Nothing else ever asks the board: no background checks, nothing at start-up.
void StartCheck()
{
    if ( s_check )
        return; // a round is running: REFRESH is not active until it ends
    s_forgetArmed = false;
    CollectOldCheck();
    if ( s_oldCheck )
    {
        s_listMsg = LM_NONE;
        printf("report list: an earlier round is still finishing: nothing asked\n");
        return;
    }
    const int64_t now = Now();
    const int64_t left = WaitLeft();
    if ( left > 0 )
    {
        s_listMsg = LM_WAIT;
        printf("report list: the board asked to wait (%lld s left): nothing asked\n", (long long)left);
        return;
    }
    ReportList::List planned = s_list;
    planned.waitUntil = 0; // WaitLeft decided (the game's clock; the file's wait was converted on opening)
    const std::vector<std::string> plan = ReportList::Plan(planned, now, s_askedNow);
    if ( plan.empty() )
    {
        s_listMsg = s_list.entries.empty() ? LM_NONE : LM_NOTHING;
        printf("report list: nothing to ask (%u report(s) on the list)\n", (unsigned)s_list.entries.size());
        return;
    }
    const std::string reportUrl = s_url;
    s_check = ReportCheck::Job::Start(plan, [reportUrl](const std::string &ref, std::string *reply, long *ra,
                                                        const std::atomic<bool> *cancel) {
        const std::string url = ReportList::StatusUrl(reportUrl, ref);
        return url.empty() ? -1 : UsageStats::DefaultGetEx(url, ReportLogic::kTimeoutMs, reply, cancel, ra);
    });
    s_checkProfile = s_profile;
    s_checkTotal = (int)plan.size();
    s_checkDone = 0;
    s_checkChanged = false;
    s_lastCheck = ReportList::CK_OK;
    s_listMsg = LM_ASKING;
    printf("report list: asking the board about %d of %u report(s)\n", s_checkTotal, (unsigned)s_list.entries.size());
}

// every frame while the list is open: the answers that came in go on the list (written once the round ends); `done` is
// read under the same lock as the answers, so the last answer is never left behind
void PollCheck()
{
    CollectOldCheck();
    if ( !s_check )
        return;
    const ReportCheck::Taken t = s_check->Poll();
    ApplyTaken(t, s_checkProfile, true);
    if ( !t.done )
        return;
    s_check.reset();
    s_listMsg = s_lastCheck == ReportList::CK_WAIT ? LM_WAIT : s_lastCheck == ReportList::CK_FAILED ? LM_NOANSWER : LM_DONE;
    if ( s_checkChanged )
        SaveList();
    printf("report list: round done (%d asked)%s\n", s_checkDone, s_checkChanged ? ", list written" : "");
    s_checkChanged = false;
}

void OpenList()
{
    if ( s_state == ST_LIST )
        return;
    s_listReturn = s_state;
    s_listFocusReturn = s_focus;
    bool damaged = false;
    s_list = ReportList::Load(ProfileIo(ReportList::kFile), &damaged);
    // the file's wait (at most a day from now) becomes the running one on the game's clock, unless one is running for this
    // profile already; a clamped far-future value is written back once
    bool rewrite = false;
    ReportList::Reconcile(&s_wait, &s_list, Now(), Ticks(), s_profile, &rewrite);
    if ( rewrite && !damaged )
        SaveList();
    s_listNote = damaged ? LN_DAMAGED : (s_state == ST_SENT && !s_recorded) ? LN_NOTSAVED : LN_NONE;
    s_askedNow.clear();
    s_sel = 0;
    s_forgetArmed = false;
    s_state = ST_LIST;
    s_focus = F_BACK;
    printf("report list: opened (%u report(s)%s)\n", (unsigned)s_list.entries.size(), damaged ? ", the file was damaged" : "");
    StartCheck();
}

void BackFromList()
{
    StopCheck();
    s_state = s_listReturn;
    s_focus = s_listFocusReturn;
    printf("report list: back to the box\n");
}

void ForgetList()
{
    if ( !s_forgetArmed )
    {
        s_forgetArmed = true; // asks once: FORGET ALL n?
        return;
    }
    s_forgetArmed = false;
    StopCheck();
    s_checkChanged = false;
    if ( ReportList::Forget(ProfileIo(ReportList::kFile)) )
    {
        const int64_t keepWait = s_list.waitUntil;
        s_list = ReportList::List();
        if ( keepWait > Now() )
        {
            s_list.waitUntil = keepWait; // a wait the board asked for still holds: kept in a list with no reports
            SaveList();
        }
        s_sel = 0;
        s_listNote = LN_DELETED;
        s_listMsg = LM_NONE;
        printf("report list: forgotten (the file is deleted)\n");
    }
    else
    {
        s_listNote = LN_NOTDELETED;
        printf("report list: could not delete the file\n");
    }
}

void OpenSelected()
{
    const std::string url = SelectedPage();
    if ( url.empty() )
        return;
    const bool ok = UsageStats::OpenBoardPage(url);
    s_listNote = ok ? LN_OPENED : LN_NOTOPENED;
    s_notOpenedUrl = url;
    printf("report list: ticket page %s\n", ok ? "handed to the browser" : "could not be opened");
}

void MoveSel(int d)
{
    const int n = (int)s_list.entries.size();
    if ( n == 0 )
        return;
    s_sel = std::max(0, std::min(n - 1, s_sel + d));
    s_forgetArmed = false;
    if ( s_listNote == LN_OPENED || s_listNote == LN_NOTOPENED )
        s_listNote = LN_NONE; // that was about the report selected before
}

void ListActivate(int what)
{
    if ( what >= kRowHit )
    {
        s_sel = what - kRowHit;
        s_forgetArmed = false;
        if ( s_listNote == LN_OPENED || s_listNote == LN_NOTOPENED )
            s_listNote = LN_NONE;
        return;
    }
    if ( what != F_FORGET )
        s_forgetArmed = false;
    switch ( what )
    {
    case F_PREV: // the first report of the page before / after
    case F_NEXT:
    {
        const int rows = std::max(1, s_rowsShown);
        s_sel = std::max(0, std::min((int)s_list.entries.size() - 1, (s_sel / rows + (what == F_NEXT ? 1 : -1)) * rows));
        if ( s_listNote == LN_OPENED || s_listNote == LN_NOTOPENED ) s_listNote = LN_NONE;
        break;
    }
    case F_OPEN: OpenSelected(); break;
    case F_REFRESH: if ( !s_check ) StartCheck(); break; // not while a round is running
    case F_FORGET: if ( !s_list.entries.empty() ) ForgetList(); break;
    case F_BACK: BackFromList(); break;
    default: break;
    }
}

std::vector<int> ListFocusOrder()
{
    return {F_PREV, F_OPEN, F_NEXT, F_REFRESH, F_FORGET, F_BACK};
}

void ListKey(const SDL_KeyboardEvent &k)
{
    const SDL_Keycode sym = k.keysym.sym;
    if ( k.repeat && sym != SDLK_UP && sym != SDLK_DOWN && sym != SDLK_LEFT && sym != SDLK_RIGHT && sym != SDLK_PAGEUP && sym != SDLK_PAGEDOWN )
        return;
    const std::vector<int> o = ListFocusOrder();
    size_t i = 0;
    while ( i < o.size() && o[i] != s_focus )
        i++;
    switch ( sym )
    {
    case SDLK_ESCAPE: BackFromList(); break;
    case SDLK_UP: MoveSel(-1); break;
    case SDLK_DOWN: MoveSel(1); break;
    case SDLK_PAGEUP: MoveSel(-std::max(1, s_rowsShown)); break;
    case SDLK_PAGEDOWN: MoveSel(std::max(1, s_rowsShown)); break;
    case SDLK_HOME: s_sel = 0; break;
    case SDLK_END: s_sel = std::max(0, (int)s_list.entries.size() - 1); break;
    case SDLK_TAB:
    case SDLK_RIGHT:
    case SDLK_LEFT:
    {
        const int d = (sym == SDLK_LEFT || (sym == SDLK_TAB && (k.keysym.mod & KMOD_SHIFT))) ? -1 : 1;
        s_focus = o[i == o.size() ? 0 : (i + o.size() + d) % o.size()];
        if ( s_focus != F_FORGET )
            s_forgetArmed = false;
        break;
    }
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
    case SDLK_SPACE: ListActivate(s_focus); break;
    default: break;
    }
}

void Close(const char *why)
{
    printf("report box: closed (%s)\n", why);
    if ( s_state == ST_LIST )
        StopCheck(); // applies and writes what the round left
    s_checkChanged = false;
    KeepCredit();
    s_state = ST_CLOSED;
    s_text.clear();
    s_type = ReportLogic::TYPE_BUG;
    s_withShot = true;
    s_note = N_NONE;
    s_ref.clear();
    s_lastBody.clear();
    s_shotDropped = false;
    s_credit.clear();
    s_list = ReportList::List();
    s_askedNow.clear();
    s_recorded = false;
    s_thumbRgb.clear();
    s_thumbRgb.shrink_to_fit();
    s_enc.reset();
    if ( s_send )
        s_send->cancel = true; // never left running behind a closed box
    s_send.reset();
    s_sendWhenEncoded = false;
    DropThumb();
    s_events.clear();
    s_hits.clear();
}

void StartSend()
{
    using namespace ReportLogic;
    s_note = N_NONE;
    if ( !TextOk(s_text) )
    {
        s_note = N_SHORT;
        s_focus = F_TEXT;
        return;
    }
    if ( s_rateUntil && (int32_t)(s_rateUntil - SDL_GetTicks()) > 0 )
    {
        s_state = ST_FAILED; // the board asked to wait (429 / 503 closed / 500): the last message stays, nothing sent
        printf("report box: not sent (the site asked to wait; %u s left)\n", (s_rateUntil - SDL_GetTicks()) / 1000);
        return;
    }
    if ( s_withShot && s_enc && !s_enc->done )
    {
        s_sendWhenEncoded = true; // the picture is a moment away
        s_state = ST_SENDING;
        return;
    }
    const std::vector<Field> f = Fields(s_ref, s_type, s_text, s_credit, s_info, ShotNow());
    const std::string body = Body(f);
    if ( body.empty() )
    {
        s_state = ST_FAILED;
        s_outcome = OUT_REFUSED;
        s_status = 0;
        printf("report box: not sent (the report breaks a rule of the board; nothing went out)\n");
        return;
    }
    if ( !s_lastBody.empty() && body == s_lastBody )
    {
        s_state = ST_FAILED; // refused before, unchanged: the board's advice is not to send it again
        printf("report box: not sent again unchanged (refused before with %d)\n", s_status);
        return;
    }
#ifdef UA_TEST_HOOKS
    if ( const char *dump = getenv("UA_REPORT_DUMP") ) // test builds: the exact body and the "What is sent" lines
        if ( dump[0] )
        {
            if ( FILE *df = fopen(dump, "wb") )
            {
                fwrite(body.data(), 1, body.size(), df);
                fclose(df);
            }
            if ( FILE *df = fopen((std::string(dump) + ".shown.txt").c_str(), "wb") )
            {
                for (const auto &l : SentLines(f))
                    fprintf(df, "%s: %s\n", l.first.c_str(), l.second.c_str());
                fclose(df);
            }
        }
#endif
    KeepCredit(); // the name sent is the one offered next time (an emptied field forgets it)
    std::shared_ptr<SendJob> job = std::make_shared<SendJob>();
    job->url = s_url;
    job->body = body;
    job->withShot = ShotNow() != nullptr;
    s_send = job;
    s_state = ST_SENDING;
    s_focus = F_CANCEL;
    printf("report box: sending %s (%u bytes, screenshot %s)\n", TypeKey(s_type), (unsigned)body.size(), ShotNow() ? "yes" : "no");
    std::thread([job]() {
        const uint32_t t0 = SDL_GetTicks();
        std::string reply;
        long ra = -1;
        const int st = UsageStats::DefaultSendEx(job->url, job->body, ReportLogic::kTimeoutMs, &reply, &job->cancel, &ra);
        job->retryAfter = ra;
        job->reply = reply;
        job->status = st;
        printf("report box: answer %d after %u ms\n", st, SDL_GetTicks() - t0);
        job->done = true;
    }).detach();
}

void SendDone()
{
    using namespace ReportLogic;
    s_status = s_send->status;
    s_answer = ParseAnswer(s_status, s_send->reply, s_ref, s_send->retryAfter);
    s_outcome = s_answer.out;
    const std::string body = s_send->body;
    const bool withShot = s_send->withShot;
    s_send.reset();
    if ( !withShot )
        s_answer.screenshot.clear(); // nothing to report about a picture that was not sent
    if ( DropShotAndResend(s_answer, withShot) && !s_shotDropped )
    {
        // the board took nothing because of the picture: the same report once more without it (same reference)
        printf("report box: the board refused the screenshot (%d): sending again without it\n", s_status);
        s_shotDropped = true;
        s_withShot = false;
        s_state = ST_EDIT;
        StartSend();
        return;
    }
    if ( s_outcome == OUT_SENT )
    {
        s_state = ST_SENT;
        s_focus = F_CLOSE;
        s_lastBody.clear();
        // on "Your reports": the reference, the date, the kind and the first words (never the screenshot)
        ReportList::Entry e;
        e.ref = s_ref;
        e.sent = Now();
        e.type = s_type;
        e.words = ReportList::FirstWords(s_text);
        s_recorded = !s_profile.empty() && ReportList::Record(ProfileIo(ReportList::kFile), e);
        printf("report box: %s\n", s_recorded ? "put on Your reports" : "not put on Your reports (the list could not be written)");
        printf("report box: sent (%d%s), reference %.4s..., screenshot %s\n", s_status, s_answer.duplicate ? ", already received" : "",
               s_ref.c_str(), s_answer.screenshot.empty() ? (withShot ? "(not said)" : "not sent") : s_answer.screenshot.c_str());
        return;
    }
    s_state = ST_FAILED;
    s_focus = s_outcome == OUT_CLOSED ? F_WEB : F_RETRY; // closed for now: the web form is the way to go
    if ( s_status == 400 && s_answer.message.compare(0, 6, "credit") == 0 )
    {
        // the board did not take the name: the report is kept, the player shortens or clears the name and tries again
        s_note = N_CREDIT_REFUSED;
        s_focus = F_CREDIT;
    }
    const long wait = WaitSeconds(s_answer);
    s_rateUntil = wait > 0 ? SDL_GetTicks() + (uint32_t)wait * 1000u : 0;
    s_lastBody = RetrySame(s_outcome) ? std::string() : body;
    // the board's own words are not logged (only fixed names it may use)
    const char *err = s_answer.error == "closed" ? " closed" : s_answer.error == "offline" ? " offline" :
                      s_answer.error == "rate_limited" ? " rate_limited" : s_answer.error == "too_large" ? " too_large" :
                      s_answer.error == "server_error" ? " server_error" : s_answer.error == "invalid" ? " invalid" : "";
    printf("report box: not sent (%d%s), wait %ld s, the text is kept\n", s_status, err, wait);
}

void Paste()
{
    if ( !SDL_HasClipboardText() )
        return;
    char *t = SDL_GetClipboardText();
    if ( t )
    {
        if ( strlen(t) > 32768 )
            t[32768] = 0; // far more than 2000 characters: the rest is never looked at (a cut character is dropped)
        if ( ReportLogic::Append(&s_text, t, ReportLogic::kTextMax) )
            s_note = N_FULL;
        SDL_free(t);
    }
}

void WebForm()
{
    // the player's words on the clipboard for the form, then the site's form (no reference of any kind in the address,
    // nothing sent through the usage stats)
    const bool copied = !s_text.empty() && SDL_SetClipboardText(s_text.c_str()) == 0;
    const bool ok = UsageStats::OpenBugForm();
    s_note = copied ? N_COPIED : N_NONE;
    printf("report box: web form %s\n", ok ? "handed to the browser" : "could not be opened");
}

// "See the board": the public feedback board (what has been reported and what is fixed) in the browser; the box stays
// as it is, the player's words are kept
void SeeBoard()
{
    const bool ok = UsageStats::OpenBoard();
    s_note = ok ? N_BOARD_OPENED : N_BOARD_FAILED;
    printf("report box: the board %s\n", ok ? "handed to the browser" : "could not be opened");
}

// Cancel during Send: the request is stopped at once (the sender sees the flag within 100 ms), its result is never
// used and nothing is sent again. While the picture was still being prepared nothing had gone out.
void CancelSend()
{
    s_sendWhenEncoded = false;
    if ( !s_send )
    {
        Close("cancelled while the picture was prepared, nothing sent");
        return;
    }
    s_send->cancel = true;
    s_send.reset();
    s_state = ST_CANCELLED;
    s_focus = F_CLOSE;
    printf("report box: cancelled during sending (it may have arrived)\n");
}

void Activate(int what)
{
    if ( s_state == ST_LIST )
    {
        ListActivate(what);
        return;
    }
    if ( what == F_LIST )
    {
        if ( s_state == ST_EDIT || s_state == ST_SENT )
            OpenList();
        return;
    }
    if ( what == F_CREDIT )
        return;
    if ( what >= 100 && what < kRowHit && Editable() )
    {
        s_type = what - 100;
        s_focus = F_TYPE;
        return;
    }
    switch ( what )
    {
    case F_TYPE: if ( Editable() ) s_type = (s_type + 1) % ReportLogic::TYPE_COUNT; break;
    case F_TEXT: break;
    case F_SHOT: if ( Editable() && s_shotAllowed ) s_withShot = !s_withShot; break;
    case F_SEND:
    case F_RETRY: if ( Editable() ) StartSend(); break;
    case F_WEB: WebForm(); break;
    case F_BOARD: SeeBoard(); break;
    case F_CANCEL:
        if ( s_state == ST_SENDING ) CancelSend();
        else UserClose(s_state == ST_FAILED ? "cancelled, the text was not sent" : "cancelled, nothing sent");
        break;
    case F_CLOSE: UserClose(s_state == ST_CANCELLED ? "after cancelling" : "after sending"); break;
    default: break;
    }
}

void MoveFocus(int d)
{
    if ( s_focus == F_CREDIT && Editable() )
        KeepCredit(); // leaving the name: kept (or forgotten when emptied) now, so a failure can be shown
    const std::vector<int> o = FocusOrder();
    if ( o.empty() )
        return;
    size_t i = 0;
    while ( i < o.size() && o[i] != s_focus )
        i++;
    if ( i == o.size() )
        i = 0;
    else
        i = (i + o.size() + d) % o.size();
    s_focus = o[i];
}

void Key(const SDL_KeyboardEvent &k)
{
    if ( s_state == ST_LIST )
    {
        ListKey(k);
        return;
    }
    const SDL_Keycode sym = k.keysym.sym;
    const bool cmd = (k.keysym.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
    // a held key repeats only for editing and moving; never for Send, Esc, Enter, Space, Tab or paste
    if ( k.repeat && sym != SDLK_BACKSPACE && sym != SDLK_LEFT && sym != SDLK_RIGHT && sym != SDLK_UP && sym != SDLK_DOWN )
        return;
    if ( sym == SDLK_ESCAPE )
    {
        Activate(s_state == ST_SENT || s_state == ST_CANCELLED ? F_CLOSE : F_CANCEL);
        return;
    }
    if ( s_state == ST_SENDING || s_state == ST_CANCELLED )
    {
        if ( sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_SPACE )
            Activate(s_focus);
        return;
    }
    if ( sym == SDLK_TAB )
    {
        MoveFocus((k.keysym.mod & KMOD_SHIFT) ? -1 : 1);
        return;
    }
    if ( (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) && cmd && Editable() )
    {
        StartSend();
        return;
    }
    if ( s_focus == F_CREDIT && Editable() )
    {
        // one line: Enter moves on (as Tab), Ctrl/Cmd+V pastes the first line only
        if ( sym == SDLK_BACKSPACE )
        {
            ReportLogic::PopCodePoint(&s_credit);
            if ( s_note == N_CREDIT_REFUSED )
                s_note = N_NONE;
        }
        else if ( sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_DOWN )
            MoveFocus(1);
        else if ( sym == SDLK_UP )
            MoveFocus(-1);
        else if ( sym == SDLK_v && cmd && SDL_HasClipboardText() )
        {
            if ( char *t = SDL_GetClipboardText() )
            {
                std::string line(t, strnlen(t, 4096));
                SDL_free(t);
                const size_t nl = line.find_first_of("\r\n");
                if ( nl != std::string::npos )
                    line.erase(nl);
                ReportLogic::AppendCredit(&s_credit, line);
            }
        }
        return;
    }
    if ( s_focus == F_TEXT && Editable() )
    {
        if ( sym == SDLK_BACKSPACE )
        {
            ReportLogic::PopCodePoint(&s_text);
            if ( s_note == N_FULL ) s_note = N_NONE;
        }
        else if ( sym == SDLK_RETURN || sym == SDLK_KP_ENTER )
        {
            if ( ReportLogic::Append(&s_text, "\n", ReportLogic::kTextMax) ) s_note = N_FULL;
        }
        else if ( sym == SDLK_v && cmd )
            Paste();
        else if ( sym == SDLK_UP && s_text.empty() )
            MoveFocus(-1);
        else if ( sym == SDLK_DOWN && s_text.empty() )
            MoveFocus(1);
        return;
    }
    switch ( sym )
    {
    case SDLK_LEFT:
        if ( s_focus == F_TYPE && Editable() ) s_type = (s_type + ReportLogic::TYPE_COUNT - 1) % ReportLogic::TYPE_COUNT;
        else MoveFocus(-1);
        break;
    case SDLK_RIGHT:
        if ( s_focus == F_TYPE && Editable() ) s_type = (s_type + 1) % ReportLogic::TYPE_COUNT;
        else MoveFocus(1);
        break;
    case SDLK_UP: MoveFocus(-1); break;
    case SDLK_DOWN: MoveFocus(1); break;
    case SDLK_SPACE:
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        Activate(s_focus);
        break;
    default:
        break;
    }
}

void Click(NC_STACK_ypaworld *yw, int wx, int wy)
{
    const Common::Point drw = System::WindowToDrawable(Common::Point(wx, wy));
    (void)yw;
    // a click beside a boxed menu (Aspect AUTO / KEEP 4:3 / FILL: the side fill) reaches nothing: mapped onto the page it
    // would land on whatever sits at the box's edge
    if ( GFX::GFXEngine::Instance.PointerInBar(drw) )
    {
        printf("report box: click beside the menu box ignored\n");
        return;
    }
    const Common::Point p = GFX::GFXEngine::Instance.ConvertPosTo2DStuff(drw);
    for (const Hit &h : s_hits)
        if ( p.x >= h.x && p.x < h.x + h.w && p.y >= h.y && p.y < h.y + h.h )
        {
            if ( s_focus == F_CREDIT && h.what != F_CREDIT && Editable() )
                KeepCredit(); // leaving the name (as with Tab)
            if ( h.what < 100 && h.what != F_TEXT && h.what != F_TYPE && h.what != F_CREDIT )
                s_focus = h.what;
            if ( (h.what == F_TEXT || h.what == F_CREDIT) && Editable() )
                s_focus = h.what;
            Activate(h.what);
            return;
        }
}

void HandleEvents(NC_STACK_ypaworld *yw)
{
    std::vector<SDL_Event> ev;
    ev.swap(s_events);
    for (const SDL_Event &e : ev)
    {
        if ( s_state == ST_CLOSED )
            break;
        switch ( e.type )
        {
        case SDL_KEYDOWN: Key(e.key); break;
        case SDL_TEXTINPUT:
            if ( s_focus == F_TEXT && Editable() && !(SDL_GetModState() & (KMOD_CTRL | KMOD_GUI)) )
                if ( ReportLogic::Append(&s_text, e.text.text, ReportLogic::kTextMax) )
                    s_note = N_FULL;
            if ( s_focus == F_CREDIT && Editable() && !(SDL_GetModState() & (KMOD_CTRL | KMOD_GUI)) )
            {
                // never more than the board's 40 characters, counted with the safe upper bound (ReportLogic::BoardUnits)
                ReportLogic::AppendCredit(&s_credit, e.text.text);
                if ( s_note == N_CREDIT_REFUSED )
                    s_note = N_NONE;
            }
            break;
        case SDL_MOUSEWHEEL:
            // the wheel turns the list only with the pointer over the game's picture (not beside a boxed menu, where
            // the window's own pointer tracking, NC_STACK_winp::PointerInside, has it)
            if ( s_state == ST_LIST && e.wheel.y && !NC_STACK_winp::PointerInside() )
                printf("report box: wheel beside the menu box ignored\n");
            else if ( s_state == ST_LIST && e.wheel.y )
                MoveSel(e.wheel.y > 0 ? -1 : 1);
            break;
        case SDL_MOUSEBUTTONDOWN:
            if ( e.button.button == SDL_BUTTON_LEFT )
                Click(yw, e.button.x, e.button.y);
            break;
        case SDL_CONTROLLERBUTTONDOWN:
            if ( e.cbutton.button == SDL_CONTROLLER_BUTTON_B || e.cbutton.button == SDL_CONTROLLER_BUTTON_BACK )
            {
                if ( s_state == ST_LIST )
                    BackFromList(); // as Esc: back to the box
                else
                    Activate(s_state == ST_SENT || s_state == ST_CANCELLED ? F_CLOSE : F_CANCEL); // as Esc, at once
            }
            break;
        default:
            break;
        }
    }
}

#ifdef UA_TEST_HOOKS
// Dev aid (test builds only, -DUA_TEST_HOOKS; compiled out of release builds): UA_REPORT_AT=<frame>[:menu|:options] opens the box at that frame (as F12,
// the Paused menu row or Options would); UA_REPORT_SCRIPT="<frames after opening>=<step>;..." then drives it as a
// player would (synthetic keys never reach SDL on macOS): type=bug|confusing|idea, text=<UTF-8> (typed), paste=<UTF-8>,
// back=<n> (Backspace), shot=0|1, send, retry, web, cancel, close, snap=<name> (the frame on screen, box included,
// to UA_SHOT_DIR as a PPM), tab, key=<n> (n Backspaces through the key path), esc, quit (the window's close event);
// the name and the list: credit=<UTF-8> (typed into the name field), focus=credit|text|list, list (YOUR REPORTS), refresh,
// forget, open, next, listback, sel=<n>, wheel=<n>, sym=<SDL key name>, click=<x>,<y> (window pixels), hits (the click
// targets of the last frame, to the log).
void DevAid(NC_STACK_ypaworld *yw, bool menuScreen, bool mission)
{
    static int at = -2;
    static std::string how;
    static std::vector<std::pair<int, std::string>> steps;
    static int openedAt = -1;
    static size_t next = 0;
    if ( at == -2 )
    {
        at = -1;
        if ( const char *v = getenv("UA_REPORT_AT") )
        {
            at = atoi(v);
            const char *c = strchr(v, ':');
            how = c ? c + 1 : "key";
        }
        if ( const char *s = getenv("UA_REPORT_SCRIPT") )
        {
            std::string all = s;
            size_t p = 0;
            while ( p < all.size() )
            {
                size_t e = all.find(';', p);
                if ( e == std::string::npos ) e = all.size();
                const std::string item = all.substr(p, e - p);
                const size_t eq = item.find('=');
                if ( eq != std::string::npos )
                    steps.push_back({atoi(item.substr(0, eq).c_str()), item.substr(eq + 1)});
                p = e + 1;
            }
        }
    }
    if ( at < 0 )
        return;
    if ( s_frames == at && s_state == ST_CLOSED )
    {
        printf("report box: dev aid UA_REPORT_AT opens it at frame %d (%s)\n", s_frames, how.c_str());
        if ( how == "menu" || how == "options" )
            Open(yw, how.c_str());
        else if ( how == "sdlkey" )
        {
            // a real F12 press through SDL, the game's input and its hotkey table (as the player's key)
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_KEYDOWN;
            e.key.keysym.scancode = SDL_SCANCODE_F12;
            e.key.keysym.sym = SDLK_F12;
            SDL_PushEvent(&e);
            e.type = SDL_KEYUP;
            SDL_PushEvent(&e);
            return;
        }
        else if ( Available(yw) && (menuScreen || mission) )
        {
            // as the key would
            TInputState fake;
            fake.HotKeyID = kHotkeyId;
            Frame(yw, &fake, menuScreen, mission);
            return;
        }
        openedAt = s_frames;
    }
    if ( openedAt < 0 && s_state != ST_CLOSED )
        openedAt = s_frames;
    if ( openedAt < 0 )
        return;
    while ( next < steps.size() && s_frames - openedAt >= steps[next].first )
    {
        const std::string st = steps[next].second;
        next++;
        const size_t eq = st.find('=');
        const std::string k = st.substr(0, eq), val = eq == std::string::npos ? "" : st.substr(eq + 1);
        printf("report box: dev aid step %s\n", k.c_str());
        if ( k == "type" ) s_type = val == "idea" ? ReportLogic::TYPE_IDEA : val == "confusing" ? ReportLogic::TYPE_CONFUSING : ReportLogic::TYPE_BUG;
        else if ( k == "text" )
        {
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_TEXTINPUT;
            // through the same path as typing, in event-sized pieces
            for (size_t i = 0; i < val.size();)
            {
                size_t n = std::min<size_t>(sizeof(e.text.text) - 5, val.size() - i);
                while ( i + n < val.size() && ((unsigned char)val[i + n] & 0xC0) == 0x80 ) n--;
                memset(e.text.text, 0, sizeof(e.text.text));
                memcpy(e.text.text, val.data() + i, n);
                SDL_PushEvent(&e); // through the game's own event loop and the box's filter, as typing
                i += n;
            }
        }
        else if ( k == "paste" )
        {
            SDL_SetClipboardText(val.c_str());
            Paste();
        }
        else if ( k == "back" || k == "key" )
        {
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_KEYDOWN;
            e.key.keysym.sym = SDLK_BACKSPACE;
            e.key.keysym.scancode = SDL_SCANCODE_BACKSPACE;
            for (int i = 0; i < atoi(val.c_str()); i++)
                SDL_PushEvent(&e);
        }
        else if ( k == "tab" )
        {
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_KEYDOWN;
            e.key.keysym.sym = SDLK_TAB;
            e.key.keysym.scancode = SDL_SCANCODE_TAB;
            SDL_PushEvent(&e);
        }
        else if ( k == "shot" ) s_withShot = val != "0" && s_shotAllowed;
        else if ( k == "credit" ) // the name field: focus it and type, through the same path as typing
        {
            s_focus = F_CREDIT;
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_TEXTINPUT;
            for (size_t i = 0; i < val.size();)
            {
                size_t n = std::min<size_t>(sizeof(e.text.text) - 5, val.size() - i);
                while ( i + n < val.size() && ((unsigned char)val[i + n] & 0xC0) == 0x80 ) n--;
                memset(e.text.text, 0, sizeof(e.text.text));
                memcpy(e.text.text, val.data() + i, n);
                SDL_PushEvent(&e);
                i += n;
            }
        }
        else if ( k == "focus" ) s_focus = val == "credit" ? F_CREDIT : val == "text" ? F_TEXT : val == "list" ? F_LIST : val == "board" ? F_BOARD : s_focus;
        else if ( k == "board" ) Activate(F_BOARD);
        else if ( k == "list" ) Activate(F_LIST);
        else if ( k == "refresh" ) Activate(F_REFRESH);
        else if ( k == "forget" ) Activate(F_FORGET);
        else if ( k == "listback" ) Activate(F_BACK);
        else if ( k == "open" ) Activate(F_OPEN);
        else if ( k == "sel" ) s_sel = atoi(val.c_str());
        else if ( k == "next" ) Activate(F_NEXT);
        else if ( k == "wheel" )
        {
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_MOUSEWHEEL;
            e.wheel.y = atoi(val.c_str());
            SDL_PushEvent(&e);
        }
        else if ( k == "click" ) // a left click at x,y window pixels (as the mouse or TV mode's pad pointer gives it)
        {
            const size_t c = val.find(',');
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_MOUSEBUTTONDOWN;
            e.button.button = SDL_BUTTON_LEFT;
            e.button.x = atoi(val.c_str());
            e.button.y = c == std::string::npos ? 0 : atoi(val.c_str() + c + 1);
            SDL_PushEvent(&e);
            e.type = SDL_MOUSEBUTTONUP;
            SDL_PushEvent(&e);
        }
        else if ( k == "sym" ) // a key by its SDL name (Down, Page Down, Return, Tab, Escape ...), through the box's key path
        {
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_KEYDOWN;
            e.key.keysym.sym = SDL_GetKeyFromName(val.c_str());
            e.key.keysym.scancode = SDL_GetScancodeFromKey(e.key.keysym.sym);
            SDL_PushEvent(&e);
        }
        else if ( k == "hits" ) // the click targets of the last frame, in drawing pixels (to aim "click")
            for (const Hit &h : s_hits)
                printf("report box: hit %d at %d,%d %dx%d\n", h.what, h.x, h.y, h.w, h.h);
        else if ( k == "send" ) Activate(F_SEND);
        else if ( k == "retry" ) Activate(F_RETRY);
        else if ( k == "web" ) Activate(F_WEB);
        else if ( k == "cancel" ) Activate(F_CANCEL);
        else if ( k == "close" ) Activate(F_CLOSE);
        else if ( k == "esc" )
        {
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_KEYDOWN;
            e.key.keysym.sym = SDLK_ESCAPE;
            e.key.keysym.scancode = SDL_SCANCODE_ESCAPE;
            SDL_PushEvent(&e);
        }
        else if ( k == "snap" ) GFX::Engine.SaveScreenshot(val);
        else if ( k == "quit" )
        {
            // the window's close button: the game's normal exit path (a send in flight must not hold it)
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_QUIT;
            SDL_PushEvent(&e);
        }
    }
}
#endif // UA_TEST_HOOKS
} // namespace

void Open(NC_STACK_ypaworld *yw, const char *from)
{
    if ( s_state != ST_CLOSED || !Available(yw) )
        return;
    // never over a question on the menu screens (look choice, keys, resolution, "New to Urban Assault?", the
    // restart offer, the Options / Input questions): the box under it would still be drawn and wait for an answer
    // nobody can give (src/title_boxes.h); F12 works again as soon as it is answered
    if ( yw && yw->_GameShell && !TitleBoxes::FeedbackMayOpen(s_inMission, yw->_GameShell->confirmMode) )
    {
        printf("report box: not opened (%s) while a question is on screen (box %d)\n", from ? from : "key", yw->_GameShell->confirmMode);
        return;
    }
    if ( !s_filterOn )
    {
        System::EventsAddHandler(EventFilter, true); // first: before the game's own input handling
        s_filterOn = true;
    }
    s_from = from ? from : "key";
    s_profile = yw && yw->_GameShell ? yw->_GameShell->UserName : std::string();
    LoadCredit();
    s_recorded = false;
    s_ref = ReportLogic::MakeRef(UsageStats::OsRandom);
    const bool mission = s_inMission;
    s_info = GatherInfo(yw, mission);
    s_mpNote = yw->_isNetGame;
    // All entry points, including the rebound hotkey, get the same editable text.
    // The existing form already shows the version and operating system before sending.
    if ( !mission && s_text.empty() )
        s_text = CoopPage::JoinFeedback(yw);
    s_url = ReportLogic::kBoardUrl; // release builds: always the board
#ifdef UA_TEST_HOOKS
    if ( const char *u = getenv("UA_BOARD_URL") ) // test builds: a local board
        if ( u[0] )
        {
            if ( ReportLogic::UrlAllowed(u) )
                s_url = u;
            else
                printf("report box: UA_BOARD_URL refused (only the board, or http on this machine)\n");
        }
#endif
    s_focus = F_TEXT;
    s_note = s_ref.empty() ? N_NOREF : N_NONE;
    // a screenshot only where the screen cannot show personal text (the Paused menu row: the mission behind it)
    s_shotAllowed = ShotAllowed(yw, mission);
    s_withShot = s_shotAllowed;
    s_thumbRgb.clear();
    s_enc.reset();
    DropThumb();
    s_events.clear();
    s_swallowedButtons = 0;
    SDL_StartTextInput();
    // the screenshot: the frame on screen now has no box; from the Paused menu, a few frames for the menu to go
    if ( s_shotAllowed && s_from == "menu" )
    {
        s_state = ST_CAPTURE;
        s_captureWait = 3;
    }
    else
    {
        if ( s_shotAllowed )
            Capture();
        s_state = ST_EDIT;
    }
    {
        const int16_t k = Input::Engine.GetHotKey(kHotkeyId);
        printf("report box: its key is %s (input.hotkey[%d])\n",
               k > 0 && (size_t)k < Input::Engine.KeyTitle.size() ? Input::Engine.KeyTitle.at(k).c_str() : "none", kHotkeyId);
    }
    printf("report box: opened (%s)%s, screenshot %s\n", s_from.c_str(),
           mission ? (s_mpNote ? ", multiplayer: the battle goes on" : ", the mission waits") : "",
           s_shotAllowed ? "allowed here" : "not on this screen");
}

void Frame(NC_STACK_ypaworld *yw, TInputState *in, bool menuScreen, bool mission)
{
#ifdef UA_TEST_HOOKS
    static const bool devAid = getenv("UA_REPORT_AT") != nullptr;
#else
    const bool devAid = false;
#endif
    s_frames++;
    s_inMission = mission;
    // keeps s_coopSeen current; a co-op page that comes up while the box is open takes the picture away for good
    if ( CoopShotBlocked() && (s_state == ST_CAPTURE || s_state == ST_EDIT) && s_shotAllowed )
    {
        printf("report box: a co-op screen came up: the screenshot is dropped\n");
        s_shotAllowed = false;
        s_withShot = false;
        s_enc.reset();
        s_thumbRgb.clear();
        DropThumb();
    }
    if ( s_state == ST_CLOSED )
    {
#ifdef UA_TEST_HOOKS
        if ( devAid && (in->KbdLastHit || in->HotKeyID >= 0) )
            printf("report box: dev aid: key %d, hotkey %d\n", in->KbdLastHit, in->HotKeyID);
#endif
        // its key, by the hotkey table only: a key the player gave to an earlier action stays that action's
        const bool pressed = in->HotKeyID == kHotkeyId;
        if ( pressed && (menuScreen || mission) && !NC_STACK_winp::LastHitWasRepeat() &&
             !(yw && yw->_GameShell && yw->_GameShell->keyCatchMode) && Available(yw) )
        {
            in->HotKeyID = -1;
            in->KbdLastHit = in->KbdLastDown = Input::KC_NONE;
            Open(yw, "key");
        }
#ifdef UA_TEST_HOOKS
        if ( devAid )
            DevAid(yw, menuScreen, mission);
#endif
        return;
    }

    // the box has the input this frame: nothing reaches the game
    in->KbdLastHit = in->KbdLastDown = Input::KC_NONE;
    in->HotKeyID = -1;
    in->chr = 0;
    in->ClickInf.flag = 0;
    in->ClickInf.selected_btn = NULL;
    in->Buttons = Common::BitMan<32>();
    for (float &s : in->Sliders)
        s = 0.0;

    if ( s_state == ST_CAPTURE )
    {
        if ( --s_captureWait <= 0 )
        {
            // asked again: the screen may have changed while the menu went away
            s_shotAllowed = s_shotAllowed && ShotAllowed(yw, mission);
            s_withShot = s_withShot && s_shotAllowed;
            if ( s_shotAllowed )
                Capture();
            s_state = ST_EDIT;
        }
        return;
    }
#ifdef UA_TEST_HOOKS
    if ( devAid )
        DevAid(yw, menuScreen, mission);
#endif
    (void)devAid;
    HandleEvents(yw);
    if ( s_state == ST_SENDING && s_sendWhenEncoded && (!s_enc || s_enc->done) )
    {
        s_sendWhenEncoded = false;
        s_state = ST_EDIT;
        StartSend();
    }
    if ( s_state == ST_SENDING && s_send && s_send->done )
        SendDone();
    if ( s_state == ST_LIST )
        PollCheck();
}

namespace
{
// the box's frame around `rows` rows: the 1998 window top, then the caller's rows, then BoxEnd
int BoxStart(NC_STACK_ypaworld *yw, CmdStream *box, int rows, int *bxOut, int *bwOut)
{
    const int fh = yw->_fontH, bW = yw->_fontBorderW;
    const int sw = yw->_screenSize.x, sh = yw->_screenSize.y;
    const int bw = std::min(sw - 2 * bW - 4, std::max(sw * 66 / 100, fh * 40));
    const int bh = rows * fh + 2 * yw->_fontBorderH;
    const int bx = (sw - bw) / 2;
    const int by = std::max(0, (sh - bh) / 2);
    box->reserve(8192);
    FontUA::reset_tileset(box, 0);
    FontUA::set_center_xpos(box, bx - sw / 2);
    FontUA::set_center_ypos(box, by - sh / 2);
    FontUA::set_yheight(box, yw->_fontBorderH);
    FontUA::store_s8(box, 'u');
    FontUA::op17(box, bw - bW);
    FontUA::store_s8(box, 'v');
    FontUA::store_s8(box, 'w');
    FontUA::next_line(box);
    *bxOut = bx;
    *bwOut = bw;
    return by + yw->_fontBorderH;
}

void BoxEnd(NC_STACK_ypaworld *yw, CmdStream *box, int bw)
{
    const int bW = yw->_fontBorderW;
    FontUA::reset_tileset(box, 0);
    FontUA::set_yoff(box, yw->_guiTiles[0]->h - yw->_fontBorderH);
    FontUA::store_s8(box, 'x');
    FontUA::op17(box, bw - bW);
    FontUA::store_s8(box, 'y');
    FontUA::store_s8(box, 'z');
    FontUA::set_end(box);
    GFX::Engine.ProcessDrawSeq(*box);
}

// a row of buttons (focus = "> NAME <"); kNone cells stay empty
void ButtonRow(NC_STACK_ypaworld *yw, CmdStream *box, int bx, int y, int inner, const std::vector<std::pair<int, std::string>> &b)
{
    std::vector<Col> c;
    const int w = inner / std::max(1, (int)b.size());
    for (size_t i = 0; i < b.size(); i++)
    {
        const int cw = i + 1 == b.size() ? inner - w * (int)i : w;
        if ( b[i].first < 0 || b[i].second.empty() )
        {
            c.push_back({std::string(), cw, kNormal, true, -1});
            continue;
        }
        const bool f = s_focus == b[i].first;
        c.push_back({f ? "> " + b[i].second + " <" : b[i].second, cw, f ? kHigh : kNormal, true, b[i].first});
    }
    RowCols(yw, box, bx, y, c);
}

std::string FitText(NC_STACK_ypaworld *yw, const std::string &t, int width)
{
    if ( TextW(yw, t) <= width )
        return t;
    std::string s = t;
    while ( !s.empty() && TextW(yw, s + "...") > width )
        ReportLogic::PopCodePoint(&s);
    return s + "...";
}

// "Your reports": the list with its statuses, the selected report's details, and the buttons
void DrawList(NC_STACK_ypaworld *yw)
{
    const int fh = yw->_fontH, bW = yw->_fontBorderW;
    const int sw = yw->_screenSize.x, sh = yw->_screenSize.y;
    const int bwGuess = std::min(sw - 2 * bW - 4, std::max(sw * 66 / 100, fh * 40));
    const int inner = bwGuess - 2 * bW + 1;
    const int textW = inner - 2 * bW;

    std::vector<std::string> info = Wrap(yw, Adv(Locale::ADV_FB_LIST_INFO), textW);
    if ( info.size() > 3 ) info.resize(3);
    // details of the selected report
    std::vector<std::string> detail;
    if ( const ReportList::Entry *e = Selected() )
    {
        std::string d = Fill(Part(Locale::ADV_FB_LIST_DETAIL, 0), LocalDate(e->sent), ReportLogic::ShowRef(e->ref)) + " " +
                        (e->checked ? Fill(Part(Locale::ADV_FB_LIST_DETAIL, 1), LocalDate(e->checked)) : Part(Locale::ADV_FB_LIST_DETAIL, 2));
        detail = Wrap(yw, d, textW);
        const std::string page = SelectedPage();
        if ( !page.empty() )
            for (const std::string &l : Wrap(yw, Fill(Part(Locale::ADV_FB_LIST_DETAIL, 3), page), textW))
                detail.push_back(l);
    }
    if ( detail.size() > 3 ) detail.resize(3);
    while ( detail.size() < 2 ) detail.push_back(std::string());
    // the line about asking, and notes
    std::string msg;
    switch ( s_listMsg )
    {
    case LM_ASKING: msg = Fill(Part(Locale::ADV_FB_LIST_CHECK, 0), std::to_string(std::min(s_checkTotal, s_checkDone + 1)), std::to_string(s_checkTotal)); break;
    case LM_DONE: msg = Part(Locale::ADV_FB_LIST_CHECK, 1); break;
    case LM_NOANSWER: msg = Part(Locale::ADV_FB_LIST_CHECK, 2); break;
    case LM_WAIT:
    {
        const int64_t left = WaitLeft();
        msg = Fill(Part(Locale::ADV_FB_LIST_CHECK, 3), std::to_string(std::max<int64_t>(1, (left + 59) / 60)));
        break;
    }
    case LM_NOTHING: msg = Part(Locale::ADV_FB_LIST_CHECK, 4); break;
    default: break;
    }
    std::string note;
    switch ( s_listNote )
    {
    case LN_NOTSAVED: note = Part(Locale::ADV_FB_LIST_NOTES, 0); break;
    case LN_NOTDELETED: note = Part(Locale::ADV_FB_LIST_NOTES, 1); break;
    case LN_DELETED: note = Part(Locale::ADV_FB_LIST_NOTES, 2); break;
    case LN_DAMAGED: note = Part(Locale::ADV_FB_LIST_NOTES, 3); break;
    case LN_OPENED: note = Part(Locale::ADV_FB_LIST_DETAIL, 4); break;
    case LN_NOTOPENED: note = Fill(Part(Locale::ADV_FB_LIST_DETAIL, 5), s_notOpenedUrl); break;
    default: break;
    }
    const std::string status = msg.empty() ? note : note.empty() ? msg : msg + " " + note;
    std::vector<std::string> statusLines = status.empty() ? std::vector<std::string>(1) : Wrap(yw, status, textW);
    if ( statusLines.size() > 3 ) statusLines.resize(3);

    // rows: title, info, heads, the reports, details, status, two button rows
    const int fixed = 1 + (int)info.size() + 1 + (int)detail.size() + (int)statusLines.size() + 2;
    const int maxRows = (sh - 2 * yw->_fontBorderH - 4) / fh - 1;
    const int n = (int)s_list.entries.size();
    const int listRows = std::max(1, std::min(10, maxRows - fixed));
    s_rowsShown = listRows;
    if ( s_sel >= n ) s_sel = std::max(0, n - 1);
    const int pages = std::max(1, (n + listRows - 1) / listRows);
    const int page = s_sel / listRows;

    CmdStream box;
    int bx = 0, bw = 0;
    int y = BoxStart(yw, &box, fixed + listRows, &bx, &bw);
    s_hits.clear();
    RowCols(yw, &box, bx, y, {{Adv(Locale::ADV_FB_LIST_TITLE), inner, kTitle, true, -1}});
    y += fh;
    for (const std::string &l : info)
    {
        RowCols(yw, &box, bx, y, {{l, inner, kDim, false, -1}});
        y += fh;
    }
    // columns: date | kind: first words | status
    const int c1 = std::max(TextW(yw, ">2026-11-27 ") + 2 * bW, TextW(yw, Part(Locale::ADV_FB_LIST_COLS, 0) + " ") + 2 * bW);
    const int c3 = inner * 40 / 100;
    const int c2 = inner - c1 - c3;
    RowCols(yw, &box, bx, y, {{Part(Locale::ADV_FB_LIST_COLS, 0), c1, kTitle, false, -1},
                              {Part(Locale::ADV_FB_LIST_COLS, 1), c2, kTitle, false, -1},
                              {Part(Locale::ADV_FB_LIST_COLS, 2), c3, kTitle, false, -1}});
    y += fh;
    for (int r = 0; r < listRows; r++)
    {
        const int i = page * listRows + r;
        if ( n == 0 && r == 0 )
            RowCols(yw, &box, bx, y, {{Adv(Locale::ADV_FB_LIST_EMPTY), inner, kDim, false, -1}});
        else if ( i < n )
        {
            const ReportList::Entry &e = s_list.entries[i];
            const bool sel = i == s_sel;
            const int clr = sel ? kHigh : kNormal;
            const std::string words = Part(Locale::ADV_FB_TYPES, e.type) + ": " + e.words;
            std::string st = StatusText(e, false);
            if ( TextW(yw, st) > c3 - 2 * bW )
                st = StatusText(e, true);
            RowCols(yw, &box, bx, y, {{(sel ? ">" : " ") + LocalDate(e.sent), c1, clr, false, kRowHit + i},
                                      {FitText(yw, words, c2 - 2 * bW), c2, clr, false, kRowHit + i},
                                      {FitText(yw, st, c3 - 2 * bW), c3, clr, false, kRowHit + i}});
        }
        else
            RowCols(yw, &box, bx, y, {{std::string(), inner, kNormal, false, -1}});
        y += fh;
    }
    for (const std::string &l : detail)
    {
        RowCols(yw, &box, bx, y, {{l, inner, kNormal, false, -1}});
        y += fh;
    }
    for (const std::string &l : statusLines)
    {
        RowCols(yw, &box, bx, y, {{l, inner, kHigh, false, -1}});
        y += fh;
    }
    auto btn = [](int i) { return Part(Locale::ADV_FB_LIST_BUTTONS, i); };
    const std::string pageText = pages > 1 ? std::to_string(page + 1) + "/" + std::to_string(pages) : std::string();
    ButtonRow(yw, &box, bx, y, inner, {{pages > 1 && page > 0 ? F_PREV : -1, btn(4)},
                                        {SelectedPage().empty() ? -1 : F_OPEN, btn(1)},
                                        {pages > 1 && page + 1 < pages ? F_NEXT : -1, btn(5) + (pageText.empty() ? "" : " " + pageText)}});
    y += fh;
    ButtonRow(yw, &box, bx, y, inner, {{s_check ? -1 : F_REFRESH, btn(0)},
                                        {n ? F_FORGET : -1, s_forgetArmed ? Fill(btn(6), std::to_string(n)) : btn(2)},
                                        {F_BACK, btn(3)}});
    y += fh;
    BoxEnd(yw, &box, bw);
}
} // namespace

void Draw(NC_STACK_ypaworld *yw)
{
    if ( s_state == ST_LIST && yw && yw->_guiTiles[0] )
    {
        DrawList(yw);
        return;
    }
    if ( s_state == ST_CLOSED || s_state == ST_CAPTURE || !yw || !yw->_guiTiles[0] )
        return;
    s_hits.clear();
    const int fh = yw->_fontH, bW = yw->_fontBorderW;
    const int sw = yw->_screenSize.x, sh = yw->_screenSize.y;
    const int bw = std::min(sw - 2 * bW - 4, std::max(sw * 66 / 100, fh * 40));
    const int inner = bw - 2 * bW + 1;
    const bool edit = Editable();

    // rows
    // the fields without the picture's bytes (no base64 work per frame): SentLines adds the picture's own line
    const std::vector<ReportLogic::Field> fields = ReportLogic::Fields(s_ref.empty() ? std::string(16, 'a') : s_ref, s_type,
                                                                       ReportLogic::TextOk(s_text) ? s_text : std::string("..."),
                                                                       s_credit, s_info, nullptr);
    const std::vector<std::pair<std::string, std::string>> sent = SentLines(fields);
    const int sentRows = ((int)sent.size() + 1) / 2;
    std::vector<std::string> privacy = Wrap(yw, Adv(Locale::ADV_FB_PRIVACY), inner - 2 * bW);
    std::string status;
    int statusColor = kNormal;
    if ( s_state == ST_SENDING ) status = Adv(Locale::ADV_FB_SENDING);
    else if ( s_state == ST_CANCELLED ) { status = Part(Locale::ADV_FB_NOTES, 5); statusColor = kHigh; }
    else if ( s_state == ST_SENT )
    {
        status = Fill(Part(Locale::ADV_FB_SENT, s_answer.ShotLost() || s_shotDropped ? 1 : 0), ReportLogic::ShowRef(s_ref));
        status += " " + (s_recorded ? Adv(Locale::ADV_FB_SENT_LISTED) : Part(Locale::ADV_FB_LIST_NOTES, 0));
        statusColor = kHigh;
    }
    else if ( s_state == ST_FAILED )
    {
        // the closed message says itself that the words are kept
        // a refused name: only its own words (the note below); the report and the words are kept
        status = s_note == N_CREDIT_REFUSED ? Part(Locale::ADV_FB_NOTES, 0)
                 : FailText() + (s_outcome == ReportLogic::OUT_CLOSED ? std::string() : " " + Part(Locale::ADV_FB_NOTES, 0));
        statusColor = kHigh;
    }
    if ( s_note != N_NONE )
        status = status.empty() ? NoteText() : status + " " + NoteText();
    if ( s_inMission && s_mpNote && status.empty() )
        status = Part(Locale::ADV_FB_NOTES, 2);
    std::vector<std::string> statusLines = status.empty() ? std::vector<std::string>() : Wrap(yw, status, inner - 2 * bW);
    if ( statusLines.size() > 3 ) statusLines.resize(3);
    if ( privacy.size() > 4 ) privacy.resize(4); // the longest translations need four rows in the 1998 look at 640x480
    // the name to credit: its row and the line beside it (public only if kept; empty = no name)
    std::vector<std::string> creditNote = Wrap(yw, Adv(Locale::ADV_FB_CREDIT_NOTE), inner - 2 * bW);
    if ( creditNote.size() > 3 ) creditNote.resize(3);

    // "See the board" under the buttons: the button and what the board is on one row, or the words on a row of their own
    // when both do not fit (the longer translations at 640x480)
    const bool boardRow = s_state == ST_EDIT || s_state == ST_FAILED || s_state == ST_SENT;
    const std::string boardName = Adv(Locale::ADV_FB_BOARD);
    const int boardNameW = std::min(inner / 2, TextW(yw, "> " + boardName + " <") + 3 * bW);
    std::vector<std::string> boardWhat;
    if ( boardRow )
    {
        const std::string what = Adv(Locale::ADV_FB_BOARD_WHAT);
        if ( TextW(yw, " " + what) <= inner - boardNameW - 2 * bW )
            boardWhat.push_back(" " + what);
        else
        {
            boardWhat.push_back(std::string());
            for (const std::string &l : Wrap(yw, what, inner - 2 * bW))
                boardWhat.push_back(l);
            if ( boardWhat.size() > 3 ) boardWhat.resize(3);
        }
    }
    const int boardRows = boardRow ? (int)boardWhat.size() : 0;

    // rows available: title, kind, prompt, text lines, name, its note, shot, head, sent rows, privacy, status, buttons, board
    const int fixed = 1 + 1 + 1 + 1 + (int)creditNote.size() + 1 + 1 + sentRows + (int)privacy.size() +
                      std::max(1, (int)statusLines.size()) + 1 + boardRows;
    const int maxRows = (sh - 2 * yw->_fontBorderH - 4) / fh - 1;
    const int textRows = std::max(1, std::min(5, maxRows - fixed));
    const int rows = fixed + textRows;
    const int bh = rows * fh + 2 * yw->_fontBorderH;
    const int bx = (sw - bw) / 2;
    const int by = std::max(0, (sh - bh) / 2);

    CmdStream box;
    box.reserve(8192);
    FontUA::reset_tileset(&box, 0);
    FontUA::set_center_xpos(&box, bx - sw / 2);
    FontUA::set_center_ypos(&box, by - sh / 2);
    FontUA::set_yheight(&box, yw->_fontBorderH);
    FontUA::store_s8(&box, 'u');
    FontUA::op17(&box, bw - bW);
    FontUA::store_s8(&box, 'v');
    FontUA::store_s8(&box, 'w');
    FontUA::next_line(&box);
    int y = by + yw->_fontBorderH;

    // title
    {
        std::string t = Adv(Locale::ADV_FB_TITLE);
        RowCols(yw, &box, bx, y, {{t, inner, kTitle, true, -1}});
        y += fh;
    }
    // kind: [Bug] [Confusing] [Idea]
    {
        const int lw = inner / 4;
        const int tw = (inner - lw) / 3;
        std::vector<Col> c;
        c.push_back({Part(Locale::ADV_FB_LABELS, 0) + ":", lw, s_focus == F_TYPE && edit ? kHigh : kNormal, false, F_TYPE});
        for (int t = 0; t < 3; t++)
        {
            const bool on = s_type == t;
            const std::string name = Part(Locale::ADV_FB_TYPES, t);
            c.push_back({on ? "[ " + name + " ]" : name, t == 2 ? inner - lw - 2 * tw : tw, on ? kHigh : kDim, true, 100 + t});
        }
        RowCols(yw, &box, bx, y, c);
        y += fh;
    }
    // prompt with the count
    {
        const std::string p = Fill(Adv(Locale::ADV_FB_PROMPT), std::to_string(ReportLogic::Utf16Length(s_text)),
                                   std::to_string(ReportLogic::kTextMax));
        RowCols(yw, &box, bx, y, {{p, inner, s_focus == F_TEXT && edit ? kHigh : kNormal, false, F_TEXT}});
        y += fh;
    }
    // the text (last lines when longer), caret at its end
    {
        const bool caret = s_focus == F_TEXT && edit && (SDL_GetTicks() / 500) % 2 == 0;
        std::vector<std::string> lines = Wrap(yw, s_text + (caret ? "_" : " "), inner - 3 * bW);
        const size_t first = lines.size() > (size_t)textRows ? lines.size() - textRows : 0;
        for (int r = 0; r < textRows; r++)
        {
            const size_t i = first + r;
            RowCols(yw, &box, bx, y, {{" " + (i < lines.size() ? lines[i] : std::string()), inner, kHigh, false, F_TEXT}});
            y += fh;
        }
    }
    // name to credit (one line) and what happens to it
    {
        const std::string label = Adv(Locale::ADV_FB_CREDIT);
        const int lw = std::min(inner / 2, TextW(yw, label) + 3 * bW);
        const bool caret = s_focus == F_CREDIT && edit && (SDL_GetTicks() / 500) % 2 == 0;
        const bool f = s_focus == F_CREDIT && edit;
        RowCols(yw, &box, bx, y, {{label, lw, f ? kHigh : kNormal, false, F_CREDIT},
                                  {FitText(yw, " " + s_credit + (caret ? "_" : ""), inner - lw - 2 * bW), inner - lw, kHigh, false, F_CREDIT}});
        y += fh;
        for (const std::string &l : creditNote)
        {
            RowCols(yw, &box, bx, y, {{l, inner, kDim, false, -1}});
            y += fh;
        }
    }
    // include a screenshot
    {
        if ( s_shotAllowed )
        {
            const std::string mark = s_withShot ? "[X] " : "[  ] ";
            RowCols(yw, &box, bx, y, {{mark + Adv(Locale::ADV_FB_SHOT), inner, s_focus == F_SHOT && edit ? kHigh : kNormal, false, F_SHOT}});
        }
        else // off and not changeable here, with the reason
            RowCols(yw, &box, bx, y, {{"[  ] " + Part(Locale::ADV_FB_VALUES, 5), inner, kDim, false, -1}});
        y += fh;
    }
    // what is sent: two columns of "label: value", the thumbnail on the right
    int thumbX = 0, thumbY = 0, thumbW = 0, thumbH = 0;
    {
        RowCols(yw, &box, bx, y, {{Adv(Locale::ADV_FB_SENT_HEAD), inner, kTitle, false, -1}});
        y += fh;
        const bool showThumb = ShotState() == 3;
        if ( showThumb )
        {
            const int pw = s_enc->shot.w, ph = s_enc->shot.h;
            thumbH = sentRows * fh - 2;
            thumbW = std::min(inner * 28 / 100, thumbH * pw / std::max(1, ph));
            thumbH = std::min(thumbH, thumbW * ph / std::max(1, pw));
        }
        const int area = inner - (showThumb ? thumbW + 2 * bW : 0);
        const int c1 = area / 2, c2 = area - c1;
        thumbX = bx + bW + area + bW;
        thumbY = y + 1;
        for (int r = 0; r < sentRows; r++)
        {
            std::vector<Col> c;
            for (int k = 0; k < 2; k++)
            {
                const size_t i = (size_t)(r + k * sentRows);
                const std::string t = i < sent.size() ? sent[i].first + ": " + sent[i].second : std::string();
                // the left column never runs into the right one (a long name to credit); the right one as before
                c.push_back({k ? t : FitText(yw, t, c1 - 2 * bW), k ? c2 : c1, kNormal, false, -1});
            }
            if ( showThumb )
                c.push_back({std::string(), inner - area, kNormal, false, -1});
            RowCols(yw, &box, bx, y, c);
            y += fh;
        }
    }
    // privacy line(s)
    for (const std::string &l : privacy)
    {
        RowCols(yw, &box, bx, y, {{l, inner, kDim, false, -1}});
        y += fh;
    }
    // status
    if ( statusLines.empty() )
    {
        RowCols(yw, &box, bx, y, {{std::string(), inner, kNormal, false, -1}});
        y += fh;
    }
    for (const std::string &l : statusLines)
    {
        RowCols(yw, &box, bx, y, {{l, inner, statusColor, false, -1}});
        y += fh;
    }
    // buttons
    {
        std::vector<int> b;
        if ( s_state == ST_EDIT ) b = {F_SEND, F_LIST, F_CANCEL};
        else if ( s_state == ST_FAILED ) b = {F_RETRY, F_WEB, F_CANCEL};
        else if ( s_state == ST_SENDING ) b = {F_CANCEL};
        else if ( s_state == ST_SENT ) b = {F_CLOSE, F_LIST};
        else if ( s_state == ST_CANCELLED ) b = {F_CLOSE};
        std::vector<Col> c;
        if ( b.empty() )
            c.push_back({std::string(), inner, kNormal, true, -1});
        else
        {
            const int w = inner / (int)b.size();
            for (size_t i = 0; i < b.size(); i++)
            {
                const int part = b[i] == F_SEND ? 0 : b[i] == F_CANCEL ? 1 : b[i] == F_RETRY ? 2 : b[i] == F_WEB ? 3 : 4;
                const std::string name = b[i] == F_LIST ? Adv(Locale::ADV_FB_LIST_BTN) : Part(Locale::ADV_FB_BUTTONS, part);
                const bool f = s_focus == b[i];
                c.push_back({f ? "> " + name + " <" : name, i + 1 == b.size() ? inner - w * (int)i : w, f ? kHigh : kNormal, true, b[i]});
            }
        }
        RowCols(yw, &box, bx, y, c);
        y += fh;
    }
    // see the board (a click anywhere on it opens it)
    for (size_t i = 0; i < boardWhat.size(); i++)
    {
        const bool f = s_focus == F_BOARD;
        if ( i == 0 )
            RowCols(yw, &box, bx, y, {{f ? "> " + boardName + " <" : boardName, boardNameW, f ? kHigh : kNormal, true, F_BOARD},
                                      {FitText(yw, boardWhat[0], inner - boardNameW - 2 * bW), inner - boardNameW, kDim, false, F_BOARD}});
        else
            RowCols(yw, &box, bx, y, {{boardWhat[i], inner, kDim, false, F_BOARD}});
        y += fh;
    }
    FontUA::reset_tileset(&box, 0);
    FontUA::set_yoff(&box, yw->_guiTiles[0]->h - yw->_fontBorderH);
    FontUA::store_s8(&box, 'x');
    FontUA::op17(&box, bw - bW);
    FontUA::store_s8(&box, 'y');
    FontUA::store_s8(&box, 'z');
    FontUA::set_end(&box);
    GFX::Engine.ProcessDrawSeq(box);

    // the thumbnail over its empty cells
    if ( thumbW > 4 && thumbH > 4 )
    {
        MakeThumb(thumbW, thumbH);
        SDL_Surface *scr = GFX::Engine.Screen();
        if ( s_thumb && scr )
        {
            const int n = s_thumbScale;
            SDL_Rect d = {thumbX * n, thumbY * n, thumbW * n, thumbH * n};
            SDL_BlitSurface(s_thumb, NULL, scr, &d);
            GFX::Engine.MarkScreen(thumbX * n, thumbY * n, thumbW * n, thumbH * n);
        }
    }
}

void Shutdown()
{
    // a status round still running is cancelled too: its curl child is killed within ~50 ms; up to 300 ms for it
    if ( s_check )
    {
        StopCheck(); // cancels, waits up to 300 ms, applies and writes what the round left (a wait included)
        printf("report list: closing during a status check: cancelled (%s)\n", s_oldCheck ? "still stopping" : "stopped");
    }
    if ( s_oldCheck )
    {
        const ReportCheck::Taken t = s_oldCheck->Stop(300);
        ApplyTaken(t, s_oldCheckProfile, false); // written to that profile's file
        s_oldCheck.reset();
    }
    // the game is closing (or restarting): a request still running is cancelled; up to 300 ms for it to stop
    std::shared_ptr<SendJob> job = s_send;
    if ( !job )
        return;
    job->cancel = true;
    for (int i = 0; i < 30 && !job->done; i++)
        SDL_Delay(10);
    printf("report box: closing during a send: cancelled (%s)\n", job->done ? "stopped" : "still stopping");
}

} // namespace ReportBox
