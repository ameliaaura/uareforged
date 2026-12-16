// 2026-12-04: contains code adapted in part from UA-Coop-Edition by Lukimator (commit 98e9c9e), GPL-2: the players'
// marks and names in the 3D view, on the tactical map (nested corners, names beside them that avoid each other and
// stay inside the map, their text measured as drawn) and in the squad manager. Drawn from this game's view model
// (src/coop_tactical.h), with the game's own arrow, font and colours; nothing of theirs is drawn.
//
// What the interface draws about the other players of a shared-station mission. The draw sites call in only while
// somebody is shown (CoopTactical::g_shown); nothing here keeps a pointer between frames. Each player's name forms
// (whole, shortened, first letter, and the same as a station gun line) and their measured widths are made once per
// name, font and screen size; drawing then only picks one (fixed arrays, no strings built per frame).
#include "coop_tactical.h"

#include <algorithm>
#include <cctype>

#include "display_layout.h"
#include "font.h"
#include "locale/locale.h"
#include "fmtlib/printf.h"
#include "system/gfx.h"
#include "yw.h"
#include "yw_internal.h"
#include "ypabact.h"
#include "ypagun.h"
#include "yparobo.h"

extern tehMap robo_map;
extern squadMan squadron_manager;
Common::Point sub_4F681C(vec2d in);
int yw_OpenHudWindows(DisplayLayout::Box *out, int max);

namespace CoopTactical
{
namespace
{
SDL_Color Sdl(const Rgb &c)
{
    SDL_Color o;
    o.r = c.r;
    o.g = c.g;
    o.b = c.b;
    o.a = 255;
    return o;
}

// a unit of the shared station by id: its squads (two levels) and its guns; nullptr when it is not (or no longer) there
NC_STACK_ypabact *FindOurs(NC_STACK_ypaworld *yw, uint32_t gid)
{
    NC_STACK_ypabact *robo = yw->_userRobo;
    if ( !robo || !gid )
        return nullptr;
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
    return nullptr;
}

// the width of a text as the text layer draws it (its own font when there is one, else the 1998 font)
int TextW(NC_STACK_ypaworld *yw, const std::string &s)
{
    const int w = GFX::Engine.TextWidth(s);
    return w >= 0 ? w : yw->_guiTiles[15]->GetWidth(s);
}

// ---- the players' label forms, made once per set of names, font and screen size -----------------------------------
// Four forms per player (whole, cut to 8, cut to 4, first letter; ShortForms), where two players' forms would read the
// same each gets its name's last character (Distinguish); the station row's gun lines: the whole translated gun line
// for the two long forms, the compact one (text 895) for the short ones.
struct Labels
{
    std::string form[4], gun[4];
    int formW[4] = {0, 0, 0, 0}, gunW[4] = {0, 0, 0, 0};
    int forms = 0;
    std::string initial;                    // the first character (a Latin one in capitals): the squad manager's mark
};
Labels s_labels[kSeats];
std::string s_labelNames[kSeats];           // the names the forms were made for
uint64_t s_labelFont = 0;
int s_labelW = 0, s_labelH = 0;
bool s_labelNumbers = false;                 // made with the seat numbers (the colour-blind safe colours)

const Labels &LabelsFor(NC_STACK_ypaworld *yw, int seat)
{
    const Model &m = View();
    const uint64_t font = GFX::Engine.UiArtGen();
    const bool numbers = SeatNumbers();
    bool same = s_labelFont == font && s_labelW == yw->_screenSize.x && s_labelH == yw->_screenSize.y && s_labelNumbers == numbers;
    for ( int i = 0; i < kSeats && same; i++ )
        same = s_labelNames[i] == (m.seat[i].on ? m.seat[i].name : std::string());
    if ( same )
        return s_labels[seat];
    s_labelFont = font;
    s_labelW = yw->_screenSize.x;
    s_labelH = yw->_screenSize.y;
    s_labelNumbers = numbers;
    std::string forms[kSeats][4];
    bool on[kSeats];
    for ( int i = 0; i < kSeats; i++ )
    {
        on[i] = m.seat[i].on;
        s_labelNames[i] = on[i] ? m.seat[i].name : std::string();
        ShortForms(s_labelNames[i], forms[i]);
    }
    Distinguish(forms, s_labelNames, on);
    if ( numbers )   // a colour alone must not be the only way to tell two players apart
        for ( int i = 0; i < kSeats; i++ )
            for ( int f = 0; f < 4; f++ )
                forms[i][f] = std::to_string(i + 1) + " " + forms[i][f];
    for ( int i = 0; i < kSeats; i++ )
    {
        Labels &l = s_labels[i];
        l.forms = 4;
        for ( int f = 0; f < 4; f++ )
        {
            l.form[f] = forms[i][f];
            l.formW[f] = TextW(yw, l.form[f]);
            l.gun[f] = fmt::sprintf(Locale::Text::Advanced(f < 2 ? Locale::ADV_TAC_IN_GUN : Locale::ADV_TAC_GUN_SHORT), l.form[f]);
            l.gunW[f] = TextW(yw, l.gun[f]);
        }
        const size_t b = Utf8Prefix(s_labelNames[i], 1);
        l.initial = s_labelNames[i].substr(0, b);
        if ( b == 1 )
            l.initial[0] = (char)toupper((unsigned char)l.initial[0]);
        if ( numbers )   // (one character cell in the squad manager: the number instead of the letter)
            l.initial = std::to_string(i + 1);
    }
    return s_labels[seat];
}

void Text(NC_STACK_ypaworld *yw, CmdStream *cur, int cx, int cy, int w, const Rgb &c, const std::string &s)
{
    FontUA::select_tileset(cur, 15);
    FontUA::set_center_xpos(cur, (int16_t)cx);
    FontUA::set_center_ypos(cur, (int16_t)cy);
    FontUA::set_txtColor(cur, c.r, c.g, c.b);
    FontUA::FormateClippedText(yw->_guiTiles[15], cur, s, w, 32);
}

// ---- 3D -------------------------------------------------------------------------------------------------------------
// a unit's place on the screen (false: behind the camera or off the screen); sx, sy in -1..1 as the HUD's
bool Project(NC_STACK_ypaworld *yw, const NC_STACK_ypabact *u, float *sx, float *sy)
{
    const float dx = u->_position.x - yw->_viewerPosition.x;
    const float dy = u->_position.y - yw->_viewerPosition.y;
    const float dz = u->_position.z - yw->_viewerPosition.z;
    mat3x3 corrected = yw->_viewerRotation;
    GFX::Engine.matrixAspectCorrection(corrected, false);
    const float x = corrected.m00 * dx + corrected.m01 * dy + corrected.m02 * dz;
    const float y = corrected.m10 * dx + corrected.m11 * dy + corrected.m12 * dz;
    const float z = corrected.m20 * dx + corrected.m21 * dy + corrected.m22 * dz;
    if ( !(z > 30.0f) || x >= z || x <= -z || y >= z || y <= -z )
        return false;
    *sx = x / z;
    *sy = y / z;
    return true;
}

// ---- tactical map -----------------------------------------------------------------------------------------------------
struct MapMark
{
    NC_STACK_ypabact *u = nullptr;
    int seats[kSeats];
    int n = 0;
    Box box;          // the marks' outer box, map-local pixels
    bool shown = false;
};

// one set of corners; a dark edge one pixel outside it keeps the colour readable on the map's own grid colours
void Corners(const Common::Point &p, int r, const Rgb &c)
{
    const int l = std::max(3, r / 2);
    for ( int pass = 0; pass < 2; pass++ )
    {
        SDL_Color k = Sdl(c);
        int o = 0;
        if ( pass == 0 )
        {
            k.r = k.g = k.b = 0;
            o = 1;
        }
        GFX::Engine.raster_func217(k);
        for ( int sx = -1; sx <= 1; sx += 2 )
            for ( int sy = -1; sy <= 1; sy += 2 )
            {
                const Common::Point q(p.x + sx * (r + o), p.y + sy * (r + o));
                GFX::Engine.raster_func201(Common::Line(q, Common::Point(q.x - sx * (l + o), q.y)));
                GFX::Engine.raster_func201(Common::Line(q, Common::Point(q.x, q.y - sy * (l + o))));
            }
    }
}

// a name near an anchor (the top of its arrow), in the longest form that finds a free place nearby; else just outside
// the obstruction in the way (nearest edge first) with a short leader line to the arrow; false: none (the arrow stays)
bool PlaceName(NC_STACK_ypaworld *yw, CmdStream *cur, int seat, int ax, int ay, int below, int h, const Box &screen, Box *taken, int *nt,
               int cap)
{
    const Seen &x = View().seat[seat];
    const Labels &l = LabelsFor(yw, seat);
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    for ( int pass = 0; pass < 2; pass++ )
        for ( int f = 0; f < l.forms && *nt < cap; f++ )
        {
            Box b;
            const int w = l.formW[f] + h / 2;
            const bool ok = pass == 0 ? PlaceNear(ax, ay, below, w, h, screen, taken, *nt, &b)
                                      : PlaceAtEdge(ax, ay, w, h, H / 4, screen, taken, *nt, &b);
            if ( !ok )
                continue;
            taken[(*nt)++] = b;
            Text(yw, cur, b.x0 - W / 2, b.y0 - H / 2, w, x.colour, l.form[f]);
            // a name that ended up away from its arrow (beside an obstruction, or below the unit) gets a short line to it
            const int lx = std::max(b.x0, std::min(ax, b.x1 - 1)), ly = std::max(b.y0, std::min(ay, b.y1 - 1));
            if ( pass == 1 || (lx - ax) * (lx - ax) + (ly - ay) * (ly - ay) > (3 * h / 2) * (3 * h / 2) )
            {
                GFX::Engine.raster_func217(Sdl(x.colour));
                GFX::Engine.raster_func201(Common::Line(Common::Point(ax - W / 2, ay - H / 2), Common::Point(lx - W / 2, ly - H / 2)));
            }
            return true;
        }
    return false;
}

// the HUD's own boxes this frame (screen pixels): the weapon sight where it is drawn (src/yw_game_ui.cpp
// yw_RenderHUDTarget: at the visor's aim point, at most 0.3 x 0.4 of the half screen; a locked target's too), the
// health bars over the unit under the mouse and the targeted one (yw_RenderUnitLifeBar: above the projected unit), the
// unit readout at the lower left (yw_RenderHUDInfo at -0.7, 0.3), the top and bottom bars and the open windows
int HudBoxes(NC_STACK_ypaworld *yw, Box *out, int cap)
{
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    int n = 0;
    auto add = [&](const Box &b) {
        if ( n < cap )
            out[n++] = b;
    };
    auto sight = [&](float x, float y) {
        const int cx = (int)((x + 1.0f) * W / 2), cy = (int)((y + 1.0f) * H / 2);
        add(MakeBox(cx - W * 3 / 20, cy - H / 5, W * 3 / 10, H * 2 / 5));
    };
    if ( yw->_userUnit != yw->_userRobo )
    {
        sight(yw->_guiVisor.field_10, yw->_guiVisor.field_14);
        if ( yw->_guiVisor.field_18 )
            sight(yw->_guiVisor.field_8, yw->_guiVisor.field_C);
        add(MakeBox(W * 4 / 100, H * 60 / 100, W * 29 / 100, H * 31 / 100));
    }
    const int th = yw->_guiTiles[50] ? yw->_guiTiles[50]->h : 8;
    NC_STACK_ypabact *bars[2] = {(yw->_guiActFlags & 0x20) ? yw->_bactOnMouse : nullptr, yw->_guiVisor.field_18};
    for ( NC_STACK_ypabact *u : bars )
    {
        float sx, sy;
        if ( u && Project(yw, u, &sx, &sy) )
        {
            const int px = (int)((sx + 1.0f) * W / 2), py = (int)((sy + 1.0f) * H / 2);
            add(MakeBox(px - W / 12, py - H / 16 - th - 2, W / 6, th + 4));
        }
    }
    add(MakeBox(0, 0, W, H * 5 / 100));
    add(MakeBox(0, H - H * 8 / 100, W, H * 8 / 100));
    DisplayLayout::Box wins[3];
    const int nw = yw_OpenHudWindows(wins, 3);
    for ( int i = 0; i < nw; i++ )
        add(MakeBox(wins[i].x, wins[i].y, wins[i].w, wins[i].h));
    return n;
}
} // namespace

NC_STACK_ypabact *PlayerUnit(NC_STACK_ypaworld *yw, int seat, bool includeStation)
{
    if ( !yw || !yw->_userRobo || seat < 0 || seat >= kSeats )
        return nullptr;
    const Seen &player = View().seat[seat];
    if ( !player.on || (player.flags & PRES_WAITING) )
        return nullptr;
    NC_STACK_ypabact *u = includeStation && (player.flags & PRES_STATION) ? yw->_userRobo : FindOurs(yw, player.drivenGid);
    return u && u->_status != BACT_STATUS_DEAD ? u : nullptr;
}

int HudReserve(NC_STACK_ypaworld *yw, DisplayLayout::Box *out, int cap)
{
    enum { kMax = 16 };
    Box b[kMax];
    const int n = HudBoxes(yw, b, std::min(cap, (int)kMax));
    for ( int i = 0; i < n; i++ )
        out[i] = DisplayLayout::Box(b[i].x0, b[i].y0, b[i].x1 - b[i].x0, b[i].y1 - b[i].y0);
    return n;
}

void Draw3D(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    const Model &m = View();
    if ( !m.shown || !yw->_userRobo || !yw->_userUnit )
        return;
    const int me = MySeat();
    const int W = yw->_screenSize.x, H = yw->_screenSize.y;
    const int h = yw->_fontH > 0 ? yw->_fontH : yw->_guiTiles[15]->h;
    const Box screen = MakeBox(2, 2, W - 4, H - 4);
    // kept free: the HUD's own boxes as drawn this frame (HudBoxes)
    enum { kCap = 24 };
    Box taken[kCap];
    int nt = HudBoxes(yw, taken, kCap - 2 * kSeats);
    // the other players' units on the screen: their arrows first (always drawn, and kept free of names)
    struct Mark { int seat; int px, top, below; };
    Mark marks[kSeats];
    int nm = 0;
    for ( int s = 0; s < kSeats; s++ )
    {
        const Seen &x = m.seat[s];
        if ( !x.on || s == me || !x.drivenGid )
            continue;
        NC_STACK_ypabact *u = FindOurs(yw, x.drivenGid);
        float sx, sy;
        if ( !u || u == yw->_userUnit || u->_status == BACT_STATUS_DEAD || !Project(yw, u, &sx, &sy) )
            continue;
        if ( UAskeleton::Data *sk = yw->_hud.sklts_intern[13] )
        {
            const SDL_Color c = Sdl(x.colour);
            yw_RenderVector2D(yw, sk, sx, sy - 0.13f, 1.0, 0.0, 0.0, 1.0, 0.012, 0.016, c, NULL, NULL, true);
            yw_RenderVector2D(yw, sk, sx, sy - 0.17f, 1.0, 0.0, 0.0, 1.0, 0.012, 0.016, c, NULL, NULL, true);
        }
        Mark &k = marks[nm++];
        k.seat = s;
        k.px = (int)((sx + 1.0f) * W / 2);
        k.top = (int)((sy - 0.19f + 1.0f) * H / 2);
        const int bottom = (int)((sy - 0.10f + 1.0f) * H / 2);
        k.below = (int)((sy + 0.06f + 1.0f) * H / 2) - k.top;
        if ( nt < kCap )
            taken[nt++] = MakeBox(k.px - W / 60, k.top, W / 30, std::max(1, bottom - k.top));
    }
    // their names, laid out together: none over another, an arrow, the sight or the readout; a name that finds no
    // place in any of its forms is left out (its arrow stays)
    for ( int i = 0; i < nm; i++ )
        PlaceName(yw, cur, marks[i].seat, marks[i].px, marks[i].top, marks[i].below, h, screen, taken, &nt, kCap);
    // the station, seen from outside: every other player looking from it, one name above the other
    if ( yw->_userUnit != yw->_userRobo && yw->_userRobo->_status != BACT_STATUS_DEAD )
    {
        float sx, sy;
        if ( Project(yw, yw->_userRobo, &sx, &sy) )
        {
            const int px = (int)((sx + 1.0f) * W / 2), top = (int)((sy - 0.08f + 1.0f) * H / 2);
            for ( int s = 0; s < kSeats; s++ )
                if ( m.seat[s].on && s != me && (m.seat[s].flags & PRES_STATION) )
                    PlaceName(yw, cur, s, px, top, 2 * h, h, screen, taken, &nt, kCap);
        }
    }
}

void DrawMap(NC_STACK_ypaworld *yw, CmdStream *cur, int iconW, int iconH)
{
    const Model &m = View();
    if ( !m.shown || !yw->_userRobo )
        return;
    // the units the players are in (the station once, with everyone looking from it); a waiting seat has no place
    MapMark marks[kSeats];
    int nm = 0;
    for ( int s = 0; s < kSeats; s++ )
    {
        const Seen &x = m.seat[s];
        if ( !x.on )
            continue;
        NC_STACK_ypabact *u = x.drivenGid ? FindOurs(yw, x.drivenGid) : ((x.flags & PRES_STATION) ? yw->_userRobo : nullptr);
        if ( !u || u->_status == BACT_STATUS_DEAD )
            continue;
        int i = 0;
        while ( i < nm && marks[i].u != u )
            i++;
        if ( i == nm )
        {
            marks[nm] = MapMark();
            marks[nm].u = u;
            nm++;
        }
        marks[i].seats[marks[i].n++] = s;
    }
    if ( !nm )
        return;
    // names stay inside the map with a margin for the text's own edges, and off the map's buttons (bottom left)
    const int margin = 2;
    const Box area = MakeBox(margin, margin, robo_map.field_1F8 - 2 * margin, robo_map.field_1FC - 2 * margin);
    enum { kCap = kSeats * 2 + 8 };
    Box taken[kCap];
    int nt = 0;
    for ( int i = 3; i < 9 && i < (int)robo_map.buttons.size(); i++ )
    {
        const ButtonBox &bb = robo_map.buttons[i];
        taken[nt++] = MakeBox(bb.x - robo_map.field_244 - margin, bb.y - robo_map.field_23C - margin, bb.w + 2 * margin, bb.h + 2 * margin);
    }
    // the corners: one set per player, one inside the other, sized to the icon at this zoom
    for ( int i = 0; i < nm; i++ )
    {
        MapMark &k = marks[i];
        const Common::Point p = sub_4F681C(vec2d(k.u->_position.x, k.u->_position.z));
        const int lx = p.x - robo_map.field_200, ly = p.y - robo_map.field_204;
        if ( lx < 0 || ly < 0 || lx >= robo_map.field_1F8 || ly >= robo_map.field_1FC )
            continue;   // off the map's window: no mark and no name
        const bool robo = k.u->_bact_type == BACT_TYPES_ROBO;
        const int iw = robo ? yw->_guiTiles[1]->map[24].w : iconW, ih = robo ? yw->_guiTiles[1]->h : iconH;
        int r = std::max(iw, ih) / 2 + 1;
        for ( int j = 0; j < k.n; j++ )
            Corners(p, r + 2 * j, m.seat[k.seats[j]].colour);
        r += 2 * (k.n - 1) + 1;
        k.box = MakeBox(lx - r, ly - r, 2 * r + 1, 2 * r + 1);
        k.shown = true;
        taken[nt++] = k.box;
    }
    // the names beside them: never over another name, a mark or the buttons, never outside the map; a name that does
    // not fit whole is tried shortened, then as its first letter
    const int h = yw->_guiTiles[15]->h + 2;
    for ( int i = 0; i < nm; i++ )
    {
        const MapMark &k = marks[i];
        if ( !k.shown )
            continue;
        for ( int j = 0; j < k.n && nt < kCap; j++ )
        {
            const Seen &x = m.seat[k.seats[j]];
            const Labels &l = LabelsFor(yw, k.seats[j]);
            Box b;
            int f = 0, w = 0;
            for ( ; f < l.forms; f++ )
            {
                w = l.formW[f] + h / 2;
                if ( PlaceLabel(k.box, w, h, area, taken, nt, &b) )
                    break;
            }
            if ( f == l.forms )
                continue;
            taken[nt++] = b;
            Text(yw, cur, robo_map.field_200 + b.x0, robo_map.field_204 + b.y0 + 1, w, x.colour, l.form[f]);
            // a name pushed off its mark's height (players close together) gets a thin line to its mark
            const int ly = (b.y0 + b.y1) / 2;
            if ( ly < k.box.y0 || ly >= k.box.y1 )
            {
                const bool right = b.x0 >= k.box.x1;
                const int mx = right ? k.box.x1 - 1 : k.box.x0, my = ly < k.box.y0 ? k.box.y0 : k.box.y1 - 1;
                const int nx = right ? b.x0 : b.x1 - 1;
                GFX::Engine.raster_func217(Sdl(x.colour));
                GFX::Engine.raster_func201(Common::Line(Common::Point(robo_map.field_200 + mx, robo_map.field_204 + my),
                                                        Common::Point(robo_map.field_200 + nx, robo_map.field_204 + ly)));
            }
        }
    }
}

// The cursor is at the end of the row (sub_4514F0 drew exactly the row's width); each mark goes back to its column and
// the cursor returns to the row's end, so what the row draws after this is unchanged
void SquadRowMarks(NC_STACK_ypaworld *yw, NC_STACK_ypabact *commander, CmdStream *cur)
{
    const Model &m = View();
    if ( !m.shown || !commander )
        return;
    const int me = MySeat();
    const int rowW = squadron_manager.entryWidth - 2 * yw->_fontBorderW;
    auto mark = [&](NC_STACK_ypabact *u, int col) {
        const int s = m.DriverOf(u->_gid);
        if ( s < 0 || s == me || col + squadron_manager.field_2CC > rowW )
            return;
        const Labels &l = LabelsFor(yw, s);
        FontUA::add_xpos(cur, (int16_t)(col - rowW));
        FontUA::set_txtColor(cur, m.seat[s].colour.r, m.seat[s].colour.g, m.seat[s].colour.b);
        FontUA::copy_position(cur);
        FontUA::add_txt(cur, (int16_t)squadron_manager.field_2CC, 4, l.initial);
        FontUA::add_xpos(cur, (int16_t)(rowW - col));
    };
    mark(commander, squadron_manager.field_2D0);
    // the members in the row's order (as ypaworld_func64__sub7__sub3__sub0__sub0 lays them out)
    int col = squadron_manager.field_2D4;
    size_t chars = 4;
    for ( NC_STACK_ypabact *kid : commander->_kidList )
    {
        if ( kid->_status == BACT_STATUS_DEAD || kid->_status == BACT_STATUS_CREATE || kid->_status == BACT_STATUS_BEAM )
            continue;
        mark(kid, col);
        col += squadron_manager.field_2CC;
        if ( ++chars >= 60 )
            break;
    }
}

// The station's row: the other players in it, each in its colour, right of the station's icon: first those in its guns
// ("NAME (gun)"), then those looking from it. Each gets an equal share of the room left (what one does not use goes to
// the next) and shows the longest of its forms that fits its share (whole, shortened, first letter)
void StationRowMarks(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    const Model &m = View();
    if ( !m.shown || !yw->_userRobo )
        return;
    const int me = MySeat();
    int who[kSeats], n = 0;
    for ( int pass = 0; pass < 2; pass++ )
        for ( int s = 0; s < kSeats; s++ )
        {
            const Seen &p = m.seat[s];
            const bool gun = (p.flags & PRES_GUN) != 0;
            if ( !p.on || s == me || (pass == 0 ? !gun : !(p.flags & PRES_STATION)) )
                continue;
            if ( gun && !FindOurs(yw, p.drivenGid) )
                continue;
            who[n++] = s;
        }
    const int rowW = squadron_manager.entryWidth - 2 * yw->_fontBorderW;
    const int gap = yw->_guiTiles[15]->h / 2;
    int w[kSeats][4], forms[kSeats], choice[kSeats];
    for ( int i = 0; i < n; i++ )
    {
        const Labels &l = LabelsFor(yw, who[i]);
        const bool gun = (m.seat[who[i]].flags & PRES_GUN) != 0;
        forms[i] = l.forms;
        for ( int f = 0; f < l.forms; f++ )
            w[i][f] = gun ? l.gunW[f] : l.formW[f];
    }
    ShareRow(w, forms, n, squadron_manager.field_2D0, rowW, gap, choice);
    int x = squadron_manager.field_2D0;
    for ( int i = 0; i < n; i++ )
    {
        if ( choice[i] < 0 )
            continue;
        const Seen &p = m.seat[who[i]];
        const bool gun = (p.flags & PRES_GUN) != 0;
        const Labels &l = LabelsFor(yw, who[i]);
        const int f = choice[i];
        FontUA::add_xpos(cur, (int16_t)(x - rowW));
        FontUA::set_txtColor(cur, p.colour.r, p.colour.g, p.colour.b);
        FontUA::copy_position(cur);
        FontUA::add_txt(cur, (int16_t)w[i][f], 1, gun ? l.gun[f] : l.form[f]);
        FontUA::add_xpos(cur, (int16_t)(rowW - x));
        x += w[i][f] + gap;
    }
}

} // namespace CoopTactical
