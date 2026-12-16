// 2026-12-14: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 948dc17, GPL-2): a middle click on
// the tactical map pings that place, drawn as a square that keeps opening out (their CoopPing, CoopPingAdd and the map
// drawing). The host's checks, the kinds, the 3D marker, the edge arrow and the drawing below are this game's own.
//
// Pings in a shared-station mission (src/coop_ping.h has the rules and the messages). Only the host decides: a guest's
// ping is an ask, the host checks it and sends every ping to every player in the mission, its own included.
#include "coop_ping.h"

#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "coop_chat.h"
#include "coop_control.h"
#include "coop_prefs.h"
#include "coop_tactical.h"
#include "font.h"
#include "fmtlib/printf.h"
#include "locale/locale.h"
#include "net_msgcheck.h"
#include "net_seats.h"
#include "order_queue.h"
#include "relations.h"
#include "shared_play.h"
#include "system/gfx.h"
#include "system/inpt.h"
#include "system/sound.h"
#include "windp.h"
#include "winp.h"
#include "world/tools.h"
#include "yw.h"
#include "yw_internal.h"
#include "yw_net.h"
#include "ypabact.h"
#include "ypagun.h"
#include "yparobo.h"

extern tehMap robo_map;
Common::Point sub_4F681C(vec2d in);

namespace CoopPing
{
bool g_any = false;

namespace
{
bool s_on = false;
Board s_board;
RateWindow s_rate[kSeats];          // the host: each seat's recent pings
RateWindow s_selfRate;              // this computer's own key and clicks (the host checks again)
AskBudget s_asks[kSeats];           // the host: every ask of a seat, refused or not
uint32_t s_serial = 0;              // the host: the last ping's serial this mission
uint32_t s_askNumber = 0;           // a guest: its last ask's number
int s_sent = 0, s_shown = 0, s_refused[8] = {0}, s_unread = 0;

uint32_t Wall() { return SDL_GetTicks(); }

int MySeat() { return NetSeats::SeatOfWire(g_netShared.mySeat); }

SDL_Color Sdl(const CoopTactical::Rgb &c, uint8_t k = 255)
{
    SDL_Color o;
    o.r = (uint8_t)(c.r * k / 255);
    o.g = (uint8_t)(c.g * k / 255);
    o.b = (uint8_t)(c.b * k / 255);
    o.a = 255;
    return o;
}

std::string KindText(int kind)
{
    return Locale::Text::Advanced(kind == PK_ATTACK ? Locale::ADV_PING_ATTACK : kind == PK_HELP ? Locale::ADV_PING_HELP : Locale::ADV_PING_LOOK);
}

// the name shown with a ping: with the seat's number first in the colour-blind safe colours, as over units
std::string SeatName(int seat)
{
    if ( seat < 0 || seat >= kSeats )
        return std::string();
    const std::string &n = g_netShared.table.slots[seat].name;
    return CoopTactical::SeatNumbers() ? std::to_string(seat + 1) + " " + n : n;
}

// any unit of any station by id, the stations' guns included (nullptr: not on this computer)
NC_STACK_ypabact *FindUnit(NC_STACK_ypaworld *yw, uint32_t gid)
{
    if ( !yw || !gid )
        return nullptr;
    for ( NC_STACK_ypabact *robo : yw->_unitsList )
    {
        if ( robo->_gid == gid )
            return robo;
        for ( NC_STACK_ypabact *c : robo->_kidList )
        {
            if ( c->_gid == gid )
                return c;
            for ( NC_STACK_ypabact *k : c->_kidList )
                if ( k->_gid == gid )
                    return k;
        }
        if ( NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(robo) )
            for ( World::TRoboGun &g : r->GetGuns() )
                if ( g.gun_obj && g.gun_obj->_gid == gid )
                    return g.gun_obj;
    }
    return nullptr;
}

bool Alive(const NC_STACK_ypabact *u)
{
    return u && u->_status != BACT_STATUS_DEAD && u->_status != BACT_STATUS_CREATE && u->_status != BACT_STATUS_BEAM &&
           u->_bact_type != BACT_TYPES_MISSLE;
}

int OurOwner(NC_STACK_ypaworld *yw)
{
    return yw && yw->_userRobo ? yw->_userRobo->_owner : 0;
}

// whose a unit is: its station's owner when it has a station (a guest's copy of the shared station's guns carries
// owner 0 while its station is the shared one), else its own
int OwnerOf(const NC_STACK_ypabact *u)
{
    return u->_host_station ? u->_host_station->_owner : u->_owner;
}

// a unit the shared side may point at: its own and its allies' always, anyone else's while that side sees it
bool Seen(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u)
{
    const int me = OurOwner(yw);
    return u && (Relations::Friendly(me, OwnerOf(u)) || Orders::SideSees(yw, u, me));
}

Side UnitSide(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u)
{
    if ( !Alive(u) )
        return SIDE_NONE;
    return Relations::Friendly(OurOwner(yw), OwnerOf(u)) ? SIDE_OURS : SIDE_ENEMY;
}

// the sector's building, when the shared side sees the sector and somebody owns it
Side BuildingSide(NC_STACK_ypaworld *yw, float x, float z)
{
    const Common::Point c = World::PositionToSectorID(x, z);
    if ( !yw->IsGamePlaySector(c) )
        return SIDE_NONE;
    const cellArea &cell = yw->_cells(c);
    switch ( cell.PurposeType )
    {
    case cellArea::PT_POWERSTATION:
    case cellArea::PT_BUILDINGS:
    case cellArea::PT_TECHUPGRADE:
    case cellArea::PT_GATECLOSED:
    case cellArea::PT_GATEOPENED:
    case cellArea::PT_STOUDSON:
        break;
    default:
        return SIDE_NONE;
    }
    if ( cell.owner == 0 || !cell.IsCanSee(OurOwner(yw)) )
        return SIDE_NONE;
    return Relations::Friendly(OurOwner(yw), cell.owner) ? SIDE_OURS : SIDE_ENEMY;
}

float MapWidth(NC_STACK_ypaworld *yw) { return yw->_mapSize.x * World::CVSectorLength; }
float MapHeight(NC_STACK_ypaworld *yw) { return yw->_mapSize.y * World::CVSectorLength; }

// the nearest unit at a map place that the shared side sees, within radius (0 none)
uint32_t PickNear(NC_STACK_ypaworld *yw, float x, float z, float radius)
{
    const Common::Point c = World::PositionToSectorID(x, z);
    NC_STACK_ypabact *best = nullptr;
    float bestD = radius * radius;
    for ( int dy = -1; dy <= 1; dy++ )
        for ( int dx = -1; dx <= 1; dx++ )
        {
            const Common::Point n(c.x + dx, c.y + dy);
            if ( !yw->IsGamePlaySector(n) )
                continue;
            for ( NC_STACK_ypabact *u : yw->_cells(n).unitsList )
            {
                if ( !Alive(u) || !Seen(yw, u) )
                    continue;
                const float ex = u->_position.x - x, ez = u->_position.z - z;
                const float d = ex * ex + ez * ez;
                if ( d <= bestD )
                {
                    bestD = d;
                    best = u;
                }
            }
        }
    return best ? best->_gid : 0;
}

// ---- showing -----------------------------------------------------------------------------------------------------------
void Show(NC_STACK_ypaworld *yw, const Ping &p)
{
    if ( !s_board.Add(p, Wall()) )
        return;
    s_shown++;
    g_any = true;
    const bool mine = p.seat == MySeat();
    printf("[PING] t=%u %s: seat %d (%s) %s from the %s at %.0f,%.0f unit %u serial %u%s\n", yw->_timeStamp,
           g_netShared.Host() ? "host" : "guest", p.seat, SeatName(p.seat).c_str(), KindName(p.kind), SourceName(p.source), p.x, p.z,
           p.unit, p.serial, mine ? " (mine)" : CoopPrefs::Current().pings ? "" : " (not shown: Show pings is off)");
    fflush(stdout);
    if ( mine )
        CoopChat::Notice(fmt::sprintf(Locale::Text::Advanced(Locale::ADV_PING_SENT), KindText(p.kind)));
    else if ( CoopPrefs::Current().pings && yw->_GameShell )
        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, World::SOUND_ID_ATTEN);
}

// ---- the host ----------------------------------------------------------------------------------------------------------
// one ping from a seat: checked, classified from this world, sent to every player in the mission and shown here
Verdict HostTake(NC_STACK_ypaworld *yw, int seat, uint32_t generation, bool seated, const Ask &a)
{
    Facts f;
    f.seated = seated;
    f.x = a.x;
    f.z = a.z;
    f.width = MapWidth(yw);
    f.height = MapHeight(yw);
    f.unit = a.unit;
    NC_STACK_ypabact *u = a.unit ? FindUnit(yw, a.unit) : nullptr;
    f.unitAlive = Alive(u);
    f.unitSeen = f.unitAlive && Seen(yw, u);
    if ( u )
    {
        f.unitX = u->_position.x;
        f.unitZ = u->_position.z;
    }
    const Verdict v = seated && seat >= 0 && seat < kSeats ? Check(f, s_rate[seat], Wall()) : V_NO_SEAT;
    if ( v != V_OK )
    {
        s_refused[v & 7]++;
        printf("[PING] t=%u host: seat %d ask %u refused: %s\n", yw->_timeStamp, seat, a.number, VerdictName(v));
        fflush(stdout);
        return v;
    }
    Ping p;
    p.serial = ++s_serial ? s_serial : ++s_serial;
    p.seat = (uint8_t)seat;
    p.generation = generation;
    p.source = a.source;
    p.x = u ? u->_position.x : a.x;
    p.z = u ? u->_position.z : a.z;
    p.kind = Classify(UnitSide(yw, u), BuildingSide(yw, p.x, p.z));
    p.unit = p.kind == PK_LOOK ? 0 : (u ? u->_gid : 0);
    p.hostMs = yw->_timeStamp;
    uint8_t b[kPingBytes];
    EncodePing(p, b);
    CoopControl::SendToActive(yw, kPingKind, b, kPingBytes, true);
    yw->_netDriver->FlushBroadcastBuffer();
    Show(yw, p);
    return V_OK;
}

bool OnAsk(const CoopControl::Inbound &in)
{
    if ( !s_on || !g_netShared.Host() || !NetSeats::GuestSeat(in.seat) )
        return false;
    // counted before it is read: past the seat's budget an ask costs the host nothing (one line a window says so)
    AskBudget &budget = s_asks[in.seat];
    if ( !budget.Allow(Wall()) )
    {
        s_unread++;
        if ( budget.dropped == 1 )
        {
            printf("[PING] host: seat %d sends asks too fast: the rest of this window are dropped unread\n", in.seat);
            fflush(stdout);
        }
        return true;
    }
    Ask a;
    if ( !DecodeAsk(in.msg.payload, in.msg.payloadBytes, &a) )
    {
        printf("[PING] host: seat %d sent an ask that does not fit (%u bytes)\n", in.seat, (unsigned)in.msg.payloadBytes);
        return false;
    }
    // the seat is the connection's; it must be in this mission (not still joining it) under the same binding
    const NetSeats::Slot &s = g_netShared.table.slots[in.seat];
    const bool seated = s.state == NetSeats::MISSION && !s.provisional && s.generation == in.binding.generation;
    HostTake(in.yw, in.seat, in.binding.generation, seated, a);
    return true;
}

// ---- a guest -----------------------------------------------------------------------------------------------------------
bool OnPing(const CoopControl::Inbound &in)
{
    if ( !s_on || !g_netShared.Guest() || !in.msg.mission || in.msg.mission != SharedPlay::MissionNumber() )
        return false;
    Ping p;
    if ( !DecodePing(in.msg.payload, in.msg.payloadBytes, &p) )
        return false;
    // a seat that changed hands since: not shown under the new player's name; a place outside this map: not shown
    switch ( GuestCheck(p, g_netShared.table.slots[p.seat].generation, MapWidth(in.yw), MapHeight(in.yw)) )
    {
    case G_OTHER_PLAYER:
        printf("[PING] guest: ping %u of seat %d is from an earlier player there: not shown\n", p.serial, p.seat);
        return true;
    case G_NOT_IN_MAP:
        printf("[PING] guest: ping %u of seat %d is outside the map: not shown\n", p.serial, p.seat);
        return true;
    default:
        break;
    }
    Show(in.yw, p);
    return true;
}

// ---- this computer's own ping ------------------------------------------------------------------------------------------
void Send(NC_STACK_ypaworld *yw, Source src, float x, float z, uint32_t unit, bool limit)
{
    if ( !s_on || !yw->_userRobo )
        return;
    if ( limit && !s_selfRate.Allow(Wall()) )
    {
        printf("[PING] t=%u too many pings: not sent\n", yw->_timeStamp);
        return;
    }
    Ask a;
    a.number = ++s_askNumber ? s_askNumber : ++s_askNumber;
    a.source = (uint8_t)src;
    a.x = x;
    a.z = z;
    a.unit = unit;
    s_sent++;
    if ( g_netShared.Host() )
    {
        const NetSeats::Slot &h = g_netShared.table.slots[NetSeats::kHostSeat];
        HostTake(yw, NetSeats::kHostSeat, h.generation, true, a);
        return;
    }
    uint8_t b[kAskBytes];
    EncodeAsk(a, b);
    CoopControl::SendToHost(yw, kAskKind, b, kAskBytes, true);
    yw->_netDriver->FlushBroadcastBuffer();
    printf("[PING] t=%u guest: ask %u from the %s at %.0f,%.0f unit %u\n", yw->_timeStamp, a.number, SourceName(src), x, z, unit);
    fflush(stdout);
}

// what lies under the sight: a locked target, else what the sight's ray meets first (a unit or the ground)
bool ViewPick(NC_STACK_ypaworld *yw, float *x, float *z, uint32_t *unit)
{
    *unit = 0;
    NC_STACK_ypabact *locked = yw->_guiVisor.field_18;
    if ( Alive(locked) && Seen(yw, locked) )
    {
        *x = locked->_position.x;
        *z = locked->_position.z;
        *unit = locked->_gid;
        return true;
    }
    // the sight: the weapon sight's aim in a vehicle, the screen's middle in the station and its guns
    float sx = 0.0f, sy = 0.0f;
    if ( yw->_userUnit && yw->_userUnit != yw->_userRobo && yw->_userUnit->_bact_type != BACT_TYPES_GUN )
    {
        sx = yw->_guiVisor.field_10;
        sy = yw->_guiVisor.field_14;
    }
    mat3x3 corrected = yw->_viewerRotation;
    GFX::Engine.matrixAspectCorrection(corrected, true);
    vec3d dir(corrected.m00 * sx + corrected.m10 * sy + corrected.m20, corrected.m01 * sx + corrected.m11 * sy + corrected.m21,
              corrected.m02 * sx + corrected.m12 * sy + corrected.m22);
    const float len = dir.length();
    if ( !(len > 1e-6f) )
        return false;
    dir = dir * (1.0f / len);
    yw_arg150 a150;
    a150.field_24 = nullptr;
    a150.pos = yw->_viewerPosition;
    a150.field_18 = dir * yw->_simVizLimit;
    a150.unit = yw->_viewerBact;
    ypaworld_arg136 a149;
    a149.stPos = a150.pos;
    a149.vect = a150.field_18;
    a149.flags = 0;
    yw->ypaworld_func149(&a149);
    yw->ypaworld_func150(&a150);
    const float groundD = a149.isect ? (a149.isectPos - yw->_viewerPosition).length() : 1e30f;
    NC_STACK_ypabact *u = a150.field_24;
    if ( Alive(u) && Seen(yw, u) && a150.field_28 <= groundD )
    {
        *x = u->_position.x;
        *z = u->_position.z;
        *unit = u->_gid;
        return true;
    }
    if ( !a149.isect )
        return false;
    *x = a149.isectPos.x;
    *z = a149.isectPos.z;
    return true;
}

void PingView(NC_STACK_ypaworld *yw, bool limit)
{
    float x = 0.0f, z = 0.0f;
    uint32_t unit = 0;
    if ( !ViewPick(yw, &x, &z, &unit) )
    {
        printf("[PING] t=%u nothing under the sight within view range: no ping\n", yw->_timeStamp);
        fflush(stdout);
        return;
    }
    Send(yw, SRC_VIEW, x, z, unit, limit);
}

// ---- drawing -----------------------------------------------------------------------------------------------------------
// the place a ping is drawn at now: a followed unit's own place while it lives here (kept for when it is gone)
void Follow(NC_STACK_ypaworld *yw)
{
    for ( int i = 0; i < s_board.n; i++ )
    {
        Ping &p = s_board.item[i].ping;
        if ( !p.unit )
            continue;
        NC_STACK_ypabact *u = FindUnit(yw, p.unit);
        if ( Alive(u) )
        {
            p.x = u->_position.x;
            p.z = u->_position.z;
        }
    }
}

// the seats' generations now (0: free)
void Generations(uint32_t out[kSeats])
{
    for ( int s = 0; s < kSeats; s++ )
        out[s] = g_netShared.table.slots[s].generation;
}

// a ping is drawn while its seat is still held by the player who made it (Frame drops it otherwise; checked here again
// for a seat that changed hands since this frame's Frame)
bool Drawn(const Ping &p)
{
    if ( p.seat >= kSeats || g_netShared.table.slots[p.seat].generation != p.generation )
        return false;
    return CoopPrefs::Current().pings || p.seat == MySeat();
}

float GroundY(NC_STACK_ypaworld *yw, const Ping &p, float *top)
{
    NC_STACK_ypabact *u = p.unit ? FindUnit(yw, p.unit) : nullptr;
    if ( Alive(u) )
    {
        *top = u->_position.y - std::max(150.0f, u->_radius * 2.0f);
        return u->_position.y;
    }
    const Common::Point c = World::PositionToSectorID(p.x, p.z);
    const float y = yw->IsGamePlaySector(c) ? yw->_cells(c).height : 0.0f;
    *top = y - 300.0f;
    return y;
}

// camera space of a world place (x right, y down, z ahead), as the 3D marks of the players project
void Camera(NC_STACK_ypaworld *yw, float wx, float wy, float wz, float *x, float *y, float *z)
{
    const float dx = wx - yw->_viewerPosition.x, dy = wy - yw->_viewerPosition.y, dz = wz - yw->_viewerPosition.z;
    mat3x3 c = yw->_viewerRotation;
    GFX::Engine.matrixAspectCorrection(c, false);
    *x = c.m00 * dx + c.m01 * dy + c.m02 * dz;
    *y = c.m10 * dx + c.m11 * dy + c.m12 * dz;
    *z = c.m20 * dx + c.m21 * dy + c.m22 * dz;
}

int TextW(NC_STACK_ypaworld *yw, const std::string &s)
{
    const int w = GFX::Engine.TextWidth(s);
    return w >= 0 ? w : yw->_guiTiles[15]->GetWidth(s);
}

// a line of text, its top left at x, y (pixels from the screen's middle)
void Text(NC_STACK_ypaworld *yw, CmdStream *cur, int x, int y, const CoopTactical::Rgb &c, const std::string &s)
{
    const int w = TextW(yw, s) + 4;
    FontUA::select_tileset(cur, 15);
    FontUA::set_center_xpos(cur, (int16_t)x);
    FontUA::set_center_ypos(cur, (int16_t)y);
    FontUA::set_txtColor(cur, c.r, c.g, c.b);
    FontUA::FormateClippedText(yw->_guiTiles[15], cur, s, w, 32);
}

void Line(int x0, int y0, int x1, int y1)
{
    GFX::Engine.raster_func201(Common::Line(Common::Point(x0, y0), Common::Point(x1, y1)));
}

// a ring of 12 sides around a point, with a dark edge outside it
void Ring(int cx, int cy, float r, const CoopTactical::Rgb &c)
{
    for ( int pass = 0; pass < 2; pass++ )
    {
        const float rr = r + (pass == 0 ? 1.0f : 0.0f);
        GFX::Engine.raster_func217(pass == 0 ? Sdl(c, 0) : Sdl(c));
        for ( int i = 0; i < 12; i++ )
        {
            const float a0 = (float)i * 6.2831853f / 12.0f, a1 = (float)(i + 1) * 6.2831853f / 12.0f;
            Line(cx + (int)lroundf(rr * cosf(a0)), cy + (int)lroundf(rr * sinf(a0)), cx + (int)lroundf(rr * cosf(a1)),
                 cy + (int)lroundf(rr * sinf(a1)));
        }
    }
}

// the kind's sign in the middle: attack a cross, help a plus, look a small diamond
void Sign(int cx, int cy, int s, int kind, const CoopTactical::Rgb &c)
{
    GFX::Engine.raster_func217(Sdl(c));
    if ( kind == PK_ATTACK )
    {
        Line(cx - s, cy - s, cx + s, cy + s);
        Line(cx - s, cy + s, cx + s, cy - s);
    }
    else if ( kind == PK_HELP )
    {
        Line(cx - s, cy, cx + s, cy);
        Line(cx, cy - s, cx, cy + s);
    }
    else
    {
        Line(cx - s, cy, cx, cy - s);
        Line(cx, cy - s, cx + s, cy);
        Line(cx + s, cy, cx, cy + s);
        Line(cx, cy + s, cx - s, cy);
    }
}

std::string Label(const Ping &p)
{
    return SeatName(p.seat) + ": " + KindText(p.kind);
}
} // namespace

// ---- the mission ---------------------------------------------------------------------------------------------------------
namespace
{
void Register()
{
    static bool done = false;
    if ( done )
        return;
    done = true;
    NetMsgCheck::ControlKind k;
    k.kind = kAskKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kAskBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_GUEST_TO_HOST;
    k.missionBound = true;
    k.reliable = true;
    k.name = "ping ask";
    if ( !CoopControl::Register(k, OnAsk) )
        printf("[PING] the ping ask control kind %d could not be registered\n", (int)kAskKind);
    k = NetMsgCheck::ControlKind();
    k.kind = kPingKind;
    k.version = 1;
    k.minPayload = k.maxPayload = kPingBytes;
    k.phases = NetMsgCheck::PB_MISSION;
    k.direction = NetMsgCheck::DIR_HOST_TO_GUEST;
    k.missionBound = true;
    k.reliable = true;
    k.liveness = false;   // display only
    k.name = "ping";
    if ( !CoopControl::Register(k, OnPing) )
        printf("[PING] the ping control kind %d could not be registered\n", (int)kPingKind);
}

void ClearAll()
{
    s_board.Clear();
    for ( RateWindow &r : s_rate )
        r = RateWindow();
    s_selfRate = RateWindow();
    for ( AskBudget &q : s_asks )
        q = AskBudget();
    s_serial = 0;
    s_askNumber = 0;
    s_sent = s_shown = s_unread = 0;
    for ( int &n : s_refused )
        n = 0;
    g_any = false;
}

#ifdef UA_TEST_HOOKS
// UA_PING_TEST="<game s>:<step>;..." in a shared mission, each step once at that mission time:
//   map look|help|attack   a map ping on a place of that kind (an empty sector, the own station, a seen enemy)
//   view                   a ping under the sight as the key does
//   flood <n>              n map pings at once (the host keeps kRateCount in kRateWindowMs)
//   out                    a ping outside the map;  gone   a ping on a unit that does not exist
struct TestStep
{
    int at = 0;
    std::string cmd, arg;
    bool done = false;
};
std::vector<TestStep> s_test;
bool s_testRead = false;
uint32_t s_t0 = 0;

void TestRead()
{
    s_testRead = true;
    const char *e = getenv("UA_PING_TEST");
    if ( !e )
        return;
    std::string all = std::string(e) + ";", item;
    for ( char ch : all )
    {
        if ( ch != ';' )
        {
            item += ch;
            continue;
        }
        const size_t colon = item.find(':');
        if ( colon != std::string::npos )
        {
            TestStep t;
            t.at = atoi(item.c_str());
            std::string c = item.substr(colon + 1);
            const size_t sp = c.find(' ');
            t.cmd = c.substr(0, sp);
            t.arg = sp == std::string::npos ? "" : c.substr(sp + 1);
            s_test.push_back(t);
        }
        item.clear();
    }
}

// a place of a kind for the test: false when the mission has none now
bool TestPlace(NC_STACK_ypaworld *yw, const std::string &kind, float *x, float *z, uint32_t *unit)
{
    *unit = 0;
    NC_STACK_ypabact *robo = yw->_userRobo;
    if ( kind == "help" )
    {
        *x = robo->_position.x;
        *z = robo->_position.z;
        *unit = robo->_gid;
        return true;
    }
    if ( kind == "attack" )
    {
        NC_STACK_ypabact *best = nullptr;
        float bestD = 1e30f;
        auto consider = [&](NC_STACK_ypabact *u) {
            if ( !Alive(u) || UnitSide(yw, u) != SIDE_ENEMY || !Seen(yw, u) )
                return;
            const float d = (u->_position - robo->_position).length();
            if ( d < bestD )
            {
                bestD = d;
                best = u;
            }
        };
        for ( NC_STACK_ypabact *r : yw->_unitsList )
        {
            consider(r);
            for ( NC_STACK_ypabact *c : r->_kidList )
            {
                consider(c);
                for ( NC_STACK_ypabact *k : c->_kidList )
                    consider(k);
            }
        }
        if ( best )
        {
            *x = best->_position.x;
            *z = best->_position.z;
            *unit = best->_gid;
            return true;
        }
        // no enemy unit in sight: a seen enemy building
        for ( int sy = 1; sy < yw->_mapSize.y - 1; sy++ )
            for ( int sx = 1; sx < yw->_mapSize.x - 1; sx++ )
            {
                const float cx = (sx + 0.5f) * World::CVSectorLength, cz = -(sy + 0.5f) * World::CVSectorLength;
                if ( BuildingSide(yw, cx, cz) == SIDE_ENEMY )
                {
                    *x = cx;
                    *z = cz;
                    return true;
                }
            }
        return false;
    }
    // look: the nearest sector to the station with no building and no unit in it
    float bestD = 1e30f;
    bool found = false;
    for ( int sy = 1; sy < yw->_mapSize.y - 1; sy++ )
        for ( int sx = 1; sx < yw->_mapSize.x - 1; sx++ )
        {
            const cellArea &cell = yw->_cells(Common::Point(sx, sy));
            if ( cell.PurposeType != cellArea::PT_NONE || !cell.unitsList.empty() )
                continue;
            const float cx = (sx + 0.5f) * World::CVSectorLength, cz = -(sy + 0.5f) * World::CVSectorLength;
            const float d = (float)(std::fabs(cx - robo->_position.x) + std::fabs(cz - robo->_position.z));
            if ( d < bestD )
            {
                bestD = d;
                *x = cx;
                *z = cz;
                found = true;
            }
        }
    return found;
}

void TestFrame(NC_STACK_ypaworld *yw)
{
    if ( !s_testRead )
        TestRead();
    const int secs = (int)((yw->_timeStamp - s_t0) / 1000);
    for ( TestStep &t : s_test )
    {
        if ( t.done || secs < t.at )
            continue;
        t.done = true;
        printf("[PING] test: %s %s\n", t.cmd.c_str(), t.arg.c_str());
        float x = 0.0f, z = 0.0f;
        uint32_t unit = 0;
        if ( t.cmd == "map" )
        {
            if ( TestPlace(yw, t.arg, &x, &z, &unit) )
                Send(yw, SRC_MAP, x, z, unit, false);
            else
                printf("[PING] test: no %s place in this mission now\n", t.arg.c_str());
        }
        else if ( t.cmd == "view" )
            PingView(yw, false);
        else if ( t.cmd == "flood" )
        {
            const int n = std::max(1, atoi(t.arg.c_str()));
            TestPlace(yw, "look", &x, &z, &unit);
            for ( int i = 0; i < n; i++ )
                Send(yw, SRC_MAP, x + 100.0f * i, z, 0, false);
        }
        else if ( t.cmd == "out" )
            Send(yw, SRC_MAP, -5000.0f, 5000.0f, 0, false);
        else if ( t.cmd == "gone" )
        {
            TestPlace(yw, "look", &x, &z, &unit);
            Send(yw, SRC_MAP, x, z, 0x7ffffff0u, false);
        }
        fflush(stdout);
    }
}
#endif
} // namespace

bool On()
{
    return s_on;
}

void MissionStart(NC_STACK_ypaworld *yw)
{
    if ( !g_netShared.Active() )
        return;
    Register();
    ClearAll();
    s_on = true;
#ifdef UA_TEST_HOOKS
    s_t0 = yw->_timeStamp;
    for ( TestStep &t : s_test )
        t.done = false;
#endif
    printf("[PING] %s: pings on (seat %d, Show pings %s)\n", g_netShared.Host() ? "host" : "guest", MySeat(), CoopPrefs::Current().pings ? "on" : "off");
    fflush(stdout);
}

void MissionStop(NC_STACK_ypaworld *yw)
{
    if ( !s_on )
        return;
    printf("[PING] %s: mission over: %d pings made here, %d shown, refused: no seat %d, outside the map %d, target gone %d, "
           "target unseen %d, too many %d, dropped unread %d\n",
           g_netShared.Host() ? "host" : "guest", s_sent, s_shown, s_refused[V_NO_SEAT], s_refused[V_NOT_IN_MAP], s_refused[V_TARGET_GONE],
           s_refused[V_TARGET_UNSEEN], s_refused[V_TOO_FAST], s_unread);
    fflush(stdout);
    ClearAll();
    s_on = false;
    (void)yw;
}

void Frame(NC_STACK_ypaworld *yw)
{
    if ( !s_on )
        return;
#ifdef UA_TEST_HOOKS
    TestFrame(yw);
#endif
    uint32_t gen[kSeats];
    Generations(gen);
    if ( const int gone = s_board.Forget(gen) )
    {
        printf("[PING] t=%u %d ping(s) taken off: the seat was given up or changed hands\n", yw->_timeStamp, gone);
        fflush(stdout);
    }
    s_board.Expire(Wall());
    Follow(yw);
    g_any = s_board.n > 0;
}

void MissionInput(NC_STACK_ypaworld *yw, TInputState *in, bool mission)
{
    if ( !s_on || !in || !mission || !yw || !yw->_GameShell || !yw->_userRobo )
        return;
    // the controller's action for it (src/pad_remap.cpp): the frame's hotkey, which no game hotkey uses
    if ( in->HotKeyID == kHotkeyId )
    {
        in->HotKeyID = -1;
        if ( !yw_MenuHoldsMission(yw) )
            PingView(yw, true);
        return;
    }
    const int16_t k = in->KbdLastHit;
    if ( k == Input::KC_NONE || in->HotKeyID >= 0 || NC_STACK_winp::LastHitWasRepeat() || yw->_GameShell->keyCatchMode ||
         yw_MenuHoldsMission(yw) )
        return;
    if ( k != yw->_GameShell->InputConfig[World::INPUT_BIND_COOP_PING].PKeyCode )
        return;
    // a game action on the same key keeps it (a button or a slider; a hotkey has the frame already)
    for ( size_t i = 1; i < yw->_GameShell->InputConfig.size(); i++ )
    {
        const UserData::TInputConf &c = yw->_GameShell->InputConfig[i];
        if ( (int)i == World::INPUT_BIND_COOP_PING || ((int)i >= World::INPUT_BIND_ALLY_HELP && (int)i <= World::INPUT_BIND_ALLY_TALK) )
            continue;
        if ( c.PKeyCode == k || c.NKeyCode == k )
            return;
    }
    if ( SDL_GetModState() & (KMOD_CTRL | KMOD_ALT | KMOD_GUI) )
        return;
    in->KbdLastHit = in->KbdLastDown = Input::KC_NONE;
    PingView(yw, true);
}

void MapClick(NC_STACK_ypaworld *yw, float x, float z, float radius)
{
    if ( !s_on || !yw || !yw->_userRobo )
        return;
    Send(yw, SRC_MAP, x, z, PickNear(yw, x, z, radius), true);
}

uint32_t DrawKey()
{
    uint32_t h = 2166136261u ^ (Wall() / 40);
    for ( int i = 0; i < s_board.n; i++ )
    {
        const Ping &p = s_board.item[i].ping;
        h = (h ^ p.serial) * 16777619u;
        h = (h ^ (uint32_t)(int32_t)p.x) * 16777619u;
        h = (h ^ (uint32_t)(int32_t)p.z) * 16777619u;
    }
    return h;
}

void DrawMap(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    if ( !s_on || !s_board.n )
        return;
    const uint32_t now = Wall();
    const int maxR = std::max(10, robo_map.field_1F8 / 24);
    for ( int i = 0; i < s_board.n; i++ )
    {
        const Shown &s = s_board.item[i];
        const Ping &p = s.ping;
        if ( !Drawn(p) )
            continue;
        const Common::Point c = sub_4F681C(vec2d(p.x, p.z));
        const int lx = c.x - robo_map.field_200, ly = c.y - robo_map.field_204;
        if ( lx < 0 || ly < 0 || lx >= robo_map.field_1F8 || ly >= robo_map.field_1FC )
            continue;
        const CoopTactical::Rgb col = CoopTactical::SeatColour(p.seat);
        const uint32_t age = now - s.bornMs;
        Ring(c.x, c.y, maxR * Pulse(age), col);
        Ring(c.x, c.y, 5.0f, col);
        Sign(c.x, c.y, 3, p.kind, col);
        if ( lx + 8 + TextW(yw, SeatName(p.seat)) < robo_map.field_1F8 )
            Text(yw, cur, c.x + 8, c.y - yw->_guiTiles[15]->h - 4, col, SeatName(p.seat));
    }
}

void Draw3D(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    if ( !s_on || !s_board.n || !yw->_userUnit )
        return;
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    const int fh = yw->_guiTiles[15]->h;
    const uint32_t now = Wall();
    for ( int i = 0; i < s_board.n; i++ )
    {
        const Shown &s = s_board.item[i];
        const Ping &p = s.ping;
        if ( !Drawn(p) )
            continue;
        const CoopTactical::Rgb col = CoopTactical::SeatColour(p.seat);
        float top = 0.0f;
        const float gy = GroundY(yw, p, &top);
        float bx, by, bz, tx, ty, tz;
        Camera(yw, p.x, gy, p.z, &bx, &by, &bz);
        Camera(yw, p.x, top, p.z, &tx, &ty, &tz);
        float sx, sy, angle;
        if ( !OnScreen(tx, ty, tz, 0.06f, &sx, &sy, &angle) )
        {
            // off the screen: an arrow at the edge pointing to it, the player's name beside it
            const int ax = (int)(sx * W / 2), ay = (int)(sy * H / 2);
            const float ca = cosf(angle), sa = sinf(angle);
            const int len = std::max(10, H / 40);
            const int px = ax + (int)(ca * len), py = ay + (int)(sa * len);
            const int lx = ax - (int)(sa * len / 2), ly = ay + (int)(ca * len / 2);
            const int rx = ax + (int)(sa * len / 2), ry = ay - (int)(ca * len / 2);
            GFX::Engine.raster_func217(Sdl(col));
            Line(px, py, lx, ly);
            Line(lx, ly, rx, ry);
            Line(rx, ry, px, py);
            const std::string &name = SeatName(p.seat);
            const int nw = TextW(yw, name);
            const int nx = std::max(-W / 2 + 2, std::min(W / 2 - nw - 2, ax - (int)(ca * len * 2) - nw / 2));
            const int ny = std::max(-H / 2 + 2, std::min(H / 2 - fh - 2, ay - (int)(sa * len * 2) - fh / 2));
            Text(yw, cur, nx, ny, col, name);
            continue;
        }
        const int mx = (int)(sx * W / 2), my = (int)(sy * H / 2);
        // a short leader line down to the place when that is on the screen too
        float gx, gyy, ga;
        if ( OnScreen(bx, by, bz, 0.0f, &gx, &gyy, &ga) )
        {
            GFX::Engine.raster_func217(Sdl(col));
            Line(mx, my, (int)(gx * W / 2), (int)(gyy * H / 2));
        }
        const int r = std::max(6, H / 60);
        Ring(mx, my, r * (0.6f + 0.4f * Pulse(now - s.bornMs)), col);
        Sign(mx, my, r / 2, p.kind, col);
        const std::string label = Label(p);
        const float dist = std::sqrt((p.x - yw->_viewerPosition.x) * (p.x - yw->_viewerPosition.x) +
                                     (p.z - yw->_viewerPosition.z) * (p.z - yw->_viewerPosition.z)) / World::CVSectorLength;
        const std::string d = fmt::sprintf(Locale::Text::Advanced(Locale::ADV_PING_DIST), fmt::sprintf("%.1f", dist));
        const int lw = TextW(yw, label), dw = TextW(yw, d);
        const int ly = std::max(-H / 2 + 2, my - r - 2 * fh - 4);
        Text(yw, cur, std::max(-W / 2 + 2, std::min(W / 2 - lw - 2, mx - lw / 2)), ly, col, label);
        Text(yw, cur, std::max(-W / 2 + 2, std::min(W / 2 - dw - 2, mx - dw / 2)), ly + fh + 1, col, d);
    }
}

int Marks(NC_STACK_ypaworld *yw, Mark *out, int cap)
{
    if ( !s_on || !yw )
        return 0;
    const uint32_t now = Wall();
    int n = 0;
    for ( int i = 0; i < s_board.n && n < cap; i++ )
    {
        const Shown &s = s_board.item[i];
        if ( !Drawn(s.ping) )
            continue;
        Mark &m = out[n++];
        m.seat = s.ping.seat;
        m.kind = s.ping.kind;
        m.x = s.ping.x;
        m.z = s.ping.z;
        float top = 0.0f;
        GroundY(yw, s.ping, &top);
        m.y = top;
        m.age = now - s.bornMs;
        // the headset's lettering is ASCII: the kind's text only where it is
        std::string kind = KindText(s.ping.kind);
        for ( char ch : kind )
            if ( (unsigned char)ch >= 128 )
            {
                kind = s.ping.kind == PK_ATTACK ? "!" : s.ping.kind == PK_HELP ? "+" : "?";
                break;
            }
        m.label = SeatName(s.ping.seat) + " " + kind;
    }
    return n;
}

} // namespace CoopPing
