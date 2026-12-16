// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the host's
// campaign map on every player's screen (only the host's click chooses, the guests see the host's region with the
// normal hover sound) and the briefing video started on the guests with the host's. See src/coop_map.h for what is
// done differently and why.
#include "coop_map.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>

#include "includes.h"
#include "coop_campaign.h"
#include "coop_combat.h"
#include "coop_chat.h"
#include "coop_manifest_net.h"
#include "coop_difficulty_game.h"
#include "station_flight_game.h"
#include "station_turn_game.h"
#include "coop_control.h"
#include "coop_flow_net.h"
#include "coop_page.h"
#include "coop_save_net.h"
#include "coop_tactical.h"
#include "font.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "net_shared.h"
#include "pad_remap.h"
#include "system/inivals.h"
#include "system/movie.h"
#include "system/sound.h"
#include "utils.h"
#include "windp.h"
#include "winp.h"
#include "yw.h"
#include "campaign_ui.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "button.h"

namespace CoopMap
{
namespace
{

void Log(const std::string &s)
{
    printf("[MAP] %s\n", s.c_str());
    fflush(stdout);
}

uint32_t Now() { return SDL_GetTicks(); }

std::string Adv(int id) { return Locale::Text::Advanced(id); }

// ---- this computer's state ----
bool s_registered = false;
bool s_onMap = false;             // the shared map screen is shown here
bool s_firstFrame = false;        // the map screen's first frame here (its pictures are checked then)
std::string s_panelCampaign;      // the campaign line the panel was laid out with
// the host
bool s_hostOpen = false;          // the host has the map open for everyone (until it closes it or the session ends)
uint32_t s_hostEnd = 0;           // the host: the mission end its lobby came back from (its maps name it)
MapState s_built;                 // the snapshot as last built from the host's campaign table
uint32_t s_ackRev[kSeats] = {0};  // the snapshot revision each guest binding has confirmed ...
uint32_t s_ackGen[kSeats] = {0};  // ... for that binding
uint32_t s_sentAt[kSeats] = {0};  // wall ms the snapshot last went to that seat
uint32_t s_sentRev[kSeats] = {0}; // ... and its revision
uint8_t s_seatStateSeen[kSeats] = {0};
bool s_returnedSeen[kSeats] = {false};
uint32_t s_pointerSent = 0;       // wall ms of the last pointer state sent
uint16_t s_pointerHoverSent = 0;
uint32_t s_pointerSeq = 0;        // the host: the pointer states' sample number
// both
View s_view;                      // what the shared map shows (the host: its own table; a guest: the host's snapshot)
PointerTable s_pointers;
uint32_t s_ownCampaign = 0;       // this computer's campaign identity
bool s_campaignKnown = false;
Layout s_ownLayout;               // this computer's map picture layout (known once the map screen was up here)
bool s_layoutKnown = false;
// a guest
bool s_guestOptOut = false;       // Esc on the map: the lobby page instead, until it opens the map again, the host
                                  // opens it anew or a won mission brings everyone back to it
bool s_foreign = false;           // the host's campaign or map layout is not this computer's
bool s_noPictures = false;        // this computer lacks the map's pictures
bool s_toldWhy = false;           // ... and was told so (once per session)
int s_refuseText = 0;             // a refusal of the host's map not yet shown (it waits for the lobby's own frame)
uint32_t s_ptrSentAt = 0;         // wall ms this guest's pointer last went out ...
uint16_t s_ptrX = 0, s_ptrY = 0;  // ... with this position
uint8_t s_ptrIn = 0;
uint16_t s_ptrSeq = 0;            // this computer's pointer sample number
uint32_t s_ptrStateSeq = 0;       // a guest: the host's last pointer state number taken (for s_ptrStateRev)
uint32_t s_ptrStateRev = 0;
uint16_t s_lastHoverHeard = 0;    // the host's hover last drawn (the hover sound when it changes)
// the map picture's regions (from its mask, independent of anybody's region states)
Common::FRect s_rect[kRegions];
int s_cx[kRegions], s_cy[kRegions];  // each region's centre (logical screen thousandths)
bool s_rectsFor = false;
const void *s_rectsMask = nullptr;
// the host's hover on its own map (0 none)
uint16_t s_hover = 0;
uint16_t s_hoverNameFor = 0xffff;
std::string s_hoverName;
CmdStream s_cmd;

// ---- the briefing ----
struct HostBrief
{
    uint8_t id = 0;
    uint32_t level = 0;
    uint32_t openSerial = 0;
    uint32_t selectionRev = 0;
    uint32_t stateRev = 0;
    uint16_t movie = 0;
    uint8_t video = VS_NONE;
    uint16_t restarts = 0;
    uint16_t sentPage = 0xffff;
    uint8_t sentVideo = 0xff;
    uint16_t sentRestarts = 0xffff;
    int sentStage = -2, sentElement = -3;
    uint32_t sentAt = 0;
    PageCounter pages;
} s_hb;
BriefFollow s_follow;             // a guest: the host's briefing state for the open it shows
uint32_t s_shownSerial = 0;       // a guest: the open serial of the briefing on its screen (0: none shown)
PageCounter s_guestPages;         // a guest: its own briefing's page count
bool s_localMovieDone = false;    // a guest: the host's video was played here (or found missing) for this briefing
bool s_noVideo = false;           // ... it was missing here
uint32_t s_noVideoAt = 0;
bool s_held = false;              // a guest's briefing waits for the host's video to end (it skipped its own copy)
bool s_briefHold = false;         // a guest's briefing holds on the host's page this frame (its clock goes no further)
bool s_holdLogged = false;        // ... as last logged
bool s_inMovie = false;           // a video plays now (inside the movie player's loop)
uint32_t s_movieIndex = 0;        // briefing videos started in this run
NC_STACK_ypaworld *s_yw = nullptr;

int MySeat()
{
    if ( g_netShared.Host() )
        return NetSeats::kHostSeat;
    return NetSeats::SeatOfWire(g_netShared.mySeat);
}

uint32_t GenOf(int seat)
{
    if ( seat < 0 || seat >= kSeats )
        return 0;
    const NetSeats::Slot &s = g_netShared.table.slots[seat];
    return (s.state == NetSeats::FREE || s.state == NetSeats::LEAVING) ? 0 : s.generation;
}

uint32_t OwnCampaign(NC_STACK_ypaworld *yw)
{
    if ( !s_campaignKnown )
    {
        CampaignId c;
        for ( int i = 1; i < kRegions; i++ )
        {
            const std::string &d = yw->_globalMapRegions.MapRegions[i].MapDirectory;
            c.Add(i, d.data(), d.size());
        }
        s_ownCampaign = c.Value();
        s_campaignKnown = true;
    }
    return s_ownCampaign;
}

bool HasMission(NC_STACK_ypaworld *yw, int r)
{
    return r > 0 && r < kRegions && !yw->_globalMapRegions.MapRegions[r].MapDirectory.empty();
}

// a region this computer's map picture shows (selection and hover of other regions are never drawn)
bool OnPicture(int r)
{
    return r > 0 && r < kRegions && !s_rect[r].IsEmpty();
}

bool PicturesThere(NC_STACK_ypaworld *yw)
{
    const TMapRegionsNet &g = yw->_globalMapRegions;
    return g.MenuImage && g.MaskImage && g.RolloverImage && g.FinishedImage && g.EnabledImage;
}

// the host's snapshot from its own campaign table
void BuildHost(NC_STACK_ypaworld *yw, MapState *m)
{
    m->campaign = OwnCampaign(yw);
    m->selectionRev = g_netShared.selectionRev;
    m->action = s_hostOpen ? ACT_MAP : ACT_LOBBY;
    m->endSerial = s_hostEnd;
    m->status[0] = 0;
    for ( int i = 1; i < kRegions; i++ )
    {
        const int st = yw->_globalMapRegions.MapRegions[i].Status;
        m->status[i] = (st >= 0 && st <= ST_NETWORK) ? (uint8_t)st : ST_NONE;
    }
    const int sel = CoopPage::LobbyMission();
    m->selected = (sel > 0 && sel < kRegions && Playable(m->status[sel])) ? (uint16_t)sel : 0;
    m->layout.Clear();
    if ( s_layoutKnown )
        m->layout = s_ownLayout;
}

void SendStateTo(NC_STACK_ypaworld *yw, int seat, uint32_t now)
{
    static uint8_t b[kMapStateMax];
    const size_t n = EncodeMapState(s_built, b);
    if ( CoopControl::SendToSeat(yw, seat, CK_MAP_STATE, b, (uint16_t)n, true) )
    {
        const bool again = s_sentRev[seat] == s_built.mapRev;
        s_sentRev[seat] = s_built.mapRev;
        s_sentAt[seat] = now ? now : 1;
        Log(fmt::sprintf("host: map %u (%s, mission %d, layout %d) to seat %d%s", s_built.mapRev,
                         s_built.action == ACT_MAP ? "open" : "closed", (int)s_built.selected, s_built.layout.count, seat,
                         again ? " again (not confirmed yet)" : ""));
    }
}

// ---- screens ----
void ComputeRects(NC_STACK_ypaworld *yw)
{
    NC_STACK_bitmap *mask = yw->_globalMapRegions.MaskImage;
    if ( s_rectsFor && s_rectsMask == mask )
        return;
    for ( Common::FRect &r : s_rect )
        r = Common::FRect();
    s_rectsFor = true;
    s_rectsMask = mask;
    if ( !mask )
        return;
    ResBitmap *bm = mask->GetBitmap();
    if ( !bm || !bm->swTex || bm->width <= 0 || bm->height <= 0 )
        return;
    static int l[kRegions], t[kRegions], r[kRegions], b[kRegions];
    static long long sx[kRegions], sy[kRegions], n[kRegions];
    for ( int i = 0; i < kRegions; i++ )
    {
        l[i] = t[i] = 1 << 30;
        r[i] = b[i] = -1;
        sx[i] = sy[i] = n[i] = 0;
    }
    SDL_LockSurface(bm->swTex);
    for ( int y = 0; y < bm->height; y++ )
    {
        const uint8_t *ln = (const uint8_t *)bm->swTex->pixels + y * bm->swTex->pitch;
        for ( int x = 0; x < bm->width; x++ )
        {
            const int i = ln[x];
            l[i] = std::min(l[i], x);
            r[i] = std::max(r[i], x);
            t[i] = std::min(t[i], y);
            b[i] = std::max(b[i], y);
            sx[i] += x;
            sy[i] += y;
            n[i]++;
        }
    }
    SDL_UnlockSurface(bm->swTex);
    s_ownLayout.Clear();
    for ( int i = 1; i < kRegions; i++ )
    {
        if ( r[i] < 0 )
            continue;
        s_rect[i].left = 2.0f * l[i] / bm->width - 1.0f;
        s_rect[i].right = 2.0f * r[i] / bm->width - 1.0f;
        s_rect[i].top = 2.0f * t[i] / bm->height - 1.0f;
        s_rect[i].bottom = 2.0f * b[i] / bm->height - 1.0f;
        const long long mx = sx[i] / n[i], my = sy[i] / n[i];
        s_cx[i] = (int)((mx * 2 + 1) * 1000 / (2 * bm->width));
        s_cy[i] = (int)((my * 2 + 1) * 1000 / (2 * bm->height));
        // the layout lists the regions of the campaign table (the network-only ones and holes are not compared)
        const int st = yw->_globalMapRegions.MapRegions[i].Status;
        if ( !yw->_globalMapRegions.MapRegions[i].MapDirectory.empty() && st != ST_NETWORK )
            s_ownLayout.Add(i, (int)(mx * 256 / bm->width), (int)(my * 256 / bm->height));
    }
    s_layoutKnown = true;
}

void EnterScreen(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    CoopPage::HidePanel(yw);
    u->titel_button->HideScreen();
    u->sub_bar_button->ShowScreen();
    u->EnvMode = ENVMODE_SINGLEPLAY;
    u->DevEnvModePending = true;   // the map's pictures load as when the campaign map opens
    yw->_levelInfo.State = TLevelInfo::STATE_MENU;
    yw->_briefScreen.Stage = TBriefengScreen::STAGE_NONE;
    NC_STACK_winp::SetPadPage(true);   // the pad's buttons are the map's (MapFrame), not the bindings'
    s_onMap = true;
    s_firstFrame = true;
    s_rectsFor = false;
    s_lastHoverHeard = 0;
    s_ptrSentAt = 0;
    Log(std::string("the shared campaign map is shown (") + (g_netShared.Host() ? "host" : "guest") + ")");
}

void LeaveScreen(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    s_onMap = false;
    u->sub_bar_button->HideScreen();
    u->titel_button->ShowScreen();
    u->EnvMode = ENVMODE_TITLE;
    // the title's pictures load again next frame (this can run from inside the map's own frame, after the shell looked
    // for a mode change; the map mode's pictures may even be gone when one of them was missing here)
    u->DevEnvModePending = true;
    NC_STACK_winp::SetPadPage(false);
    CoopPage::ShowPanel(yw);
    Log("the shared campaign map is closed here: the lobby page");
}

// ---- drawing ----
int TextW(NC_STACK_ypaworld *yw, const std::string &s)
{
    const int w = GFX::Engine.TextWidth(s);
    return w >= 0 ? w : yw->_guiTiles[15]->GetWidth(s);
}

// a text at (x, y) of the logical screen, with a dark copy one pixel below and right (readable on the map picture)
void Text(NC_STACK_ypaworld *yw, CmdStream *c, int x, int y, int w, uint8_t r, uint8_t g, uint8_t b, const std::string &s)
{
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    for ( int pass = 0; pass < 2; pass++ )
    {
        FontUA::select_tileset(c, 15);
        FontUA::set_center_xpos(c, (int16_t)(x + (pass ? 0 : 1) - W / 2));
        FontUA::set_center_ypos(c, (int16_t)(y + (pass ? 0 : 1) - H / 2));
        if ( pass )
            FontUA::set_txtColor(c, r, g, b);
        else
            FontUA::set_txtColor(c, 0, 0, 0);
        FontUA::FormateClippedText(yw->_guiTiles[15], c, s, std::max(1, w), ' ');
    }
}

void Line(NC_STACK_ypaworld *yw, int x1, int y1, int x2, int y2)
{
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    GFX::Engine.raster_func201(Common::Line(Common::Point(x1 - W / 2, y1 - H / 2), Common::Point(x2 - W / 2, y2 - H / 2)));
}

// a pointer: an arrow with its tip at (x, y), dark outline, in the seat's colour
void Arrow(NC_STACK_ypaworld *yw, int x, int y, const CoopTactical::Rgb &c)
{
    const int s = std::max(8, yw->_fontH);
    for ( int pass = 0; pass < 2; pass++ )
    {
        SDL_Color k;
        k.a = 255;
        if ( pass == 0 )
            k.r = k.g = k.b = 0;
        else
        {
            k.r = c.r;
            k.g = c.g;
            k.b = c.b;
        }
        GFX::Engine.raster_func217(k);
        const int o = pass == 0 ? 1 : 0;
        for ( int d = -o; d <= o; d++ )
        {
            Line(yw, x + d, y, x + d, y + s);
            Line(yw, x, y + d, x + s * 3 / 4, y + s * 3 / 4 + d);
            Line(yw, x + d, y + s, x + s * 3 / 8 + d, y + s * 5 / 8);
            Line(yw, x + s * 3 / 8, y + s * 5 / 8 + d, x + s * 3 / 4, y + s * 3 / 4 + d);
        }
        // the shaft filled
        for ( int i = 1; i < s * 3 / 4 - 1 && pass == 1; i++ )
            Line(yw, x + 1, y + 1 + i, x + std::min(i, s * 3 / 8), y + 1 + i);
    }
}

// the host's chosen mission: a small square of corners at the region's centre, in the host's colour (a region's own
// bounding box is far larger than the region for the long thin ones)
void Marker(NC_STACK_ypaworld *yw, int region)
{
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    const int cx = s_cx[region] * W / 1000, cy = s_cy[region] * H / 1000;
    const Common::FRect &r = s_rect[region];
    const int bw = (int)((r.right - r.left) * W / 2), bh = (int)((r.bottom - r.top) * H / 2);
    const int half = std::max(6, std::min(std::min(bw, bh) / 2, std::max(10, yw->_fontH * 3 / 2)));
    const int x0 = cx - half, x1 = cx + half, y0 = cy - half, y1 = cy + half;
    const int l = std::max(3, half / 2);
    const CoopTactical::Rgb c = CoopTactical::SeatColour(NetSeats::kHostSeat);
    for ( int pass = 0; pass < 2; pass++ )
    {
        SDL_Color k;
        k.a = 255;
        k.r = pass ? c.r : 0;
        k.g = pass ? c.g : 0;
        k.b = pass ? c.b : 0;
        GFX::Engine.raster_func217(k);
        const int o = pass ? 0 : 1;
        const int xs[2] = {x0 - o, x1 + o}, ys[2] = {y0 - o, y1 + o};
        for ( int i = 0; i < 2; i++ )
            for ( int j = 0; j < 2; j++ )
            {
                const int sx = i ? -1 : 1, sy = j ? -1 : 1;
                for ( int t = 0; t < 2; t++ )
                {
                    Line(yw, xs[i], ys[j] + sy * t, xs[i] + sx * (l + o), ys[j] + sy * t);
                    Line(yw, xs[i] + sx * t, ys[j], xs[i] + sx * t, ys[j] + sy * (l + o));
                }
            }
    }
}

const std::string &NameOf(NC_STACK_ypaworld *yw, uint16_t r, uint16_t *cacheFor, std::string *cache)
{
    if ( *cacheFor != r )
    {
        *cacheFor = r;
        *cache = r ? yw->GetLevelName(r) : std::string();
    }
    return *cache;
}

// a guest: the snapshot's mission is not yet the checked lobby selection (its selection is on its way)
bool Pending()
{
    return !g_netShared.Host() && s_view.valid && (s_view.AwaitsEnd() || (s_view.state.selected != 0 &&
           !s_view.Agreed(g_netShared.selectionRev, g_netShared.level)));
}

// the host's hover as drawn: only a region on this picture, and only while the host's pointer is shown here
uint16_t HoverShown()
{
    if ( !OnPicture(s_view.hover) )
        return 0;
    if ( g_netShared.Host() )
        return s_view.hover;
    return s_pointers.Shown(NetSeats::kHostSeat, GenOf(NetSeats::kHostSeat), Now()) ? s_view.hover : 0;
}

void DrawRegions(NC_STACK_ypaworld *yw)
{
    TMapRegionsNet &g = yw->_globalMapRegions;
    if ( !PicturesThere(yw) )
        return;
    ComputeRects(yw);
    const uint16_t hover = HoverShown();
    const uint16_t sel = Pending() ? 0 : s_view.state.selected;
    const bool waiting = !g_netShared.Host() && s_view.AwaitsEnd();
    if ( waiting ) g.campaignArt.reset();
    if ( !waiting && CampaignUI::DrawMap(yw, s_view.state.status, hover, sel, true) )
        return;
    GFX::rstr_arg204 a4;
    a4.pbitm = g.MenuImage->GetBitmap();
    a4.float4 = Common::FRect(-1.0, -1.0, 1.0, 1.0);
    a4.float14 = Common::FRect(-1.0, -1.0, 1.0, 1.0);
    GFX::Engine.raster_func202(&a4);
    // a guest back from a mission before the host's map from after it arrived: the map from before the mission is not
    // shown as the progress (only the picture, with the waiting line)
    if ( waiting )
        return;
    for ( int i = 1; i < kRegions; i++ )
    {
        if ( s_rect[i].IsEmpty() )
            continue;
        ResBitmap *pic = nullptr;
        const uint8_t st = s_view.state.status[i];
        if ( st == ST_ENABLED )
            pic = (i == hover || i == sel) ? g.RolloverImage->GetBitmap() : g.EnabledImage->GetBitmap();
        else if ( st == ST_COMPLETED )
            pic = g.FinishedImage->GetBitmap();
        if ( !pic )
            continue;
        GFX::rstr_218_arg a;
        a.bitm_intern = pic;
        a.bitm_intern2 = g.MaskImage->GetBitmap();
        a.flg = i;
        a.rect1 = a.rect2 = s_rect[i];
        GFX::Engine.raster_func218(&a);
    }
    if ( OnPicture(sel) )
        Marker(yw, sel);
}

// the texts' rectangles this frame (pointer names keep out of them)
struct Box
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool Hits(int ax0, int ay0, int ax1, int ay1) const { return ax0 < x1 && ax1 > x0 && ay0 < y1 && ay1 > y0; }
};
Box s_panelBox, s_chatBox, s_nameBox;
Box s_diffBox;   // the difficulty line as last drawn (the host's click on it changes the difficulty)
Box s_ffBox;     // the friendly-fire line as last drawn (the host's click on it changes it)
Box s_turnBox;   // the station turning line as last drawn (the same)
Box s_stnBox;    // the station movement line as last drawn (the host's click on it changes it)
Box s_scaleBox;  // "More players, stronger enemy" as last drawn (the host's click on it changes it)

// the panel's texts, made again only when what they show changed (no allocation in an ordinary frame)
struct Panel
{
    uint64_t font = ~0ull;
    uint32_t seats = ~0u;         // a digest of the seats' states, names and READY
    uint16_t selected = 0xffff;
    int myReady = -1;
    int pending = -1;
    int sitOut = -1;              // the seats shown as sitting out the campaign (bit = seat)
    bool msgError = false;
    std::string msgSeen;          // the page's message line the texts were made for
    std::string title, mission, info;
    std::string difficulty;       // the session's difficulty (and the players the enemy forces are scaled for)
    std::string difficultyLine;   // ... as the shared line gives it (the host's adds how to change it)
    std::string ff;               // direct friendly fire (src/coop_combat.h; the host's adds how to change it)
    int ffShown = -1;             // ... the value it was made for
    int ffW = 0;
    std::string station;          // the Host Station's movement (src/station_flight_game.h; the host's adds how to change it)
    std::string stationLine;      // ... as the shared line gives it
    int stationW = 0;
    std::string turning;          // the Host Station's turning (src/station_turn_game.h), the same way
    std::string turningLine;
    int turningW = 0;
    std::string scaling;          // "More players, stronger enemy: On" (the host's adds how to change it)
    std::string scalingLine;      // ... without the hint
    std::string about;            // what the difficulty and the enemy forces mean (src/coop_difficulty_game.h Description)
    int scalingW = 0, aboutW = 0;
    std::string state[NetSeats::kSeats];
    int infoW = 0, missionW = 0, titleW = 0, difficultyW = 0;
    int sidebar = 0;
    int noteRows = 0, noteLastRoom = 0;   // the notes' full rows under the map, then the room left of BACK TO LOBBY
    std::vector<std::string> options[5], notes;
} s_panel;

// Where the notes under the shared map go: full rows between the hovered mission's name and the button row, then
// the button row's room left of BACK TO LOBBY (the sub bar's button 1019)
void NoteRoom(NC_STACK_ypaworld *yw, int *fullRows, int *lastRoom)
{
    const auto v = CampaignUI::Picture(yw);
    const int H = yw->_screenSize.y, fh = std::max(1, (int)yw->_fontH);
    const int first = v.y + v.h + 4 + fh + 2;
    *fullRows = std::max(0, (H - fh - first) / fh);
    int backX = yw->_screenSize.x;
    const UserData *u = yw->_GameShell;
    if ( u && u->sub_bar_button )
        for ( const NC_STACK_button::button_str2 &e : u->sub_bar_button->field_d8 )
            if ( e.button_id == 1019 )
                backX = u->sub_bar_button->getBTN_x() + e.xpos;
    *lastRoom = backX - (v.x + 9) - 8;
}

uint32_t SeatsDigest()
{
    uint32_t h = 2166136261u;
    for ( int st = 0; st < NetSeats::kSeats; st++ )
    {
        const NetSeats::Slot &s = g_netShared.table.slots[st];
        const uint32_t v = (uint32_t)s.state | ((uint32_t)s.ready << 8) | ((uint32_t)s.name.size() << 9) | ((uint32_t)(uint8_t)(s.name.empty() ? 0 : s.name[0]) << 17);
        h = (h ^ v) * 16777619u;
    }
    return h;
}

std::string s_panelOffer;   // the saved game's line the panel was made with

// "More players, stronger enemy: On" as every computer shows it ("" while a guest holds no manifest yet)
std::string ScalingLine()
{
    if ( !g_netShared.Active() || !CoopDifficultyGame::ShownKnown() )
        return std::string();
    return Adv(Locale::ADV_SCALE_ROW) + ": " + CoopDifficultyGame::ScalingText(CoopDifficultyGame::Shown().Scaling());
}

void PanelUpdate(NC_STACK_ypaworld *yw)
{
    const bool host = g_netShared.Host();
    bool error = false;
    const std::string &msg = CoopPage::MessageLine(&error);
    const uint64_t font = GFX::Engine.UiArtGen();
    const uint32_t seats = SeatsDigest();
    const int sidebar = CampaignUI::Picture(yw).x;
    int noteRows = 0, noteLastRoom = 0;
    NoteRoom(yw, &noteRows, &noteLastRoom);
    const int ready = g_netShared.myReady ? 1 : 0;
    const int pending = Pending() ? 1 : 0;
    int sitOut = 0;
    for ( int st = 1; st < NetSeats::kSeats; st++ )
        if ( CoopManifestNet::SitsOutShown(st) )
            sitOut |= 1 << st;
    if ( s_panel.sidebar == sidebar && s_panel.noteRows == noteRows && s_panel.noteLastRoom == noteLastRoom && s_panel.font == font && s_panel.seats == seats && s_panel.selected == s_view.state.selected && s_panel.myReady == ready &&
         s_panel.pending == pending && s_panel.sitOut == sitOut && s_panel.msgError == error && s_panel.msgSeen == msg && s_panelCampaign == CoopPage::CampaignLine() &&
         s_panel.difficultyLine == CoopDifficultyGame::PanelLine() && s_panel.ffShown == CoopCombat::Shown() &&
         s_panel.stationLine == StationFlightGame::PanelLine() && s_panel.turningLine == StationTurnGame::PanelLine() && s_panelOffer == CoopSaveNet::PanelLine(yw) &&
         s_panel.scalingLine == ScalingLine() && s_panel.about == CoopDifficultyGame::Description() )
        return;
    s_panel.scalingLine = ScalingLine();
    s_panel.scaling = s_panel.scalingLine;
    if ( host && !s_panel.scaling.empty() )
        s_panel.scaling += "  " + Adv(Locale::ADV_SCALE_MAP_HINT);
    s_panel.about = CoopDifficultyGame::Description();
    s_panelOffer = CoopSaveNet::PanelLine(yw);
    s_panel.stationLine = StationFlightGame::PanelLine();
    s_panel.station = s_panel.stationLine;
    if ( host && !s_panel.station.empty() )
        s_panel.station += "  " + Adv(Locale::ADV_STN_MAP_HINT);
    s_panel.turningLine = StationTurnGame::PanelLine();
    s_panel.turning = s_panel.turningLine;
    if ( host && !s_panel.turning.empty() )
        s_panel.turning += "  " + Adv(Locale::ADV_TURN_MAP_HINT);
    s_panel.ffShown = CoopCombat::Shown();
    s_panel.ff = Adv(Locale::ADV_FF_ROW) + ": " + Adv(s_panel.ffShown == CoopCombat::FF_ON ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF);
    if ( host )
        s_panel.ff += "  " + Adv(Locale::ADV_FF_MAP_HINT);
    s_panel.difficultyLine = CoopDifficultyGame::PanelLine();
    // the host's line says how to change it here
    s_panel.difficulty = s_panel.difficultyLine;
    if ( host && !s_panel.difficulty.empty() )
        s_panel.difficulty += "  " + Adv(Locale::ADV_DIFF_MAP_HINT);
    s_panelCampaign = CoopPage::CampaignLine();
    s_panel.font = font;
    s_panel.seats = seats;
    s_panel.selected = s_view.state.selected;
    s_panel.myReady = ready;
    s_panel.pending = pending;
    s_panel.sitOut = sitOut;
    s_panel.msgError = error;
    s_panel.msgSeen = msg;
    s_panel.title = host ? Adv(Locale::ADV_COOP) : Adv(Locale::ADV_MAP_SHOWING);
    // the campaign it is (the host's: with its key when another one is open)
    const std::string camp = CoopPage::CampaignLine();
    if ( !camp.empty() )
        s_panel.title += "  -  " + camp;
    const int me = MySeat();
    for ( int st = 0; st < NetSeats::kSeats; st++ )
    {
        const NetSeats::Slot &s = g_netShared.table.slots[st];
        const bool mine = st == me;
        const bool rdy = (mine && !host) ? g_netShared.myReady : s.ready;
        s_panel.state[st] = st == NetSeats::kHostSeat ? Adv(Locale::ADV_COOP_HOSTTAG)
                          : s.state == NetSeats::JOINING ? Adv(Locale::ADV_COOP_CHECKING)
                          : (sitOut >> st) & 1 ? Adv(Locale::ADV_MAN_SITS_OUT_TAG)
                          : Adv(rdy ? Locale::ADV_COOP_READY : Locale::ADV_COOP_NOTREADY);
    }
    if ( pending )
        s_panel.mission = Adv(Locale::ADV_MAP_PENDING);
    else if ( s_view.state.selected )
        s_panel.mission = Adv(Locale::ADV_COOP_MISSION) + ": " + yw->GetLevelName(s_view.state.selected);
    else
        s_panel.mission = host ? std::string() : Adv(Locale::ADV_MAP_WAIT_HOST);
    // the saved game the host's start resumes (dated; the host's line says Enter resumes it, as the lobby's row does)
    if ( !s_panelOffer.empty() && !pending )
        s_panel.mission += (s_panel.mission.empty() ? "" : "  -  ") + s_panelOffer;
    // the page's message line (why the briefing waits, who joined), else how the map is used
    s_panel.info = (msg.empty() || msg == " ") ? Adv(host ? Locale::ADV_MAP_HINT_HOST : Locale::ADV_MAP_HINT_GUEST) : msg;
    s_panel.sidebar = sidebar;
    s_panel.noteRows = noteRows;
    s_panel.noteLastRoom = noteLastRoom;
    if ( sidebar )
    {
        // Wrap only when a setting changes. The chat wrapping routine also
        // handles messages without spaces and keeps combining marks together.
        auto wrap = [&](std::vector<std::string> &rows, const std::string &line, int width)
        {
            if ( line.empty() ) return;
            size_t cuts[6];
            const int n = CoopChat::WrapRows(line, width, [&](const std::string &t){ return TextW(yw,t); }, cuts, 6);
            size_t at = 0;
            for ( int i=0; i<n; ++i )
            {
                rows.push_back(line.substr(at,cuts[i]-at));
                at = cuts[i];
            }
            rows.push_back(line.substr(at));
        };
        const std::string values[] = {s_panel.difficultyLine,
            Adv(Locale::ADV_FF_ROW) + ": " + Adv(s_panel.ffShown == CoopCombat::FF_ON ? Locale::ADV_VAL_ON : Locale::ADV_VAL_OFF),
            s_panel.stationLine, s_panel.turningLine, s_panel.scalingLine};
        const int hints[] = {Locale::ADV_DIFF_MAP_HINT,Locale::ADV_FF_MAP_HINT,Locale::ADV_STN_MAP_HINT,Locale::ADV_TURN_MAP_HINT,Locale::ADV_SCALE_MAP_HINT};
        for ( int i=0; i<5; ++i )
        {
            auto &rows = s_panel.options[i];
            rows.clear();
            wrap(rows,values[i],sidebar-27);
            if ( host && !values[i].empty() )
                wrap(rows,Adv(hints[i]),sidebar-27);
        }
        if ( !s_panel.about.empty() )   // under the difficulty's choices: what they mean
            wrap(s_panel.options[4],s_panel.about,sidebar-27);
        // two rows, then the button row beside BACK TO LOBBY (long hints in German or French on a 4:3 screen)
        s_panel.notes = CoopChat::WrapNotes(s_panel.info, yw->_screenSize.x-sidebar-20, noteRows, noteLastRoom,
                                            [&](const std::string &t){ return TextW(yw,t); });
    }
    s_panel.titleW = TextW(yw, s_panel.title);
    s_panel.missionW = s_panel.mission.empty() ? 0 : TextW(yw, s_panel.mission);
    s_panel.difficultyW = s_panel.difficulty.empty() ? 0 : TextW(yw, s_panel.difficulty);
    s_panel.ffW = TextW(yw, s_panel.ff);
    s_panel.stationW = s_panel.station.empty() ? 0 : TextW(yw, s_panel.station);
    s_panel.turningW = s_panel.turning.empty() ? 0 : TextW(yw, s_panel.turning);
    s_panel.scalingW = s_panel.scaling.empty() ? 0 : TextW(yw, s_panel.scaling);
    s_panel.aboutW = s_panel.about.empty() ? 0 : TextW(yw, s_panel.about);
    s_panel.infoW = TextW(yw, s_panel.info);
}

// where the panel and the chat go this frame (before the pointers, whose names keep out of them)
void LayoutText(NC_STACK_ypaworld *yw)
{
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    const int fh = yw->_fontH;
    PanelUpdate(yw);
    if ( s_panel.sidebar )
    {
        const auto v = CampaignUI::Picture(yw);
        s_panelBox = {0,0,v.x,H};
        s_chatBox = {v.x,0,W,v.y};
        s_nameBox = {v.x,v.y+v.h,W,H};
        return;
    }
    int rows = 1;
    for ( int st = 0; st < NetSeats::kSeats; st++ )
    {
        const NetSeats::Slot &s = g_netShared.table.slots[st];
        rows += !(s.state == NetSeats::FREE || s.state == NetSeats::LEAVING);
    }
    rows += s_panel.mission.empty() ? 1 : 2;
    rows += s_panel.difficulty.empty() ? 0 : 1;
    rows += 1;   // direct friendly fire
    rows += s_panel.station.empty() ? 0 : 1;
    rows += s_panel.turning.empty() ? 0 : 1;
    rows += (s_panel.scaling.empty() ? 0 : 1) + (s_panel.about.empty() ? 0 : 1);
    const int x = W / 20, y = W / 20;
    s_panelBox.x0 = x - 2;
    s_panelBox.y0 = y - 2;
    s_panelBox.x1 = x + std::max(W / 2, std::max(std::max(std::max(std::max(s_panel.infoW, s_panel.difficultyW), s_panel.ffW), std::max(s_panel.stationW, s_panel.turningW)),
                                                 std::max(std::max(s_panel.missionW, s_panel.titleW), std::max(s_panel.scalingW, s_panel.aboutW)))) + 4;
    s_panelBox.y1 = y + rows * fh + 8;
    const int bottom = H - (fh + yw->_iconOrderH + 4) - fh - 4;
    s_chatBox.x0 = W / 20 - 2;
    s_chatBox.y0 = bottom - 5 * fh - 2;
    s_chatBox.x1 = W / 20 + W * 11 / 20 + 4;
    s_chatBox.y1 = bottom + fh + 2;
    s_nameBox.x0 = W / 4;
    s_nameBox.x1 = W * 3 / 4;
    s_nameBox.y0 = H - (fh + yw->_iconOrderH + 4) - 2;
    s_nameBox.y1 = s_nameBox.y0 + fh + 4;
}

// The host's setting rows used to lie over playable regions. Keep the
// settings, their hit boxes and the conversation beside the map instead.
void DrawSidebar(NC_STACK_ypaworld *yw)
{
    const auto v = CampaignUI::Picture(yw);
    const int W = yw->_screenSize.x, H = yw->_screenSize.y, fh = yw->_fontH;
    CmdStream &c = s_cmd;
    c.clear();
    Text(yw,&c,10,4,W-20,165,235,246,s_panel.title);
    Text(yw,&c,10,5+fh,W-20,255,201,118,s_panel.mission);
    int y = v.y+7;
    for ( int i=0; i<NetSeats::kSeats; ++i )
    {
        const auto &s = g_netShared.table.slots[i];
        if ( s.state == NetSeats::FREE || s.state == NetSeats::LEAVING ) continue;
        const auto k = CoopTactical::SeatColour(i);
        const int half = (v.x-20)/2;
        Text(yw,&c,10,y,half,k.r,k.g,k.b,s.name);
        Text(yw,&c,10+half,y,half,214,230,239,s_panel.state[i]);
        y += fh+1;
    }
    Box *hit[] = {&s_diffBox,&s_ffBox,&s_stnBox,&s_turnBox,&s_scaleBox};
    const int chatY = H-8*fh;
    for ( int i=0; i<5; ++i )
    {
        y += 8;
        const int start = y;
        for ( const auto &line : s_panel.options[i] )
        {
            if ( y+fh > chatY-3 ) break;
            if ( start == y )
                Text(yw,&c,10,y,v.x-27,174,225,238,line);
            else
                Text(yw,&c,16,y,v.x-27,157,183,197,line);
            y += fh;
        }
        *hit[i] = {6,start,v.x-4,y};
    }
    const int x = v.x+9, bottom = v.y+v.h+4;
    const uint16_t hover = HoverShown();
    if ( hover )
        Text(yw,&c,x,bottom,v.w-18,255,204,126,NameOf(yw,hover,&s_hoverNameFor,&s_hoverName));
    y = bottom+fh+2;
    for ( size_t i = 0; i < s_panel.notes.size(); i++ )
    {
        const bool last = (int)i >= s_panel.noteRows;   // the button row, left of BACK TO LOBBY
        if ( last )
            y = H-fh;
        if ( y+fh > H || (last && s_panel.noteLastRoom <= 0) ) break;
        Text(yw,&c,x,y,last ? s_panel.noteLastRoom : v.w-18,235,s_panel.msgError ? 117 : 227,s_panel.msgError ? 91 : 181,s_panel.notes[i]);
        y += fh;
    }
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
    CoopChat::DrawOnMap(yw,10,chatY+5*fh+4,v.x-20,5);
}

void DrawPanel(NC_STACK_ypaworld *yw)
{
    if ( s_panel.sidebar )
    {
        DrawSidebar(yw);
        return;
    }
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    const int fh = yw->_fontH;
    CmdStream &c = s_cmd;
    c.clear();
    const int x = W / 20, w = W / 2;
    int y = W / 20;
    // the title line: whose campaign this is
    Text(yw, &c, x, y, W - 2 * x, 255, 255, 255, s_panel.title);
    y += fh + 2;
    // the players by seat, in their colours, with their state
    for ( int st = 0; st < NetSeats::kSeats; st++ )
    {
        const NetSeats::Slot &s = g_netShared.table.slots[st];
        if ( s.state == NetSeats::FREE || s.state == NetSeats::LEAVING )
            continue;
        const CoopTactical::Rgb k = CoopTactical::SeatColour(st);
        Text(yw, &c, x, y, w / 2, k.r, k.g, k.b, s.name);
        Text(yw, &c, x + w / 2, y, w / 2, 220, 220, 220, s_panel.state[st]);
        y += fh;
    }
    y += 2;
    // the chosen mission (a guest: or that the host has not chosen one, or that its choice is on its way)
    if ( !s_panel.mission.empty() )
    {
        if ( s_panel.pending )
            Text(yw, &c, x, y, W - 2 * x, 230, 230, 160, s_panel.mission);
        else
            Text(yw, &c, x, y, W - 2 * x, 255, 255, 255, s_panel.mission);
        y += fh;
    }
    // the session's difficulty, the same on every computer (the host's choice; fixed for a running mission)
    s_diffBox = Box();
    if ( !s_panel.difficulty.empty() )
    {
        Text(yw, &c, x, y, W - 2 * x, 220, 220, 220, s_panel.difficulty);
        s_diffBox.x0 = x;
        s_diffBox.y0 = y;
        s_diffBox.x1 = x + std::max(s_panel.difficultyW, 1);
        s_diffBox.y1 = y + fh;
        y += fh;
    }
    // more players, stronger enemy (the host's choice, as the difficulty) and what the two mean
    s_scaleBox = Box();
    if ( !s_panel.scaling.empty() )
    {
        Text(yw, &c, x, y, W - 2 * x, 220, 220, 220, s_panel.scaling);
        s_scaleBox.x0 = x;
        s_scaleBox.y0 = y;
        s_scaleBox.x1 = x + std::max(s_panel.scalingW, 1);
        s_scaleBox.y1 = y + fh;
        y += fh;
    }
    if ( !s_panel.about.empty() )
    {
        Text(yw, &c, x, y, W - 2 * x, 180, 196, 205, s_panel.about);
        y += fh;
    }
    // direct friendly fire, the same on every computer (the host's choice; fixed for a running mission)
    Text(yw, &c, x, y, W - 2 * x, 220, 220, 220, s_panel.ff);
    s_ffBox.x0 = x;
    s_ffBox.y0 = y;
    s_ffBox.x1 = x + std::max(s_panel.ffW, 1);
    s_ffBox.y1 = y + fh;
    y += fh;
    // the Host Station's movement, the same on every computer (the host's choice; fixed for a running mission)
    s_stnBox = Box();
    if ( !s_panel.station.empty() )
    {
        Text(yw, &c, x, y, W - 2 * x, 220, 220, 220, s_panel.station);
        s_stnBox.x0 = x;
        s_stnBox.y0 = y;
        s_stnBox.x1 = x + std::max(s_panel.stationW, 1);
        s_stnBox.y1 = y + fh;
        y += fh;
    }
    // ... and its turning
    s_turnBox = Box();
    if ( !s_panel.turning.empty() )
    {
        Text(yw, &c, x, y, W - 2 * x, 220, 220, 220, s_panel.turning);
        s_turnBox.x0 = x;
        s_turnBox.y0 = y;
        s_turnBox.x1 = x + std::max(s_panel.turningW, 1);
        s_turnBox.y1 = y + fh;
        y += fh;
    }
    if ( s_panel.msgError )
        Text(yw, &c, x, y, W - 2 * x, 255, 120, 90, s_panel.info);
    else
        Text(yw, &c, x, y, W - 2 * x, 230, 230, 160, s_panel.info);
    // the region the host points at, as the campaign map names it (bottom centre)
    const uint16_t hover = HoverShown();
    if ( hover )
    {
        const std::string &n = NameOf(yw, hover, &s_hoverNameFor, &s_hoverName);
        FontUA::select_tileset(&c, 15);
        FontUA::set_xpos(&c, 0);
        FontUA::set_ypos(&c, (int16_t)-(fh + yw->_iconOrderH + 4));
        FontUA::set_txtColor(&c, yw->_iniColors[63].r, yw->_iniColors[63].g, yw->_iniColors[63].b);
        FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &c, n, W);
    }
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
    // the chat over the bottom left, above the region name and the button bar
    const int bottom = H - (fh + yw->_iconOrderH + 4) - fh - 4;
    CoopChat::DrawOnMap(yw, W / 20, bottom, W * 11 / 20, 5);
}

// each seat's name width, measured again only when the name or the font changes
int s_labelW[kSeats] = {0, 0, 0, 0};
std::string s_labelName[kSeats];
uint64_t s_labelFont = ~0ull;

int LabelW(NC_STACK_ypaworld *yw, int seat, const std::string &name)
{
    const uint64_t font = GFX::Engine.UiArtGen();
    if ( font != s_labelFont )
    {
        s_labelFont = font;
        for ( std::string &n : s_labelName )
            n.clear();
    }
    if ( s_labelName[seat] != name || name.empty() )
    {
        s_labelName[seat] = name;
        s_labelW[seat] = TextW(yw, name) + 2;
    }
    return s_labelW[seat];
}

// the other players' pointers, drawn under the texts; each name goes where it does not cover a text (else it is left
// out and the arrow alone shows)
void DrawPointers(NC_STACK_ypaworld *yw)
{
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    const uint32_t now = Now();
    const int me = MySeat();
    const int fh = yw->_fontH;
    CmdStream &c = s_cmd;
    c.clear();
    for ( int st = 0; st < kSeats; st++ )
    {
        if ( st == me || !s_pointers.Shown(st, GenOf(st), now) )
            continue;
        const PointerTable::Slot &p = s_pointers.s[st];
        const auto v = CampaignUI::Picture(yw);
        int x = 0, y = 0;
        NormToScreen(p.x, p.y, v.x, v.y, v.w, v.h, &x, &y);
        const CoopTactical::Rgb k = CoopTactical::SeatColour(st);
        Arrow(yw, x, y, k);
        const std::string &name = g_netShared.table.slots[st].name;
        const int nw = LabelW(yw, st, name);
        const int s = std::max(8, fh);
        const int cand[4][2] = {{x + s * 3 / 4 + 2, y + s * 3 / 4}, {x - nw - 2, y + s * 3 / 4}, {x + s * 3 / 4 + 2, y - fh},
                                {x - nw - 2, y - fh}};
        for ( const auto &cd : cand )
        {
            const int tx = cd[0], ty = cd[1];
            if ( tx < 0 || ty < 0 || tx + nw > W || ty + fh > H )
                continue;
            if ( s_panelBox.Hits(tx, ty, tx + nw, ty + fh) || s_chatBox.Hits(tx, ty, tx + nw, ty + fh) ||
                 s_nameBox.Hits(tx, ty, tx + nw, ty + fh) )
                continue;
            Text(yw, &c, tx, ty, nw, k.r, k.g, k.b, name);
            break;
        }
    }
    FontUA::set_end(&c);
    GFX::Engine.ProcessDrawSeq(c);
}

// ---- input on the map ----
void MapInput(NC_STACK_ypaworld *yw, TInputState *inpt, int region)
{
    const bool host = g_netShared.Host();
    // the host's click on the difficulty line: the next difficulty (as Enter on the lobby's row)
    if ( host && (inpt->ClickInf.flag & TClickBoxInf::FLAG_LM_DOWN) )
    {
        const int px = inpt->ClickInf.move.ScreenPos.x, py = inpt->ClickInf.move.ScreenPos.y;
        if ( s_diffBox.Hits(px, py, px + 1, py + 1) )
        {
#ifdef UA_TEST_HOOKS
            Log("host: a click on the difficulty line of the map");
#endif
            CoopPage::MapDifficulty(yw, 0, "the shared map: a click on its line");
            return;
        }
        if ( s_ffBox.Hits(px, py, px + 1, py + 1) )
        {
            CoopPage::MapFriendlyFire(yw, "the shared map: a click on its line");
            return;
        }
        if ( s_stnBox.Hits(px, py, px + 1, py + 1) )
        {
            CoopPage::MapStation(yw, "the shared map: a click on its line");
            return;
        }
        if ( s_turnBox.Hits(px, py, px + 1, py + 1) )
        {
            CoopPage::MapTurning(yw, "the shared map: a click on its line");
            return;
        }
        if ( s_scaleBox.Hits(px, py, px + 1, py + 1) )
        {
            CoopPage::MapScaling(yw, "the shared map: a click on its line");
            return;
        }
    }
    // the host's click chooses (the mission list's rules), a second click on the chosen mission opens the briefing;
    // a guest's click chooses nothing
    if ( inpt->ClickInf.flag & TClickBoxInf::FLAG_LM_DOWN )
    {
        if ( host )
        {
            const bool offered = CoopPage::MissionOffered(region) && s_view.Choosable(region, HasMission(yw, region));
            const Click k = ClickRule(true, region, offered, CoopPage::LobbyMission());
            if ( k == CLICK_CHOOSE && CoopPage::MapChoose(yw, region) )
                Log(fmt::sprintf("host: mission %d chosen on the map", region));
            else if ( k == CLICK_BRIEFING )
            {
                Log(fmt::sprintf("host: mission %d clicked again on the map: the briefing", region));
                CoopPage::MapBriefing(yw);
            }
        }
        else if ( inpt->ClickInf.selected_btnID == -1 )
            Log(fmt::sprintf("guest: a click on the map chooses nothing (region %d under it, the host's mission stays %d)", region,
                             (int)s_view.state.selected));
    }
    // the controller: D-pad = the host's previous / next mission of the list, A = the host's briefing or a guest's
    // READY, B = back (the presses are taken here: none does a game action)
    const uint32_t pad = NC_STACK_winp::TakePadPresses();
    if ( pad & (1u << PadRemap::BTN_B) )
    {
        Log("the controller's B on the map: back");
        CoopPage::MapBack(yw);
        return;
    }
    if ( host && (pad & (1u << PadRemap::BTN_Y)) )
    {
        Log("the controller's Y on the map: the next open campaign");
        CoopPage::MapCampaign(yw);
        return;
    }
    if ( host && (pad & (1u << PadRemap::BTN_X)) )
    {
#ifdef UA_TEST_HOOKS
        Log("the controller's X on the map: the next difficulty");
#endif
        CoopPage::MapDifficulty(yw, 0, "the shared map: the controller's X");
        return;
    }
    if ( host && (pad & (1u << PadRemap::BTN_RIGHTSHOULDER)) )
    {
        CoopPage::MapFriendlyFire(yw, "the shared map: the controller's right shoulder button");
        return;
    }
    if ( host && (pad & (1u << PadRemap::BTN_LEFTSHOULDER)) )
    {
        CoopPage::MapStation(yw, "the shared map: the controller's left shoulder button");
        return;
    }
    if ( pad & (1u << PadRemap::BTN_A) )
    {
        Log("the controller's A on the map");
        if ( host )
            CoopPage::MapBriefing(yw);
        else
            CoopPage::MapReady(yw);
        return;
    }
    if ( host && (pad & ((1u << PadRemap::BTN_DPLEFT) | (1u << PadRemap::BTN_DPUP))) )
        CoopPage::MapStep(yw, -1);
    else if ( host && (pad & ((1u << PadRemap::BTN_DPRIGHT) | (1u << PadRemap::BTN_DPDOWN))) )
        CoopPage::MapStep(yw, 1);
    // the keys: typing goes to the chat line; Enter sends it, on an empty line it is the page's action (the host's
    // briefing, a guest's READY); Left / Right: the host's mission as in the list
    if ( CoopChat::TypeKeys(yw, inpt) )
        return;
    const int key = inpt->KbdLastHit;
    if ( key == Input::KC_RETURN || key == Input::KC_NUMENTER )
    {
        if ( host )
            CoopPage::MapBriefing(yw);
        else
            CoopPage::MapReady(yw);
    }
    else if ( host && (key == Input::KC_LEFT || key == Input::KC_RIGHT) )
        CoopPage::MapStep(yw, key == Input::KC_LEFT ? -1 : 1);
    else if ( host && key == Input::KC_TAB )
        CoopPage::MapCampaign(yw);   // the next open campaign (src/coop_manifest_net.h)
    else if ( host && (key == Input::KC_UP || key == Input::KC_DOWN) )
        CoopPage::MapDifficulty(yw, key == Input::KC_UP ? 1 : -1, "the shared map: Up / Down");   // as the lobby row (Up: harder)
    else if ( host && (key == Input::KC_HOME || key == Input::KC_END) )
        CoopPage::MapStation(yw, "the shared map: Home / End");   // the station's movement, the other one
    else if ( host && (key == Input::KC_PGUP || key == Input::KC_PGDOWN) )
        CoopPage::MapTurning(yw, "the shared map: Page Up / Page Down");   // its turning, the other one
}

// this computer's pointer: on the map picture only while the system pointer is in the window and not in a bar beside
// a boxed menu (decided before the engine clamps it to the screen)
void OwnPointer(NC_STACK_ypaworld *yw, TInputState *inpt, uint16_t *nx, uint16_t *ny, uint8_t *in)
{
    const auto v = CampaignUI::Picture(yw);
    *in = PointerToNorm(inpt->ClickInf.move.ScreenPos.x, inpt->ClickInf.move.ScreenPos.y, v.x, v.y, v.w, v.h,
                        NC_STACK_winp::PointerInside(), nx, ny) ? 1 : 0;
}

// the guest's pointer to the host: when it moved, at most every kPointerSendMs; while still on the picture, every
// kPointerKeepMs; once off it, one last sample and nothing more (the host lets it go)
void GuestPointer(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    const uint32_t now = Now();
    uint16_t nx, ny;
    uint8_t in;
    OwnPointer(yw, inpt, &nx, &ny, &in);
    const bool moved = nx != s_ptrX || ny != s_ptrY || in != s_ptrIn;
    const uint32_t since = now - s_ptrSentAt;
    if ( !s_view.valid )
        return;
    if ( !(s_ptrSentAt == 0 || (moved && since >= kPointerSendMs) || (in && since >= kPointerKeepMs)) )
        return;
    PointerSend p;
    p.mapRev = s_view.state.mapRev;
    p.x = nx;
    p.y = ny;
    p.inside = in;
    s_ptrSeq = s_ptrSeq + 1 ? s_ptrSeq + 1 : 1;
    p.seq = s_ptrSeq;
    uint8_t b[kPointerSendBytes];
    EncodePointerSend(p, b);
    CoopControl::SendToHost(yw, CK_POINTER_SEND, b, (uint16_t)kPointerSendBytes, false);
    s_ptrSentAt = now ? now : 1;
    s_ptrX = nx;
    s_ptrY = ny;
    s_ptrIn = in;
}

// the host: its own pointer into the table, and every player's pointer to the guests about ten times a second
void HostPointers(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    const uint32_t now = Now();
    PointerSend own;
    own.mapRev = s_built.mapRev;
    OwnPointer(yw, inpt, &own.x, &own.y, &own.inside);
    if ( own.inside )
        s_pointers.Sample(NetSeats::kHostSeat, GenOf(NetSeats::kHostSeat) ? GenOf(NetSeats::kHostSeat) : 1, own, now, false);
    if ( (uint32_t)(now - s_pointerSent) < kPointerSendMs && s_hover == s_pointerHoverSent )
        return;
    s_pointerSent = now;
    s_pointerHoverSent = s_hover;
    PointerState ps = s_pointers.State(s_built.mapRev, s_hover, now);
    s_pointerSeq = Next(s_pointerSeq);
    ps.seq = s_pointerSeq;
    uint8_t b[kPointerMax];
    const size_t n = EncodePointerState(ps, b);
    CoopControl::SendToGuests(yw, CK_POINTER_STATE, b, (uint16_t)n, false);
}

// ---- messages ----
void Ack(NC_STACK_ypaworld *yw, uint32_t rev)
{
    uint8_t a[kMapAckBytes] = {0};
    Put32(a, rev);
    CoopControl::SendToHost(yw, CK_MAP_ACK, a, (uint16_t)kMapAckBytes, true);
}

// a guest in its lobby: a refusal of the host's map kept until now: the lobby page, and the reason
void LobbyRefusal(NC_STACK_ypaworld *yw)
{
    if ( !s_refuseText )
        return;
    CoopPage::Note(Adv(s_refuseText), true);
    s_refuseText = 0;
    if ( s_onMap )
        LeaveScreen(yw);
}

// a guest: the host's map cannot be shown here: the lobby page, told why (once)
void Refuse(NC_STACK_ypaworld *yw, int textId, const char *why, bool mapFrame = false)
{
    if ( !s_toldWhy )
    {
        Log(std::string("guest: the host's map is not shown here: ") + why);
        s_toldWhy = true;
    }
    // only the lobby's own frame changes screens: during a briefing or its video (whose player runs this receive) the
    // refusal is kept, and the lobby frame shows the page and the reason after the briefing is gone
    s_refuseText = textId;
    if ( mapFrame && !CoopPage::InLobbyStage() )
    {
        s_refuseText = 0;   // the map's own frame outside the lobby: off the map now, as before (no note)
        LeaveScreen(yw);
    }
    else if ( (mapFrame || CoopPage::InLobbyStage()) && !s_inMovie )
        LobbyRefusal(yw);
}

bool OnMapState(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.seat != NetSeats::kHostSeat )
        return false;
    MapState m;
    const MapRefuse r = DecodeMapState(in.msg.payload, in.msg.payloadBytes, &m);
    if ( r != MAP_OK )
    {
        Log(fmt::sprintf("guest: a map state that does not fit was dropped (reason %d)", (int)r));
        return false;
    }
    const Take t = TakeRule(m, s_view.valid ? s_view.state.mapRev : 0, OwnCampaign(in.yw), g_netShared.selectionRev);
    if ( t == TAKE_STALE || t == TAKE_SELECTION )
    {
        Log(fmt::sprintf("guest: an older map state ignored (map %u, held %u; selection %u, held %u)", m.mapRev, s_view.state.mapRev,
                         m.selectionRev, g_netShared.selectionRev));
        if ( s_view.valid )
            Ack(in.yw, s_view.state.mapRev);   // what this computer holds: the host stops repeating an older one
        return true;
    }
    const bool otherCampaign = t == TAKE_CAMPAIGN || (s_layoutKnown && !LayoutMatches(m.layout, s_ownLayout));
    // another campaign's map while this computer does not hold the host's newest campaign state (it is changing to the
    // host's campaign, or cannot play it): not acknowledged, so the host sends it again until it can be shown here
    if ( !otherCampaign || CoopManifestNet::GuestCurrent() )
        Ack(in.yw, m.mapRev);
    if ( otherCampaign )
    {
        s_foreign = true;
        s_view.valid = false;
        // a guest that cannot play the host's campaign was told why by the page (not installed, or other files): that
        // line stays; it only leaves the map
        if ( CoopManifestNet::GuestMissing() )
        {
            if ( s_onMap && CoopPage::InLobbyStage() && !s_inMovie )
                LeaveScreen(in.yw);
            return true;
        }
        Refuse(in.yw, Locale::ADV_MAP_CAMPAIGN, t == TAKE_CAMPAIGN ? "another campaign" : "another map layout");
        return true;
    }
    s_foreign = false;
    const bool wasOpen = s_view.valid && s_view.state.action == ACT_MAP;
    // the host opened its map anew: a guest that chose the lobby page follows again
    if ( m.action == ACT_MAP && !wasOpen )
        s_guestOptOut = false;
    if ( !s_view.valid || s_view.state.mapRev != m.mapRev )
    {
        s_pointers.Clear();
        s_ptrStateSeq = 0;
    }
    s_view.state = m;
    s_view.valid = true;
    int won = 0, open = 0;
    for ( int i = 1; i < kRegions; i++ )
    {
        won += m.status[i] == ST_COMPLETED;
        open += m.status[i] == ST_ENABLED;
    }
    Log(fmt::sprintf("guest: the host's map %u (%s): %d won, %d open, mission %d (selection %u; this computer's checked %u, mission %d%s)",
                     m.mapRev, m.action == ACT_MAP ? "open" : "closed", won, open, (int)m.selected, m.selectionRev,
                     g_netShared.selectionRev, g_netShared.level, Pending() ? ": waiting for it" : ""));
    return true;
}

bool OnMapAck(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) || in.msg.payloadBytes != kMapAckBytes || Get32(in.msg.payload + 4) )
        return false;
    const uint32_t rev = Get32(in.msg.payload);
    if ( rev == 0 || Newer(rev, s_built.mapRev) )
        return false;   // a revision this host never made
    s_ackRev[in.seat] = rev;
    s_ackGen[in.seat] = in.binding.generation;
    return true;
}

bool OnPointerSend(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    PointerSend p;
    if ( !DecodePointerSend(in.msg.payload, in.msg.payloadBytes, &p) )
        return false;
    // only for the map shown now, while it is open; the sender's seat from its connection
    if ( !s_hostOpen || p.mapRev != s_built.mapRev )
        return true;
    s_pointers.Sample(in.seat, in.binding.generation, p, Now());
    return true;
}

bool OnPointerState(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.seat != NetSeats::kHostSeat )
        return false;
    PointerState ps;
    if ( !DecodePointerState(in.msg.payload, in.msg.payloadBytes, &ps) )
        return false;
    if ( !s_view.valid || ps.mapRev != s_view.state.mapRev )
        return true;   // for another map than the one shown here
    if ( s_ptrStateRev == ps.mapRev && s_ptrStateSeq && !Newer(ps.seq, s_ptrStateSeq) )
        return true;   // older than the one drawn (late on the network): never moves anything back
    s_ptrStateRev = ps.mapRev;
    s_ptrStateSeq = ps.seq;
    // the host's hover: only a region the host could point at
    s_view.hover = s_view.Hoverable(ps.hover) ? ps.hover : 0;
    s_pointers.Take(ps, Now());
    return true;
}

bool OnBriefState(const CoopControl::Inbound &in)
{
    if ( !g_netShared.Guest() || in.seat != NetSeats::kHostSeat )
        return false;
    BriefState b;
    if ( !DecodeBriefState(in.msg.payload, in.msg.payloadBytes, &b) )
        return false;
    const bool video = s_follow.VideoPlaying();
    if ( !s_follow.Take(b) )
        return true;   // another open's, or not newer
    if ( video != s_follow.VideoPlaying() || b.restarts )
        Log(fmt::sprintf("guest: the host's briefing (open %u, state %u): page %d, back to the start %d, video %d (%s)", b.openSerial,
                         b.stateRev, (int)b.page, (int)b.restarts, (int)b.movie,
                         b.video == VS_PLAYING ? "playing" : b.video == VS_ENDED ? "ended" : "none"));
    return true;
}

// the host's briefing state to the guests: now when it changed, else again every kBriefResendMs
void HostBriefSend(NC_STACK_ypaworld *yw, bool force)
{
    if ( !s_hb.id || !g_netShared.Host() )
        return;
    const uint32_t now = Now();
    const uint16_t page = s_hb.pages.count;
    const int stage = s_hb.pages.stage > 0 && s_hb.pages.stage < 256 ? s_hb.pages.stage : 0;
    const int element = stage && s_hb.pages.element >= 0 ? s_hb.pages.element : -1;
    const bool changed = page != s_hb.sentPage || s_hb.video != s_hb.sentVideo || s_hb.restarts != s_hb.sentRestarts ||
                         stage != s_hb.sentStage || element != s_hb.sentElement;
    if ( !force && !changed && (uint32_t)(now - s_hb.sentAt) < kBriefResendMs )
        return;
    if ( changed )
        s_hb.stateRev = Next(s_hb.stateRev);
    BriefState b;
    b.openSerial = s_hb.openSerial;
    b.selectionRev = s_hb.selectionRev;
    b.stateRev = s_hb.stateRev;
    b.briefId = s_hb.id;
    b.video = s_hb.movie ? s_hb.video : VS_NONE;
    b.movie = b.video != VS_NONE ? s_hb.movie : 0;
    b.level = s_hb.level;
    b.page = page;
    b.restarts = s_hb.restarts;
    b.stage = (uint8_t)stage;
    b.element = (int16_t)element;
    uint8_t x[kBriefStateBytes];
    EncodeBriefState(b, x);
    CoopControl::SendToGuests(yw, CK_BRIEF_STATE, x, (uint16_t)kBriefStateBytes, true);
    if ( changed )
        Log(fmt::sprintf("host: briefing %d (open %u) state %u: page %d (stage %d, element %d), back to the start %d, video %d %s",
                         (int)s_hb.id, s_hb.openSerial, s_hb.stateRev, (int)page, stage, element, (int)s_hb.restarts, (int)b.movie,
                         b.video == VS_PLAYING ? "playing" : b.video == VS_ENDED ? "ended" : "none"));
    s_hb.sentPage = page;
    s_hb.sentStage = stage;
    s_hb.sentElement = element;
    s_hb.sentVideo = s_hb.video;
    s_hb.sentRestarts = s_hb.restarts;
    s_hb.sentAt = now ? now : 1;
}

// the video's number from the host's briefing (the level's own, or a first-contact one of the campaign's list)
uint16_t MovieNumber(NC_STACK_ypaworld *yw, const std::string &file)
{
    if ( file.empty() )
        return 0;
    if ( file == yw->_levelInfo.MovieStr )
        return kMovieLevel;
    for ( size_t i = 0; i < yw->_movies.size() && i < kMovieListMax; i++ )
        if ( !yw->_movies[i].empty() && yw->_movies[i] == file )
            return (uint16_t)(kMovieFirst + i);
    return 0;
}

// a guest: the file of a video number, as this computer has it (empty: none)
std::string MovieFile(NC_STACK_ypaworld *yw, uint16_t n)
{
    if ( n == kMovieLevel )
        return yw->_levelInfo.MovieStr;
    if ( n >= kMovieFirst && n - kMovieFirst < (int)yw->_movies.size() )
        return yw->_movies[n - kMovieFirst];
    return std::string();
}

bool MovieThere(const std::string &file)
{
    if ( file.empty() || !System::IniConf::GfxMoviePlayer.Get<bool>() )
        return false;
#ifdef UA_TEST_HOOKS
    // test aid UA_TEST_NO_VIDEO=1: this computer has no briefing videos (as a copy of the game without its video folder)
    if ( getenv("UA_TEST_NO_VIDEO") )
        return false;
#endif
    return uaFileExist(file);
}

// test aid UA_TEST_KEEP_VIDEO=<n> on a guest: its n-th briefing video does not stop at the host's end (so a close from
// the host arrives while it still plays)
bool TestKeepsVideo()
{
#ifdef UA_TEST_HOOKS
    if ( const char *v = getenv("UA_TEST_KEEP_VIDEO") )
        return (uint32_t)atoi(v) == s_movieIndex;
#endif
    return false;
}

// the movie player's network tick (src/system/movie.h): while a co-op briefing video plays, the session keeps running
// (heartbeats, silence limits, messages); a message that would change screens is kept by the page until the player has
// returned. False stops the video: the connection is gone, the briefing was closed or replaced (kept for later), the
// host's video ended (a guest), the mission starts, or the host's last checked guest has left.
bool MovieTick()
{
    NC_STACK_ypaworld *yw = s_yw;
    if ( !yw || !yw->_GameShell || !g_netShared.Active() || !yw->_netDriver )
        return false;
    yw_HandleNetMsg(yw);
    yw->_netDriver->FlushBroadcastBuffer();
    UserData *u = yw->_GameShell;
    const char *stop = nullptr;
    if ( u->envAction.action == EnvAction::ACTION_NETPLAY )
        stop = "the mission starts";
    else if ( !CoopPage::InBriefing() )
        stop = "the briefing is over";
    else if ( CoopPage::BriefingDeferred() )
        stop = "the host closed or replaced the briefing";
    else if ( g_netShared.Guest() && (!yw->_netDriver->IsConnected() || u->netSelMode != UserData::NETSCREEN_INSESSION) )
        stop = "the connection to the host is gone";
    else if ( g_netShared.Guest() && s_follow.VideoEnded() && !TestKeepsVideo() )
        stop = "the host's video ended";
    else if ( g_netShared.Host() && CoopPage::BriefingGuestsLeft() == 0 )
        stop = "no guest of the briefing is left";
    if ( g_netShared.Host() )
        HostBriefSend(yw, false);
#ifdef UA_TEST_HOOKS
    // test aids: UA_TEST_MOVIE_SKIP=<n>:<ms> a key press (the player's own skip) in the n-th briefing video of this run
    // after <ms>; UA_TEST_MOVIE_EXIT=<n>:<ms> this game ends at once there (its connections drop without a word)
    {
        static uint32_t startedAt = 0, lastIndex = 0;
        if ( lastIndex != s_movieIndex )
        {
            lastIndex = s_movieIndex;
            startedAt = Now();
        }
        const uint32_t ms = Now() - startedAt;
        int n = 0, at = 0;
        if ( const char *v = getenv("UA_TEST_MOVIE_SKIP") )
            if ( sscanf(v, "%d:%d", &n, &at) == 2 && (uint32_t)n == s_movieIndex && ms >= (uint32_t)at )
            {
                static uint32_t skipped = 0;
                if ( skipped != s_movieIndex )
                {
                    skipped = s_movieIndex;
                    Log(fmt::sprintf("test: a key press skips video %u after %u ms", s_movieIndex, ms));
                    SDL_Event e;
                    memset(&e, 0, sizeof(e));
                    e.type = SDL_KEYDOWN;
                    e.key.state = SDL_PRESSED;
                    e.key.keysym.scancode = SDL_SCANCODE_SPACE;
                    e.key.keysym.sym = SDLK_SPACE;
                    SDL_PushEvent(&e);
                }
            }
        if ( const char *v = getenv("UA_TEST_MOVIE_EXIT") )
            if ( sscanf(v, "%d:%d", &n, &at) == 2 && (uint32_t)n == s_movieIndex && ms >= (uint32_t)at )
            {
                Log(fmt::sprintf("test: this game ends now, %u ms into video %u", ms, s_movieIndex));
                std::_Exit(7);
            }
    }
#endif
    if ( stop )
    {
        Log(std::string("the briefing video stops here: ") + stop);
        return false;
    }
    return true;
}

void RegisterOne(uint8_t kind, uint16_t minP, uint16_t maxP, uint8_t phases, uint8_t dir, bool reliable, const char *name,
                 CoopControl::Handler h)
{
    NetMsgCheck::ControlKind k;
    k.kind = kind;
    k.version = 2;
    k.minPayload = minP;
    k.maxPayload = maxP;
    k.phases = phases;
    k.direction = dir;
    k.reliable = reliable;
    k.name = name;
    if ( !CoopControl::Register(k, h) )
        Log(std::string("the control kind could not be registered: ") + name);
}

void Register()
{
    if ( s_registered )
        return;
    s_registered = true;
    using namespace NetMsgCheck;
    RegisterOne(CK_MAP_STATE, (uint16_t)kMapStateHead, (uint16_t)kMapStateMax, PB_LOBBY | PB_ENDING, DIR_HOST_TO_GUEST, true,
                "map state", OnMapState);
    RegisterOne(CK_MAP_ACK, (uint16_t)kMapAckBytes, (uint16_t)kMapAckBytes, PB_LOBBY | PB_ENDING, DIR_GUEST_TO_HOST, true, "map ack",
                OnMapAck);
    RegisterOne(CK_POINTER_SEND, (uint16_t)kPointerSendBytes, (uint16_t)kPointerSendBytes, PB_LOBBY, DIR_GUEST_TO_HOST, false,
                "pointer send", OnPointerSend);
    RegisterOne(CK_POINTER_STATE, (uint16_t)kPointerHead, (uint16_t)kPointerMax, PB_LOBBY, DIR_HOST_TO_GUEST, false,
                "pointer state", OnPointerState);
    RegisterOne(CK_BRIEF_STATE, (uint16_t)kBriefStateBytes, (uint16_t)kBriefStateBytes, PB_LOBBY, DIR_HOST_TO_GUEST, true,
                "briefing state", OnBriefState);
}

} // namespace

// ---- the engine side ----
void RegisterKinds()
{
    Register();
    CoopChat::RegisterKinds();
}

bool HostMapOpen()
{
    if ( g_netShared.Host() )
        return s_hostOpen;
    return s_view.valid && s_view.state.action == ACT_MAP;
}

bool WantsScreen()
{
    if ( !g_netShared.Active() )
        return false;
    if ( g_netShared.Host() )
        return s_hostOpen;
    return HostMapOpen() && !s_guestOptOut && !s_foreign && !s_noPictures;
}

bool Shown()
{
    return s_onMap;
}

bool ReadyAllowed()
{
    return g_netShared.Host() || !s_onMap || !Pending();
}

void WonReturn()
{
    if ( s_guestOptOut && HostMapOpen() )
        Log("guest: back from a won mission: the host's map again (this player had gone to its lobby page before)");
    s_guestOptOut = false;
}

void BackFromEnd(unsigned endSerial)
{
    if ( !g_netShared.Active() || !endSerial )
        return;
    if ( g_netShared.Host() )
    {
        s_hostEnd = endSerial;   // the next map built names it (a new revision: it goes to every guest again)
        Log(fmt::sprintf("host: back in the lobby after the end %08x: the map names it", endSerial));
        return;
    }
    s_view.BackFromEnd(endSerial);
    Log(fmt::sprintf("guest: back in the lobby after the end %08x: %s", endSerial,
                     s_view.AwaitsEnd() ? "the map held is from before it: waiting for the host's map from after it"
                                        : "the host's map from after it is here already"));
}

void CampaignChanged()
{
    s_campaignKnown = false;
    s_layoutKnown = false;
    s_rectsFor = false;     // the regions are measured again on the new campaign's picture (whatever its address)
    s_firstFrame = true;   // the new campaign's pictures and regions are measured on the next map frame
    s_foreign = false;
    if ( !g_netShared.Host() )
        s_view.valid = false;   // the host's map of the last campaign is not shown on this one
    Log("this computer plays another campaign: the map's pictures, regions and identity are taken anew");
}

void NewTransport()
{
    // a fresh session of the host's: its map, pointer and chat numbers start again
    s_view = View();
    s_pointers.Clear();
    s_ptrStateSeq = s_ptrStateRev = 0;
    s_ptrSeq = 0;
    s_follow = BriefFollow();
    s_shownSerial = 0;
    s_foreign = false;
    CoopChat::NewTransport();
    Log("guest: a fresh session of the host's: the map's and the chat's numbers start again");
}

void ShowLobby(NC_STACK_ypaworld *yw)
{
    if ( WantsScreen() )
        EnterScreen(yw);
    else
    {
        s_onMap = false;
        CoopPage::ShowPanel(yw);
    }
}

void HostOpen(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Host() )
        return;
    s_hostOpen = true;
    Log("host: the campaign map is opened for everyone");
    EnterScreen(yw);
}

void GuestShow(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Guest() || !HostMapOpen() || s_foreign || s_noPictures )
        return;
    s_guestOptOut = false;
    EnterScreen(yw);
}

void Back(NC_STACK_ypaworld *yw)
{
    if ( CoopPage::HostCancelStart(yw) )
        return;   // a waiting start was cancelled: everyone stays on the map, the guests are told
    if ( g_netShared.Host() )
    {
        s_hostOpen = false;
        Log("host: the campaign map is closed for everyone: the lobby page");
    }
    else
    {
        s_guestOptOut = true;
        Log("guest: the lobby page instead of the host's map");
    }
    LeaveScreen(yw);
}

void LeftScreen()
{
    if ( s_onMap )
        NC_STACK_winp::SetPadPage(false);
    s_onMap = false;
}

void HostFrame(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() || !g_netShared.Host() )
        return;
    Register();
    s_yw = yw;
    MapState m;
    BuildHost(yw, &m);
    if ( !s_built.mapRev || !m.SameAs(s_built) )
    {
        m.mapRev = Next(s_built.mapRev);
        s_built = m;
        s_pointers.Clear();
    }
    s_view.state = s_built;
    s_view.valid = true;
    s_view.hover = s_hover;
    // every guest binding in the lobby gets the current map until it confirms it: at once when it changed, again every
    // kMapResendMs; a seat back from a mission (its return arrived) gets it again
    const uint32_t now = Now();
    for ( int st = 1; st < kSeats; st++ )
    {
        const NetSeats::Slot &sl = g_netShared.table.slots[st];
        if ( sl.state != s_seatStateSeen[st] )
        {
            s_seatStateSeen[st] = sl.state;
            if ( sl.state != NetSeats::LOBBY )
                s_ackRev[st] = s_sentRev[st] = 0;
        }
        const bool returned = CoopFlowNet::SeatReturned(st);
        if ( returned && !s_returnedSeen[st] )
            s_ackRev[st] = s_sentRev[st] = 0;   // back from its debriefing: the current map again
        s_returnedSeen[st] = returned;
        if ( sl.state != NetSeats::LOBBY || !sl.seatAcked || !sl.conn )
            continue;
        s_pointers.Seat(st, sl.generation);
        if ( s_ackRev[st] == s_built.mapRev && s_ackGen[st] == sl.generation )
            continue;
        if ( s_sentRev[st] != s_built.mapRev || (uint32_t)(now - s_sentAt[st]) >= kMapResendMs )
            SendStateTo(yw, st, now);
    }
}

void LobbyFrame(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    Register();
    s_yw = yw;
    if ( g_netShared.Host() )
        return;
    // a guest: the host's pointers expire, a seat that left loses its own
    const uint32_t now = Now();
    s_pointers.Expire(now);
    for ( int st = 0; st < kSeats; st++ )
        s_pointers.Seat(st, GenOf(st));
    // follow the host: its map opened or closed (only from the lobby, never over a briefing)
    if ( CoopPage::InLobbyStage() )
    {
        LobbyRefusal(yw);
        if ( WantsScreen() && !s_onMap )
            EnterScreen(yw);
        else if ( !WantsScreen() && s_onMap )
            LeaveScreen(yw);
    }
}

void MapFrame(NC_STACK_ypaworld *yw)
{
    UserData *u = yw->_GameShell;
    TInputState *inpt = u->Input;
    s_yw = yw;
    const bool host = g_netShared.Host();
    // the first frame: this computer's map pictures and layout (a guest: against the host's)
    if ( s_firstFrame )
    {
        s_firstFrame = false;
        if ( !PicturesThere(yw) )
        {
            if ( host )
            {
                s_hostOpen = false;
                CoopPage::Note(Adv(Locale::ADV_MAP_NO_PICTURES), true);
                Log("host: the campaign map's pictures are missing here: the map is not opened");
                LeaveScreen(yw);
                return;
            }
            s_noPictures = true;
            Refuse(yw, Locale::ADV_MAP_NO_PICTURES, "its pictures are missing on this computer", true);
            return;
        }
        ComputeRects(yw);
        if ( !host && s_view.valid && !LayoutMatches(s_view.state.layout, s_ownLayout) )
        {
            s_foreign = true;
            Refuse(yw, Locale::ADV_MAP_CAMPAIGN, "another map layout", true);
            return;
        }
    }
    // the region under the pointer: the host's hover (open or won regions, as the campaign map has it); a guest's own
    // pointer selects nothing
    if ( host )
    {
        const int r = CampaignUI::RegionAt(yw, inpt);
        const uint16_t was = s_hover;
        s_hover = (uint16_t)(s_view.Hoverable(r) && OnPicture(r) ? r : 0);
        if ( s_hover && s_hover != was )
            SFXEngine::SFXe.startSound(&u->samples1_info, 8);
        s_view.hover = s_hover;
        MapInput(yw, inpt, r);
        if ( s_onMap )
            HostPointers(yw, inpt);
    }
    else
    {
        // the host's hover, with the campaign map's hover sound when it moves to another region
        const uint16_t hv = HoverShown();
        if ( hv && hv != s_lastHoverHeard )
            SFXEngine::SFXe.startSound(&u->samples1_info, 8);
        s_lastHoverHeard = hv;
        MapInput(yw, inpt, CampaignUI::RegionAt(yw, inpt));
        if ( s_onMap )
            GuestPointer(yw, inpt);
    }
    if ( !s_onMap || yw->_levelInfo.State != TLevelInfo::STATE_MENU )
        return;   // the input above left the map (Esc) or opened the briefing
    DrawRegions(yw);
    LayoutText(yw);
    DrawPointers(yw);   // under the texts: chat and status stay readable
    DrawPanel(yw);
}

// ---- the briefing ----
void BriefingOpened(int briefId, int level, uint32_t openSerial, uint32_t selectionRev)
{
    if ( !g_netShared.Guest() )
        return;
    (void)briefId;
    (void)level;
    s_follow.Begin(openSerial, selectionRev);
    s_shownSerial = 0;
    s_localMovieDone = false;
    s_noVideo = false;
    s_held = false;
    s_briefHold = s_holdLogged = false;
    s_guestPages.Reset();
}

void BriefingShown(NC_STACK_ypaworld *yw, int briefId, int level, uint32_t openSerial)
{
    s_yw = yw;
    NC_STACK_winp::SetPadPage(true);   // the controller's A / B are the shared briefing's (BriefFrame)
    if ( g_netShared.Host() )
    {
        s_hb = HostBrief();
        s_hb.id = (uint8_t)briefId;
        s_hb.level = (uint32_t)level;
        s_hb.openSerial = openSerial;
        s_hb.selectionRev = g_netShared.selectionRev;
        if ( yw->_briefScreen.Stage == TBriefengScreen::STAGE_MOVIE )
        {
            s_hb.movie = MovieNumber(yw, yw->_briefScreen.MovieStr);
            Log(fmt::sprintf("host: briefing %d of mission %d starts with a video (number %d)", briefId, level, (int)s_hb.movie));
        }
        HostBriefSend(yw, true);
        return;
    }
    s_shownSerial = openSerial;
    s_guestPages.Reset();
    // a guest never starts a video of its own here (its own first contacts do not count in a co-op briefing): it
    // plays the host's when the host's state says it plays
    if ( yw->_briefScreen.Stage == TBriefengScreen::STAGE_MOVIE )
    {
        Log("guest: this computer's own briefing video is not played: the host's video is followed");
        yw->_briefScreen.Stage = TBriefengScreen::STAGE_LOADED;
        yw->_firstContactFaction = 0;
    }
}

void BriefFrame(NC_STACK_ypaworld *yw)
{
    if ( yw->_levelInfo.State != TLevelInfo::STATE_BRIEFING || !g_netShared.Active() )
        return;
    TBriefengScreen &b = yw->_briefScreen;
    s_yw = yw;
    // the controller: A = the host's GO (the briefing's start), B = BACK
    const uint32_t pad = NC_STACK_winp::TakePadPresses();
    if ( (pad & (1u << PadRemap::BTN_A)) && g_netShared.Host() && b.Stage != TBriefengScreen::STAGE_MOVIE )
    {
        Log("host: the controller's A in the briefing: GO");
        b.Stage = TBriefengScreen::STAGE_PLAYLEVEL;
        return;
    }
    if ( pad & (1u << PadRemap::BTN_B) )
    {
        Log("the controller's B in the briefing: back");
        b.Stage = TBriefengScreen::STAGE_CANCEL;
        return;
    }
    if ( g_netShared.Host() )
    {
        s_hb.pages.Observe(b.Stage, b.ActiveElementID);
        HostBriefSend(yw, false);
        return;
    }
    s_briefHold = false;
    if ( !s_shownSerial || s_follow.openSerial != s_shownSerial )
        return;   // the host's state for this briefing is not here yet
    // the host's video: played here when this computer has it, else the text briefing at once (and said so)
    if ( s_follow.VideoPlaying() && !s_localMovieDone && b.Stage != TBriefengScreen::STAGE_MOVIE )
    {
        s_localMovieDone = true;
        const std::string file = MovieFile(yw, s_follow.now.movie);
        if ( MovieThere(file) )
        {
            Log(fmt::sprintf("guest: the host's video %d (%s) starts here too", (int)s_follow.now.movie, file.c_str()));
            b.MovieStr = file;
            b.Stage = TBriefengScreen::STAGE_MOVIE;
            return;
        }
        s_noVideo = true;
        s_noVideoAt = Now();
        Log(fmt::sprintf("guest: the host's video %d is not on this computer (%s): the text briefing is shown", (int)s_follow.now.movie,
                         file.empty() ? "no file named" : file.c_str()));
    }
    if ( s_follow.VideoEnded() )
        s_localMovieDone = true;   // a video the host already finished is never started late
    if ( b.Stage == TBriefengScreen::STAGE_MOVIE )
        return;
    // this guest's copy of the video ended first (skipped or shorter): its briefing waits for the host's end
    const bool hold = s_follow.VideoPlaying() && s_localMovieDone && !s_noVideo;
    if ( hold != s_held )
    {
        s_held = hold;
        b.TimerStatus = hold ? TBriefengScreen::TIMER_STOP : TBriefengScreen::TIMER_NORMAL;
        Log(hold ? "guest: its video ended before the host's: the briefing waits for the host's" : "guest: the host's video ended: the briefing goes on");
    }
    if ( hold )
    {
        b.TimerStatus = TBriefengScreen::TIMER_STOP;
        return;
    }
    // the host's page: from the start once per return to the start, then forward until it is on the host's page
    const uint16_t mine = s_guestPages.Observe(b.Stage, b.ActiveElementID);
    const BriefMove move = BriefDecide(&s_follow, mine, b.Stage, b.ActiveElementID, Now());
    s_briefHold = move == BM_HOLD;
    if ( s_briefHold != s_holdLogged )
    {
        s_holdLogged = s_briefHold;
        Log(fmt::sprintf("guest: %s (page %d stage %d element %d here; the host's page %d stage %d element %d)",
                         s_briefHold ? "the briefing holds on the host's page" : "the briefing moves on", (int)mine, b.Stage,
                         b.ActiveElementID, (int)s_follow.now.page, (int)s_follow.now.stage, (int)s_follow.now.element));
    }
    switch ( move )
    {
    case BM_RESTART:
        b.TimerStatus = TBriefengScreen::TIMER_RESTART;
        s_guestPages.Reset();
        Log("guest: the host's briefing from its start");
        break;
    case BM_NEXT:
        if ( b.TimerStatus == TBriefengScreen::TIMER_NORMAL )
        {
            b.TimerStatus = TBriefengScreen::TIMER_FAST;
            Log(fmt::sprintf("guest: the host's next briefing part (page %d here, %d on the host)", (int)mine, (int)s_follow.now.page));
        }
        break;
    default:
        break;
    }
}

bool BriefStep(NC_STACK_ypaworld *yw, bool restart)
{
    if ( !CoopPage::InBriefing() )
        return true;
    if ( g_netShared.Guest() )
        return false;   // the host leads the briefing's pages
    if ( restart )
    {
        s_hb.restarts++;
        s_hb.pages.Reset();
    }
    HostBriefSend(yw, true);
    return true;
}

void BriefClock(NC_STACK_ypaworld *yw)
{
    if ( !s_briefHold || !g_netShared.Guest() || !CoopPage::InBriefing() )
        return;
    TBriefengScreen &b = yw->_briefScreen;
    if ( b.TimerStatus != TBriefengScreen::TIMER_NORMAL )
        return;   // a step forward, a return to the start or the video's wait: not held here
    b.CurrTime = HoldClock(b.Stage, b.ActiveElementID, b.StartTime, b.CurrTime);
}

bool BriefRewind(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() || !CoopPage::InBriefing() )
        return false;
    TBriefengScreen &b = yw->_briefScreen;
    const int to = RewindStage(b.Stage);
    if ( to >= 0 )
    {
        // the first part again, as the briefing first showed it: its objects added afresh, its text from the start
        b.Objects.clear();
        b.AddObjectsFlag = true;
        b.TextTime = b.CurrTime;
        b.ViewingObject = TBriefObject();
        b.SelectedObjID = -1;
        b.Stage = to;
    }
    // both computers count the pages from here
    if ( g_netShared.Host() )
        s_hb.pages.Reset();
    else
        s_guestPages.Reset();
    s_briefHold = false;
    Log(fmt::sprintf("the briefing from its first part (stage %d)", b.Stage));
    return true;
}

bool InMovie()
{
    return s_inMovie;
}

void MovieStarts(NC_STACK_ypaworld *yw)
{
    if ( !CoopPage::InBriefing() || !g_netShared.Active() )
        return;
    s_yw = yw;
    if ( g_netShared.Host() && s_hb.id )
    {
        s_hb.video = VS_PLAYING;
        HostBriefSend(yw, true);
        yw->_netDriver->FlushBroadcastBuffer();
    }
    s_inMovie = true;
    s_movieIndex++;
    System::TMovie::SetTick(MovieTick);
}

void MovieEnds(NC_STACK_ypaworld *yw)
{
    if ( !s_inMovie )
        return;
    // the player has returned: what the messages left for now is done here, once
    s_inMovie = false;
    System::TMovie::SetTick(nullptr);
    if ( g_netShared.Host() && s_hb.video == VS_PLAYING )
    {
        s_hb.video = VS_ENDED;
        HostBriefSend(yw, true);
    }
    CoopPage::AfterMovie(yw);
}

bool GuestOverlay(std::string *line)
{
    if ( !g_netShared.Guest() )
        return false;
    if ( s_noVideo && Now() - s_noVideoAt < 8000 )
    {
        *line = Adv(Locale::ADV_BRIEF_NO_VIDEO);
        return true;
    }
    if ( s_held )
    {
        *line = Adv(Locale::ADV_BRIEF_WAIT_VIDEO);
        return true;
    }
    return false;
}

void SessionEnd()
{
    // the session ended with the map on this screen (left, the host gone, refused): the title is back; the page opens
    // its menu over it
    if ( s_onMap && s_yw && s_yw->_GameShell && s_yw->_GameShell->EnvMode == ENVMODE_SINGLEPLAY &&
         s_yw->_levelInfo.State == TLevelInfo::STATE_MENU )
    {
        UserData *u = s_yw->_GameShell;
        u->sub_bar_button->HideScreen();
        u->titel_button->ShowScreen();
        u->EnvMode = ENVMODE_TITLE;
        u->DevEnvModePending = true;
        Log("the session ended on the shared map: the title again");
    }
    if ( s_onMap )
        NC_STACK_winp::SetPadPage(false);
    s_onMap = false;
    s_hostOpen = false;
    s_hostEnd = 0;
    s_built = MapState();
    for ( int i = 0; i < kSeats; i++ )
    {
        s_ackRev[i] = s_ackGen[i] = s_sentAt[i] = s_sentRev[i] = 0;
        s_seatStateSeen[i] = 0;
        s_returnedSeen[i] = false;
    }
    s_view = View();
    s_pointers.Clear();
    s_ptrStateSeq = s_ptrStateRev = 0;
    s_ptrSeq = 0;
    s_pointerSeq = 0;
    s_guestOptOut = false;
    s_foreign = false;
    s_noPictures = false;
    s_toldWhy = false;
    s_refuseText = 0;
    s_hover = 0;
    s_hb = HostBrief();
    s_follow = BriefFollow();
    s_shownSerial = 0;
    s_localMovieDone = s_noVideo = s_held = false;
    s_briefHold = s_holdLogged = false;
    if ( s_inMovie )
        System::TMovie::SetTick(nullptr);
    s_inMovie = false;
    CoopChat::SessionEnd();
}

#ifdef UA_TEST_HOOKS
// test aid: a point inside a region of the map picture (the region's pixel nearest to its centre), in thousandths of
// the menu's logical screen (false: the region is not on the picture)
bool TestRegionPoint(NC_STACK_ypaworld *yw, int region, int *fx, int *fy)
{
    NC_STACK_bitmap *mask = yw->_globalMapRegions.MaskImage;
    if ( !mask || region <= 0 || region >= kRegions )
        return false;
    ResBitmap *bm = mask->GetBitmap();
    if ( !bm || !bm->swTex )
        return false;
    long long sx = 0, sy = 0, n = 0;
    SDL_LockSurface(bm->swTex);
    for ( int y = 0; y < bm->height; y++ )
    {
        const uint8_t *ln = (const uint8_t *)bm->swTex->pixels + y * bm->swTex->pitch;
        for ( int x = 0; x < bm->width; x++ )
            if ( ln[x] == region )
            {
                sx += x;
                sy += y;
                n++;
            }
    }
    int bx = -1, by = -1;
    long long best = -1;
    if ( n )
    {
        const long long cx = sx / n, cy = sy / n;
        for ( int y = 0; y < bm->height; y++ )
        {
            const uint8_t *ln = (const uint8_t *)bm->swTex->pixels + y * bm->swTex->pitch;
            for ( int x = 0; x < bm->width; x++ )
                if ( ln[x] == region )
                {
                    const long long d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                    if ( best < 0 || d < best )
                    {
                        best = d;
                        bx = x;
                        by = y;
                    }
                }
        }
    }
    SDL_UnlockSurface(bm->swTex);
    if ( bx < 0 )
        return false;
    const auto v = CampaignUI::Picture(yw);
    *fx = (int)((v.x + (bx+0.5)*v.w/bm->width) * 1000.0 / yw->_screenSize.x);
    *fy = (int)((v.y + (by+0.5)*v.h/bm->height) * 1000.0 / yw->_screenSize.y);
    return true;
}

int TestPage()
{
    return g_netShared.Host() ? (int)s_hb.pages.count : (int)s_guestPages.count;
}

int TestSelected()
{
    return s_view.valid ? (int)s_view.state.selected : 0;
}

// test aids: the map's view as text
void LogView(NC_STACK_ypaworld *yw, const char *why)
{
    int won = 0, open = 0, locked = 0;
    for ( int i = 1; i < kRegions; i++ )
    {
        won += s_view.state.status[i] == ST_COMPLETED;
        open += s_view.state.status[i] == ST_ENABLED;
        locked += s_view.state.status[i] == ST_DISABLED;
    }
    // and this computer's own campaign table, which the shared map never writes (its states and its geometry)
    int ownWon = 0, ownOpen = 0;
    uint32_t h = 2166136261u, g = 2166136261u;
    if ( yw )
        for ( int i = 1; i < kRegions; i++ )
        {
            const TMapRegionInfo &mr = yw->_globalMapRegions.MapRegions[i];
            const int st = mr.Status;
            ownWon += st == ST_COMPLETED;
            ownOpen += st == ST_ENABLED;
            h = (h ^ (uint32_t)(st & 0xff)) * 16777619u;
            const float f[4] = {mr.Rect.left, mr.Rect.top, mr.Rect.right, mr.Rect.bottom};
            const uint8_t *p = (const uint8_t *)f;
            for ( size_t k = 0; k < sizeof(f); k++ )
                g = (g ^ p[k]) * 16777619u;
        }
    Log(fmt::sprintf("view (%s): %s, map %u, %d won, %d open, %d locked, mission %d, hover %d%s; own table: %d won, %d open, "
                     "digest %08x, geometry %08x, selected %d",
                     why, s_view.valid ? "held" : "none", s_view.state.mapRev, won, open, locked, (int)s_view.state.selected,
                     (int)s_view.hover, Pending() ? " (waiting for its selection)" : "", ownWon, ownOpen, h, g,
                     yw ? (int)yw->_globalMapRegions.SelectedRegion : -1));
}
#endif

} // namespace CoopMap
