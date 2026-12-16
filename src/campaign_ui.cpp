// Reforged campaign screens. Draw in the existing shell's logical coordinates:
// the input boxes, translated captions and the campaign mask are authoritative.
#include "includes.h"
#include "yw.h"
#include "button.h"
#include "font.h"
#include "campaign_ui.h"
#include "campaign_mask.h"
#include "text_wrap.h"
#include "winp.h"
#include "menu_pointer.h"
#include "pad_remap.h"
#include "locale/locale.h"
#include "look_switch.h"
#include <algorithm>
#include <cmath>
#include <memory>

namespace CampaignUI
{
int RegionAt(NC_STACK_ypaworld *world, TInputState *input)
{
    auto *image = world->_globalMapRegions.MaskImage;
    if ( !image || !MapPickAllowed(input->ClickInf.selected_btnID, NC_STACK_winp::PointerInside()) )
        return 0;
    const auto *bm = image->GetBitmap();
    SDL_Surface *mask = bm ? bm->swTex : nullptr;
    if ( !mask || mask->format->BytesPerPixel != 1 )
        return 0;
    const auto p = input->ClickInf.move.ScreenPos;
    const View v = Picture(world);
    int x = -1, y = -1;
    if ( !MaskAt(p.x, p.y, v.x, v.y, v.w, v.h, mask->w, mask->h, &x, &y) || SDL_LockSurface(mask) != 0 )
        return 0;
    const int id = static_cast<const uint8_t *>(mask->pixels)[size_t(y) * mask->pitch + x];
    SDL_UnlockSurface(mask);
    return id;
}

namespace
{
bool Modern()
{
#if defined(__ANDROID__) || defined(UA_VR_ENABLED)
    return false;
#else
    return HDTex::TitlePictureOn() && GFX::Engine.UiScale() >= 2;
#endif
}

using Colour = uint32_t;
constexpr Colour ice = 0xa5ebf6, amber = 0xffbf60, paper = 0xebf7fa, ink = 0x07121b;

// All writes are over a full-screen shell blit, already marked for upload.
struct Canvas
{
    SDL_Surface *s;
    int n;
    Colour Pixel(Colour c) const { return SDL_MapRGB(s->format, c >> 16, c >> 8, c); }
    void Box(int x, int y, int w, int h, Colour c) const
    {
        SDL_Rect r = {x*n, y*n, w*n, h*n};
        SDL_FillRect(s, &r, Pixel(c));
    }
    void Stroke(float x0, float y0, float x1, float y1, Colour c, float width = 1.f) const
    {
        int x = int(x0*n), y = int(y0*n);
        const int dx = int(x1*n) - x, dy = int(y1*n) - y, steps = std::max(std::abs(dx),std::abs(dy));
        const int b = std::max(1, int(n*width + 0.5f));
        const Colour pixel = Pixel(c);
        for ( int i = 0; i <= steps; ++i )
        {
            SDL_Rect r = {x + dx*i/std::max(1,steps) - b/2, y + dy*i/std::max(1,steps) - b/2, b, b};
            SDL_FillRect(s, &r, pixel);
        }
    }
    void Path(int x, int y, Colour c, std::initializer_list<Common::Point> path) const
    {
        auto prev = path.begin();
        for ( auto it = prev + 1; it != path.end(); ++it )
        {
            Stroke(x + prev->x, y + prev->y, x + it->x, y + it->y, c);
            prev = it;
        }
    }
};

void Text(CmdStream &cmd, int x, int y, int w, const std::string &str, Colour colour, int align = 1, int tile = 15)
{
    FontUA::select_tileset(&cmd, tile);
    FontUA::set_xpos(&cmd, x);
    FontUA::set_ypos(&cmd, y);
    FontUA::copy_position(&cmd);
    FontUA::set_txtColor(&cmd, colour >> 16, (colour >> 8) & 255, colour & 255);
    FontUA::add_txt(&cmd, w, align, str);
}

// Narrow brushed-metal faces like the original menu. Paint their bevel at
// display density, including the edge at each end of the reflected light.
void Slab(const Canvas &a, int x, int y, int w, int h, bool wide, bool primary, bool hot, bool down)
{
    const int n = a.n, width = w*n, height = h*n;
    if ( width <= 0 || height <= 0 ) return;
    const int bevel = std::max(1,n/2);
    const int cut = std::min(3*n,height/4);
    const float glow = down ? 0.42f : hot ? 1.25f : primary ? 1.f : 0.f;
    const auto *f = a.s->format;
    // Most controls share one face. Cache its pixels at display density
    // and copy the visible span of each row, leaving the corners untouched.
    struct Face
    {
        int width = 0, height = 0, scale = 0;
        uint32_t format = 0;
        std::vector<uint32_t> pixels;
    };
    static Face faces[2][4];
    Face &face = faces[wide][down ? 3 : hot ? 2 : primary ? 1 : 0];
    const bool paint = face.width != width || face.height != height || face.scale != n || face.format != f->format;
    if ( paint )
    {
        face.pixels.resize(size_t(width)*height);
        face.width = width;
        face.height = height;
        face.scale = n;
        face.format = f->format;
    }
    const int x0 = x*n, y0 = y*n;
    for ( int j=0; j<height; ++j )
    {
        auto *p = face.pixels.data()+size_t(j)*width;
        const int inset = std::max({0,cut-j,cut-(height-1-j)});
        if ( paint )
        {
            const float v = float(j)/height;
            const float reflection = down ? 0.56f : 1.05f-0.52f*v+(v < 0.48f ? 0.14f : 0.f);
            for ( int i=inset; i<width-inset; ++i )
            {
                const int dx = std::min(i,width-1-i)-inset;
                const float u = float(2*i)/width-1.f;
                const float shine = std::max(0.f,1.f-std::abs(u-0.13f)*1.7f);
                const float l = (0.86f-0.41f*u*u+0.27f*shine*shine)*reflection;
                const float edge = j<bevel || dx<bevel ? 0.84f : j>=height-bevel ? 0.36f : 0.f;
                const float fill = (1.f-edge)*l;
                const int r = int((54+glow*12)*fill + (130+glow*40)*edge);
                const int g = int((84+glow*35)*fill + (169+glow*52)*edge);
                const int b = int((94+glow*37)*fill + (178+glow*56)*edge);
                p[i] = SDL_MapRGB(f,r,g,b);
            }
        }
        const int start = std::max(inset,-x0), end = std::min(width-inset,a.s->w-x0);
        if ( start >= end || y0+j < 0 || y0+j >= a.s->h ) continue;
        auto *dst = reinterpret_cast<uint32_t *>(static_cast<uint8_t *>(a.s->pixels)+size_t(y0+j)*a.s->pitch);
        std::copy(p+start,p+end,dst+(x0+start));
    }
}
}

namespace
{
MenuPointer::State s_titlePtr;
int s_titleFocus = -1;
bool s_titleLive = false;

bool TitleChoosable(NC_STACK_button *t, int i)
{
    if ( i < 0 || i >= (int)t->field_d8.size() || i >= (int)t->buttons.size() )
        return false;
    const auto &b = t->field_d8[i];
    return b.button_type == NC_STACK_button::TYPE_BUTTON && (b.flags & NC_STACK_button::FLAG_DRAW) &&
           !(b.flags & NC_STACK_button::FLAG_DISABLED) && t->buttons[i].w > 0 && t->buttons[i].h > 0;
}

// the title's button under a point: the click test's own rectangles (src/system/inpt.cpp GetClick)
int TitleButtonAt(NC_STACK_button *t, const Common::Point &p)
{
    const int bx = p.x - t->x, by = p.y - t->y;
    if ( bx < 0 || by < 0 || bx >= t->w || by >= t->h )
        return -1;
    for ( size_t i = 0; i < t->buttons.size(); i++ )
    {
        const ButtonBox &b = t->buttons[i];
        if ( bx >= b.x && bx < b.x + b.w && by >= b.y && by < b.y + b.h )
            return TitleChoosable(t, (int)i) ? (int)i : -1;
    }
    return -1;
}

int TitlePrimary(NC_STACK_ypaworld *world, NC_STACK_button *t)
{
    const int c = t->GetIndexByID(UIWidgets::BTN_CONTINUE);
    if ( world->_GameShell->titleContinueShown && TitleChoosable(t, c) )
        return c;
    const int s = t->GetIndexByID(UIWidgets::BTN_SINGLE_PLAYER);
    return TitleChoosable(t, s) ? s : -1;
}
}

void TitleFocusFrame(NC_STACK_ypaworld *world, NC_STACK_button *title, TInputState *input, bool live)
{
    if ( !live || !title || !input )
    {
        s_titleLive = false;
        return;
    }
    if ( !s_titleLive )
    {
        MenuPointer::Reset(&s_titlePtr);   // (where the pointer rests when the title comes back is not a move)
        s_titleLive = true;
    }
    const TClickBoxInf &c = input->ClickInf;
    MenuPointer::Frame f;
    f.x = c.move.ScreenPos.x;
    f.y = c.move.ScreenPos.y;
    f.rowAt = TitleButtonAt(title, c.move.ScreenPos);
    f.held = (c.flag & TClickBoxInf::FLAG_LM_HOLD) != 0;
    f.down = (c.flag & TClickBoxInf::FLAG_LM_DOWN) != 0;
    f.up = (c.flag & TClickBoxInf::FLAG_LM_UP) != 0;
    f.rowDown = f.down ? TitleButtonAt(title, c.ldw_pos.ScreenPos) : -1;
    f.rowUp = f.up ? TitleButtonAt(title, c.lup_pos.ScreenPos) : -1;
    const MenuPointer::Result r = MenuPointer::Step(&s_titlePtr, f);   // (the click itself stays the button's own)
    const int was = TitleFocus(world, title);
    if ( r.select >= 0 )
        s_titleFocus = r.select;
    const int now = TitleFocus(world, title);
    if ( now != was && Modern() )
        printf("title: highlight on button %d (id %d)\n", now, now >= 0 ? title->field_d8[now].button_id : -1);
}

int TitleFocus(NC_STACK_ypaworld *world, NC_STACK_button *title)
{
    // a button hidden for now (another screen up, the title being built again) or none yet: Continue / Single-Player,
    // and the highlighted button again once it is back
    return TitleChoosable(title, s_titleFocus) ? s_titleFocus : TitlePrimary(world, title);
}

bool TitleFocusShown()
{
    return Modern();
}

void DrawButtons(NC_STACK_ypaworld *world, NC_STACK_button *buttons, bool title)
{
    using namespace UIWidgets;
    using B = NC_STACK_button;
    if ( !buttons->visible ) return;
    if ( !Modern() || !GFX::Engine.Screen() || GFX::Engine.Screen()->format->BytesPerPixel != 4 ||
         SDL_MUSTLOCK(GFX::Engine.Screen()) )
    {
        buttons->Draw();
        return;
    }
    const Canvas a{GFX::Engine.Screen(), GFX::Engine.UiScale()};
    // Modal panels can replace the normal full-screen background.
    GFX::Engine.MarkScreen(buttons->x*a.n,buttons->y*a.n,buttons->w*a.n,buttons->h*a.n);
    const auto *input = world->_GameShell->Input;
    // the title: its one highlighted button (TitleFocus), which a pointer resting off the buttons keeps; other bars: the
    // button under the pointer
    const int hover = title ? TitleFocus(world, buttons)
                            : input && input->ClickInf.selected_btn == buttons ? input->ClickInf.selected_btnID : -1;
    static CmdStream cmd;
    cmd.clear();
    cmd.reserve(1024);
    for ( size_t i = 0; i < buttons->field_d8.size(); ++i )
    {
        const auto &b = buttons->field_d8[i];
        if ( !(b.flags & B::FLAG_DRAW) ) continue;
        const int x = buttons->x + b.xpos, y = buttons->y + b.ypos, w = b.width;
        const int h = GFX::Engine.GetTileset(b.tileset_up)->h;
        const int id = b.button_id;
        if ( b.button_type == B::TYPE_CAPTION )
        {
            const bool version = id == LBL_PORT_VERSION;
            Text(cmd,x,y,w,b.caption, version ? 0xb6cdd6 : ice, version ? 2 : 4, b.tileset_up);
            continue;
        }
        const bool disabled = b.flags & B::FLAG_DISABLED;
        const bool hot = !disabled && hover == int(i);
        const bool down = (b.flags & B::FLAG_PRESSED) && !(b.flags & B::FLAG_NOPRESS);
        const bool wide = title && id != BTN_LANGUAGE;
        // A single focus cue: on the title its highlighted button (TitleFocus: Continue or Single-Player until the
        // pointer moves onto another button), elsewhere the button under the pointer. The slab is the button's click
        // rectangle exactly: what is lit is what a click reaches.
        Slab(a,x,y,w,h,wide,false,hot,down);
        const auto &label = down ? b.caption2 : b.caption;
        if ( wide && hot && GFX::Engine.TextWidth(label) < w-40 )
        {
            for ( int d : {-1,1} )
            {
                const int side = x+w/2+d*(w/2-12);
                a.Path(side,y+h/2,ice,{{0,-3},{-3*d,0},{0,3}});
            }
        }
        Text(cmd,x+2,y,w-4,label,disabled ? 0x8499a3 : paper,4 | (down ? 16 : 0),b.tileset_up);
    }
    FontUA::set_end(&cmd);
    GFX::Engine.ProcessDrawSeq(cmd);
}

namespace
{
using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
struct Span { int x, y, end; };

bool Playable(int st)
{
    return st == TMapRegionInfo::STATUS_ENABLED || st == TMapRegionInfo::STATUS_COMPLETED;
}

// Each picture uses the original mask's coordinates. Combine the painted
// layers before scaling so that the coastline and the two grids stay aligned.
Surface Painting(ResBitmap *bitmap, int w, int h)
{
    SDL_Surface *s = bitmap ? bitmap->swTex : nullptr;
    if ( !s || s->w != w || s->h != h ) return Surface(nullptr,SDL_FreeSurface);
    return Surface(SDL_ConvertSurfaceFormat(s,SDL_PIXELFORMAT_RGBA32,0),SDL_FreeSurface);
}

uint8_t *Row(SDL_Surface *s, int y)
{
    return static_cast<uint8_t *>(s->pixels) + size_t(y)*s->pitch;
}

// Smooth palette noise at the painting's native density. Neighbouring
// colours contribute more on flat land than across a dark grid or coastline.
Surface Enlarge(SDL_Surface *src, SDL_Surface *screen, int width, int height)
{
    Surface base(SDL_CreateRGBSurfaceWithFormat(0,src->w,src->h,32,screen->format->format),SDL_FreeSurface);
    Surface dst(SDL_CreateRGBSurfaceWithFormat(0,width,height,32,screen->format->format),SDL_FreeSurface);
    if ( !base || !dst ) return Surface(nullptr, SDL_FreeSurface);
    for ( int y=0; y<src->h; ++y )
    {
        auto *out = reinterpret_cast<uint32_t *>(Row(base.get(),y));
        const auto *above = Row(src,std::max(0,y-1)), *below = Row(src,std::min(src->h-1,y+1));
        const auto *row = Row(src,y);
        for ( int x=0; x<src->w; ++x )
        {
            const int l = 4*std::max(0,x-1), c = 4*x, r = 4*std::min(src->w-1,x+1);
            int mean[3];
            for ( int q=0; q<3; ++q )
            {
                auto sum = [&](const uint8_t *p) { return p[l+q]+2*p[c+q]+p[r+q]; };
                mean[q] = (sum(above)+2*sum(row)+sum(below)+8)/16;
            }
            const int lum = (mean[0]+2*mean[1]+mean[2])/4;
            const int detail = (row[c]+2*row[c+1]+row[c+2])/4 - lum;
            const int keep = std::min(8,1+std::abs(detail)/6);
            auto channel = [&](int q) {
                const int v = mean[q] + (row[c+q]-mean[q])/8 + detail*keep/9;
                return std::max(0,std::min(255,v+(v-80)/10+(mean[q]-lum)/8));
            };
            out[x] = SDL_MapRGB(base->format,channel(0),channel(1),channel(2));
        }
    }
    SDL_SetSurfaceBlendMode(base.get(),SDL_BLENDMODE_NONE);
#if SDL_VERSION_ATLEAST(2,0,16)
    if ( SDL_SoftStretchLinear(base.get(),nullptr,dst.get(),nullptr) != 0 )
#else
    if ( SDL_BlitScaled(base.get(),nullptr,dst.get(),nullptr) != 0 )
#endif
        return Surface(nullptr, SDL_FreeSurface);
    SDL_SetSurfaceBlendMode(dst.get(),SDL_BLENDMODE_NONE);
    return dst;
}

void Brackets(const Canvas &a, int x, int y, int r)
{
    const int d = std::min(11,std::max(6,r/2));
    for ( int i : {-1,1} )
        for ( int j : {-1,1} )
        {
            a.Stroke(x+i*d,y+j*d,x+i*(d-4),y+j*d,ink,3);
            a.Stroke(x+i*d,y+j*d,x+i*d,y+j*(d-4),ink,3);
            a.Stroke(x+i*d,y+j*d,x+i*(d-4),y+j*d,paper);
            a.Stroke(x+i*d,y+j*d,x+i*d,y+j*(d-4),paper);
        }
}

// The training cue's own lines (MapCueFrame): the real localized action line and hint, wrapped to the tip's room
std::vector<std::string> CueLines(int room, int *actionLines)
{
    const auto measure = [](const std::string &s) { return GFX::Engine.TextWidth(s); };
    std::vector<std::string> lines = TextWrap::WrapLines("> " + Locale::Text::Advanced(Locale::ADV_GLOBE_PLAY1) + " <",
                                                         measure, room, 3);
    *actionLines = int(lines.size());
    for ( const std::string &l : TextWrap::WrapLines(TextWrap::JoinLines(Locale::Text::Advanced(Locale::ADV_GLOBE_HINT)),
                                                     measure, room, 4) )
        lines.push_back(l);
    return lines;
}

// the Reforged look's map where the painted (2x and up) map is not drawn (the 1x interface): the 1998 drawing, the cue
// in the tip's place (DrawClassicCue)
bool ClassicReforged()
{
#if defined(__ANDROID__) || defined(UA_VR_ENABLED)
    return false;
#else
    return !Modern() && LookSwitch::ReforgedNow();
#endif
}

bool s_cueWanted = false;   // the cue is wanted on the single-player map (MapCueFrame, before the map is drawn)
struct CueBox
{
    bool on = false;        // drawn on the last map frame
    int x = 0, y = 0, w = 0, actionLines = 0;
};
CueBox s_cueBox;            // where it was drawn: its action lines are the line to click

void SetCueBox(const CueBox &b)
{
    if ( b.on && (!s_cueBox.on || b.x != s_cueBox.x || b.y != s_cueBox.y || b.w != s_cueBox.w || b.actionLines != s_cueBox.actionLines) )
        printf("campaign map: training cue at %d,%d, %d wide, action %d line(s)\n", b.x, b.y, b.w, b.actionLines);
    s_cueBox = b;
}
} // anonymous namespace

// Cache the painted map and just the playable spans of its rollover image.
// In co-op these are always keyed by the host's campaign state.
struct Atlas
{
    View view{};
    Surface map{nullptr,SDL_FreeSurface};
    uint8_t states[256]{};
    Anchors centers{};
    struct Highlight
    {
        std::vector<Span> spans;
        std::vector<uint32_t> pixels;
    };
    std::array<Highlight,256> highlights;
    uint64_t generation = 0;
    int mw = 0, mh = 0;
    int tipX = 0, tipY = 0, tipWidth = 0, tipId = 0;
    std::vector<std::string> tip;   // the tip's lines, or the training cue's (cue: its first cueAction lines act)
    bool cue = false;
    int cueAction = 0;
    int screenHeight = 0;
    bool lowMission = false;

    // Use the original upper-left position whenever it is clear. Some
    // campaigns put extra missions there. Route the tip above those targets.
    void Layout(NC_STACK_ypaworld *world, const uint8_t *ids)
    {
        const int w = view.w, h = view.h, fh = world->_fontH;
        auto occupied = [&](int x, int y, int width, int height) {
            for ( int v=std::max(0,y*mh/h); v<std::min(mh,((y+height)*mh+h-1)/h); ++v )
            {
                const auto *row = ids + size_t(v)*mw;
                for ( int u=std::max(0,x*mw/w); u<std::min(mw,((x+width)*mw+w-1)/w); ++u )
                    if ( row[u] && Playable(states[row[u]]) ) return true;
            }
            return false;
        };
        lowMission = occupied(w/3,h-2*fh-8,w/3,2*fh+8);
        // The button row takes priority over map clicks. Keep the last
        // playable row clear of it, even on a fully unlocked map.
        if ( occupied(w/3,h-fh,w-w/3,fh) ) view.h -= fh;
        const std::string msg = TextWrap::JoinLines(Locale::Text::ToD(tipId," "));
        auto wrap = [&](int x, int y, int width) {
            tipX = x;
            tipY = y;
            tipWidth = width;
            // (the cue's own texts measured and wrapped, not the tip's: its height is what is kept free)
            tip = cue ? CueLines(width,&cueAction)
                      : TextWrap::WrapLines(msg,[](const std::string &s){ return GFX::Engine.TextWidth(s); },width,7);
            return !occupied(x-4,y-4,width+8,int(tip.size())*fh+8);
        };
        if ( wrap(w/20,h/20,w*36/100) && tip.size() <= 5 ) return;
        if ( wrap(w/5,8,w*3/4) ) return;
        // Only exceptionally long translations or a custom map with no
        // free sky need their own space. Hit testing uses the same view.
        view.y = tipY + int(tip.size())*fh + 6;
        view.h -= view.y;
    }

    bool Build(NC_STACK_ypaworld *world, SDL_Surface *screen, const uint8_t (&status)[256], bool shared)
    {
        auto &g = world->_globalMapRegions;
        auto *mask = g.MaskImage->GetBitmap()->swTex;
        if ( !mask || mask->format->BytesPerPixel != 1 || mask->w < 1 || mask->h < 1 ) return false;
        mw = mask->w;
        mh = mask->h;
        auto base = Painting(g.MenuImage->GetBitmap(),mw,mh);
        auto enabled = Painting(g.EnabledImage->GetBitmap(),mw,mh);
        auto finished = Painting(g.FinishedImage->GetBitmap(),mw,mh);
        auto white = Painting(g.RolloverImage->GetBitmap(),mw,mh);
        if ( !base || !enabled || !finished || !white ) return false;
        generation = GFX::Engine.UiArtGen();
        screenHeight = screen->h;
        tipId = world->_tipOfDayId;
        cue = !shared && s_cueWanted;
        std::copy(status,status+256,states);
        // A compact copy keeps the potentially compressed mask locked
        // only during the copy, never during resampling or layout.
        std::vector<uint8_t> ids(size_t(mw)*mh);
        if ( SDL_LockSurface(mask) != 0 ) return false;
        for ( int y=0; y<mh; ++y )
            std::copy_n(Row(mask,y),mw,ids.data()+size_t(y)*mw);
        SDL_UnlockSurface(mask);
        if ( shared )
            centers = Locate(ids.data(),mw,mh,mw);
        else
            Layout(world,ids.data());
        if ( view.h <= 0 ) return false;

        for ( int y=0; y<mh; ++y )
        {
            auto *dst = Row(base.get(),y);
            const auto *open = Row(enabled.get(),y), *won = Row(finished.get(),y);
            const auto *light = Row(white.get(),y);
            for ( int x=0; x<mw; ++x )
            {
                const int id = ids[size_t(y)*mw+x], st = states[id];
                if ( !id || !Playable(st) ) continue;
                if ( st == TMapRegionInfo::STATUS_COMPLETED )
                    std::copy_n(won+4*x,4,dst+4*x);
                else
                {
                    // The clickable mask can extend well out to sea.
                    // Only lift the painted land where the rollover is
                    // actually brighter. Keep the dark coordinate grid.
                    const int i = 4*x;
                    const int weight = std::min(32,(open[i]+2*open[i+1]+open[i+2])/12);
                    for ( int q=i; q<i+3; ++q )
                        dst[q] = open[q]+weight*std::max(0,light[q]-open[q])/100;
                }
            }
        }
        const int n = GFX::Engine.UiScale(), w = view.w*n, h = view.h*n;
        map = Enlarge(base.get(),screen,w,h);
        auto lit = Enlarge(white.get(),screen,w,h);
        if ( !map || !lit ) return false;
        std::vector<int> cols(w);
        for ( int x=0; x<w; ++x ) cols[x] = MaskCoordinate(x,w,mw);
        for ( int y=0; y<h; ++y )
        {
            const auto *row = ids.data() + size_t(MaskCoordinate(y,h,mh))*mw;
            const auto *p = reinterpret_cast<const uint32_t *>(Row(lit.get(),y));
            for ( int x=0; x<w; )
            {
                const int start = x, id = row[cols[x]];
                while ( x<w && row[cols[x]] == id ) ++x;
                if ( !id || !Playable(states[id]) ) continue;
                auto &light = highlights[id];
                light.spans.push_back({start,y,x});
                light.pixels.insert(light.pixels.end(),p+start,p+x);
            }
        }
        return true;
    }

    void Draw(const Canvas &a, int hover, int selected) const
    {
        SDL_Rect target{view.x*a.n,view.y*a.n,map->w,map->h};
        SDL_BlitSurface(map.get(),nullptr,a.s,&target);
        for ( int id : {hover,selected} )
        {
            if ( id <= 0 || id >= 256 || !Playable(states[id]) ) continue;
            const auto &light = highlights[id];
            const auto *src = light.pixels.data();
            for ( const auto &span : light.spans )
            {
                auto *p = reinterpret_cast<uint32_t *>(Row(a.s,span.y+target.y))+target.x;
                std::copy_n(src,span.end-span.x,p+span.x);
                src += span.end-span.x;
            }
            if ( id == selected )
            {
                // Only the host's choice carries a reticle. An independent
                // hover on the shared map still uses the painted highlight.
                const auto &m = centers[id];
                if ( m.radius )
                    Brackets(a,view.x+(2*m.x+1)*view.w/(2*mw),view.y+(2*m.y+1)*view.h/(2*mh),
                             std::min(m.radius*view.w/mw,m.radius*view.h/mh));
                break;
            }
        }
    }
};

View Picture(NC_STACK_ypaworld *world)
{
    const auto &art = world->_globalMapRegions.campaignArt;
    if ( art ) return art->view;
    return {0,0,world->_screenSize.x,world->_screenSize.y};
}

// the campaign map's training cue (MapCueFrame): shown this frame, and where its action line is
static bool s_cueOn = false;
static MenuPointer::State s_cuePtr;

int MapCueFrame(NC_STACK_ypaworld *world, TInputState *input, bool on, int level)
{
    const bool was = s_cueOn;
    s_cueWanted = on && (Modern() || ClassicReforged());
    s_cueOn = s_cueWanted && s_cueBox.on;   // (drawn: the painted map's or the 1x drawing's place, DrawClassicCue)
    if ( !s_cueOn )
        return 0;
    // the map was just entered (from the title, or back from a briefing: this is not called while the briefing
    // shows): where the pointer is now is not a move onto the line, and a controller press from before (the A that
    // chose SINGLE PLAYER, or Back on the briefing) is not an answer here
    static uint32_t s_lastCall = 0;
    const uint32_t now = SDL_GetTicks();
    if ( !was || now - s_lastCall > 250 )
    {
        MenuPointer::Reset(&s_cuePtr);
        NC_STACK_winp::TakePadPresses();
    }
    s_lastCall = now;
    if ( !input )
        return 0;
    // the action line(s) as drawn, their full width
    const int fh = world->_fontH;
    const int x = s_cueBox.x, y = s_cueBox.y, w = s_cueBox.w, lh = s_cueBox.actionLines * fh;
    const TClickBoxInf &c = input->ClickInf;
    auto lineAt = [&](const Common::Point &p) {
        return p.x >= x - 4 && p.x < x + w + 4 && p.y >= y - 2 && p.y < y + lh + 2 ? 0 : -1;
    };
    // the press and the release each where they happened (a fast click moves between them)
    const MenuPointer::Frame f = MenuPointer::FromButtons(c.move.ScreenPos.x, c.move.ScreenPos.y, lineAt(c.move.ScreenPos),
        (c.flag & TClickBoxInf::FLAG_LM_HOLD) != 0, (c.flag & TClickBoxInf::FLAG_LM_DOWN) != 0,
        (c.flag & TClickBoxInf::FLAG_LM_UP) != 0, lineAt(c.ldw_pos.ScreenPos), lineAt(c.lup_pos.ScreenPos));
    const MenuPointer::Result r = MenuPointer::Step(&s_cuePtr, f);
    const bool enter = (input->KbdLastHit == Input::KC_RETURN || input->KbdLastHit == Input::KC_NUMENTER) &&
                       !NC_STACK_winp::LastHitWasRepeat();
    // the controller's A (a fresh press on this map; nothing else here reads the pad's presses), but not while TV
    // mode's pointer is in use: there A is a click at the pointer and has one target (a region under it wins; the
    // line itself takes the click by the pointer rule above)
    const uint32_t pad = NC_STACK_winp::TakePadPresses();
    const bool padA = !NC_STACK_winp::PadPointerOn() && (pad & (1u << PadRemap::BTN_A)) != 0;
    if ( r.activate != 0 && !enter && !padA )
        return 0;
    printf("campaign map: Play Training 1 (%s)\n", enter ? "Enter" : (padA ? "the controller's A" : "click"));
    input->KbdLastHit = input->KbdLastDown = Input::KC_NONE;
    input->ClickInf.flag = 0;
    return level;
}

bool DrawClassicCue(NC_STACK_ypaworld *world)
{
    if ( !s_cueWanted || !ClassicReforged() )
    {
        s_cueBox.on = false;
        return false;
    }
    // along the top, where the painted map's layout puts a cue that does not fit in the upper-left corner (Atlas::Layout:
    // that corner holds the extra missions' buttons on some campaigns), the cue's own lines wrapped to that room
    const int x = world->_screenSize.x / 5, y = 8, room = world->_screenSize.x * 3 / 4;
    const int fh = world->_fontH;
    int actionLines = 0;
    const std::vector<std::string> lines = CueLines(room, &actionLines);
    CmdStream cmd;
    cmd.reserve(1024);
    for ( size_t i = 0; i < lines.size(); i++ )
        Text(cmd, x, y + int(i) * fh, room, lines[i], int(i) < actionLines ? amber : paper);
    FontUA::set_end(&cmd);
    GFX::Engine.ProcessDrawSeq(cmd);
    SetCueBox({true, x, y, room, actionLines});
    return true;
}

bool DrawMap(NC_STACK_ypaworld *world, const uint8_t (&status)[256], int hover, int selected, bool shared)
{
    auto &g = world->_globalMapRegions;
    auto &atlas = g.campaignArt;
    if ( !Modern() )
    {
        atlas.reset();
        return false;   // (the 1x drawing: DrawClassicCue draws the cue there, or notes it is not drawn)
    }
    const Canvas a{GFX::Engine.Screen(),GFX::Engine.UiScale()};

    const int w = world->_screenSize.x, h = world->_screenSize.y, fh = world->_fontH;
    const int leftEdge = shared ? w*38/100 : 0;
    const int topEdge = shared ? 2*fh+12 : 0;
    const View area{leftEdge,topEdge,w-leftEdge,h-topEdge-(shared ? 4*fh+14 : 0)};
    if ( !a.s || a.s->format->BytesPerPixel != 4 || SDL_MUSTLOCK(a.s) ||
         area.h <= 0 || area.w <= 0 || a.s->w != w*a.n || a.s->h != h*a.n )
    {
        atlas.reset();
        return false;
    }
    if ( !atlas || (!shared && (atlas->tipId != world->_tipOfDayId || atlas->cue != s_cueWanted)) || atlas->generation != GFX::Engine.UiArtGen() ||
         atlas->map->w != area.w*a.n || atlas->screenHeight != a.s->h || atlas->map->format->format != a.s->format->format ||
         !std::equal(status,status+256,atlas->states) )
    {
        auto next = std::make_shared<Atlas>();
        next->view = area;
        if ( !next->Build(world,a.s,status,shared) )
        {
            atlas.reset();
            return false;
        }
        atlas = std::move(next);
    }
    GFX::Engine.MarkScreen(0,0,a.s->w,a.s->h);
    GFX::Engine.NoteBackdrop(g.MenuImage->GetBitmap());
    if ( shared )
    {
        a.Box(0,topEdge,area.x,h-topEdge,ink);
        a.Box(area.x,area.y+area.h,area.w,h-area.y-area.h,ink);
        a.Box(0,0,w,topEdge-1,0x102735);
        a.Box(0,topEdge-1,w,1,0x467181);
        a.Box(area.x-1,area.y,1,h-area.y,0x31505e);
        a.Box(area.x,area.y+area.h,area.w,1,0x426b7c);
        a.Box(0,h-8*fh-3,area.x-1,1,0x31505e);
        a.Box(0,5,3,2*fh,amber);
    }
    else
    {
        if ( atlas->view.y ) a.Box(0,0,w,atlas->view.y,ink);
        if ( atlas->view.y+atlas->view.h < h ) a.Box(0,h-fh,w,fh,ink);
    }
    atlas->Draw(a,hover,selected);
    if ( shared ) return true;

    static CmdStream cmd;
    cmd.clear();
    cmd.reserve(512);
    int y = atlas->tipY;
    // the tip, or the training cue in its place: the action (highlighted: the one thing Enter does here), then the hint
    for ( size_t i = 0; i < atlas->tip.size(); i++ )
    {
        Text(cmd,atlas->tipX,y,atlas->tipWidth,atlas->tip[i],atlas->cue && int(i) < atlas->cueAction ? amber : paper);
        y += fh;
    }
    SetCueBox({atlas->cue, atlas->tipX, atlas->tipY, atlas->tipWidth, atlas->cueAction});
    if ( hover > 0 && hover < 256 && Playable(status[hover]) )
    {
        // Return the mission name to the centre above the controls unless
        // that would hide a southern mission on a more advanced campaign.
        // The mission's state in words above it: Available / Completed.
        const bool side = atlas->lowMission;
        const std::string states = Locale::Text::Advanced(Locale::ADV_GLOBE_STATE);
        std::vector<std::string> word(1);
        for ( char c : states )
            if ( c == '|' ) word.emplace_back();
            else word.back() += c;
        const size_t k = status[hover] == TMapRegionInfo::STATUS_COMPLETED ? 1 : 0;
        const int ny = side ? h-fh : h-2*fh-6;
        Text(cmd,0,ny,side ? w/3-4 : w,world->GetLevelName(hover),ice,4);
        if ( k < word.size() && !word[k].empty() )   // (its own line above the name: a long name or word still fits)
            Text(cmd,0,ny-fh,side ? w/3-4 : w,word[k],k == 1 ? paper : amber,4);
    }
    FontUA::set_end(&cmd);
    GFX::Engine.ProcessDrawSeq(cmd);
    return true;
}
} // namespace CampaignUI
